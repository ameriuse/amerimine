# GitHub Setup — One-Time Steps to Publish AmeriMine

This guide walks you through publishing the AmeriMine repository to GitHub
**for the first time**. The repository must be public before the first
commercial unit ships, because GPL-3.0 §6 requires that buyers be able
to obtain the source code.

Estimated time: **20 minutes**.

---

## Prerequisites

- [x] A GitHub account
- [x] Git installed on your machine (`git --version` should work)
- [x] You're sitting in the repository working directory (the `src/`
      folder of the project; it already has a `.git/` subfolder)
- [x] You own / have access to the email address `support@ameriuse.com`
      — register a domain or set up a forwarding alias before publishing

---

## Step 1 — Create the public repository on GitHub

1. Open https://github.com/new in a browser.
2. Fill the form:
   - **Owner**: `ameriuse` (must match the URL we baked into LICENSE /
     NOTICES / LEGAL_NOTICES). If you'd rather use a different GitHub
     username, see Step 1b below.
   - **Repository name**: `amerimine`
   - **Description**: `Privacy-first Bitcoin solo-lottery miner firmware for the ESP32 CYD board.`
   - **Public** (NOT private — GPL-3.0 §6 needs it public)
   - Do **NOT** initialise with README / .gitignore / LICENSE. We already
     have those locally.
3. Click **Create repository**.

### Step 1b (optional) — if your GitHub username isn't `ameriuse`

Decide on the final username + repo name combination, then update the
hard-coded URL in three files before the first push:

```bash
cd "e:/Projects/mini miner CYD/src"

# replace https://github.com/ameriuse/amerimine with your real URL
git ls-files | grep -E "\.(md|txt|cpp|h|ini|py)$" | \
  xargs sed -i 's|github.com/ameriuse/amerimine|github.com/YOUR_USER/YOUR_REPO|g'

git add -A
git commit -m "Update repository URL to YOUR_USER/YOUR_REPO"
```

---

## Step 2 — Wire up the remote

The local repository has the upstream SparkMiner repo pinned under the
remote name `upstream` (so you can still pull upstream fixes later). The
`origin` slot is free. From the repo working directory (`src/`):

```bash
git remote add origin https://github.com/ameriuse/amerimine.git
git branch -M main
git push -u origin main
```

If GitHub prompts you for a password, generate a **personal access token**
(GitHub → Settings → Developer settings → Personal access tokens) with
the `repo` scope and use that as the password.

You can verify with `git remote -v` — you should see both `origin`
(ameriuse) and `upstream` (SneezeGUI/SparkMiner).

---

## Step 3 — Push the v3.0.0 release tag

The `v3.0.0` annotated tag has already been created locally. Push it:

```bash
git push origin v3.0.0
```

(If for any reason you need to re-create the tag:
`git tag -d v3.0.0 && git tag -a v3.0.0 -m "AmeriMine v3.0.0 — first commercial-release cut"`)

---

## Step 4 — Create the GitHub Release

1. Go to `https://github.com/ameriuse/amerimine/releases/new`
2. Pick tag `v3.0.0` (the one we just pushed).
3. **Release title**: `AmeriMine v3.0.0 — first commercial release`
4. **Description**: paste the contents of `RELEASE_NOTES.md`.
5. Attach build artifacts:
   - `firmware/v3.0.0/cyd-1usb_factory.bin` → rename to `amerimine-v3.0.0-cyd-1usb_factory.bin`
   - `firmware/v3.0.0/cyd-1usb_firmware.bin` → rename to `amerimine-v3.0.0-cyd-1usb_firmware.bin`
   - `LEGAL_NOTICES.txt` (so OEMs can grab it directly)
6. Generate a SHA256SUMS file alongside the binaries (so customers can
   verify what you shipped them):
   ```bash
   cd firmware/v3.0.0
   sha256sum *.bin > ../../SHA256SUMS-v3.0.0.txt
   cd ../..
   ```
   Attach `SHA256SUMS-v3.0.0.txt` to the release too.
7. Click **Publish release**.

---

## Step 5 — Repository hygiene (one-time)

### Description, topics, social preview

Edit the repository settings:

- **Description** (top of the page): `Privacy-first Bitcoin solo-lottery miner firmware for the ESP32 CYD board. Pre-flashed retail units sold by Ameriuse LLC.`
- **Website**: `https://ameriuse.com` (once you own the domain)
- **Topics**: `bitcoin`, `mining`, `esp32`, `cyd`, `solo-mining`, `arduino`, `platformio`, `stratum`, `gpl-3`
- **Social preview**: upload `images/amerimine_logo.png` so the
  open-graph cards on Twitter / Reddit / etc. show the brand mark.

### Issue templates (optional but recommended)

I haven't added a `.github/` folder yet — you can create one later with
templates for bug reports and feature requests. For v3.0.0 it's fine to
ship without.

---

## Step 6 — Set up support email

GPL-3.0 §6 requires a working source-code request channel that lasts
**at least three years from each device sale**. The address baked into
the firmware and shipping docs is `support@ameriuse.com`.

**Option A** — register the `ameriuse.com` domain and set up an inbox
(Google Workspace, Fastmail, Proton, etc.).

**Option B** — register a different domain and update the email
everywhere:

```bash
cd "e:/Projects/mini miner CYD/src"
git ls-files | grep -E "\.(md|txt|cpp|h|py)$" | \
  xargs sed -i 's|support@ameriuse.com|support@YOUR_DOMAIN|g'
git add -A
git commit -m "Update support email to support@YOUR_DOMAIN"
git push
```

**Option C** — temporary: forward `support@ameriuse.com` to your
personal Gmail with a free email-forwarding service (ImprovMX,
ForwardEmail). Free and quick — fine for the first 10 units, switch to
a proper inbox before scaling.

---

## Step 7 — Print the legal docs

For every retail unit you ship:

1. Print one copy of `LEGAL_NOTICES.txt` on letter or A4 (monospace font,
   ~10 pt). Single-fold and include in the package.
2. Print one copy of `QUICKSTART.md` (use a markdown→PDF tool such as
   pandoc, dillinger.io, or a Word screenshot). Include in the package.

Both files are versioned with the firmware — re-print whenever you cut
a new firmware release.

---

## Verification — did the publish work?

- [ ] `https://github.com/ameriuse/amerimine` opens in an incognito
      window and shows the README.
- [ ] The Releases page shows v3.0.0 with the `.bin` artifacts attached.
- [ ] `git clone https://github.com/ameriuse/amerimine.git` from a fresh
      directory completes and produces a buildable tree.
- [ ] `pio run -e esp32-2432s028-prod` from that fresh clone produces
      a `.bin` whose SHA-256 matches the one on the Releases page.

If all four boxes are checked, you have a GPL-3-compliant source
channel and you can list units for sale.

---

## Going forward

Every time you cut a new firmware release:

1. Bump `AUTO_VERSION` in `platformio.ini` (`v3.0.1`, `v3.1.0`, …).
2. Update `CHANGELOG.md` and write a new `RELEASE_NOTES.md` body.
3. Commit, tag (`git tag -a vX.Y.Z`), push tag (`git push origin vX.Y.Z`).
4. Build with `pio run -e esp32-2432s028-prod`.
5. Hash and attach to a new GitHub Release.
6. Existing buyers can `pio run -e esp32-2432s028-prod -t upload
   --upload-port amerimine-XXXX.local` to update OTA.

---

*That's it. The firmware is GPL-3-compliant and commercially shippable
once Steps 1–6 are done.*
