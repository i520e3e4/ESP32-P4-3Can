"""Offline packaging and flash-plan tests. No SDK, device, or prior builds required."""

import contextlib
import hashlib
import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
try:
    import build_firmware as build
    import flash_mac as flash
finally:
    sys.path.pop(0)

BOARD = "C6-ETH-REV3"
VERSION = "1.1.0"


def dummy_image(payload):
    """One data-only segment with no entry point or executable instructions."""
    header = bytearray(24)
    header[0], header[1], header[12], header[23] = 0xE9, 1, 18, 1
    blob = bytes(header) + struct.pack("<II", 0, len(payload)) + payload + b"\0"
    blob += bytes(-len(blob) % 16)
    return blob + hashlib.sha256(blob).digest()


def dummy_files(version=VERSION, board=BOARD):
    payload = b"ESP32-P4-3Can\0" + version.encode() + b"\0"
    if board:
        payload += b"P4_TARGET=" + board.encode() + b"\0"
    app = dummy_image(payload)
    full = bytearray(b"\xff" * 0x11000)
    boot = dummy_image(b"test")
    full[0x2000:0x2000 + len(boot)] = boot
    entries = [
        (1, 2, 0x9000, 0x5000), (1, 0, 0xE000, 0x2000),
        (0, 16, 0x10000, 0x300000), (0, 17, 0x310000, 0x300000),
        (1, 129, 0x610000, 0x9E0000), (1, 3, 0xFF0000, 0x10000),
    ]
    for i, entry in enumerate(entries):
        struct.pack_into("<HBBII", full, 0x8000 + 32 * i, 0x50AA, *entry)
    full[0x80C0:0x80C2] = b"\xeb\xeb"
    full[0x80D0:0x80E0] = hashlib.md5(full[0x8000:0x80C0], usedforsecurity=False).digest()
    full[0xE000:0xE004] = b"\x01\0\0\0"
    full[0xE01C:0xE020] = b"\x9a\x98\x43\x47"
    full[0x10000:0x10000 + len(app)] = app
    return bytes(full), app


class ToolTests(unittest.TestCase):
    def setUp(self):
        ctx = contextlib.ExitStack()
        self.addCleanup(ctx.close)
        self.root = Path(ctx.enter_context(tempfile.TemporaryDirectory()))
        self.dist = self.root / "dist"
        self.dist.mkdir()
        for mod in (build, flash):
            ctx.enter_context(patch.object(mod, "ROOT", self.root))
            ctx.enter_context(patch.object(mod, "DIST", self.dist))
        # Neither subprocesses nor real device discovery can run in these tests.
        self.run = ctx.enter_context(patch("subprocess.run"))
        self.ports = ctx.enter_context(patch("glob.glob", return_value=[]))
        self.tool = ctx.enter_context(patch.object(flash, "find_esptool", return_value="mock-esptool"))
        ctx.enter_context(contextlib.redirect_stdout(io.StringIO()))
        self.hdr = self.root / "core" / "board_config.h"
        self.hdr.parent.mkdir()
        self.hdr.write_text(f'#define FW_VERSION "{VERSION}"\n')
        self.full, self.app = dummy_files()

    def image(self, version=VERSION, board=BOARD):
        return self.dist / f"ESP32-P4-3Can-v{version}-{board}.FULLFLASH.merged.bin"

    def cli(self, module, *args):
        with patch.object(sys, "argv", [module.__name__, *map(str, args)]):
            return module.main()

    def test_supported_targets_and_legacy_images(self):
        for board in ("C6-ETH-REV1", "C6-ETH-REV3", "C5-WIFI6-REV3"):
            for ver, tag in ((VERSION, board), ("1.0.10", None)):
                full, app = dummy_files(ver, tag)
                end = build.validate_fullflash(full, ver, board)
                self.assertEqual(full[0x10000:end], app)

    def test_truncation(self):
        for size in (0, 1, 512, 0x2020, 0x10000, 0x10000 + len(self.app) - 1):
            with self.subTest(size=size), self.assertRaises(ValueError):
                build.validate_fullflash(self.full[:size], VERSION, BOARD)

    def test_damage_or_ota_in_place_of_merged(self):
        for offset in (0x2000, 0x2021, 0x8000, 0x80CA, 0x80DE, 0x9000,
                       0xE000, 0xE01C, 0x10000, 0x10020, -1):
            damaged = bytearray(self.full)
            damaged[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                build.validate_fullflash(damaged, VERSION, BOARD)
        self.assertRaises(ValueError, build.validate_fullflash, self.app, VERSION, BOARD)

    def test_wrong_version_wrong_board_or_missing_marker(self):
        for ver, board in (("1.1.1", BOARD), (VERSION, "C6-ETH-REV1"), (VERSION, None)):
            raw, _ = dummy_files(ver, board)
            self.image().write_bytes(raw)
            with self.assertRaises(ValueError):
                self.cli(flash, "--bin", self.image(), "--erase")
        self.run.assert_not_called()
        self.tool.assert_not_called()

    def test_numeric_versions_and_ambiguous_boards(self):
        for ver in ("1.0.9", "1.0.10", "1.0.8", "2.0.0-rc1"):
            self.image(ver).touch()
        self.assertEqual(flash.find_latest_fullflash(), self.image("1.0.10"))
        self.image(board="C5-WIFI6-REV3").touch()
        self.assertRaises(RuntimeError, flash.find_latest_fullflash)
        self.assertEqual(flash.find_latest_fullflash(BOARD), self.image("1.0.10"))
        self.assertRaises(RuntimeError, flash.find_latest_fullflash, "C6-ETH-REV1")

    def test_stale_build_requires_explicit_selection(self):
        old, _ = dummy_files("1.0.10", None)
        path = self.image("1.0.10")
        path.write_bytes(old)
        self.assertRaises(ValueError, self.cli, flash, "--dry-run")
        self.assertEqual(self.cli(flash, "--bin", path, "--dry-run"), 0)
        self.run.assert_not_called()

    def test_missing_or_ambiguous_ports(self):
        self.assertRaises(RuntimeError, flash.find_serial_port)
        self.ports.return_value = ["one", "two"]
        self.assertRaises(RuntimeError, flash.find_serial_port)
        self.ports.return_value = ["one"]
        self.assertEqual(flash.find_serial_port(), "one")

    def test_dry_run_and_target_gate(self):
        self.image().write_bytes(self.full)
        for target in ("c5", "rev1"):
            self.assertRaises(ValueError, self.cli, flash, "--bin", self.image(), "--target", target)
        self.assertEqual(self.cli(flash, "--dry-run", "--target", "standard"), 0)
        self.tool.assert_not_called()
        self.ports.assert_not_called()
        self.run.assert_not_called()

    def test_flash_ranges_and_erase_policy(self):
        self.image().write_bytes(self.full)

        def check_plan(cmd, check):
            self.assertTrue(check)
            self.assertEqual("--erase-all" in cmd, erase)
            self.assertIn("write_flash", cmd)
            sections = {int(cmd[i], 16): Path(cmd[i + 1]).read_bytes() for i in (-6, -4, -2)}
            self.assertEqual(sections, {
                0x2000: self.full[0x2000:0x9000],
                0xE000: self.full[0xE000:0x10000],
                0x10000: self.app,
            })

        self.run.side_effect = check_plan
        with patch.object(Path, "is_char_device", return_value=True):
            for options, erase in (([], False), (["--no-erase"], False), (["--erase"], True)):
                self.assertEqual(self.cli(flash, "--port", "mock-port", *options), 0)
        self.assertEqual(self.run.call_count, 3)
        self.ports.assert_not_called()

    def test_standard_and_rev3_build_the_same_target(self):
        with patch.object(build, "compile_variant") as compile_variant:
            for target in ("rev3", "standard"):
                self.assertEqual(self.cli(build, "--target", target), 0)
                compile_variant.assert_called_once_with(BOARD, "postv3", [], fullflash_only=False)
                compile_variant.reset_mock()

    def test_version_header_must_be_valid(self):
        self.hdr.write_text('#define FW_VERSION "draft"\n')
        self.assertRaises(ValueError, build.read_fw_version)

    def test_packaging_and_rejection_of_stale_ota(self):
        cache = self.root / ".build_cache" / BOARD
        cache.mkdir(parents=True)
        self.assertRaises(FileNotFoundError, build.compile_variant, BOARD, "postv3", [])
        (cache / "ESP32-P4-3Can.ino.merged.bin").write_bytes(self.full + b"\xff" * 8192)
        ota = cache / "ESP32-P4-3Can.ino.bin"
        ota.write_bytes(b"stale")
        self.assertRaises(ValueError, build.compile_variant, BOARD, "postv3", [])
        self.assertFalse(list(self.dist.iterdir()))
        ota.write_bytes(self.app)
        build.compile_variant(BOARD, "postv3", [], fullflash_only=True)
        self.assertEqual(list(self.dist.iterdir()), [self.image()])
        build.compile_variant(BOARD, "postv3", [])
        self.assertEqual(self.image().read_bytes(), self.full)
        self.assertEqual(next(self.dist.glob("*.OTA.bin")).read_bytes(), self.app)
        self.assertIn(f'compiler.cpp.extra_flags=-DP4_BUILD_VARIANT="{BOARD}"',
                      self.run.call_args.args[0])


if __name__ == "__main__":
    unittest.main()
