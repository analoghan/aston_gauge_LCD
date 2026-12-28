// ---------------------------------------------------------------------------
// Configuration and firmware updates over CAN (AstoCAN protocol, version 1)
// ---------------------------------------------------------------------------
// The AstoCAN Config app (github.com/analoghan/AstoCAN-Config, docs/PROTOCOL.md)
// finds the gauge on the chassis bus and sends it command lines (the same ones
// the USB console takes) or a new firmware image. All frames are 29-bit:
//   bits 28..16 prefix (default 0x1FFA), 15..12 function, 11..0 node address
//   function 0 discover (app -> all), 1 here I am (gauge -> app),
//            2 request (app -> gauge), 3 response (gauge -> app)
// Requests and responses are ISO-TP (ISO 15765-2) messages; the first byte is
// the service: 'C' command line -> 'R' + its output, 'I' -> 'I' + info JSON,
// 'U' firmware update -> 'U' + JSON, 'E' + text: refused.
//
// Threads: receive_can_task() hands our frames to ccRxQ (cc_from_rx); the
// "CanConf" task (cc_task, core 0) runs the protocol, the commands and the flash
// writes, and transmits its own frames. So the display loop never waits on it.
// The display loop only reads cc_ota_* to show "Updating firmware" on screen.
// Same design and update steps as the Aston CAN BCM's CanConf.h.
// Included from Ultimate_Gauge_Board_AST_Animated_V2.ino.

#include "esp_ota_ops.h"
#include "esp_rom_crc.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "esp_heap_caps.h"
#include "psa/crypto.h"
#include <StreamString.h>

void command(char *line, Print &out);              // the .ino: the console commands
extern "C" const char FW_TAG[];
extern volatile bool can_initiated;
void request_save();
void bridge_frame(const twai_message_t &m);        // Bridge.h: the frames for a computer listening over Wi-Fi

static const uint8_t  CC_PROTO      = 1;
static const uint8_t  CC_TYPE       = 3;          // 1 CANisolator, 2 Aston CAN BCM, 3 gauge (dash)
static const uint16_t CC_DEF_PREFIX = 0x1FFA;
static const uint32_t CC_TIMEOUT_MS = 1000;       // ISO-TP N_Bs / N_Cr
static const uint8_t  CC_STMIN      = 1;          // gap we ask the app for between its frames, ms
static const uint8_t  CC_STMIN_UPDATE = 0xF5;     // 0.5 ms for firmware blocks
static const uint8_t  CC_PAD        = 0xCC;
static const uint32_t CC_PROBATION_MS = 120000;   // after an update over CAN: no confirm by then = restart = rollback
static const uint32_t CC_PROBATION_WIFI_MS = 300000;   // the same over Wi-Fi: the computer has to join the network again
static const uint32_t FW_CONFIRM_MS = 10000;      // any other new firmware confirms itself after this long

struct CcFrame { uint32_t id; uint8_t len; uint8_t d[8]; };
static QueueHandle_t ccRxQ = nullptr;
static SemaphoreHandle_t cmd_mutex = nullptr;     // one command at a time (CAN and USB)

static bool     ccOn = true;                      // NVS namespace "cc": "on", "pfx", "node", "prob"
static volatile uint16_t ccPrefix = CC_DEF_PREFIX;
static uint16_t ccNode = 0, ccNodeAuto = 0;
static uint8_t  ccMac[6];
static uint32_t ccReq = 0, ccResp = 0, ccErr = 0, ccRxLost = 0;
static bool     fwPendingVerify = false, ccProbation = false;
static uint32_t ccProbationMs = CC_PROBATION_MS;  // "prob" in NVS: 1 = updated over CAN, 2 = over Wi-Fi
static uint32_t ccRestartAt = 0;

// For the display loop: an update is being received (and how far), or the gauge is about to restart into it.
volatile bool    cc_ota_active = false, cc_ota_restarting = false;
volatile uint8_t cc_ota_pct = 0;

static inline uint32_t ccId(uint8_t fn) { return ((uint32_t)ccPrefix << 16) | ((uint32_t)fn << 12) | ccNode; }

// receive_can_task(): true if the frame is ours (then it's queued, and the caller ignores it).
bool cc_from_rx(const twai_message_t &m) {
  if (!m.extd || (m.identifier >> 16) != ccPrefix) return false;
  if (!ccRxQ || !ccOn) return true;
  CcFrame c; c.id = m.identifier; c.len = m.data_length_code > 8 ? 8 : m.data_length_code;
  memcpy(c.d, m.data, c.len);
  if (xQueueSend(ccRxQ, &c, 0) != pdTRUE) ccRxLost++;
  return true;
}

static bool ccPut(const char *key, uint32_t v) {
  Preferences p;
  if (!p.begin("cc", false)) return false;
  const bool ok = p.putULong(key, v) == sizeof(uint32_t);
  p.end();
  return ok;
}

// setup(), before the CAN tasks start.
// The other app slot's firmware version (below, with the update steps)
static char ccOtherVer[16] = "";
static volatile bool ccOtherKnown = false;        // the boot scan has finished (or an update step set it)
static void ccOtherStart();

void cc_load() {
  // A 4 KB block is 586 frames; the task empties it every ms. The frames are in PSRAM (4 KB of scarce internal RAM
  // saved); only tasks use this queue, never an interrupt.
  static StaticQueue_t q;
  uint8_t *frames = (uint8_t *)heap_caps_malloc(256 * sizeof(CcFrame), MALLOC_CAP_SPIRAM);
  ccRxQ = frames ? xQueueCreateStatic(256, sizeof(CcFrame), frames, &q) : xQueueCreate(256, sizeof(CcFrame));
  cmd_mutex = xSemaphoreCreateMutex();
  esp_efuse_mac_get_default(ccMac);
  ccNodeAuto = esp_rom_crc32_le(0, ccMac, 6) & 0xFFF;
  ccNode = ccNodeAuto;
  Preferences p;
  p.begin("cc", true);
  ccOn = p.getULong("on", 1) != 0;
  const uint32_t pf = p.getULong("pfx", CC_DEF_PREFIX); if (pf <= 0x1FFF) ccPrefix = pf;
  const uint32_t nd = p.getULong("node", 0xFFFFFFFF);   if (nd <= 0xFFF) ccNode = nd;
  const uint32_t prob = p.getULong("prob", 0);
  if (prob == 2) ccProbationMs = CC_PROBATION_WIFI_MS;
  p.end();
  esp_ota_img_states_t st;
  const esp_partition_t *run = esp_ota_get_running_partition();
  fwPendingVerify = run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  if (prob && fwPendingVerify) ccProbation = true;          // started by 'U a': waits for the app's confirm
  else if (prob) ccPut("prob", 0);
  Serial.printf("[can] config over CAN %s, prefix 0x%04X, node %u%s\n", ccOn ? "on" : "off", ccPrefix, ccNode,
                ccProbation ? ", new firmware on trial (waiting for the app's confirm)" : "");
  ccOtherStart();                                 // the other slot's version, in the background
}

// Run a command line with the console lock held.
void run_command(char *line, Print &out) {
  if (cmd_mutex) xSemaphoreTake(cmd_mutex, portMAX_DELAY);
  command(line, out);
  if (cmd_mutex) xSemaphoreGive(cmd_mutex);
}

// ---- sending --------------------------------------------------------------
static char     ccSmall[320];
static const char *ccTxBuf = nullptr;
static uint32_t ccTxLen = 0, ccTxPos = 0;
static uint8_t  ccTxSeq = 0, ccTxBs = 0, ccTxBsLeft = 0;
static uint32_t ccTxGapUs = 1000, ccTxNextUs = 0, ccTxWaitSince = 0;
static bool     ccTxBusy = false, ccTxWaitFc = false;

// One frame to the driver's transmit queue. wait_ms 0: give up at once if it's full (the caller retries).
static bool ccFrame(uint32_t id, const uint8_t *d, uint8_t n, uint32_t wait_ms = 20) {
  twai_message_t m = {};
  m.extd = 1; m.identifier = id; m.data_length_code = 8;
  memcpy(m.data, d, n);
  for (uint8_t i = n; i < 8; i++) m.data[i] = CC_PAD;
  if (can_transmit(&m, pdMS_TO_TICKS(wait_ms)) != ESP_OK) return false;
  bridge_frame(m);
  return true;
}

// A request from the Wi-Fi bridge for the gauge itself: cc_task runs it like one from the bus, and its response goes
// to the bridge's buffer instead of the bus.
enum : uint8_t { CC_LOCAL_NONE, CC_LOCAL_WAITING, CC_LOCAL_RUNNING, CC_LOCAL_DONE };
static volatile uint8_t ccLocalStep = CC_LOCAL_NONE;
static const uint8_t *ccLocalReq = nullptr;
static char     *ccLocalOut = nullptr;
static uint32_t  ccLocalReqLen = 0, ccLocalMax = 0, ccLocalLen = 0;
static portMUX_TYPE ccLocalMux = portMUX_INITIALIZER_UNLOCKED;

static bool ccLocalMove(uint8_t from, uint8_t to) {
  portENTER_CRITICAL(&ccLocalMux);
  const bool ok = ccLocalStep == from;
  if (ok) ccLocalStep = to;
  portEXIT_CRITICAL(&ccLocalMux);
  return ok;
}

// The request being run came from the bridge
static bool ccOverWifi() { return ccLocalStep == CC_LOCAL_RUNNING; }

static void ccSend(const char *buf, uint32_t len) {
  ccResp++;
  if (ccOverWifi()) {
    ccLocalLen = len < ccLocalMax ? len : ccLocalMax;
    memcpy(ccLocalOut, buf, ccLocalLen);
    return;
  }
  ccTxBusy = false;
  if (len <= 7) {
    uint8_t d[8] = { (uint8_t)len };
    memcpy(d + 1, buf, len);
    if (!ccFrame(ccId(3), d, 1 + len)) ccErr++;
    return;
  }
  uint8_t d[8], k;
  if (len <= 4095) { d[0] = 0x10 | (len >> 8); d[1] = len & 0xFF; k = 2; }
  else { d[0] = 0x10; d[1] = 0; d[2] = len >> 24; d[3] = len >> 16; d[4] = len >> 8; d[5] = len; k = 6; }
  memcpy(d + k, buf, 8 - k);
  if (!ccFrame(ccId(3), d, 8)) { ccErr++; return; }
  ccTxBuf = buf; ccTxLen = len; ccTxPos = 8 - k; ccTxSeq = 1;
  ccTxBusy = true; ccTxWaitFc = true; ccTxWaitSince = millis();
}

static void ccSendText(char svc, const char *text) {
  const int n = snprintf(ccSmall, sizeof(ccSmall), "%c%s", svc, text);
  if (n > 0) ccSend(ccSmall, (uint32_t)n < sizeof(ccSmall) ? (uint32_t)n : sizeof(ccSmall) - 1);
}

static void ccOnFlowControl(const uint8_t *d) {
  if (!ccTxBusy || !ccTxWaitFc) return;
  const uint8_t fs = d[0] & 0x0F;
  if (fs == 1) { ccTxWaitSince = millis(); return; }
  if (fs != 0) { ccTxBusy = false; ccErr++; return; }
  ccTxBs = d[1]; ccTxBsLeft = d[1];
  const uint8_t st = d[2];
  ccTxGapUs = st <= 0x7F ? st * 1000u : (st >= 0xF1 && st <= 0xF9) ? (st - 0xF0) * 100u : 127000u;
  ccTxWaitFc = false;
  ccTxNextUs = micros();
}

static void ccTxService() {
  if (!ccTxBusy) return;
  if (ccTxWaitFc) {
    if (millis() - ccTxWaitSince > CC_TIMEOUT_MS) { ccTxBusy = false; ccErr++; }
    return;
  }
  while (ccTxBusy && (int32_t)(micros() - ccTxNextUs) >= 0) {
    uint8_t d[8] = { (uint8_t)(0x20 | (ccTxSeq & 0x0F)) };
    uint32_t n = ccTxLen - ccTxPos; if (n > 7) n = 7;
    memcpy(d + 1, ccTxBuf + ccTxPos, n);
    if (!ccFrame(ccId(3), d, 1 + n, 0)) return;   // driver queue full: next pass
    ccTxPos += n; ccTxSeq++;
    ccTxNextUs = micros() + ccTxGapUs;
    if (ccTxPos >= ccTxLen) { ccTxBusy = false; return; }
    if (ccTxBs && --ccTxBsLeft == 0) { ccTxWaitFc = true; ccTxWaitSince = millis(); return; }
  }
}

// ---- requests -------------------------------------------------------------
static char     ccRx[4200];
static uint32_t ccRxLen = 0, ccRxPos = 0, ccRxMs = 0;
static uint8_t  ccRxSeq = 0;
static bool     ccRxBusy = false;

static void ccFlowControl(uint8_t st) {
  const uint8_t d[3] = { 0x30, 0, st };
  ccFrame(ccId(3), d, 3);
}

static void ccInfo() {
  const esp_partition_t *nxt = esp_ota_get_next_update_partition(nullptr);
  const esp_partition_t *last = esp_ota_get_last_invalid_partition();
  const int n = snprintf(ccSmall, sizeof(ccSmall),
      "I{\"type\":\"Aston Gauge\",\"hw\":\"%02X%02X%02X%02X%02X%02X\",\"name\":\"\",\"fw\":\"%s\",\"tag\":\"%s\",\"proto\":%u,\"node\":%u,"
      "\"slot\":\"%s\",\"slotMax\":%lu,\"pendingConfirm\":%u,\"probation\":%lu,\"rolledBack\":%u,\"other\":\"%s\",\"otherFw\":\"%s\",\"otherKnown\":%u}",
      ccMac[0], ccMac[1], ccMac[2], ccMac[3], ccMac[4], ccMac[5], FW_VERSION_STR, FW_TAG, CC_PROTO, ccNode,
      esp_ota_get_running_partition()->label, nxt ? (unsigned long)nxt->size : 0UL, fwPendingVerify,
      ccProbation && millis() < ccProbationMs ? (unsigned long)((ccProbationMs - millis()) / 1000) : 0UL,
      last != nullptr, nxt ? nxt->label : "", ccOtherVer, (unsigned)ccOtherKnown);
  if (n > 0) ccSend(ccSmall, (uint32_t)n < sizeof(ccSmall) ? (uint32_t)n : sizeof(ccSmall) - 1);
}

// Output of a command run from CAN (sent as one message).
static StreamString ccOut;

static void ccCommand() {
  const uint32_t n = ccRxLen - 1;
  if (n == 0 || n > 150) { ccSendText('E', "command missing or too long"); return; }
  char line[160];
  memcpy(line, ccRx + 1, n);
  line[n] = 0;
  for (uint32_t i = 0; i < n; i++) if (line[i] == '\r' || line[i] == '\n') line[i] = ' ';
  Serial.printf("[can] %s\n", line);
  ccOut.remove(0); ccOut.print('R');
  run_command(line, ccOut);
  if (ccOut.length() > 16384) { ccSendText('E', "response too long"); return; }
  ccSend(ccOut.c_str(), ccOut.length());
}

// ---- firmware update ('U'), same steps as the CANisolator and the BCM --------
//   U b <size:4> <sha256:32> | U d <offset:4> <crc32:4> <data> | U e | U a | U c | U x | U r (other slot)
static esp_ota_handle_t ccOtaHandle = 0;
static const esp_partition_t *ccOtaPart = nullptr;
static bool     ccOtaActive = false, ccOtaReady = false;
static uint32_t ccOtaSize = 0, ccOtaWritten = 0, ccOtaLastMs = 0;
static psa_hash_operation_t ccSha = PSA_HASH_OPERATION_INIT;
static uint8_t  ccShaWant[32];
static const char CC_TAG_PREFIX[] = "ASTONGAUGE-FW:AstonGauge:";
static const char CC_HW_PREFIX[]  = "ASTONGAUGE-HW:";

static inline uint32_t ccBe32(const char *p) {
  const uint8_t *u = (const uint8_t *)p;
  return ((uint32_t)u[0] << 24) | ((uint32_t)u[1] << 16) | ((uint32_t)u[2] << 8) | u[3];
}

// Finds a tag ("<prefix><text>:") in an image fed to it in pieces; ver is the text after the prefix.
struct CcTag { uint8_t pos, len; bool found; char ver[16]; };
static void ccTagFeed(CcTag &t, const uint8_t *d, size_t n, const char *prefix = CC_TAG_PREFIX) {
  const uint8_t L = strlen(prefix);
  for (size_t i = 0; i < n && !t.found; i++) {
    const char ch = (char)d[i];
    if (t.pos < L) {
      if (ch == prefix[t.pos]) t.pos++;
      else t.pos = (ch == prefix[0]) ? 1 : 0;
    } else if (ch == ':' && t.len) { t.ver[t.len] = 0; t.found = true; }
    else if (t.len < sizeof(t.ver) - 1 && ((ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || (ch >= 'a' && ch <= 'z'))) t.ver[t.len++] = ch;
    else { t.pos = (ch == prefix[0]) ? 1 : 0; t.len = 0; }
  }
}

static CcTag ccFwTag, ccHwTag;                     // of the image being received

// The image is for this board: it names this one, or, on the original board, none (GaugeBoard.h).
static bool ccHwMatches() {
#if GAUGE_BOARD == GAUGE_BOARD_ORIGINAL
  return !ccHwTag.found;
#else
  // Read from HW_TAG itself, through a volatile pointer: the linker drops the tag from the image if nothing uses it
  const char *volatile tag = HW_TAG;
  const char *id = tag + sizeof(CC_HW_PREFIX) - 1;
  const size_t n = strlen(ccHwTag.ver);
  return ccHwTag.found && !strncmp(id, ccHwTag.ver, n) && !strcmp(id + n, ":");
#endif
}

// ---- the firmware in the other app slot ('U r') --------------------------------------------------------------------
// After an update the other slot holds the previous firmware. 'U r' starts it, on the same trial as a new one (the app
// confirms it), so the app can go back (or forward again) without a file. Its version comes from its firmware tag,
// found by a low-priority task at boot (reading through the flash cache: it never holds up CAN), and kept up to date
// by the update steps. 'I' reports it as "otherFw" ("" when the slot holds nothing this device can start).
// The other slot holds an image the bootloader would start (not marked invalid or aborted).
static bool ccOtherBootable(const esp_partition_t *p) {
  esp_app_desc_t desc;
  if (!p || esp_ota_get_partition_description(p, &desc) != ESP_OK) return false;
  esp_ota_img_states_t st;
  return !(esp_ota_get_state_partition(p, &st) == ESP_OK && (st == ESP_OTA_IMG_INVALID || st == ESP_OTA_IMG_ABORTED));
}

// The version in the other slot's firmware tag, or "" (not this device's firmware, or nothing there).
static void ccOtherFind(char *out, size_t n) {
  out[0] = 0;
  const esp_partition_t *p = esp_ota_get_next_update_partition(nullptr);
  if (!ccOtherBootable(p)) return;
  CcTag t = {};
  const void *map = nullptr;
  esp_partition_mmap_handle_t h;
  if (esp_partition_mmap(p, 0, p->size, ESP_PARTITION_MMAP_DATA, &map, &h) == ESP_OK) {
    const uint8_t *m = (const uint8_t *)map;
    for (uint32_t off = 0; off < p->size && !t.found; off += 4096) {
      ccTagFeed(t, m + off, p->size - off < 4096 ? p->size - off : 4096);
      if ((off & 0xFFFF) == 0) vTaskDelay(1);     // let everything else run
    }
    esp_partition_munmap(h);
  } else {
    static uint8_t buf[512];
    for (uint32_t off = 0; off < p->size && !t.found; off += sizeof(buf)) {
      if (esp_partition_read(p, off, buf, sizeof(buf)) != ESP_OK) break;
      ccTagFeed(t, buf, sizeof(buf));
      if ((off & 0x3FFF) == 0) vTaskDelay(1);
    }
  }
  if (t.found) strlcpy(out, t.ver, n);
}

static void ccOtherTask(void *) {
  char v[16];
  ccOtherFind(v, sizeof(v));
  if (!ccOtherKnown) { strlcpy(ccOtherVer, v, sizeof(ccOtherVer)); ccOtherKnown = true; }
  vTaskDelete(nullptr);
}

static void ccOtherStart() { xTaskCreate(ccOtherTask, "ccOther", 4096, nullptr, 1, nullptr); }

// An update step changed the other slot: v is what it holds now ("" = nothing to start).
static void ccOtherSet(const char *v) { strlcpy(ccOtherVer, v, sizeof(ccOtherVer)); ccOtherKnown = true; }

static void ccOtaAbort() {
  if (ccOtaActive) { esp_ota_abort(ccOtaHandle); psa_hash_abort(&ccSha); }
  ccOtaActive = false;
  cc_ota_active = false;
}

static void ccUpdate() {
  if (ccRxLen < 2) { ccSendText('E', "bad update request"); return; }
  const char op = ccRx[1];
  char *r = ccSmall;
  const size_t rn = sizeof(ccSmall);
  if (op == 'b') {
    if (ccRxLen != 2 + 4 + 32) { ccSendText('E', "bad begin"); return; }
    if (ccProbation) { ccSendText('E', "the new firmware is waiting for its confirm"); return; }
    const uint32_t size = ccBe32(ccRx + 2);
    ccOtaAbort();
    ccOtaReady = false;
    ccOtaPart = esp_ota_get_next_update_partition(nullptr);
    if (!ccOtaPart) { ccSendText('E', "no update slot: this gauge was flashed with a one-app partition scheme; flash it once by USB with \"8M with spiffs (3MB APP/1.5MB SPIFFS)\""); return; }
    if (size < 1024 || size > ccOtaPart->size) { ccSendText('E', "image size doesn't fit the update slot"); return; }
    psa_crypto_init();
    ccSha = psa_hash_operation_init();
    if (psa_hash_setup(&ccSha, PSA_ALG_SHA_256) != PSA_SUCCESS) { ccSendText('E', "SHA-256 unavailable"); return; }
    if (esp_ota_begin(ccOtaPart, OTA_WITH_SEQUENTIAL_WRITES, &ccOtaHandle) != ESP_OK) {
      psa_hash_abort(&ccSha); ccSendText('E', "could not start the update"); return;
    }
    memcpy(ccShaWant, ccRx + 6, 32);
    ccOtaActive = true; ccOtaSize = size; ccOtaWritten = 0; ccOtaLastMs = millis();
    ccFwTag = {}; ccHwTag = {};
    ccOtherSet("");                                // being overwritten
    cc_ota_pct = 0; cc_ota_active = true;
    Serial.printf("[can] firmware update, %lu bytes\n", (unsigned long)size);
    snprintf(r, rn, "U{\"ok\":1,\"slot\":\"%s\",\"max\":%lu,\"block\":4096}", ccOtaPart->label, (unsigned long)ccOtaPart->size);
    ccSend(r, strlen(r));
  } else if (op == 'd') {
    if (!ccOtaActive) { ccSendText('E', "no update in progress"); return; }
    if (ccRxLen < 2 + 8 + 1) { ccSendText('E', "bad block"); return; }
    const uint32_t off = ccBe32(ccRx + 2), crc = ccBe32(ccRx + 6);
    const uint8_t *d = (const uint8_t *)ccRx + 10;
    const uint32_t n = ccRxLen - 10;
    if (off != ccOtaWritten) { snprintf(r, rn, "U{\"ok\":0,\"at\":%lu,\"msg\":\"wrong offset\"}", (unsigned long)ccOtaWritten); ccSend(r, strlen(r)); return; }
    if (esp_rom_crc32_le(0, d, n) != crc) { snprintf(r, rn, "U{\"ok\":0,\"at\":%lu,\"msg\":\"block checksum mismatch\"}", (unsigned long)ccOtaWritten); ccSend(r, strlen(r)); return; }
    if (ccOtaWritten + n > ccOtaSize) { ccOtaAbort(); ccSendText('E', "more data than announced"); return; }
    const esp_err_t we = esp_ota_write(ccOtaHandle, d, n);
    if (we != ESP_OK) { ccOtaAbort(); ccSendText('E', we == ESP_ERR_OTA_VALIDATE_FAILED ? "not a valid firmware image for this chip" : "flash write failed"); return; }
    psa_hash_update(&ccSha, d, n);
    ccTagFeed(ccFwTag, d, n);
    ccTagFeed(ccHwTag, d, n, CC_HW_PREFIX);
    ccOtaWritten += n; ccOtaLastMs = millis();
    cc_ota_pct = (uint8_t)((uint64_t)ccOtaWritten * 100 / ccOtaSize);
    snprintf(r, rn, "U{\"ok\":1,\"at\":%lu}", (unsigned long)ccOtaWritten);
    ccSend(r, strlen(r));
  } else if (op == 'e') {
    if (!ccOtaActive) { ccSendText('E', "no update in progress"); return; }
    if (ccOtaWritten != ccOtaSize) { ccOtaAbort(); ccSendText('E', "image incomplete"); return; }
    uint8_t got[32]; size_t gl = 0;
    const bool shaOk = psa_hash_finish(&ccSha, got, sizeof(got), &gl) == PSA_SUCCESS && gl == 32 && !memcmp(got, ccShaWant, 32);
    if (!shaOk) { ccOtaAbort(); ccSendText('E', "SHA-256 mismatch: the image arrived damaged"); return; }
    if (!ccFwTag.found) { ccOtaAbort(); ccSendText('E', "not Aston Gauge firmware (no ASTONGAUGE-FW:AstonGauge tag)"); return; }
    if (!ccHwMatches()) { ccOtaAbort(); ccSendText('E', "this firmware is for a different gauge board (this one: " BOARD_NAME ")"); return; }
    ccOtaActive = false;
    const esp_err_t e = esp_ota_end(ccOtaHandle);
    cc_ota_active = false;
    if (e != ESP_OK) { ccSendText('E', e == ESP_ERR_OTA_VALIDATE_FAILED ? "not a valid firmware image for this chip" : "could not finish the update"); return; }
    if (esp_ota_set_boot_partition(ccOtaPart) != ESP_OK) { ccSendText('E', "could not select the new firmware"); return; }
    ccOtaReady = true;
    ccOtherSet(ccFwTag.ver);
    snprintf(r, rn, "U{\"ok\":1,\"ready\":1,\"version\":\"%s\"}", ccFwTag.ver);
    ccSend(r, strlen(r));
  } else if (op == 'a') {
    if (!ccOtaReady) { ccSendText('E', "no verified update to start"); return; }
    if (!ccPut("prob", ccOverWifi() ? 2 : 1)) { ccSendText('E', "flash write failed"); return; }
    request_save();                                 // odometer and trips to flash before the restart
    cc_ota_restarting = true;
    ccRestartAt = millis() + 500;
    snprintf(r, rn, "U{\"ok\":1,\"restarting\":1,\"trialSeconds\":%lu}", (unsigned long)((ccOverWifi() ? CC_PROBATION_WIFI_MS : CC_PROBATION_MS) / 1000));
    ccSend(r, strlen(r));
  } else if (op == 'c') {
    const bool was = ccProbation || fwPendingVerify;
    if (fwPendingVerify) esp_ota_mark_app_valid_cancel_rollback();
    fwPendingVerify = false;
    if (ccProbation) { ccProbation = false; ccPut("prob", 0); }
    snprintf(r, rn, "U{\"ok\":1,\"confirmed\":%u,\"fw\":\"%s\"}", was, FW_VERSION_STR);
    ccSend(r, strlen(r));
  } else if (op == 'r') {                        // start the firmware in the other slot, on trial
    if (ccOtaActive) { ccSendText('E', "an update is in progress"); return; }
    if (ccProbation) { ccSendText('E', "the new firmware is waiting for its confirm"); return; }
    const esp_partition_t *p = esp_ota_get_next_update_partition(nullptr);
    char v[16];
    ccOtherFind(v, sizeof(v));                      // again, now: the slot must hold this device's firmware
    ccOtherSet(v);
    if (!v[0]) { ccSendText('E', "the other slot has no firmware for this device"); return; }
    if (esp_ota_set_boot_partition(p) != ESP_OK) { ccSendText('E', "the firmware in the other slot failed its check"); return; }
    if (!ccPut("prob", ccOverWifi() ? 2 : 1)) { ccSendText('E', "flash write failed"); return; }
    request_save();
    cc_ota_restarting = true;
    ccRestartAt = millis() + 500;
    snprintf(r, rn, "U{\"ok\":1,\"restarting\":1,\"trialSeconds\":%lu,\"version\":\"%s\"}", (unsigned long)((ccOverWifi() ? CC_PROBATION_WIFI_MS : CC_PROBATION_MS) / 1000), v);
    ccSend(r, strlen(r));
  } else if (op == 'x') {
    ccOtaAbort();
    ccSendText('U', "{\"ok\":1}");
  } else ccSendText('E', "unknown update step");
}

static void ccDispatch() {
  ccReq++;
  if (ccRxLen == 0) return;
  const char svc = ccRx[0];
  if (svc == 'I') { ccInfo(); return; }
  if (ccTxBusy) { ccErr++; ccSendText('E', "busy: previous response still being sent"); return; }
  if (svc == 'U') { ccUpdate(); return; }
  if (svc == 'C') { if (ccOtaActive) ccSendText('E', "a firmware update is in progress"); else ccCommand(); return; }
  ccErr++; ccSendText('E', "unknown service");
}

// The bridge's side. req and out must stay valid until it's done or cancelled. False: the last one still runs.
bool cc_local_start(const uint8_t *req, uint32_t n, char *out, uint32_t max) {
  if (n > sizeof(ccRx)) return false;
  ccLocalMove(CC_LOCAL_DONE, CC_LOCAL_NONE);       // one nobody waited for
  if (ccLocalStep != CC_LOCAL_NONE) return false;
  ccLocalReq = req; ccLocalReqLen = n; ccLocalOut = out; ccLocalMax = max; ccLocalLen = 0;
  return ccLocalMove(CC_LOCAL_NONE, CC_LOCAL_WAITING);
}
bool cc_local_done(uint32_t *n) {
  if (ccLocalStep != CC_LOCAL_DONE) return false;
  *n = ccLocalLen;
  return ccLocalMove(CC_LOCAL_DONE, CC_LOCAL_NONE);
}
bool cc_local_cancel() { return ccLocalMove(CC_LOCAL_WAITING, CC_LOCAL_NONE); }

// cc_task: between requests from the bus
static void ccLocalService() {
  if (ccRxBusy || ccTxBusy || !ccLocalMove(CC_LOCAL_WAITING, CC_LOCAL_RUNNING)) return;
  memcpy(ccRx, ccLocalReq, ccLocalReqLen);
  ccRxLen = ccLocalReqLen;
  ccDispatch();
  ccLocalMove(CC_LOCAL_RUNNING, CC_LOCAL_DONE);
}

static uint32_t ccHereDueMs = 0;
static bool     ccHereDue = false;

static void ccOnFrame(const CcFrame &m, uint32_t now) {
  const uint8_t  fn   = (m.id >> 12) & 0x0F;
  const uint16_t node = m.id & 0xFFF;
  const uint8_t *d = m.d;
  if (fn == 0) {
    if (m.len >= 2 && d[0] == 0xD1) { ccHereDue = true; ccHereDueMs = now + (esp_random() % 51); }
    return;
  }
  if (fn != 2 || node != ccNode || m.len < 1) return;
  const uint8_t pci = d[0] >> 4;
  if (pci == 0) {
    const uint8_t n = d[0] & 0x0F;
    if (n == 0 || n > 7 || n > m.len - 1) return;
    memcpy(ccRx, d + 1, n); ccRxLen = n; ccRxBusy = false;
    ccDispatch();
  } else if (pci == 1) {
    if (m.len < 8) return;
    uint32_t len = ((uint32_t)(d[0] & 0x0F) << 8) | d[1];
    uint8_t k = 2;
    if (len == 0) { len = ((uint32_t)d[2] << 24) | ((uint32_t)d[3] << 16) | ((uint32_t)d[4] << 8) | d[5]; k = 6; }
    if (len < 8 || len > sizeof(ccRx)) { const uint8_t ov[3] = { 0x32, 0, 0 }; ccFrame(ccId(3), ov, 3); ccErr++; return; }
    memcpy(ccRx, d + k, 8 - k);
    ccRxLen = len; ccRxPos = 8 - k; ccRxSeq = 1; ccRxBusy = true; ccRxMs = now;
    ccFlowControl(ccRx[0] == 'U' ? CC_STMIN_UPDATE : CC_STMIN);
  } else if (pci == 2) {
    if (!ccRxBusy) return;
    if ((d[0] & 0x0F) != (ccRxSeq & 0x0F)) { ccRxBusy = false; ccErr++; return; }
    uint32_t n = ccRxLen - ccRxPos; if (n > 7) n = 7;
    if (n > (uint32_t)(m.len - 1)) { ccRxBusy = false; ccErr++; return; }
    memcpy(ccRx + ccRxPos, d + 1, n);
    ccRxPos += n; ccRxSeq++; ccRxMs = now;
    if (ccRxPos >= ccRxLen) { ccRxBusy = false; ccDispatch(); }
  } else if (pci == 3) {
    ccOnFlowControl(d);
  }
}

// The "CanConf" task (core 0): everything above runs here.
void cc_task(void *arg) {
  while (!can_initiated) vTaskDelay(pdMS_TO_TICKS(100));
  for (;;) {
    CcFrame f;
    // Wait up to 1 ms for a frame. A long response is sent from the passes in between: each pass fills the
    // driver's transmit queue (10 frames, more than the bus carries in 1 ms), so 1 ms passes keep it busy.
    if (xQueueReceive(ccRxQ, &f, pdMS_TO_TICKS(1)) == pdTRUE) {
      const uint32_t now = millis();
      ccOnFrame(f, now);
      for (uint8_t i = 0; i < 63 && xQueueReceive(ccRxQ, &f, 0) == pdTRUE; i++) ccOnFrame(f, millis());
    }
    const uint32_t now = millis();
    if (ccRestartAt && (int32_t)(now - ccRestartAt) >= 0) { Serial.println("[can] restarting into the new firmware"); Serial.flush(); esp_restart(); }
    if (ccProbation && now >= ccProbationMs) {
      Serial.println("[can] new firmware not confirmed: restarting, back to the previous one");
      Serial.flush(); esp_restart();                               // the bootloader rolls back
    }
    if (fwPendingVerify && !ccProbation && now >= FW_CONFIRM_MS) {
      esp_ota_mark_app_valid_cancel_rollback();                     // not from the app (USB): it runs, keep it
      fwPendingVerify = false;
    }
    if (ccOtaActive && now - ccOtaLastMs > 10000) { Serial.println("[can] update abandoned"); ccOtaAbort(); }   // the app went away
    if (ccOn && ccHereDue && (int32_t)(now - ccHereDueMs) >= 0) {
      ccHereDue = false;
      const uint8_t d[8] = { CC_TYPE, CC_PROTO, ccMac[0], ccMac[1], ccMac[2], ccMac[3], ccMac[4], ccMac[5] };
      ccFrame(ccId(1), d, 8);
    }
    if (ccRxBusy && now - ccRxMs > CC_TIMEOUT_MS) { ccRxBusy = false; ccErr++; }
    ccTxService();
    ccLocalService();
  }
}

// Console: canconf | canconf on|off | canconf prefix <0..0x1FFF> | canconf node <0..0xFFF>|auto
void cmd_canconf(char *a, char *rest, Print &out) {
  bool ok = true;
  if (!a) {
  } else if (!strcmp(a, "on") || !strcmp(a, "off")) {
    const bool on = !strcmp(a, "on");
    ok = ccPut("on", on); if (ok) ccOn = on;
  } else if (!strcmp(a, "prefix") && rest) {
    const uint32_t v = strtoul(rest, nullptr, 0);
    if (v > 0x1FFF) { out.println("canconf prefix <0..0x1FFF>"); return; }
    ok = ccPut("pfx", v); if (ok) ccPrefix = v;
  } else if (!strcmp(a, "node") && rest) {
    if (!strcmp(rest, "auto")) { ok = ccPut("node", 0xFFFFFFFF); if (ok) ccNode = ccNodeAuto; }
    else {
      const uint32_t v = strtoul(rest, nullptr, 0);
      if (v > 0xFFF) { out.println("canconf node <0..0xFFF>|auto"); return; }
      ok = ccPut("node", v); if (ok) ccNode = v;
    }
  } else { out.println("canconf [on|off|prefix <n>|node <n>|node auto]"); return; }
  if (!ok) { out.println("canconf: flash write failed"); return; }
  out.printf("canconf: %s, prefix 0x%04X, node %u (auto %u), requests %lu, responses %lu, errors %lu, lost %lu\n",
             ccOn ? "on" : "off", ccPrefix, ccNode, ccNodeAuto, (unsigned long)ccReq, (unsigned long)ccResp,
             (unsigned long)ccErr, (unsigned long)ccRxLost);
}
