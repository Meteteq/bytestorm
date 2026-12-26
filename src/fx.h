// Extra audio effects: wavefolder, stutter and reverb. No hardware dependencies (host testable).
#pragma once
#include <stdint.h>

namespace fx {

static constexpr int kStutterMax = 9600;  // 400 ms at 24 kHz

static inline float clamp1(float x) { return x > 1.0f ? 1.0f : (x < -1.0f ? -1.0f : x); }

// Triangle wavefolder. amt 0..1.
static inline float fold(float x, float amt) {
  if (amt <= 0.001f) return x;
  float y = x * (1.0f + 5.0f * amt);
  while (y > 1.0f || y < -1.0f) y = (y > 1.0f) ? 2.0f - y : -2.0f - y;
  return y;
}

// Records continuously at half rate; while held it repeats the last `len` samples.
struct Stutter {
  int16_t buf[kStutterMax] = {0};
  int w = 0;
  int pos = 0;
  int start = 0;
  int len = 0;
  bool held = false;
  bool odd = false;

  float process(float x, bool hold, int wantLen) {
    if (wantLen < 64) wantLen = 64;
    if (wantLen > kStutterMax) wantLen = kStutterMax;
    if (hold && (!held || wantLen != len)) {
      len = wantLen;
      start = w - len;
      if (start < 0) start += kStutterMax;
      pos = 0;
    }
    held = hold;
    odd = !odd;
    if (!held) {
      if (odd) {
        buf[w] = (int16_t)(clamp1(x) * 32767.0f);
        if (++w >= kStutterMax) w = 0;
      }
      return x;
    }
    int i = start + pos;
    if (i >= kStutterMax) i -= kStutterMax;
    // short fade at both ends of the slice to avoid clicks
    const int edge = pos < len - 1 - pos ? pos : len - 1 - pos;
    const float gain = edge < 48 ? (float)edge / 48.0f : 1.0f;
    const float y = (float)buf[i] * (1.0f / 32767.0f) * gain;
    if (!odd && ++pos >= len) pos = 0;
    return y;
  }
};

template <int N>
struct Line {
  int16_t d[N] = {0};
  int i = 0;
  float lp = 0.0f;
  float comb(float x, float fb) {
    const float y = (float)d[i] * (1.0f / 32767.0f);
    lp += (y - lp) * 0.6f;
    d[i] = (int16_t)(clamp1(x + lp * fb) * 32767.0f);
    if (++i >= N) i = 0;
    return y;
  }
  float allpass(float x) {
    const float y = (float)d[i] * (1.0f / 32767.0f);
    d[i] = (int16_t)(clamp1(x + y * 0.5f) * 32767.0f);
    if (++i >= N) i = 0;
    return y - x * 0.5f;
  }
};

// Small Schroeder reverb: 4 damped combs into 2 allpasses. amt 0..1.
struct Reverb {
  Line<1687> c0;
  Line<1601> c1;
  Line<2053> c2;
  Line<2251> c3;
  Line<347> a0;
  Line<113> a1;

  float process(float x, float amt) {
    const float fb = 0.72f + 0.22f * amt;
    const float in = x * 0.25f * (amt > 0.001f ? 1.0f : 0.0f);
    float wet = c0.comb(in, fb) + c1.comb(in, fb) + c2.comb(in, fb) + c3.comb(in, fb);
    wet = a1.allpass(a0.allpass(wet));
    return amt > 0.001f ? x * (1.0f - amt * 0.35f) + wet * amt : x;
  }
};

}  // namespace fx
