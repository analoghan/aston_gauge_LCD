// ---------------------------------------------------------------------------
// The Wi-Fi's settings: the gauge's own network, or a home network
// ---------------------------------------------------------------------------
// The gauge hosts its own network, or joins a home network the user gave it. With a home network chosen it still hosts
// its own while that can't be joined (the car is away, a wrong password), so the app can always reach it (GaugeWifi.h).
//
// Console:
//   wifi [json]                       state, network, address
//   wifi on | off                     (Bridge.h: remembered)
//   wifi home "<name>" ["<password>"] keep this home network and use it (\" and \\ inside the quotes)
//   wifi home                         use the home network kept
//   wifi own                          use the gauge's own network; the home network is kept
//   wifi forget                       forget the home network
//
// The home network's password goes into flash (NVS "wifi", as plain text) and is never shown or sent again.
//
// Included by GaugeWifi.h, and by the preview's stand-in (sim/hw/GaugeWifi.h).
#pragma once
#include <ctype.h>
#include <Preferences.h>

struct WifiHome { char ssid[33], pass[64]; bool use; };     // pass "": an open network
static WifiHome          wifi_home = {};                    // wifi_home_mux
static portMUX_TYPE      wifi_home_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool     wifi_changed = false;              // the radio should start again with these settings,
static volatile uint32_t wifi_changed_ms = 0;               // a moment later: the answer goes out first

// What the radio is doing, for the texts below
struct WifiNow {
  const char *state;                                        // off, starting, on, stopping, failed to start
  bool on, at_home;                                         // at_home: joined the home network
  const char *own, *pass;                                   // the gauge's own network and its password, the app's key
  char ip[16];
  int clients, rssi;
  const char *why;                                          // why the home network couldn't be joined, "" = it could, or not tried
  bool hide_pass;                                           // asked over the home network: the key isn't sent there
};

static WifiHome wifi_home_get() {
  portENTER_CRITICAL(&wifi_home_mux);
  const WifiHome h = wifi_home;
  portEXIT_CRITICAL(&wifi_home_mux);
  return h;
}
static void wifi_home_set(const WifiHome &h) {
  portENTER_CRITICAL(&wifi_home_mux);
  wifi_home = h;
  portEXIT_CRITICAL(&wifi_home_mux);
}

void wifi_home_load() {
  WifiHome h = {};
  Preferences p;
  if (p.begin("wifi", true)) {
    p.getString("hssid", h.ssid, sizeof(h.ssid));
    p.getString("hpass", h.pass, sizeof(h.pass));
    h.use = p.getUChar("home", 0) && h.ssid[0];
    p.end();
  }
  wifi_home_set(h);
}

static bool wifi_home_save(const WifiHome &h) {
  Preferences p;
  if (!p.begin("wifi", false)) return false;
  bool ok = p.putUChar("home", 0) == 1;                     // cut short here: its own network, not half a setting
  if (h.ssid[0]) ok = ok && p.putString("hssid", h.ssid) == strlen(h.ssid); else p.remove("hssid");
  if (h.pass[0]) ok = ok && p.putString("hpass", h.pass) == strlen(h.pass); else p.remove("hpass");
  if (ok && h.use) ok = p.putUChar("home", 1) == 1;
  p.end();
  if (!ok) return false;
  wifi_home_set(h);
  wifi_changed_ms = millis();
  wifi_changed = true;
  return true;
}

// The next "quoted" word of s into out. False: not quoted, or too long.
static bool wifi_quoted(const char *&s, char *out, size_t n) {
  while (*s == ' ' || *s == '\t') s++;
  if (*s++ != '"') return false;
  size_t k = 0;
  for (; *s && *s != '"'; s++) {
    if (*s == '\\' && (s[1] == '"' || s[1] == '\\')) s++;
    if (k >= n - 1) return false;
    out[k++] = *s;
  }
  out[k] = 0;
  return *s++ == '"';
}

// home, own and forget. False: another command.
static bool wifi_home_cmd(const char *a, const char *rest, Print &out) {
  WifiHome h = wifi_home_get();
  const char *said;
  if (a && !strcmp(a, "home") && rest && *rest) {
    WifiHome in = {};
    const char *s = rest;
    bool ok = wifi_quoted(s, in.ssid, sizeof(in.ssid)) && in.ssid[0];
    while (*s == ' ' || *s == '\t') s++;
    if (ok && *s) ok = wifi_quoted(s, in.pass, sizeof(in.pass)) && !*s;
    if (!ok) { out.println("wifi home \"<name>\" [\"<password>\"]: a name of 1 to 32 bytes, both in quotes"); return true; }
    if (in.pass[0] && strlen(in.pass) < 8) { out.println("wifi: a Wi-Fi password has 8 to 63 characters"); return true; }
    h = in;
    h.use = true;
    said = "home network saved, using it";
  } else if (a && !strcmp(a, "home")) {
    if (!h.ssid[0]) { out.println("wifi: no home network yet: wifi home \"<name>\" \"<password>\""); return true; }
    h.use = true;
    said = "using the home network";
  } else if (a && !strcmp(a, "own")) {
    h.use = false;
    said = "using the gauge's own network";
  } else if (a && !strcmp(a, "forget")) {
    h = {};
    said = "home network forgotten, using the gauge's own";
  } else return false;
  if (wifi_home_save(h)) out.printf("wifi: %s\n", said);
  else out.println("wifi: couldn't save it");
  return true;
}

static void wifi_json_text(Print &out, const char *s) {
  out.print("\"");
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') out.printf("\\%c", *s);
    else if ((uint8_t)*s < 0x20) out.printf("\\u%04x", (uint8_t)*s);
    else out.printf("%c", *s);
  }
  out.print("\"");
}

static void wifi_print(Print &out, const WifiNow &n, bool json) {
  const WifiHome h = wifi_home_get();
  if (json) {
    out.printf("{\"state\":\"%s\",\"use\":\"%s\",\"atHome\":%s,\"own\":\"%s\",\"home\":", n.state, h.use ? "home" : "own",
               n.on && n.at_home ? "true" : "false", n.own);
    wifi_json_text(out, h.ssid);
    out.printf(",\"why\":\"%s\"", n.why);
    if (n.on) out.printf(",\"ip\":\"%s\",\"clients\":%d,\"rssi\":%d", n.ip, n.clients, n.rssi);
    if (n.on && !n.hide_pass) out.printf(",\"password\":\"%s\"", n.pass);
    out.println("}");
    return;
  }
  out.printf("Wi-Fi %s", n.state);
  if (n.on && n.at_home) out.printf(": joined home network \"%s\" as %s, address %s, signal %d dBm", h.ssid, n.own, n.ip, n.rssi);
  else if (n.on) out.printf(": network %s, address %s, %d connected", n.own, n.ip, n.clients);
  if (n.on) out.printf("\nPassword for the app%s: %s", n.at_home ? "" : " and the network", n.hide_pass ? "(not sent over a home network)" : n.pass);
  if (h.use) out.printf("\nUses home network \"%s\"%s%s\n", h.ssid, n.why[0] ? ", but its own for now: " : "", n.why);
  else out.printf("\nUses its own network. Home network: %s%s%s\n", h.ssid[0] ? "\"" : "", h.ssid[0] ? h.ssid : "none", h.ssid[0] ? "\"" : "");
}

// A network's name in what the screen's font can draw (others as '-'), cut to fit a gauge
static void wifi_screen_name(char *out, size_t n, const char *s) {
  size_t k = 0;
  const size_t most = n - 1 < 20 ? n - 1 : 20;
  for (; *s && k < most; s++) {
    const uint8_t c = *s;
    if ((c & 0xC0) == 0x80) continue;                       // the rest of a UTF-8 character
    out[k++] = isalnum(c) || c == ' ' || (c >= '%' && c <= '/') ? c : '-';
  }
  out[k] = 0;
  while (*s && ((uint8_t)*s & 0xC0) == 0x80) s++;
  if (*s) strcpy(out + k - 2, "..");
}
