#include "expr.h"

namespace bb {
namespace {

enum TokKind : uint8_t { TK_NUM, TK_VAR, TK_OP, TK_END };

struct Tok {
  TokKind kind;
  int32_t num;
  char op[3];
  int pos;
};

struct Parser {
  const char* src;
  int p = 0;
  Tok tok{};
  Code* out = nullptr;
  int depth = 0;
  int maxDepth = 0;
  int nodes = 0;
  int nest = 0;
  bool failed = false;
  const char* err = "";
  int errPos = 0;

  void fail(const char* e, int pos) {
    if (!failed) {
      failed = true;
      err = e;
      errPos = pos;
    }
  }

  static bool isDigit(char ch) { return ch >= '0' && ch <= '9'; }
  static bool isAlpha(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'; }
  static int hexVal(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
  }

  void next() {
    if (failed) { tok.kind = TK_END; return; }
    while (src[p] == ' ' || src[p] == '\t' || src[p] == '\n' || src[p] == '\r') p++;
    tok.pos = p;
    const char ch = src[p];
    if (ch == 0) { tok.kind = TK_END; return; }
    if (isDigit(ch)) {
      uint32_t v = 0;
      if (ch == '0' && (src[p + 1] == 'x' || src[p + 1] == 'X')) {
        p += 2;
        bool any = false;
        while (hexVal(src[p]) >= 0) { v = v * 16u + (uint32_t)hexVal(src[p]); p++; any = true; }
        if (!any) { fail("bad hex", tok.pos); tok.kind = TK_END; return; }
      } else {
        while (isDigit(src[p])) { v = v * 10u + (uint32_t)(src[p] - '0'); p++; }
      }
      tok.kind = TK_NUM;
      tok.num = (int32_t)v;
      return;
    }
    if (isAlpha(ch)) {
      const int start = p;
      while (isAlpha(src[p]) || isDigit(src[p])) p++;
      if (p - start == 1) {
        char lc = ch | 0x20;
        if (lc == 't' || lc == 'a' || lc == 'b' || lc == 'c') {
          tok.kind = TK_VAR;
          tok.op[0] = lc;
          tok.op[1] = 0;
          return;
        }
      }
      fail("unknown name", start);
      tok.kind = TK_END;
      return;
    }
    static const char* two[] = {"<<", ">>", "<=", ">=", "==", "!=", "&&", "||"};
    for (const char* t2 : two) {
      if (src[p] == t2[0] && src[p + 1] == t2[1]) {
        tok.kind = TK_OP;
        tok.op[0] = t2[0];
        tok.op[1] = t2[1];
        tok.op[2] = 0;
        p += 2;
        return;
      }
    }
    static const char* one = "+-*/%<>&^|!~?:()";
    for (const char* q = one; *q; ++q) {
      if (*q == ch) {
        tok.kind = TK_OP;
        tok.op[0] = ch;
        tok.op[1] = 0;
        p++;
        return;
      }
    }
    fail("bad character", p);
    tok.kind = TK_END;
  }

  bool isOp(const char* s) const {
    return tok.kind == TK_OP && tok.op[0] == s[0] && tok.op[1] == s[1];
  }

  void bump() {
    if (++nodes > 255) fail("formula too long", tok.pos);
  }

  void emit(uint8_t op, int32_t imm, int stackDelta) {
    if (failed) return;
    if (out->len >= kMaxIns) { fail("formula too long", tok.pos); return; }
    out->ins[out->len].op = op;
    out->ins[out->len].imm = imm;
    out->len++;
    depth += stackDelta;
    if (depth > maxDepth) maxDepth = depth;
    if (maxDepth > kMaxStack) fail("formula too deep", tok.pos);
  }

  void primary() {
    bump();
    if (failed) return;
    if (tok.kind == TK_NUM) { emit(OP_NUM, tok.num, 1); next(); return; }
    if (tok.kind == TK_VAR) {
      const char v = tok.op[0];
      emit(v == 't' ? OP_T : v == 'a' ? OP_A : v == 'b' ? OP_B : OP_C, 0, 1);
      next();
      return;
    }
    if (isOp("(")) {
      next();
      ternary();
      if (!isOp(")")) { fail("expected )", tok.pos); return; }
      next();
      return;
    }
    fail(tok.kind == TK_END ? "unexpected end" : "unexpected symbol", tok.pos);
  }

  void unary() {
    if (failed) return;
    if (tok.kind == TK_OP && tok.op[1] == 0 && (tok.op[0] == '-' || tok.op[0] == '~' || tok.op[0] == '!' || tok.op[0] == '+')) {
      const char o = tok.op[0];
      if (++nest > kMaxNest) { fail("formula too deep", tok.pos); return; }
      next();
      unary();
      nest--;
      bump();
      if (o == '-') emit(OP_NEG, 0, 0);
      else if (o == '~') emit(OP_NOT, 0, 0);
      else if (o == '!') emit(OP_LNOT, 0, 0);
      return;
    }
    primary();
  }

  struct BinOp { const char* s; uint8_t op; };

  template <typename F>
  void level(const BinOp* ops, int n, F nextLevel) {
    nextLevel();
    while (!failed) {
      int found = -1;
      if (tok.kind == TK_OP) {
        for (int i = 0; i < n; ++i) {
          if (tok.op[0] == ops[i].s[0] && tok.op[1] == ops[i].s[1]) { found = i; break; }
        }
      }
      if (found < 0) return;
      next();
      nextLevel();
      bump();
      emit(ops[found].op, 0, -1);
    }
  }

  void mul() { static const BinOp o[] = {{"*", OP_MUL}, {"/", OP_DIV}, {"%", OP_MOD}}; level(o, 3, [this] { unary(); }); }
  void add() { static const BinOp o[] = {{"+", OP_ADD}, {"-", OP_SUB}}; level(o, 2, [this] { mul(); }); }
  void shift() { static const BinOp o[] = {{"<<", OP_SHL}, {">>", OP_SHR}}; level(o, 2, [this] { add(); }); }
  void rel() { static const BinOp o[] = {{"<", OP_LT}, {">", OP_GT}, {"<=", OP_LE}, {">=", OP_GE}}; level(o, 4, [this] { shift(); }); }
  void eq() { static const BinOp o[] = {{"==", OP_EQ}, {"!=", OP_NE}}; level(o, 2, [this] { rel(); }); }
  void band() { static const BinOp o[] = {{"&", OP_AND}}; level(o, 1, [this] { eq(); }); }
  void bxor() { static const BinOp o[] = {{"^", OP_XOR}}; level(o, 1, [this] { band(); }); }
  void bor() { static const BinOp o[] = {{"|", OP_OR}}; level(o, 1, [this] { bxor(); }); }
  void land() { static const BinOp o[] = {{"&&", OP_LAND}}; level(o, 1, [this] { bor(); }); }
  void lor() { static const BinOp o[] = {{"||", OP_LOR}}; level(o, 1, [this] { land(); }); }

  void ternary() {
    if (failed) return;
    if (++nest > kMaxNest) { fail("formula too deep", tok.pos); return; }
    ternaryBody();
    nest--;
  }

  void ternaryBody() {
    lor();
    if (failed) return;
    if (isOp("?")) {
      next();
      ternary();
      if (!isOp(":")) { fail("expected :", tok.pos); return; }
      next();
      ternary();
      bump();
      emit(OP_SEL, 0, -2);
    }
  }
};

}  // namespace

CompileResult compile(const char* src, Code& out) {
  CompileResult res;
  Code tmp;
  Parser ps;
  ps.src = src ? src : "";
  ps.out = &tmp;
  ps.next();
  if (!ps.failed && ps.tok.kind == TK_END) {
    res.error = "empty formula";
    return res;
  }
  ps.ternary();
  if (!ps.failed && ps.tok.kind != TK_END) ps.fail("unexpected symbol", ps.tok.pos);
  if (ps.failed) {
    res.error = ps.err;
    res.pos = ps.errPos;
    return res;
  }
  out = tmp;
  res.ok = true;
  return res;
}

}  // namespace bb
