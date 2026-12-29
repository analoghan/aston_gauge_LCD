// Gauge layout: the screens, and what each half of the display shows. Kept as text in NVS (namespace "glay", key
// "text"), changed with the console's "layout" commands, over USB or CAN (the AstoCAN Config app's screen designer).
// Without a saved layout the gauge shows DEFAULT_LAYOUT, the screens it always had.
//
// The text, one item per line ('#' starts a comment):
//   s [cruise]          a new screen. "cruise": shown only while cruise is enabled, and by itself when a speed is set
//   l <key=value ...>   its left gauge;  r ...  its right gauge;  + ...  more keys for the gauge above
// A gauge shows a built-in value, b=<key> ("layout keys" lists them), or a CAN signal described as in a DBC:
//   c=<id> x=<1: 29-bit id> p=<start bit> n=<length 1-32> o=<m: Motorola (big-endian) | i: Intel> u=<s: signed | u>
//   f=<factor> a=<offset>
// and how to show it (all optional for a built-in value; t= needed for a CAN signal):
//   t="<title>"  m=<multiply by> k=<then add> (a unit change: °C to °F is m=1.8 k=32)  d=<decimals 0-2>
//   col=def | none | above:<red at or above> | below:<red below> | below0:<red below, while above 0>
//       | temp:<blue below>:<red at or above> | range:<low>:<high> (green inside, red outside)
//       def: a built-in value's own colors (its thresholds are settings); none for a CAN signal
//   graph=<low>:<high> | off  its last 10 seconds under the number, on this scale (in the unit shown), with lines where
//       its color changes (Graph.h). The AFRs have one unless it's off
//   bar=<low>:<high> | off  instead: a bar on this scale, colored as the number is, with a marker at the value and a
//       tick at its peak. Without limits it fills, from 0 if that's on the scale. b=knock: a bar for each cylinder. The
//       temperatures, pressures, injector duty and knock have one unless it's off
//   map=<raw>:<text>,...  this text instead of the number for these raw values (up to 8, 7 characters each;
//       more map= keys add to the list)
//   w <key=value ...>   a warning (up to 8): a value, described as for a gauge (b= or c= ...; m= k= its unit), and
//       above=<limit> or below=<limit> (in that unit)  t="<alert text>" (a built-in value's title if left out)
//       ms=<how long it must last first, default 500>  go=<1: show its screen (default) | 0>
//       alert=<1: the text over both gauges until a button press (default) | 0>
//   i <key=value ...>   only while this is also true: another value, and above= or below=, for the warning above
//                       (e.g. oil pressure below 15 only while the engine runs over 3000 rpm)
//   + ...               more keys for the line above (a gauge, a warning or its i line)
// Over CAN a command is at most 150 characters, so a long gauge line is sent as l ... then + ... lines.
//
// Included by the .ino after the built-in values (BUILTINS) and the signal table.

#include <esp_heap_caps.h>

#define LAYOUT_TEXT_MAX 3800
#define LAYOUT_MAP_MAX 8
#define LAYOUT_TITLE_MAX 20
// LAYOUT_MAX_WARN (8) is in the .ino, with the signal table

enum : uint8_t { COL_DEF, COL_NONE, COL_ABOVE, COL_BELOW, COL_BELOW0, COL_TEMP, COL_RANGE };

typedef struct {
  int32_t raw;
  char    text[8];
} GaugeText;

typedef struct {
  const BuiltinGauge *b;           // A built-in value, or NULL: a CAN signal
  bool     can;                    // c= given
  uint32_t id;
  uint8_t  ext, start, len, motorola, is_signed;
  float    factor, offset;         // CAN raw value -> the DBC's unit
  uint16_t signal;                 // Index into signals[]
  char     title[LAYOUT_TITLE_MAX];
  bool     own_title;              // t= given (a built-in title that follows the data is not used)
  float    mul, add;               // -> the unit shown
  uint8_t  decimals, color;
  float    c1, c2;                 // Color thresholds, in the unit shown
  bool     no_graph, no_bar;       // graph=off, bar=off: not even a built-in value's own
  bool     bar;                    // A bar, not a graph
  float    graph_lo, graph_hi;     // The graph's or bar's scale, in the unit shown; both 0: none
  uint8_t  nmap;
  GaugeText map[LAYOUT_MAP_MAX];
} Gauge;

typedef struct {
  Gauge left, right;
  bool  cruise;
} Screen;

enum : uint8_t { WARN_NONE, WARN_ABOVE, WARN_BELOW };

typedef struct {
  Gauge    v;                      // The value watched (its title: the alert text)
  uint8_t  op;                     // WARN_ABOVE: at or above lim; WARN_BELOW: below lim
  float    lim;
  bool     has_if;                 // Only while c (an i line) is also true
  Gauge    c;
  uint8_t  cop;
  float    clim;
  uint16_t ms;                     // Must last this long first
  bool     go, alert;
  uint8_t  screen;                 // The first screen showing v, or NO_SCREEN
} Warn;

typedef struct {
  uint8_t n;
  uint8_t cruise;                  // Index of the cruise screen, or NO_SCREEN
  Screen  s[LAYOUT_MAX_SCREENS];
  uint8_t nw;
  Warn    w[LAYOUT_MAX_WARN];
} Layout;

#define NO_SCREEN 255

static const char DEFAULT_LAYOUT[] =
  "# The gauge's built-in screens\n"
  "s\nl b=ect\nr b=oil_psi\n"
  "s\nl b=afr1\nr b=afr2\n"
  "s\nl b=map\nr b=speed\n"
  "s\nl b=fuel_psi\nr b=inj_duty\n"
  "s\nl b=ethanol\nr b=battery\n"
  "s\nl b=oil_temp\nr b=iat\n"
  "s\nl b=trans_temp\nr b=fuel_temp\n"
  "s\nl b=timing\nr b=knock\n"
  "s cruise\nl b=cruise\nr b=cruise_set\n";

// The layout shown. Main loop; the CAN receive task reads it holding display_data_mutex, and it only changes
// (layout_take) holding that mutex.
Layout lay;
static volatile bool lay_pending = false;
volatile int16_t screen_goto = -1;     // "screen <n>": for the main loop
static bool warn_reset = false;        // The layout changed: the warnings start over (main loop)
static bool gr_forget = false;         // ...and the graphs (Graph.h)
static volatile int16_t bar_low_forget = -1;   // The peaks of this screen were cleared: its bars' lowest values too

// Only used at boot and by commands (run_command runs one at a time), so in PSRAM: 32 KB of scarce internal RAM saved
struct LayoutEdit {
  Layout staged;                       // A new layout for the main loop to take (display_data_mutex)
  Layout parse;
  char   text[LAYOUT_TEXT_MAX];        // The text of the layout shown or staged ("layout show")
  char   edit[LAYOUT_TEXT_MAX];        // "layout begin" / "layout add" collect a new one here
  char   work[LAYOUT_TEXT_MAX];        // layout_parse() changes the text it reads
};
static LayoutEdit *le = NULL;          // load_layout()
static size_t lay_edit_len = 0;
static char   lay_err[96];

// The CAN signals of the layout shown, for the receive task (display_data_mutex)
typedef struct {
  uint32_t id;
  uint8_t  ext, start, len, motorola, is_signed;
  uint16_t signal;
} CanDecode;
static CanDecode lay_can[2 * LAYOUT_MAX_SCREENS + 2 * LAYOUT_MAX_WARN];
static uint8_t   lay_can_n = 0;

void update_signal(int id, int32_t raw, unsigned long now);

// ---- values -----------------------------------------------------------------------------------------------------

static float gauge_base(const Gauge &g, int32_t raw) {   // The built-in unit, or the DBC's
  if (g.b) return g.b->g.scale((float)raw);
  float r = (!g.is_signed && g.len == 32) ? (float)(uint32_t)raw : (float)raw;
  return r * g.factor + g.offset;
}

float gauge_value(const Gauge &g, int32_t raw) {        // As shown
  return gauge_base(g, raw) * g.mul + g.add;
}

lv_color_t gauge_color_at(const Gauge &g, float v, float base) {   // v: as shown; base: before m= and k=
  switch (g.color) {
    case COL_DEF:    return (g.b && g.b->g.color) ? g.b->g.color(base) : COLOR_WHITE;
    case COL_ABOVE:  return v >= g.c1 ? COLOR_RED : COLOR_WHITE;
    case COL_BELOW:  return v < g.c1 ? COLOR_RED : COLOR_WHITE;
    case COL_BELOW0: return (v > 0 && v < g.c1) ? COLOR_RED : COLOR_WHITE;
    case COL_TEMP:   return v < g.c1 ? COLOR_BLUE : v >= g.c2 ? COLOR_RED : COLOR_WHITE;
    case COL_RANGE:  return (v < g.c1 || v > g.c2) ? COLOR_RED : COLOR_GREEN;
    default:         return COLOR_WHITE;
  }
}

lv_color_t gauge_color(const Gauge &g, int32_t raw) { return gauge_color_at(g, gauge_value(g, raw), gauge_base(g, raw)); }

const char *gauge_text(const Gauge &g, int32_t raw) {    // Text instead of the number, or NULL
  for (uint8_t i = 0; i < g.nmap; i++) if (g.map[i].raw == raw) return g.map[i].text;
  if (g.b && g.b->g.text && !g.nmap) return g.b->g.text(gauge_base(g, raw));
  return NULL;
}

bool gauge_has_picture(const Gauge &g) { return g.graph_hi > g.graph_lo; }   // A graph or a bar
bool gauge_has_graph(const Gauge &g) { return gauge_has_picture(g) && !g.bar; }

// Where its color changes, in the unit shown: how many (up to 2)
int gauge_limits(const Gauge &g, float out[2]) {
  int n = 0;
  switch (g.color) {
    case COL_DEF:
      for (int i = 0; g.b && i < 2; i++) if (g.b->limit[i]) out[n++] = *g.b->limit[i] * g.mul + g.add;
      return n;
    case COL_ABOVE: case COL_BELOW: case COL_BELOW0:
      out[0] = g.c1;
      return 1;
    case COL_TEMP: case COL_RANGE:
      out[0] = g.c1; out[1] = g.c2;
      return 2;
    default: return 0;
  }
}

bool gauge_dynamic_title(const Gauge &g) { return g.b && g.b->g.dynamic_title && !g.own_title; }

// ---- CAN --------------------------------------------------------------------------------------------------------

// A frame for the layout's CAN signals. Receive task, holding display_data_mutex.
void layout_decode(const twai_message_t &m, unsigned long now) {
  uint64_t le = 0, be = 0;
  bool loaded = false;
  for (uint8_t i = 0; i < lay_can_n; i++) {
    const CanDecode &d = lay_can[i];
    if (d.id != m.identifier || d.ext != (m.extd ? 1 : 0)) continue;
    if (!loaded) {
      for (int j = 0; j < 8; j++) {
        uint8_t b = j < m.data_length_code ? m.data[j] : 0;
        le |= (uint64_t)b << (8 * j);
        be = (be << 8) | b;
      }
      loaded = true;
    }
    uint64_t v;
    if (d.motorola) {   // start = the most significant bit, as DBC numbers it (byte * 8 + bit, bit 7 the high one)
      unsigned pos = (d.start / 8) * 8 + 7 - d.start % 8;    // ...counted from the first byte's high bit
      if ((pos + d.len - 1) / 8 >= m.data_length_code) continue;
      v = be >> (64 - pos - d.len);
    } else {            // start = the least significant bit
      if ((d.start + d.len - 1) / 8 >= m.data_length_code) continue;
      v = le >> d.start;
    }
    uint64_t mask = (1ULL << d.len) - 1;
    v &= mask;
    int32_t raw = (d.is_signed && ((v >> (d.len - 1)) & 1)) ? (int32_t)(int64_t)(v | ~mask) : (int32_t)(uint32_t)v;
    update_signal(d.signal, raw, now);
  }
}

// After a layout change, holding display_data_mutex: the CAN signals to decode, and their values forgotten
static void layout_index() {
  lay_can_n = 0;
  auto add = [](const Gauge &g) {
    if (g.b) return;
    CanDecode &d = lay_can[lay_can_n++];
    d.id = g.id; d.ext = g.ext; d.start = g.start; d.len = g.len;
    d.motorola = g.motorola; d.is_signed = g.is_signed; d.signal = g.signal;
  };
  for (uint8_t i = 0; i < lay.n; i++) { add(lay.s[i].left); add(lay.s[i].right); }
  for (uint8_t i = 0; i < lay.nw; i++) { add(lay.w[i].v); if (lay.w[i].has_if) add(lay.w[i].c); }
  for (int i = SIG_COUNT; i < SIG_TOTAL; i++) signals[i] = SignalState{};
  warn_reset = true;
  gr_forget = true;
}

// Main loop: take a layout a command staged. True if it did (the caller shows a screen).
bool layout_take() {
  if (!lay_pending) return false;
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  memcpy(&lay, &le->staged, sizeof(Layout));
  lay_pending = false;
  layout_index();
  xSemaphoreGive(display_data_mutex);
  return true;
}

// ---- the text ---------------------------------------------------------------------------------------------------

static const BuiltinGauge *builtin_find(const char *key) {
  for (uint8_t i = 0; i < NUM_BUILTINS; i++) if (!strcmp(BUILTINS[i].key, key)) return &BUILTINS[i];
  return NULL;
}

static bool lay_fail(const char *fmt, const char *a = "") {
  snprintf(lay_err, sizeof(lay_err), fmt, a);
  return false;
}

static bool num(const char *s, float *v) {
  char *e;
  *v = strtof(s, &e);
  return e != s && *e == 0;
}

static bool whole(const char *s, long lo, long hi, long *v) {
  char *e;
  *v = strtol(s, &e, 0);
  return e != s && *e == 0 && *v >= lo && *v <= hi;
}

// Titles and texts: what the gauge's fonts can draw (aston_28 / aston_48: letters, digits, space, % , . ° and
// the punctuation between % and 9 in ASCII)
static bool drawable(const char *s) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if (*p == 0xC2 && p[1] == 0xB0) { p++; continue; }   // °
    if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || *p == ' ' || (*p >= '%' && *p <= '9')) continue;
    return false;
  }
  return true;
}

static bool gauge_key(Gauge &g, const char *k, char *v) {
  float f; long n;
  if (!strcmp(k, "b")) {
    if (!(g.b = builtin_find(v))) return lay_fail("no built-in value '%s' (layout keys lists them)", v);
  } else if (!strcmp(k, "c")) {
    char *e;
    unsigned long id = strtoul(v, &e, 0);
    if (e == v || *e || id > 0x1FFFFFFFUL) return lay_fail("c=%s: not a CAN id", v);
    g.can = true; g.id = id;
  } else if (!strcmp(k, "x")) {
    if (!whole(v, 0, 1, &n)) return lay_fail("x= is 0 or 1");
    g.ext = n;
  } else if (!strcmp(k, "p")) {
    if (!whole(v, 0, 63, &n)) return lay_fail("p= (start bit) is 0 to 63");
    g.start = n;
  } else if (!strcmp(k, "n")) {
    if (!whole(v, 1, 32, &n)) return lay_fail("n= (length) is 1 to 32 bits");
    g.len = n;
  } else if (!strcmp(k, "o")) {
    if (strcmp(v, "m") && strcmp(v, "i")) return lay_fail("o= is m (Motorola) or i (Intel)");
    g.motorola = *v == 'm';
  } else if (!strcmp(k, "u")) {
    if (strcmp(v, "s") && strcmp(v, "u")) return lay_fail("u= is s (signed) or u (unsigned)");
    g.is_signed = *v == 's';
  } else if (!strcmp(k, "f") || !strcmp(k, "a") || !strcmp(k, "m") || !strcmp(k, "k")) {
    if (!num(v, &f)) return lay_fail("%s= needs a number", k);
    *(*k == 'f' ? &g.factor : *k == 'a' ? &g.offset : *k == 'm' ? &g.mul : &g.add) = f;
  } else if (!strcmp(k, "t")) {
    if (strlen(v) >= LAYOUT_TITLE_MAX) return lay_fail("t=\"%s\": too long", v);
    if (!drawable(v)) return lay_fail("t=\"%s\": the gauge's font has letters, digits, space and %%&'()*+,-./ °", v);
    strcpy(g.title, v); g.own_title = true;
  } else if (!strcmp(k, "d")) {
    if (!whole(v, 0, 2, &n)) return lay_fail("d= (decimals) is 0 to 2");
    g.decimals = n;
  } else if (!strcmp(k, "col")) {
    char *a = strchr(v, ':'), *b = a ? strchr(a + 1, ':') : NULL;
    if (a) *a++ = 0;
    if (b) *b++ = 0;
    static const char *const NAMES[] = { "def", "none", "above", "below", "below0", "temp", "range" };
    static const uint8_t ARGS[] = { 0, 0, 1, 1, 1, 2, 2 };
    int c = -1;
    for (int i = 0; i < 7; i++) if (!strcmp(v, NAMES[i])) c = i;
    if (c < 0) return lay_fail("col=%s: def, none, above, below, below0, temp or range", v);
    int have = !a ? 0 : !b ? 1 : 2;
    if (have != ARGS[c]) return lay_fail("col=%s: wrong number of thresholds", v);
    if ((a && !num(a, &g.c1)) || (b && !num(b, &g.c2))) return lay_fail("col=%s: thresholds are numbers", v);
    g.color = c;
  } else if (!strcmp(k, "graph") || !strcmp(k, "bar")) {
    char *b = strchr(v, ':');
    const bool bar = *k == 'b', off = !strcmp(v, "off");
    (bar ? g.no_bar : g.no_graph) = off;
    if (gauge_has_picture(g) && g.bar != bar) {
      if (off) return true;
      return lay_fail("graph= or bar=, not both");
    }
    g.graph_lo = g.graph_hi = 0;
    g.bar = bar;
    if (off) return true;
    if (b) *b++ = 0;
    if (!b || !num(v, &g.graph_lo) || !num(b, &g.graph_hi) || !(g.graph_hi > g.graph_lo) || !isfinite(g.graph_hi - g.graph_lo))
      return lay_fail("%s= is <low>:<high>, or off", k);
  } else if (!strcmp(k, "map")) {     // Adds to the list: a long one can go on several lines (+ map=...)
    for (char *save = NULL, *item = strtok_r(v, ",", &save); item; item = strtok_r(NULL, ",", &save)) {
      char *t = strchr(item, ':');
      if (!t) return lay_fail("map: raw:text items, comma separated");
      *t++ = 0;
      if (g.nmap >= LAYOUT_MAP_MAX) return lay_fail("map: up to 8 texts");
      if (!whole(item, INT32_MIN, INT32_MAX, &n)) return lay_fail("map: %s is not a whole number", item);
      if (strlen(t) > 7) return lay_fail("map: \"%s\" is longer than 7 characters", t);
      if (!drawable(t)) return lay_fail("map: \"%s\": the gauge's font has letters, digits, space and %%&'()*+,-./ °", t);
      g.map[g.nmap].raw = n;
      strcpy(g.map[g.nmap].text, t);
      g.nmap++;
    }
  } else {
    return lay_fail("unknown key '%s'", k);
  }
  return true;
}

// A warning's own keys (w and i lines); false with lay_err set, or *used = false for a gauge key
static bool warn_key(Warn &w, bool cond, const char *k, const char *v, bool *used) {
  float f; long n;
  *used = true;
  if (!strcmp(k, "above") || !strcmp(k, "below")) {
    if (!num(v, &f)) return lay_fail("%s= needs a number", k);
    (cond ? w.cop : w.op) = *k == 'a' ? WARN_ABOVE : WARN_BELOW;
    (cond ? w.clim : w.lim) = f;
  } else if (!cond && !strcmp(k, "ms")) {
    if (!whole(v, 0, 60000, &n)) return lay_fail("ms= is 0 to 60000");
    w.ms = n;
  } else if (!cond && (!strcmp(k, "go") || !strcmp(k, "alert"))) {
    if (!whole(v, 0, 1, &n)) return lay_fail("%s= is 0 or 1", k);
    (*k == 'g' ? w.go : w.alert) = n;
  } else {
    *used = false;
  }
  return true;
}

// The rest of a line: key=value or key="value with spaces", space separated. w: a warning's line (cond: its i line)
static bool gauge_keys(Gauge &g, char *p, Warn *w = NULL, bool cond = false) {
  while (*p) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    char *k = p;
    while (*p && *p != '=' && *p != ' ') p++;
    if (*p != '=') return lay_fail("expected key=value at '%s'", k);
    *p++ = 0;
    char *v = p;
    if (*p == '"') {
      v = ++p;
      while (*p && *p != '"') p++;
      if (!*p) return lay_fail("%s=: missing the closing quote", k);
      *p++ = 0;
    } else {
      while (*p && *p != ' ' && *p != '\t') p++;
      if (*p) *p++ = 0;
    }
    bool used = false;
    if (w && !warn_key(*w, cond, k, v, &used)) return false;
    if (!used && !gauge_key(g, k, v)) return false;
  }
  return true;
}

static void gauge_start(Gauge &g) {
  memset(&g, 0, sizeof(Gauge));
  g.factor = 1; g.mul = 1; g.motorola = 1;
  g.decimals = 255;                // Unset: a built-in value's own
  g.color = COL_DEF;
}

static bool gauge_finish(Gauge &g, uint16_t custom_signal, bool need_title = true) {
  if (!g.b && !g.can) return lay_fail("a gauge needs b= (a built-in value) or c= (a CAN signal)");
  if (g.b && g.can) return lay_fail("a gauge has b= or c=, not both");
  if (g.can) {
    if (!g.len) return lay_fail("n= (length in bits) missing");
    unsigned last = g.motorola ? (g.start / 8) * 8 + 7 - g.start % 8 + g.len : g.start + g.len;
    if (last > 64) return lay_fail("the signal runs past the 8-byte frame");
    if (!g.own_title && need_title) return lay_fail("t= (title) missing");
    if (g.color == COL_DEF) g.color = COL_NONE;
    g.signal = custom_signal;
  } else {
    g.signal = g.b->g.signal;
    if (!g.own_title) strlcpy(g.title, g.b->g.title, sizeof(g.title));
  }
  if (g.decimals == 255) g.decimals = g.b ? g.b->g.decimals : 0;
  if (g.b && !gauge_has_picture(g) && !(g.b->bar ? g.no_bar : g.no_graph) && g.b->graph_hi > g.b->graph_lo) {   // Its own, in the layout's unit
    g.bar = g.b->bar;
    const float a = g.b->graph_lo * g.mul + g.add, b = g.b->graph_hi * g.mul + g.add;
    g.graph_lo = a < b ? a : b; g.graph_hi = a < b ? b : a;
  }
  return true;
}

// The same value (a warning's and a gauge's): the same built-in, or the same bits of the same CAN frame
static bool gauge_same(const Gauge &a, const Gauge &b) {
  if (a.b || b.b) return a.b == b.b;
  return a.id == b.id && a.ext == b.ext && a.start == b.start && a.len == b.len && a.motorola == b.motorola;
}

// Parse text (changed in place) into out. False with lay_err set (and the line) on a mistake.
static bool layout_parse(char *text, Layout &out) {
  memset(&out, 0, sizeof(Layout));
  out.cruise = NO_SCREEN;
  Gauge *g = NULL;
  Warn *w = NULL;                  // The warning being read
  bool in_if = false;              // ...and its i line
  int warn_lines[LAYOUT_MAX_WARN];
  int side = -1, line_no = 0;
  int gauge_line = 0, screen_line = 0, err_line = 0;   // Where the gauge and the screen being read start
  bool sides[2] = { false, false };
  char err[96];
  auto close_screen = [&]() -> bool {
    if (!out.n) return true;
    char n[4];
    snprintf(n, sizeof(n), "%u", (unsigned)out.n);
    if (!sides[0] || !sides[1]) { err_line = screen_line; return lay_fail("screen %s needs a left (l) and a right (r) gauge", n); }
    return true;
  };
  auto finish = [&]() -> bool {
    if (w) {
      const uint16_t sig = SIG_COUNT + 2 * LAYOUT_MAX_SCREENS + (out.nw - 1) * 2;
      bool ok = gauge_finish(w->v, sig, false);
      if (ok && !w->v.own_title && w->v.can) ok = lay_fail("t= (the alert's text) missing");
      if (ok && !w->op) ok = lay_fail("a warning needs above= or below=");
      if (ok && !w->go && !w->alert) ok = lay_fail("go=0 and alert=0: the warning would do nothing");
      if (ok && w->has_if) {
        ok = gauge_finish(w->c, sig + 1, false);
        if (ok && !w->cop) ok = lay_fail("an i line needs above= or below=");
      }
      if (!ok) err_line = gauge_line;
      w = NULL;
      in_if = false;
      g = NULL;
      return ok;
    }
    if (!g) return true;
    bool ok = gauge_finish(*g, SIG_COUNT + (out.n - 1) * 2 + side);
    if (!ok) err_line = gauge_line;
    g = NULL;
    return ok;
  };
  for (char *ln = text, *next; ln; ln = next) {
    next = strchr(ln, '\n');
    if (next) *next++ = 0;
    line_no++;
    while (*ln == ' ' || *ln == '\t') ln++;
    size_t L = strlen(ln);
    while (L && (ln[L - 1] == ' ' || ln[L - 1] == '\r' || ln[L - 1] == '\t')) ln[--L] = 0;
    if (!*ln || *ln == '#') continue;
    char kind = *ln, *rest = ln + 1;
    if (*rest && *rest != ' ' && *rest != '\t') kind = 0;
    bool ok = true;
    if (kind == 's') {
      ok = finish() && close_screen();
      if (ok && out.n >= LAYOUT_MAX_SCREENS) ok = lay_fail("up to 16 screens");
      if (ok) {
        while (*rest == ' ') rest++;
        Screen &s = out.s[out.n++];
        sides[0] = sides[1] = false;
        screen_line = line_no;
        if (!strcmp(rest, "cruise")) {
          if (out.cruise != NO_SCREEN) ok = lay_fail("only one cruise screen");
          s.cruise = true;
          out.cruise = out.n - 1;
        } else if (*rest) {
          ok = lay_fail("s: a screen is 's' or 's cruise'");
        }
      }
    } else if (kind == 'l' || kind == 'r') {
      ok = finish();
      if (ok && !out.n) ok = lay_fail("a gauge before the first screen (s)");
      if (ok && out.nw && warn_lines[out.nw - 1] > screen_line) ok = lay_fail("a gauge after a warning: start a screen (s) first");
      if (ok) {
        side = kind == 'r';
        if (sides[side]) ok = lay_fail("this screen already has a %s gauge", side ? "right" : "left");
        sides[side] = true;
        Screen &s = out.s[out.n - 1];
        g = side ? &s.right : &s.left;
        gauge_line = line_no;
        gauge_start(*g);
        ok = ok && gauge_keys(*g, rest);
      }
    } else if (kind == 'w') {
      ok = finish();
      if (ok && out.nw >= LAYOUT_MAX_WARN) ok = lay_fail("up to 8 warnings");
      if (ok) {
        warn_lines[out.nw] = line_no;
        w = &out.w[out.nw++];
        memset(w, 0, sizeof(Warn));
        gauge_start(w->v);
        w->ms = 500; w->go = true; w->alert = true; w->screen = NO_SCREEN;
        g = &w->v;
        gauge_line = line_no;
        ok = gauge_keys(*g, rest, w, false);
      }
    } else if (kind == 'i') {
      if (!w || in_if) ok = lay_fail("an i line goes once, after its warning (w)");
      else {
        in_if = true;
        w->has_if = true;
        gauge_start(w->c);
        g = &w->c;
        ok = gauge_keys(*g, rest, w, true);
      }
    } else if (kind == '+') {
      ok = g ? gauge_keys(*g, rest, w, in_if) : lay_fail("'+' continues a gauge (l or r) or a warning (w, i) line");
    } else {
      ok = lay_fail("a line starts with s, l, r, w, i, + or #");
    }
    if (!ok) {
      snprintf(err, sizeof(err), "line %d: %s", err_line ? err_line : line_no, lay_err);
      strlcpy(lay_err, err, sizeof(lay_err));
      return false;
    }
  }
  if (!finish() || !close_screen()) {
    snprintf(err, sizeof(err), "line %d: %s", err_line, lay_err);
    strlcpy(lay_err, err, sizeof(lay_err));
    return false;
  }
  if (!out.n || (out.n == 1 && out.cruise == 0)) return lay_fail("the layout needs a screen that isn't the cruise screen");
  // Each warning's screen: the first that shows its value
  for (uint8_t i = 0; i < out.nw; i++) {
    Warn &wn = out.w[i];
    for (uint8_t s = 0; s < out.n && wn.screen == NO_SCREEN; s++)
      if (gauge_same(out.s[s].left, wn.v) || gauge_same(out.s[s].right, wn.v)) wn.screen = s;
    if (wn.go && wn.screen == NO_SCREEN) {
      snprintf(err, sizeof(err), "line %d: go=1, but no screen shows this value (add one, or use go=0)", warn_lines[i]);
      strlcpy(lay_err, err, sizeof(lay_err));
      return false;
    }
  }
  return true;
}

// Boot, before the tasks: the saved layout, or the built-in screens
void load_layout() {
  le = (LayoutEdit *)heap_caps_calloc(1, sizeof(LayoutEdit), MALLOC_CAP_SPIRAM);
  if (!le) {                           // No PSRAM: the display couldn't work either
    Serial.println("FATAL: no memory for the layout, restarting");
    delay(1000);
    ESP.restart();
  }
  Preferences p;
  size_t n = 0;
  if (p.begin("glay", true)) {
    n = p.getString("text", le->text, LAYOUT_TEXT_MAX);
    p.end();
  }
  if (n) {
    strlcpy(le->work, le->text, LAYOUT_TEXT_MAX);
    if (layout_parse(le->work, lay)) { layout_index(); return; }
    Serial.printf("Saved layout not used: %s\n", lay_err);
  }
  strlcpy(le->text, DEFAULT_LAYOUT, LAYOUT_TEXT_MAX);
  strlcpy(le->work, DEFAULT_LAYOUT, LAYOUT_TEXT_MAX);
  layout_parse(le->work, lay);
  layout_index();
}

static void layout_stage(const Layout &l) {
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  memcpy(&le->staged, &l, sizeof(Layout));
  lay_pending = true;
  xSemaphoreGive(display_data_mutex);
}

// layout [show] | layout keys [json] | layout begin | layout add <line> | layout check | layout commit | layout reset
void cmd_layout(char *a, char *rest, Print &out) {
  if (!a || !strcmp(a, "show")) {
    out.print(le->text);
    if (!*le->text || le->text[strlen(le->text) - 1] != '\n') out.println();
  } else if (!strcmp(a, "keys")) {
    bool json = rest && !strcmp(rest, "json");
    if (json) out.print("[");
    for (uint8_t i = 0; i < NUM_BUILTINS; i++) {
      const BuiltinGauge &b = BUILTINS[i];
      if (json) out.printf("%s{\"key\":\"%s\",\"title\":\"%s\",\"decimals\":%u,\"unit\":\"%s\",\"what\":\"%s\"}",
                           i ? "," : "", b.key, b.g.title, b.g.decimals, b.unit, b.what);
      else out.printf("  %-11s %-12s %s\n", b.key, b.g.title, b.what);
    }
    if (json) out.println("]");
  } else if (!strcmp(a, "begin")) {
    lay_edit_len = 0;
    le->edit[0] = 0;
    out.println("ok");
  } else if (!strcmp(a, "add")) {
    const char *t = rest ? rest : "";
    size_t n = strlen(t);
    if (lay_edit_len + n + 2 > LAYOUT_TEXT_MAX) { out.println("error: the layout is too long"); return; }
    memcpy(le->edit + lay_edit_len, t, n);
    lay_edit_len += n;
    le->edit[lay_edit_len++] = '\n';
    le->edit[lay_edit_len] = 0;
    out.println("ok");
  } else if (!strcmp(a, "check") || !strcmp(a, "commit")) {
    strlcpy(le->work, le->edit, LAYOUT_TEXT_MAX);
    if (!layout_parse(le->work, le->parse)) { out.printf("error: %s\n", lay_err); return; }
    if (!strcmp(a, "commit")) {
      Preferences p;
      bool ok = p.begin("glay", false) && p.putString("text", le->edit) == strlen(le->edit);
      p.end();
      if (!ok) { out.println("error: flash write failed"); return; }
      strlcpy(le->text, le->edit, LAYOUT_TEXT_MAX);
      layout_stage(le->parse);
    }
    if (le->parse.nw) out.printf("ok: %u screens, %u warnings\n", (unsigned)le->parse.n, (unsigned)le->parse.nw);
    else out.printf("ok: %u screens\n", (unsigned)le->parse.n);
  } else if (!strcmp(a, "reset")) {
    Preferences p;
    if (p.begin("glay", false)) { p.remove("text"); p.end(); }
    strlcpy(le->text, DEFAULT_LAYOUT, LAYOUT_TEXT_MAX);
    strlcpy(le->work, DEFAULT_LAYOUT, LAYOUT_TEXT_MAX);
    layout_parse(le->work, le->parse);
    layout_stage(le->parse);
    out.println("ok: the built-in screens");
  } else {
    out.println("layout [show] | keys [json] | begin | add <line> | check | commit | reset");
  }
}
