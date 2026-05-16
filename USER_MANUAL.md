# AmeriMine — User Manual

Welcome! You've just opened an **AmeriMine** — a small Bitcoin solo-lottery miner
that runs on your home WiFi and tries to find a Bitcoin block all by itself.

This manual walks you through the first 5 minutes of using your device.

---

## What's in the box

- 1 × AmeriMine device (ESP32 with 2.8″ color touch screen)
- 1 × USB-C cable
- 1 × Printed compliance card (GPL-3 source-code information)
- 1 × Quick-Start card (this manual is the long form of that card)
- *(Optional)* 1 × MicroSD card for advanced configuration

If anything is missing, contact **support@ameriuse.com** within 30 days of
your order.

---

## 1. Powering it on

1. Plug the supplied USB-C cable into the device.
2. Plug the other end into any USB power source — a phone charger, a
   computer USB port, or a 5 V wall adapter rated at least 1 A.
3. The screen lights up within 2 seconds. You'll see the AmeriMine logo,
   then a "Welcome to AmeriMine" screen.

> **About power**: this device uses about 0.5 W (less than a tea light).
> Any USB-A 5 V phone charger works. **Do NOT power it from a battery
> pack with an unprotected LiPo cell** — the device has thermal output
> that can damage small batteries.

---

## 2. First-time setup (one minute)

The first screen says **"Welcome to AmeriMine — First-time setup — Three quick steps"**:

1. Pick WiFi network
2. Enter WiFi password
3. Enter BTC wallet

Tap **START SETUP** at the bottom.

### Step 1: Pick your WiFi

The device scans for WiFi networks. Within 3-5 seconds you see a list of
the strongest WiFi networks around you. Each row shows the network name
(SSID) and how strong its signal is (`-50 dBm` is excellent, `-80 dBm`
is weak).

Tap your home WiFi.

> **2.4 GHz only.** AmeriMine connects to 2.4 GHz networks. If your
> router has separate 2.4 GHz and 5 GHz networks with different names,
> pick the 2.4 GHz one. If your router merges them into one SSID, that
> usually works.

### Step 2: Type your WiFi password

A touch keyboard appears with the prompt **"WiFi password"**.

- Tap each letter to type
- Tap **123** to switch to numbers and symbols
- Tap **ABC** to switch back to letters
- Tap **SHOW** if you want to see the password (so you can double-check
  it) — tap **HIDE** to mask it again
- Tap **DONE** when you've finished typing

The device then attempts to connect. You'll see a "Connecting..." spinner
for a few seconds. If your password is wrong, the device shows an error
and gives you a chance to try again.

### Step 3: Type your Bitcoin wallet address

A second keyboard appears, this time for your Bitcoin wallet address.

Open your favorite Bitcoin wallet app on your phone or computer (Bitcoin
Core, Electrum, Sparrow, Phoenix, Wallet of Satoshi, Coinbase, etc.). Copy
your **receive address** — the long string that starts with `1`, `3`, or
`bc1`. Examples:

- `bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh` (Bech32 — most common)
- `3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy` (P2SH)
- `1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa` (Legacy — original format)

Type that address on the keyboard.

> **Important: use YOUR OWN wallet address.** Never use an exchange's
> deposit address — exchanges typically have minimum-deposit thresholds
> that mining shares are well below, and your earnings will be rejected.

The device validates the address as you type. If you mistype, it tells
you why ("Doesn't start with 1, 3, or bc1") and lets you retry.

When the address looks valid, tap **DONE**.

---

## 3. Mining (forever, until you unplug it)

Setup completes with a "Mining will start now" screen, then the main
mining screen appears.

### What the mining screen shows

```
┌──────────────────────────────────────────────┐
│ 28C/83F  12:20  5d 13h  📶-61  280ms   $---  │  top bar
├──────────────────────────────────────────────┤
│ ┌──VALID──┐ ┌──TPLS──┐ ┌──BDIF──┐ ┌──SHRS───┐│  stat tiles
│ │    0    │ │  9984  │ │ 89.12  │ │ 48902/  ││
│ │         │ │        │ │        │ │  49070  ││
│ └─────────┘ └────────┘ └────────┘ └─────────┘│
│  LIVE HASHRATE                       LIVE ●  │
│                                              │
│   [⚒]      703.1                  KH/s       │  hero hashrate
│                                              │
│   ▂▃▅▆▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇▇         │  live sparkline
├──────────────────────────────────────────────┤
│  683.07G  │  1  │  ----  │ 192.168.40.68     │  footer
│   Total   │  W  │  Net   │       v3.0.0       │
│  Hashes   │ rks │  Hash  │                    │
└──────────────────────────────────────────────┘
```

| Element | What it means |
|---|---|
| `28C/83F` | Chip temperature (Celsius / Fahrenheit) |
| `12:20` | Local time (synced from NTP once WiFi is up) |
| `5d 13h` | How long since the device last rebooted |
| `📶 -61` | WiFi signal strength in dBm (closer to 0 = stronger) |
| `280ms` | Pool ping (round-trip to the mining pool) |
| `$---` | Bitcoin price (loads from a public API; shows `$---` if disabled) |
| **VALID** | Solo blocks you've found (your one-in-a-quadrillion lottery wins) |
| **TPLS** | "Templates" — new mining jobs received from the pool |
| **BDIF** | Best difficulty share you've ever submitted (higher = closer to a block) |
| **SHRS** | Shares accepted / total. **48902/49070 = 99.66% acceptance** |
| **Hashrate** | Hashes per second your device is computing |
| **LIVE ●** | Green = pool connected, Red = pool offline |
| **Sparkline** | Last 60 hashrate samples (one every 2 s) |
| **Total Hashes** | Lifetime hashes computed (G = billions, T = trillions) |
| **Workers** | Number of devices mining to your address (1 = just this one) |
| **Net Hash** | Bitcoin network total hashrate (when API is reachable) |
| **IP** | Your local IP — bookmark for OTA updates later |
| **Version** | Firmware version |

---

## 4. The other screens

Single-click the **BOOT** button (closest to the USB-C port) to cycle through screens:

1. **Mining** (main) — what's shown above
2. **Stats** — Bitcoin network stats: price, block height, fees
3. **Clock** — large NTP clock with mining summary at the bottom
4. **Burn-In** — lifetime stats (great for a screenshot before sale, or for diagnostics)
5. **About** — version, build date, serial, license, repo URL

Double-click to rotate the display by 90°. Triple-click to toggle inverted colors.

**Long-press (1.5 s) the BOOT button to factory-reset.** A 3-second
countdown appears so you can release the button and cancel if you didn't mean it.

---

## 5. Troubleshooting

| Symptom | What to do |
|---|---|
| Screen is blank after plugging in | Try a different USB-C cable (some are charge-only, no data). Try a different USB power source. |
| "WiFi password incorrect" | Double-check, case-sensitive. 2.4 GHz only. |
| WiFi connects but no shares submitted after 5 min | Check the BTC wallet you entered. Use the **About** screen to confirm your IP — that means the device is online. |
| Hashrate is 0 | Wait 30-60 s after WiFi connects. The pool needs a job before mining starts. |
| Hashrate well below 700 KH/s | This is normal for the first 60 seconds. If it stays low, factory-reset and re-set-up. |
| Device gets warm | Normal — chip temperature 25-40 °C is expected. Anything < 60 °C is fine. |
| Device reboots on its own occasionally | Normal under unusual network conditions. The on-board watchdog auto-recovers. Check the **Burn-In** screen's "Total Reboots" counter — if it climbs > 5/day, contact support. |
| "WIFI LOST" warning screen | The device is retrying. It will recover on its own once your router is back up. |

---

## 6. Updating your device (OTA)

Once your device is on your WiFi, future firmware versions can be flashed
*wirelessly* — no need to plug it in again.

Releases are posted on the project's GitHub Releases page. Each release
includes upgrade instructions. The short version is:

```bash
pio run -e esp32-2432s028-prod -t upload \
  --upload-port amerimine-XXXX.local
```

…where `XXXX` is the 4-character serial shown on the **About** screen.

---

## 7. Returns, warranty, support

- **30-day return** for defects (per eBay / Facebook Marketplace policy).
- **90-day hardware warranty** on the device.
- **Firmware support is open-ended** — bugs reported via GitHub Issues are
  fixed and pushed as free OTA updates.

For anything else: **support@ameriuse.com**.

---

## 8. About this device & honesty

AmeriMine is sold as an **educational, hobbyist, and collectible** product.
Bitcoin solo mining at this scale is **a lottery, not an investment**. The
realistic odds of finding a block at ~700 KH/s vs the current Bitcoin
network are roughly **1 in 10¹⁵ per block**. Over a year of continuous
operation, your expected earnings are **measured in cents, possibly
zero**.

We sell this device because:

- It teaches how Bitcoin mining actually works at the SHA-256 level
- It contributes (in a tiny way) to network decentralization
- It's a beautiful object that lives on a desk and demonstrates the math
- And, just maybe, the lottery hits — at which point your one device
  earned ~$300,000 at current Bitcoin prices

If you bought this for any other reason, please return it.

---

*AmeriMine v3.0 — Open-source firmware (GPL-3.0). Source code:
github.com/ameriuse/amerimine. Built by Ameriuse.*
