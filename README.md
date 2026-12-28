# ESP32-P4-3Can

<p align="center">
  <strong>English</strong> | <a href="./README.zh-CN.md">简体中文</a>
</p>

A clean-room, 3-channel Tesla CAN gateway firmware for **ESP32-P4** (C6 Wi-Fi 6 / C5 Wi-Fi 6 / RMII Ethernet fallback), featuring a mobile-first dark UI, zero-reboot daily driving assists, thermal & chip temperature telemetry, pre-install wiring self-test, and live bus-mismatch protection.

> **⚠️ DISCLAIMER & RISK WARNING — READ BEFORE USE**
>
> This project is provided strictly for **educational, automotive research, and isolated bench-testing purposes**.
>
> 1. **Vehicle Safety**: Connecting third-party hardware to a vehicle's CAN bus or injecting/modifying CAN frames may cause unexpected vehicle behavior, warning alerts, or loss of driver-assistance features. **Never rely on unofficial modifications on public roads; always keep your hands ready and remain in full control of the vehicle.**
> 2. **Warranty & Account Risk**: Enabling tier overrides (`0x331` / 2+2 EAP) or modifying CAN signals may **void your manufacturer warranty** and carries a risk of **automaker backend detection, VIN flagging, or feature suspension/bans**.
> 3. **Legal Compliance**: You are solely responsible for ensuring compliance with all applicable local traffic laws and vehicle modification regulations.
> 4. **No Warranty**: This software is provided **"AS IS"**, without warranty of any kind, express or implied. By flashing or using this firmware, you assume **100% of all risks and consequences**. The author accepts no liability for any direct or indirect damages, vehicle faults, accidents, or losses.
> 5. **Trademark Notice**: This project is **not affiliated with, authorized by, or endorsed by Tesla, Inc.** All trademarks, brand names, and model names mentioned herein belong to their respective owners.

---

## Supported Hardware (v1.2.2)

All images are built with `16MB` partition layout (`app3M_fat9M_16MB`), universally compatible with both **16MB and 32MB** ESP32-P4 boards:

| Release Image | Target Hardware | Connectivity |
| --- | --- | --- |
| `ESP32-P4-3Can-v1.2.2-C6-WIFI6-ETH-REV3.FULLFLASH.merged.bin` | ESP32-P4 Rev 3.x + C6 / ETH-M | Wi-Fi 6 AP (11 dBm low-power, optional auto-off in D/R, ETH + DHCP fallback) |
| `ESP32-P4-3Can-v1.2.2-C6-WIFI6-ETH-REV1.FULLFLASH.merged.bin` | ESP32-P4 Rev 1.x + C6 / ETH-M | Wi-Fi 6 AP (11 dBm low-power, optional auto-off in D/R, ETH + DHCP fallback) |
| `ESP32-P4-3Can-v1.2.2-C5-WIFI6-ETH-REV3.FULLFLASH.merged.bin` | ESP32-P4 Rev 3.x + C5 / ETH-M | Dual-band Wi-Fi 6 AP (11 dBm low-power, optional auto-off in D/R, ETH + DHCP fallback) |
| `ESP32-P4-3Can-v1.2.2-C5-WIFI6-ETH-REV1.FULLFLASH.merged.bin` | ESP32-P4 Rev 1.x + C5 / ETH-M | Dual-band Wi-Fi 6 AP (11 dBm low-power, optional auto-off in D/R, ETH + DHCP fallback) |

---

## Interface Preview

| Home Dashboard | Daily Driving Assists | Cabin Heating Cutaway |
| :---: | :---: | :---: |
| <img src="./docs/screenshots/home.png" width="240" alt="Home Dashboard"/> | <img src="./docs/screenshots/ap.png" width="240" alt="Driving Assists"/> | <img src="./docs/screenshots/climate.png" width="240" alt="Cabin Climate"/> |

| Thermal Loop & Chip Temps | 3-Channel Bus Diagnostics & Self-Test |
| :---: | :---: |
| <img src="./docs/screenshots/thermal.png" width="240" alt="Thermal Management"/> | <img src="./docs/screenshots/bus.png" width="240" alt="Bus Diagnostics"/> |

---

## Key Features

### 1. Daily Driving Assists (Zero Reboot · No `0x331` Override Required)
- **Hands-On Nag Relief**: Gentle torque pulse only while Autosteer is active and speed > 0; yields immediately on driver steering input.
- **Blinker Auto Lane Change (Basic AP)**: Enables turn-signal lane change (`0x293`) during active basic AP.
- **Manual Lane-Change Auto-Resume**: Automatically re-engages Autosteer after manual blinker lane change once steering stabilizes.
- **Cabin DMS Alert Suppression**: Suppresses cabin camera attention alerts during active AP (`0x3FD` mux 1).
- **Traffic Light & Stop Sign Control (TLSSC)**: Active only in basic AP with built-in always-on Highway (`0x238`) and NOA (`apState == 5`) safety auto-release.
- **Pedal Response & Auto-Chill on AP**: Select Chill / Standard / Sport pedal map (`0x334`) or auto-switch to Chill while AP is engaged.
- **Emergency Brake Light Strobe**: Triggers dynamic brake light strobe (`0x3E9`) under hard braking in Drive.
- **1-Second High-Beam Strobe**: Pull left stalk for 1s to start ~7.1 Hz high-beam strobe immediately (continues after release, flick again to stop, 10s safety auto-stop; normal flash & high/low toggle unaffected).

### 2. Enhanced Assist (`2+2` EAP · Independent Menu with Risk Warning)
- **Park-Only `0x331` Follow-on-RX**: Preserves genuine vehicle `0x331` DLC (6 bytes) and upper bits (`orig & 0xC0`), overriding only the lower 6 bits to `0x12` in non-driving gears (`P`) for stable, zero-reboot Park operation.
- **NOA Auto-Blinker** & **Extended Road Visualization** (pure visualization bit 37 with AP pause guard).

### 3. Cabin Heating, Battery Preheat & Thermal Telemetry
- **Interactive Cabin Cutaway UI**: View stock steering wheel & seat heating levels, or enable custom override per seat/wheel (auto-resets to stock on disconnect/reboot).
- **Battery Preconditioning**: Configurable target temperature (`25–45 °C`) with measured BMS mean temp gate, 45s feedback timeout, and 30-minute safety cap.
- **Thermal Loop Schematic & Chip Temps**: Live Octovalve / coolant loop diagram plus MCU CPU/PCB (`0x353`), AP SoC (`0x5E9`/`0x3FC`/`0x499`), BMS, PCS, inverter, and oil pump temperatures.
- **One-Tap Service Mode**: Park-verified `0x339` service mode trigger.

### 4. Wiring Safety & Diagnostics
- **Pre-Install Bench Self-Test**: While powered via USB only (unplugged from car), runs an 80 µs transceiver check to catch **CANH/CANL shorts**, stuck-low buses, or unpowered/miswired transceivers. Automatically hides & locks once live car traffic is detected.
- **Live Bus-Mismatch Detection & Auto-Lock**: Fingerprints exclusive `BODY` / `CHASSIS` / `PARTY` IDs to detect swapped harnesses, immediately displaying which channels are swapped and **locking all CAN TX to zero**.
- **4-Color Header Status Dots**: Green (online), Amber (bus swap / RX error `≥ 32` / TX error `≥ 96`), Red (`Bus-Off` / self-test fault), Gray (asleep / silent lock).
- **Recessive TX Idle Guard**: Unconfigured boards drive CAN TX pins `HIGH` (recessive) before vehicle profile confirmation so transceivers never pull vehicle buses dominant.

---

## Default CAN Pinout & Bus Roles

| Physical Port | Default TX | Default RX | Standard 3/Y / Highland / Juniper | Model YL (Swapped) |
| --- | --- | --- | --- | --- |
| CAN 1 | GPIO 20 | GPIO 21 | `BODY` | `CHASSIS` |
| CAN 2 | GPIO 22 | GPIO 23 | `CHASSIS` | `BODY` |
| CAN 3 | GPIO 26 | GPIO 27 | `PARTY` | `PARTY` |

All buses run at **500 kbps** with a 3-second silence timeout (zero TX when vehicle sleeps).

---

## Flashing & First-Time Setup

### Option A: Browser Flasher (Windows / macOS / Linux)
1. Connect the ESP32-P4 board via USB-C.
2. Open [Espressif esptool-js](https://espressif.github.io/esptool-js/) in Chrome/Safari.
3. Click **Connect**, select your board's serial port, add the matching `.FULLFLASH.merged.bin`, set Flash Address to **`0x0`**, and click **Program**.

### Option B: macOS CLI Helper
```bash
python3 tools/flash_mac.py --target rev3   # or --target rev1 / --target c5 / --target c5rev1
```
*(Add `--erase` for a full flash wipe. By default `flash_mac.py` preserves existing NVS settings.)*

### Connecting to the Web Dashboard
- **Wi-Fi AP (Default)**: SSID `ESP32-P4-3CAN`, Password `12345678` (runs at 11 dBm low-power cabin TX; supports hidden SSID and optional auto-off in D/R gear to reduce heat).
- **Wired Ethernet Fallback (ETH-M)**: Plug an Ethernet cable directly into your laptop/phone; the built-in DHCP server automatically assigns `192.168.4.2–20` (no manual IP setup required).
- Open **`http://192.168.4.1/`**, select your **Vehicle Architecture**, and save.

### Wireless OTA Updates (Future `v1.2.x` Releases)
- Upload the matching `.OTA.bin` in **Firmware Update (OTA)** — verification checks embedded binary tags (`P4_SIGN=π3.14` + board target), so renamed `.bin` files still work while wrong-board images are safely rejected.
- During OTA in Park, `BODY`/`PARTY` drivers pause while `CHASSIS` keeps `0x331` alive to prevent MCU mid-upload reboots; the web page automatically probes reconnect and returns to the home screen once reboot finishes.

---

## Building from Source

Requires `arduino-cli`, `esp32:esp32` Arduino Core `3.3.12`, and Python 3:

```bash
python3 tools/build_firmware.py --target rev3     # C6-WIFI6-ETH-REV3
python3 tools/build_firmware.py --target rev1     # C6-WIFI6-ETH-REV1
python3 tools/build_firmware.py --target c5       # C5-WIFI6-ETH-REV3
python3 tools/build_firmware.py --target c5rev1   # C5-WIFI6-ETH-REV1
python3 tools/build_firmware.py --target all      # Build all 4 targets
```

---

## License

Released under the [MIT License](./LICENSE).
