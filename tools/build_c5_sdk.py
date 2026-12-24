#!/usr/bin/env python3
"""
Builds an isolated ESP32-P4 Arduino SDK directory targeting an ESP32-C5
ESP-Hosted co-processor (e.g. Waveshare ESP32-P4-WIFI6-DB-M / DB-U),
without modifying the global Arduino15 esp32p4-libs (C6) installation.
"""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path


def patch_sdkconfig_h(text: str) -> str:
    replacements = [
        ("#define CONFIG_ESP_HOSTED_CP_TARGET_ESP32C6 1", "#define CONFIG_ESP_HOSTED_CP_TARGET_ESP32C5 1"),
        ('#define CONFIG_ESP_HOSTED_IDF_SLAVE_TARGET "esp32c6"', '#define CONFIG_ESP_HOSTED_IDF_SLAVE_TARGET "esp32c5"'),
        ("#define CONFIG_SLAVE_IDF_TARGET_ESP32C6 1", "#define CONFIG_SLAVE_IDF_TARGET_ESP32C5 1"),
        (
            "#define CONFIG_SLAVE_SOC_WIFI_MAC_VERSION_NUM 2",
            "#define CONFIG_SLAVE_SOC_WIFI_NAN_SUPPORT 1\n"
            "#define CONFIG_SLAVE_SOC_WIFI_MAC_VERSION_NUM 3\n"
            "#define CONFIG_SLAVE_SOC_WIFI_SUPPORT_5G 1",
        ),
    ]
    for old, new in replacements:
        if old not in text:
            raise RuntimeError(f"Expected macro not found in sdkconfig.h: {old}")
        text = text.replace(old, new, 1)
    return text


def patch_sdkconfig_txt(text: str) -> str:
    text = text.replace("CONFIG_ESP_HOSTED_CP_TARGET_ESP32C6=y", "CONFIG_ESP_HOSTED_CP_TARGET_ESP32C5=y")
    text = text.replace('CONFIG_ESP_HOSTED_IDF_SLAVE_TARGET="esp32c6"', 'CONFIG_ESP_HOSTED_IDF_SLAVE_TARGET="esp32c5"')
    text = text.replace("CONFIG_SLAVE_IDF_TARGET_ESP32C6=y", "# CONFIG_SLAVE_IDF_TARGET_ESP32C6 is not set")
    text = text.replace("# CONFIG_SLAVE_IDF_TARGET_ESP32C5 is not set", "CONFIG_SLAVE_IDF_TARGET_ESP32C5=y")
    text = text.replace(
        "CONFIG_SLAVE_SOC_WIFI_MAC_VERSION_NUM=2",
        "CONFIG_SLAVE_SOC_WIFI_NAN_SUPPORT=y\nCONFIG_SLAVE_SOC_WIFI_MAC_VERSION_NUM=3\nCONFIG_SLAVE_SOC_WIFI_SUPPORT_5G=y",
    )
    text = text.replace('CONFIG_IDF_SLAVE_TARGET="esp32c6"', 'CONFIG_IDF_SLAVE_TARGET="esp32c5"')
    return text


def find_tool(arduino15: Path, binary_name: str) -> Path:
    rv32 = arduino15 / "packages" / "esp32" / "tools" / "esp-rv32"
    matches = sorted(rv32.rglob(binary_name))
    if not matches:
        raise RuntimeError(f"Could not find {binary_name} under {rv32}")
    return matches[-1]


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--arduino15", type=Path, default=Path.home() / "Library" / "Arduino15")
    parser.add_argument("--core-version", default="3.3.12")
    parser.add_argument("--src-dir", type=Path, required=True)
    parser.add_argument("--out-sdk", type=Path, required=True)
    args = parser.parse_args()

    orig_sdk = args.arduino15 / "packages" / "esp32" / "tools" / "esp32p4-libs" / args.core_version
    if not orig_sdk.is_dir():
        raise RuntimeError(f"Original esp32p4-libs not found at {orig_sdk}")

    gcc = find_tool(args.arduino15, "riscv32-esp-elf-gcc")
    ar = find_tool(args.arduino15, "riscv32-esp-elf-ar")

    out_sdk = args.out_sdk.resolve()
    if out_sdk.exists():
        shutil.rmtree(out_sdk)
    out_sdk.mkdir(parents=True)

    for item in orig_sdk.iterdir():
        dest = out_sdk / item.name
        if item.name in ("qio_qspi", "dio_qspi"):
            shutil.copytree(item, dest)
        elif item.name == "lib":
            dest.mkdir()
            for libf in item.iterdir():
                if libf.name in ("libespressif__esp_hosted.a", "libespressif__esp_wifi_remote.a"):
                    continue
                os.symlink(libf, dest / libf.name)
        elif item.name == "sdkconfig":
            dest.write_text(patch_sdkconfig_txt(item.read_text(encoding="utf-8")), encoding="utf-8")
        else:
            os.symlink(item, dest)

    for mem_dir in ("qio_qspi", "dio_qspi"):
        hdr = out_sdk / mem_dir / "include" / "sdkconfig.h"
        hdr.write_text(patch_sdkconfig_h(hdr.read_text(encoding="utf-8")), encoding="utf-8")

    base_cmd = [
        str(gcc),
        "-c",
        f"@{out_sdk / 'flags' / 'c_flags'}",
        f"@{out_sdk / 'flags' / 'defines'}",
        "-iprefix",
        f"{out_sdk / 'include'}/",
        f"@{out_sdk / 'flags' / 'includes'}",
        f"-I{out_sdk / 'qio_qspi' / 'include'}",
    ]

    obj_root = out_sdk / "_objs"
    (obj_root / "hosted").mkdir(parents=True)
    (obj_root / "wifi_remote").mkdir(parents=True)

    hosted_root = args.src_dir / "espressif__esp_hosted"
    hosted_incs = [
        hosted_root / "host",
        hosted_root / "host/api/include",
        hosted_root / "host/drivers/transport",
        hosted_root / "host/drivers/transport/spi",
        hosted_root / "host/drivers/transport/sdio",
        hosted_root / "host/drivers/serial",
        hosted_root / "host/utils",
        hosted_root / "host/api/priv",
        hosted_root / "host/drivers/rpc/core",
        hosted_root / "host/drivers/rpc/slaveif",
        hosted_root / "host/drivers/rpc/wrap",
        hosted_root / "host/drivers/virtual_serial_if",
        hosted_root / "common",
        hosted_root / "common/log",
        hosted_root / "common/rpc",
        hosted_root / "common/transport",
        hosted_root / "common/protobuf-c",
        hosted_root / "common/proto",
        hosted_root / "common/mempool/include",
        hosted_root / "common/utils",
        hosted_root / "host/drivers/bt",
        hosted_root / "host/drivers/power_save",
        hosted_root / "host/port/esp/freertos/include",
    ]
    hosted_srcs = [
        "host/api/src/esp_wifi_weak.c",
        "host/api/src/esp_hosted_api.c",
        "host/api/src/esp_hosted_transport_config.c",
        "host/api/src/esp_hosted_ota_api.c",
        "host/drivers/transport/transport_drv.c",
        "host/drivers/transport/transport_util.c",
        "host/drivers/serial/serial_ll_if.c",
        "host/utils/stats.c",
        "host/drivers/serial/serial_drv.c",
        "host/drivers/rpc/core/rpc_core.c",
        "host/drivers/rpc/core/rpc_req.c",
        "host/drivers/rpc/core/rpc_rsp.c",
        "host/drivers/rpc/core/rpc_evt.c",
        "host/drivers/rpc/core/rpc_utils.c",
        "host/drivers/rpc/slaveif/rpc_slave_if.c",
        "host/drivers/rpc/wrap/rpc_wrap.c",
        "host/drivers/virtual_serial_if/serial_if.c",
        "common/protobuf-c/protobuf-c/protobuf-c.c",
        "common/proto/esp_hosted_rpc.pb-c.c",
        "common/utils/esp_hosted_cli.c",
        "host/drivers/bt/vhci_drv.c",
        "host/drivers/power_save/power_save_drv.c",
        "host/drivers/transport/sdio/sdio_drv.c",
        "host/port/esp/freertos/src/port_esp_hosted_host_init.c",
        "host/port/esp/freertos/src/port_esp_hosted_host_os.c",
        "host/port/esp/freertos/src/port_esp_hosted_host_transport_defaults.c",
        "host/port/esp/freertos/src/port_esp_hosted_host_sdio.c",
    ]

    hosted_objs = []
    inc_args = [f"-I{p}" for p in hosted_incs]
    for rel in hosted_srcs:
        src = hosted_root / rel
        obj = obj_root / "hosted" / (Path(rel).name + ".obj")
        subprocess.run(base_cmd + inc_args + [str(src), "-o", str(obj)], check=True)
        hosted_objs.append(str(obj))

    hosted_a = out_sdk / "lib" / "libespressif__esp_hosted.a"
    subprocess.run([str(ar), "rcs", str(hosted_a)] + hosted_objs, check=True)
    print(f"Built {hosted_a} ({len(hosted_objs)} objects)")

    wr_root = args.src_dir / "espressif__esp_wifi_remote"
    idf_wifi_root = args.src_dir / "esp_wifi_idf"
    wr_incs = [
        wr_root / "include",
        wr_root / "idf_v5.5" / "include",
        wr_root / "idf_v5.5" / "include" / "injected",
    ]
    wr_srcs = [
        wr_root / "esp_wifi_remote.c",
        wr_root / "esp_wifi_remote_net.c",
        wr_root / "idf_v5.5" / "esp_wifi_remote_weak.c",
        wr_root / "idf_v5.5" / "esp_eap_client_remote_weak.c",
        wr_root / "idf_v5.5" / "esp_wifi_with_remote.c",
        wr_root / "idf_v5.5" / "esp_eap_client_with_remote.c",
        idf_wifi_root / "wifi_default.c",
        idf_wifi_root / "wifi_netif.c",
        idf_wifi_root / "wifi_default_ap.c",
    ]

    wr_objs = []
    wr_inc_args = [f"-I{p}" for p in wr_incs]
    for src in wr_srcs:
        obj = obj_root / "wifi_remote" / (src.name + ".obj")
        subprocess.run(base_cmd + wr_inc_args + [str(src), "-o", str(obj)], check=True)
        wr_objs.append(str(obj))

    wr_a = out_sdk / "lib" / "libespressif__esp_wifi_remote.a"
    subprocess.run([str(ar), "rcs", str(wr_a)] + wr_objs, check=True)
    print(f"Built {wr_a} ({len(wr_objs)} objects)")
    shutil.rmtree(obj_root, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
