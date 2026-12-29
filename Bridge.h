// ---------------------------------------------------------------------------
// Wi-Fi to CAN bridge: the AstoCAN Config app without a USB-CAN adapter
// ---------------------------------------------------------------------------
// While the gauge's Wi-Fi is on, one computer (the app's gaugenet.py) can
//   - listen to every frame on the gauge's CAN bus, and
//   - find the car's AstoCAN devices and send them info and command requests, as over the Kvaser.
//
// The computer never sends CAN frames, and can't choose an ID. It hands over a whole request for a device ("node 1234:
// this command line"), and the gauge makes the frames itself: only AstoCAN requests (CanConf.h) and their wake-up
// frame can come out. The gauge also does the ISO-TP timing, so delays on the Wi-Fi don't matter. Requests for the
// gauge itself go straight to the CanConf task. Refused: anything while the car moves, or while someone else's firmware
// update of the gauge runs.
//
// The Wi-Fi and the bridge go on and off together: Next held 5 s, 'wifi on|off' or 'bridge on|off'. The choice is kept
// in flash and used at the next start, except after a crash: then the radio stays off for that start, so a fault in
// it can't restart the gauge over and over.
//
// TCP port 20300, one computer at a time, little-endian:
//   gauge     "ACB2", flags u8 (0), 0 u8, bus speed u16 (kbit/s), ID prefix u16, nonce[16]     ("ACBB": in use)
//   computer  nonce[16], HMAC-SHA256(password, "app" + gauge nonce + computer nonce)
//   gauge     'O', HMAC-SHA256(password, "gauge" + gauge nonce + computer nonce)               ('N': wrong password)
// Then messages both ways: type u8, length u16, payload. Those marked * end in a 16-byte tag (not in the length):
// HMAC-SHA256(session key, direction 'c' or 'g' + count u32 + type + length + payload), cut to 16 bytes. The session
// key is HMAC-SHA256(password, "key" + both nonces); each direction counts its tagged messages from 0. So a message
// can't be changed, repeated or slipped in. A wrong tag ends the connection.
//   computer  'K' *  still there, at least every BR_CLIENT_MS
//             'L' *  on u8: stream the bus's frames or not (off at first)
//             'D' *  id u16: find the devices
//             'Q' *  id u16, timeout u16 (ms), node u16, request: its answer is wanted
//   gauge     'A' *  id u16, status u8 (BrStatus), then the response, or a text for the user; to 'D' the devices:
//                    node u16 + their 8 "here I am" bytes each
//             'F'    frames, one after another: id u32 (bit 31: 29-bit), time u32 (us), flags u8 (bits 0-3 length,
//                    bit 6 RTR), data
//             'S'    once a second: frames put in the stream u32, frames dropped u32
// The key is the password of the gauge's own Wi-Fi network, on a home network too (never the home network's): being on
// the network isn't enough, and the computer checks the gauge too. Payloads are checked, not encrypted, beyond what
// the Wi-Fi network does.
//
// UDP port 20300: "ACB?" + 8 bytes, broadcast, asks where the gauge is; it answers "ACB!" + the same 8 bytes + its name.
//
// Included from the sketch after GaugeWifi.h. The preview (sim/hw/Bridge.h) has a stand-in.
#pragma once

#include <lwip/sockets.h>
#include "psa/crypto.h"
#include "esp_heap_caps.h"
#include "esp_random.h"

static const uint16_t BR_PORT      = 20300;
static const uint32_t BR_CLIENT_MS = 10000;
static const uint32_t BR_FLUSH_MS  = 20;
static const uint32_t BR_RING      = 2048;         // frames, in PSRAM: over a second of a busy bus
static const uint32_t BR_REQ_MAX   = 4200;         // a request, as CanConf.h takes
static const uint32_t BR_RESP_MAX  = 32768;        // a response (the CANisolator's are 24 KB at most)
static const uint32_t BR_RX_RING   = 64;           // frames for the request under way
static const uint16_t BR_MOVING    = 10;           // 1 mph, in current_speed_x10
static const uint32_t BR_CHUNK     = 1400;         // one TCP segment

extern volatile uint16_t current_speed_x10;        // the .ino; 0 when the car's speed isn't on the bus

struct BrFrame { uint32_t id, us; uint8_t flags, d[8]; };

// Everything big is in PSRAM: with the radio on, only about 20 KB of internal RAM is left.
struct BrMem {
  BrFrame ring[BR_RING], rx[BR_RX_RING];
  uint8_t in[3 + 6 + BR_REQ_MAX + 16];
  uint8_t req[BR_REQ_MAX];
  uint8_t resp[BR_RESP_MAX];
  uint8_t out[3 + BR_CHUNK];
};
static BrMem        *br_mem = nullptr;             // br_mux: the rings' heads and tails, and the counters
static uint32_t      br_head = 0, br_tail = 0, br_total = 0, br_dropped = 0;
static uint32_t      br_rx_head = 0, br_rx_tail = 0, br_requests = 0;
static volatile int32_t br_tap = -1;               // the node whose responses go to br_rx, -1 = none (and all 'here I am's)
static portMUX_TYPE  br_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool br_want = false, br_streaming = false, br_connected = false;
static volatile bool br_saved = false, br_skipped = false;   // the choice in flash; not started, after a crash
static TaskHandle_t  br_task_handle = NULL;
static char          br_peer[16] = "";

static bool br_push(BrFrame *ring, uint32_t size, uint32_t &head, uint32_t tail, const BrFrame &f) {
  if (head - tail >= size) return false;
  ring[head++ % size] = f;
  return true;
}

// Every frame on the bus, received or sent by the gauge. CAN tasks: never waits for the network.
void bridge_frame(const twai_message_t &m) {
  const int32_t tap = br_tap;
  const uint8_t fn = (m.identifier >> 12) & 0x0F;
  const bool answer = tap >= 0 && m.extd && (m.identifier >> 16) == ccPrefix &&
                      (fn == 1 || (fn == 3 && (int32_t)(m.identifier & 0xFFF) == tap));
  if (!br_streaming && !answer) return;
  BrFrame f;
  const uint8_t n = m.data_length_code > 8 ? 8 : m.data_length_code;
  f.id = m.identifier | (m.extd ? 0x80000000u : 0);
  f.us = micros();
  f.flags = n | (m.rtr ? 0x40 : 0);
  memcpy(f.d, m.data, 8);
  portENTER_CRITICAL(&br_mux);
  if (answer) br_push(br_mem->rx, BR_RX_RING, br_rx_head, br_rx_tail, f);     // full: the ISO-TP count shows it
  if (br_streaming) {
    if (br_push(br_mem->ring, BR_RING, br_head, br_tail, f)) br_total++; else br_dropped++;
  }
  portEXIT_CRITICAL(&br_mux);
}

static bool br_take(BrFrame *ring, uint32_t size, uint32_t head, uint32_t &tail, BrFrame *f) {
  portENTER_CRITICAL(&br_mux);
  const bool ok = tail != head;
  if (ok) *f = ring[tail++ % size];
  portEXIT_CRITICAL(&br_mux);
  return ok;
}
static bool br_pop(BrFrame *f)    { return br_take(br_mem->ring, BR_RING, br_head, br_tail, f); }
static bool br_rx_pop(BrFrame *f) { return br_take(br_mem->rx, BR_RX_RING, br_rx_head, br_rx_tail, f); }

static void br_put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static uint16_t br_get16(const uint8_t *p) { return p[0] | p[1] << 8; }
static void br_put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// HMAC-SHA256 of a then b
static bool br_hmac(psa_key_id_t key, const void *a, size_t an, const void *b, size_t bn, uint8_t out[32]) {
  psa_mac_operation_t op = PSA_MAC_OPERATION_INIT;
  size_t n = 0;
  if (psa_mac_sign_setup(&op, key, PSA_ALG_HMAC(PSA_ALG_SHA_256)) == PSA_SUCCESS &&
      psa_mac_update(&op, (const uint8_t *)a, an) == PSA_SUCCESS &&
      (!bn || psa_mac_update(&op, (const uint8_t *)b, bn) == PSA_SUCCESS) &&
      psa_mac_sign_finish(&op, out, 32, &n) == PSA_SUCCESS && n == 32) return true;
  psa_mac_abort(&op);
  return false;
}

static bool br_key(const void *k, size_t n, psa_key_id_t *key) {
  psa_key_attributes_t at = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&at, PSA_KEY_TYPE_HMAC);
  psa_set_key_usage_flags(&at, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&at, PSA_ALG_HMAC(PSA_ALG_SHA_256));
  return psa_crypto_init() == PSA_SUCCESS && psa_import_key(&at, (const uint8_t *)k, n, key) == PSA_SUCCESS;
}

static bool br_same(const uint8_t *a, const uint8_t *b, size_t n) {   // takes as long wherever they differ
  uint8_t diff = 0;
  for (size_t i = 0; i < n; i++) diff |= a[i] ^ b[i];
  return diff == 0;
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

// The connection: its session key, and the tagged messages so far each way
static psa_key_id_t br_session;
static uint32_t br_count_in, br_count_out;

static bool br_handshake(int s) {
  uint8_t hello[26] = { 'A', 'C', 'B', '2', 0, 0 }, in[48], nonces[32], mac[32], reply[33];
  br_put16(hello + 6, 500);
  br_put16(hello + 8, ccPrefix);
  esp_fill_random(hello + 10, 16);                 // the radio is on: true random numbers
  if (!br_send_all(s, hello, sizeof(hello)) || !br_read_all(s, in, sizeof(in)) || !wifi_pass[0]) return false;
  memcpy(nonces, hello + 10, 16);
  memcpy(nonces + 16, in, 16);
  psa_key_id_t pass;
  if (!br_key(wifi_pass, strlen(wifi_pass), &pass)) return false;
  bool ok = br_hmac(pass, "app", 3, nonces, 32, mac);
  if (ok && !br_same(mac, in + 16, 32)) {
    psa_destroy_key(pass);
    vTaskDelay(pdMS_TO_TICKS(1000));               // slows down guessing
    br_send_all(s, (const uint8_t *)"N", 1);
    return false;
  }
  reply[0] = 'O';
  ok = ok && br_hmac(pass, "gauge", 5, nonces, 32, reply + 1) && br_hmac(pass, "key", 3, nonces, 32, mac);
  psa_destroy_key(pass);
  if (!ok || !br_key(mac, 32, &br_session)) return false;
  br_count_in = br_count_out = 0;
  if (br_send_all(s, reply, sizeof(reply))) return true;
  psa_destroy_key(br_session);
  return false;
}

static bool br_tag(char dir, uint32_t count, const uint8_t head[3], const uint8_t *payload, size_t n, uint8_t out[32]) {
  uint8_t a[8] = { (uint8_t)dir };
  br_put32(a + 1, count);
  memcpy(a + 5, head, 3);
  return br_hmac(br_session, a, sizeof(a), payload, n, out);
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

// "Where are you?" from a computer that doesn't know the gauge's address
static int br_udp = -1;
static void br_find_me() {
  uint8_t d[13], r[12 + sizeof(wifi_ssid)] = { 'A', 'C', 'B', '!' };
  struct sockaddr_in a;
  socklen_t al = sizeof(a);
  if (br_udp < 0 || recvfrom(br_udp, d, sizeof(d), MSG_DONTWAIT, (struct sockaddr *)&a, &al) != 12 || memcmp(d, "ACB?", 4)) return;
  memcpy(r + 4, d + 4, 8);
  const size_t n = strlen(wifi_ssid);
  memcpy(r + 12, wifi_ssid, n);
  sendto(br_udp, r, 12 + n, MSG_DONTWAIT, (struct sockaddr *)&a, al);
}

static bool br_active() { return br_want && wifi_state == WIFI_T_ON; }

// ---- a request under way ----------------------------------------------------------
enum BrStatus : uint8_t { BR_OK, BR_REFUSED, BR_NOT_TAKEN, BR_NO_ANSWER };   // NOT_TAKEN: the device never got it
enum BrStep : uint8_t { BR_IDLE, BR_WAKING, BR_WAIT_FC, BR_SENDING, BR_WAIT_ANSWER, BR_RECEIVING, BR_LOCAL, BR_FINDING };
static struct {
  BrStep step;
  bool find;                                       // 'D', not 'Q'
  uint8_t tries, seq, bs, bs_left;
  uint16_t id, node, timeout;
  uint32_t len, pos;                               // of the request, then of the response
  uint32_t since, gap_us, next_us;
} br_rq;
static int      br_sock = -1;
static bool     br_broken = false;                 // an answer couldn't be sent: the connection ends
static uint32_t br_woken_ms = 0;
static bool     br_woken = false;

static void br_answer(uint16_t id, BrStatus st, const void *d, uint32_t n) {
  // The payload is in two pieces (this head and d), so the head goes in front of d: resp is only ever sent from its start
  static uint8_t text[3 + 160];
  uint8_t head[3], mac[32];
  const uint32_t len = 3 + n;
  uint8_t *p = text;
  if (d == br_mem->resp) { memmove(br_mem->resp + 3, br_mem->resp, n); p = br_mem->resp; }
  else memcpy(text + 3, d, n);
  br_put16(p, id); p[2] = st;
  head[0] = 'A'; br_put16(head + 1, len);
  if (!br_tag('g', br_count_out++, head, p, len, mac) || !br_send_all(br_sock, head, 3) ||
      !br_send_all(br_sock, p, len) || !br_send_all(br_sock, mac, 16)) br_broken = true;
}
static void br_text(uint16_t id, BrStatus st, const char *t) { br_answer(id, st, t, strlen(t)); }   // our own texts: under 160

static void br_finish(BrStatus st, const char *t) {
  br_tap = -1;
  br_rq.step = BR_IDLE;
  br_text(br_rq.id, st, t);
}
static void br_done(uint32_t n) {
  br_tap = -1;
  br_rq.step = BR_IDLE;
  br_answer(br_rq.id, BR_OK, br_mem->resp, n);
}

static bool br_moving() { return current_speed_x10 >= BR_MOVING; }
static const char BR_MOVING_TEXT[] = "the car is moving: over Wi-Fi this only works parked";

static uint32_t br_id(uint8_t fn, uint16_t node) { return ((uint32_t)ccPrefix << 16) | ((uint32_t)fn << 12) | node; }

// Opens the CANisolator's filter for our frames (docs/PROTOCOL.md): the only 11-bit frame the bridge can send
static bool br_wake() {
  static const uint8_t WAKE[8] = { 0xD1, 1, 'W', 'A', 'K', 'E', 0, 0 };
  twai_message_t m = {};
  m.identifier = 0x7FE;
  m.data_length_code = 8;
  memcpy(m.data, WAKE, 8);
  if (can_transmit(&m, pdMS_TO_TICKS(20)) != ESP_OK) return false;
  bridge_frame(m);
  br_woken = true;
  br_woken_ms = millis();
  return true;
}

static void br_rx_clear() {
  portENTER_CRITICAL(&br_mux);
  br_rx_tail = br_rx_head;
  portEXIT_CRITICAL(&br_mux);
}

static const char BR_BUS_TEXT[] = "the gauge couldn't send on the CAN bus";

// The request's first frame (all of it, up to 7 bytes)
static void br_first() {
  uint8_t d[8];
  uint32_t k;
  const uint32_t n = br_rq.len, now = millis();
  if (n <= 7) { d[0] = n; k = 1; }
  else if (n <= 4095) { d[0] = 0x10 | (n >> 8); d[1] = n; k = 2; }
  else { d[0] = 0x10; d[1] = 0; d[2] = n >> 24; d[3] = n >> 16; d[4] = n >> 8; d[5] = n; k = 6; }
  const uint32_t c = n < 8 - k ? n : 8 - k;
  memcpy(d + k, br_mem->req, c);
  br_rx_clear();
  br_tap = br_rq.node;
  if (!ccFrame(br_id(2, br_rq.node), d, k + c)) { br_finish(BR_NO_ANSWER, BR_BUS_TEXT); return; }
  br_rq.pos = c;
  br_rq.seq = 1;
  br_rq.since = now;
  br_rq.step = n <= 7 ? BR_WAIT_ANSWER : BR_WAIT_FC;
}

static void br_discover() {
  static const uint8_t d[8] = { 0xD1, CC_PROTO };
  br_tap = 0x1000;                                 // no node: only the 'here I am's
  if (!ccFrame(br_id(0, 0), d, 8)) { br_finish(BR_NO_ANSWER, BR_BUS_TEXT); return; }
  br_rq.since = millis();
  br_rq.step = BR_FINDING;
}

static void br_add_device(uint16_t node, const uint8_t *here) {
  for (uint32_t i = 0; i < br_rq.len; i += 10) if (br_get16(br_mem->resp + i) == node) return;
  if (br_rq.len >= 10 * 64) return;
  br_put16(br_mem->resp + br_rq.len, node);
  memcpy(br_mem->resp + br_rq.len + 2, here, 8);
  br_rq.len += 10;
}

// A 'D' or 'Q' from the computer (its tag is good)
static void br_start(bool find, const uint8_t *p, uint32_t n) {
  const uint16_t id = br_get16(p);
  if (br_rq.step != BR_IDLE) { br_text(id, BR_REFUSED, "busy with the previous request"); return; }
  br_rq = {};
  br_rq.id = id;
  br_rq.find = find;
  if (br_moving()) { br_finish(BR_REFUSED, BR_MOVING_TEXT); return; }
  // The gauge's own update over this Wi-Fi: only its next steps. It stays ours if the connection drops and comes back.
  static bool own_update = false;
  const bool update_step = !find && n > 7 && p[6] == 'U' && (br_get16(p + 4) & 0xFFF) == ccNode;
  if (!cc_ota_active) own_update = update_step && p[7] == 'b';
  if (cc_ota_restarting || (cc_ota_active && !(own_update && update_step))) {
    br_finish(BR_REFUSED, "a firmware update is running on the gauge");
    return;
  }
  br_requests++;
  const uint32_t now = millis();
  if (find) {
    const uint8_t me[8] = { CC_TYPE, CC_PROTO, ccMac[0], ccMac[1], ccMac[2], ccMac[3], ccMac[4], ccMac[5] };
    br_add_device(ccNode, me);                     // the gauge doesn't hear its own frames
    br_rx_clear();
  } else {
    br_rq.timeout = br_get16(p + 2);
    if (br_rq.timeout > 15000) br_rq.timeout = 15000;
    br_rq.node = br_get16(p + 4) & 0xFFF;
    br_rq.len = n - 6;
    memcpy(br_mem->req, p + 6, br_rq.len);
    if (br_mem->req[0] != 'I' && br_mem->req[0] != 'C' && br_mem->req[0] != 'U') { br_finish(BR_REFUSED, "unknown request"); return; }
    br_rq.since = now;
    if (br_rq.node == ccNode) {
      if (cc_local_start(br_mem->req, br_rq.len, (char *)br_mem->resp, BR_RESP_MAX - 3)) br_rq.step = BR_LOCAL;
      else br_finish(BR_REFUSED, "the gauge is busy");
      return;
    }
    if (br_woken && now - br_woken_ms < 30000) { br_first(); return; }
  }
  if (!br_wake()) { br_finish(BR_NO_ANSWER, BR_BUS_TEXT); return; }
  br_rq.since = now;
  br_rq.step = BR_WAKING;
}

static void br_on_frame(const BrFrame &f, uint32_t now) {
  const uint8_t n = f.flags & 0x0F, fn = (f.id >> 12) & 0x0F;
  const uint8_t *d = f.d;
  if (fn == 1) {
    if (br_rq.step == BR_FINDING && n == 8) br_add_device(f.id & 0xFFF, d);
    return;
  }
  if (!n || br_rq.find) return;
  const uint8_t pci = d[0] >> 4;
  if (br_rq.step == BR_WAIT_FC && pci == 3 && n >= 3) {
    const uint8_t fs = d[0] & 0x0F, st = d[2];
    if (fs == 1) { br_rq.since = now; return; }
    if (fs != 0) { br_finish(BR_REFUSED, "the device can't take a message this long"); return; }
    br_rq.bs = br_rq.bs_left = d[1];
    br_rq.gap_us = st <= 0x7F ? st * 1000u : (st >= 0xF1 && st <= 0xF9) ? (st - 0xF0) * 100u : 127000u;
    br_rq.next_us = micros();
    br_rq.since = now;
    br_rq.step = BR_SENDING;
  } else if (br_rq.step == BR_WAIT_ANSWER && pci == 0) {
    const uint8_t k = d[0] & 0x0F;
    if (!k || k > n - 1) return;
    memcpy(br_mem->resp, d + 1, k);
    br_done(k);
  } else if (br_rq.step == BR_WAIT_ANSWER && pci == 1 && n == 8) {
    uint32_t len = ((uint32_t)(d[0] & 0x0F) << 8) | d[1], k = 2;
    if (!len) { len = ((uint32_t)d[2] << 24) | ((uint32_t)d[3] << 16) | ((uint32_t)d[4] << 8) | d[5]; k = 6; }
    const bool fits = len >= 8 && len <= BR_RESP_MAX - 3;
    const uint8_t fc[3] = { (uint8_t)(fits ? 0x30 : 0x32), 0, 1 };             // 1 ms apart, as the app asks
    if (!ccFrame(br_id(2, br_rq.node), fc, 3)) { br_finish(BR_NO_ANSWER, BR_BUS_TEXT); return; }
    if (!fits) { br_finish(BR_NO_ANSWER, "the response is too long"); return; }
    memcpy(br_mem->resp, d + k, 8 - k);
    br_rq.len = len; br_rq.pos = 8 - k; br_rq.seq = 1; br_rq.since = now;
    br_rq.step = BR_RECEIVING;
  } else if (br_rq.step == BR_RECEIVING && pci == 2) {
    uint32_t k = br_rq.len - br_rq.pos;
    if (k > 7) k = 7;
    if ((d[0] & 0x0F) != (br_rq.seq & 0x0F) || k > (uint32_t)(n - 1)) { br_finish(BR_NO_ANSWER, "response frame out of order"); return; }
    memcpy(br_mem->resp + br_rq.pos, d + 1, k);
    br_rq.pos += k; br_rq.seq++; br_rq.since = now;
    if (br_rq.pos >= br_rq.len) br_done(br_rq.len);
  }
}

static void br_request_tick() {
  if (br_rq.step == BR_IDLE) return;
  BrFrame f;
  while (br_rq.step != BR_IDLE && br_rx_pop(&f)) br_on_frame(f, millis());
  const uint32_t now = millis(), waited = now - br_rq.since;
  if ((br_rq.step == BR_WAKING || br_rq.step == BR_WAIT_FC || br_rq.step == BR_SENDING) && br_moving()) {
    br_finish(BR_REFUSED, BR_MOVING_TEXT);         // it drove off: no more frames
    return;
  }
  switch (br_rq.step) {
    case BR_WAKING:
      if (waited >= 20) { if (br_rq.find) br_discover(); else br_first(); }
      break;
    case BR_FINDING:                               // twice: a frame can be lost
      if (waited < 300) break;
      if (++br_rq.tries < 2 && !br_moving()) br_discover();
      else br_done(br_rq.len);
      break;
    case BR_WAIT_FC:
      if (waited < CC_TIMEOUT_MS) break;
      if (br_rq.pos > 7) { br_finish(BR_NO_ANSWER, "the device stopped taking the request"); break; }
      if (br_rq.tries++) { br_finish(BR_NOT_TAKEN, "no flow control from the device"); break; }
      if (!br_wake()) { br_finish(BR_NO_ANSWER, BR_BUS_TEXT); break; }      // it never got it: once more
      br_rq.since = now;
      br_rq.step = BR_WAKING;
      break;
    case BR_SENDING:
      if (waited > CC_TIMEOUT_MS) { br_finish(BR_NO_ANSWER, BR_BUS_TEXT); break; }
      // Firmware blocks go 0.5 ms apart, and this runs once a ms: a second frame after a short wait here
      for (int i = 0; i < 2 && br_rq.step == BR_SENDING; i++) {
        const int32_t early = (int32_t)(br_rq.next_us - micros());
        if (early > (i ? 600 : 0)) break;
        if (early > 0) delayMicroseconds(early);
        uint8_t d[8] = { (uint8_t)(0x20 | (br_rq.seq & 0x0F)) };
        uint32_t k = br_rq.len - br_rq.pos;
        if (k > 7) k = 7;
        memcpy(d + 1, br_mem->req + br_rq.pos, k);
        if (!ccFrame(br_id(2, br_rq.node), d, 1 + k, 0)) break;                // the driver's queue is full: next pass
        br_rq.pos += k; br_rq.seq++; br_rq.since = now;
        br_rq.next_us = micros() + br_rq.gap_us;
        if (br_rq.pos >= br_rq.len) br_rq.step = BR_WAIT_ANSWER;
        else if (br_rq.bs && --br_rq.bs_left == 0) br_rq.step = BR_WAIT_FC;
      }
      break;
    case BR_WAIT_ANSWER:
      if (waited > br_rq.timeout) br_finish(BR_NO_ANSWER, "no response");
      break;
    case BR_RECEIVING:
      if (waited > CC_TIMEOUT_MS) br_finish(BR_NO_ANSWER, "response cut short");
      break;
    case BR_LOCAL: {
      uint32_t n;
      if (cc_local_done(&n)) br_done(n);
      else if (waited > br_rq.timeout && cc_local_cancel()) br_finish(BR_NO_ANSWER, "the gauge is busy");
      break;
    }
    default: break;
  }
}

// ---- the connection ---------------------------------------------------------------
// Takes what has arrived. False: the connection is over (closed, or not our protocol).
static bool br_receive(int s, uint32_t *have, uint32_t *heard) {
  uint8_t *in = br_mem->in;
  for (;;) {
    uint32_t need = 3, n = 0;
    if (*have >= 3) {
      n = br_get16(in + 1);
      if (n > 6 + BR_REQ_MAX) return false;
      need = 3 + n + 16;
    }
    if (*have < need) {
      const int k = recv(s, in + *have, need - *have, MSG_DONTWAIT);
      if (k == 0) return false;
      if (k < 0) return errno == EAGAIN || errno == EWOULDBLOCK;
      *have += k;
      continue;
    }
    uint8_t mac[32];
    if (!br_tag('c', br_count_in++, in, in + 3, n, mac) || !br_same(mac, in + 3 + n, 16)) return false;
    *heard = millis();
    *have = 0;
    const uint8_t *p = in + 3;
    if (in[0] == 'L' && n == 1) {
      portENTER_CRITICAL(&br_mux);
      if (p[0] && !br_streaming) br_head = br_tail = br_total = br_dropped = 0;
      portEXIT_CRITICAL(&br_mux);
      br_streaming = p[0] != 0;
    } else if (in[0] == 'D' && n == 2) br_start(true, p, n);
    else if (in[0] == 'Q' && n > 6) br_start(false, p, n);
    else if (in[0] != 'K') return false;
  }
}

static void br_serve(int ls, int s) {
  br_sock = s;
  br_broken = false;
  br_rq = {};
  br_connected = true;
  uint32_t have = 0, heard = millis(), stats = heard, flushed = heard;
  bool behind = false;
  while (br_active() && !br_broken) {
    if (!br_receive(s, &have, &heard) || millis() - heard > BR_CLIENT_MS) break;
    br_refuse(ls);
    br_find_me();
    br_request_tick();

    const uint32_t now = millis();
    if (br_streaming && (behind || now - flushed >= BR_FLUSH_MS)) {
      flushed = now;
      uint32_t n = 0;
      BrFrame f;
      while (n + 17 <= BR_CHUNK && br_pop(&f)) {
        uint8_t *p = br_mem->out + 3 + n;
        const uint8_t len = f.flags & 0x0F;
        br_put32(p, f.id); br_put32(p + 4, f.us); p[8] = f.flags;
        memcpy(p + 9, f.d, len);
        n += 9 + len;
      }
      behind = n + 17 > BR_CHUNK;                  // straight on to the next piece
      if (n) {
        br_mem->out[0] = 'F'; br_put16(br_mem->out + 1, n);
        if (!br_send_all(s, br_mem->out, 3 + n)) break;
      }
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
    vTaskDelay(pdMS_TO_TICKS(br_rq.step != BR_IDLE || behind ? 1 : 5));
  }
  br_tap = -1;
  br_streaming = false;
  br_connected = false;
  // The gauge may still be running our request: it writes into resp, which the next connection uses
  uint32_t n;
  if (br_rq.step == BR_LOCAL) while (!cc_local_cancel() && !cc_local_done(&n)) vTaskDelay(pdMS_TO_TICKS(10));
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

static int br_listen_udp() {
  const int s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s < 0) return -1;
  struct sockaddr_in a = {};
  a.sin_family = AF_INET;
  a.sin_port = htons(BR_PORT);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (!bind(s, (struct sockaddr *)&a, sizeof(a))) return s;
  close(s);
  return -1;
}

static void br_task(void *arg) {
  int ls = -1;
  for (;;) {
    if (!br_active()) {
      if (ls >= 0) { close(ls); ls = -1; }
      if (br_udp >= 0) { close(br_udp); br_udp = -1; }
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (ls < 0 && (ls = br_listen()) < 0) { vTaskDelay(pdMS_TO_TICKS(1000)); continue; }
    if (br_udp < 0) br_udp = br_listen_udp();    // without it the computer needs the address
    br_find_me();
    struct sockaddr_in a;
    socklen_t al = sizeof(a);
    const int s = accept(ls, (struct sockaddr *)&a, &al);
    if (s < 0) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) & ~O_NONBLOCK);
    br_options(s);
    inet_ntop(AF_INET, &a.sin_addr, br_peer, sizeof(br_peer));
    if (br_handshake(s)) {
      Serial.printf("[bridge] %s connected\n", br_peer);
      br_serve(ls, s);
      psa_destroy_key(br_session);
      Serial.printf("[bridge] %s disconnected\n", br_peer);
    }
    close(s);
  }
}

// For the display loop (update_bridge_overlay).
enum BridgeWifi : uint8_t { BR_WIFI_STARTING, BR_WIFI_ON, BR_WIFI_FAILED };
bool bridge_on() { return br_want && wifi_want; }          // a radio that failed to start counts as off
bool bridge_connected() { return br_connected; }
BridgeWifi bridge_wifi() {
  return wifi_state == WIFI_T_ON ? BR_WIFI_ON : wifi_state == WIFI_T_FAILED && !wifi_want ? BR_WIFI_FAILED : BR_WIFI_STARTING;
}
bool bridge_home() { return wifi_at_home; }
const char *bridge_home_why() { return wifi_why; }
const char *bridge_password() { return wifi_pass; }        // of the gauge's own network
const char *bridge_network() {                             // display loop only, as the next
  static char name[24];
  if (!wifi_at_home) return wifi_ssid;
  wifi_screen_name(name, sizeof(name), wifi_home_get().ssid);
  return name;
}
const char *bridge_address() {
  static char ip[16];
  wifi_ip_text(ip);
  return ip;
}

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
    if (!br_mem) br_mem = (BrMem *)heap_caps_malloc(sizeof(BrMem), MALLOC_CAP_SPIRAM);
    if (!br_mem) { out.println("bridge: not enough memory"); return; }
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
    out.printf("bridge: on, port %u. %s\n", (unsigned)BR_PORT,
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
  else if (!br_connected) out.printf("bridge: on, waiting for a computer, Wi-Fi %s\n", WIFI_STATE_NAMES[wifi_state]);
  else out.printf("bridge: on, %s connected\n", br_peer);
  if (br_mem) out.printf("  %lu requests since the start; streaming %s, %lu frames, %lu dropped\n", (unsigned long)br_requests,
                         br_streaming ? "on" : "off", (unsigned long)t, (unsigned long)x);
  if (br_task_handle) out.printf("  stack never used: bridge %u bytes, radio %u; internal RAM free %u, largest block %u\n",
                                 (unsigned)uxTaskGetStackHighWaterMark(br_task_handle),
                                 wifi_task_handle ? (unsigned)uxTaskGetStackHighWaterMark(wifi_task_handle) : 0u,
                                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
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
