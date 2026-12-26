#include "engine.h"
#include <M5Cardputer.h>
#include <math.h>
#include "fx.h"

namespace engine {

Params params;
Telemetry telem;
uint8_t history[kHistSize];

namespace {

constexpr int kBlock = 480;  // 10 ms at 48 kHz
constexpr int kEchoLen = 24000;  // 500 ms
constexpr float kPi = 3.14159265f;

bb::Code g_code[2];
volatile int g_active = 0;
volatile int g_seen = 0;
volatile uint32_t g_resetReq = 0;

int16_t g_out[3][kBlock];
int16_t g_echo[kEchoLen];

fx::Stutter g_stutter;
fx::Reverb g_reverb;

// single producer (audio task) / single consumer (UI loop)
constexpr uint32_t kRecLen = 12288;
int16_t g_rec[kRecLen];
volatile uint32_t g_recW = 0, g_recR = 0, g_recDrop = 0;
volatile bool g_recOn = false;

struct State {
  int32_t t = 0;
  uint32_t phase = 0;  // 16.16 fractional tick accumulator
  int32_t cur = 128;   // last formula byte
  bool looping = false;
  int32_t loopStart = 0;
  uint32_t resetSeen = 0;
  float dcX = 0.0f, dcY = 0.0f;
  float ic1 = 0.0f, ic2 = 0.0f;
  float cut = 2400.0f;
  int echoW = 0;
  float driftPh = 0.0f;
  float peak = 0.0f;
  float tape = 1.0f;
  float recPrev = 0.0f;
  bool recOdd = false;
} s;

static inline float softClip(float x) {
  if (x > 1.0f) return 1.0f;
  if (x < -1.0f) return -1.0f;
  return x * (1.5f - 0.5f * x * x);
}

void renderBlock(int16_t* out) {
  const int idx = g_active;
  g_seen = idx;
  const bb::Code& code = g_code[idx];

  if (s.resetSeen != g_resetReq) {
    s.resetSeen = g_resetReq;
    s.t = 0;
    s.phase = 0;
    s.looping = false;
  }

  // drift LFO: slow wobble of a/b/c on three phase-offset sines
  int32_t ea = params.a, eb = params.b, ec = params.c;
  if (params.drift) {
    s.driftPh += 2.0f * kPi * params.driftHz * (float)kBlock / (float)kOutRate;
    if (s.driftPh > 2.0f * kPi) s.driftPh -= 2.0f * kPi;
    ea += (int32_t)lroundf(sinf(s.driftPh) * (float)params.driftDepth[0]);
    eb += (int32_t)lroundf(sinf(s.driftPh * 0.5f + 2.1f) * (float)params.driftDepth[1]);
    ec += (int32_t)lroundf(sinf(s.driftPh * 1.5f + 4.2f) * (float)params.driftDepth[2]);
  }
  telem.effA = ea;
  telem.effB = eb;
  telem.effC = ec;

  float rate = params.rateHz;
  if (rate < 50.0f) rate = 50.0f;
  if (rate > 96000.0f) rate = 96000.0f;
  const uint32_t inc = (uint32_t)(rate * 65536.0f / (float)kOutRate);
  const int32_t dir = params.reverse ? -params.step : params.step;
  const bool wrap = params.wrap;

  const bool wantLoop = params.loopOn;
  const int32_t loopLen = (int32_t)1 << params.loopPow;
  if (wantLoop && !s.looping) {
    s.looping = true;
    s.loopStart = s.t & ~(loopLen - 1);
  } else if (!wantLoop) {
    s.looping = false;
  }

  const int bits = params.bits < 1 ? 1 : (params.bits > 8 ? 8 : params.bits);
  const int32_t mask = (0xFF << (8 - bits)) & 0xFF;

  // TPT state-variable filter coefficients (smoothed cutoff)
  const uint8_t fmode = params.filterMode;
  s.cut += (params.cutoffHz - s.cut) * 0.3f;
  float fc = s.cut;
  if (fc > 18000.0f) fc = 18000.0f;
  if (fc < 30.0f) fc = 30.0f;
  const float g = tanf(kPi * fc / (float)kOutRate);
  float res = params.reso;
  if (res < 0.0f) res = 0.0f;
  if (res > 0.97f) res = 0.97f;
  const float k = 2.0f - 2.0f * res;
  const float a1 = 1.0f / (1.0f + g * (g + k));
  const float a2 = g * a1;
  const float a3 = g * a2;

  const float echoAmt = params.echo;
  int echoDelay = (int)(params.echoMs * (float)kOutRate / 1000.0f);
  if (echoDelay < 1) echoDelay = 1;
  if (echoDelay >= kEchoLen) echoDelay = kEchoLen - 1;
  const float fb = echoAmt * 0.85f;
  const bool mute = params.mute;

  const float foldAmt = params.fold;
  const float revAmt = params.reverb;
  const bool stutter = params.stutter;
  const int stutterLen = params.stutterLen;
  const bool tapeStop = params.tapeStop;

  uint32_t hw = telem.histWrite;
  float peak = 0.0f;

  for (int i = 0; i < kBlock; ++i) {
    // tape stop: slow to a halt in about 1 s, spin back up in about 0.3 s
    if (tapeStop) s.tape = s.tape > 0.00002f ? s.tape - 0.00002f : 0.0f;
    else if (s.tape < 1.0f) s.tape = s.tape + 0.00007f > 1.0f ? 1.0f : s.tape + 0.00007f;
    s.phase += s.tape >= 1.0f ? inc : (uint32_t)((float)inc * s.tape);
    while (s.phase >= 65536u) {
      s.phase -= 65536u;
      s.t += dir;
      if (wrap) {
        if (s.t > 65536) s.t = -65536;
        else if (s.t < -65536) s.t = 65536;
      }
      if (s.looping) {
        int32_t off = s.t - s.loopStart;
        if (off >= loopLen || off < 0) s.t = s.loopStart + (int32_t)((uint32_t)off & (uint32_t)(loopLen - 1));
      }
      s.cur = bb::evaluate(code, s.t, ea, eb, ec) & mask;
      history[hw & kHistMask] = (uint8_t)s.cur;
      hw++;
    }

    float x = (float)(s.cur - 128) * (1.0f / 128.0f);
    // DC blocker
    const float y = x - s.dcX + 0.995f * s.dcY;
    s.dcX = x;
    s.dcY = y;
    x = y;

    x = fx::fold(x, foldAmt);

    if (fmode != FLT_OFF) {
      const float v3 = x - s.ic2;
      const float v1 = a1 * s.ic1 + a2 * v3;
      const float v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
      s.ic1 = 2.0f * v1 - s.ic1;
      s.ic2 = 2.0f * v2 - s.ic2;
      if (fmode == FLT_LP) x = v2;
      else if (fmode == FLT_BP) x = v1 * (1.0f + res);
      else x = x - k * v1 - v2;
    }

    x = g_stutter.process(x, stutter, stutterLen);

    if (echoAmt > 0.001f) {
      int r = s.echoW - echoDelay;
      if (r < 0) r += kEchoLen;
      const float d = (float)g_echo[r] * (1.0f / 32767.0f);
      const float wv = softClip(x + d * fb);
      g_echo[s.echoW] = (int16_t)(wv * 32767.0f);
      x = x + d * echoAmt;
    } else {
      g_echo[s.echoW] = 0;
    }
    if (++s.echoW >= kEchoLen) s.echoW = 0;

    x = g_reverb.process(x, revAmt);
    if (s.tape < 0.1f) x *= s.tape * 10.0f;

    x = softClip(x * 0.85f);
    s.recOdd = !s.recOdd;
    if (s.recOdd) {
      s.recPrev = x;
    } else if (g_recOn) {
      const uint32_t wr = g_recW;
      if (wr - g_recR < kRecLen) {
        g_rec[wr % kRecLen] = (int16_t)((s.recPrev + x) * 15000.0f);
        g_recW = wr + 1;
      } else {
        g_recDrop = g_recDrop + 1;
      }
    }
    const float ax = x < 0 ? -x : x;
    if (ax > peak) peak = ax;
    out[i] = mute ? 0 : (int16_t)(x * 30000.0f);
  }

  telem.histWrite = hw;
  telem.t = s.t;
  s.peak = s.peak * 0.8f + peak * 0.2f;
  telem.level = s.peak;
}

void audioTask(void*) {
  int buf = 0;
  for (;;) {
    while (M5Cardputer.Speaker.isPlaying(0) >= 2) vTaskDelay(1);
    const uint32_t t0 = micros();
    renderBlock(g_out[buf]);
    const uint32_t dt = micros() - t0;
    telem.cpuPermille = (dt * 1000u) / 10000u;  // block = 10 ms
    M5Cardputer.Speaker.playRaw(g_out[buf], kBlock, kOutRate, false, 1, 0);
    buf = (buf + 1) % 3;
  }
}

}  // namespace

void begin() {
  g_code[0].len = 0;
  g_code[1].len = 0;
  xTaskCreatePinnedToCore(audioTask, "bytestorm", 6144, nullptr, 5, nullptr, 0);
}

void setCode(const bb::Code& code) {
  const int cur = g_active;
  // wait until the audio task is running the current buffer before overwriting the other one
  for (int i = 0; i < 50 && g_seen != cur; ++i) vTaskDelay(1);
  const int nxt = cur ^ 1;
  g_code[nxt] = code;
  g_active = nxt;
}

void resetTime() { g_resetReq = g_resetReq + 1; }

void recStart() {
  g_recR = g_recW;
  g_recDrop = 0;
  g_recOn = true;
}

void recStop() { g_recOn = false; }

int recRead(int16_t* dst, int max) {
  int n = 0;
  uint32_t r = g_recR;
  while (n < max && r != g_recW) dst[n++] = g_rec[r++ % kRecLen];
  g_recR = r;
  return n;
}

uint32_t recDropped() { return g_recDrop; }

}  // namespace engine
