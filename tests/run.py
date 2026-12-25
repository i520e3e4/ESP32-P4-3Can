#!/usr/bin/env python3
"""Host-only regression suite. Does not access network, serial ports or devices."""
import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))
from build_firmware import APP, TARGETS, read_fw_version, validate_fullflash


def run(*args, output=False):
    return subprocess.run(args, cwd=ROOT, check=True, text=True,
                          stdout=subprocess.PIPE if output else None).stdout


def check(condition, msg):
    if not condition:
        raise ValueError(msg)


def check_ui():
    source = (ROOT / "ui/dashboard.html").read_bytes()
    header = (ROOT / "ui/web_ui_gz.h").read_text()
    packed = bytes(int(b, 16) for b in re.findall(r"0x([0-9A-F]{2})", header))
    check(gzip.decompress(packed) == source and f"WEB_UI_HTML_GZ_LEN = {len(packed)};" in header,
          "Dashboard and firmware header differ. Run tools/pack_ui.py.")
    print("PASS  dashboard source equals decompressed firmware header", flush=True)
    run("node", "--test", "tests/ui-check.cjs")
    return packed


def check_images(board, packed, handler):
    version = read_fw_version()
    prefix = f"ESP32-P4-3Can-v{version}-{board}"
    full = ROOT / "dist" / (prefix + ".FULLFLASH.merged.bin")
    ota = ROOT / "dist" / (prefix + ".OTA.bin")
    raw = full.read_bytes()
    app = ota.read_bytes()
    end = validate_fullflash(raw, version, board)
    check(raw[APP:end] == app and packed in app, "Merged/OTA image or embedded page mismatch")
    run(handler, "--image", ota)
    run(sys.executable, "-B", "tools/flash_mac.py", "--bin", full, "--dry-run")
    for path, data in ((full, raw), (ota, app)):
        print(f"SHA256 {hashlib.sha256(data).hexdigest()}  {path.name}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--firmware", choices=list(TARGETS), help="check the corresponding local dist images")
    parser.add_argument("--reference", type=Path, help="optional P4Can directory for host-only AP and speed comparison")
    args = parser.parse_args()
    board = TARGETS[args.firmware or 'rev3']
    print(f"Host checks for ESP32-P4-3Can v{read_fw_version()} / {board}", flush=True)
    packed = check_ui()
    run(sys.executable, "-B", "tests/test_tools.py", "-v")
    with tempfile.TemporaryDirectory(prefix="p4-checks-") as tmp:
        for suite in ["signals", "migration", "logic", "web", "web_variant"]:
            web = suite.startswith("web")
            extra = ["-Itests/webstubs"] if web else []
            if suite == "signals" and args.reference:
                reference = args.reference.resolve()
                check((reference / "runtime_gate_pure.h").is_file(), "Missing P4Can reference header")
                extra.extend(["-DP4_REFERENCE_CHECK", "-I", str(reference)])
            if suite == "web_variant":
                extra.append(f'-DP4_BUILD_VARIANT="{board}"')
            target = Path(tmp) / suite
            src = "web" if web else suite
            print(f"Checking {suite} with ASan + UBSan", flush=True)
            run(os.environ.get("CXX", "clang++"), "-std=c++17", "-O1", "-g", "-Wall", "-Wextra",
                "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", *extra,
                "-Itests/stubs", "-I.", f"tests/{src}.cpp", "-o", target)
            if not web:
                run(target)
                continue
            state = json.loads(run(target, "--state-json", output=True))
            check(state["cfg"]["ssid"] == 'test"\\网络' and state["ver"] == read_fw_version()
                  and [b["name"] for b in state["bus"]] == ["BODY", "CHASSIS", "PARTY"]
                  and not state["cfg"]["assist"] and state["apValid"] and state["apRaw"] == 3
                  and state["basicAp"] and not state["cfg"]["noa"] and state["effPedal"] == -1
                  and not state["parkReady"], "Web state mismatch")
            print("PASS  HTTP routes, persistence, invalid uploads, cancellation, OTA and state JSON", flush=True)
            if args.firmware and suite == "web_variant":
                check_images(board, packed, target)
    print("All host checks passed. No hardware or vehicle was accessed.")


if __name__ == "__main__":
    main()
