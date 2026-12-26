#pragma once
#include <stdint.h>
#include <stddef.h>

// Bytebeat expression VM. Semantics (shared with web/bbexpr.js):
// int32 wrapping arithmetic, shift counts masked to 0..31, x/0 and x%0 -> 0,
// comparisons/logic -> 0 or 1, variables t a b c. Output = result & 255.
namespace bb {

enum Op : uint8_t {
  OP_NUM, OP_T, OP_A, OP_B, OP_C,
  OP_NEG, OP_NOT, OP_LNOT,
  OP_MUL, OP_DIV, OP_MOD, OP_ADD, OP_SUB, OP_SHL, OP_SHR,
  OP_LT, OP_GT, OP_LE, OP_GE, OP_EQ, OP_NE,
  OP_AND, OP_XOR, OP_OR, OP_LAND, OP_LOR, OP_SEL
};

struct Ins {
  uint8_t op;
  int32_t imm;
};

static constexpr int kMaxIns = 256;
static constexpr int kMaxStack = 48;
static constexpr int kMaxNest = 20;  // bracket / prefix-operator / ?: recursion limit

struct Code {
  Ins ins[kMaxIns];
  uint16_t len = 0;
};

struct CompileResult {
  bool ok = false;
  const char* error = "";
  int pos = 0;
};

CompileResult compile(const char* src, Code& out);

static inline int32_t evaluate(const Code& code, int32_t t, int32_t a, int32_t b, int32_t c) {
  int32_t st[kMaxStack];
  int sp = 0;
  const Ins* ip = code.ins;
  const Ins* end = code.ins + code.len;
  for (; ip < end; ++ip) {
    switch (ip->op) {
      case OP_NUM: st[sp++] = ip->imm; break;
      case OP_T: st[sp++] = t; break;
      case OP_A: st[sp++] = a; break;
      case OP_B: st[sp++] = b; break;
      case OP_C: st[sp++] = c; break;
      case OP_NEG: st[sp - 1] = (int32_t)(0u - (uint32_t)st[sp - 1]); break;
      case OP_NOT: st[sp - 1] = ~st[sp - 1]; break;
      case OP_LNOT: st[sp - 1] = st[sp - 1] == 0 ? 1 : 0; break;
      case OP_SEL: {
        const int32_t f = st[--sp];
        const int32_t x = st[--sp];
        st[sp - 1] = st[sp - 1] != 0 ? x : f;
        break;
      }
      default: {
        const int32_t y = st[--sp];
        const int32_t x = st[sp - 1];
        int32_t r;
        switch (ip->op) {
          case OP_MUL: r = (int32_t)((uint32_t)x * (uint32_t)y); break;
          case OP_DIV: r = (y == 0) ? 0 : (y == -1 ? (int32_t)(0u - (uint32_t)x) : x / y); break;
          case OP_MOD: r = (y == 0 || y == -1) ? 0 : x % y; break;
          case OP_ADD: r = (int32_t)((uint32_t)x + (uint32_t)y); break;
          case OP_SUB: r = (int32_t)((uint32_t)x - (uint32_t)y); break;
          case OP_SHL: r = (int32_t)((uint32_t)x << (y & 31)); break;
          case OP_SHR: r = x >> (y & 31); break;
          case OP_LT: r = x < y; break;
          case OP_GT: r = x > y; break;
          case OP_LE: r = x <= y; break;
          case OP_GE: r = x >= y; break;
          case OP_EQ: r = x == y; break;
          case OP_NE: r = x != y; break;
          case OP_AND: r = x & y; break;
          case OP_XOR: r = x ^ y; break;
          case OP_OR: r = x | y; break;
          case OP_LAND: r = (x != 0 && y != 0); break;
          case OP_LOR: r = (x != 0 || y != 0); break;
          default: r = 0; break;
        }
        st[sp - 1] = r;
        break;
      }
    }
  }
  return sp > 0 ? st[0] : 0;
}

}  // namespace bb
