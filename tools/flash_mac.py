#!/usr/bin/env python3
"""
One-click macOS clean full-flash tool for ESP32-P4-3Can.
Automatically locates esptool from Arduino15, detects USB serial port,
optionally erases entire flash (--erase), and writes FULLFLASH.merged.bin at 0x0.
"""

import argparse
import glob
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"


def find_esptool() -> Path:
    base = Path.home() / "Library" / "Arduino15" / "packages" / "esp32" / "tools" / "esptool_py"
    candidates = sorted(base.rglob("esptool"))
    if candidates:
        return candidates[-1]
    raise RuntimeError(f"esptool not found under {base}")


def find_serial_port() -> str:
    ports = sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/cu.usbserial*") + glob.glob("/dev/cu.wchusbserial*"))
    if not ports:
        raise RuntimeError(
            "未检测到 ESP32-P4 串口！请检查：\n"
            "  1. 使用带数据传输功能的 Type-C 线插入板卡 USB/UART 口（注意不是仅供电线）\n"
            "  2. 若板卡无反应，按住板卡上的 BOOT 键不放，点按一下 RST/RESET 键后松开进入下载模式"
        )
    return ports[-1]


def find_latest_fullflash() -> Path:
    bins = sorted(DIST.glob("*.FULLFLASH.merged.bin"))
    if not bins:
        raise RuntimeError(f"No .FULLFLASH.merged.bin found in {DIST}")
    return bins[-1]


def main() -> int:
    parser = argparse.ArgumentParser(description="macOS ESP32-P4-3Can Full Flash Tool")
    parser.add_argument("--port", default=None, help="Serial port (auto-detected if omitted)")
    parser.add_argument("--bin", type=Path, default=None, help="Path to .FULLFLASH.merged.bin")
    parser.add_argument("--no-erase", action="store_true", help="Skip full flash erase before writing")
    args = parser.parse_args()

    esptool = find_esptool()
    port = args.port or find_serial_port()
    fw_bin = args.bin or find_latest_fullflash()

    print(f"esptool : {esptool}")
    print(f"串口设备 : {port}")
    print(f"刷入固件 : {fw_bin} ({fw_bin.stat().st_size // (1024 * 1024)} MB)")

    if not args.no_erase:
        print("\n[1/2] 正在完整擦除整片 Flash (清除旧固件与旧分区残留)...")
        subprocess.run([str(esptool), "--chip", "esp32p4", "--port", port, "erase_flash"], check=True)

    print("\n[2/2] 正在从 0x0 完整写入新固件...")
    subprocess.run(
        [
            str(esptool),
            "--chip", "esp32p4",
            "--port", port,
            "--baud", "921600",
            "--before", "default_reset",
            "--after", "hard_reset",
            "write_flash",
            "-z",
            "--flash_mode", "dio",
            "--flash_freq", "80m",
            "--flash_size", "detect",
            "0x0",
            str(fw_bin),
        ],
        check=True,
    )
    print("\n✅ 完整重刷成功！请按一下板卡 RST 键（或重新插拔上电），连接热点 ESP32-P4-3CAN (密码 12345678) 访问 http://192.168.4.1")
    return 0


if __name__ == "__main__":
    sys.exit(main())
