#!/usr/bin/env python3
"""
Build tool for ESP32-P4-3Can firmware images.
Default target (--target rev3) builds ONLY the primary production target:
  ESP32-P4 + C6 Wi-Fi / ESP32-P4-ETH-M auto-fallback (Rev 3.x postv3).
Optional targets (rev1, c5, all) remain available on demand once stabilized.
"""

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"


def read_fw_version() -> str:
    hdr = (ROOT / "core" / "board_config.h").read_text(encoding="utf-8")
    m = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', hdr)
    return m.group(1) if m else "1.0.1"


def fqbn_for(chip_variant: str) -> str:
    # FlashSize=16M makes the merged image universally compatible with BOTH 16MB and 32MB ESP32-P4 boards
    return (
        "esp32:esp32:esp32p4:"
        f"ChipVariant={chip_variant},"
        "FlashSize=16M,"
        "PartitionScheme=app3M_fat9M_16MB,"
        "PSRAM=enabled,"
        "USBMode=hwcdc,"
        "CDCOnBoot=cdc,"
        "FlashMode=qio"
    )


def compile_variant(name: str, chip_variant: str, extra_props: list[str], fullflash_only: bool = False) -> None:
    ver = read_fw_version()
    build_dir = ROOT / ".build_cache" / name
    build_dir.mkdir(parents=True, exist_ok=True)
    DIST.mkdir(parents=True, exist_ok=True)

    cmd = [
        "arduino-cli",
        "compile",
        "--fqbn",
        fqbn_for(chip_variant),
        "--build-path",
        str(build_dir),
    ]
    for prop in extra_props:
        cmd.extend(["--build-property", prop])
    cmd.append(str(ROOT))

    print(f"\n=== Compiling [{name}] v{ver} ({chip_variant}) ===")
    subprocess.run(cmd, check=True)

    ota_bin = build_dir / "ESP32-P4-3Can.ino.bin"
    merged_bin = build_dir / "ESP32-P4-3Can.ino.merged.bin"

    dst_full = DIST / f"ESP32-P4-3Can-v{ver}-{name}.FULLFLASH.merged.bin"
    if merged_bin.exists():
        raw = merged_bin.read_bytes()
        # Trim trailing 0xFF padding (aligned to 4KB flash sector) for fast single-file 0x0 flashing
        end = len(raw)
        while end > 0 and raw[end - 1] == 0xFF:
            end -= 1
        aligned_end = ((end + 4095) // 4096) * 4096
        dst_full.write_bytes(raw[:aligned_end] if aligned_end < len(raw) else raw)
        print(f" -> FULLFLASH: {dst_full} ({dst_full.stat().st_size} bytes)")

    if not fullflash_only and ota_bin.exists():
        dst_ota = DIST / f"ESP32-P4-3Can-v{ver}-{name}.OTA.bin"
        shutil.copy2(ota_bin, dst_ota)
        print(f" -> OTA:       {dst_ota} ({dst_ota.stat().st_size} bytes)")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--target", choices=["rev3", "rev1", "c5", "all"], default="rev3")
    parser.add_argument("--fullflash-only", action="store_true", help="Output only the .FULLFLASH.merged.bin image")
    parser.add_argument("--clean-dist", action="store_true", help="Remove old files in dist/ before building")
    parser.add_argument("--c5-src", type=Path, default=None)
    parser.add_argument("--c5-sdk", type=Path, default=ROOT / "tools" / ".c5_sdk_cache" / "esp32p4-c5-libs")
    args = parser.parse_args()

    if args.clean_dist and DIST.exists():
        shutil.rmtree(DIST)
    DIST.mkdir(parents=True, exist_ok=True)

    # Pack latest dashboard.html -> ui/web_ui_gz.h
    subprocess.run([sys.executable, str(ROOT / "tools" / "pack_ui.py")], check=True)

    if args.target in ("rev3", "all"):
        compile_variant("C6-ETH-REV3", "postv3", [], fullflash_only=args.fullflash_only)

    if args.target in ("rev1", "all"):
        compile_variant("C6-ETH-REV1", "prev3", [], fullflash_only=args.fullflash_only)

    if args.target in ("c5", "all"):
        c5_sdk = args.c5_sdk.resolve()
        if not (c5_sdk / "lib" / "libespressif__esp_hosted.a").exists():
            if args.c5_src is None or not args.c5_src.is_dir():
                raise RuntimeError(f"C5 SDK not found at {c5_sdk}; pass --c5-src <dir>.")
            subprocess.run(
                [sys.executable, str(ROOT / "tools" / "build_c5_sdk.py"), "--src-dir", str(args.c5_src.resolve()), "--out-sdk", str(c5_sdk)],
                check=True,
            )
        compile_variant("C5-WIFI6-REV3", "postv3", [f"compiler.sdk.path={c5_sdk}"], fullflash_only=args.fullflash_only)

    return 0


if __name__ == "__main__":
    sys.exit(main())
