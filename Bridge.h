// ---------------------------------------------------------------------------
// Wi-Fi to CAN bridge, stage 1: LISTEN ONLY
// ---------------------------------------------------------------------------
// While the gauge's Wi-Fi is on, this streams every frame on its CAN bus to one computer (the AstoCAN Config
// app's gaugenet.py). Nothing received over Wi-Fi reaches the CAN bus: the protocol has no message for it, and
// bytes from the computer only count as "still there".
//
// The Wi-Fi and the bridge go on and off together: Next held 5 s, 'wifi on|off' or 'bridge on|off'. The choice is kept
// in flash and used at the next start, except after a crash: then the radio stays off for that start, so a fault in
// it can't restart the gauge over and over.
//
// TCP port 20300, one computer at a time, little-endian:
//   gauge     "ACB1", flags u8 (1 = listen only), 0 u8, bus speed u16 (kbit/s), nonce[16]     ("ACBB": in use)
//   computer  nonce[16], HMAC-SHA256(key, "app" + gauge nonce + computer nonce)
//   gauge     'O', HMAC-SHA256(key, "gauge" + gauge nonce + computer nonce)                   ('N': wrong password)
//   then the gauge sends messages, type u8 + length u16 + payload:
//     'F'  frames, one after another: id u32 (bit 31: 29-bit), time u32 (us), flags u8 (bits 0-3 length, bit 6 RTR), data
//     'S'  once a second: frames put in the stream u32, frames dropped u32 (since the computer connected)
//   and the computer sends any byte at least every BR_CLIENT_MS.
// The key is the gauge's Wi-Fi password: being on the network isn't enough, and the computer checks the gauge too.
//
// Included from the sketch after WifiTest.h. The preview (sim/hw/Bridge.h) has a stand-in.
#pragma once

#include <lwip/sockets.h>
#include "psa/crypto.h"
#include "esp_heap_caps.h"
#include "esp_random.h"

static const uint16_t BR_PORT      = 20300;
static const uint32_t BR_CLIENT_MS = 10000;
static const uint32_t BR_FLUSH_MS  = 20;
static const uint32_t BR_RING      = 2048;         // frames, in PSRAM: over a second of a busy bus
static const uint32_t BR_CHUNK     = 1400;         // one TCP segment

struct BrFrame { uint32_t id, us; uint8_t flags, d[8]; };

static BrFrame      *br_ring = nullptr;            // br_mux: head, tail and the counters
static uint32_t      br_head = 0, br_tail = 0, br_total = 0, br_dropped = 0;
static portMUX_TYPE  br_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool br_want = false, br_streaming = false;
static volatile bool br_saved = false, br_skipped = false;   // the choice in flash; not started, after a crash
static TaskHandle_t  br_task_handle = NULL;
static char          br_peer[16] = "";
static uint8_t       br_out[3 + BR_CHUNK];

// Every frame on the bus, received or sent by the gauge. CAN tasks: never waits for the network.
void bridge_frame(const twai_message_t &m) {
  if (!br_streaming) return;
  BrFrame f;
  const uint8_t n = m.data_length_code > 8 ? 8 : m.data_length_code;
  f.id = m.identifier | (m.extd ? 0x80000000u : 0);
  f.us = micros();
  f.flags = n | (m.rtr ? 0x40 : 0);
  memcpy(f.d, m.data, 8);
  portENTER_CRITICAL(&br_mux);
  if (br_head - br_tail >= BR_RING) br_dropped++;
  else { br_ring[br_head++ % BR_RING] = f; br_total++; }
  portEXIT_CRITICAL(&br_mux);
}

static bool br_pop(BrFrame *f) {
  portENTER_CRITICAL(&br_mux);
  const bool ok = br_tail != br_head;
  if (ok) *f = br_ring[br_tail++ % BR_RING];
  portEXIT_CRITICAL(&br_mux);
  return ok;
}

static void br_put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// HMAC-SHA256 of the label and both nonces, with the Wi-Fi password as the key.
static bool br_mac(const char *label, const uint8_t *gauge, const uint8_t *computer, uint8_t out[32]) {
  uint8_t msg[8 + 32];
  const size_t l = strlen(label);
  if (l > 8 || psa_crypto_init() != PSA_SUCCESS) return false;
  memcpy(msg, label, l);
  memcpy(msg + l, gauge, 16);
  memcpy(msg + l + 16, computer, 16);
  psa_key_attributes_t at = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&at, PSA_KEY_TYPE_HMAC);
  psa_set_key_usage_flags(&at, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&at, PSA_ALG_HMAC(PSA_ALG_SHA_256));
  psa_key_id_t key;
  if (psa_import_key(&at, (const uint8_t *)wifi_pass, strlen(wifi_pass), &key) != PSA_SUCCESS) return false;
  size_t n = 0;
  const bool ok = psa_mac_compute(key, PSA_ALG_HMAC(PSA_ALG_SHA_256), msg, l + 32, out, 32, &n) == PSA_SUCCESS && n == 32;
  psa_destroy_key(key);
  return ok;
}

static bool br_send_all(int s, const uint8_t *d, size_t n) {   // the socket's send timeout applies
  while (n) {
    const int k = send(s, d, n, 0);
    if (k <= 0) return false;
    d += k; n -= k;
  }
  return true;
}

static bool br_read_all(int s, uint8_t *d, size_t n) {
  const uint32_t t0 = millis();
  while (n) {
    const int k = recv(s, d, n, 0);
    if (k <= 0 || millis() - t0 > 5000) return false;
    d += k; n -= k;
  }
  return true;
}

static bool br_handshake(int s) {
  uint8_t hello[24] = { 'A', 'C', 'B', '1', 1, 0, 500 & 0xFF, 500 >> 8 }, in[48], want[32], reply[33];
  esp_fill_random(hello + 8, 16);                  // the radio is on: true random numbers
  if (!br_send_all(s, hello, sizeof(hello)) || !br_read_all(s, in, sizeof(in))) return false;
  if (!wifi_pass[0] || !br_mac("app", hello + 8, in, want)) return false;
  uint8_t diff = 0;
  for (int i = 0; i < 32; i++) diff |= want[i] ^ in[16 + i];
  if (diff) {
    vTaskDelay(pdMS_TO_TICKS(1000));               // slows down guessing
    br_send_all(s, (const uint8_t *)"N", 1);
    return false;
  }
  reply[0] = 'O';
  return br_mac("gauge", hello + 8, in, reply + 1) && br_send_all(s, reply, sizeof(reply));
}

static void br_options(int s) {
  int one = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  struct timeval tv = { 3, 0 };
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

// A second computer while one is connected: tell it, and close.
static void br_refuse(int ls) {
  const int s = accept(ls, NULL, NULL);
  if (s < 0) return;
  br_options(s);
  br_send_all(s, (const uint8_t *)"ACBB", 4);
  close(s);
}

static bool br_active() { return br_want && wifi_state == WIFI_T_ON; }

static void br_stream(int ls, int s) {
  portENTER_CRITICAL(&br_mux);
  br_head = br_tail = br_total = br_dropped = 0;
  portEXIT_CRITICAL(&br_mux);
  br_streaming = true;
  uint32_t heard = millis(), stats = millis();
  while (br_active()) {
    const uint32_t now = millis();
    uint8_t in[32];
    const int k = recv(s, in, sizeof(in), MSG_DONTWAIT);        // what it says doesn't matter: listen only
    if (k > 0) heard = now;
    else if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) break;
    if (now - heard > BR_CLIENT_MS) break;
    br_refuse(ls);

    uint32_t n = 0;
    BrFrame f;
    while (n + 17 <= BR_CHUNK && br_pop(&f)) {
      uint8_t *p = br_out + 3 + n;
      const uint8_t len = f.flags & 0x0F;
      br_put32(p, f.id); br_put32(p + 4, f.us); p[8] = f.flags;
      memcpy(p + 9, f.d, len);
      n += 9 + len;
    }
    if (n) {
      br_out[0] = 'F'; br_out[1] = n; br_out[2] = n >> 8;
      if (!br_send_all(s, br_out, 3 + n)) break;
    }
    if (now - stats >= 1000) {
      stats = now;
      uint8_t m[11] = { 'S', 8, 0 };
      portENTER_CRITICAL(&br_mux);
      const uint32_t t = br_total, x = br_dropped;
      portEXIT_CRITICAL(&br_mux);
      br_put32(m + 3, t); br_put32(m + 7, x);
      if (!br_send_all(s, m, sizeof(m))) break;
    }
    vTaskDelay(pdMS_TO_TICKS(n + 17 > BR_CHUNK ? 1 : BR_FLUSH_MS));   // behind: straight on to the next piece
  }
  br_streaming = false;
}

static int br_listen() {
  const int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return -1;
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  struct sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(BR_PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(s, (struct sockaddr *)&a, sizeof(a)) || listen(s, 1) || fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK)) {
    close(s);
    return -1;
  }
  return s;
}

static void br_task(void *arg) {
  int ls = -1;
  for (;;) {
    if (!br_active()) {
      if (ls >= 0) { close(ls); ls = -1; }
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (ls < 0 && (ls = br_listen()) < 0) { vTaskDelay(pdMS_TO_TICKS(1000)); continue; }
    struct sockaddr_in a;
    socklen_t al = sizeof(a);
    const int s = accept(ls, (struct sockaddr *)&a, &al);
    if (s < 0) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) & ~O_NONBLOCK);
    br_options(s);
    inet_ntop(AF_INET, &a.sin_addr, br_peer, sizeof(br_peer));
    if (br_handshake(s)) {
      Serial.printf("[bridge] %s connected\n", br_peer);
      br_stream(ls, s);
      Serial.printf("[bridge] %s disconnected\n", br_peer);
    }
    close(s);
  }
}

// For the display loop (update_bridge_overlay).
enum BridgeWifi : uint8_t { BR_WIFI_STARTING, BR_WIFI_ON, BR_WIFI_FAILED };
bool bridge_on() { return br_want && wifi_want; }          // a radio that failed to start counts as off
bool bridge_connected() { return br_streaming; }
BridgeWifi bridge_wifi() {
  return wifi_state == WIFI_T_ON ? BR_WIFI_ON : wifi_state == WIFI_T_FAILED && !wifi_want ? BR_WIFI_FAILED : BR_WIFI_STARTING;
}
const char *bridge_network() { return wifi_ssid; }
const char *bridge_password() { return wifi_pass; }

static void br_save(bool on) {
  if (on == br_saved) return;
  Preferences p;
  if (!p.begin("wifi", false)) return;
  if (p.putUChar("on", on ? 1 : 0)) br_saved = on;
  p.end();
}

// Console: bridge | bridge on|off (and wifi on|off)
void cmd_bridge(char *a, char *rest, Print &out) {
  if (a && !strcmp(a, "on")) {
    if (!br_ring) br_ring = (BrFrame *)heap_caps_malloc(BR_RING * sizeof(BrFrame), MALLOC_CAP_SPIRAM);
    if (!br_ring) { out.println("bridge: not enough memory"); return; }
    if (!br_task_handle && xTaskCreatePinnedToCore(br_task, "Bridge", 4096, NULL, 1, &br_task_handle, 0) != pdPASS) {
      br_task_handle = NULL;
      out.println("bridge: not enough memory for its task");
      return;
    }
    cmd_wifi(a, nullptr, out);
    if (!wifi_want) return;
    br_want = true;
    br_skipped = false;
    br_save(true);
    out.printf("bridge: on, listen only, port %u. %s\n", (unsigned)BR_PORT,
               br_saved ? "Stays on after a restart" : "Couldn't save it: off after a restart");
    return;
  }
  if (a && !strcmp(a, "off")) {
    cmd_wifi(a, nullptr, out);
    br_want = false;
    br_skipped = false;
    br_save(false);
    out.printf("bridge: off. %s\n", br_saved ? "Couldn't save it: on after a restart" : "Stays off after a restart");
    return;
  }
  if (a) { out.println("bridge [on|off]"); return; }
  portENTER_CRITICAL(&br_mux);
  const uint32_t t = br_total, x = br_dropped;
  portEXIT_CRITICAL(&br_mux);
  if (br_skipped) out.println("bridge: saved as on, but off for this start: the last one ended in a crash");
  else if (!bridge_on()) out.printf("bridge: off, saved as %s\n", br_saved ? "on" : "off");
  else if (!br_streaming) out.printf("bridge: on (listen only), waiting for a computer, Wi-Fi %s\n", WIFI_STATE_NAMES[wifi_state]);
  else out.printf("bridge: on (listen only), %s connected, %lu frames, %lu dropped\n", br_peer, (unsigned long)t, (unsigned long)x);
  if (br_task_handle) out.printf("  task stack never used: %u bytes, internal RAM free %u\n",
                                 (unsigned)uxTaskGetStackHighWaterMark(br_task_handle), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

// Once, after the boot screen: true if the Wi-Fi was on at the last power-off and should start now.
bool bridge_start_saved() {
  Preferences p;
  if (p.begin("wifi", true)) { br_saved = p.getUChar("on", 0) != 0; p.end(); }
  if (!br_saved) return false;
  const esp_reset_reason_t r = esp_reset_reason();
  if (r != ESP_RST_PANIC && r != ESP_RST_INT_WDT && r != ESP_RST_TASK_WDT && r != ESP_RST_WDT) return true;
  br_skipped = true;
  Serial.println("[bridge] saved as on, but the last start ended in a crash: off for this one");
  return false;
}
