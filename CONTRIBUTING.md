# Contributing to AmeriMine

Thanks for your interest in AmeriMine! This is a small open-source project
maintained alongside commercial sales of pre-flashed devices. Contributions
of bug fixes, board ports, translations, and documentation improvements are
welcome.

---

## License of contributions

AmeriMine is licensed under **GPL-3.0** (see [LICENSE](LICENSE)). By
submitting a pull request, you agree that:

1. Your contribution is your own original work, **or** is properly
   attributed to its upstream source and license-compatible with GPL-3.0.
2. Your contribution is licensed under **GPL-3.0** to the AmeriMine project
   and its downstream users.
3. You retain copyright to your contribution. You are not assigning
   copyright; you are granting a perpetual GPL-3.0 license.

This is the standard inbound=outbound model used by most GPL projects.
There is no separate Contributor License Agreement (CLA) to sign.

If you cannot accept those terms (for example, because your employer claims
copyright on your code), please open an issue first to discuss.

---

## What to contribute

### High value
- Bug fixes (especially anything that improves stability or share-acceptance
  rate)
- New board support (with `board_config.h` + a `[env:<name>]` block in
  `platformio.ini`)
- Translations of on-screen text or this README
- Better error messages and recovery paths

### Lower value (please discuss in an issue first)
- Large UI redesigns — AmeriMine has shipped a specific look-and-feel that
  we'd like to keep stable; consider a fork instead
- Algorithmic changes to the SHA-256 inner loop (the pipelined assembly
  from BitsyMiner is load-bearing; benchmarks required for any change)
- New mining algorithms (AmeriMine is intentionally Bitcoin-only)

### Out of scope
- Anything that adds a closed-source binary blob
- Anything that adds a hardware DRM / signed-boot dependency (incompatible
  with GPL-3.0 §6 anti-tivoization)
- Anything that defaults to mining to a wallet that isn't the end user's

---

## How to submit a change

1. **Open an issue first** for non-trivial changes so we can agree on the
   approach before you spend time on a PR.
2. Fork the repo and create a topic branch:
   `git checkout -b fix/short-description`
3. Make your change. Keep commits small and focused.
4. Build and test on at least one supported board:
   ```bash
   pio run -e esp32-2432s028
   pio run -e esp32-2432s028 -t upload
   pio device monitor
   ```
5. Run the device for at least 15 minutes against a real pool and confirm:
   - No crashes or watchdog resets in the serial log
   - At least one share submitted (look for `[STRATUM] Share accepted`)
   - Hashrate stable within ±5% of the pre-change baseline
6. Open a pull request describing **what** changed, **why** it changed, and
   **how it was tested** (board, duration, observed hashrate, share count).

---

## Coding style

AmeriMine is C++ with Arduino conventions. Existing code is reasonably
consistent — match what's around the lines you're editing.

A few project-specific rules that aren't obvious:

- **Avoid `Arduino String` in hot paths.** Use fixed-size `char[]` buffers
  with `snprintf`. We've seen heap fragmentation crashes from String use.
- **Don't block the mining task.** Anything in the Stratum / display /
  stats path that takes > 10 ms is suspect. Yield (`vTaskDelay(1)`)
  frequently.
- **Don't add features behind dynamic feature flags.** Use `#ifdef` build
  flags in `platformio.ini` so unused code is compiled out.
- **Don't add NVS keys without a migration path.** A buyer who upgrades
  from v2.x to v3.x should not have to factory-reset.

---

## Reporting bugs

When opening a bug report, please include:

- Board variant (`cyd-1usb`, `cyd-2usb`, `freenove-s3`, etc.)
- Firmware version (shown on splash screen and About screen)
- Hashrate at time of bug
- Last 30-60 lines of serial output (USB, 115200 baud)
- Steps to reproduce

A serial-capture log is worth a thousand words.

---

## Security issues

If you find a vulnerability that affects shipped devices (e.g., remote
code execution, credential leak, ability to redirect a customer's hashes
to a third party), **do not open a public issue**. Email the maintainer
privately at:

  support@amerimine.example
  <!-- TODO: replace placeholder email before first sale -->

A fix will be released as a patch version and an OTA update channel
notification will be issued.

---

## Code of conduct

Be kind, be specific, assume good faith. This project ships to actual
non-technical buyers — treat their bug reports the way you'd want your
parent's bug reports treated.
