# AmeriMine v3.0

**Privacy-first Bitcoin solo-lottery miner for the ESP32 "Cheap Yellow Display" 2.8″ board (JC2432W328 / ESP32-2432S028).**

[![License: GPL-3.0](https://img.shields.io/badge/License-GPL%203.0-blue.svg)](LICENSE)
[![Burn-in: 5d](https://img.shields.io/badge/burn--in-5d%2013h-success.svg)]()
[![Acceptance: 99.66%](https://img.shields.io/badge/share%20acceptance-99.66%25-success.svg)]()
[![Hashrate: 703 KH/s](https://img.shields.io/badge/hashrate-703%20KH%2Fs-informational.svg)]()

AmeriMine is the firmware that powers the **Ameriuse "Hash Core" Bitcoin solo-lottery miner** — a small, low-power, educational/collectible device that participates in the Bitcoin lottery. It uses hardware-accelerated SHA-256 on the ESP32 to compute about **700 KH/s** while drawing roughly 0.5 W.

> **Solo-mining disclaimer.** This device is *not* economically viable for Bitcoin mining. The odds of finding a block at ~700 KH/s vs. the current Bitcoin network (~600 EH/s) are roughly **1 in 10¹⁵** per block. AmeriMine is sold and supported as an **educational, hobbyist, and collectible** product. No expectation of profit is implied or guaranteed.

---

## Features

### Mining performance
- **~703 KH/s sustained** on stock ESP32-D0WD-V3 hardware
- Hardware SHA-256 peripheral driven by pipelined Xtensa assembly (from BitsyMiner upstream)
- Dual-core: Core 1 dedicated to mining, Core 0 to WiFi / Stratum / display / supervisory tasks
- 99.66 % share acceptance verified over 5 d 13 h of continuous burn-in on real hardware
- Best difficulty tracking, lifetime share counters, persistent across reboots

### Setup
- **On-device touch keyboard** — buyer types WiFi SSID + password + Bitcoin address directly on the device, no app, no captive portal, no QR code, no phone required
- WiFi password never leaves the device — more private than QR / captive-portal-based competitors
- BTC address validation at entry time (Legacy 1…, P2SH 3…, Bech32 bc1q…, Bech32m bc1p…)
- 60-second setup; mining starts automatically afterwards

### UI
- 4-screen single-click cycle: **Mining → Stats → Clock → Burn-In → About**
- Mining screen: glass-panel hero hashrate, animated mascot, live 60-second sparkline, 4 stat tiles (VALID / TPLS / BDIF / SHRS), per-device topbar with C+F temperature, NTP clock, uptime, RSSI, pool ping, BTC price
- Burn-In screen: lifetime totals (hashes / shares / uptime / reboots / disconnects), best difficulty, max temp, last crash reason, first-boot timestamp — print this before shipping each unit
- About screen: brand mark, firmware version, build date, serial, IP, license, repo URL

### Reliability (the part that makes it sellable)
- **Mining-task watchdog** — soft-reboots if `s_stats.hashes` stalls > 30 s while WiFi + pool are healthy
- **WiFi auto-reconnect** — exponential backoff (1 / 2 / 4 / 8 / 16 / 32 / 60 s), full-screen warning after 5 consecutive failures in 5 min
- **Pool failover** — primary → secondary after 60 s of silence; auto-retry primary every 30 s on backup
- **Crash-reason tracking** — `esp_reset_reason()` mapped to a short string and persisted to NVS, displayed on burn-in screen
- **NVS persistence** — total hashes, shares, best difficulty, uptime, reboot/watchdog/disconnect/pool-switch counters, max temperature, first-boot timestamp; all survive power cycles
- **Battery-presence safety check** — on boards with a `BATT_VBAT_PIN` defined, refuses to start mining if a battery is connected (USB-only device, LiPo over-discharge risk)

### Updates
- **OTA support** (Phase 5) — every shipped unit listens on `amerimine-XXXX.local` (mDNS) for firmware updates over LAN with a per-device password derived from the MAC
- Any bug found in the field can be fixed by `pio run -t upload --upload-port amerimine-XXXX.local` — no RMA required for firmware issues

### Privacy & security
- WiFi credentials entered on the device, persisted only in the device's NVS
- Per-device AP password (when AP-mode setup is used) — every unit has its own 11-character WPA password derived from MAC, not a fixed factory password
- Bluetooth controller disabled at boot (no BT-classic / BLE traffic on the air)
- `WIFI_PS_NONE` during mining — measurable 3-8 KH/s gain plus lower share-submission latency

### Legal & licensing (commercial-sale ready)
- **GPL-3.0** with full upstream attribution (HAN Miner → NerdMiner_v2 → BitsyMiner → SparkMiner → AmeriMine)
- `NOTICES.md`, `LEGAL_NOTICES.txt` ready for in-package shipping per GPL-3.0 §6
- No firmware signing, no bootloader lock — buyers can rebuild + flash their own modifications (anti-tivoization compliant)

---

## Hardware

| Component | Spec |
|---|---|
| Board | ESP32-2432S028R (Sunton JC2432W328 / generic "CYD") |
| MCU | ESP32-D0WD-V3 dual-core @ 240 MHz |
| RAM | 520 KB SRAM (typical free heap during mining: ~42 KB) |
| Flash | 4 MB |
| Display | 2.8″ ILI9341 TFT, 240 × 320, with resistive XPT2046 touch |
| Connectivity | WiFi 2.4 GHz 802.11 b/g/n (no BT, no 5 GHz) |
| Power | USB-C, ~5 V 1 A, ~0.5 W steady state |
| Storage | MicroSD card slot (optional `config.json` for fleet provisioning) |
| Status | Onboard RGB LED + BOOT button |

---

## Building

```bash
git clone https://github.com/ameriuse/amerimine.git
cd amerimine

# Dev build
pio run -e esp32-2432s028

# Production build (NDEBUG, retail-ready)
pio run -e esp32-2432s028-prod

# Flash over USB
esptool.py --chip esp32 --port COM3 --baud 921600 \
  write_flash 0x0 firmware/v3.0.0/cyd-1usb_factory.bin

# Flash over WiFi (OTA, once unit is on your network)
pio run -e esp32-2432s028-prod -t upload \
  --upload-port amerimine-XXXX.local
```

See [GITHUB_SETUP.md](GITHUB_SETUP.md) for one-time repository setup.

---

## Documentation

- **[USER_MANUAL.md](USER_MANUAL.md)** — for buyers; covers unboxing, setup, troubleshooting, screens
- **[QUICKSTART.md](QUICKSTART.md)** — single-page card to print and ship inside each retail package
- **[CHANGELOG.md](CHANGELOG.md)** — version history
- **[RELEASE_NOTES.md](RELEASE_NOTES.md)** — what's in the current v3.0.0 release
- **[MANIFEST.md](MANIFEST.md)** — release checklist (source-tree hygiene → 48-72 h burn-in → packaging)
- **[NOTICES.md](NOTICES.md)** — third-party attribution (GPL-3 §6 markdown form)
- **[LEGAL_NOTICES.txt](LEGAL_NOTICES.txt)** — printable plain-text version of NOTICES (ships with each unit)
- **[CONTRIBUTING.md](CONTRIBUTING.md)** — contributor licensing + coding-style notes

---

## Project structure

```
amerimine/
├── src/
│   ├── main.cpp                    boot, task creation, watchdog
│   ├── config/                     NVS config + WiFi manager + AP mode
│   ├── display/                    Premium-Glass UI for the 2.8″ TFT
│   ├── dev/                        UART config back-door (dev builds only)
│   ├── mining/                     SHA-256 (hardware + pipelined ASM)
│   ├── ota/                        ArduinoOTA wrapper (Phase 5)
│   ├── setup/                      on-device touch keyboard wizard
│   ├── stats/                      live stats + monitor task
│   └── stratum/                    Stratum v1 client
├── include/
│   ├── board_config.h              per-board pin & constant definitions
│   └── media/
│       ├── amerimine_logo.h        RGB565 brand-mark bitmaps (auto-generated)
│       └── digital_font.h          DigitalNumbers font for hero hashrate
├── scripts/
│   ├── convert_logo.py             PNG → RGB565 byte array
│   └── e2e_dev_test.py             serial-driven end-to-end test harness
├── firmware/                       built .bin artifacts (gitignored)
├── platformio.ini                  build envs (dev + prod + per-board)
└── README.md
```

---

## Acknowledgements

AmeriMine is a derivative work and stands on the shoulders of:

- **HAN Miner** by Valerio Vaccaro (2022)
- **NerdMiner_v2** by Bitmaker (2023) — original ESP32 stratum architecture
- **BitsyMiner** by Justin Williams — pipelined Xtensa-assembly SHA-256 (this is where the 700 KH/s comes from)
- **SparkMiner** by Sneeze / SneezeGUI — multi-board support, live stats, config plumbing

See [NOTICES.md](NOTICES.md) for the full credit chain and library licenses.

---

## License

GPL-3.0. See [LICENSE](LICENSE). Source distribution is required for every shipped unit per §6 — that's what this repository is for.
