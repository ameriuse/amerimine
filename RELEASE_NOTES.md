# Release Notes — AmeriMine v3.0.0

**Release date:** 2026-05-16
**Tag:** `v3.0.0`
**Firmware binary size:** ~1.72 MB
**Tested on:** ESP32-2432S028R (Sunton JC2432W328 / generic CYD 2.8″)

---

## Highlights

- 🎯 **First commercial-release-ready cut.** Every gating item in
  `MANIFEST.md` §F is checked off.
- 🔥 **5 d 13 h burn-in verified** on the dev unit: 99.66 % share
  acceptance (48,902 / 49,070), 703 KH/s sustained, 683 G hashes
  computed, zero unexpected reboots.
- 🛡️ **Reliability hardened**: mining-task watchdog, WiFi exponential-
  backoff auto-reconnect, pool failover, crash-reason tracking, NVS
  persistence — all running.
- 🔒 **Privacy-first setup**: on-device touch keyboard. WiFi password
  never leaves the unit. No app, no captive portal, no QR.
- 📡 **OTA support shipped**: every unit listens on
  `amerimine-XXXX.local` for future firmware updates over the buyer's
  home WiFi (per-device MAC-derived password).
- 🎨 **Brand identity finalised**: Ameriuse "A + arrow" logo
  bitmap-rendered on the boot splash, welcome wizard, and About screen.

---

## What's new vs. v2.x (SparkMiner / NovaMiner working name)

### Branding & licensing
- Renamed **NovaMiner / SparkMiner → AmeriMine** across every UI string,
  source comment, NVS namespace, AP-SSID prefix, and worker name.
- Upstream attribution preserved per GPL-3.0 §5(b) — `LICENSE` copyright
  header lists the full chain (HAN Miner → NerdMiner_v2 → BitsyMiner →
  SparkMiner → AmeriMine).
- `NOTICES.md` + printable `LEGAL_NOTICES.txt` ready to ship with every
  retail package per GPL-3.0 §6.
- `LEGAL_NOTICES.txt` is itself CC0 so resellers can reuse it.

### Setup wizard (touch keyboard)
- On-device 3-step setup: WiFi scan → password keyboard → BTC keyboard
- BTC address validated against length + prefix rules (1.../3...: 26–35
  chars; bc1q.../bc1p...: 42–62 chars, lowercase)
- `WALLET_PREFILL` developer-default removed — every shipped unit
  requires the buyer to enter their own wallet
- Per-device AP password (only used if captive-portal fallback is
  triggered): `ameri<6-hex-of-MAC>` instead of the legacy fixed
  `minebitcoin`

### UI (Premium Glass theme)
- Boot splash: dark navy gradient, AmeriMine wordmark with brand-blue
  "Mine" suffix, version + tagline
- Mining screen: glass hero hashrate card with amber drop-shadow,
  animated pixel-art mascot, live 60 s sparkline, 4 stat tiles
  (VALID / TPLS / BDIF / SHRS), per-device topbar (C+F temp / clock /
  uptime / RSSI / pool ping / BTC price)
- New **Burn-In screen** (single-click cycle to it): lifetime hashes /
  shares / uptime / reboots / disconnects / pool switches / max temp /
  last crash reason / first-boot timestamp
- New **About screen**: brand mark, firmware version, build date, MAC
  serial, IP, license, repo URL — satisfies GPL-3.0 §5(d) in-app
  attribution requirement

### Reliability
- **Phase 3 P3.1 — Mining watchdog.** Soft-reboots if `s_stats.hashes`
  stalls > 30 s while WiFi + pool + miner are all reportedly healthy.
- **Phase 3 P3.2 — WiFi auto-reconnect.** Exponential backoff
  1 / 2 / 4 / 8 / 16 / 32 / 60 s. Full-screen warning after 5
  consecutive failures in 5 min. Indefinite retry.
- **Phase 3 P3.3 — Pool failover.** Default secondary is
  `solo.ckpool.org:3333`. Switch after 60 s of pool silence; retry
  primary every 30 s while on backup.
- **Phase 3 P3.4 — NVS persistence layer.** New `am_stats` namespace
  stores lifetime ops counters (reboots / watchdog recoveries / WiFi
  disconnects / pool switches / max temp / crash reason / first-boot
  timestamp).
- **Phase 3 P3.6 — Crash-reason tracking.** `esp_reset_reason()` mapped
  to short string + persisted; benign reasons (cold boot, intentional
  ESP.restart) deliberately don't overwrite previous crash markers.

### Performance (vs. v2.9.5)
- **Phase 2 P2.1** — Bluetooth controller disabled at boot
  (`btStop()` + `esp_bt_controller_disable/deinit/mem_release`).
  Frees ~30 KB heap, eliminates BT/WiFi radio contention. Gain:
  +3–8 KH/s.
- **Phase 2 P2.2** — `WIFI_PS_NONE` forced explicitly via
  `esp_wifi_set_ps(WIFI_PS_NONE)` after WiFi associates. Gain:
  +3–8 KH/s and lower share-submission latency.
- **Phase 2 P2.3** — Display refresh stretched from 1 s → 2 s.
  Gain: +1–3 KH/s.

### Safety
- **Battery-presence safety check** — refuses to start mining when
  voltage on a `BATT_VBAT_PIN` (if defined for the board) indicates a
  battery is attached. AmeriMine is rated USB-only.
- Full-screen "WIFI LOST" warning when 5 reconnects fail in 5 min.

### Update path
- **Phase 5 — ArduinoOTA.** mDNS hostname `amerimine-XXXX.local`,
  per-device MAC-derived password. Default port 3232.

### Dev / build infrastructure
- `esp32-2432s028-prod` PlatformIO env added — production build with
  `NDEBUG` + `AMERIMINE_PRODUCTION` flags. Ship from this env, not the
  dev one.
- `scripts/convert_logo.py` — PNG → RGB565 byte-array converter for
  the brand mark (rerun any time `images/amerimine_logo.png` changes).
- `scripts/e2e_dev_test.py` — host-side serial driver that flashes,
  provisions, and burns-in a unit via the dev-mode UART back-door
  (build flag `AMERIMINE_DEV_SERIAL_CFG=1`).

---

## Hardware verified
- ESP32-2432S028R (CYD 1-USB, ILI9341, resistive touch)

## Hardware supported but not re-verified for v3.0
- ESP32-2432S028R 2-USB variant
- ESP32-2432S028R ST7789 variant
- Freenove ESP32-S3 (FNK0104)
- ESP32-S3 DevKit
- ESP32-S3 / C3 Mini & OLED variants
- ESP32 Headless

Each of these has its own `[env:...]` block in `platformio.ini` and
should still build clean — but the brand-new boot splash + welcome
wizard have been visually validated only on the primary CYD ILI9341.

---

## Known issues / deferred

- **HTTPS stats API** is disabled by default (`enableHttpsStats=false`)
  because the on-chip TLS stack drops mining hashrate and is
  fragmentation-prone. Stats panel shows `$---` and `Net Hash: ---`
  until the buyer configures a stats proxy URL or a custom HTTP-stats
  endpoint. This is intentional — production stability over cosmetic
  numbers.
- **`[HEAP] WARNING: Memory getting low`** logs may appear in the serial
  monitor when free heap dips below ~50 KB during WiFi/TLS handshake.
  Heap is stable around 42–44 KB during steady-state mining; no leak.
  The warning threshold is conservatively set. To be tuned in v3.1.

---

## Upgrade path

- **Fresh install:** flash `cyd-1usb_factory.bin` over USB at `0x0`
  with esptool. NVS is wiped → device boots into the welcome wizard.
- **Upgrade from v2.x:** flash `cyd-1usb_firmware.bin` only (skips
  bootloader); NVS WiFi credentials carry forward, but wallet may need
  re-entry because the legacy `SparkMiner` worker name is auto-
  rewritten to `amerimine-XXXX` on first boot.

---

## Credits

This release was hardened over several focused sessions of code review,
end-to-end hardware testing, and visual UX iteration. The mining core
remains BitsyMiner's pipelined Xtensa-assembly SHA-256, the multi-board
display layer + Stratum stack remain SparkMiner's upstream work, and
the legal-doc + commercial-readiness work is all new in v3.0.

See `NOTICES.md` for the full attribution chain.

— Ameriuse, May 2026
