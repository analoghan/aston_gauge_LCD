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
//   map=<raw>:<text>,...  this text instead of the number for these raw values (up to 8, 7 characters each;
//       more map= keys add to the list)
// Over CAN a command is at most 150 characters, so a long gauge line is sent as l ... then + ... lines.
//
// Included by the .ino after the built-in values (BUILTINS) and the signal table.

#define LAYOUT_TEXT_MAX 3800
#define LAYOUT_MAP_MAX 8
#define LAYOUT_TITLE_MAX 20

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
  uint8_t  nmap;
  GaugeText map[LAYOUT_MAP_MAX];
} Gauge;

typedef struct {
  Gauge left, right;
  bool  cruise;
} Screen;

typedef struct {
  uint8_t n;
  uint8_t cruise;                  // Index of the cruise screen, or NO_SCREEN
  Screen  s[LAYOUT_MAX_SCREENS];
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
static Layout lay_staged;              // A new layout for the main loop to take (display_data_mutex)
static volatile bool lay_pending = false;
volatile int16_t screen_goto = -1;     // "screen <n>": for the main loop

// Commands only (run_command runs one at a time)
static Layout lay_parse;
static char   lay_text[LAYOUT_TEXT_MAX];     // The text of the layout shown or staged ("layout show")
static char   lay_edit[LAYOUT_TEXT_MAX];     // "layout begin" / "layout add" collect a new one here
static size_t lay_edit_len = 0;
static char   lay_err[96];

// The CAN signals of the layout shown, for the receive task (display_data_mutex)
typedef struct {
  uint32_t id;
  uint8_t  ext, start, len, motorola, is_signed;
  uint16_t signal;
} CanDecode;
static CanDecode lay_can[2 * LAYOUT_MAX_SCREENS];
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

lv_color_t gauge_color(const Gauge &g, int32_t raw) {
  float v = gauge_value(g, raw);
  switch (g.color) {
    case COL_DEF:    return (g.b && g.b->g.color) ? g.b->g.color(gauge_base(g, raw)) : COLOR_WHITE;
    case COL_ABOVE:  return v >= g.c1 ? COLOR_RED : COLOR_WHITE;
    case COL_BELOW:  return v < g.c1 ? COLOR_RED : COLOR_WHITE;
    case COL_BELOW0: return (v > 0 && v < g.c1) ? COLOR_RED : COLOR_WHITE;
    case COL_TEMP:   return v < g.c1 ? COLOR_BLUE : v >= g.c2 ? COLOR_RED : COLOR_WHITE;
    case COL_RANGE:  return (v < g.c1 || v > g.c2) ? COLOR_RED : COLOR_GREEN;
    default:         return COLOR_WHITE;
  }
}

const char *gauge_text(const Gauge &g, int32_t raw) {    // Text instead of the number, or NULL
  for (uint8_t i = 0; i < g.nmap; i++) if (g.map[i].raw == raw) return g.map[i].text;
  if (g.b && g.b->g.text && !g.nmap) return g.b->g.text(gauge_base(g, raw));
  return NULL;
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
  for (uint8_t i = 0; i < lay.n; i++) {
    Gauge *g[2] = { &lay.s[i].left, &lay.s[i].right };
    for (int k = 0; k < 2; k++) {
      if (g[k]->b) continue;
      CanDecode &d = lay_can[lay_can_n++];
      d.id = g[k]->id; d.ext = g[k]->ext; d.start = g[k]->start; d.len = g[k]->len;
      d.motorola = g[k]->motorola; d.is_signed = g[k]->is_signed; d.signal = g[k]->signal;
    }
  }
  for (int i = SIG_COUNT; i < SIG_TOTAL; i++) signals[i] = SignalState{};
}

// Main loop: take a layout a command staged. True if it did (the caller shows a screen).
bool layout_take() {
  if (!lay_pending) return false;
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  memcpy(&lay, &lay_staged, sizeof(Layout));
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

// The rest of a line: key=value or key="value with spaces", space separated
static bool gauge_keys(Gauge &g, char *p) {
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
    if (!gauge_key(g, k, v)) return false;
  }
  return true;
}

static void gauge_start(Gauge &g) {
  memset(&g, 0, sizeof(Gauge));
  g.factor = 1; g.mul = 1; g.motorola = 1;
  g.decimals = 255;                // Unset: a built-in value's own
  g.color = COL_DEF;
}

static bool gauge_finish(Gauge &g, uint16_t custom_signal) {
  if (!g.b && !g.can) return lay_fail("a gauge needs b= (a built-in value) or c= (a CAN signal)");
  if (g.b && g.can) return lay_fail("a gauge has b= or c=, not both");
  if (g.can) {
    if (!g.len) return lay_fail("n= (length in bits) missing");
    unsigned last = g.motorola ? (g.start / 8) * 8 + 7 - g.start % 8 + g.len : g.start + g.len;
    if (last > 64) return lay_fail("the signal runs past the 8-byte frame");
    if (!g.own_title) return lay_fail("t= (title) missing");
    if (g.color == COL_DEF) g.color = COL_NONE;
    g.signal = custom_signal;
  } else {
    g.signal = g.b->g.signal;
    if (!g.own_title) strlcpy(g.title, g.b->g.title, sizeof(g.title));
  }
  if (g.decimals == 255) g.decimals = g.b ? g.b->g.decimals : 0;
  return true;
}

// Parse text (changed in place) into out. False with lay_err set (and the line) on a mistake.
static bool layout_parse(char *text, Layout &out) {
  memset(&out, 0, sizeof(Layout));
  out.cruise = NO_SCREEN;
  Gauge *g = NULL;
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
    } else if (kind == '+') {
      ok = g ? gauge_keys(*g, rest) : lay_fail("'+' continues a gauge (l or r) line");
    } else {
      ok = lay_fail("a line starts with s, l, r, + or #");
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
  return true;
}

// Boot, before the tasks: the saved layout, or the built-in screens
void load_layout() {
  Preferences p;
  size_t n = 0;
  if (p.begin("glay", true)) {
    n = p.getString("text", lay_text, sizeof(lay_text));
    p.end();
  }
  if (n) {
    strlcpy(lay_edit, lay_text, sizeof(lay_edit));
    if (layout_parse(lay_edit, lay)) { layout_index(); return; }
    Serial.printf("Saved layout not used: %s\n", lay_err);
  }
  strlcpy(lay_text, DEFAULT_LAYOUT, sizeof(lay_text));
  strlcpy(lay_edit, DEFAULT_LAYOUT, sizeof(lay_edit));
  layout_parse(lay_edit, lay);
  layout_index();
}

static void layout_stage(const Layout &l) {
  xSemaphoreTake(display_data_mutex, portMAX_DELAY);
  memcpy(&lay_staged, &l, sizeof(Layout));
  lay_pending = true;
  xSemaphoreGive(display_data_mutex);
}

// layout [show] | layout keys [json] | layout begin | layout add <line> | layout check | layout commit | layout reset
void cmd_layout(char *a, char *rest, Print &out) {
  if (!a || !strcmp(a, "show")) {
    out.print(lay_text);
    if (!*lay_text || lay_text[strlen(lay_text) - 1] != '\n') out.println();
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
    lay_edit[0] = 0;
    out.println("ok");
  } else if (!strcmp(a, "add")) {
    const char *t = rest ? rest : "";
    size_t n = strlen(t);
    if (lay_edit_len + n + 2 > sizeof(lay_edit)) { out.println("error: the layout is too long"); return; }
    memcpy(lay_edit + lay_edit_len, t, n);
    lay_edit_len += n;
    lay_edit[lay_edit_len++] = '\n';
    lay_edit[lay_edit_len] = 0;
    out.println("ok");
  } else if (!strcmp(a, "check") || !strcmp(a, "commit")) {
    static char work[LAYOUT_TEXT_MAX];
    strlcpy(work, lay_edit, sizeof(work));
    if (!layout_parse(work, lay_parse)) { out.printf("error: %s\n", lay_err); return; }
    if (!strcmp(a, "commit")) {
      Preferences p;
      bool ok = p.begin("glay", false) && p.putString("text", lay_edit) == strlen(lay_edit);
      p.end();
      if (!ok) { out.println("error: flash write failed"); return; }
      strlcpy(lay_text, lay_edit, sizeof(lay_text));
      layout_stage(lay_parse);
    }
    out.printf("ok: %u screens\n", (unsigned)lay_parse.n);
  } else if (!strcmp(a, "reset")) {
    Preferences p;
    if (p.begin("glay", false)) { p.remove("text"); p.end(); }
    strlcpy(lay_text, DEFAULT_LAYOUT, sizeof(lay_text));
    static char work[LAYOUT_TEXT_MAX];
    strlcpy(work, DEFAULT_LAYOUT, sizeof(work));
    layout_parse(work, lay_parse);
    layout_stage(lay_parse);
    out.println("ok: the built-in screens");
  } else {
    out.println("layout [show] | keys [json] | begin | add <line> | check | commit | reset");
  }
}
