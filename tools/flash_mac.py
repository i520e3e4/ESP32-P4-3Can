#!/usr/bin/env python3
"""Flash one validated ESP32-P4-3Can image, preserving the NVS partition by default."""

import argparse
import glob
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

if __package__:
    from .build_firmware import APP, BOOT, NVS, OTA_DATA, TARGETS, read_fw_version, validate_fullflash
else:
    from build_firmware import APP, BOOT, NVS, OTA_DATA, TARGETS, read_fw_version, validate_fullflash

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"
FULLFLASH = re.compile(
    r"ESP32-P4-3Can-v(\d+\.\d+\.\d+)-(" + "|".join(map(re.escape, TARGETS.values()))
    + r")\.FULLFLASH\.merged\.bin"
)


def find_esptool() -> Path:
    base = Path.home() / "Library" / "Arduino15" / "packages" / "esp32" / "tools" / "esptool_py"
    candidates = [p for p in base.glob("*/esptool") if p.is_file() and os.access(p, os.X_OK)]
    if not candidates:
        raise RuntimeError(f"esptool not found under {base}")
    return max(candidates, key=lambda p: tuple(map(int, re.findall(r"\d+", p.parent.name))))


def find_serial_port() -> str:
    ports = sorted({port for kind in ("usbmodem", "usbserial", "wchusbserial")
                    for port in glob.glob(f"/dev/cu.{kind}*")})
    if not ports:
        raise RuntimeError("未检测到串口，请检查 USB 数据线、板卡供电和串口驱动。")
    if len(ports) > 1:
        raise RuntimeError("发现多个串口，请用 --port 指定其中一个。\n" + "\n".join(ports))
    return ports[0]


def find_latest_fullflash(variant=None) -> Path:
    bins = []
    for path in DIST.glob("*.FULLFLASH.merged.bin"):
        match = FULLFLASH.fullmatch(path.name)
        if match and path.is_file() and (not variant or match[2] == variant):
            bins.append((tuple(map(int, match[1].split("."))), match[2], path))
    if not bins:
        raise RuntimeError(f"在 {DIST} 下没有匹配的 ESP32-P4-3Can 完整镜像。")
    if len({board for _, board, _ in bins}) != 1:
        raise RuntimeError("存在多个板型的固件，请用 --target 指定板型或用 --bin 指定完整镜像。")
    newest = max(version for version, _, _ in bins)
    latest = [p for version, _, p in bins if version == newest]
    if len(latest) != 1:
        raise RuntimeError("同一版本对应多个文件，请用 --bin 明确指定。")
    return latest[0]


def main() -> int:
    parser = argparse.ArgumentParser(description="ESP32-P4-3Can 完整镜像刷写工具，默认保留 NVS")
    parser.add_argument("--port", help="串口路径，仅检测到单个串口时可省略")
    parser.add_argument("--target", choices=[*TARGETS, "standard"], help="standard 等同 rev3")
    parser.add_argument("--bin", type=Path, help="项目生成的 .FULLFLASH.merged.bin 路径")
    parser.add_argument("--dry-run", action="store_true", help="只检查镜像和显示计划，不连接设备")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--erase", action="store_true", help="明确要求全片擦除，含 NVS 和其他分区")
    mode.add_argument("--no-erase", action="store_true", help="兼容旧参数，默认已保留 NVS")
    args = parser.parse_args()

    variant = TARGETS.get("rev3" if args.target == "standard" else args.target)
    fw_bin = args.bin or find_latest_fullflash(variant)
    match = FULLFLASH.fullmatch(fw_bin.name)
    if not match or (variant and match[2] != variant):
        raise ValueError("文件名或目标板型不匹配，必须使用本项目生成的完整镜像。")
    version, board = match.groups()
    if not args.bin and version != read_fw_version():
        raise ValueError("镜像版本与当前源码不一致，请先构建当前版本或用 --bin 明确指定。")
    if not fw_bin.is_file() or fw_bin.stat().st_size > 32 * 1024 * 1024:
        raise ValueError(f"无效固件文件 {fw_bin}")
    raw = fw_bin.read_bytes()
    end = validate_fullflash(raw, version, board)
    print(f"{board} v{version}  {fw_bin}")
    print("全片擦除，包含 NVS 和用户数据" if args.erase
          else "分段更新启动区、分区表、OTA 选择区及应用，保留本项目 NVS 区")
    if args.dry_run:
        print("镜像检查通过，未访问串口。")
        return 0

    esptool = find_esptool()
    port = args.port or find_serial_port()
    if not Path(port).is_char_device():
        raise ValueError(f"串口设备不可用 {port}")
    print(f"串口 {port}  工具 {esptool}", flush=True)

    # A merged 0x0 write would also erase the 0xFF-filled NVS gap. Export only
    # the validated ranges and let esptool perform one checked operation.
    with tempfile.TemporaryDirectory(prefix="p4-flash-") as tmp:
        cmd = [str(esptool), "--chip", "esp32p4", "--port", port, "--baud", "921600",
               "write_flash", "-z", "--flash_mode", "dio", "--flash_freq", "80m",
               "--flash_size", "detect"]
        if args.erase:
            cmd.append("--erase-all")
        for start, stop in ((BOOT, NVS), (OTA_DATA, APP), (APP, end)):
            part = Path(tmp) / f"{start:x}.bin"
            part.write_bytes(raw[start:stop])
            cmd.extend([hex(start), str(part)])
        subprocess.run(cmd, check=True)
    print("刷写完成，请等待设备重启并核对版本。")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as exc:
        sys.exit(f"未完成刷写。{exc}")
