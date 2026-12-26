// BYTESTORM expression compiler (JS side). Semantics mirror firmware src/expr.cpp:
// 32-bit wrapping ints, shifts masked to 0..31, x/0 and x%0 -> 0, comparisons -> 0/1.
// Variables: t a b c.  Output byte = result & 255.
(function (root) {
  'use strict';
  const OPS2 = ['<<', '>>', '<=', '>=', '==', '!=', '&&', '||'];
  const OPS1 = '+-*/%<>&^|!~?:()';

  function tokenize(src) {
    const toks = [];
    let i = 0;
    while (i < src.length) {
      const ch = src[i];
      if (ch === ' ' || ch === '\t' || ch === '\n' || ch === '\r') { i++; continue; }
      if (ch >= '0' && ch <= '9') {
        let j = i, v = 0n;
        if (ch === '0' && (src[i + 1] === 'x' || src[i + 1] === 'X')) {
          j = i + 2;
          let any = false;
          while (j < src.length && /[0-9a-fA-F]/.test(src[j])) { v = (v * 16n + BigInt(parseInt(src[j], 16))) & 0xFFFFFFFFn; j++; any = true; }
          if (!any) throw { msg: 'bad hex', pos: i };
        } else {
          while (j < src.length && src[j] >= '0' && src[j] <= '9') { v = (v * 10n + BigInt(src.charCodeAt(j) - 48)) & 0xFFFFFFFFn; j++; }
        }
        toks.push({ k: 'n', v: Number(BigInt.asIntN(32, v)), pos: i });
        i = j; continue;
      }
      const lc = ch.toLowerCase();
      if (/[a-z_]/i.test(ch)) {
        let j = i; while (j < src.length && /[a-z0-9_]/i.test(src[j])) j++;
        const id = src.slice(i, j).toLowerCase();
        if (id !== 't' && id !== 'a' && id !== 'b' && id !== 'c') throw { msg: 'unknown name "' + id + '"', pos: i };
        toks.push({ k: 'v', v: id, pos: i }); i = j; continue;
      }
      const two = src.substr(i, 2);
      if (OPS2.includes(two)) { toks.push({ k: 'o', v: two, pos: i }); i += 2; continue; }
      if (OPS1.includes(ch)) { toks.push({ k: 'o', v: ch, pos: i }); i++; continue; }
      throw { msg: 'bad char "' + ch + '"', pos: i };
    }
    toks.push({ k: 'e', v: '', pos: src.length });
    return toks;
  }

  // returns JS source string for expression
  function parse(src) {
    const toks = tokenize(src);
    let p = 0;
    let nodes = 0;
    const peek = () => toks[p];
    const isOp = (v) => toks[p].k === 'o' && toks[p].v === v;
    const expect = (v) => { if (!isOp(v)) throw { msg: 'expected "' + v + '"', pos: toks[p].pos }; p++; };
    const bump = () => { if (++nodes > 255) throw { msg: 'formula too long', pos: toks[p].pos }; };

    function bin(op, x, y) {
      bump();
      switch (op) {
        case '*': return `Math.imul(${x},${y})`;
        case '/': return `D(${x},${y})`;
        case '%': return `M(${x},${y})`;
        case '+': return `((${x})+(${y})|0)`;
        case '-': return `((${x})-(${y})|0)`;
        case '<<': return `((${x})<<((${y})&31))`;
        case '>>': return `((${x})>>((${y})&31))`;
        case '<': case '>': case '<=': case '>=': case '==': case '!=': {
          const jo = op === '==' ? '===' : op === '!=' ? '!==' : op;
          return `((${x})${jo}(${y})?1:0)`;
        }
        case '&': return `((${x})&(${y}))`;
        case '^': return `((${x})^(${y}))`;
        case '|': return `((${x})|(${y}))`;
        case '&&': return `(((${x})!==0&&(${y})!==0)?1:0)`;
        case '||': return `(((${x})!==0||(${y})!==0)?1:0)`;
      }
    }
    function level(ops, next) {
      return function () {
        let x = next();
        for (;;) {
          const tk = peek();
          if (tk.k === 'o' && ops.includes(tk.v)) { p++; const y = next(); x = bin(tk.v, x, y); }
          else return x;
        }
      };
    }
    function unary() {
      const tk = peek();
      if (tk.k === 'o' && (tk.v === '-' || tk.v === '~' || tk.v === '!' || tk.v === '+')) {
        p++; const x = unary(); bump();
        if (tk.v === '-') return `(-(${x})|0)`;
        if (tk.v === '~') return `(~(${x}))`;
        if (tk.v === '!') return `((${x})===0?1:0)`;
        return x;
      }
      return primary();
    }
    function primary() {
      const tk = peek();
      bump();
      if (tk.k === 'n') { p++; return `(${tk.v})`; }
      if (tk.k === 'v') { p++; return tk.v; }
      if (tk.k === 'o' && tk.v === '(') { p++; const x = ternary(); expect(')'); return x; }
      throw { msg: tk.k === 'e' ? 'unexpected end' : 'unexpected "' + tk.v + '"', pos: tk.pos };
    }
    const mul = level(['*', '/', '%'], unary);
    const add = level(['+', '-'], mul);
    const shift = level(['<<', '>>'], add);
    const rel = level(['<', '>', '<=', '>='], shift);
    const eq = level(['==', '!='], rel);
    const band = level(['&'], eq);
    const bxor = level(['^'], band);
    const bor = level(['|'], bxor);
    const land = level(['&&'], bor);
    const lor = level(['||'], land);
    function ternary() {
      const cnd = lor();
      if (isOp('?')) {
        p++; const x = ternary(); expect(':'); const y = ternary(); bump();
        return `((${cnd})!==0?(${x}):(${y}))`;
      }
      return cnd;
    }
    const out = ternary();
    if (peek().k !== 'e') throw { msg: 'unexpected "' + peek().v + '"', pos: peek().pos };
    return out;
  }

  function D(x, y) { return y === 0 ? 0 : (x / y) | 0; }
  function M(x, y) { return y === 0 ? 0 : (x % y) | 0; }

  // compile -> {fn(t,a,b,c) -> 0..255} or {error, pos}
  function compile(src) {
    if (!src || !src.trim()) return { error: 'empty formula', pos: 0 };
    try {
      const js = parse(src);
      const f = new Function('D', 'M', `return function(t,a,b,c){return (${js})&255;}`)(D, M);
      return { fn: f };
    } catch (e) {
      if (e && e.msg) return { error: e.msg, pos: e.pos };
      return { error: String(e), pos: 0 };
    }
  }

  const api = { compile };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.BBExpr = api;
})(typeof self !== 'undefined' ? self : this);
