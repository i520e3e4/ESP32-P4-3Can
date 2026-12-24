#!/usr/bin/env python3
"""Compress ui/dashboard.html into a PROGMEM gzip byte array in ui/web_ui_gz.h."""

import gzip
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "ui" / "dashboard.html"
DST = ROOT / "ui" / "web_ui_gz.h"


def main() -> None:
    raw = SRC.read_bytes()
    gz = gzip.compress(raw, compresslevel=9, mtime=0)

    lines = [
        "#pragma once",
        "#include <Arduino.h>",
        "",
        f"// Auto-generated from ui/dashboard.html ({len(raw)} bytes -> {len(gz)} bytes gzip)",
        f"static const size_t WEB_UI_HTML_GZ_LEN = {len(gz)};",
        "static const uint8_t WEB_UI_HTML_GZ[] PROGMEM = {",
    ]
    for idx in range(0, len(gz), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in gz[idx : idx + 16])
        lines.append(f"  {chunk},")
    lines.append("};")
    lines.append("")

    DST.write_text("\n".join(lines), encoding="utf-8")
    print(f"Packed {SRC.name}: {len(raw)} B -> {len(gz)} B ({DST})")


if __name__ == "__main__":
    main()
