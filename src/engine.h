#pragma once
#include <stdint.h>
#include "expr.h"

namespace engine {

static constexpr uint32_t kOutRate = 48000;
static constexpr int kHistBits = 13;
static constexpr int kHistSize = 1 << kHistBits;  // byte history for visuals
static constexpr int kHistMask = kHistSize - 1;

enum FilterMode : uint8_t { FLT_OFF = 0, FLT_LP, FLT_BP, FLT_HP, FLT_COUNT };

// Written by UI core, read by audio task. 32-bit fields: atomic on Xtensa.
struct Params {
  volatile int32_t a = 0, b = 0, c = 0;
  volatile int32_t driftDepth[3] = {1, 1, 1};
  volatile float rateHz = 8000.0f;
  volatile int32_t step = 1;
  volatile bool reverse = false;
  volatile bool loopOn = false;
  volatile int32_t loopPow = 12;  // loop length = 1 << loopPow ticks
  volatile bool wrap = false;     // Glitch Storm style: t > 65536 -> -65536
  volatile bool mute = false;
  volatile uint8_t filterMode = FLT_OFF;
  volatile float cutoffHz = 2400.0f;
  volatile float reso = 0.3f;
  volatile int32_t bits = 8;
  volatile float echo = 0.0f;
  volatile float echoMs = 180.0f;
  volatile bool drift = false;
  volatile float driftHz = 0.25f;
  volatile float fold = 0.0f;
  volatile float reverb = 0.0f;
  volatile bool stutter = false;
  volatile int32_t stutterLen = 2400;  // samples at 24 kHz
  volatile bool tapeStop = false;
};

struct Telemetry {
  volatile int32_t t = 0;
  volatile int32_t effA = 0, effB = 0, effC = 0;
  volatile uint32_t histWrite = 0;  // total evals written (index = histWrite & kHistMask)
  volatile float level = 0.0f;      // output peak 0..1
  volatile uint32_t cpuPermille = 0;
};

extern Params params;
extern Telemetry telem;
extern uint8_t history[kHistSize];

void begin();
// Swap in a new compiled formula. Blocks briefly until the audio task has released the old buffer.
void setCode(const bb::Code& code);
void resetTime();

static constexpr uint32_t kRecRate = 24000;
void recStart();
void recStop();
// Copy up to `max` recorded samples into dst; returns the number copied.
int recRead(int16_t* dst, int max);
uint32_t recDropped();

}  // namespace engine
