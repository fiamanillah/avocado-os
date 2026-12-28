#!/usr/bin/env python3
"""Build web-flasher/index.html: self-contained single-file Avocado OS Chrome Web Flasher.

Inlines esptool-js 0.7.1 as a classic IIFE exposing window.esptoolJs so the flasher works
100% offline both via file:// AND via ./web-flasher/serve.sh (http://127.0.0.1:8765).
"""
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
bundle = (HERE / "vendor/esptool-js-0.7.1.bundle.js").read_text(encoding="utf-8")
match = re.search(r"export\s*\{([^}]*)\};?\s*$", bundle)
if not match:
    raise SystemExit("ERROR: esptool-js export list not found")

pairs = []
for item in match.group(1).split(","):
    local, _, exported = item.strip().partition(" as ")
    pairs.append(f"{(exported or local).strip()}:{local.strip()}")

script = "(function(){" + bundle[: match.start()] + "window.esptoolJs={" + ",".join(pairs) + "};})();"
script = script.replace("</script", "<\\/script")

template = (HERE / "src/installer.html").read_text(encoding="utf-8")
assert "/*ESPTOOL_BUNDLE*/" in template
out = HERE / "index.html"
out.write_text(template.replace("/*ESPTOOL_BUNDLE*/", script), encoding="utf-8")
print(f"Built self-contained Chrome Web Flasher: {out} ({out.stat().st_size:,} bytes)")
