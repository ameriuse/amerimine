# AmeriMine — Third-Party Notices and Attributions

AmeriMine is open-source firmware released under the **GNU General Public
License v3.0** (see [LICENSE](LICENSE)). It is a derivative work that builds
upon prior open-source projects and bundles several third-party libraries.
All upstream copyright holders and their licenses are acknowledged below.

This file satisfies the attribution obligations of the GPL-3.0, MIT, BSD,
FreeBSD, and FTL licenses under which AmeriMine's components are distributed.

For pre-flashed devices sold commercially, a plain-text printable version
of this notice is provided as `LEGAL_NOTICES.txt` and is shipped inside each
package per GPL-3.0 §6 ("accompanying" written notice requirement).

---

## 1. Upstream Project Chain (Source Heritage)

AmeriMine descends from the following projects. Modifications by each
successive author are licensed under their declared license. The most
restrictive license in the chain — **GPL-3.0** (from BitsyMiner) — governs
the combined work.

### HAN Miner
- **Author**: Valerio Vaccaro (© 2022)
- **Source**: https://github.com/valerio-vaccaro/HAN
- **License**: MIT (as acknowledged in the NerdMiner_v2 LICENSE file)
- **Role**: Original concept and early Stratum implementation.

### NerdMiner_v2
- **Author**: Bitmaker (© 2023)
- **Source**: https://github.com/BitMaker-hub/NerdMiner_v2
- **License**: MIT
- **Role**: ESP32 Stratum solo-miner architecture and UI patterns that the
  rest of the chain is built on.

### BitsyMiner
- **Author**: Justin Williams
- **License**: GPL-3.0
- **Role**: Pipelined Xtensa-assembly SHA-256 implementation; midstate
  caching; dual-core mining architecture. AmeriMine's high hashrate on
  ESP32 comes directly from this work.

### SparkMiner
- **Author**: Sneeze / SneezeGUI (© 2024-2026)
- **Source**: https://github.com/SneezeGUI/SparkMiner
- **License**: GPL-3.0
- **Role**: Multi-board support (CYD / ESP32-S3 / ESP32-C3), live stats
  integration, configuration system, persistent NVS stats, current display
  and Stratum stack.

### AmeriMine (this fork)
- **Author**: Ameriuse (© 2026)
- **Source**: https://github.com/ameriuse/amerimine
  <!-- TODO: replace placeholder URL with the real public repository
       before first commercial sale. GPL-3.0 §6 requires a working
       source-code distribution channel. -->
- **License**: GPL-3.0
- **Role**: Premium Glass UI redesign, on-device touch setup flow (ported
  from SmartCAN Pro by the same author, GPL-3.0), JC2432W328 board tuning,
  commercial readiness work.

---

## 2. Third-Party Libraries (Bundled at Compile Time)

All licenses listed below are GPL-3.0 compatible. License texts for each
library are reproduced in the `.pio/libdeps/` tree of each build (or
available at the upstream URLs).

| Library              | Version  | Author / Maintainer                   | License                                                |
|----------------------|----------|---------------------------------------|--------------------------------------------------------|
| ArduinoJson          | 6.21.5   | Benoit Blanchon                       | MIT                                                    |
| WiFiManager          | 2.0.17   | tzapu                                 | MIT                                                    |
| OneButton            | 2.5.0    | Matthias Hertel (www.mathertel.de)    | BSD-3-Clause                                           |
| NTPClient            | 3.2.1    | Fabrice Weinberg / Arduino Libraries  | MIT                                                    |
| TFT_eSPI             | 2.5.43+  | Bodmer (derived from Adafruit_ILI9341)| FreeBSD (BSD-2-Clause) / MIT for Adafruit portions     |
| OpenFontRender       | 1.2      | takkaO (wraps FreeType engine)        | FTL (FreeType License — BSD-style with credit clause)  |
| XPT2046_Touchscreen  | 1.4      | Paul Stoffregen                       | MIT                                                    |
| QRCode               | 0.0.1    | Richard Moore                         | MIT                                                    |
| Arduino-ESP32 core   | platform | Espressif Systems                     | LGPL-2.1+ (with linking exception)                     |
| ESP-IDF              | platform | Espressif Systems                     | Apache-2.0                                             |
| FreeRTOS (via IDF)   | platform | Amazon Web Services                   | MIT                                                    |

---

## 3. FreeType Credit (FTL Requirement)

The FTL license used by OpenFontRender requires explicit credit:

> Portions of this software are copyright © The FreeType Project
> (www.freetype.org). All rights reserved.

This credit is also shown on the firmware's About screen and in the
shipped `LEGAL_NOTICES.txt` printout.

---

## 4. Trademarks

- "Bitcoin" is an open-source software project and public protocol; no
  trademark claim is implied by referencing it.
- "ESP32" and "ESP-IDF" are trademarks of Espressif Systems (Shanghai)
  Co., Ltd.
- "Arduino" is a trademark of Arduino S.A.
- AmeriMine is **not affiliated with or endorsed by** Espressif, Arduino,
  or any mining pool operator referenced in this firmware's default
  configuration or documentation.

---

## 5. How to Obtain Source Code (GPL-3.0 §6)

AmeriMine firmware is distributed under GPL-3.0. The complete corresponding
source code is publicly available at:

**https://github.com/ameriuse/amerimine**
<!-- TODO: replace placeholder URL with the real public repository before
     first commercial sale. -->

Buyers of pre-flashed devices may also request source code by contacting:

**support@amerimine.example**
<!-- TODO: replace placeholder email with a real, monitored address before
     first commercial sale. GPL-3.0 §6 requires that this written offer
     remain valid for at least three years and be deliverable on a
     physical medium customarily used for software interchange. -->

This offer remains valid for at least three (3) years from the date of
device purchase, per GPL-3.0 §6(b).

---

## 6. Anti-Tivoization Notice (GPL-3.0 §6, "User Products")

AmeriMine-flashed devices are sold as "User Products" under GPL-3.0 §6.
The buyer has the unrestricted right to:

1. Inspect the running firmware (UART serial console at 115200 baud).
2. Replace the firmware with their own modified version by USB flashing:
   ```
   esptool.py --chip esp32 --port <PORT> write_flash 0x0 <yourbuild>.bin
   ```
3. Build modified firmware from source using the public repository above.

No firmware signing keys are used; no bootloader lock is engaged on
AmeriMine devices. Buyers may rebuild and reflash without restriction.

---

## 7. Donation Addresses

Donation addresses from upstream projects are preserved in their respective
source files and git history per GPL-3.0 attribution requirements.
AmeriMine does not solicit donations through this firmware.

---

## 8. Disclaimer of Warranty (Commercial Sales)

AmeriMine firmware is provided "AS IS" without warranty of any kind,
express or implied. Sellers of pre-flashed devices are responsible for
their own warranty and return policies, which are separate from this
firmware license.

Bitcoin mining via AmeriMine is a lottery-based educational activity. No
expectation of profit or block discovery is implied or guaranteed.

Buyers should be aware that this device is NOT economically viable for
profitable Bitcoin mining. It is designed for educational, hobbyist, and
collectible purposes.

---

*Last updated: 2026-05-10*
