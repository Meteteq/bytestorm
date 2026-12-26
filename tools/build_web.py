#!/usr/bin/env python3
"""Assemble web/template.html + firmware + esptool-js into docs/index.html (the GitHub Pages flasher)."""
import base64
import hashlib
import json
import pathlib
import re

root = pathlib.Path(__file__).resolve().parent.parent
tpl = (root / "web/template.html").read_text(encoding="utf-8")
fw = (root / "firmware/bytestorm-adv-merged.bin").read_bytes()
app = (root / "firmware/Bytestorm-ADV.bin").read_bytes()
assert fw[0x10000:] == app, "merged image does not contain Bytestorm-ADV.bin at 0x10000"

bundle = (root / "web/vendor/esptool-js-0.7.0.bundle.js").read_text(encoding="utf-8")
m = re.search(r"export\{([^}]*)\};?\s*$", bundle)
names = dict(reversed(p.strip().split(" as ")) for p in m.group(1).split(","))
bundle = bundle[: m.start()] + "window.esptool={ESPLoader:%s,Transport:%s};" % (names["ESPLoader"], names["Transport"])
md5 = "/* crypto-js 4.2.0 core + md5, MIT, (c) Jeff Mott, Evan Vosberg */\n" + "\n".join(
    (root / "web/vendor" / f).read_text(encoding="utf-8") for f in ("crypto-core.js", "crypto-md5.js"))
bbexpr = (root / "web/bbexpr.js").read_text(encoding="utf-8")
progs = json.dumps(json.loads((root / "dist/all_programs.json").read_text(encoding="utf-8")), separators=(",", ":"))

parts = {
    "/*__BBEXPR__*/": bbexpr,
    "/*__ESPTOOL__*/": "/* esptool-js 0.7.0, Apache-2.0, (c) Espressif Systems */\n" + bundle,
    "/*__MD5__*/": md5,
    "/*__PROGRAMS__*/": progs,
    "__FW_SIZE__": "%d KB" % round(len(app) / 1024),
    "__FW_BYTES__": "{:,}".format(len(fw)),
    "__SD_BYTES__": "{:,}".format(len(app)),
    "__FW_SHA__": hashlib.sha256(fw).hexdigest(),
    "__FW_B64__": base64.b64encode(fw).decode(),
}
out = tpl
for key, value in parts.items():
    assert "</script" not in value.lower(), key
    assert out.count(key) == 1, (key, out.count(key))
    out = out.replace(key, value)
(root / "docs").mkdir(exist_ok=True)
(root / "docs/index.html").write_text(out, encoding="utf-8")
print("wrote docs/index.html,", len(out), "bytes")
