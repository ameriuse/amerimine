# Release Manifest

This file is the pre-flight checklist for cutting a AmeriMine release.
Every released firmware bundle and every shipped pre-flashed device must
include the items listed below.

Treat this as a deploy-time checklist. Do not check items off until you
have actually verified them on a real built artifact / real device.

---

## A. Files that MUST be in every source release (GitHub tag / zip)

These are the artifacts a recipient of the source tree is entitled to
under GPL-3.0 §1 ("source code that the work as a whole is based on") and
GPL-3.0 §6 (corresponding source).

| File                          | Purpose                                       | Required? |
|-------------------------------|-----------------------------------------------|-----------|
| `LICENSE`                     | GPL-3.0 text + copyright header               | YES       |
| `NOTICES.md`                  | Third-party attribution (markdown)            | YES       |
| `LEGAL_NOTICES.txt`           | Plain-ASCII version of NOTICES (for printing) | YES       |
| `README.md`                   | Project overview, build & flash instructions  | YES       |
| `CONTRIBUTING.md`             | Contribution policy and licensing of PRs      | YES       |
| `CHANGELOG.md`                | Version history                               | YES       |
| `MANIFEST.md` (this file)     | Release checklist                             | YES       |
| `platformio.ini`              | Reproducible build configuration              | YES       |
| `src/**`                      | All source code                               | YES       |
| `include/**`                  | All public headers and board configs          | YES       |
| `huge_app.csv`                | Partition table                               | YES       |
| `scripts/post_build_merge.py` | Reproduces the factory-merged .bin            | YES       |

The release tarball must build cleanly from a fresh PlatformIO install with
nothing more than `pio run -e <env>`. Anyone receiving the source should be
able to produce a byte-identical (or functionally equivalent) firmware.

---

## B. Files that MUST be in every binary release (GitHub Releases page)

For every supported board variant, attach to the release:

| Artifact                       | Purpose                                       |
|--------------------------------|-----------------------------------------------|
| `<board>_factory.bin`          | Complete image: bootloader + partition + app  |
| `<board>_firmware.bin`         | App-only, for OTA / Launcher / SD-card boot   |
| `LEGAL_NOTICES.txt`            | Printable compliance document                 |
| `SHA256SUMS.txt`               | SHA-256 hashes of all .bin artifacts          |
| `RELEASE_NOTES.md`             | What changed, known issues, upgrade notes     |

Supported board variants (as of v3.0):
- `cyd-1usb`         (ESP32-2432S028R, ILI9341)
- `cyd-1usb-st7789`  (ESP32-2432S028R, ST7789 variant)
- `cyd-2usb`         (ESP32-2432S028R 2-USB)
- `freenove-s3`      (Freenove ESP32-S3)
- `esp32-s3-devkit`  (Headless ESP32-S3)
- `esp32-s3-mini`    (Lolin/WeAct S3 Mini, RGB LED status)
- `esp32-s3-oled`    (ESP32-S3 + SSD1306)
- `esp32-c3-supermini` (ESP32-C3 headless)
- `esp32-c3-oled`    (ESP32-C3 + SSD1306)
- `esp32-headless`   (Generic ESP32 with GPIO LED status)
- `wireless-paper`   (LILYGO T5 e-ink)
- `wireless-paper-headless`

---

## C. Items that MUST ship inside every retail package (per pre-flashed unit)

GPL-3.0 §6 requires that source-code-distribution information "accompany"
the User Product. The interpretation we apply:

1. **Printed: `LEGAL_NOTICES.txt`**, one copy folded inside the package.
   - Letter or A4 paper, monospace font, ~10 pt.
   - Must include working URL and email for source-code requests.
2. **Quick-start card** (single page, large text, photos):
   - WiFi setup steps
   - Where to find LEGAL_NOTICES if it gets lost
   - QR code linking to the source repo and the user manual
3. **The device itself**, with AmeriMine pre-flashed and verified.

Optional (recommended for high-tier listings):
- USB-C or microUSB cable (depending on board variant).
- microSD card pre-populated with `config.json` template (so the buyer can
  edit on a PC and avoid the on-device keyboard if they prefer).

---

## D. Pre-release verification checklist

For every release tag, run through this checklist BEFORE pushing to the
GitHub Releases page or shipping any unit.

### D.1 Source-tree hygiene

- [ ] All TODOs marked in NOTICES.md / LEGAL_NOTICES.txt / LICENSE have
      been resolved (real URL, real support email, real repo).
- [ ] `WALLET_PREFILL` is **not** active in any production build env.
- [ ] No private wallet addresses, API keys, or personal tokens are
      committed anywhere in the source tree (grep for `bc1`, `1`, `3`,
      `xpub`, `0x[a-f0-9]{40}`, `eyJ`).
- [ ] `CHANGELOG.md` has a section for the new version.
- [ ] All source files include their copyright header.
- [ ] AP password is per-device (derived from MAC), not the legacy fixed
      `"minebitcoin"` literal.

### D.2 Build verification

- [ ] All supported board envs build cleanly with no warnings beyond the
      known-acceptable set:
      `pio run` (build everything)
- [ ] Binary sizes are within partition limits for `huge_app.csv`.
- [ ] `SHA256SUMS.txt` is generated and matches the artifacts on the
      GitHub Releases page.

### D.3 Functional verification (on real hardware)

For each board variant being shipped:

- [ ] Flashes cleanly via `esptool.py write_flash 0x0 <board>_factory.bin`.
- [ ] Boots within 5 seconds; no kernel panic in serial log.
- [ ] Splash screen displays correctly with version number.
- [ ] If unconfigured: enters AP mode and shows AP SSID/password on screen.
- [ ] WiFi config flow completes via captive portal AND via on-device
      touch keyboard.
- [ ] BTC address validation rejects malformed inputs.
- [ ] Connects to default pool within 30 seconds of WiFi association.
- [ ] Hashrate reaches expected range within 60 seconds of pool connection:
        ESP32 (CYD)        : 680-730 KH/s
        ESP32-S3           : 280-400 KH/s
        ESP32-C3           : 150-250 KH/s
- [ ] At least one share submitted and accepted within 5 minutes.
- [ ] Touch screen responds (where applicable).
- [ ] Color test pattern: solid red, green, blue, white across full screen.
- [ ] Temperature stays under 60 C after 30 minutes continuous mining.

### D.4 Stability burn-in (per unit, before shipping)

- [ ] 48-hour continuous run against a real pool.
- [ ] Zero unexpected reboots in the serial log.
- [ ] Share acceptance rate >= 99% across the run.
- [ ] WiFi auto-recovers from a router toggle (test: power-cycle router,
      device must reconnect within 5 minutes and resume mining).
- [ ] Pool auto-recovers from a TCP disconnect (test: block the pool
      hostname at the router for 60 s, then unblock).
- [ ] The "Burn-In" screen on the device records correct totals
      (lifetime uptime, max temp, total shares, crash counter = 0).
- [ ] A `tested.txt` log is generated on the device with serial number,
      burn-in start/end timestamps, peak hashrate, and max temperature.

### D.5 Documentation

- [ ] `README.md` references the correct version.
- [ ] `CHANGELOG.md` entry is written.
- [ ] `RELEASE_NOTES.md` for this release describes what changed and any
      action required by upgraders (e.g., factory reset, config migration).
- [ ] User manual screenshots match the actual on-screen UI.
- [ ] Quick-start card is up to date.

---

## E. After the release tag is pushed

- [ ] GitHub Releases page is published (not draft).
- [ ] Source-code zip is downloadable from the tag.
- [ ] `LEGAL_NOTICES.txt` is downloadable from the release page.
- [ ] OTA update server (when implemented in Phase 5) points at the new
      version.
- [ ] If shipping units against this firmware: print fresh copies of
      `LEGAL_NOTICES.txt` to include in each package.

---

## F. v3.0.0 release blockers — STATUS

- [x] Repo URL set to `https://github.com/ameriuse/amerimine`
      (owner must `git remote add origin` + `git push -u origin main`
      before publishing the first listing — see GITHUB_SETUP.md)
- [x] Support email set to `support@ameriuse.com` (domain must be
      registered + monitored inbox configured before first sale)
- [x] `WALLET_PREFILL` removed (Phase 2 P1)
- [x] Per-device AP password derived from MAC (Phase 2 P1)
- [x] Mining-task watchdog with soft-reboot (Phase 3 P3.1)
- [x] WiFi auto-reconnect with exponential backoff (Phase 3 P3.2)
- [x] Pool failover primary/secondary (Phase 3 P3.3)
- [x] Burn-in verified: 5d 13h continuous on dev unit; 99.66% share
      acceptance (48,902 / 49,070); 703 KH/s stable; 683 G hashes
      computed; 0 unexpected reboots
- [x] ArduinoOTA support (Phase 5)
- [x] About screen with version + license + repo (Phase 6)
- [x] Worker name auto-generates as `amerimine-XXXX` from MAC

---

*Last updated: 2026-05-16*
