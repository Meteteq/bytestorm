// BYTESTORM ADV - interactive bytebeat synth for M5Stack Cardputer ADV
// Glitch Storm style a/b/c "3D" formula exploration + classic bytebeats + live formula editor.
#include <M5Cardputer.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <math.h>
#include <string.h>

#include "engine.h"
#include "expr.h"
#include "programs_gen.h"

SET_LOOP_TASK_STACK_SIZE(24 * 1024);  // the formula parser is recursive

namespace {

constexpr const char* kVersion = "2.1";
constexpr int kW = 240;
constexpr int kH = 135;
constexpr int kExprMax = 240;
constexpr int kBankSize = 8;
constexpr int kVisY = 31;
constexpr int kVisH = 70;

// ---------------------------------------------------------------- colours
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
struct Theme {
  const char* name;
  uint16_t c[11];
};
constexpr Theme kThemes[] = {
    {"NEON", {rgb(6,6,14), rgb(18,16,34), rgb(28,28,52), rgb(0,230,255), rgb(0,90,110), rgb(255,40,200), rgb(255,176,0), rgb(80,255,120), rgb(255,60,60), rgb(235,235,245), rgb(120,120,150)}},
    {"TERMINAL", {rgb(0,8,0), rgb(4,26,8), rgb(10,48,18), rgb(90,255,120), rgb(30,130,60), rgb(180,255,90), rgb(220,255,140), rgb(60,255,100), rgb(255,90,60), rgb(215,255,215), rgb(90,150,100)}},
    {"EMBER", {rgb(14,6,2), rgb(34,16,6), rgb(56,28,10), rgb(255,170,40), rgb(140,80,10), rgb(255,80,30), rgb(255,210,80), rgb(255,230,120), rgb(255,40,40), rgb(255,240,220), rgb(160,120,90)}},
    {"HICON", {rgb(0,0,0), rgb(30,30,30), rgb(70,70,70), rgb(255,255,0), rgb(200,200,0), rgb(0,255,255), rgb(255,255,255), rgb(0,255,0), rgb(255,0,0), rgb(255,255,255), rgb(200,200,200)}},
};
constexpr int kThemeCount = 4;
uint16_t COL_BG = kThemes[0].c[0];
uint16_t COL_PANEL = kThemes[0].c[1];
uint16_t COL_GRID = kThemes[0].c[2];
uint16_t COL_CYAN = kThemes[0].c[3];
uint16_t COL_CYAN_DIM = kThemes[0].c[4];
uint16_t COL_MAGENTA = kThemes[0].c[5];
uint16_t COL_AMBER = kThemes[0].c[6];
uint16_t COL_GREEN = kThemes[0].c[7];
uint16_t COL_RED = kThemes[0].c[8];
uint16_t COL_WHITE = kThemes[0].c[9];
uint16_t COL_GREY = kThemes[0].c[10];
int g_theme = 0;

// ---------------------------------------------------------------- program slots
struct Slot {
  char name[20];
  const char* expr;  // flash for factory programs, g_userExpr[] for user slots
  const char* author;
  int16_t lo[3], hi[3], def[3];
  uint16_t rate;
  uint8_t wrap;
  bool user;
};

Slot g_slots[kFactoryCount];
constexpr int kUserSlots = 8;
char g_userExpr[kUserSlots][kExprMax + 1];
int g_prog = 0;
char g_curExpr[kExprMax + 1];
bool g_modified = false;
int g_abc[3] = {0, 0, 0};
int g_volume = 60;  // master volume, percent
uint32_t g_volShowUntil = 0;
int g_view = 0;  // 0 scope, 1 raster, 2 bits
bool g_help = false;
int g_helpPage = 0;
bool g_dirtyPrefs = false;
uint32_t g_prefsTouched = 0;

// editor
bool g_edit = false;
char g_editBuf[kExprMax + 1];
int g_editLen = 0;
int g_cursor = 0;
char g_editErr[48] = "";
int g_editErrPos = -1;

// toast
char g_toast[48] = "";
uint32_t g_toastUntil = 0;

Preferences g_prefs;
M5Canvas canvas(&M5Cardputer.Display);
uint16_t g_heat[256];
uint16_t g_raster[kW][kVisH];  // column-major, rgb565
int g_rasterCol = 0;           // next column to write (ring)
uint32_t g_rasterPos = 0;      // history position consumed by raster

void touchPrefs();

void toast(const char* msg) {
  strncpy(g_toast, msg, sizeof(g_toast) - 1);
  g_toast[sizeof(g_toast) - 1] = 0;
  g_toastUntil = millis() + 1600;
}

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---------------------------------------------------------------- persistence
void loadSlots() {
  for (int i = 0; i < kFactoryCount; ++i) {
    const FactoryProgram& f = kFactory[i];
    Slot& s = g_slots[i];
    strncpy(s.name, f.name, sizeof(s.name) - 1);
    s.name[sizeof(s.name) - 1] = 0;
    s.expr = f.expr;
    s.author = f.author;
    for (int k = 0; k < 3; ++k) {
      s.lo[k] = f.lo[k];
      s.hi[k] = f.hi[k];
      s.def[k] = f.def[k];
    }
    s.rate = f.rate;
    s.wrap = f.wrap;
    s.user = strcmp(f.bank, "USER") == 0;
  }
  int u = 0;
  for (int i = 0; i < kFactoryCount; ++i) {
    Slot& s = g_slots[i];
    if (!s.user || u >= kUserSlots) continue;
    strncpy(g_userExpr[u], s.expr, kExprMax);
    g_userExpr[u][kExprMax] = 0;
    s.expr = g_userExpr[u];
    char key[8];
    snprintf(key, sizeof(key), "e%d", u);
    String e = g_prefs.getString(key, "");
    if (e.length() > 0 && e.length() <= kExprMax) {
      strncpy(g_userExpr[u], e.c_str(), kExprMax);
      g_userExpr[u][kExprMax] = 0;
      snprintf(key, sizeof(key), "n%d", u);
      String n = g_prefs.getString(key, "");
      if (n.length() > 0) {
        strncpy(s.name, n.c_str(), sizeof(s.name) - 1);
        s.name[sizeof(s.name) - 1] = 0;
      }
      snprintf(key, sizeof(key), "r%d", u);
      s.rate = (uint16_t)g_prefs.getUShort(key, s.rate);
      snprintf(key, sizeof(key), "d%d", u);
      uint32_t packed = g_prefs.getULong(key, 0xFFFFFFFFu);
      if (packed != 0xFFFFFFFFu) {
        s.def[0] = (int16_t)(packed & 0xFF);
        s.def[1] = (int16_t)((packed >> 8) & 0xFF);
        s.def[2] = (int16_t)((packed >> 16) & 0xFF);
      }
    }
    u++;
  }
}

int userIndexOfSlot(int prog) {
  int u = 0;
  for (int i = 0; i < kFactoryCount; ++i) {
    if (!g_slots[i].user) continue;
    if (i == prog) return u;
    u++;
  }
  return -1;
}

int slotOfUserIndex(int user) {
  int u = 0;
  for (int i = 0; i < kFactoryCount; ++i) {
    if (!g_slots[i].user) continue;
    if (u == user) return i;
    u++;
  }
  return -1;
}

void setUserExpr(int prog, const char* expr) {
  const int u = userIndexOfSlot(prog);
  if (u < 0 || u >= kUserSlots) return;
  strncpy(g_userExpr[u], expr, kExprMax);
  g_userExpr[u][kExprMax] = 0;
  g_slots[prog].expr = g_userExpr[u];
}

void applyVolume() {
  M5Cardputer.Speaker.setVolume((uint8_t)((g_volume * 255 + 50) / 100));
}

void changeVolume(int delta) {
  g_volume = clampi(g_volume + delta, 0, 100);
  applyVolume();
  g_volShowUntil = millis() + 1200;
  touchPrefs();
}

void saveUserSlot(int prog) {
  const int u = userIndexOfSlot(prog);
  if (u < 0) return;
  const Slot& s = g_slots[prog];
  char key[8];
  snprintf(key, sizeof(key), "e%d", u);
  g_prefs.putString(key, s.expr);
  snprintf(key, sizeof(key), "n%d", u);
  g_prefs.putString(key, s.name);
  snprintf(key, sizeof(key), "r%d", u);
  g_prefs.putUShort(key, s.rate);
  snprintf(key, sizeof(key), "d%d", u);
  const uint32_t packed = (uint32_t)(s.def[0] & 0xFF) | ((uint32_t)(s.def[1] & 0xFF) << 8) | ((uint32_t)(s.def[2] & 0xFF) << 16);
  g_prefs.putULong(key, packed);
}

void touchPrefs() {
  g_dirtyPrefs = true;
  g_prefsTouched = millis();
}

void flushPrefs() {
  if (g_dirtyPrefs && millis() - g_prefsTouched > 3000) {
    g_prefs.putUChar("prog", (uint8_t)g_prog);
    g_prefs.putUChar("mvol", (uint8_t)g_volume);
    g_prefs.putUChar("view", (uint8_t)g_view);
    g_dirtyPrefs = false;
  }
}

// ---------------------------------------------------------------- engine glue
int g_tilt[3] = {0, 0, 0};  // live offsets from the motion sensor

void pushAbc() {
  engine::params.a = g_abc[0] + g_tilt[0];
  engine::params.b = g_abc[1] + g_tilt[1];
  engine::params.c = g_abc[2] + g_tilt[2];
}

int rangeLo(int k) { const Slot& s = g_slots[g_prog]; return s.lo[k] < s.hi[k] ? s.lo[k] : s.hi[k]; }
int rangeHi(int k) { const Slot& s = g_slots[g_prog]; return s.lo[k] < s.hi[k] ? s.hi[k] : s.lo[k]; }

bool compileAndRun(const char* expr, bb::CompileResult* outRes) {
  static bb::Code code;  // static: keeps the 2 KB off the loop task stack
  bb::CompileResult r = bb::compile(expr, code);
  if (outRes) *outRes = r;
  if (!r.ok) return false;
  engine::setCode(code);
  return true;
}

void loadProgram(int idx) {
  g_prog = (idx % kFactoryCount + kFactoryCount) % kFactoryCount;
  const Slot& s = g_slots[g_prog];
  strncpy(g_curExpr, s.expr, kExprMax);
  g_curExpr[kExprMax] = 0;
  g_modified = false;
  for (int k = 0; k < 3; ++k) {
    g_abc[k] = clampi(s.def[k], rangeLo(k), rangeHi(k));
    engine::params.driftDepth[k] = (rangeHi(k) - rangeLo(k)) > 20 ? 3 : ((rangeHi(k) - rangeLo(k)) > 8 ? 2 : 1);
  }
  pushAbc();
  engine::params.rateHz = (float)s.rate;
  engine::params.wrap = s.wrap != 0;
  bb::CompileResult r;
  if (!compileAndRun(g_curExpr, &r)) {
    char m[48];
    snprintf(m, sizeof(m), "ERR %s", r.error);
    toast(m);
  } else if (s.author && s.author[0]) {
    char m[48];
    snprintf(m, sizeof(m), "%s by %s", s.name, s.author);
    toast(m);
  }
  touchPrefs();
}

// applies a formula to the current program (saves when it is a user slot)
bool applyFormula(const char* expr, bb::CompileResult* res) {
  if (strlen(expr) > (size_t)kExprMax) {
    if (res) { res->ok = false; res->error = "formula too long"; res->pos = kExprMax; }
    return false;
  }
  if (!compileAndRun(expr, res)) return false;
  strncpy(g_curExpr, expr, kExprMax);
  g_curExpr[kExprMax] = 0;
  Slot& s = g_slots[g_prog];
  if (s.user) {
    setUserExpr(g_prog, g_curExpr);
    saveUserSlot(g_prog);
    g_modified = false;
  } else {
    g_modified = strcmp(s.expr, g_curExpr) != 0;
  }
  return true;
}

// copy the current sound into user slot u (0..7)
void storeToUser(int u, const char* nameOpt) {
  const int dst = slotOfUserIndex(u);
  if (dst < 0) return;
  Slot& d = g_slots[dst];
  const Slot& src = g_slots[g_prog];
  setUserExpr(dst, g_curExpr);
  if (nameOpt && nameOpt[0]) {
    snprintf(d.name, sizeof(d.name), "USR%d %s", u + 1, nameOpt);
  } else {
    // "USRn " + source name without its own prefix
    const char* srcName = src.name;
    const char* sp = strchr(srcName, ' ');
    if ((strncmp(srcName, "GS", 2) == 0 || strncmp(srcName, "USR", 3) == 0) && sp) srcName = sp + 1;
    snprintf(d.name, sizeof(d.name), "USR%d %s", u + 1, srcName);
  }
  for (int k = 0; k < 3; ++k) {
    d.lo[k] = 0;
    d.hi[k] = 31;
    if (rangeHi(k) > 31) d.hi[k] = (int16_t)clampi(rangeHi(k), 31, 255);
    d.def[k] = (int16_t)clampi(g_abc[k], d.lo[k], d.hi[k]);
  }
  d.rate = (uint16_t)clampf(engine::params.rateHz, 100.0f, 65000.0f);
  d.wrap = src.wrap;
  saveUserSlot(dst);
  char m[48];
  snprintf(m, sizeof(m), "STORED > USR%d", u + 1);
  toast(m);
}

void randomizeAbc() {
  for (int k = 0; k < 3; ++k) g_abc[k] = (int)random(rangeLo(k), rangeHi(k) + 1);
  pushAbc();
}

void randomizeAll() {
  loadProgram((int)random(0, kFactoryCount));
  randomizeAbc();
  const float oct = (float)random(-12, 13) / 12.0f;
  engine::params.rateHz = clampf((float)g_slots[g_prog].rate * powf(2.0f, oct), 200.0f, 48000.0f);
  if (random(0, 3) == 0) {
    engine::params.filterMode = (uint8_t)random(1, engine::FLT_COUNT);
    engine::params.cutoffHz = (float)random(300, 6000);
    engine::params.reso = (float)random(0, 80) / 100.0f;
  }
  toast("DICE: EVERYTHING");
}

// ---------------------------------------------------------------- SD card
constexpr int kSdSck = 40, kSdMiso = 39, kSdMosi = 14, kSdCs = 12;
bool g_sdOk = false;

bool sdReady() {
  if (g_sdOk && SD.exists("/bytestorm")) return true;
  SD.end();
  SPI.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
  g_sdOk = SD.begin(kSdCs, SPI, 20000000);
  if (!g_sdOk) return false;
  SD.mkdir("/bytestorm");
  SD.mkdir("/bytestorm/presets");
  SD.mkdir("/bytestorm/rec");
  return true;
}

// first unused number 1..999 for a path pattern, or 0 when full
int nextFree(const char* pattern, char* path, size_t n) {
  for (int i = 1; i <= 999; ++i) {
    snprintf(path, n, pattern, i);
    if (!SD.exists(path)) return i;
  }
  return 0;
}

// ---------------------------------------------------------------- WAV recording
File g_wav;
bool g_recording = false;
uint32_t g_recSamples = 0;
constexpr uint32_t kRecMaxSamples = engine::kRecRate * 600;  // 10 minutes

void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i)); }

void writeWavHeader(uint32_t samples) {
  uint8_t h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,2,0,16,0,'d','a','t','a',0,0,0,0};
  put32(h + 4, 36 + samples * 2);
  put32(h + 24, engine::kRecRate);
  put32(h + 28, engine::kRecRate * 2);
  put32(h + 40, samples * 2);
  g_wav.seek(0);
  g_wav.write(h, sizeof(h));
}

void stopRecording() {
  if (!g_recording) return;
  engine::recStop();
  g_recording = false;
  static int16_t tail[512];
  int n;
  while ((n = engine::recRead(tail, 512)) > 0) {
    if (g_wav.write((const uint8_t*)tail, (size_t)n * 2) != (size_t)n * 2) break;
    g_recSamples += (uint32_t)n;
  }
  writeWavHeader(g_recSamples);
  g_wav.close();
  toast(engine::recDropped() ? "SAVED (card slow: gaps)" : "WAV SAVED");
}

void startRecording() {
  char path[40];
  if (!sdReady()) { toast("NO SD CARD"); return; }
  if (!nextFree("/bytestorm/rec/BS%03d.wav", path, sizeof(path))) { toast("REC FOLDER FULL"); return; }
  g_wav = SD.open(path, FILE_WRITE);
  if (!g_wav) { g_sdOk = false; toast("SD WRITE FAILED"); return; }
  g_recSamples = 0;
  writeWavHeader(0);
  g_recording = true;
  engine::recStart();
  toast("RECORDING");
}

void pumpRecording() {
  if (!g_recording) return;
  static int16_t chunk[1024];
  int n;
  while ((n = engine::recRead(chunk, 1024)) > 0) {
    if (g_wav.write((const uint8_t*)chunk, (size_t)n * 2) != (size_t)n * 2) {
      stopRecording();
      g_sdOk = false;
      toast("SD FULL OR REMOVED");
      return;
    }
    g_recSamples += (uint32_t)n;
    if (n < 1024) break;
  }
  if (g_recSamples >= kRecMaxSamples) stopRecording();
}

// ---------------------------------------------------------------- SD presets
int g_presetNo = 0;

void savePreset() {
  char path[48];
  if (!sdReady()) { toast("NO SD CARD"); return; }
  const int no = nextFree("/bytestorm/presets/%03d.bsp", path, sizeof(path));
  if (!no) { toast("PRESETS FULL"); return; }
  File f = SD.open(path, FILE_WRITE);
  if (!f) { g_sdOk = false; toast("SD WRITE FAILED"); return; }
  const engine::Params& P = engine::params;
  f.printf("expr=%s\n", g_curExpr);
  f.printf("abc=%d %d %d\n", g_abc[0], g_abc[1], g_abc[2]);
  f.printf("rate=%d\nstep=%d\nbits=%d\nwrap=%d\n", (int)P.rateHz, (int)P.step, (int)P.bits, P.wrap ? 1 : 0);
  f.printf("filter=%d %d %d\n", (int)P.filterMode, (int)P.cutoffHz, (int)(P.reso * 100.0f));
  f.printf("echo=%d %d\n", (int)(P.echo * 100.0f + 0.5f), (int)P.echoMs);
  f.printf("fx=%d %d\n", (int)(P.fold * 100.0f + 0.5f), (int)(P.reverb * 100.0f + 0.5f));
  f.close();
  g_presetNo = no;
  char m[48];
  snprintf(m, sizeof(m), "SAVED PRESET %03d", no);
  toast(m);
}

// Reads one line; returns false at end of file. Over-long lines come back empty.
bool readLine(File& f, char* out, int cap) {
  int n = 0, c = -1;
  bool any = false, over = false;
  while ((c = f.read()) >= 0) {
    any = true;
    if (c == '\n') break;
    if (c == '\r') continue;
    if (n < cap - 1) out[n++] = (char)c;
    else over = true;
  }
  out[over ? 0 : n] = 0;
  return any;
}

// SD files are untrusted: every value is length checked and clamped.
bool applyPresetFile(File& f) {
  static char line[kExprMax + 16];
  static char expr[kExprMax + 1];
  expr[0] = 0;
  int a = 0, b = 0, c = 0, rate = 8000, step = 1, bits = 8, wrap = 0;
  int fm = 0, cut = 2400, res = 30, ea = 0, ems = 180, fo = 0, rv = 0;
  int lines = 0;
  while (lines++ < 32 && readLine(f, line, sizeof(line))) {
    if (!strncmp(line, "expr=", 5) && strlen(line + 5) <= (size_t)kExprMax) strcpy(expr, line + 5);
    else if (!strncmp(line, "abc=", 4)) sscanf(line + 4, "%d %d %d", &a, &b, &c);
    else if (!strncmp(line, "rate=", 5)) rate = atoi(line + 5);
    else if (!strncmp(line, "step=", 5)) step = atoi(line + 5);
    else if (!strncmp(line, "bits=", 5)) bits = atoi(line + 5);
    else if (!strncmp(line, "wrap=", 5)) wrap = atoi(line + 5);
    else if (!strncmp(line, "filter=", 7)) sscanf(line + 7, "%d %d %d", &fm, &cut, &res);
    else if (!strncmp(line, "echo=", 5)) sscanf(line + 5, "%d %d", &ea, &ems);
    else if (!strncmp(line, "fx=", 3)) sscanf(line + 3, "%d %d", &fo, &rv);
  }
  bb::CompileResult r;
  if (!expr[0] || !compileAndRun(expr, &r)) return false;
  strcpy(g_curExpr, expr);
  g_modified = true;
  g_abc[0] = clampi(a, -255, 255);
  g_abc[1] = clampi(b, -255, 255);
  g_abc[2] = clampi(c, -255, 255);
  pushAbc();
  engine::Params& P = engine::params;
  P.rateHz = (float)clampi(rate, 100, 64000);
  P.step = clampi(step, 1, 16);
  P.bits = clampi(bits, 1, 8);
  P.wrap = wrap != 0;
  P.filterMode = (uint8_t)clampi(fm, 0, engine::FLT_COUNT - 1);
  P.cutoffHz = (float)clampi(cut, 40, 16000);
  P.reso = (float)clampi(res, 0, 95) / 100.0f;
  P.echo = (float)clampi(ea, 0, 90) / 100.0f;
  P.echoMs = (float)clampi(ems, 10, 490);
  P.fold = (float)clampi(fo, 0, 100) / 100.0f;
  P.reverb = (float)clampi(rv, 0, 100) / 100.0f;
  return true;
}

void loadNextPreset() {
  if (!sdReady()) { toast("NO SD CARD"); return; }
  char path[48];
  for (int tries = 0; tries < 999; ++tries) {
    g_presetNo = g_presetNo % 999 + 1;
    snprintf(path, sizeof(path), "/bytestorm/presets/%03d.bsp", g_presetNo);
    if (!SD.exists(path)) continue;
    File f = SD.open(path, FILE_READ);
    const bool ok = f && applyPresetFile(f);
    if (f) f.close();
    char m[48];
    snprintf(m, sizeof(m), ok ? "PRESET %03d" : "PRESET %03d IS BAD", g_presetNo);
    toast(m);
    return;
  }
  toast("NO PRESETS YET (fn+o)");
}

// ---------------------------------------------------------------- undo
struct Snapshot {
  bool valid = false;
  int prog = 0;
  int abc[3] = {0, 0, 0};
  float rate = 8000.0f;
  char expr[kExprMax + 1] = "";
} g_undo;

Snapshot snapshotNow() {
  Snapshot s;
  s.valid = true;
  s.prog = g_prog;
  memcpy(s.abc, g_abc, sizeof(s.abc));
  s.rate = engine::params.rateHz;
  strcpy(s.expr, g_curExpr);
  return s;
}

void takeSnapshot() { g_undo = snapshotNow(); }

void undo() {
  if (!g_undo.valid) { toast("NOTHING TO UNDO"); return; }
  const Snapshot redo = snapshotNow();
  const Snapshot target = g_undo;
  loadProgram(target.prog);
  bb::CompileResult r;
  if (compileAndRun(target.expr, &r)) {
    strcpy(g_curExpr, target.expr);
    g_modified = strcmp(g_slots[g_prog].expr, g_curExpr) != 0;
  }
  memcpy(g_abc, target.abc, sizeof(g_abc));
  engine::params.rateHz = target.rate;
  pushAbc();
  g_undo = redo;
  toast("UNDO (again = redo)");
}

// ---------------------------------------------------------------- guarded store
void storeConfirmed(int u) {
  static int armed = -1;
  static uint32_t armedAt = 0;
  char key[8];
  snprintf(key, sizeof(key), "e%d", u);
  if (g_prefs.isKey(key) && !(armed == u && millis() - armedAt < 2500)) {
    armed = u;
    armedAt = millis();
    char m[48];
    snprintf(m, sizeof(m), "AGAIN to overwrite USR%d", u + 1);
    toast(m);
    return;
  }
  armed = -1;
  storeToUser(u, nullptr);
}

// ---------------------------------------------------------------- tilt
bool g_tiltOn = false;
float g_tiltX0 = 0.0f, g_tiltY0 = 0.0f;

void toggleTilt() {
  float x = 0, y = 0, z = 0;
  if (!g_tiltOn) {
    if (!M5.Imu.isEnabled()) { toast("NO MOTION SENSOR"); return; }
    M5.Imu.update();
    M5.Imu.getAccel(&x, &y, &z);
    g_tiltX0 = x;
    g_tiltY0 = y;
  }
  g_tiltOn = !g_tiltOn;
  g_tilt[0] = g_tilt[1] = 0;
  pushAbc();
  toast(g_tiltOn ? "TILT ON" : "TILT OFF");
}

void pollTilt() {
  static uint32_t last = 0;
  if (!g_tiltOn || millis() - last < 30) return;
  last = millis();
  float x = 0, y = 0, z = 0;
  M5.Imu.update();
  M5.Imu.getAccel(&x, &y, &z);
  g_tilt[0] = clampi((int)lroundf((x - g_tiltX0) * 24.0f), -24, 24);
  g_tilt[1] = clampi((int)lroundf((y - g_tiltY0) * 24.0f), -24, 24);
  pushAbc();
}

// ---------------------------------------------------------------- fn layer
bool g_full = false;
int g_stutterSel = 1;
constexpr int kHelpPages = 4;

void buildHeat();

void applyTheme(int i) {
  g_theme = ((i % kThemeCount) + kThemeCount) % kThemeCount;
  const uint16_t* c = kThemes[g_theme].c;
  COL_BG = c[0]; COL_PANEL = c[1]; COL_GRID = c[2]; COL_CYAN = c[3]; COL_CYAN_DIM = c[4]; COL_MAGENTA = c[5];
  COL_AMBER = c[6]; COL_GREEN = c[7]; COL_RED = c[8]; COL_WHITE = c[9]; COL_GREY = c[10];
  buildHeat();
}

// returns true when the key belongs to the fn layer
bool fxKey(uint8_t k, bool shift) {
  engine::Params& P = engine::params;
  static const int lens[4] = {1200, 2400, 4800, 9600};
  static const char* lenName[4] = {"50ms", "100ms", "200ms", "400ms"};
  char m[48];
  switch (k) {
    case 'q': case 'a':
      P.fold = clampf(P.fold + (k == 'q' ? 0.05f : -0.05f), 0.0f, 1.0f);
      snprintf(m, sizeof(m), "WAVEFOLD %d%%", (int)(P.fold * 100.0f + 0.5f));
      toast(m);
      break;
    case 'w': case 's':
      P.reverb = clampf(P.reverb + (k == 'w' ? 0.05f : -0.05f), 0.0f, 1.0f);
      snprintf(m, sizeof(m), "REVERB %d%%", (int)(P.reverb * 100.0f + 0.5f));
      toast(m);
      break;
    case 'e':
      P.stutter = !P.stutter;
      toast(P.stutter ? "STUTTER ON" : "STUTTER OFF");
      break;
    case 'd':
      g_stutterSel = (g_stutterSel + 1) % 4;
      P.stutterLen = lens[g_stutterSel];
      snprintf(m, sizeof(m), "STUTTER %s", lenName[g_stutterSel]);
      toast(m);
      break;
    case 't':
      P.tapeStop = !P.tapeStop;
      toast(P.tapeStop ? "TAPE STOP" : "TAPE GO");
      break;
    case 'g': toggleTilt(); break;
    case 'r':
      if (g_recording) stopRecording();
      else startRecording();
      break;
    case 'o': savePreset(); break;
    case 'l': takeSnapshot(); loadNextPreset(); break;
    case 'z': undo(); break;
    case 'c':
      applyTheme(g_theme + 1);
      g_prefs.putUChar("theme", (uint8_t)g_theme);
      snprintf(m, sizeof(m), "THEME %s", kThemes[g_theme].name);
      toast(m);
      break;
    case 'f': g_full = !g_full; break;
    case 'x':
      P.fold = 0.0f;
      P.reverb = 0.0f;
      P.stutter = false;
      P.tapeStop = false;
      if (g_tiltOn) toggleTilt();
      toast("NEW FX OFF");
      break;
    case 'p':  // turn the screen a quarter; remembered
      M5Cardputer.Display.setRotation((M5Cardputer.Display.getRotation() + 1) & 3);
      M5Cardputer.Display.fillScreen(0);
      g_prefs.putUChar("rot", (uint8_t)(M5Cardputer.Display.getRotation() & 3));
      toast("SCREEN ROTATED");
      break;
    default: return false;  // arrows etc. keep their normal meaning
  }
  (void)shift;
  return true;
}

void drawFxStatus() {
  const engine::Params& P = engine::params;
  canvas.setTextColor(COL_CYAN);
  if (P.fold > 0.001f) canvas.print("FLD ");
  if (P.reverb > 0.001f) canvas.print("RVB ");
  if (P.stutter) canvas.print("STT ");
  if (P.tapeStop) canvas.print("TAPE ");
  if (g_tiltOn) canvas.print("TILT ");
}

void drawRecBadge() {
  if (!g_recording) return;
  const uint32_t sec = g_recSamples / engine::kRecRate;
  canvas.fillRect(2, kVisY + 11, 54, 10, COL_PANEL);
  if ((millis() / 500) % 2 == 0) canvas.fillCircle(8, kVisY + 16, 3, COL_RED);
  canvas.setTextColor(COL_WHITE);
  canvas.setCursor(15, kVisY + 12);
  canvas.printf("%lu:%02lu", (unsigned long)(sec / 60), (unsigned long)(sec % 60));
}

// mirrored kaleidoscope of the last audio bytes
void drawFull() {
  const uint32_t hw = engine::telem.histWrite;
  for (int y = 0; y < 17; ++y) {
    for (int x = 0; x < 30; ++x) {
      const uint8_t v = engine::history[(hw - (uint32_t)((29 - x) * (29 - x) + (16 - y) * (16 - y)) * 4u) & engine::kHistMask];
      const uint16_t col = g_heat[v];
      const int px = x * 4, py = y * 4;
      canvas.fillRect(px, py, 4, 4, col);
      canvas.fillRect(kW - 4 - px, py, 4, 4, col);
      canvas.fillRect(px, kH - 4 - py, 4, 4, col);
      canvas.fillRect(kW - 4 - px, kH - 4 - py, 4, 4, col);
    }
  }
  drawRecBadge();
  if (millis() < g_toastUntil) {
    canvas.setTextColor(COL_WHITE);
    canvas.setCursor(2, kH - 9);
    canvas.print(g_toast);
  }
}

// ---------------------------------------------------------------- keyboard
constexpr uint8_t K_ENTER = 0x0D;
constexpr uint8_t K_DEL = 0x08;
constexpr uint8_t K_TAB = 0x09;

bool g_prevDown[128];
uint32_t g_downAt[128];
uint32_t g_lastRep[128];
char g_rawOf[128];

char baseKey(char ch) {
  if (ch >= 'A' && ch <= 'Z') return (char)(ch + 32);
  static const char* shifted = "~!@#$%^&*()_+{}|:\"<>?";
  static const char* plain = "`1234567890-=[]\\;',./";
  const char* p = strchr(shifted, ch);
  if (p && ch) return plain[p - shifted];
  return ch;
}

void drawFrameNow();

bool isRepeatable(uint8_t k) {
  return strchr("qawsedrfzxtgyhujikolnm-=[]", (char)k) != nullptr && k != 0;
}

void adjustAbc(int k, int delta) {
  g_abc[k] = clampi(g_abc[k] + delta, rangeLo(k), rangeHi(k));
  pushAbc();
}

const char* filterName(uint8_t m) {
  switch (m) {
    case engine::FLT_LP: return "LP";
    case engine::FLT_BP: return "BP";
    case engine::FLT_HP: return "HP";
    default: return "--";
  }
}

void enterEditor() {
  g_edit = true;
  strncpy(g_editBuf, g_curExpr, kExprMax);
  g_editBuf[kExprMax] = 0;
  g_editLen = (int)strlen(g_editBuf);
  g_cursor = g_editLen;
  g_editErr[0] = 0;
  g_editErrPos = -1;
}

void editorKey(uint8_t k, char raw, bool fn, bool repeat) {
  if (fn && (k == ',' || k == '/' || k == ';' || k == '.')) {
    if (k == ',') g_cursor = clampi(g_cursor - 1, 0, g_editLen);
    if (k == '/') g_cursor = clampi(g_cursor + 1, 0, g_editLen);
    if (k == ';') g_cursor = clampi(g_cursor - 40, 0, g_editLen);
    if (k == '.') g_cursor = clampi(g_cursor + 40, 0, g_editLen);
    return;
  }
  if (k == K_DEL) {
    if (fn) {
      if (g_cursor < g_editLen) {
        memmove(g_editBuf + g_cursor, g_editBuf + g_cursor + 1, (size_t)(g_editLen - g_cursor));
        g_editLen--;
      }
    } else if (g_cursor > 0) {
      memmove(g_editBuf + g_cursor - 1, g_editBuf + g_cursor, (size_t)(g_editLen - g_cursor + 1));
      g_cursor--;
      g_editLen--;
    }
    g_editErrPos = -1;
    return;
  }
  if (repeat) return;
  if (k == K_ENTER) {
    bb::CompileResult r;
    takeSnapshot();
    if (applyFormula(g_editBuf, &r)) {
      g_edit = false;
      toast(g_slots[g_prog].user ? "FORMULA SAVED" : "FORMULA LIVE  ctrl+1-8 store");
    } else {
      snprintf(g_editErr, sizeof(g_editErr), "%s", r.error);
      g_editErrPos = r.pos;
    }
    return;
  }
  if (k == K_TAB || (k == '`' && raw == '`')) {
    g_edit = false;
    return;
  }
  if (raw >= 32 && raw < 127 && g_editLen < kExprMax) {
    memmove(g_editBuf + g_cursor + 1, g_editBuf + g_cursor, (size_t)(g_editLen - g_cursor + 1));
    g_editBuf[g_cursor] = raw;
    g_cursor++;
    g_editLen++;
    g_editErrPos = -1;
  }
}

void playKey(uint8_t k, bool shift, bool ctrl, bool accel, bool fn) {
  engine::Params& P = engine::params;
  const int stepMul = (shift ? 4 : 1) * (accel ? 3 : 1);
  char m[48];
  if (g_help) {
    if (k == '/' || k == '.') { g_helpPage = (g_helpPage + 1) % kHelpPages; return; }
    if (k == ',' || k == ';') { g_helpPage = (g_helpPage + kHelpPages - 1) % kHelpPages; return; }
    g_help = false;
    return;
  }
  if (fn && fxKey(k, shift)) return;
  if (strchr(",/;.12345678", (char)k) != nullptr || k == K_ENTER || k == K_DEL) takeSnapshot();
  if (k >= '1' && k <= '8' && !ctrl) {
    loadProgram((g_prog / kBankSize) * kBankSize + (k - '1'));
    return;
  }
  if (k >= '1' && k <= '8') {
    const int n = k - '1';
    if (ctrl) { storeConfirmed(n); return; }
    const int bank = g_prog / kBankSize;
    loadProgram(bank * kBankSize + n);
    return;
  }
  switch (k) {
    case ',': loadProgram(g_prog - 1); break;
    case '/': loadProgram(g_prog + 1); break;
    case ';': loadProgram(g_prog - kBankSize); break;
    case '.': loadProgram(g_prog + kBankSize); break;
    case 'q': adjustAbc(0, stepMul); break;
    case 'a': adjustAbc(0, -stepMul); break;
    case 'w': adjustAbc(1, stepMul); break;
    case 's': adjustAbc(1, -stepMul); break;
    case 'e': adjustAbc(2, stepMul); break;
    case 'd': adjustAbc(2, -stepMul); break;
    case 'r': P.rateHz = clampf(P.rateHz * powf(2.0f, (shift ? 12.0f : 1.0f) / 12.0f), 100.0f, 64000.0f); break;
    case 'f': P.rateHz = clampf(P.rateHz / powf(2.0f, (shift ? 12.0f : 1.0f) / 12.0f), 100.0f, 64000.0f); break;
    case 'z': P.step = clampi(P.step - 1, 1, 16); break;
    case 'x': P.step = clampi(P.step + 1, 1, 16); break;
    case 't':
      P.cutoffHz = clampf(P.cutoffHz * (shift ? 2.0f : 1.12f), 40.0f, 16000.0f);
      if (P.filterMode == engine::FLT_OFF) P.filterMode = engine::FLT_LP;
      break;
    case 'g':
      P.cutoffHz = clampf(P.cutoffHz / (shift ? 2.0f : 1.12f), 40.0f, 16000.0f);
      if (P.filterMode == engine::FLT_OFF) P.filterMode = engine::FLT_LP;
      break;
    case 'y': P.reso = clampf(P.reso + 0.05f, 0.0f, 0.95f); break;
    case 'h': P.reso = clampf(P.reso - 0.05f, 0.0f, 0.95f); break;
    case 'b':
      P.filterMode = (uint8_t)((P.filterMode + 1) % engine::FLT_COUNT);
      snprintf(m, sizeof(m), "FILTER %s", filterName(P.filterMode));
      toast(m);
      break;
    case 'u': P.bits = clampi(P.bits + 1, 1, 8); break;
    case 'j': P.bits = clampi(P.bits - 1, 1, 8); break;
    case 'i': P.echo = clampf(P.echo + 0.05f, 0.0f, 0.9f); break;
    case 'k': P.echo = clampf(P.echo - 0.05f, 0.0f, 0.9f); break;
    case 'o': P.echoMs = clampf(P.echoMs + (shift ? 50.0f : 10.0f), 10.0f, 490.0f); break;
    case 'l': P.echoMs = clampf(P.echoMs - (shift ? 50.0f : 10.0f), 10.0f, 490.0f); break;
    case ' ':
      P.loopOn = !P.loopOn;
      toast(P.loopOn ? "LOOP ON" : "LOOP OFF");
      break;
    case 'n': P.loopPow = clampi(P.loopPow - 1, 6, 17); break;
    case 'm': P.loopPow = clampi(P.loopPow + 1, 6, 17); break;
    case 'v':
      P.reverse = !P.reverse;
      toast(P.reverse ? "REVERSE" : "FORWARD");
      break;
    case '\'':
      P.drift = !P.drift;
      toast(P.drift ? "DRIFT ON" : "DRIFT OFF");
      break;
    case '[': P.driftHz = clampf(P.driftHz / 1.25f, 0.02f, 8.0f); break;
    case ']': P.driftHz = clampf(P.driftHz * 1.25f, 0.02f, 8.0f); break;
    case K_ENTER:
      if (shift) randomizeAll();
      else { randomizeAbc(); toast("DICE: A B C"); }
      break;
    case K_DEL:
      if (ctrl) {
        stopRecording();
        toast("REBOOT > LAUNCHER");
        drawFrameNow();
        delay(400);
        ESP.restart();
      }
      loadProgram(g_prog);
      P.loopOn = false;
      P.reverse = false;
      P.step = 1;
      P.bits = 8;
      toast("PROGRAM RESET");
      break;
    case '\\':
      engine::resetTime();
      toast("t = 0");
      break;
    case 'p':
      P.mute = !P.mute;
      toast(P.mute ? "MUTE" : "UNMUTE");
      break;
    case '-': changeVolume(shift ? -1 : -5); break;
    case '=': changeVolume(shift ? 1 : 5); break;
    case 'c':
      g_view = (g_view + 1) % 3;
      touchPrefs();
      break;
    case K_TAB: enterEditor(); break;
    case '`':
      g_help = true;
      g_helpPage = 0;
      break;
    default: break;
  }
}

void pollKeys() {
  Keyboard_Class::KeysState& ks = M5Cardputer.Keyboard.keysState();
  bool now[128];
  memset(now, 0, sizeof(now));
  for (char ch : ks.word) {
    const uint8_t b = (uint8_t)baseKey(ch) & 0x7F;
    now[b] = true;
    g_rawOf[b] = ch;
  }
  if (ks.enter) now[K_ENTER] = true;
  if (ks.del) now[K_DEL] = true;
  if (ks.tab) now[K_TAB] = true;

  const uint32_t ms = millis();
  for (int k = 1; k < 128; ++k) {
    if (now[k] && !g_prevDown[k]) {
      g_downAt[k] = ms;
      g_lastRep[k] = ms;
      if (g_edit) editorKey((uint8_t)k, g_rawOf[k], ks.fn, false);
      else playKey((uint8_t)k, ks.shift, ks.ctrl, false, ks.fn);
    } else if (now[k] && g_prevDown[k]) {
      const uint32_t held = ms - g_downAt[k];
      const bool rep = g_edit ? (k == K_DEL || (ks.fn && strchr(",/;.", k))) : isRepeatable((uint8_t)k);
      if (rep && held > 380 && ms - g_lastRep[k] > 65) {
        g_lastRep[k] = ms;
        if (g_edit) editorKey((uint8_t)k, g_rawOf[k], ks.fn, true);
        else playKey((uint8_t)k, ks.shift, ks.ctrl, held > 1500, ks.fn);
      }
    }
    g_prevDown[k] = now[k];
  }
}

// ---------------------------------------------------------------- serial link (web live panel)
char g_line[320];
int g_lineLen = 0;
bool g_lineOverflow = false;

void reply(const char* s) { Serial.println(s); }

void handleCommand(char* line) {
  while (*line == ' ') line++;
  char* arg = strchr(line, ' ');
  if (arg) { *arg++ = 0; while (*arg == ' ') arg++; } else { arg = line + strlen(line); }
  char out[340];
  if (!strcmp(line, "HELLO") || !strcmp(line, "?")) {
    snprintf(out, sizeof(out), "BYTESTORM %s %d", kVersion, kFactoryCount);
    reply(out);
  } else if (!strcmp(line, "LIST")) {
    for (int i = 0; i < kFactoryCount; ++i) {
      const Slot& s = g_slots[i];
      snprintf(out, sizeof(out), "PRG %d|%s|%d,%d,%d|%d,%d,%d|%d|%s", i + 1, s.name, s.lo[0], s.lo[1], s.lo[2], s.hi[0], s.hi[1], s.hi[2], s.rate, s.expr);
      reply(out);
    }
    reply("END");
  } else if (!strcmp(line, "P")) {
    loadProgram(atoi(arg) - 1);
    snprintf(out, sizeof(out), "OK %d %s", g_prog + 1, g_slots[g_prog].name);
    reply(out);
  } else if (!strcmp(line, "F")) {
    bb::CompileResult r;
    if (applyFormula(arg, &r)) reply("OK");
    else { snprintf(out, sizeof(out), "ERR %d %s", r.pos, r.error); reply(out); }
  } else if (!strcmp(line, "ABC")) {
    int a = g_abc[0], b = g_abc[1], c = g_abc[2];
    sscanf(arg, "%d %d %d", &a, &b, &c);
    // live link allows the full 0..255 range regardless of the program's knob range
    g_abc[0] = clampi(a, -255, 255);
    g_abc[1] = clampi(b, -255, 255);
    g_abc[2] = clampi(c, -255, 255);
    pushAbc();
    reply("OK");
  } else if (!strcmp(line, "RATE")) {
    const float v = (float)atof(arg);
    if (!isfinite(v)) { reply("ERR 0 bad RATE"); return; }
    engine::params.rateHz = clampf(v, 100.0f, 64000.0f);
    reply("OK");
  } else if (!strcmp(line, "SAVE")) {
    // SAVE <slot 1-8> <rate> <a> <b> <c> <name>|<expr>
    int u = 0, rate = 8000, a = 0, b = 0, c = 0, n = 0;
    if (sscanf(arg, "%d %d %d %d %d %n", &u, &rate, &a, &b, &c, &n) < 5 || u < 1 || u > 8) { reply("ERR 0 bad SAVE"); return; }
    char* rest = arg + n;
    char* bar = strchr(rest, '|');
    if (!bar) { reply("ERR 0 missing |"); return; }
    *bar = 0;
    const char* name = rest;
    const char* expr = bar + 1;
    if (strlen(expr) > (size_t)kExprMax) { reply("ERR 0 formula too long"); return; }
    static bb::Code test;
    bb::CompileResult r = bb::compile(expr, test);
    if (!r.ok) { snprintf(out, sizeof(out), "ERR %d %s", r.pos, r.error); reply(out); return; }
    const int dst = slotOfUserIndex(u - 1);
    if (dst < 0) { reply("ERR 0 no such slot"); return; }
    Slot& d = g_slots[dst];
    snprintf(d.name, sizeof(d.name), "USR%d %.13s", u, name);
    setUserExpr(dst, expr);
    const int vals[3] = {a, b, c};
    for (int k = 0; k < 3; ++k) {
      d.lo[k] = 0;
      d.hi[k] = (int16_t)clampi(vals[k] > 31 ? 255 : 31, 31, 255);
      d.def[k] = (int16_t)clampi(vals[k], 0, d.hi[k]);
    }
    d.rate = (uint16_t)clampi(rate, 100, 64000);
    d.wrap = 0;
    saveUserSlot(dst);
    loadProgram(dst);
    snprintf(out, sizeof(out), "OK %d %s", dst + 1, d.name);
    reply(out);
  } else if (!strcmp(line, "VOL")) {
    g_volume = clampi(atoi(arg), 0, 100);
    applyVolume();
    g_volShowUntil = millis() + 1200;
    touchPrefs();
    snprintf(out, sizeof(out), "OK VOL %d", g_volume);
    reply(out);
  } else if (!strcmp(line, "STATE")) {
    snprintf(out, sizeof(out), "STATE %d %d %d %d %d %d", g_prog + 1, g_abc[0], g_abc[1], g_abc[2], (int)engine::params.rateHz, g_volume);
    reply(out);
  } else if (line[0]) {
    reply("ERR 0 unknown command");
  }
}

void pollSerial() {
  while (Serial.available() > 0) {
    const int ch = Serial.read();
    if (ch < 0) break;
    if (ch == '\n' || ch == '\r') {
      if (g_lineOverflow) {
        g_lineOverflow = false;
        g_lineLen = 0;
        reply("ERR 0 line too long");
      } else if (g_lineLen > 0) {
        g_line[g_lineLen] = 0;
        handleCommand(g_line);
        g_lineLen = 0;
      }
    } else if (g_lineLen < (int)sizeof(g_line) - 1) {
      g_line[g_lineLen++] = (char)ch;
    } else {
      g_lineOverflow = true;
    }
  }
}

// ---------------------------------------------------------------- drawing
void buildHeat() {
  for (int i = 0; i < 256; ++i) {
    const float x = (float)i / 255.0f;
    float r, g, b;
    if (x < 0.33f) {  // navy -> violet
      const float u = x / 0.33f;
      r = 20 + 110 * u; g = 8 + 10 * u; b = 40 + 120 * u;
    } else if (x < 0.66f) {  // violet -> magenta/pink
      const float u = (x - 0.33f) / 0.33f;
      r = 130 + 125 * u; g = 18 + 40 * u; b = 160 + 40 * u;
    } else {  // pink -> cyan-white
      const float u = (x - 0.66f) / 0.34f;
      r = 255 - 120 * u; g = 58 + 197 * u; b = 200 + 55 * u;
    }
    g_heat[i] = rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
  }
  for (int x = 0; x < kW; ++x)
    for (int y = 0; y < kVisH; ++y) g_raster[x][y] = COL_BG;
}

void fmtRate(float hz, char* out, size_t n) {
  if (hz >= 1000.0f) snprintf(out, n, "%.1fk", hz / 1000.0f);
  else snprintf(out, n, "%d", (int)hz);
}

void drawHeader() {
  const Slot& s = g_slots[g_prog];
  canvas.fillRect(0, 0, kW, 12, COL_PANEL);
  const uint16_t badge = s.user ? COL_GREEN : (strncmp(s.name, "GS", 2) == 0 ? COL_MAGENTA : (s.author && s.author[0] ? COL_CYAN : COL_AMBER));
  canvas.fillRect(0, 0, 24, 12, badge);
  canvas.setTextColor(COL_BG);
  canvas.setCursor(3, 2);
  canvas.printf("%03d", g_prog + 1);
  canvas.setTextColor(COL_WHITE);
  canvas.setCursor(28, 2);
  canvas.print(s.name);
  if (g_modified) {
    canvas.setTextColor(COL_AMBER);
    canvas.print("*");
  }
  char rb[16];
  fmtRate(engine::params.rateHz, rb, sizeof(rb));
  char right[32];
  snprintf(right, sizeof(right), "%s x%d", rb, (int)engine::params.step);
  canvas.setTextColor(COL_AMBER);
  canvas.setCursor(kW - 30 - (int)strlen(right) * 6, 2);
  canvas.print(right);
  // level meter
  const int lv = (int)(clampf(engine::telem.level, 0.0f, 1.0f) * 24.0f);
  canvas.fillRect(kW - 27, 3, 24, 6, COL_GRID);
  canvas.fillRect(kW - 27, 3, lv, 6, engine::params.mute ? COL_RED : COL_GREEN);
}

void drawFormula() {
  canvas.fillRect(0, 12, kW, 19, COL_BG);
  canvas.setTextColor(COL_CYAN_DIM);
  const int len = (int)strlen(g_curExpr);
  char line[41];
  for (int row = 0; row < 2; ++row) {
    const int start = row * 40;
    if (start >= len) break;
    int n = len - start;
    if (n > 40) n = 40;
    memcpy(line, g_curExpr + start, (size_t)n);
    line[n] = 0;
    if (row == 1 && len > 80) line[39] = '~';
    canvas.setCursor(0, 14 + row * 9);
    canvas.print(line);
  }
}

uint32_t visStride() {
  const float r = engine::params.rateHz;
  int s = (int)(r / 8000.0f);
  return (uint32_t)clampi(s, 1, 8);
}

void drawScope() {
  const uint32_t hw = engine::telem.histWrite;
  const uint32_t stride = visStride();
  const uint32_t span = (uint32_t)kW * stride;
  // trigger: find a rising crossing through 128 in the window before the display span
  uint32_t start = hw - span - 1;
  for (uint32_t back = 0; back < 600; ++back) {
    const uint32_t i = hw - span - 2 - back;
    const uint8_t v0 = engine::history[i & engine::kHistMask];
    const uint8_t v1 = engine::history[(i + 1) & engine::kHistMask];
    if (v0 < 128 && v1 >= 128) { start = i + 1; break; }
  }
  const int mid = kVisY + kVisH / 2;
  int py = -1;
  for (int x = 0; x < kW; ++x) {
    const uint8_t v = engine::history[(start + (uint32_t)x * stride) & engine::kHistMask];
    const int y = kVisY + kVisH - 1 - (v * (kVisH - 1)) / 255;
    if (y < mid) canvas.drawFastVLine(x, y, mid - y, COL_GRID);
    else canvas.drawFastVLine(x, mid, y - mid + 1, COL_GRID);
    if (py >= 0) canvas.drawLine(x - 1, py, x, y, COL_CYAN);
    else canvas.drawPixel(x, y, COL_CYAN);
    py = y;
  }
}

void updateRaster() {
  constexpr uint32_t kCol = 128;
  const uint32_t hw = engine::telem.histWrite;
  if (hw - g_rasterPos > (uint32_t)kW * kCol || hw < g_rasterPos) g_rasterPos = hw - (uint32_t)kW * kCol;
  // keep the raster from falling more than ~0.6 s behind at high rates
  if (hw - g_rasterPos > 8u * kCol * 8u) g_rasterPos = hw - 8u * kCol * 8u;
  while (hw - g_rasterPos >= kCol) {
    uint16_t* col = g_raster[g_rasterCol];
    for (int y = 0; y < kVisH; ++y) {
      const uint8_t v = engine::history[(g_rasterPos + (uint32_t)(y * (int)kCol / kVisH)) & engine::kHistMask];
      col[y] = g_heat[v];
    }
    g_rasterCol = (g_rasterCol + 1) % kW;
    g_rasterPos += kCol;
  }
}

void drawRaster() {
  for (int x = 0; x < kW; ++x) {
    const int src = (g_rasterCol + x) % kW;
    canvas.pushImage(x, kVisY, 1, kVisH, g_raster[src]);
  }
}

void drawBits() {
  static const uint16_t laneCol[8] = {rgb(255, 40, 80), rgb(255, 120, 0), rgb(255, 210, 0), rgb(120, 255, 60),
                                      rgb(0, 230, 160), rgb(0, 200, 255), rgb(80, 120, 255), rgb(200, 60, 255)};
  const uint32_t hw = engine::telem.histWrite;
  const uint32_t stride = visStride();
  const int laneH = kVisH / 8;  // 8 px
  for (int b = 0; b < 8; ++b) {
    const int y = kVisY + (7 - b) * laneH;
    canvas.drawFastHLine(0, y + laneH - 1, kW, COL_GRID);
  }
  for (int x = 0; x < kW; ++x) {
    const uint8_t v = engine::history[(hw - (uint32_t)(kW - x) * stride) & engine::kHistMask];
    for (int b = 0; b < 8; ++b) {
      if (v & (1 << b)) {
        const int y = kVisY + (7 - b) * laneH;
        canvas.drawFastVLine(x, y + 1, laneH - 2, laneCol[b]);
      }
    }
  }
}

void drawVisual() {
  canvas.fillRect(0, kVisY, kW, kVisH, COL_BG);
  updateRaster();
  if (g_view == 0) drawScope();
  else if (g_view == 1) drawRaster();
  else drawBits();
  static const char* names[3] = {"SCOPE", "RASTER", "BITS"};
  canvas.setTextColor(COL_GREY);
  canvas.setCursor(kW - 6 * (int)strlen(names[g_view]) - 2, kVisY + 1);
  canvas.print(names[g_view]);
  drawRecBadge();
  if (engine::params.loopOn) {
    canvas.setTextColor(COL_MAGENTA);
    canvas.setCursor(2, kVisY + 1);
    canvas.printf("LOOP %d", 1 << engine::params.loopPow);
  }
}

void drawAbc() {
  const int y = kVisY + kVisH + 1;  // 102
  static const char lbl[3] = {'A', 'B', 'C'};
  static const uint16_t cols[3] = {COL_MAGENTA, COL_CYAN, COL_AMBER};
  const int eff[3] = {engine::telem.effA, engine::telem.effB, engine::telem.effC};
  for (int k = 0; k < 3; ++k) {
    const int x = k * 80;
    canvas.fillRect(x, y, 79, 19, COL_PANEL);
    canvas.setTextColor(cols[k]);
    canvas.setCursor(x + 3, y + 2);
    if (rangeLo(k) == rangeHi(k)) {
      canvas.setTextColor(COL_GREY);
      canvas.printf("%c  --", lbl[k]);
      continue;
    }
    canvas.printf("%c %d", lbl[k], g_abc[k]);
    canvas.setTextColor(COL_GREY);
    char rng[16];
    snprintf(rng, sizeof(rng), "%d-%d", rangeLo(k), rangeHi(k));
    canvas.setCursor(x + 76 - 6 * (int)strlen(rng), y + 2);
    canvas.print(rng);
    const int lo = rangeLo(k), hi = rangeHi(k);
    const int span = hi - lo > 0 ? hi - lo : 1;
    const int w = 73;
    canvas.fillRect(x + 3, y + 12, w, 4, COL_GRID);
    const int fill = clampi((g_abc[k] - lo) * w / span, 0, w);
    canvas.fillRect(x + 3, y + 12, fill, 4, cols[k]);
    if (engine::params.drift) {
      const int ex = clampi((eff[k] - lo) * w / span, 0, w - 1);
      canvas.drawFastVLine(x + 3 + ex, y + 10, 8, COL_WHITE);
    }
  }
}

void drawStatus() {
  const int y = 123;
  canvas.fillRect(0, y - 1, kW, kH - y + 1, COL_BG);
  canvas.setCursor(1, y + 2);
  if (millis() < g_toastUntil) {
    canvas.setTextColor(COL_GREEN);
    canvas.print(g_toast);
    return;
  }
  const engine::Params& P = engine::params;
  char buf[24];
  if (P.filterMode != engine::FLT_OFF) {
    canvas.setTextColor(COL_CYAN);
    fmtRate(P.cutoffHz, buf, sizeof(buf));
    canvas.printf("%s%s q%d ", filterName(P.filterMode), buf, (int)(P.reso * 100.0f));
  }
  if (P.echo > 0.001f) {
    canvas.setTextColor(COL_MAGENTA);
    canvas.printf("ECH%d/%d ", (int)(P.echo * 100.0f), (int)P.echoMs);
  }
  if (P.bits < 8) {
    canvas.setTextColor(COL_AMBER);
    canvas.printf("%db ", (int)P.bits);
  }
  if (P.reverse) {
    canvas.setTextColor(COL_RED);
    canvas.print("REV ");
  }
  if (P.drift) {
    canvas.setTextColor(COL_GREEN);
    canvas.printf("DRF%.2f ", P.driftHz);
  }
  if (P.mute) {
    canvas.setTextColor(COL_RED);
    canvas.print("MUTE ");
  }
  drawFxStatus();
  canvas.setTextColor(COL_GREY);
  canvas.setCursor(kW - 6 * 10, y + 2);
  canvas.printf("vol %3d%%", g_volume);
  canvas.setCursor(kW - 6 * 2, y + 2);
  canvas.print(g_help ? "" : "`?");
}

void drawEditor() {
  canvas.fillScreen(COL_BG);
  canvas.fillRect(0, 0, kW, 12, COL_MAGENTA);
  canvas.setTextColor(COL_BG);
  canvas.setCursor(3, 2);
  canvas.print("EDIT FORMULA  ENTER=go  TAB=cancel");
  canvas.setTextColor(COL_GREY);
  canvas.setCursor(3, 15);
  canvas.print("vars t a b c   fn+,/ move  fn+del fwd");
  const int top = 28;
  const bool blink = (millis() / 400) % 2 == 0;
  for (int i = 0; i <= g_editLen && i < kExprMax + 1; ++i) {
    const int row = i / 40, col = i % 40;
    const int x = col * 6, y = top + row * 10;
    if (y > 108) break;
    if (i == g_editErrPos) canvas.fillRect(x, y - 1, 6, 10, COL_RED);
    if (i == g_cursor && blink) canvas.fillRect(x, y - 1, 6, 10, COL_CYAN);
    if (i < g_editLen) {
      canvas.setTextColor(i == g_cursor && blink ? COL_BG : COL_WHITE);
      canvas.setCursor(x, y);
      canvas.print(g_editBuf[i]);
    }
  }
  canvas.setCursor(3, 112);
  if (g_editErr[0] && g_editErrPos >= 0) {
    canvas.setTextColor(COL_RED);
    canvas.printf("ERR @%d: %s", g_editErrPos, g_editErr);
  } else {
    canvas.setTextColor(COL_GREY);
    canvas.printf("%d/%d chars  ops + - * / %% << >> & | ^ ?:", g_editLen, kExprMax);
  }
  canvas.setCursor(3, 124);
  canvas.setTextColor(COL_CYAN_DIM);
  canvas.print(g_slots[g_prog].user ? "user slot: saved on ENTER" : "factory slot: ctrl+1-8 stores");
}

void drawHelp() {
  canvas.fillScreen(COL_BG);
  canvas.fillRect(0, 0, kW, 12, COL_CYAN);
  canvas.setTextColor(COL_BG);
  canvas.setCursor(3, 2);
  canvas.printf("BYTESTORM HELP %d/%d   , / page", g_helpPage + 1, kHelpPages);
  static const char* pages[kHelpPages][12] = {
      {"HOLD fn FOR THE NEW STUFF", "fn q a  wavefolder + / -", "fn w s  reverb + / -", "fn e    stutter   fn d  length",
       "fn t    tape stop", "fn g    tilt to bend A / B", "fn r    record WAV to SD", "fn o l  save / load SD preset",
       "fn z    undo / redo", "fn c    colour theme", "fn f    full screen visual", "fn x FX off  fn p rotate"},
      {", /     prev / next program", "; .     bank up / down (8 per bank)", "1-8     program in bank",
       "q a     A  + / -   (shift = x4)", "w s     B  + / -", "e d     C  + / -", "r f     pitch +/- semi (shift=oct)",
       "z x     t-step - / + (speed)", "enter   dice A B C", "shf+ent dice everything", "del     reset program", "\\       reset t to 0"},
      {"t g     filter cutoff + / -", "y h     resonance + / -", "b       filter LP/BP/HP/off", "u j     bit crush + / -",
       "i k     echo amount + / -", "o l     echo time + / -", "space   loop (stutter) on/off", "n m     loop length - / +",
       "v       reverse time", "'       drift (auto-morph)", "[ ]     drift speed - / +", "p       mute"},
      {"tab     edit formula", "ctrl+1-8 store sound to USR slot", "c       view scope/raster/bits", "- =     master vol (shift=fine)",
       "ctrl+del reboot (back to Launcher)", "`       this help", "GS: Spherical Sound Society", "Classics: viznut tejeez stephth..",
       "Community: r/bytebeat, pouet,", "dollchan, noisebridge posters", "(author shows when loaded)", "USB serial live link @115200"}};
  for (int i = 0; i < 12; ++i) {
    canvas.setTextColor(i % 2 ? COL_WHITE : COL_CYAN);
    canvas.setCursor(3, 15 + i * 10);
    canvas.print(pages[g_helpPage][i]);
  }
}

void drawFrame() {
  canvas.setFont(&fonts::Font0);
  canvas.setTextSize(1);
  if (g_edit) {
    updateRaster();
    drawEditor();
  } else if (g_help) {
    updateRaster();
    drawHelp();
  } else if (g_full) {
    updateRaster();
    drawFull();
  } else {
    drawHeader();
    drawFormula();
    drawVisual();
    drawAbc();
    drawStatus();
  }
  if (millis() < g_volShowUntil) {
    const int bx = 30, by = 48, bw = 180, bh = 38;
    canvas.fillRect(bx, by, bw, bh, COL_PANEL);
    canvas.drawRect(bx, by, bw, bh, COL_CYAN);
    canvas.setTextColor(COL_WHITE);
    canvas.setCursor(bx + 8, by + 6);
    canvas.printf("MASTER VOLUME  %3d%%", g_volume);
    canvas.fillRect(bx + 8, by + 20, bw - 16, 10, COL_GRID);
    canvas.fillRect(bx + 8, by + 20, (bw - 16) * g_volume / 100, 10, engine::params.mute ? COL_RED : COL_CYAN);
  }
  canvas.pushSprite(0, 0);
}

void drawFrameNow() { drawFrame(); }

void splash() {
  // bytebeat plasma intro
  for (int f = 0; f < 24; ++f) {
    for (int y = 0; y < kH; y += 4)
      for (int x = 0; x < kW; x += 4) {
        const int v = ((x ^ y) + f * 9) & ((x + f * 4) >> 1 | 63);
        canvas.fillRect(x, y, 4, 4, g_heat[(v * (f < 16 ? 255 : (24 - f) * 30) / 255) & 255]);
      }
    canvas.pushSprite(0, 0);
  }
  canvas.fillScreen(COL_BG);
  for (int y = 0; y < kH; y += 4) canvas.drawFastHLine(0, y, kW, COL_PANEL);
  canvas.setFont(&fonts::Orbitron_Light_24);
  canvas.setTextColor(COL_MAGENTA);
  canvas.setTextDatum(middle_center);
  canvas.drawString("BYTESTORM", kW / 2 + 1, 52);
  canvas.setTextColor(COL_CYAN);
  canvas.drawString("BYTESTORM", kW / 2, 51);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(COL_AMBER);
  canvas.drawString("ADV bytebeat engine", kW / 2, 78);
  canvas.setTextColor(COL_GREY);
  char v[32];
  snprintf(v, sizeof(v), "v%s  -  %d programs  -  ` = help", kVersion, kFactoryCount);
  canvas.drawString(v, kW / 2, 96);
  canvas.setTextDatum(top_left);
  canvas.pushSprite(0, 0);
}

}  // namespace

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  M5Cardputer.begin(cfg, true);
  M5Cardputer.Display.setRotation(1);
  // if that leaves the panel in portrait, turn it back a quarter
  if (M5Cardputer.Display.width() < M5Cardputer.Display.height()) M5Cardputer.Display.setRotation(0);
  M5Cardputer.Display.setBrightness(110);

  canvas.setColorDepth(16);
  if (!canvas.createSprite(kW, kH)) {  // low memory: fall back to 8-bit colour
    canvas.setColorDepth(8);
    canvas.createSprite(kW, kH);
  }
  canvas.setTextWrap(false);
  buildHeat();
  g_prefs.begin("bytestorm", false);
  if (g_prefs.isKey("rot")) M5Cardputer.Display.setRotation(g_prefs.getUChar("rot", 1) & 3);
  applyTheme(g_prefs.getUChar("theme", 0));
  splash();

  M5Cardputer.Speaker.end();
  auto spk = M5Cardputer.Speaker.config();
  spk.sample_rate = engine::kOutRate;
  spk.dma_buf_len = 256;
  spk.dma_buf_count = 8;
  spk.task_priority = 3;
  M5Cardputer.Speaker.config(spk);
  M5Cardputer.Speaker.begin();

  g_volume = clampi(g_prefs.getUChar("mvol", 60), 0, 100);
  g_view = g_prefs.getUChar("view", 0) % 3;
  applyVolume();
  randomSeed(esp_random());

  loadSlots();
  engine::begin();
  loadProgram(g_prefs.getUChar("prog", 0));
  g_dirtyPrefs = false;

  delay(700);
  if (!g_prefs.getBool("guide2", false)) {  // first run: show the new controls
    g_help = true;
    g_helpPage = 0;
    g_prefs.putBool("guide2", true);
  }
}

void loop() {
  static uint32_t lastFrame = 0;
  M5Cardputer.update();
  pollKeys();
  pollSerial();
  flushPrefs();
  pollTilt();
  pumpRecording();
  const uint32_t ms = millis();
  if (ms - lastFrame >= 33) {
    lastFrame = ms;
    drawFrame();
  }
  delay(2);
}
