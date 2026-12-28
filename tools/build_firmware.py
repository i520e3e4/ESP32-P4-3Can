#!/usr/bin/env python3
"""
Build tool for ESP32-P4-3Can firmware images.
Default target (--target rev3) builds ONLY the primary production target:
  ESP32-P4 + C6 Wi-Fi / ESP32-P4-ETH-M auto-fallback (Rev 3.x postv3).
Optional targets (rev1, c5, all) remain available on demand once stabilized.
"""

import argparse
import hashlib
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"
TARGETS = {
    "rev3": "C6-WIFI6-ETH-REV3",
    "rev1": "C6-WIFI6-ETH-REV1",
    "c5": "C5-WIFI6-ETH-REV3",
    "c5rev1": "C5-WIFI6-ETH-REV1",
}
BOOT, TABLE, NVS, OTA_DATA, APP = 0x2000, 0x8000, 0x9000, 0xE000, 0x10000
APP_SIZE = 0x300000


def read_fw_version() -> str:
    hdr = (ROOT / "core" / "board_config.h").read_text(encoding="utf-8")
    m = re.search(r'^#define\s+FW_VERSION\s+"(\d+\.\d+\.\d+(?:\.\d+)?)"', hdr, re.M)
    if not m:
        raise ValueError("Missing or invalid FW_VERSION in core/board_config.h")
    return m.group(1)


def image_end(raw: bytes, offset: int, limit: int) -> int:
    """Check the ESP32-P4 header, segment lengths and appended image digest."""
    limit = min(limit, len(raw))
    if (offset + 24 > limit or raw[offset] != 0xE9 or not 1 <= raw[offset + 1] <= 16
            or raw[offset + 12:offset + 14] != b"\x12\x00" or raw[offset + 23] != 1):
        raise ValueError(f"Invalid ESP32-P4 image header at {offset:#x}")
    pos = offset + 24
    for _ in range(raw[offset + 1]):
        if pos + 8 > limit:
            raise ValueError("Truncated segment header")
        pos += 8 + struct.unpack_from("<I", raw, pos + 4)[0]
    # The final checksum byte ends on a 16-byte boundary.
    pos = (pos + 16) & ~15
    if pos + 32 > limit or hashlib.sha256(raw[offset:pos]).digest() != raw[pos:pos + 32]:
        raise ValueError(f"Truncated or damaged firmware at {offset:#x}")
    return pos + 32


def validate_fullflash(raw: bytes, version: str, variant: str) -> int:
    """Validate this project's fixed app3M_fat9M_16MB layout before using offsets."""
    image_end(raw, BOOT, TABLE)
    end = image_end(raw, APP, APP + APP_SIZE)
    expected = [(1, 2, NVS, OTA_DATA - NVS), (1, 0, OTA_DATA, APP - OTA_DATA),
                (0, 16, APP, APP_SIZE), (0, 17, APP + APP_SIZE, APP_SIZE),
                (1, 129, 0x610000, 0x9E0000), (1, 3, 0xFF0000, 0x10000)]
    for index, entry in enumerate(expected):
        if struct.unpack_from("<HBBII", raw, TABLE + index * 32) != (0x50AA, *entry):
            raise ValueError("Unexpected partition layout")
    check = TABLE + len(expected) * 32
    # The ESP-IDF partition table ends in a standard MD5 record.
    digest = hashlib.md5(raw[TABLE:check], usedforsecurity=False).digest()
    if raw[check:check + 32] != b"\xeb\xeb" + b"\xff" * 14 + digest:
        raise ValueError("Damaged partition table")
    if raw[OTA_DATA:OTA_DATA + 4] != b"\x01\0\0\0" or raw[OTA_DATA + 28:OTA_DATA + 32] != b"\x9a\x98\x43\x47":
        raise ValueError("Invalid OTA selector for app0")
    if raw[check + 32:OTA_DATA].strip(b"\xff") or raw[end:].strip(b"\xff"):
        raise ValueError("Unexpected data in the NVS gap or after app")
    app = raw[APP:end]
    if b"ESP32-P4-3Can\0" not in app or b"\0" + version.encode() + b"\0" not in app:
        raise ValueError("Firmware identity or version mismatch")
    # Legacy v1.0.x builds did not embed a board identifier.
    if b"P4_SIGN=\xcf\x803.14\0" not in app:
        raise ValueError("Missing π3.14 firmware signature tag")
    tag = b"P4_TARGET=" + variant.encode() + b"\0"
    if tag not in app and (b"P4_TARGET=" in app or not version.startswith("1.0.")):
        raise ValueError(f"Board marker does not match {variant}")
    return end


def fqbn_for(chip_variant: str) -> str:
    # FlashSize=16M makes the merged image universally compatible with BOTH 16MB and 32MB ESP32-P4 boards
    return (
        "esp32:esp32:esp32p4:"
        f"ChipVariant={chip_variant},"
        "FlashSize=16M,"
        "PartitionScheme=app3M_fat9M_16MB,"
        "PSRAM=disabled,"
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
        "--build-property",
        f'compiler.cpp.extra_flags=-DP4_BUILD_VARIANT="{name}"',
    ]
    for prop in extra_props:
        cmd.extend(["--build-property", prop])
    cmd.append(str(ROOT))

    print(f"\n=== Compiling [{name}] v{ver} ({chip_variant}) ===")
    subprocess.run(cmd, check=True)

    ota_bin = build_dir / "ESP32-P4-3Can.ino.bin"
    merged_bin = build_dir / "ESP32-P4-3Can.ino.merged.bin"

    raw, ota = merged_bin.read_bytes(), ota_bin.read_bytes()
    end = validate_fullflash(raw, ver, name)
    if raw[APP:end] != ota:
        raise ValueError("OTA does not match merged app")
    # Never trim the last digest bytes, even if they are 0xff.
    prefix = f"ESP32-P4-3Can-v{ver}-{name}"
    outputs = {prefix + ".FULLFLASH.merged.bin": raw[:(end + 4095) & ~4095]}
    if not fullflash_only:
        outputs[prefix + ".OTA.bin"] = ota
    with tempfile.TemporaryDirectory(dir=DIST) as tmp:
        for filename, data in outputs.items():
            (Path(tmp) / filename).write_bytes(data)
        for filename, data in outputs.items():
            dst = DIST / filename
            (Path(tmp) / filename).replace(dst)
            print(f" -> {dst} ({len(data)} bytes) SHA256 {hashlib.sha256(data).hexdigest()}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--target", choices=[*TARGETS, "standard", "all"], default="rev3")
    parser.add_argument("--fullflash-only", action="store_true", help="Output only the .FULLFLASH.merged.bin image")
    parser.add_argument("--clean-dist", action="store_true", help="Remove old project binaries in dist/ before building")
    parser.add_argument("--c5-src", type=Path, default=None)
    parser.add_argument("--c5-sdk", type=Path, default=ROOT / "tools" / ".c5_sdk_cache" / "esp32p4-c5-libs")
    args = parser.parse_args()

    if args.clean_dist:
        for suffix in ("FULLFLASH.merged.bin", "OTA.bin"):
            for p in DIST.glob(f"ESP32-P4-3Can-v*.{suffix}"):
                p.unlink()
    DIST.mkdir(parents=True, exist_ok=True)

    # Pack latest dashboard.html -> ui/web_ui_gz.h
    subprocess.run([sys.executable, str(ROOT / "tools" / "pack_ui.py")], check=True)

    if args.target in ("rev3", "standard", "all"):
        compile_variant(TARGETS["rev3"], "postv3", [], fullflash_only=args.fullflash_only)

    if args.target in ("rev1", "all"):
        compile_variant(TARGETS["rev1"], "prev3", [], fullflash_only=args.fullflash_only)

    if args.target in ("c5", "c5rev1", "all"):
        c5_sdk = args.c5_sdk.resolve()
        if not (c5_sdk / "lib" / "libespressif__esp_hosted.a").exists():
            if args.c5_src is None or not args.c5_src.is_dir():
                raise RuntimeError(f"C5 SDK not found at {c5_sdk}; pass --c5-src <dir>.")
            subprocess.run(
                [sys.executable, str(ROOT / "tools" / "build_c5_sdk.py"), "--src-dir", str(args.c5_src.resolve()), "--out-sdk", str(c5_sdk)],
                check=True,
            )
        if args.target in ("c5", "all"):
            compile_variant(TARGETS["c5"], "postv3", [f"compiler.sdk.path={c5_sdk}"], fullflash_only=args.fullflash_only)
        if args.target in ("c5rev1", "all"):
            compile_variant(TARGETS["c5rev1"], "prev3", [f"compiler.sdk.path={c5_sdk}"], fullflash_only=args.fullflash_only)

    return 0


if __name__ == "__main__":
    sys.exit(main())
