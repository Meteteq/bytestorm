#!/usr/bin/env python3
"""Build community.json: hand-picked formulas from the Dollchan bytebeat library
(which archives r/bytebeat, pouet, dollchan /btb/, noisebridge, viznut etc.),
auto-wiring up to three of each formula's constants to the A/B/C knobs.
Defaults reproduce the formula exactly as posted."""
import json, re, sys

src = json.load(open(sys.argv[1]))
PICK = [2,4,5,8,9,10,12,13,14,18,19,20,21,23,24,25,26,27,28,29,31,32,35,38,39,40,42,44,45,48,49,52,53,55,56,58,
        59,62,63,64,67,70,72,73,74,77,79,81,83,84,88,99,101,102,103,107,115,117,121,122,124,129,131,136,138,150,
        154,165,167,169,171,172,174,177,181,185,186,187,191,193,196,197,199,200,203,206,208,180]
NAMES = {0: "BAGPIPES", 1: "FRACTAL TREES", 2: "ROBOT BRUSH", 6: "FREQ DANCER", 7: "BASEMENT", 8: "MADE A THING",
         10: "FRACTAL MUSIC", 11: "CA98 PLUS", 12: "MODEM RHYTHM", 14: "CELEPHAIS", 15: "BEYON LONG", 16: "FRACTAL MELODY",
         20: "OBBY T*", 21: "ACID DUBSTEP", 22: "WEIRD THINGY", 23: "ECHO NON-JS", 24: "STEPDOWN", 25: "PERCUSSION",
         26: "TUNNEL", 27: "STIMMER MIX", 29: "CHAOS CRAZY", 30: "CROWD II", 31: "DELAY FEEL", 32: "ROBOT RUNAWAY",
         34: "SAWTOOTH MUSIC", 35: "HARISM", 37: "ISIS MELODY", 38: "K0370 BEAT", 39: "BEAT THING", 40: "ARP EATS ITSELF",
         41: "NO ARRAY SONG", 42: "INDUSTRIALITY", 47: "DERP HERP", 48: "POLKA", 50: "1FCCCF1", 53: "EMOTIONAL",
         55: "JAUNTY TUNE", 56: "C64 GAME", 65: "FIGHT", 67: "TIME RUNS OUT", 69: "STIMMER", 70: "TANGENT", 71: "TEJEEZ SHIFT",
         73: "REPEAT BASS", 74: "VISY", 75: "NOT KOSHER", 76: "XPANSIVE VARJO", 77: "VIZNUT MELODY", 78: "WIRETAP ONE", 80: "3-4 BUILDUP",
         79: "WIRETAP TWO", 81: "DOUBLE BASSLINE", 83: "80S GAME NOISE", 84: "C COMPAT II",
         85: "ECHO ZACKX", 86: "MICRO B", 87: "KICKING VOCALS"}
TOK = re.compile(r"0[xX][0-9a-fA-F]+|\d+|[a-zA-Z_]\w*|<<|>>|<=|>=|==|!=|&&|\|\||\S")

def short(name, author, i):
    n = re.sub(r"[^A-Za-z0-9 #'!?.+-]", "", name or "").strip()
    n = re.sub(r"\s+", " ", n)
    if not n:
        n = (author or "anon").split()[0] + " " + str(i)
    return n.upper()[:15].rstrip()

out = []
for n, i in enumerate(PICK):
    s = src[i]
    toks = TOK.findall(s["code"])
    # candidate constants: shift amounts first, then small multipliers
    cands = []
    for k, tk in enumerate(toks):
        if not tk.isdigit():
            continue
        v = int(tk)
        prev = toks[k - 1] if k else ""
        nxt = toks[k + 1] if k + 1 < len(toks) else ""
        if prev in (">>", "<<") and 1 <= v <= 30:
            cands.append((0, v, "shift"))
        elif (prev == "*" or nxt == "*") and 2 <= v <= 64:
            cands.append((1, v, "mul"))
        elif prev in ("/", "%") and 2 <= v <= 4096:
            cands.append((2, v, "div"))
    chosen = []
    for pri, v, kind in sorted(cands, key=lambda c: c[0]):
        if all(v != c[0] for c in chosen):
            chosen.append((v, kind))
        if len(chosen) == 3:
            break
    var = {}
    lo, hi, de = [0, 0, 0], [0, 0, 0], [0, 0, 0]
    for j, (v, kind) in enumerate(chosen):
        var[v] = "abc"[j]
        if kind == "shift":
            lo[j], hi[j] = max(0, v - 5), min(31, v + 5)
        elif kind == "mul":
            lo[j], hi[j] = 1, max(v * 2, v + 6)
        else:
            lo[j], hi[j] = max(1, v // 2), min(8191, v * 2)
        de[j] = v
    used = set()
    expr = []
    for k, tk in enumerate(toks):
        prev = toks[k - 1] if k else ""
        nxt = toks[k + 1] if k + 1 < len(toks) else ""
        if tk.isdigit() and int(tk) in var:
            v = int(tk)
            kind = dict(chosen)[v]
            ok = (kind == "shift" and prev in (">>", "<<")) or (kind == "mul" and (prev == "*" or nxt == "*")) or (kind == "div" and prev in ("/", "%"))
            if ok:
                expr.append(var[v]); used.add(v); continue
        expr.append(tk)
    def isop(x):
        return not (x[0].isalnum() or x[0] == "_" or x in "()")
    joined = expr[0]
    for a, b in zip(expr, expr[1:]):
        joined += (" " if isop(a) and isop(b) else "") + b
    expr = joined
    url = s["url"] if isinstance(s["url"], str) else ""
    out.append({"name": NAMES.get(n) or short(s["name"], s["author"], n + 1), "bank": "COMMUNITY", "rate": int(s["rate"]),
                "lo": lo, "hi": hi, "def": de, "expr": expr, "orig": s["code"],
                "author": (s["author"] or "anon")[:14], "url": url})
json.dump(out, open(sys.argv[2], "w"), indent=1)
print(len(out), "community programs")
