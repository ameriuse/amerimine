// On-device setup flow: WiFi scan + selection + keyboard for password + keyboard
// for BTC wallet address. Saves credentials to ESP-IDF WiFi NVS (so WiFiManager
// auto-connects on subsequent boots) and populates miner_config_t.
//
// Touch driver and keyboard widget are ports of SmartCAN Pro (Ameriuse, GPL v3)
// brought into AmeriMine with the author's permission.

// Wallet-prefill is intentionally DISABLED. Every shipped unit must require the
// buyer to enter their own BTC address on first boot — see MANIFEST.md Section F
// blockers. Bringing back a default wallet would silently divert customer
// mining rewards to whoever owns the default address, which is both unethical
// and grounds for chargeback/legal action. Don't re-introduce this macro.

#include "on_device_setup.h"

#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <WiFi.h>

#include "display/display.h"
#include "config/nvs_config.h"
#include "setup/keyboard.h"

namespace {

// CYD touch (XPT2046) on dedicated HSPI mapping.
constexpr int PIN_TOUCH_IRQ  = 36;
constexpr int PIN_TOUCH_MOSI = 32;
constexpr int PIN_TOUCH_MISO = 39;
constexpr int PIN_TOUCH_CLK  = 25;
constexpr int PIN_TOUCH_CS   = 33;
constexpr int PIN_SD_CS      = 5;
constexpr int kScreenW = 240;
constexpr int kScreenH = 320;

// Touch calibration constants (tested on this CYD revision).
constexpr int kTouchRawMin    = 300;
constexpr int kTouchRawMax    = 3800;
constexpr uint16_t kTouchZThr = 350;

// Brand colors.
constexpr uint16_t C_BG       = 0x0000;
constexpr uint16_t C_FG       = 0xFFFF;
constexpr uint16_t C_DIM      = 0x8C71;
constexpr uint16_t C_ACCENT   = 0x05A0;   // emerald
constexpr uint16_t C_PANEL    = 0x10A2;
constexpr uint16_t C_HI       = 0x0440;
constexpr uint16_t C_OK       = 0x07E0;
constexpr uint16_t C_ERR      = 0xF800;

constexpr int kMaxNetworks = 12;

SPIClass* g_touchSpi = nullptr;
bool      g_wasPressed = false;

int16_t bestTwoAvg(int16_t a, int16_t b, int16_t c) {
    const int16_t ab = abs(a - b);
    const int16_t ac = abs(a - c);
    const int16_t cb = abs(c - b);
    if (ab <= ac && ab <= cb) return (a + b) >> 1;
    if (ac <= ab && ac <= cb) return (a + c) >> 1;
    return (b + c) >> 1;
}

bool touch_init() {
    pinMode(PIN_TOUCH_CS, OUTPUT);
    digitalWrite(PIN_TOUCH_CS, HIGH);
    pinMode(PIN_TOUCH_IRQ, INPUT);
    g_touchSpi = new SPIClass(HSPI);
    g_touchSpi->begin(PIN_TOUCH_CLK, PIN_TOUCH_MISO, PIN_TOUCH_MOSI, -1);
    return true;
}

// Returns true on press→release transition (a tap), with x/y in screen coords.
bool readTap(int& outX, int& outY) {
    if (!g_touchSpi) return false;

    digitalWrite(PIN_SD_CS, HIGH);  // defensive — SD shares VSPI with TFT writes

    g_touchSpi->beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
    digitalWrite(PIN_TOUCH_CS, LOW);
    g_touchSpi->transfer(0xB1);
    const int z1 = g_touchSpi->transfer16(0xC1) >> 3;
    const int z2 = g_touchSpi->transfer16(0x91) >> 3;
    const int z  = z1 + 4095 - z2;
    int rawX = 0, rawY = 0;
    int panelX = 0, panelY = 0;
    const bool pressed = (z >= kTouchZThr);
    if (pressed) {
        (void)g_touchSpi->transfer16(0x91);
        const int16_t x0 = g_touchSpi->transfer16(0xD1) >> 3;
        const int16_t y0 = g_touchSpi->transfer16(0x91) >> 3;
        const int16_t x1 = g_touchSpi->transfer16(0xD1) >> 3;
        const int16_t y1 = g_touchSpi->transfer16(0x91) >> 3;
        const int16_t x2 = g_touchSpi->transfer16(0xD0) >> 3;
        const int16_t y2 = g_touchSpi->transfer16(0) >> 3;
        panelX = bestTwoAvg(x0, x1, x2);
        panelY = bestTwoAvg(y0, y1, y2);
        rawX = 4095 - panelY;  // matches XPT2046_Touchscreen::setRotation(0)
        rawY = panelX;
    } else {
        g_touchSpi->transfer16(0xD0);
        g_touchSpi->transfer16(0);
    }
    digitalWrite(PIN_TOUCH_CS, HIGH);
    g_touchSpi->endTransaction();

    if (pressed && !g_wasPressed) {
        g_wasPressed = true;
        const int sx = map(rawX, kTouchRawMin, kTouchRawMax, 0, kScreenW - 1);
        const int sy = map(rawY, kTouchRawMin, kTouchRawMax, 0, kScreenH - 1);
        outX = constrain(sx, 0, kScreenW - 1);
        outY = constrain(sy, 0, kScreenH - 1);
        Serial.printf("[SETUP] tap at (%d,%d)\n", outX, outY);
        return true;
    }
    if (!pressed && g_wasPressed) {
        g_wasPressed = false;
    }
    return false;
}

// ============================================================
// UI primitives
// ============================================================

void drawHeader(TFT_eSPI* tft, const char* title) {
    tft->fillRect(0, 0, kScreenW, 28, C_PANEL);
    tft->drawFastHLine(0, 27, kScreenW, C_ACCENT);
    tft->setTextDatum(MC_DATUM);
    tft->setTextColor(C_ACCENT, C_PANEL);
    tft->drawString(title, kScreenW / 2, 14, 2);
}

void drawCenteredText(TFT_eSPI* tft, const char* text, int y, uint16_t color, uint8_t font = 2) {
    tft->setTextDatum(MC_DATUM);
    tft->setTextColor(color, C_BG);
    tft->drawString(text, kScreenW / 2, y, font);
}

void drawButton(TFT_eSPI* tft, int x, int y, int w, int h, const char* label, uint16_t bg) {
    tft->fillRoundRect(x, y, w, h, 6, bg);
    tft->drawRoundRect(x, y, w, h, 6, C_FG);
    tft->setTextDatum(MC_DATUM);
    tft->setTextColor(C_FG, bg);
    tft->drawString(label, x + w/2, y + h/2, 2);
}

bool inRect(int x, int y, int rx, int ry, int rw, int rh) {
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

const char* encrToStr(wifi_auth_mode_t mode) {
    switch (mode) {
        case WIFI_AUTH_OPEN:            return "OPEN";
        case WIFI_AUTH_WEP:             return "WEP";
        case WIFI_AUTH_WPA_PSK:         return "WPA";
        case WIFI_AUTH_WPA2_PSK:        return "WPA2";
        case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA*";
        case WIFI_AUTH_WPA2_ENTERPRISE: return "ENT";
        case WIFI_AUTH_WPA3_PSK:        return "WPA3";
        case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA*";
        default:                        return "?";
    }
}

// ============================================================
// WiFi scan screen
// ============================================================

struct ScanResult {
    char ssid[33];
    int8_t rssi;
    wifi_auth_mode_t auth;
};

int wifiScan(ScanResult* out, int maxN) {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect(true);
    delay(100);
    int n = WiFi.scanNetworks(false, true);  // sync, show hidden
    if (n < 0) n = 0;
    if (n > maxN) n = maxN;
    for (int i = 0; i < n; i++) {
        strncpy(out[i].ssid, WiFi.SSID(i).c_str(), sizeof(out[i].ssid) - 1);
        out[i].ssid[sizeof(out[i].ssid) - 1] = 0;
        out[i].rssi = WiFi.RSSI(i);
        out[i].auth = WiFi.encryptionType(i);
    }
    WiFi.scanDelete();
    return n;
}

void renderScanScreen(TFT_eSPI* tft, const ScanResult* nets, int n, bool scanning) {
    tft->fillScreen(C_BG);
    drawHeader(tft, "WiFi Setup");

    if (scanning) {
        drawCenteredText(tft, "Scanning networks...", 60, C_ACCENT, 4);
        drawCenteredText(tft, "Hold still, please", 100, C_DIM, 2);
        return;
    }

    if (n == 0) {
        drawCenteredText(tft, "No networks found", 80, C_ERR, 4);
        drawCenteredText(tft, "Tap to retry", 130, C_DIM, 2);
        drawButton(tft, 60, 250, 120, 50, "RESCAN", C_ACCENT);
        return;
    }

    tft->setTextDatum(ML_DATUM);
    tft->setTextColor(C_DIM, C_BG);
    tft->drawString("Tap a network to connect:", 8, 38, 1);

    const int itemY0 = 50;
    const int itemH  = 28;
    const int maxShow = (kScreenH - itemY0 - 60) / itemH;  // leave room for RESCAN
    const int show = (n < maxShow) ? n : maxShow;

    for (int i = 0; i < show; i++) {
        const int y = itemY0 + i * itemH;
        const ScanResult& net = nets[i];

        // Item bg
        tft->fillRoundRect(4, y, kScreenW - 8, itemH - 2, 3, C_PANEL);
        tft->drawRoundRect(4, y, kScreenW - 8, itemH - 2, 3, C_HI);

        // SSID
        char ssidShort[20];
        if (strlen(net.ssid) > 18) {
            snprintf(ssidShort, sizeof(ssidShort), "%.16s..", net.ssid);
        } else {
            snprintf(ssidShort, sizeof(ssidShort), "%s", net.ssid);
        }
        tft->setTextDatum(ML_DATUM);
        tft->setTextColor(C_FG, C_PANEL);
        tft->drawString(ssidShort, 10, y + itemH/2 - 1, 2);

        // RSSI bar (right side)
        int rssiBars = 0;
        if (net.rssi >= -55) rssiBars = 4;
        else if (net.rssi >= -65) rssiBars = 3;
        else if (net.rssi >= -75) rssiBars = 2;
        else if (net.rssi >= -85) rssiBars = 1;
        const int barX = kScreenW - 50;
        for (int b = 0; b < 4; b++) {
            const int bh = 4 + b * 4;
            const uint16_t col = (b < rssiBars) ? C_ACCENT : 0x2104;
            tft->fillRect(barX + b * 5, y + itemH - 6 - bh, 4, bh, col);
        }

        // Auth label
        tft->setTextDatum(MR_DATUM);
        tft->setTextColor(C_DIM, C_PANEL);
        tft->drawString(encrToStr(net.auth), barX - 4, y + itemH/2 - 1, 1);
    }

    // Rescan button
    drawButton(tft, 60, kScreenH - 56, 120, 44, "RESCAN", C_HI);
}

// Returns -1 = rescan, -2 = cancel/none, else network index
int waitForNetworkSelection(TFT_eSPI* tft, const ScanResult* nets, int n) {
    const int itemY0 = 50;
    const int itemH  = 28;
    const int maxShow = (kScreenH - itemY0 - 60) / itemH;
    const int show = (n < maxShow) ? n : maxShow;

    while (true) {
        int x, y;
        if (!readTap(x, y)) {
            delay(20);
            continue;
        }
        // RESCAN button
        if (n == 0 || (y >= kScreenH - 56 && y < kScreenH - 56 + 44 && x >= 60 && x < 180)) {
            return -1;
        }
        // Tap on a network row
        for (int i = 0; i < show; i++) {
            const int ry = itemY0 + i * itemH;
            if (y >= ry && y < ry + itemH - 2) {
                return i;
            }
        }
    }
}

// ============================================================
// Connecting screen
// ============================================================

bool tryWifiConnect(TFT_eSPI* tft, const char* ssid, const char* password, uint32_t timeoutMs = 20000) {
    tft->fillScreen(C_BG);
    drawHeader(tft, "Connecting...");
    drawCenteredText(tft, ssid, 70, C_ACCENT, 4);
    drawCenteredText(tft, "Please wait", 110, C_DIM, 2);

    WiFi.persistent(true);
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, password);

    const uint32_t start = millis();
    int spinX = kScreenW / 2;
    int spinY = 180;
    int dots = 0;
    while (millis() - start < timeoutMs) {
        if (WiFi.status() == WL_CONNECTED) break;
        // Animated dots
        char dotStr[8] = "";
        for (int i = 0; i < dots; i++) strncat(dotStr, ".", sizeof(dotStr) - 1);
        tft->fillRect(spinX - 30, spinY - 8, 60, 24, C_BG);
        tft->setTextDatum(MC_DATUM);
        tft->setTextColor(C_ACCENT, C_BG);
        tft->drawString(dotStr, spinX, spinY, 4);
        dots = (dots + 1) % 5;
        delay(400);
    }

    if (WiFi.status() == WL_CONNECTED) {
        tft->fillScreen(C_BG);
        drawHeader(tft, "Connected!");
        drawCenteredText(tft, "WiFi OK", 80, C_OK, 4);
        drawCenteredText(tft, WiFi.localIP().toString().c_str(), 130, C_DIM, 2);
        delay(1500);
        return true;
    } else {
        tft->fillScreen(C_BG);
        drawHeader(tft, "Connection Failed");
        drawCenteredText(tft, "Check password", 80, C_ERR, 4);
        drawCenteredText(tft, "or try another network", 120, C_DIM, 2);
        delay(2500);
        WiFi.disconnect(true);
        return false;
    }
}

// ============================================================
// Wallet validation
// ============================================================

bool isValidBtcAddress(const char* addr) {
    if (!addr || !addr[0]) return false;
    const size_t len = strlen(addr);
    if (len < 26 || len > 62) return false;
    if (addr[0] == '1' || addr[0] == '3') {
        // Legacy / P2SH: base58, 26-35 chars
        return len >= 26 && len <= 35;
    }
    if (len >= 4 && addr[0] == 'b' && addr[1] == 'c' && addr[2] == '1' &&
        (addr[3] == 'q' || addr[3] == 'p')) {
        // Bech32 segwit, 42-62 chars, lowercase
        for (size_t i = 0; i < len; i++) {
            const char c = addr[i];
            if (c >= 'A' && c <= 'Z') return false;  // bech32 is lowercase
        }
        return len >= 42 && len <= 62;
    }
    return false;
}

void renderWalletErrorScreen(TFT_eSPI* tft, const char* attempted) {
    tft->fillScreen(C_BG);
    drawHeader(tft, "Invalid BTC Address");

    drawCenteredText(tft, "Bitcoin addresses start with:", 50, C_DIM, 2);

    tft->setTextDatum(MC_DATUM);
    tft->setTextColor(C_OK, C_BG);
    tft->drawString("1...   3...   bc1...", kScreenW/2, 80, 4);

    drawCenteredText(tft, "Your input:", 120, C_DIM, 2);
    char show[20];
    if (attempted && strlen(attempted) > 16) {
        snprintf(show, sizeof(show), "%.14s..", attempted);
    } else {
        snprintf(show, sizeof(show), "%s", attempted ? attempted : "(empty)");
    }
    tft->setTextColor(C_ERR, C_BG);
    tft->drawString(show, kScreenW/2, 145, 2);

    drawCenteredText(tft, "Common mistake: copying", 180, C_DIM, 2);
    drawCenteredText(tft, "Solana / DOGE / LTC by accident", 195, C_DIM, 2);
    drawCenteredText(tft, "in Coinbase. Pick BITCOIN", 210, C_DIM, 2);
    drawCenteredText(tft, "in the Receive screen.", 225, C_DIM, 2);

    drawButton(tft, 60, 260, 120, 50, "TRY AGAIN", C_ACCENT);

    while (true) {
        int x, y;
        if (readTap(x, y) && y >= 260 && y <= 310) return;
        delay(20);
    }
}

// ============================================================
// Welcome screen + main entry
// ============================================================

// Welcome screen now offers TWO setup paths so the buyer can pick whichever
// suits them: type everything on the device's touch keyboard, or scan a QR
// from their phone and finish on a phone browser via the captive portal.
//
// Returns true  -> user chose the on-device touch keyboard; renderWifiFlow /
//                  renderWalletFlow run next.
// Returns false -> user chose the phone/QR path; on_device_setup_run() exits
//                  immediately, main.cpp falls through to wifi_manager_start()
//                  which puts the device into AP mode and the existing
//                  display_show_ap_config() draws the WiFi-credentials QR.
bool renderWelcome(TFT_eSPI* tft) {
    tft->fillScreen(C_BG);
    drawHeader(tft, "Welcome to AmeriMine");

    // Brand mark — bitmap-rendered via the public display API.
    display_draw_amerimine_logo(tft, kScreenW / 2, 90, 80);

    // Prompt
    drawCenteredText(tft, "Pick a setup method", 158, C_FG,  2);

    // Two large tap targets. Generous hit zones (40 px tall each, full width
    // minus margins) so neither button is hard to press.
    constexpr int kBtnX  = 18;
    constexpr int kBtnW  = 204;   // 240 - 2*18
    constexpr int kBtnH  = 44;
    constexpr int kBtn1Y = 182;
    constexpr int kBtn2Y = 254;

    drawButton(tft, kBtnX, kBtn1Y, kBtnW, kBtnH, "TOUCH KEYBOARD", C_ACCENT);
    drawCenteredText(tft, "type on the device screen", kBtn1Y + kBtnH + 8,
                     C_DIM, 1);

    drawButton(tft, kBtnX, kBtn2Y, kBtnW, kBtnH, "PHONE / SCAN QR", C_HI);
    drawCenteredText(tft, "scan with phone camera", kBtn2Y + kBtnH + 8,
                     C_DIM, 1);

    while (true) {
        int x, y;
        if (readTap(x, y)) {
            if (y >= kBtn1Y && y <= kBtn1Y + kBtnH) return true;   // touch
            if (y >= kBtn2Y && y <= kBtn2Y + kBtnH) return false;  // phone
        }
        delay(20);
    }
}

// ============================================================
// Reusable flow helpers (used by both first-time setup AND settings menu)
// ============================================================

// runWifiFlow: scan → SSID select → password keyboard → connect.
// Returns true on success (WiFi connected and creds in outSsid/outPass).
// Returns false if user cancelled at the keyboard.
static bool runWifiFlow(TFT_eSPI* tft, Keyboard& kb,
                        char* outSsid, size_t ssidSize,
                        char* outPass, size_t passSize) {
    static ScanResult nets[kMaxNetworks];
    while (true) {
        renderScanScreen(tft, nets, 0, true);
        const int n = wifiScan(nets, kMaxNetworks);
        Serial.printf("[SETUP] Scan found %d networks\n", n);
        renderScanScreen(tft, nets, n, false);

        const int sel = waitForNetworkSelection(tft, nets, n);
        if (sel == -1) continue;  // rescan
        if (sel < 0)   continue;

        char chosenSsid[33] = {0};
        char chosenPass[65] = {0};
        strncpy(chosenSsid, nets[sel].ssid, sizeof(chosenSsid) - 1);

        if (nets[sel].auth == WIFI_AUTH_OPEN) {
            chosenPass[0] = 0;
        } else {
            char title[40];
            snprintf(title, sizeof(title), "Pass: %.20s", chosenSsid);
            kb.open(title, "", 64, /*passwordMode=*/true);
            kb.render();
            while (kb.isOpen()) {
                int x, y;
                if (readTap(x, y)) {
                    kb.feedTap(x, y);
                    kb.render();
                }
                delay(15);
            }
            if (kb.state() != Keyboard::Result::Confirmed) {
                continue;  // back to scan
            }
            strncpy(chosenPass, kb.getBuffer(), sizeof(chosenPass) - 1);
        }

        if (tryWifiConnect(tft, chosenSsid, chosenPass)) {
            strncpy(outSsid, chosenSsid, ssidSize - 1);
            outSsid[ssidSize - 1] = 0;
            strncpy(outPass, chosenPass, passSize - 1);
            outPass[passSize - 1] = 0;
            return true;
        }
        // failed connect → loop back to scan
    }
}

// runWalletFlow: keyboard with optional prefill → BTC validation.
// Returns true with wallet in outWallet on success.
// `prefill` may be NULL or empty.
static bool runWalletFlow(TFT_eSPI* tft, Keyboard& kb,
                          char* outWallet, size_t walletSize,
                          const char* prefill) {
    char wallet[96] = {0};
    if (prefill && prefill[0]) {
        strncpy(wallet, prefill, sizeof(wallet) - 1);
    }
    while (true) {
        kb.open("BTC Wallet (confirm/edit)", wallet, 90, /*passwordMode=*/false);
        kb.render();
        while (kb.isOpen()) {
            int x, y;
            if (readTap(x, y)) {
                kb.feedTap(x, y);
                kb.render();
            }
            delay(15);
        }
        if (kb.state() != Keyboard::Result::Confirmed) {
            continue;  // user must confirm something
        }
        const char* entered = kb.getBuffer();
        if (!isValidBtcAddress(entered)) {
            renderWalletErrorScreen(tft, entered);
            strncpy(wallet, entered, sizeof(wallet) - 1);
            continue;
        }
        strncpy(outWallet, entered, walletSize - 1);
        outWallet[walletSize - 1] = 0;
        Serial.printf("[SETUP] Wallet validated: %.6s...%.6s\n",
                      outWallet, outWallet + strlen(outWallet) - 6);
        return true;
    }
}

// Initialize TFT for portrait setup UI + touch driver. Idempotent.
static TFT_eSPI* prepareUi() {
    TFT_eSPI* tft = display_get_tft();
    if (!tft) return nullptr;
    tft->setRotation(0);
    if (!g_touchSpi) touch_init();
    return tft;
}

}  // namespace

bool on_device_setup_run(miner_config_t* config) {
    if (!config) return false;
    Serial.println("[SETUP] Starting on-device setup");

    TFT_eSPI* tft = prepareUi();
    if (!tft) { Serial.println("[SETUP] No TFT, abort"); return false; }

    Keyboard kb;
    kb.begin(*tft);

    // renderWelcome returns false if the user chose the phone/QR path —
    // in that case bail out without populating NVS and let main.cpp fall
    // through to wifi_manager_start(), which puts the device in AP mode
    // and draws the WiFi-credentials QR via display_show_ap_config().
    if (!renderWelcome(tft)) {
        Serial.println("[SETUP] User picked PHONE/QR path — deferring to AP mode");
        return false;
    }
    Serial.println("[SETUP] User picked TOUCH KEYBOARD path");

    char chosenSsid[33] = {0};
    char chosenPass[65] = {0};
    if (!runWifiFlow(tft, kb, chosenSsid, sizeof(chosenSsid),
                     chosenPass, sizeof(chosenPass))) {
        return false;
    }

    // No wallet prefill. Buyer MUST enter their own BTC address. runWalletFlow
    // loops on the keyboard until isValidBtcAddress() returns true, so we
    // cannot exit setup with an unconfigured / blank / invalid wallet.
    char wallet[96] = {0};
    if (!runWalletFlow(tft, kb, wallet, sizeof(wallet), nullptr)) {
        return false;
    }

    // Save full config
    strncpy(config->ssid,         chosenSsid, MAX_SSID_LENGTH);     config->ssid[MAX_SSID_LENGTH] = 0;
    strncpy(config->wifiPassword, chosenPass, MAX_PASSWORD_LEN);    config->wifiPassword[MAX_PASSWORD_LEN] = 0;
    strncpy(config->wallet,       wallet,     MAX_WALLET_LEN);      config->wallet[MAX_WALLET_LEN] = 0;
    if (config->poolUrl[0] == 0)      strncpy(config->poolUrl, DEFAULT_POOL_URL, MAX_POOL_URL_LEN);
    if (config->poolPort == 0)        config->poolPort = DEFAULT_POOL_PORT;
    if (config->poolPassword[0] == 0) strncpy(config->poolPassword, DEFAULT_POOL_PASS, MAX_PASSWORD_LEN);
    if (config->workerName[0] == 0)   snprintf(config->workerName, sizeof(config->workerName), "%s", "amerimine");
    nvs_config_save(config);

    // Confirmation
    tft->fillScreen(C_BG);
    drawHeader(tft, "All Set!");
    drawCenteredText(tft, "Setup complete", 60, C_OK, 4);
    drawCenteredText(tft, "Mining will start now", 110, C_DIM, 2);
    drawCenteredText(tft, "Block reward will go to:", 150, C_DIM, 2);
    char walletShort[32];
    snprintf(walletShort, sizeof(walletShort), "%.10s...%.6s", wallet, wallet + strlen(wallet) - 6);
    drawCenteredText(tft, walletShort, 175, C_ACCENT, 2);
    delay(3000);

    Serial.println("[SETUP] Configuration saved, returning to mining");
    return true;
}

// ============================================================
// Settings menu APIs (re-edit just WiFi or just Wallet)
// ============================================================

bool on_device_setup_wifi_only(miner_config_t* config) {
    if (!config) return false;
    Serial.println("[SETUP] WiFi-only edit");
    TFT_eSPI* tft = prepareUi();
    if (!tft) return false;

    Keyboard kb;
    kb.begin(*tft);

    char chosenSsid[33] = {0}, chosenPass[65] = {0};
    if (!runWifiFlow(tft, kb, chosenSsid, sizeof(chosenSsid),
                     chosenPass, sizeof(chosenPass))) return false;

    strncpy(config->ssid, chosenSsid, MAX_SSID_LENGTH); config->ssid[MAX_SSID_LENGTH] = 0;
    strncpy(config->wifiPassword, chosenPass, MAX_PASSWORD_LEN); config->wifiPassword[MAX_PASSWORD_LEN] = 0;
    nvs_config_save(config);

    tft->fillScreen(C_BG);
    drawHeader(tft, "WiFi Updated");
    drawCenteredText(tft, "New network saved", 80, C_OK, 4);
    delay(1500);
    return true;
}

bool on_device_setup_wallet_only(miner_config_t* config) {
    if (!config) return false;
    Serial.println("[SETUP] Wallet-only edit (starts with empty field)");
    TFT_eSPI* tft = prepareUi();
    if (!tft) return false;

    Keyboard kb;
    kb.begin(*tft);

    // Wallet field always starts empty when entering from Settings — user
    // wants a clean slate to paste a fresh address (typo-fixing the previous
    // address is rare; usually they're switching to a new wallet entirely).
    char wallet[96] = {0};
    if (!runWalletFlow(tft, kb, wallet, sizeof(wallet), nullptr)) return false;

    strncpy(config->wallet, wallet, MAX_WALLET_LEN); config->wallet[MAX_WALLET_LEN] = 0;
    nvs_config_save(config);

    tft->fillScreen(C_BG);
    drawHeader(tft, "Wallet Updated");
    drawCenteredText(tft, "New address saved", 80, C_OK, 4);
    delay(1500);
    return true;
}

// ============================================================
// Brightness picker — 4 presets (25 / 50 / 75 / 100)
// ============================================================
namespace {
bool runBrightnessSelect(TFT_eSPI* tft, miner_config_t* config) {
    const uint8_t presets[4] = {25, 50, 75, 100};
    bool needsRender = true;
    bool changed = false;
    while (true) {
        if (needsRender) {
            tft->fillScreen(C_BG);
            drawHeader(tft, "Brightness");
            tft->setTextDatum(MC_DATUM);
            tft->setTextColor(C_DIM, C_BG);
            tft->drawString("Tap a brightness level:", kScreenW/2, 50, 2);

            // 2x2 grid centered, button 100x60
            const int btnW = 100, btnH = 60, gap = 16;
            const int totalW = btnW * 2 + gap;
            const int startX = (kScreenW - totalW) / 2;
            for (int i = 0; i < 4; i++) {
                int row = i / 2, col = i % 2;
                int bx = startX + col * (btnW + gap);
                int by = 86 + row * (btnH + gap);
                char lbl[8];
                snprintf(lbl, sizeof(lbl), "%d%%", presets[i]);
                uint16_t bg = (config->brightness == presets[i]) ? C_ACCENT : 0x2104;
                drawButton(tft, bx, by, btnW, btnH, lbl, bg);
            }
            drawButton(tft, 60, 250, 120, 50, "Done", C_HI);
            needsRender = false;
        }

        int x, y;
        if (!readTap(x, y)) { delay(20); continue; }

        const int btnW = 100, btnH = 60, gap = 16;
        const int totalW = btnW * 2 + gap;
        const int startX = (kScreenW - totalW) / 2;
        for (int i = 0; i < 4; i++) {
            int row = i / 2, col = i % 2;
            int bx = startX + col * (btnW + gap);
            int by = 86 + row * (btnH + gap);
            if (x >= bx && x < bx + btnW && y >= by && y < by + btnH) {
                config->brightness = presets[i];
                display_set_brightness(presets[i]);
                nvs_config_save(config);
                Serial.printf("[SETTINGS] Brightness set to %d%%\n", presets[i]);
                changed = true;
                needsRender = true;
                break;
            }
        }
        if (y >= 250 && y < 300 && x >= 60 && x < 180) {
            return changed;
        }
    }
}

// ============================================================
// Timezone picker — UTC offset in hours (-12..+14)
// ============================================================
extern "C" void configTime(long, int, const char*, const char*);

bool runTimezoneSelect(TFT_eSPI* tft, miner_config_t* config) {
    bool needsRender = true;
    bool changed = false;
    while (true) {
        if (needsRender) {
            tft->fillScreen(C_BG);
            drawHeader(tft, "Time Zone");

            tft->setTextDatum(MC_DATUM);
            tft->setTextColor(C_DIM, C_BG);
            tft->drawString("Adjust UTC offset (hours):", kScreenW/2, 56, 2);

            char info[16];
            snprintf(info, sizeof(info), "UTC%+d", config->timezoneOffset);
            tft->setTextColor(C_ACCENT, C_BG);
            tft->drawString(info, kScreenW/2, 110, 7);

            // Show local-time preview using the CANDIDATE offset (live update
            // before user hits Save). Compute manually instead of relying on
            // configTime() — that way preview reflects the +/- buttons immediately.
            char preview[28] = "";
            time_t utcNow = time(nullptr);
            if (utcNow > 1700000000) {
                time_t candidate = utcNow + (time_t)config->timezoneOffset * 3600;
                struct tm tmInfo;
                gmtime_r(&candidate, &tmInfo);  // gmtime: don't apply system TZ
                snprintf(preview, sizeof(preview), "Now: %02d:%02d local",
                         tmInfo.tm_hour, tmInfo.tm_min);
            } else {
                snprintf(preview, sizeof(preview), "(time syncing...)");
            }
            tft->setTextColor(C_DIM, C_BG);
            tft->drawString(preview, kScreenW/2, 160, 2);

            // -1 / +1 buttons
            drawButton(tft, 30,  200, 70, 60, "  -  ", C_HI);
            drawButton(tft, 140, 200, 70, 60, "  +  ", C_HI);

            // Save & exit
            drawButton(tft, 60, 270, 120, 40, "Save", C_ACCENT);

            needsRender = false;
        }

        int x, y;
        if (!readTap(x, y)) { delay(20); continue; }

        if (y >= 200 && y < 260) {
            if (x >= 30 && x < 100 && config->timezoneOffset > -12) {
                config->timezoneOffset--;
                changed = true;
                needsRender = true;
            } else if (x >= 140 && x < 210 && config->timezoneOffset < 14) {
                config->timezoneOffset++;
                changed = true;
                needsRender = true;
            }
        } else if (y >= 270 && y < 310) {
            // Save and re-arm NTP with new offset
            if (changed) {
                nvs_config_save(config);
                long off = (long)config->timezoneOffset * 3600L;
                configTime(off, 0, "pool.ntp.org", "time.nist.gov");
                Serial.printf("[SETTINGS] Time zone set to UTC%+d\n",
                              config->timezoneOffset);
            }
            return changed;
        }
    }
}
}  // namespace

// ============================================================
// Settings menu — opened by long-press from the mining screen
// ============================================================

bool settings_menu_open(miner_config_t* config) {
    if (!config) return false;
    Serial.println("[SETTINGS] Menu opened");

    TFT_eSPI* tft = prepareUi();
    if (!tft) return false;

    bool changed = false;
    while (true) {
        // Render menu — 6 buttons in 2 columns + status info
        tft->fillScreen(C_BG);
        drawHeader(tft, "Settings");

        tft->setTextDatum(MC_DATUM);
        tft->setTextColor(C_DIM, C_BG);
        char info[40];
        if (config->ssid[0]) snprintf(info, sizeof(info), "WiFi: %.20s", config->ssid);
        else                 snprintf(info, sizeof(info), "WiFi: (not set)");
        tft->drawString(info, kScreenW/2, 42, 1);

        char walletShort[40];
        size_t wlen = strlen(config->wallet);
        if (wlen >= 12) {
            snprintf(walletShort, sizeof(walletShort),
                     "Wallet: %.6s...%.6s", config->wallet, config->wallet + wlen - 6);
        } else {
            snprintf(walletShort, sizeof(walletShort), "Wallet: %s",
                     config->wallet[0] ? config->wallet : "(not set)");
        }
        tft->drawString(walletShort, kScreenW/2, 56, 1);

        // 2-column button layout (110w x 50h, gap 8 between, top y=78)
        const int bW = 110, bH = 50, gap = 8;
        const int colL = 8, colR = colL + bW + gap;
        const int rowY[3] = {78, 78 + bH + gap, 78 + 2*(bH + gap)};

        drawButton(tft, colL, rowY[0], bW, bH, "Change WiFi",   C_ACCENT);
        drawButton(tft, colR, rowY[0], bW, bH, "Change Wallet", C_ACCENT);
        drawButton(tft, colL, rowY[1], bW, bH, "Brightness",    C_HI);
        drawButton(tft, colR, rowY[1], bW, bH, "Time Zone",     C_HI);
        drawButton(tft, colL, rowY[2], bW, bH, "Reboot",        0x4208);
        drawButton(tft, colR, rowY[2], bW, bH, "Back",          0x2104);

        // Hint at bottom
        tft->setTextDatum(MC_DATUM);
        tft->setTextColor(C_DIM, C_BG);
        tft->drawString("Long-press screen anytime", kScreenW/2, 252, 1);
        tft->drawString("to reopen this menu", kScreenW/2, 266, 1);

        // Wait for tap, route to action
        bool acted = false;
        while (!acted) {
            int x, y;
            if (!readTap(x, y)) { delay(20); continue; }

            // Helper to detect a hit on row r, column c (0=L, 1=R)
            auto hit = [&](int row, int col) {
                int bx = (col == 0) ? colL : colR;
                int by = rowY[row];
                return (x >= bx && x < bx + bW && y >= by && y < by + bH);
            };

            if (hit(0, 0)) {                                  // Change WiFi
                if (on_device_setup_wifi_only(config)) changed = true;
                acted = true;
            } else if (hit(0, 1)) {                            // Change Wallet
                if (on_device_setup_wallet_only(config)) changed = true;
                acted = true;
            } else if (hit(1, 0)) {                            // Brightness
                if (runBrightnessSelect(tft, config)) changed = true;
                acted = true;
            } else if (hit(1, 1)) {                            // Time Zone
                if (runTimezoneSelect(tft, config)) changed = true;
                acted = true;
            } else if (hit(2, 0)) {                            // Reboot
                Serial.println("[SETTINGS] User chose Reboot");
                tft->fillScreen(C_BG);
                drawCenteredText(tft, "Rebooting...", kScreenH/2, C_OK, 4);
                delay(800);
                ESP.restart();
                return true;
            } else if (hit(2, 1)) {                            // Back
                Serial.println("[SETTINGS] Back to mining");
                return changed;
            }
        }
    }
}

// ============================================================
// Long-press detection (call from main loop, ~10ms cadence)
// Returns true exactly once per long-press completion.
// ============================================================
bool on_device_long_press_check() {
    static bool inited = false;
    static uint32_t pressStartMs = 0;
    static bool wasPressed = false;
    static bool firedThisPress = false;

    if (!inited) {
        if (!touch_init()) return false;
        inited = true;
    }
    if (!g_touchSpi) return false;

    // Light pressure check (no coord mapping — works in any rotation)
    digitalWrite(PIN_SD_CS, HIGH);
    g_touchSpi->beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
    digitalWrite(PIN_TOUCH_CS, LOW);
    g_touchSpi->transfer(0xB1);
    const int z1 = g_touchSpi->transfer16(0xC1) >> 3;
    const int z2 = g_touchSpi->transfer16(0x91) >> 3;
    g_touchSpi->transfer16(0xD0);  // power-down
    g_touchSpi->transfer16(0);
    digitalWrite(PIN_TOUCH_CS, HIGH);
    g_touchSpi->endTransaction();
    const int z = z1 + 4095 - z2;
    const bool pressed = (z >= kTouchZThr);

    const uint32_t now = millis();

    if (pressed && !wasPressed) {
        pressStartMs = now;
        wasPressed = true;
        firedThisPress = false;
    } else if (pressed && wasPressed && !firedThisPress) {
        if (now - pressStartMs >= 1500) {
            firedThisPress = true;
            return true;
        }
    } else if (!pressed && wasPressed) {
        wasPressed = false;
    }
    return false;
}


// ============================================================
// Long-press-to-restart escape hatch (used by AP/QR setup screen)
// ============================================================
static TaskHandle_t s_lpRestartTask = NULL;

static void long_press_restart_task(void *param) {
    Serial.println("[ESCAPE] Long-press-to-restart watcher armed (hold screen 2s)");
    for (;;) {
        if (on_device_long_press_check()) {
            Serial.println("[ESCAPE] Long-press — restarting to welcome wizard");
            delay(200);
            ESP.restart();
        }
        vTaskDelay(50 / portTICK_PERIOD_MS);
    }
}

void start_long_press_to_restart_watcher() {
    if (s_lpRestartTask != NULL) return;
    xTaskCreatePinnedToCore(long_press_restart_task, "LpEscape",
                            2048, NULL, 1, &s_lpRestartTask, 0);
}

