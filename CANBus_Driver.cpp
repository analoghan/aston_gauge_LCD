#include "Arduino.h"
#include "CANBus_Driver.h"
#include <stdio.h>

#define CAN_RX_QUEUE_LEN  64   // for bursts
#define CAN_TX_QUEUE_LEN  10

#if CAN_NODE_DRIVER
// ---- the node driver (ESP32-S31) ------------------------------------------------------------------------------------
#include "esp_twai.h"
#include "esp_twai_onchip.h"

// The driver keeps a pointer to each frame until it is sent, so frames are copied into a ring first. At most
// CAN_TX_QUEUE_LEN frames are queued and 8 in the controller, all newer than any older ring slot: with 32 slots the one
// being reused is always finished with, also when a bus-off discarded frames without a word.
#define CAN_TX_RING  32
static_assert(CAN_TX_RING > CAN_TX_QUEUE_LEN + 8 + 1, "transmit ring too small");

struct CanTxSlot { twai_frame_t frame; uint8_t data[8]; };

struct CanPort {
  twai_node_handle_t node;
  QueueHandle_t      rxq;
  SemaphoreHandle_t  tx_mutex;
  CanTxSlot          tx[CAN_TX_RING];
  uint8_t            tx_next;
  portMUX_TYPE       mux;
  uint32_t           alerts, missed, bus_errors;   // under mux
  volatile bool      recovering;
};
static CanPort can1 = { .mux = portMUX_INITIALIZER_UNLOCKED };

static void port_alert_isr(CanPort *p, uint32_t alert) {
  portENTER_CRITICAL_ISR(&p->mux);
  p->alerts |= alert;
  if (alert & TWAI_ALERT_RX_QUEUE_FULL) p->missed++;
  if (alert & TWAI_ALERT_BUS_ERROR) p->bus_errors++;
  portEXIT_CRITICAL_ISR(&p->mux);
}

static bool on_rx_done(twai_node_handle_t node, const twai_rx_done_event_data_t *, void *ctx) {
  CanPort *p = (CanPort *)ctx;
  twai_message_t m = {};
  twai_frame_t f = {};
  f.buffer = m.data;
  f.buffer_len = sizeof(m.data);
  if (twai_node_receive_from_isr(node, &f) != ESP_OK || f.header.fdf) return false;   // CAN FD frames aren't for us
  m.identifier = f.header.id;
  m.extd = f.header.ide;
  m.rtr = f.header.rtr;
  m.data_length_code = f.header.dlc > 8 ? 8 : f.header.dlc;
  BaseType_t woken = pdFALSE;
  if (xQueueSendFromISR(p->rxq, &m, &woken) != pdTRUE) port_alert_isr(p, TWAI_ALERT_RX_QUEUE_FULL);
  return woken == pdTRUE;
}

static bool on_state_change(twai_node_handle_t, const twai_state_change_event_data_t *e, void *ctx) {
  CanPort *p = (CanPort *)ctx;
  if (e->new_sta == TWAI_ERROR_BUS_OFF) port_alert_isr(p, TWAI_ALERT_BUS_OFF);
  else if (e->new_sta == TWAI_ERROR_PASSIVE) port_alert_isr(p, TWAI_ALERT_ERR_PASS);
  else if (p->recovering && e->new_sta == TWAI_ERROR_ACTIVE) {
    p->recovering = false;
    port_alert_isr(p, TWAI_ALERT_BUS_RECOVERED);
  }
  return false;
}

static bool on_error(twai_node_handle_t, const twai_error_event_data_t *e, void *ctx) {
  twai_error_flags_t lost = {};
  lost.arb_lost = 1;
  if (e->err_flags.val != lost.val) port_alert_isr((CanPort *)ctx, TWAI_ALERT_BUS_ERROR);   // losing arbitration is normal
  return false;
}

static bool port_start(CanPort *p, gpio_num_t tx, gpio_num_t rx, uint32_t bitrate, bool listen_only) {
  if (!p->rxq) p->rxq = xQueueCreate(CAN_RX_QUEUE_LEN, sizeof(twai_message_t));
  if (!p->tx_mutex) p->tx_mutex = xSemaphoreCreateMutex();
  if (!p->rxq || !p->tx_mutex) return false;

  twai_onchip_node_config_t c = {};
  c.io_cfg.tx = tx;
  c.io_cfg.rx = rx;
  c.io_cfg.quanta_clk_out = GPIO_NUM_NC;
  c.io_cfg.bus_off_indicator = GPIO_NUM_NC;
  c.bit_timing.bitrate = bitrate;
  c.bit_timing.sp_permill = 800;           // as TWAI_TIMING_CONFIG_500KBITS()
  c.fail_retry_cnt = -1;                   // resend until it's acknowledged, as the legacy driver
  c.tx_queue_depth = CAN_TX_QUEUE_LEN;
  c.flags.enable_listen_only = listen_only;
  c.flags.no_receive_rtr = 1;
  if (twai_new_node_onchip(&c, &p->node) != ESP_OK) { p->node = NULL; return false; }

  twai_event_callbacks_t cb = {};
  cb.on_rx_done = on_rx_done;
  cb.on_state_change = on_state_change;
  cb.on_error = on_error;
  bool ok = twai_node_register_event_callbacks(p->node, &cb, p) == ESP_OK;
#if SOC_TWAI_FD_SUPPORTED
  // Accept every ID, 11 and 29 bit (this driver leaves its filters at the chip's reset state otherwise)
  twai_mask_filter_config_t all = {};
  ok = ok && twai_node_config_mask_filter(p->node, 0, &all) == ESP_OK;
#endif
  if (ok && twai_node_enable(p->node) == ESP_OK) return true;
  twai_node_delete(p->node);
  p->node = NULL;
  return false;
}

bool canbus_init(void) {
  if (!port_start(&can1, CAN_TX_GPIO, CAN_RX_GPIO, CANBUS_SPEED, false)) {
    Serial.println("Failed to start CAN1.");
    return false;
  }
  Serial.println("CAN1 started. Listening for messages...");
  return true;
}

esp_err_t can_receive(twai_message_t *m, TickType_t ticks) {
  return xQueueReceive(can1.rxq, m, ticks) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t can_transmit(const twai_message_t *m, TickType_t ticks) {
  if (!can1.node) return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(can1.tx_mutex, ticks) != pdTRUE) return ESP_ERR_TIMEOUT;
  CanTxSlot &s = can1.tx[can1.tx_next];
  s = {};
  memcpy(s.data, m->data, sizeof(s.data));
  s.frame.header.id = m->identifier;
  s.frame.header.ide = m->extd;
  s.frame.header.rtr = m->rtr;
  s.frame.header.dlc = m->data_length_code;
  s.frame.buffer = s.data;
  s.frame.buffer_len = m->rtr ? 0 : m->data_length_code;
  const esp_err_t e = twai_node_transmit(can1.node, &s.frame, pdTICKS_TO_MS(ticks));
  if (e == ESP_OK) can1.tx_next = (can1.tx_next + 1) % CAN_TX_RING;   // refused: the slot is still ours
  xSemaphoreGive(can1.tx_mutex);
  return e;
}

void can_read_alerts(uint32_t *alerts) {
  portENTER_CRITICAL(&can1.mux);
  *alerts = can1.alerts;
  can1.alerts = 0;
  portEXIT_CRITICAL(&can1.mux);
}

void can_initiate_recovery() {
  can1.recovering = true;
  twai_node_recover(can1.node);
}
void can_restart() {}   // the node carries on by itself once recovered

uint32_t can_missed_count() {
  portENTER_CRITICAL(&can1.mux);
  const uint32_t n = can1.missed;
  portEXIT_CRITICAL(&can1.mux);
  return n;
}

#if BOARD_HAS_CAN2
static CanPort can2 = { .mux = portMUX_INITIALIZER_UNLOCKED };

bool can2_init() { return port_start(&can2, (gpio_num_t)PIN_CAN2_TX, (gpio_num_t)PIN_CAN2_RX, CAN2_SPEED, true); }

esp_err_t can2_receive(twai_message_t *m, TickType_t ticks) {
  return xQueueReceive(can2.rxq, m, ticks) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

void can2_counts(uint32_t *missed, uint32_t *bus_errors) {
  portENTER_CRITICAL(&can2.mux);
  *missed = can2.missed;
  *bus_errors = can2.bus_errors;
  portEXIT_CRITICAL(&can2.mux);
}
#endif

#else
// ---- the legacy TWAI driver (ESP32-S3) ------------------------------------------------------------------------------

// Install and start the TWAI driver. Returns false (with the driver uninstalled) on failure.
bool canbus_init(void) {

  // Configure TWAI (CAN) with larger RX queue for high traffic
    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(CAN_TX_GPIO, CAN_RX_GPIO, TWAI_MODE_NORMAL);
    g_config.rx_queue_len = CAN_RX_QUEUE_LEN;  // Increase from default 5 to handle bursts
    g_config.tx_queue_len = CAN_TX_QUEUE_LEN;
    g_config.alerts_enabled = TWAI_ALERT_RX_QUEUE_FULL | TWAI_ALERT_BUS_ERROR | TWAI_ALERT_ERR_PASS |
                              TWAI_ALERT_BUS_OFF | TWAI_ALERT_BUS_RECOVERED;
    
    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS();

    // Hardware filter: accept all IDs (software filtering via switch statement)
    // Needed because we listen to both 0x17C (keypad) and the 0x600-0x6FF M1 range
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();
 
    // Install and start TWAI driver
    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        Serial.println("TWAI driver installed.");
    } else {
        Serial.println("Failed to install TWAI driver.");
        return false;
    }

    if (twai_start() == ESP_OK) {
        Serial.println("TWAI driver started. Listening for messages...");
    } else {
        Serial.println("Failed to start TWAI driver.");
        twai_driver_uninstall();
        return false;
    }

    // Flush any messages that accumulated in the RX buffer during init
    twai_message_t dummy;
    uint32_t flushed = 0;
    while (twai_receive(&dummy, 0) == ESP_OK) { flushed++; }
    Serial.printf("Flushed %lu stale CAN messages after init\n", flushed);
    return true;
}

esp_err_t can_receive(twai_message_t *m, TickType_t ticks) { return twai_receive(m, ticks); }
esp_err_t can_transmit(const twai_message_t *m, TickType_t ticks) { return twai_transmit(m, ticks); }
void can_read_alerts(uint32_t *alerts) { if (twai_read_alerts(alerts, 0) != ESP_OK) *alerts = 0; }
void can_initiate_recovery() { twai_initiate_recovery(); }
void can_restart() { twai_start(); }

uint32_t can_missed_count() {
  twai_status_info_t st;
  if (twai_get_status_info(&st) != ESP_OK) return 0;
  return st.rx_missed_count + st.rx_overrun_count;
}
#endif
