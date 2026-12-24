#!/usr/bin/env python3
"""
One-click build tool for ESP32-P4-3Can firmware images:
  - standard: ESP32-P4 + C6 Wi-Fi 6 AND ESP32-P4-ETH-M wired Ethernet (Rev3.x postv3 & Rev1.x prev3)
  - c5:       ESP32-P4 + C5 Dual-Band Wi-Fi 6 (e.g. Waveshare ESP32-P4-WIFI6-DB-M / DB-U)
  - all:      Builds both standard and c5 packages into dist/
"""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"


def fqbn_for(chip_variant: str) -> str:
    return (
        "esp32:esp32:esp32p4:"
        f"ChipVariant={chip_variant},"
        "FlashSize=32M,"
        "PartitionScheme=app3M_fat9M_16MB,"
        "PSRAM=enabled,"
        "USBMode=hwcdc,"
        "CDCOnBoot=cdc,"
        "FlashMode=qio"
    )


def compile_variant(name: str, chip_variant: str, extra_props: list[str]) -> None:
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

    print(f"\n=== Compiling [{name}] ({chip_variant}) ===")
    subprocess.run(cmd, check=True)

    ota_bin = build_dir / "ESP32-P4-3Can.ino.bin"
    merged_bin = build_dir / "ESP32-P4-3Can.ino.merged.bin"

    dst_ota = DIST / f"ESP32-P4-3Can-v1.0.0-{name}.OTA.bin"
    dst_full = DIST / f"ESP32-P4-3Can-v1.0.0-{name}.FULLFLASH.merged.bin"

    shutil.copy2(ota_bin, dst_ota)
    if merged_bin.exists():
        shutil.copy2(merged_bin, dst_full)
    print(f" -> OTA:       {dst_ota} ({dst_ota.stat().st_size} bytes)")
    if dst_full.exists():
        print(f" -> FULLFLASH: {dst_full} ({dst_full.stat().st_size} bytes)")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--target", choices=["standard", "c5", "all"], default="all")
    parser.add_argument("--c5-src", type=Path, default=None, help="Path to ESP-Hosted C5 component sources")
    parser.add_argument("--c5-sdk", type=Path, default=ROOT / "tools" / ".c5_sdk_cache" / "esp32p4-c5-libs")
    args = parser.parse_args()

    # Step 1: Pack latest dashboard.html -> ui/web_ui_gz.h
    subprocess.run([sys.executable, str(ROOT / "tools" / "pack_ui.py")], check=True)

    # Step 2: Standard builds (C6 + ETH auto-fallback)
    if args.target in ("standard", "all"):
        compile_variant("C6-ETH-REV3", "postv3", [])
        compile_variant("C6-ETH-REV1", "prev3", [])

    # Step 3: ESP32-C5 co-processor builds
    if args.target in ("c5", "all"):
        c5_sdk = args.c5_sdk.resolve()
        if not (c5_sdk / "lib" / "libespressif__esp_hosted.a").exists():
            if args.c5_src is None or not args.c5_src.is_dir():
                raise RuntimeError(
                    f"C5 SDK not found at {c5_sdk}. Pass --c5-src <dir> containing espressif__esp_hosted & espressif__esp_wifi_remote."
                )
            subprocess.run(
                [
                    sys.executable,
                    str(ROOT / "tools" / "build_c5_sdk.py"),
                    "--src-dir",
                    str(args.c5_src.resolve()),
                    "--out-sdk",
                    str(c5_sdk),
                ],
                check=True,
            )
        compile_variant("C5-WIFI6-REV3", "postv3", [f"compiler.sdk.path={c5_sdk}"])

    return 0


if __name__ == "__main__":
    sys.exit(main())
