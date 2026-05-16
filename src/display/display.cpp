/*
 * AmeriMine - Display Driver Implementation
 * TFT display for CYD (Cheap Yellow Display) boards
 *
 * Author: Sneeze (github.com/SneezeGUI)
 * Based on BitsyMiner by Justin Williams (GPL v3)
 */

#include <Arduino.h>
#include <math.h>
#include <WiFi.h>                   // WiFi.macAddress() for the About screen serial
#include <board_config.h>
#include "display.h"
#include "../config/nvs_config.h"   // for am_ops_stats_get + mining_persistence_t (P3.5)

#if USE_DISPLAY

#include <SPI.h>
#include <TFT_eSPI.h>
#include <qrcode.h>
#include <OpenFontRender.h>
#include <time.h>
#include "media/digital_font.h"
#include "media/amerimine_logo.h"   // RGB565 bitmaps generated from the brand PNG
// #include <XPT2046_Touchscreen.h>  // Touch disabled - see memory bank for issues

// ============================================================
// Configuration
// ============================================================

// CYD 2.8" specific pins
#if defined(ESP32_2432S028)
    #define LCD_BL_PIN      21
    #define TOUCH_CS_PIN    33
    #define TOUCH_IRQ_PIN   36
    #define TOUCH_MOSI_PIN  32
    #define TOUCH_MISO_PIN  39
    #define TOUCH_CLK_PIN   25
#endif

// S3 CYD / Waveshare ESP32-S3-Touch-LCD-2.8 specific pins
#if defined(ESP32_S3_CYD)
    #define LCD_BL_PIN      45
#endif

// LILYGO T-Display S3 (170x320, 8-bit parallel)
#if defined(LILYGO_T_DISPLAY_S3)
    #define LCD_BL_PIN      38
#endif

// LILYGO T-Display V1 (135x240, SPI)
#if defined(LILYGO_T_DISPLAY_V1)
    #define LCD_BL_PIN      4
#endif

// PWM settings for backlight
#define LEDC_CHANNEL    0
#define LEDC_FREQ       5000
#define LEDC_RESOLUTION 12

// Colors (RGB565) - Dark Spark Theme
#define COLOR_BG        0x0000  // Pure black
#define COLOR_FG        0xFFFF  // White
#define COLOR_ACCENT    0x05A0  // Rich emerald green (AmeriMine brand)
#define COLOR_SPARK1    0x06C0  // Bright emerald (highlight)
#define COLOR_SPARK2    0x0440  // Deep forest green (depth)
#define COLOR_SUCCESS   0x07E0  // Green
#define COLOR_WARNING   0xFE00  // Yellow-orange (warning/okay)
#define COLOR_ERROR     0xF800  // Red
#define COLOR_DIM       0x528A  // Darker gray
#define COLOR_PANEL     0x10A2  // Very dark gray panel

// Layout - responsive to display size
// Small displays (135x240 T-Display V1) need tighter spacing
#if defined(LILYGO_T_DISPLAY_V1)
    #define MARGIN          4
    #define LINE_HEIGHT     16
    #define HEADER_HEIGHT   24
    #define SMALL_DISPLAY   1
#elif defined(LILYGO_T_DISPLAY_S3)
    #define MARGIN          6
    #define LINE_HEIGHT     18
    #define HEADER_HEIGHT   30
    #define SMALL_DISPLAY   1
#else
    #define MARGIN          10
    #define LINE_HEIGHT     22
    #define HEADER_HEIGHT   40
    #define SMALL_DISPLAY   0
#endif

// ============================================================
// State
// ============================================================

static TFT_eSPI s_tft = TFT_eSPI();
static TFT_eSprite s_sprite = TFT_eSprite(&s_tft);
static OpenFontRender s_render;
static bool s_renderReady = false;

// Touch controller disabled - see memory bank for implementation issues
// #if defined(ESP32_2432S028)
//     static SPIClass s_touchSpi = SPIClass(VSPI);
//     static XPT2046_Touchscreen s_touch(TOUCH_CS_PIN, TOUCH_IRQ_PIN);
// #endif

static uint8_t s_currentScreen = SCREEN_MINING;
static uint8_t s_brightness = 100;
static uint8_t s_rotation = 1;  // Current rotation (0-3)
static bool s_needsRedraw = true;
static bool s_backlightOff = false;
static display_data_t s_lastData;

// Phase 3 P3.3: pool-switch notification overlay state. While
// s_poolSwitchOverlayUntilMs is non-zero AND > millis(), the modal pause
// stays engaged and the notification screen remains visible. The
// expiry check is done at the very top of display_update() *before* the
// modal-pause early-return, so the overlay can self-clear.
static volatile uint32_t s_poolSwitchOverlayUntilMs = 0;

// Hashrate history ring buffer for the live sparkline inside the hero card.
// Sampled once per display_update tick (~1s), so 64 samples = ~64s of history.
#define HR_HISTORY_LEN 64
static float    s_hrHistory[HR_HISTORY_LEN] = {0};
static uint8_t  s_hrHistHead = 0;
static uint32_t s_hrLastSampleMs = 0;

static inline void recordHashrate(double hr) {
    uint32_t now = millis();
    if (now - s_hrLastSampleMs < 900) return;   // ~1Hz sample rate
    s_hrLastSampleMs = now;
    s_hrHistory[s_hrHistHead] = (hr < 0.0) ? 0.0f : (float)hr;
    s_hrHistHead = (uint8_t)((s_hrHistHead + 1) % HR_HISTORY_LEN);
}

// ============================================================
// Helper Functions
// ============================================================

uint16_t display_get_width() {
    return s_tft.width();
}

uint16_t display_get_height() {
    return s_tft.height();
}

bool display_is_portrait() {
    return (s_tft.width() < s_tft.height());
}

static void setBacklight(uint8_t percent) {
    uint32_t duty = (4095 * percent) / 100;
    ledcWrite(LEDC_CHANNEL, duty);
}

static String formatHashrate(double hashrate) {
    if (hashrate >= 1e9) {
        return String(hashrate / 1e9, 2) + " GH/s";
    } else if (hashrate >= 1e6) {
        return String(hashrate / 1e6, 2) + " MH/s";
    } else if (hashrate >= 1e3) {
        return String(hashrate / 1e3, 2) + " KH/s";
    } else {
        return String(hashrate, 1) + " H/s";
    }
}

static String formatNumber(uint64_t num) {
    if (num >= 1e12) {
        return String((double)num / 1e12, 2) + "T";
    } else if (num >= 1e9) {
        return String((double)num / 1e9, 2) + "G";
    } else if (num >= 1e6) {
        return String((double)num / 1e6, 2) + "M";
    } else if (num >= 1e3) {
        return String((double)num / 1e3, 2) + "K";
    } else {
        return String((uint32_t)num);
    }
}

static String formatUptime(uint32_t seconds) {
    uint32_t days = seconds / 86400;
    uint32_t hours = (seconds % 86400) / 3600;
    uint32_t mins = (seconds % 3600) / 60;
    uint32_t secs = seconds % 60;

    if (days > 0) {
        return String(days) + "d " + String(hours) + "h";
    } else if (hours > 0) {
        return String(hours) + "h " + String(mins) + "m";
    } else {
        return String(mins) + "m " + String(secs) + "s";
    }
}

static String formatDifficulty(double diff) {
    if (diff >= 1e15) {
        return String(diff / 1e15, 2) + "P";
    } else if (diff >= 1e12) {
        return String(diff / 1e12, 2) + "T";
    } else if (diff >= 1e9) {
        return String(diff / 1e9, 2) + "G";
    } else if (diff >= 1e6) {
        return String(diff / 1e6, 2) + "M";
    } else if (diff >= 1e3) {
        return String(diff / 1e3, 2) + "K";
    } else {
        return String(diff, 4);
    }
}

// Color coding helpers for status indicators
// Returns: COLOR_SUCCESS (good), COLOR_WARNING (okay), COLOR_ERROR (bad)
static uint16_t getPingColor(uint32_t latencyMs) {
    if (latencyMs == 0) return COLOR_DIM;        // No data
    if (latencyMs < 200) return COLOR_SUCCESS;   // Good: <200ms
    if (latencyMs < 500) return COLOR_WARNING;   // Okay: 200-500ms
    return COLOR_ERROR;                           // Bad: >500ms
}

static uint16_t getTempColor(float tempC) {
    if (tempC < 50) return COLOR_SUCCESS;        // Good: <50C
    if (tempC < 70) return COLOR_WARNING;        // Okay: 50-70C
    return COLOR_ERROR;                           // Bad: >70C
}

static uint16_t getWifiColor(int rssi) {
    if (rssi == 0) return COLOR_ERROR;           // Not connected
    if (rssi > -60) return COLOR_SUCCESS;        // Excellent: >-60dBm
    if (rssi > -75) return COLOR_WARNING;        // Okay: -60 to -75dBm
    return COLOR_ERROR;                           // Bad: <-75dBm
}

// ============================================================
// Spark Logo Drawing
// ============================================================

// 16x16 lightning bolt bitmap (1 = pixel on)
// Clean simple design with 2 jogs
static const uint16_t BOLT_W = 16;
static const uint16_t BOLT_H = 16;
static const uint8_t boltBitmap[] = {
    0b00000000, 0b00110000,  // row 0:           ##
    0b00000000, 0b01100000,  // row 1:          ##
    0b00000000, 0b11000000,  // row 2:         ##
    0b00000001, 0b10000000,  // row 3:        ##
    0b00000011, 0b11110000,  // row 4:       ######  <- first jog
    0b00000000, 0b11110000,  // row 5:         ####
    0b00000001, 0b10000000,  // row 6:        ##
    0b00000011, 0b00000000,  // row 7:       ##
    0b00000111, 0b11000000,  // row 8:      #####   <- second jog
    0b00000001, 0b11000000,  // row 9:        ###
    0b00000011, 0b00000000,  // row 10:       ##
    0b00000110, 0b00000000,  // row 11:      ##
    0b00001000, 0b00000000,  // row 12:     #       <- point
    0b00000000, 0b00000000,  // row 13:
    0b00000000, 0b00000000,  // row 14:
    0b00000000, 0b00000000,  // row 15:
};

static void drawSparkLogo(int x, int y, int size, bool toSprite = false) {
    // Draw the lightning bolt bitmap scaled to fit
    float scale = (float)size / BOLT_H;

    for (int row = 0; row < BOLT_H; row++) {
        // 16-bit wide bitmap: 2 bytes per row
        uint8_t b1 = boltBitmap[row * 2];
        uint8_t b2 = boltBitmap[row * 2 + 1];
        uint16_t rowBits = (b1 << 8) | b2;

        for (int col = 0; col < BOLT_W; col++) {
            if (rowBits & (0x8000 >> col)) {
                int px = x + (int)(col * scale);
                int py = y + (int)(row * scale);
                int pw = (int)scale + 1;
                int ph = (int)scale + 1;
                s_tft.fillRect(px, py, pw, ph, COLOR_SPARK1);
            }
        }
    }
}

// ============================================================
// Version Helpers
// ============================================================

// Extract major version number from AUTO_VERSION (e.g., "1.2.0" -> 1)
static int getMajorVersion() {
    const char* ver = AUTO_VERSION;
    // Skip 'v' prefix if present
    if (ver[0] == 'v' || ver[0] == 'V') ver++;
    return atoi(ver);
}

// ============================================================
// Screen Drawing Functions
// ============================================================

static void drawHeader(const display_data_t *data) {
    int w = display_get_width();
    bool isPortrait = display_is_portrait();
    
    // Dark header with accent line
    s_tft.fillRect(0, 0, w, HEADER_HEIGHT, COLOR_PANEL);
    s_tft.drawFastHLine(0, HEADER_HEIGHT - 1, w, COLOR_ACCENT);

    // Spark logo
    drawSparkLogo(8, 5, 30);

    // Title with brand gradient effect
    s_tft.setTextColor(COLOR_ACCENT);
    s_tft.setTextSize(2);
    s_tft.setCursor(42, 12);
    s_tft.print("Nova");
    s_tft.setTextColor(COLOR_SPARK1);
    s_tft.print("Miner");

    // Major version badge
    s_tft.setTextSize(1);
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(162, 16);
    s_tft.print("V");
    s_tft.print(getMajorVersion());

    if (!isPortrait) {
        // Status indicators (right side) - compact layout with color coding
        // Layout: Temp | WAN | POOL (right to left from right edge)
        s_tft.setTextSize(1);
        int rightEdge = w - MARGIN;

        // POOL status - rightmost (color coded by ping)
        int poolX = rightEdge - 40;
        s_tft.setTextColor(COLOR_DIM);
        s_tft.setCursor(poolX, 6);
        s_tft.print("POOL");
        uint16_t pingColor = data->poolConnected ? getPingColor(data->avgLatency) : COLOR_ERROR;
        if (data->poolConnected && data->poolFailovers > 0) pingColor = COLOR_WARNING;
        s_tft.fillCircle(poolX + 6, 26, 5, pingColor);
        if (data->poolConnected && data->avgLatency > 0) {
            s_tft.setTextColor(pingColor);
            s_tft.setCursor(poolX + 15, 22);
            s_tft.print(data->avgLatency);
        }

        // WAN status - middle (color coded by signal strength)
        int wanX = poolX - 45;
        s_tft.setTextColor(COLOR_DIM);
        s_tft.setCursor(wanX, 6);
        s_tft.print("WAN");
        uint16_t wifiColor = data->wifiConnected ? getWifiColor(data->wifiRssi) : COLOR_ERROR;
        s_tft.fillCircle(wanX + 6, 26, 5, wifiColor);
        if (data->wifiConnected) {
            s_tft.setTextColor(wifiColor);
            s_tft.setCursor(wanX + 15, 22);
            s_tft.print(data->wifiRssi);
        }

        // Temperature - compact with color coding
        float temp = temperatureRead();
        uint16_t tempColor = getTempColor(temp);
        s_tft.setTextColor(tempColor);
        s_tft.setCursor(wanX - 28, 16);
        s_tft.print((int)temp);
        s_tft.print("C");
    }
}

static void drawBottomStatusBar(const display_data_t *data) {
    if (!display_is_portrait()) return;

    int w = display_get_width();
    int h = display_get_height();
    int barHeight = 32;  // Taller for labels + values
    int y = h - barHeight;

    // Draw panel background and border
    s_tft.fillRect(0, y, w, barHeight, COLOR_PANEL);
    s_tft.drawFastHLine(0, y, w, COLOR_SPARK2);

    s_tft.setTextSize(1);
    int centerY = y + (barHeight / 2) - 4;

    // Layout: evenly space 3 sections across width
    // Section 1 (left): Temperature (color coded)
    // Section 2 (center): WAN + indicator (color coded by signal)
    // Section 3 (right): POOL + indicator (color coded by ping)
    int sectionW = w / 3;

    // Temperature on left - color coded with label
    float temp = temperatureRead();
    uint16_t tempColor = getTempColor(temp);
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(MARGIN, centerY - 6);
    s_tft.print("TEMP");
    s_tft.setTextColor(tempColor);
    s_tft.setCursor(MARGIN, centerY + 6);
    s_tft.print((int)temp);
    s_tft.print("C");

    // WAN Status - center section (color coded by signal strength)
    int wanX = sectionW;
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(wanX, centerY - 6);
    s_tft.print("WAN");
    uint16_t wifiColor = data->wifiConnected ? getWifiColor(data->wifiRssi) : COLOR_ERROR;
    s_tft.fillCircle(wanX + 4, centerY + 8, 4, wifiColor);
    if (data->wifiConnected) {
        s_tft.setTextColor(wifiColor);
        s_tft.setCursor(wanX + 12, centerY + 4);
        s_tft.print(data->wifiRssi);
    }

    // POOL Status - right section (color coded by ping)
    int poolX = sectionW * 2;
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(poolX, centerY - 6);
    s_tft.print("POOL");
    uint16_t pingColor = data->poolConnected ? getPingColor(data->avgLatency) : COLOR_ERROR;
    if (data->poolConnected && data->poolFailovers > 0) pingColor = COLOR_WARNING;
    s_tft.fillCircle(poolX + 4, centerY + 8, 4, pingColor);
    if (data->poolConnected && data->avgLatency > 0) {
        s_tft.setTextColor(pingColor);
        s_tft.setCursor(poolX + 14, centerY + 4);
        s_tft.print(data->avgLatency);
    }
}

// ============================================================
// AmeriMine polished mining screen (NerdMiner-inspired layout)
// ============================================================

// Interpolate two RGB565 colors. t in [0,1]
static inline uint16_t rgbInterp565(uint16_t c1, uint16_t c2, float t) {
    int r1 = (c1 >> 11) & 0x1F, g1 = (c1 >> 5) & 0x3F, b1 = c1 & 0x1F;
    int r2 = (c2 >> 11) & 0x1F, g2 = (c2 >> 5) & 0x3F, b2 = c2 & 0x1F;
    int r = r1 + (int)((r2 - r1) * t);
    int g = g1 + (int)((g2 - g1) * t);
    int b = b1 + (int)((b2 - b1) * t);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void drawVerticalGradient(int x, int y, int w, int h, uint16_t top, uint16_t bot) {
    for (int i = 0; i < h; i++) {
        float t = (float)i / (float)(h - 1);
        s_tft.drawFastHLine(x, y + i, w, rgbInterp565(top, bot, t));
    }
}

// Draw a label + value cell (used in the right-side stats column / 2x2 grid)
static void drawStatCell(int x, int y, int w, int h, const char *label, const String &value, uint16_t valueColor) {
    s_tft.fillRoundRect(x, y, w, h, 3, COLOR_PANEL);
    s_tft.drawRoundRect(x, y, w, h, 3, COLOR_SPARK2);

    s_tft.setTextSize(1);
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(x + 5, y + 4);
    s_tft.print(label);

    s_tft.setTextSize(2);
    s_tft.setTextColor(valueColor);
    int textW = value.length() * 12; // size 2 = 6*2 px wide per char
    int valX = x + (w - textW) / 2;
    if (valX < x + 4) valX = x + 4;
    s_tft.setCursor(valX, y + h - 18);
    s_tft.print(value);
}

// Big digital hashrate display via OpenFontRender (DigitalNumbers font)
static void drawBigHashrate(int cx, int cy, int fontSize, double hashrate) {
    // Choose the right unit and format to 1 decimal max
    char buf[16];
    if (hashrate >= 1.0e9) {
        snprintf(buf, sizeof(buf), "%.2f", hashrate / 1.0e9);
    } else if (hashrate >= 1.0e6) {
        snprintf(buf, sizeof(buf), "%.2f", hashrate / 1.0e6);
    } else if (hashrate >= 1.0e3) {
        snprintf(buf, sizeof(buf), "%.1f", hashrate / 1.0e3);
    } else {
        snprintf(buf, sizeof(buf), "%.0f", hashrate);
    }

    if (s_renderReady) {
        s_render.setFontSize(fontSize);
        s_render.setFontColor(COLOR_ACCENT, COLOR_BG);
        s_render.setAlignment(Align::MiddleCenter);
        s_render.cdrawString(buf, cx, cy);
    } else {
        // Fallback: TFT_eSPI built-in big text
        s_tft.setTextSize(5);
        s_tft.setTextColor(COLOR_ACCENT, COLOR_BG);
        int textW = (int)strlen(buf) * 30;
        s_tft.setCursor(cx - textW/2, cy - 18);
        s_tft.print(buf);
    }
}

static const char *hashrateUnit(double hashrate) {
    if (hashrate >= 1.0e9) return "GH/s";
    if (hashrate >= 1.0e6) return "MH/s";
    if (hashrate >= 1.0e3) return "KH/s";
    return "H/s";
}

// Format uptime as "0d00:00:20" (NMMiner-style)
static String formatUptimeCompact(uint32_t seconds) {
    uint32_t days = seconds / 86400;
    uint32_t hh = (seconds % 86400) / 3600;
    uint32_t mm = (seconds % 3600) / 60;
    uint32_t ss = seconds % 60;
    char buf[16];
    snprintf(buf, sizeof(buf), "%lud%02lu:%02lu:%02lu",
             (unsigned long)days, (unsigned long)hh,
             (unsigned long)mm, (unsigned long)ss);
    return String(buf);
}

// Format hashrate with 1 decimal (e.g. "987.4")
static void formatHashrateNumber(double hashrate, char *buf, size_t bufSize) {
    double v;
    if (hashrate >= 1.0e9)      v = hashrate / 1.0e9;
    else if (hashrate >= 1.0e6) v = hashrate / 1.0e6;
    else if (hashrate >= 1.0e3) v = hashrate / 1.0e3;
    else                        v = hashrate;
    snprintf(buf, bufSize, "%.1f", v);
}

// Tiny WiFi-bars icon at (x,y), 14x10
static void drawWifiIcon(int x, int y, int8_t rssi, uint16_t color) {
    int bars = 0;
    if      (rssi >= -55) bars = 4;
    else if (rssi >= -65) bars = 3;
    else if (rssi >= -75) bars = 2;
    else if (rssi >= -90) bars = 1;
    for (int b = 0; b < 4; b++) {
        int bh = 2 + b * 2;
        uint16_t c = (b < bars) ? color : 0x2104;
        s_tft.fillRect(x + b*3, y + 10 - bh, 2, bh, c);
    }
}

// Render large hashrate using DigitalNumbers font (TopLeft anchor)
static void renderDigital(int x, int y, int fontSize, const char *text, uint16_t color, uint16_t bg) {
    if (s_renderReady) {
        s_render.setFontSize(fontSize);
        s_render.setFontColor(color, bg);
        s_render.setAlignment(Align::TopLeft);
        s_render.cdrawString(text, x, y);
    } else {
        s_tft.setTextColor(color, bg);
        s_tft.setTextSize(fontSize / 12);
        s_tft.setCursor(x, y);
        s_tft.print(text);
    }
}

static void drawFitString(const char *text, int x, int y, int maxW, int preferredFont,
                          uint8_t datum, uint16_t fg, uint16_t bg) {
    int font = preferredFont;
    while (font > 1 && s_tft.textWidth(text, font) > maxW) {
        font = (font == 4) ? 2 : 1;
    }
    s_tft.setTextDatum(datum);
    s_tft.setTextColor(fg, bg);
    s_tft.drawString(text, x, y, font);
}

// ============================================================
// Stat icons (12x12 procedural) - used inside stat cards
// ============================================================

// Download arrow -> templates received
static void drawIconDownload(int x, int y, uint16_t c) {
    s_tft.fillRect(x + 4, y + 1, 3, 6, c);                          // stem
    s_tft.fillTriangle(x + 1, y + 6, x + 9, y + 6, x + 5, y + 10, c); // arrowhead
    s_tft.fillRect(x + 1, y + 11, 9, 1, c);                          // base line
}

// Trophy/star -> best difficulty
static void drawIconTrophy(int x, int y, uint16_t c) {
    // Cup
    s_tft.fillRect(x + 3, y + 2, 6, 5, c);
    s_tft.drawPixel(x + 2, y + 3, c); s_tft.drawPixel(x + 2, y + 4, c);
    s_tft.drawPixel(x + 9, y + 3, c); s_tft.drawPixel(x + 9, y + 4, c);
    // Stem
    s_tft.fillRect(x + 5, y + 7, 2, 2, c);
    // Base
    s_tft.fillRect(x + 3, y + 9, 6, 2, c);
    s_tft.fillRect(x + 2, y + 11, 8, 1, c);
}

// Globe -> network
static void drawIconGlobe(int x, int y, uint16_t c) {
    s_tft.drawCircle(x + 6, y + 6, 5, c);
    s_tft.drawFastHLine(x + 1, y + 6, 11, c);             // equator
    s_tft.drawFastVLine(x + 6, y + 1, 11, c);             // prime meridian
    s_tft.drawPixel(x + 3, y + 3, c); s_tft.drawPixel(x + 8, y + 3, c);  // curve hints
    s_tft.drawPixel(x + 3, y + 9, c); s_tft.drawPixel(x + 8, y + 9, c);
}

// Check mark -> shares accepted
static void drawIconCheck(int x, int y, uint16_t c) {
    // Thick checkmark
    s_tft.drawLine(x + 1, y + 5, x + 4, y + 8, c);
    s_tft.drawLine(x + 1, y + 6, x + 4, y + 9, c);
    s_tft.drawLine(x + 2, y + 6, x + 5, y + 9, c);
    s_tft.drawLine(x + 4, y + 8, x + 10, y + 2, c);
    s_tft.drawLine(x + 4, y + 9, x + 10, y + 3, c);
    s_tft.drawLine(x + 5, y + 9, x + 11, y + 3, c);
}

static void drawCompactMiner(int x, int y) {
    constexpr uint16_t C_HAT       = 0xFFE0;
    constexpr uint16_t C_HAT_DK    = 0xC600;
    constexpr uint16_t C_HAT_LITE  = 0xFFFF;  // shine
    constexpr uint16_t C_SKIN      = 0xFEDC;
    constexpr uint16_t C_BLUSH     = 0xFB52;  // pink cheeks
    constexpr uint16_t C_EYE       = 0x0000;
    constexpr uint16_t C_EYE_LITE  = 0xFFFF;  // eye shine
    constexpr uint16_t C_OVERALL   = 0x041F;
    constexpr uint16_t C_OVR_DK    = 0x0010;
    constexpr uint16_t C_BUTTON    = 0xFE20;  // gold button
    constexpr uint16_t C_BOOT      = 0x4208;
    constexpr uint16_t C_WOOD      = 0x9A60;
    constexpr uint16_t C_WOOD_DK   = 0x6300;
    constexpr uint16_t C_METAL     = 0xC618;
    constexpr uint16_t C_METAL_DK  = 0x8410;
    constexpr uint16_t C_SPARK     = 0xFFE0;

    const int cx = x + 20;

    // ===== HAT (with shine) =====
    s_tft.fillCircle(cx, y + 8, 9, C_HAT);
    s_tft.fillRect(cx - 9, y + 8, 18, 4, C_HAT);
    s_tft.fillRect(cx - 12, y + 11, 24, 4, C_HAT_DK);
    // Shine highlight (top-left of hat)
    s_tft.drawPixel(cx - 5, y + 3, C_HAT_LITE);
    s_tft.drawPixel(cx - 4, y + 3, C_HAT_LITE);
    s_tft.drawPixel(cx - 6, y + 4, C_HAT_LITE);

    // ===== FACE =====
    s_tft.fillRect(cx - 7, y + 16, 14, 12, C_SKIN);
    s_tft.fillRect(cx - 8, y + 18, 16, 8, C_SKIN);

    // Eyes (with sparkle)
    s_tft.fillRect(cx - 5, y + 20, 3, 3, C_EYE);
    s_tft.fillRect(cx + 2, y + 20, 3, 3, C_EYE);
    s_tft.drawPixel(cx - 4, y + 20, C_EYE_LITE);
    s_tft.drawPixel(cx + 3, y + 20, C_EYE_LITE);

    // Pink blush on cheeks
    s_tft.drawPixel(cx - 7, y + 24, C_BLUSH);
    s_tft.drawPixel(cx - 6, y + 24, C_BLUSH);
    s_tft.drawPixel(cx + 5, y + 24, C_BLUSH);
    s_tft.drawPixel(cx + 6, y + 24, C_BLUSH);

    // Curved happy smile (was just a flat line)
    s_tft.drawPixel(cx - 3, y + 26, C_EYE);
    s_tft.drawPixel(cx - 2, y + 27, C_EYE);
    s_tft.drawPixel(cx - 1, y + 27, C_EYE);
    s_tft.drawPixel(cx,     y + 27, C_EYE);
    s_tft.drawPixel(cx + 1, y + 27, C_EYE);
    s_tft.drawPixel(cx + 2, y + 27, C_EYE);
    s_tft.drawPixel(cx + 3, y + 26, C_EYE);

    // ===== BODY (overalls) =====
    s_tft.fillRect(cx - 9, y + 30, 18, 16, C_OVERALL);
    s_tft.fillRect(cx + 7, y + 30, 2, 16, C_OVR_DK);
    // Gold buttons on shoulder straps
    s_tft.fillCircle(cx - 6, y + 31, 1, C_BUTTON);
    s_tft.fillCircle(cx + 6, y + 31, 1, C_BUTTON);
    // Front pocket
    s_tft.drawRect(cx - 4, y + 35, 8, 6, C_OVR_DK);
    s_tft.drawFastHLine(cx - 4, y + 37, 8, C_OVR_DK);

    // Legs + boots
    s_tft.fillRect(cx - 8, y + 46, 6, 7, C_OVR_DK);
    s_tft.fillRect(cx + 2, y + 46, 6, 7, C_OVR_DK);
    s_tft.fillRect(cx - 9, y + 53, 8, 4, C_BOOT);
    s_tft.fillRect(cx + 1, y + 53, 8, 4, C_BOOT);

    // Left arm (idle)
    s_tft.fillRect(cx - 12, y + 31, 4, 11, C_SKIN);

    // ===== RIGHT ARM + PICKAXE (animated) =====
    const uint32_t phase = (millis() / 160) & 0x3;
    int handDx, handDy, headDx, headDy;
    bool sparkOn = false;
    switch (phase) {
        case 0: handDx = 11; handDy = -8; headDx = 17; headDy = -18; break;
        case 1: handDx = 13; handDy = -3; headDx = 21; headDy = -6; break;
        case 2: handDx = 14; handDy =  5; headDx = 25; headDy =  8; sparkOn = true; break;
        default: handDx = 12; handDy =  1; headDx = 20; headDy = -1; break;
    }

    const int handX = cx + handDx;
    const int handY = y + 35 + handDy;
    const int headX = cx + headDx;
    const int headY = y + 35 + headDy;

    s_tft.fillRect(cx + 8, y + 31, 4, 4, C_OVERALL);
    s_tft.drawLine(cx + 11, y + 35, handX, handY, C_SKIN);
    s_tft.drawLine(cx + 12, y + 36, handX, handY + 1, C_SKIN);

    // Pickaxe handle (3-pixel thick: highlight, base, shadow)
    s_tft.drawLine(handX, handY,     headX, headY,     C_WOOD);
    s_tft.drawLine(handX + 1, handY, headX + 1, headY, C_WOOD);
    s_tft.drawLine(handX, handY + 1, headX, headY + 1, C_WOOD_DK);
    s_tft.drawLine(handX, handY - 1, headX, headY - 1, 0xBC60);

    // Pickaxe head with detail
    s_tft.fillTriangle(headX - 4, headY - 4, headX + 7, headY, headX - 4, headY + 4, C_METAL);
    s_tft.drawLine(headX - 4, headY - 4, headX - 4, headY + 4, C_METAL_DK);
    s_tft.drawLine(headX - 2, headY - 2, headX + 5, headY,     C_HAT_LITE);

    // Star-burst spark on impact
    if (sparkOn) {
        const int sx = headX + 8;
        const int sy = headY + 1;
        s_tft.drawLine(sx, sy, sx + 5, sy - 4, C_SPARK);
        s_tft.drawLine(sx, sy, sx + 6, sy,     C_SPARK);
        s_tft.drawLine(sx, sy, sx + 5, sy + 4, C_SPARK);
        s_tft.drawLine(sx, sy, sx + 3, sy - 6, C_SPARK);
        s_tft.drawLine(sx, sy, sx + 3, sy + 6, C_SPARK);
        s_tft.fillCircle(sx + 3, sy, 1, C_HAT_LITE);
    }
}

// ============================================================
// Premium Glass UI helpers - used by drawMiningScreen
// ============================================================

// Frosted-glass panel: vertical gradient interior + warm-gold rim +
// 1px inner top-highlight (glass shine) and 1px bottom-shadow (depth).
static void drawGlassCard(int x, int y, int w, int h,
                          uint16_t topTint, uint16_t botTint,
                          uint16_t rim, uint16_t shine) {
    for (int i = 1; i < h - 1; i++) {
        float t = (float)(i - 1) / (float)(h - 3);
        uint16_t c = rgbInterp565(topTint, botTint, t);
        s_tft.drawFastHLine(x + 1, y + i, w - 2, c);
    }
    s_tft.drawRoundRect(x, y, w, h, 5, rim);
    s_tft.drawFastHLine(x + 4, y + 1, w - 8, shine);     // top inner shine
    s_tft.drawFastHLine(x + 4, y + h - 2, w - 8, 0x0000); // bottom inner shadow
}

// Live sparkline from the hashrate ring buffer.
// Oldest sample on the left, newest on the right; values are colored from a
// dim amber (low) up to bright gold (peak) so the line visually "burns" upward.
static void drawHashrateSparkline(int x, int y, int w, int h,
                                  uint16_t bg, uint16_t lo, uint16_t hi) {
    s_tft.fillRect(x, y, w, h, bg);
    s_tft.drawFastHLine(x, y + h - 1, w, 0x18E3);  // baseline

    float maxV = 1.0f;
    int   live = 0;
    for (int i = 0; i < HR_HISTORY_LEN; i++) {
        if (s_hrHistory[i] > maxV) maxV = s_hrHistory[i];
        if (s_hrHistory[i] > 0.0f) live++;
    }
    if (live < 2) return;

    const int innerH = h - 2;
    const int barW   = (w > HR_HISTORY_LEN * 2) ? (w / HR_HISTORY_LEN) : 2;
    const int gap    = (barW >= 3) ? 1 : 0;
    const int fill   = barW - gap;
    const int slotN  = w / barW;
    const int start  = (HR_HISTORY_LEN > slotN) ? (HR_HISTORY_LEN - slotN) : 0;

    for (int i = start; i < HR_HISTORY_LEN; i++) {
        int idx = (s_hrHistHead + i) % HR_HISTORY_LEN;
        float v = s_hrHistory[idx];
        if (v <= 0.0f) continue;
        float n = v / maxV;
        if (n > 1.0f) n = 1.0f;
        int bh = (int)(n * innerH);
        if (bh < 1) bh = 1;
        int bx = x + (i - start) * barW;
        int by = y + h - 1 - bh;
        uint16_t c = rgbInterp565(lo, hi, n);
        s_tft.fillRect(bx, by, fill, bh, c);
    }
}

// Compact stat tile used in the top stats row. Glass-styled with a colored
// header strip for the label and a centered value beneath.
static void drawStatTile(int x, int y, int w, int h, const char *label,
                         const char *value, uint16_t valueColor,
                         uint16_t glassTop, uint16_t glassBot, uint16_t rim) {
    drawGlassCard(x, y, w, h, glassTop, glassBot, rim, 0x18E3);
    // label strip (top ~14px)
    s_tft.fillRect(x + 2, y + 2, w - 4, 12, 0x0841);
    drawFitString(label, x + w / 2, y + 8, w - 8, 1, MC_DATUM, 0x8DD7, 0x0841);
    // value (centered in the remaining space)
    const int valueAreaY = y + 14;
    const int valueAreaH = h - 16;
    drawFitString(value, x + w / 2, valueAreaY + valueAreaH / 2 - 2,
                  w - 8, 4, MC_DATUM, valueColor, glassBot);
}

// Refresh only the value area of a stat tile (used on incremental ticks so we
// don't repaint the whole glass gradient at 1Hz — that's what was making the
// screen blink on/off every second).
static void refreshTileValue(int x, int y, int w, int h, const char *value,
                             uint16_t valueColor, uint16_t glassBot) {
    const int valueAreaY = y + 16;
    const int valueAreaH = h - 18;
    s_tft.fillRect(x + 3, valueAreaY, w - 6, valueAreaH, glassBot);
    drawFitString(value, x + w / 2, valueAreaY + valueAreaH / 2 - 2,
                  w - 8, 4, MC_DATUM, valueColor, glassBot);
}

// ============================================================
// Premium Glass mining screen - Hero hashrate centered with live sparkline
// Layout (320x240):
//   y 0..22     Top bar (gradient): temp | clock | uptime | wifi/rssi | ping | $BTC
//   y 24..70    Stats row: 4 glass tiles  (VALID, TPLS, BDIF, SHRS)
//   y 72..184   Hero card: huge gold hashrate + live sparkline + KH/s
//   y 186..240  Footer bar: Best Diff | Workers | Pool Hash | IP (with AmeriMine badge)
static void drawMiningScreen(const display_data_t *data) {
    if (s_rotation != 1) {
        s_rotation = 1;
        s_tft.setRotation(1);
    }
    const int w = s_tft.width();   // 320
    const int h = s_tft.height();  // 240

    // ----- Premium Glass palette -----
    constexpr uint16_t C_BG_TOP      = 0x0009;   // near-black with faint navy
    constexpr uint16_t C_BG_BOT      = 0x0000;   // pure black
    constexpr uint16_t C_TOPBAR_TOP  = 0x10A4;   // glass-blue (lighter top)
    constexpr uint16_t C_TOPBAR_BOT  = 0x0841;   // glass-blue (darker bottom)
    constexpr uint16_t C_GLASS_TOP   = 0x18E5;   // tile interior top
    constexpr uint16_t C_GLASS_BOT   = 0x0841;   // tile interior bottom
    constexpr uint16_t C_HERO_TOP    = 0x1185;   // hero card top
    constexpr uint16_t C_HERO_BOT    = 0x0020;   // hero card bottom (deep navy)
    constexpr uint16_t C_RIM_GOLD    = 0xAD60;   // muted gold rim
    constexpr uint16_t C_RIM_BRIGHT  = 0xFFE0;   // bright gold accent
    constexpr uint16_t C_HR_GOLD     = 0xFFE0;   // hashrate gold
    constexpr uint16_t C_HR_AMBER    = 0x4200;   // hashrate shadow
    constexpr uint16_t C_LABEL       = 0x8DD7;   // muted cyan label
    constexpr uint16_t C_VALUE       = 0xFFFF;   // white values
    constexpr uint16_t C_FOOT_VAL    = 0xFFE0;   // footer values (gold)
    constexpr uint16_t C_DIVIDER     = 0x18E5;   // hairline divider
    constexpr uint16_t C_SPARK_LO    = 0x4140;   // sparkline base
    constexpr uint16_t C_SPARK_HI    = 0xFFE0;   // sparkline peak

    // Full-redraw flag: only repaint heavy backgrounds (gradients, rims, dividers,
    // static labels) when the screen first appears or is force-refreshed.
    // Subsequent ticks only refresh dynamic text/values/sparkline/mascot — this
    // is what kills the once-per-second "screen blinks off and back on" flicker.
    const bool fullRedraw = s_needsRedraw;

    // record live hashrate sample (1Hz, ring buffer)
    recordHashrate(data->hashRate);

    // =========== TOP BAR (glass gradient with gold hairline) ===========
    constexpr int topH = 22;
    if (fullRedraw) {
        drawVerticalGradient(0, 0, w, topH, C_TOPBAR_TOP, C_TOPBAR_BOT);
        s_tft.drawFastHLine(0, topH - 1, w, C_RIM_GOLD);
    }

    // ----- Topbar items (every tick: text overwrites with bg=C_TOPBAR_BOT) -----
    // Topbar layout (320px wide):
    //   x   6.. 60  temp combo "27C/80F"   font 1  (54w)
    //   x  64..106  clock "23:26"          font 2  (42w)
    //   x 110..154  uptime "0m 48s"        font 1  (44w)
    //   x 156..172  wifi bars              16w
    //   x 174..198  rssi "-55"             font 1  (24w)
    //   x 202..246  ping "244ms"           font 1  (44w)
    //   x 254..314  BTC price (right)      font 1  (60w)

    // Temperature: BOTH Celsius and Fahrenheit, color-coded by chip temp.
    // ESP32 D0WD-V3 internal sensor returns Fahrenheit (raw).
    extern float temperatureRead();
    char tempBuf[16];
    float chipTempF = temperatureRead();
    float chipTempC = (chipTempF - 32.0f) / 1.8f;
    if (chipTempF > 0.0f && chipTempF < 300.0f) {
        snprintf(tempBuf, sizeof(tempBuf), "%dC/%dF", (int)chipTempC, (int)chipTempF);
    } else {
        snprintf(tempBuf, sizeof(tempBuf), "--C/--F");
    }
    uint16_t tempColor = C_VALUE;
    if (chipTempC > 70.0f)      tempColor = COLOR_ERROR;
    else if (chipTempC > 55.0f) tempColor = COLOR_WARNING;
    else if (chipTempC > 5.0f)  tempColor = COLOR_SUCCESS;
    // Clear the temp box every tick so digit-count changes don't leave ghosts.
    s_tft.fillRect(4, 3, 58, 16, C_TOPBAR_BOT);
    drawFitString(tempBuf, 6, 11, 56, 1, ML_DATUM, tempColor, C_TOPBAR_BOT);

    // Clock (NTP)
    char clockBuf[8];
    time_t nowEpoch = time(nullptr);
    if (nowEpoch > 1700000000) {
        struct tm tmInfo;
        localtime_r(&nowEpoch, &tmInfo);
        snprintf(clockBuf, sizeof(clockBuf), "%02d:%02d", tmInfo.tm_hour, tmInfo.tm_min);
    } else {
        snprintf(clockBuf, sizeof(clockBuf), "--:--");
    }
    s_tft.fillRect(63, 3, 44, 16, C_TOPBAR_BOT);
    drawFitString(clockBuf, 64, 11, 42, 2, ML_DATUM, C_VALUE, C_TOPBAR_BOT);

    // Uptime
    String upStr = formatUptime(data->uptimeSeconds);
    s_tft.fillRect(109, 3, 46, 16, C_TOPBAR_BOT);
    drawFitString(upStr.c_str(), 110, 11, 44, 1, ML_DATUM, C_RIM_BRIGHT, C_TOPBAR_BOT);

    // WiFi icon + RSSI
    s_tft.fillRect(156, 3, 42, 16, C_TOPBAR_BOT);
    drawWifiIcon(156, 5, data->wifiRssi, data->wifiConnected ? C_VALUE : COLOR_ERROR);
    char rssiBuf[8];
    if (data->wifiConnected) snprintf(rssiBuf, sizeof(rssiBuf), "%d", (int)data->wifiRssi);
    else                     snprintf(rssiBuf, sizeof(rssiBuf), "--");
    drawFitString(rssiBuf, 174, 11, 24, 1, ML_DATUM, C_VALUE, C_TOPBAR_BOT);

    // Pool ping / status
    char pingBuf[12];
    if (data->poolConnected && data->avgLatency > 0) snprintf(pingBuf, sizeof(pingBuf), "%lums", (unsigned long)data->avgLatency);
    else if (data->poolConnected)                    snprintf(pingBuf, sizeof(pingBuf), "POOL");
    else                                             snprintf(pingBuf, sizeof(pingBuf), "NOPOOL");
    uint16_t poolColor = data->poolConnected ? getPingColor(data->avgLatency) : COLOR_ERROR;
    s_tft.fillRect(200, 3, 50, 16, C_TOPBAR_BOT);
    drawFitString(pingBuf, 202, 11, 48, 1, ML_DATUM, poolColor, C_TOPBAR_BOT);

    // BTC price (right-aligned)
    char priceBuf[16];
    if (data->btcPrice > 0.0f) snprintf(priceBuf, sizeof(priceBuf), "$%.0f", data->btcPrice);
    else                       snprintf(priceBuf, sizeof(priceBuf), "$---");
    s_tft.fillRect(252, 3, 66, 16, C_TOPBAR_BOT);
    drawFitString(priceBuf, w - 6, 11, 64, 1, MR_DATUM, C_HR_GOLD, C_TOPBAR_BOT);

    // ============ MAIN AREA BACKGROUND (only on full redraw) ============
    constexpr int ftY = 190, ftH = 50;
    if (fullRedraw) {
        // single solid fill (hardware-fast) instead of slow gradient — kills flicker
        s_tft.fillRect(0, topH, w, ftY - topH, C_BG_BOT);
    }

    // ============ STATS ROW (4 glass tiles, h=46, y=26..72) ============
    constexpr int stY = 26, stH = 46;
    constexpr int stMargin = 6, stGap = 4;
    constexpr int tileW = (320 - 2*stMargin - 3*stGap) / 4;   // = 74

    char vbStr[8];
    snprintf(vbStr, sizeof(vbStr), "%lu", (unsigned long)data->blocksFound);

    char tplStr[16];
    snprintf(tplStr, sizeof(tplStr), "%lu", (unsigned long)data->templates);

    String diffStr = formatDifficulty(data->bestDifficulty);

    char shStr[16];
    snprintf(shStr, sizeof(shStr), "%lu/%lu",
             (unsigned long)data->sharesAccepted,
             (unsigned long)(data->sharesAccepted + data->sharesRejected));

    const int tX0 = stMargin;
    const int tX1 = tX0 + tileW + stGap;
    const int tX2 = tX1 + tileW + stGap;
    const int tX3 = tX2 + tileW + stGap;

    if (fullRedraw) {
        drawStatTile(tX0, stY, tileW, stH, "VALID", vbStr,           C_RIM_BRIGHT, C_GLASS_TOP, C_GLASS_BOT, C_RIM_GOLD);
        drawStatTile(tX1, stY, tileW, stH, "TPLS",  tplStr,          C_VALUE,      C_GLASS_TOP, C_GLASS_BOT, C_RIM_GOLD);
        drawStatTile(tX2, stY, tileW, stH, "BDIF",  diffStr.c_str(), C_RIM_BRIGHT, C_GLASS_TOP, C_GLASS_BOT, C_RIM_GOLD);
        drawStatTile(tX3, stY, tileW, stH, "SHRS",  shStr,           C_VALUE,      C_GLASS_TOP, C_GLASS_BOT, C_RIM_GOLD);
    } else {
        // Only repaint the value area of each tile (label and rim stay)
        refreshTileValue(tX0, stY, tileW, stH, vbStr,           C_RIM_BRIGHT, C_GLASS_BOT);
        refreshTileValue(tX1, stY, tileW, stH, tplStr,          C_VALUE,      C_GLASS_BOT);
        refreshTileValue(tX2, stY, tileW, stH, diffStr.c_str(), C_RIM_BRIGHT, C_GLASS_BOT);
        refreshTileValue(tX3, stY, tileW, stH, shStr,           C_VALUE,      C_GLASS_BOT);
    }

    // ============ HERO CARD (y=78..184, h=106) - gold hashrate + sparkline + mascot ============
    constexpr int heroX = 6, heroY = 78, heroW = 308, heroH = 106;
    if (fullRedraw) {
        drawGlassCard(heroX, heroY, heroW, heroH, C_HERO_TOP, C_HERO_BOT, C_RIM_BRIGHT, 0x39E7);
        // eyebrow label (static)
        drawFitString("LIVE HASHRATE", heroX + 12, heroY + 8, 120, 1, ML_DATUM, C_LABEL, C_HERO_TOP);
    }

    // Status dot + LIVE/OFFLINE (dynamic — pool connection)
    {
        // clear small area first so dot/label can change cleanly between OFFLINE and LIVE
        s_tft.fillRect(heroX + heroW - 60, heroY + 4, 56, 14, C_HERO_TOP);
        uint16_t dotColor = data->poolConnected ? COLOR_SUCCESS : COLOR_ERROR;
        s_tft.fillCircle(heroX + heroW - 8, heroY + 9, 3, dotColor);
        drawFitString(data->poolConnected ? "LIVE" : "OFFLINE",
                      heroX + heroW - 14, heroY + 8, 50, 1, MR_DATUM,
                      data->poolConnected ? COLOR_SUCCESS : COLOR_ERROR, C_HERO_TOP);
    }

    // Animated mascot — clear its bbox each tick then redraw (pickaxe phase animates)
    constexpr int mascotX = heroX + 4, mascotY = heroY + 22;
    s_tft.fillRect(mascotX, mascotY, 56, 64, C_HERO_BOT);
    drawCompactMiner(mascotX, mascotY);

    // Hashrate number — clear band first (handles digit-count changes cleanly)
    char hrNum[16];
    formatHashrateNumber(data->hashRate, hrNum, sizeof(hrNum));
    const char *hrUnit = hashrateUnit(data->hashRate);

    constexpr int numClearX = heroX + 62;
    constexpr int numClearY = heroY + 22;
    constexpr int numClearW = 180;
    constexpr int numClearH = 58;
    s_tft.fillRect(numClearX, numClearY, numClearW, numClearH, C_HERO_BOT);

    const int numCx  = heroX + 154;             // number center (shifted right to clear mascot)
    const int unitCx = heroX + heroW - 38;      // unit center
    if (s_renderReady) {
        const int len = (int)strlen(hrNum);
        const int fontSz = (len <= 5) ? 50 : (len <= 6 ? 44 : 38);
        s_render.setFontSize(fontSz);
        s_render.setAlignment(Align::TopCenter);
        const int yTop = heroY + 24 + (50 - fontSz) / 2;
        s_render.setFontColor(C_HR_AMBER, C_HERO_BOT);
        s_render.cdrawString(hrNum, numCx + 2, yTop + 2);
        s_render.setFontColor(C_HR_GOLD, C_HERO_BOT);
        s_render.cdrawString(hrNum, numCx, yTop);
    } else {
        s_tft.setTextDatum(MC_DATUM);
        s_tft.setTextSize(5);
        s_tft.setTextColor(C_HR_AMBER, C_HERO_BOT);
        s_tft.drawString(hrNum, numCx + 2, heroY + 48, 1);
        s_tft.setTextColor(C_HR_GOLD, C_HERO_BOT);
        s_tft.drawString(hrNum, numCx, heroY + 46, 1);
    }
    // unit (KH/s) — bold with amber drop shadow
    drawFitString(hrUnit, unitCx + 2, heroY + 50, 50, 4, MC_DATUM, C_HR_AMBER, C_HERO_BOT);
    drawFitString(hrUnit, unitCx, heroY + 48, 50, 4, MC_DATUM, C_HR_GOLD, C_HERO_BOT);

    // Live 60s sparkline (bottom band of hero card)
    constexpr int spX = heroX + 10, spY = heroY + 80, spW = heroW - 20, spH = 22;
    drawHashrateSparkline(spX, spY, spW, spH, C_HERO_BOT, C_SPARK_LO, C_SPARK_HI);

    // ============ FOOTER (y=190..240, h=50) — 4 unique cells ============
    // 4 cells:  Total Hashes (84) | Workers (44) | Pool/Net Hash (96) | IP+badge (96)
    // Cell 1: Total session hashes (NOT Best Diff — that's already in the BDIF tile).
    // Cell 3: Prefer Pool Hash > Net Hash; never falls back to miner hashrate
    //         (which would duplicate the giant hero number above).
    // Cell 4: IP on top, version badge underneath (from AUTO_VERSION build flag,
    // so it tracks whatever tag platformio.ini was built against, not a literal).
    constexpr int c0x = 0,   c0w = 84;
    constexpr int c1x = 84,  c1w = 44;
    constexpr int c2x = 128, c2w = 96;
    constexpr int c3x = 224, c3w = 96;
    if (fullRedraw) {
        drawVerticalGradient(0, ftY, w, ftH, C_TOPBAR_TOP, C_TOPBAR_BOT);
        s_tft.drawFastHLine(0, ftY, w, C_RIM_GOLD);
        s_tft.drawFastVLine(c0x + c0w, ftY + 6, ftH - 12, C_DIVIDER);
        s_tft.drawFastVLine(c1x + c1w, ftY + 6, ftH - 12, C_DIVIDER);
        s_tft.drawFastVLine(c2x + c2w, ftY + 6, ftH - 12, C_DIVIDER);
        // Static labels (bottom row of each cell)
        drawFitString("Total Hashes", c0x + c0w/2, ftY + 38, c0w - 6, 1, MC_DATUM, C_LABEL,    C_TOPBAR_BOT);
        drawFitString("Workers",      c1x + c1w/2, ftY + 38, c1w - 6, 1, MC_DATUM, C_LABEL,    C_TOPBAR_BOT);
        // (Pool/Net Hash label is dynamic — drawn below)
        drawFitString(AUTO_VERSION,   c3x + c3w/2, ftY + 38, c3w - 6, 1, MC_DATUM, C_RIM_BRIGHT, C_TOPBAR_BOT);
    }

    // Cell 1: Total session hashes — formatted with K/M/G/T suffix
    char totalHashStr[16];
    {
        double th = (double)data->totalHashes;
        if      (th >= 1e12) snprintf(totalHashStr, sizeof(totalHashStr), "%.2fT", th / 1e12);
        else if (th >= 1e9)  snprintf(totalHashStr, sizeof(totalHashStr), "%.2fG", th / 1e9);
        else if (th >= 1e6)  snprintf(totalHashStr, sizeof(totalHashStr), "%.2fM", th / 1e6);
        else if (th >= 1e3)  snprintf(totalHashStr, sizeof(totalHashStr), "%.1fK", th / 1e3);
        else                 snprintf(totalHashStr, sizeof(totalHashStr), "%.0f",  th);
    }
    s_tft.fillRect(c0x + 3, ftY + 8, c0w - 6, 22, C_TOPBAR_BOT);
    drawFitString(totalHashStr, c0x + c0w/2, ftY + 18, c0w - 8, 4, MC_DATUM, C_FOOT_VAL, C_TOPBAR_BOT);

    // Cell 2: Workers
    char wkBuf[8];
    if (data->poolWorkersTotal > 0) snprintf(wkBuf, sizeof(wkBuf), "%d", data->poolWorkersTotal);
    else                            snprintf(wkBuf, sizeof(wkBuf), "1");
    s_tft.fillRect(c1x + 3, ftY + 8, c1w - 6, 22, C_TOPBAR_BOT);
    drawFitString(wkBuf, c1x + c1w/2, ftY + 18, c1w - 6, 4, MC_DATUM, C_FOOT_VAL, C_TOPBAR_BOT);

    // Cell 3: Pool Hash > Net Hash (never the local miner hashrate — that's the hero)
    const char *poolHashLabel;
    const char *poolHashValue;
    if (data->poolHashrate && strlen(data->poolHashrate) > 0) {
        poolHashLabel = "Pool Hash";
        poolHashValue = data->poolHashrate;
    } else if (strlen(data->networkHashrate) > 0) {
        poolHashLabel = "Net Hash";
        poolHashValue = data->networkHashrate;
    } else {
        poolHashLabel = "Net Hash";
        poolHashValue = "---";
    }
    s_tft.fillRect(c2x + 3, ftY + 8, c2w - 6, 36, C_TOPBAR_BOT);
    drawFitString(poolHashValue, c2x + c2w/2, ftY + 18, c2w - 8, 4, MC_DATUM, C_FOOT_VAL, C_TOPBAR_BOT);
    drawFitString(poolHashLabel, c2x + c2w/2, ftY + 38, c2w - 6, 1, MC_DATUM, C_LABEL,    C_TOPBAR_BOT);

    // Cell 4: IP value (badge already drawn statically on fullRedraw)
    const char *ipText = (data->ipAddress && data->ipAddress[0]) ? data->ipAddress : "----";
    s_tft.fillRect(c3x + 3, ftY + 8, c3w - 6, 22, C_TOPBAR_BOT);
    drawFitString(ipText, c3x + c3w/2, ftY + 18, c3w - 6, 2, MC_DATUM, C_VALUE, C_TOPBAR_BOT);
}

#if 0  // legacy mining-screen body - kept for reference
{
    // (no-op block to absorb the now-unused legacy mascot/4-grid/big-yellow code)
    #if 0
    // ============ MINER MASCOT - chubby cute character with swinging pickaxe ============
    {
        const int mX  = 78;
        const int mY  = 20;
        const int mCx = mX + 24;    // figure horizontal center

        // Cute palette
        constexpr uint16_t C_HAT       = 0xFFE0;  // bright yellow
        constexpr uint16_t C_HAT_DK    = 0xC600;  // hat band/brim
        constexpr uint16_t C_HAT_LITE  = 0xFFFF;  // shine highlight
        constexpr uint16_t C_SKIN      = 0xFEDC;  // peach skin
        constexpr uint16_t C_BLUSH     = 0xFB52;  // pink cheeks
        constexpr uint16_t C_EYES      = 0x0000;  // black
        constexpr uint16_t C_EYE_LITE  = 0xFFFF;  // eye shine
        constexpr uint16_t C_OVERALL   = 0x041F;  // bright blue
        constexpr uint16_t C_OVR_DK    = 0x0010;  // shadow blue
        constexpr uint16_t C_BUTTON    = 0xFE20;  // gold button
        constexpr uint16_t C_BOOT      = 0x4208;  // dark brown boots
        constexpr uint16_t C_WOOD      = 0x9A60;  // pickaxe wood
        constexpr uint16_t C_WOOD_DK   = 0x6300;  // wood shadow
        constexpr uint16_t C_METAL     = 0xC618;  // metal head
        constexpr uint16_t C_METAL_DK  = 0x8410;  // metal shadow
        constexpr uint16_t C_SPARK     = 0xFFE0;  // yellow spark

        // ===== HAT =====
        // Dome (round top)
        s_tft.fillCircle(mCx, mY + 8, 11, C_HAT);
        s_tft.fillRect(mCx - 11, mY + 8, 22, 4, C_HAT);
        // Brim/band (darker)
        s_tft.fillRect(mCx - 13, mY + 11, 26, 4, C_HAT_DK);
        // Hat shine (top-left)
        s_tft.drawPixel(mCx - 6, mY + 3, C_HAT_LITE);
        s_tft.drawPixel(mCx - 5, mY + 3, C_HAT_LITE);
        s_tft.drawPixel(mCx - 7, mY + 4, C_HAT_LITE);
        s_tft.drawPixel(mCx - 6, mY + 4, C_HAT_LITE);
        s_tft.drawPixel(mCx - 8, mY + 5, C_HAT_LITE);
        // Tiny "N" logo on hat (AmeriMine)
        s_tft.drawPixel(mCx + 1, mY + 7, C_OVERALL);
        s_tft.drawPixel(mCx + 1, mY + 8, C_OVERALL);
        s_tft.drawPixel(mCx + 2, mY + 8, C_OVERALL);
        s_tft.drawPixel(mCx + 3, mY + 8, C_OVERALL);
        s_tft.drawPixel(mCx + 3, mY + 7, C_OVERALL);

        // ===== FACE =====
        // Round head shape (slightly rounded box)
        s_tft.fillRect(mCx - 8, mY + 15, 16, 14, C_SKIN);
        s_tft.fillRect(mCx - 9, mY + 17, 18, 10, C_SKIN);
        // Soften corners
        s_tft.drawPixel(mCx - 8, mY + 15, COLOR_BG);
        s_tft.drawPixel(mCx + 7, mY + 15, COLOR_BG);
        s_tft.drawPixel(mCx - 9, mY + 28, COLOR_BG);
        s_tft.drawPixel(mCx + 8, mY + 28, COLOR_BG);

        // Big cute eyes (3x3 black with white shine)
        s_tft.fillRect(mCx - 5, mY + 19, 3, 4, C_EYES);
        s_tft.fillRect(mCx + 2, mY + 19, 3, 4, C_EYES);
        s_tft.drawPixel(mCx - 4, mY + 19, C_EYE_LITE);
        s_tft.drawPixel(mCx + 3, mY + 19, C_EYE_LITE);

        // Pink blush cheeks
        s_tft.fillRect(mCx - 8, mY + 24, 2, 2, C_BLUSH);
        s_tft.fillRect(mCx + 6, mY + 24, 2, 2, C_BLUSH);

        // Big happy smile (curve)
        s_tft.drawPixel(mCx - 3, mY + 26, C_EYES);
        s_tft.drawPixel(mCx - 2, mY + 27, C_EYES);
        s_tft.drawPixel(mCx - 1, mY + 27, C_EYES);
        s_tft.drawPixel(mCx,     mY + 27, C_EYES);
        s_tft.drawPixel(mCx + 1, mY + 27, C_EYES);
        s_tft.drawPixel(mCx + 2, mY + 26, C_EYES);

        // ===== BODY (overalls) =====
        s_tft.fillRect(mCx - 10, mY + 30, 20, 18, C_OVERALL);
        // Right side shadow
        s_tft.fillRect(mCx + 8, mY + 30, 2, 18, C_OVR_DK);
        // Straps over shoulders
        s_tft.fillRect(mCx - 8, mY + 28, 3, 3, C_OVERALL);
        s_tft.fillRect(mCx + 5, mY + 28, 3, 3, C_OVERALL);
        // Gold buttons on straps
        s_tft.fillCircle(mCx - 7, mY + 31, 1, C_BUTTON);
        s_tft.fillCircle(mCx + 7, mY + 31, 1, C_BUTTON);
        // Front pocket
        s_tft.drawRect(mCx - 4, mY + 36, 8, 6, C_OVR_DK);
        s_tft.drawFastHLine(mCx - 4, mY + 38, 8, C_OVR_DK);

        // ===== LEGS + BOOTS =====
        s_tft.fillRect(mCx - 8, mY + 48, 6, 7, C_OVR_DK);
        s_tft.fillRect(mCx + 2, mY + 48, 6, 7, C_OVR_DK);
        // Boots (brown)
        s_tft.fillRect(mCx - 9, mY + 54, 8, 4, C_BOOT);
        s_tft.fillRect(mCx + 1, mY + 54, 8, 4, C_BOOT);

        // ===== LEFT ARM (idle, hangs down) =====
        s_tft.fillRect(mCx - 13, mY + 30, 4, 4, C_OVERALL);   // sleeve
        s_tft.fillRect(mCx - 13, mY + 34, 4, 10, C_SKIN);     // forearm

        // ===== RIGHT ARM + PICKAXE (animated) =====
        const uint32_t phase = (millis() / 140) & 0x3;
        int handDx, handDy, headDx, headDy;
        bool sparkOn = false;
        switch (phase) {
            case 0: handDx = 12; handDy = -10; headDx = 18; headDy = -22; break; // up
            case 1: handDx = 14; handDy =  -4; headDx = 22; headDy =  -8; break; // mid
            case 2: handDx = 15; handDy =   6; headDx = 26; headDy = +10;
                    sparkOn = true; break;                                       // impact
            case 3: handDx = 14; handDy =   1; headDx = 22; headDy =  -2; break; // recoil
        }
        const int handX = mCx + handDx;
        const int handY = mY + 36 + handDy;
        const int headX = mCx + headDx;
        const int headY = mY + 36 + headDy;

        // Sleeve + forearm
        s_tft.fillRect(mCx + 9, mY + 30, 4, 4, C_OVERALL);
        s_tft.drawLine(mCx + 12, mY + 35, handX, handY,     C_SKIN);
        s_tft.drawLine(mCx + 12, mY + 36, handX, handY + 1, C_SKIN);
        s_tft.drawLine(mCx + 11, mY + 35, handX - 1, handY, C_SKIN);

        // Pickaxe handle (3-pixel thick wood with highlight + shadow)
        s_tft.drawLine(handX,     handY,     headX,     headY,     C_WOOD);
        s_tft.drawLine(handX + 1, handY,     headX + 1, headY,     C_WOOD);
        s_tft.drawLine(handX,     handY + 1, headX,     headY + 1, C_WOOD_DK);
        s_tft.drawLine(handX,     handY - 1, headX,     headY - 1, 0xBC60);

        // Pickaxe head (silver wedge with detail)
        s_tft.fillTriangle(headX - 4, headY - 5,
                           headX + 7, headY,
                           headX - 4, headY + 5, C_METAL);
        s_tft.drawLine(headX - 4, headY - 5, headX - 4, headY + 5, C_METAL_DK);
        s_tft.drawLine(headX - 2, headY - 3, headX + 5, headY,     C_HAT_LITE);

        // Star-burst spark on impact
        if (sparkOn) {
            const int sx = headX + 8, sy = headY + 2;
            s_tft.drawLine(sx, sy,     sx + 6, sy - 5, C_SPARK);
            s_tft.drawLine(sx, sy,     sx + 8, sy,     C_SPARK);
            s_tft.drawLine(sx, sy,     sx + 6, sy + 5, C_SPARK);
            s_tft.drawLine(sx, sy,     sx + 3, sy - 7, C_SPARK);
            s_tft.drawLine(sx, sy,     sx + 3, sy + 7, C_SPARK);
            s_tft.fillCircle(sx + 3, sy, 2, C_HAT_LITE);
            // Floating particles
            s_tft.drawPixel(sx + 9, sy - 3, C_SPARK);
            s_tft.drawPixel(sx + 9, sy + 4, C_SPARK);
            s_tft.drawPixel(sx + 7, sy - 8, C_SPARK);
            s_tft.drawPixel(sx + 11, sy + 1, C_HAT_LITE);
        }
    }
    #endif

    // AmeriMine version badge - small, below VALID BLOCKS card (NMMiner-style)
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextColor(C_HR_YELLOW, COLOR_BG);
    s_tft.drawString("AmeriMine v1.0", blkX + blkW/2, 117, 1);

    drawCompactMiner(82, 38);

    // Stats list (right of mascot) - labels in cyan, values yellow
    constexpr int gridX = 132, gridY = 29, gridW = 182, gridH = 84;
    constexpr int cellGap = 4;
    constexpr int cellW = (gridW - cellGap) / 2;
    constexpr int cellH = (gridH - cellGap) / 2;
    char tplStr[16];
    snprintf(tplStr, sizeof(tplStr), "%lu", (unsigned long)data->templates);

    String diffStr = formatDifficulty(data->bestDifficulty);

    char shStr[16];
    snprintf(shStr, sizeof(shStr), "%lu/%lu",
             (unsigned long)data->sharesAccepted,
             (unsigned long)(data->sharesAccepted + data->sharesRejected));

    const char *netHr = strlen(data->networkHashrate) > 0 ? data->networkHashrate : "---";

    using IconFn = void(*)(int, int, uint16_t);
    auto drawMetricCell = [&](int col, int row, const char *label, const char *value,
                              uint16_t valueColor, IconFn icon) {
        int x = gridX + col * (cellW + cellGap);
        int y = gridY + row * (cellH + cellGap);
        s_tft.fillRoundRect(x, y, cellW, cellH, 3, C_CARD_BG);
        s_tft.drawRoundRect(x, y, cellW, cellH, 3, C_CARD_EDGE);
        // Procedural icon next to the label
        if (icon) icon(x + 4, y + 2, C_HR_YELLOW);
        drawFitString(label, x + 18, y + 8, cellW - 24, 1, ML_DATUM, C_BOTBAR_LBL, C_CARD_BG);
        drawFitString(value, x + cellW - 6, y + 25, cellW - 12, 2, MR_DATUM, valueColor, C_CARD_BG);
    };
    drawMetricCell(0, 0, "TPLS", tplStr,          COLOR_FG,     drawIconDownload);
    drawMetricCell(1, 0, "BDIF", diffStr.c_str(), C_HR_YELLOW,  drawIconTrophy);
    drawMetricCell(0, 1, "NET",  netHr,           COLOR_FG,     drawIconGlobe);
    drawMetricCell(1, 1, "SHRS", shStr,           COLOR_FG,     drawIconCheck);

    // ============ BIG YELLOW HASHRATE (70h) ============
    constexpr int hrTop = 118;
    constexpr int hrH   = 66;
    // (main area already cleared above - no need for second fillRect)

    char hrNum[16];
    formatHashrateNumber(data->hashRate, hrNum, sizeof(hrNum));
    const char *hrUnit = hashrateUnit(data->hashRate);

    // Hashrate divider + subtle "energy bar" highlight above the number
    s_tft.drawFastHLine(10, hrTop - 4, w - 20, 0x18E3);
    s_tft.drawFastHLine(40, hrTop - 6, w - 80, 0x4400);  // dim yellow glow line

    // Big yellow hashrate with drop-shadow for 3D depth
    if (s_renderReady) {
        const int len = (int)strlen(hrNum);
        const int fontSz = (len <= 5) ? 58 : 50;
        s_render.setFontSize(fontSz);
        s_render.setAlignment(Align::TopCenter);
        const int yTop = hrTop + (hrH - fontSz) / 2;

        // Drop shadow (dark amber) offset +3,+3
        s_render.setFontColor(0x4200, COLOR_BG);
        s_render.cdrawString(hrNum, 124, yTop + 3);
        // Main bright yellow on top
        s_render.setFontColor(C_HR_YELLOW, COLOR_BG);
        s_render.cdrawString(hrNum, 121, yTop);
    } else {
        s_tft.setTextDatum(MC_DATUM);
        s_tft.setTextColor(0x4200, COLOR_BG);
        s_tft.setTextSize(7);
        s_tft.drawString(hrNum, 124, hrTop + hrH/2 + 3, 1);
        s_tft.setTextColor(C_HR_YELLOW, COLOR_BG);
        s_tft.drawString(hrNum, 121, hrTop + hrH/2, 1);
    }
    // KH/s with subtle drop shadow too
    drawFitString(hrUnit, 260, hrTop + hrH / 2 + 4, 86, 4, MC_DATUM, 0x4200, COLOR_BG);
    drawFitString(hrUnit, 258, hrTop + hrH / 2 + 2, 86, 4, MC_DATUM, C_HR_YELLOW, COLOR_BG);

    // ============ BOTTOM BAR (50h) - 3 weighted cols (hash rate gets the most room) ============
    constexpr int bbY = 188;
    s_tft.fillRect(0, bbY, w, h - bbY, C_BOTBAR_BG);
    s_tft.drawFastHLine(0, bbY, w, C_DIVIDER);

    // Column boundaries (weighted: 110 / 70 / 140 = 320)
    const int col0_x = 0;     const int col0_w = 112;
    const int col1_x = 112;   const int col1_w = 58;
    const int col2_x = 170;   const int col2_w = 150;

    auto drawBotCell = [&](int colX, int colW2, const char *value, const char *label,
                           bool drawDividerRight) {
        int cx = colX + colW2 / 2;
        drawFitString(value, cx, bbY + 18, colW2 - 8, 4, MC_DATUM, C_BOTBAR_VAL, C_BOTBAR_BG);
        drawFitString(label, cx, bbY + 39, colW2 - 8, 1, MC_DATUM, C_BOTBAR_LBL, C_BOTBAR_BG);
        #if 0
        s_tft.setTextDatum(MC_DATUM);
        s_tft.setTextColor(C_BOTBAR_VAL, C_BOTBAR_BG);
        // Use font 2 (12px) instead of 4 - fits longer values without cropping
        s_tft.drawString(value, cx, bbY + 18, 4);
        s_tft.setTextColor(C_BOTBAR_LBL, C_BOTBAR_BG);
        s_tft.drawString(label, cx, bbY + 40, 1);
        #endif
        if (drawDividerRight) {
            s_tft.drawFastVLine(colX + colW2, bbY + 4, h - bbY - 8, C_DIVIDER);
        }
    };

    String bestStr = strlen(data->addressBestDiff) > 0
                       ? String(data->addressBestDiff)
                       : formatDifficulty(data->bestDifficulty);
    drawBotCell(col0_x, col0_w, bestStr.c_str(), "Best Difficulty", true);

    char wkBuf[8];
    if (data->poolWorkersTotal > 0) snprintf(wkBuf, sizeof(wkBuf), "%d", data->poolWorkersTotal);
    else                            snprintf(wkBuf, sizeof(wkBuf), "1");
    drawBotCell(col1_x, col1_w, wkBuf, "Workers", true);

    char hrFallback[24];
    if (strlen(data->poolHashrate) > 0) {
        drawBotCell(col2_x, col2_w, data->poolHashrate, "Pool Hash", false);
    } else {
        char nbuf[16];
        formatHashrateNumber(data->hashRate, nbuf, sizeof(nbuf));
        snprintf(hrFallback, sizeof(hrFallback), "%s %s", nbuf, hashrateUnit(data->hashRate));
        drawBotCell(col2_x, col2_w, hrFallback, "Miner Hash", false);
    }
}
#endif  // end of legacy mining-screen body wrapper

#if 0  // legacy dual-orientation layout disabled - kept commented for reference
static void drawMiningScreen_legacy(const display_data_t *data) {
    const int w = display_get_width();
    const int h = display_get_height();
    const bool isPortrait = display_is_portrait();

    String tplStr  = String(data->templates);
    String diffStr = formatDifficulty(data->bestDifficulty);
    String shStr   = String(data->blocks32);
    String vbStr   = String(data->blocksFound);
    String upStr   = formatUptime(data->uptimeSeconds);

    if (isPortrait) {
        // ============== PORTRAIT 240x320 ==============
        // Hashrate panel (full width, top)
        const int hrX = 4, hrY = HEADER_HEIGHT + 4;
        const int hrW = w - 8, hrH = 96;
        drawVerticalGradient(hrX, hrY, hrW, hrH, COLOR_SPARK1, COLOR_SPARK2);
        s_tft.drawRoundRect(hrX, hrY, hrW, hrH, 5, COLOR_ACCENT);

        drawBigHashrate(w / 2, hrY + hrH / 2 - 10, 56, data->hashRate);

        s_tft.setTextSize(2);
        s_tft.setTextColor(COLOR_BG, COLOR_SPARK2);
        const char *u = hashrateUnit(data->hashRate);
        int uW = (int)strlen(u) * 12;
        s_tft.setCursor(w/2 - uW/2, hrY + hrH - 22);
        s_tft.print(u);

        // 2x2 stats grid
        const int sgY = hrY + hrH + 6;
        const int cellW = (w - 12) / 2;
        const int cellH = 60;
        drawStatCell(4,             sgY,            cellW, cellH, "BLOCK TEMPLATES",  tplStr,  COLOR_SPARK1);
        drawStatCell(8 + cellW,     sgY,            cellW, cellH, "BEST DIFFICULTY",  diffStr, COLOR_FG);
        drawStatCell(4,             sgY + cellH+4,  cellW, cellH, "32-BIT SHARES",    shStr,   COLOR_FG);
        drawStatCell(8 + cellW,     sgY + cellH+4,  cellW, cellH, "VALID BLOCKS",     vbStr,   COLOR_SUCCESS);

        // Uptime row
        const int upY = sgY + 2*cellH + 12;
        s_tft.setTextSize(1);
        s_tft.setTextColor(COLOR_DIM);
        s_tft.setCursor(8, upY);
        s_tft.print("UPTIME");
        s_tft.setTextSize(2);
        s_tft.setTextColor(COLOR_FG);
        int upW = (int)upStr.length() * 12;
        s_tft.setCursor(w - upW - 8, upY - 4);
        s_tft.print(upStr);

        // Pool footer (deep emerald gradient)
        const int pfY = h - 60;
        drawVerticalGradient(0, pfY, w, 60, COLOR_SPARK2, COLOR_BG);
        s_tft.drawFastHLine(0, pfY, w, COLOR_ACCENT);

        // Pool name
        const char *pn = data->poolName ? data->poolName : "Disconnected";
        s_tft.setTextSize(2);
        uint16_t poolColor = data->poolConnected ? COLOR_FG : COLOR_ERROR;
        s_tft.setTextColor(poolColor);
        int pnW = (int)strlen(pn) * 12;
        s_tft.setCursor((w - pnW) / 2, pfY + 4);
        s_tft.print(pn);

        // Stats row: Workers | Total HR | Best Diff
        s_tft.setTextSize(1);
        const int rowY = pfY + 28;
        // Workers
        s_tft.setTextColor(COLOR_DIM); s_tft.setCursor(8, rowY); s_tft.print("WORKERS");
        s_tft.setTextColor(COLOR_SPARK1); s_tft.setCursor(8, rowY + 12);
        s_tft.print(data->poolWorkersTotal > 0 ? String(data->poolWorkersTotal) : "---");
        // Total HR
        s_tft.setTextColor(COLOR_DIM); s_tft.setCursor(w/2 - 22, rowY); s_tft.print("TOTAL HR");
        s_tft.setTextColor(COLOR_FG); s_tft.setCursor(w/2 - 22, rowY + 12);
        s_tft.print(strlen(data->poolHashrate) > 0 ? data->poolHashrate : "---");
        // Best Diff
        s_tft.setTextColor(COLOR_DIM); s_tft.setCursor(w - 70, rowY); s_tft.print("BEST DIFF");
        s_tft.setTextColor(COLOR_FG); s_tft.setCursor(w - 70, rowY + 12);
        s_tft.print(strlen(data->addressBestDiff) > 0 ? data->addressBestDiff : "---");
    } else {
        // ============== LANDSCAPE 320x240 ==============
        // Hashrate panel (left half)
        const int hrX = 4, hrY = HEADER_HEIGHT + 4;
        const int hrW = (w * 5) / 8 - 6;     // ~194 px
        const int hrH = h - HEADER_HEIGHT - 60 - 8;
        drawVerticalGradient(hrX, hrY, hrW, hrH, COLOR_SPARK1, COLOR_SPARK2);
        s_tft.drawRoundRect(hrX, hrY, hrW, hrH, 5, COLOR_ACCENT);

        drawBigHashrate(hrX + hrW/2, hrY + hrH/2 - 8, 60, data->hashRate);

        s_tft.setTextSize(2);
        s_tft.setTextColor(COLOR_BG, COLOR_SPARK2);
        const char *u = hashrateUnit(data->hashRate);
        int uW = (int)strlen(u) * 12;
        s_tft.setCursor(hrX + hrW/2 - uW/2, hrY + hrH - 22);
        s_tft.print(u);

        // Stats column (right side)
        const int scX = hrX + hrW + 4;
        const int scW = w - scX - 4;
        const int scYStart = hrY;
        const int cellH = (hrH - 6) / 4;
        drawStatCell(scX, scYStart + 0*(cellH+2),     scW, cellH, "BLOCK TPLS",   tplStr,  COLOR_SPARK1);
        drawStatCell(scX, scYStart + 1*(cellH+2),     scW, cellH, "BEST DIFF",    diffStr, COLOR_FG);
        drawStatCell(scX, scYStart + 2*(cellH+2),     scW, cellH, "32B SHARES",   shStr,   COLOR_FG);
        drawStatCell(scX, scYStart + 3*(cellH+2),     scW, cellH, "VALID BLKS",   vbStr,   COLOR_SUCCESS);

        // Pool footer
        const int pfY = hrY + hrH + 4;
        const int pfH = h - pfY;
        drawVerticalGradient(0, pfY, w, pfH, COLOR_SPARK2, COLOR_BG);
        s_tft.drawFastHLine(0, pfY, w, COLOR_ACCENT);

        // Pool name + uptime
        const char *pn = data->poolName ? data->poolName : "Disconnected";
        s_tft.setTextSize(2);
        uint16_t poolColor = data->poolConnected ? COLOR_FG : COLOR_ERROR;
        s_tft.setTextColor(poolColor);
        s_tft.setCursor(8, pfY + 4);
        s_tft.print(pn);

        // Uptime on right
        s_tft.setTextSize(1);
        s_tft.setTextColor(COLOR_DIM);
        s_tft.setCursor(w - 90, pfY + 4);
        s_tft.print("UPTIME");
        s_tft.setTextColor(COLOR_FG);
        s_tft.setTextSize(2);
        int uW2 = (int)upStr.length() * 12;
        s_tft.setCursor(w - uW2 - 8, pfY + 16);
        s_tft.print(upStr);

        // Stats row
        s_tft.setTextSize(1);
        const int rowY = pfY + 38;
        s_tft.setTextColor(COLOR_DIM); s_tft.setCursor(8, rowY); s_tft.print("WORKERS");
        s_tft.setTextColor(COLOR_SPARK1); s_tft.setCursor(8, rowY + 10);
        s_tft.print(data->poolWorkersTotal > 0 ? String(data->poolWorkersTotal) : "---");

        s_tft.setTextColor(COLOR_DIM); s_tft.setCursor(80, rowY); s_tft.print("TOTAL HR");
        s_tft.setTextColor(COLOR_FG); s_tft.setCursor(80, rowY + 10);
        s_tft.print(strlen(data->poolHashrate) > 0 ? data->poolHashrate : "---");

        s_tft.setTextColor(COLOR_DIM); s_tft.setCursor(170, rowY); s_tft.print("BEST DIFF");
        s_tft.setTextColor(COLOR_FG); s_tft.setCursor(170, rowY + 10);
        s_tft.print(strlen(data->addressBestDiff) > 0 ? data->addressBestDiff : "---");

        s_tft.setTextColor(COLOR_DIM); s_tft.setCursor(w - 60, rowY); s_tft.print("SHARES");
        s_tft.setTextColor(COLOR_FG); s_tft.setCursor(w - 60, rowY + 10);
        s_tft.print(String(data->sharesAccepted));
    }
}
#endif  // legacy

static void drawStatsScreen(const display_data_t *data) {
    int w = display_get_width();
    int y = HEADER_HEIGHT + 8;

    // BTC Price panel
    s_tft.fillRoundRect(MARGIN - 4, y - 4, w - 2*MARGIN + 8, 38, 4, COLOR_PANEL);
    s_tft.drawRoundRect(MARGIN - 4, y - 4, w - 2*MARGIN + 8, 38, 4, COLOR_SPARK1);

    s_tft.setTextSize(2);
    s_tft.setCursor(MARGIN + 4, y + 6);
    s_tft.setTextColor(COLOR_SPARK1);
    if (data->btcPrice > 0) {
        s_tft.print("$");
        s_tft.print(String(data->btcPrice, 0));
    } else {
        s_tft.setTextColor(COLOR_DIM);
        s_tft.print("Loading...");
    }

    // Block height on right
    s_tft.setTextSize(1);
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(w - 100, y + 4);
    s_tft.print("Block");
    s_tft.setTextColor(COLOR_FG);
    s_tft.setCursor(w - 100, y + 16);
    s_tft.print(data->blockHeight > 0 ? String(data->blockHeight) : "---");

    y += 44;

    // Network stats panel
    s_tft.fillRoundRect(MARGIN - 4, y, w - 2*MARGIN + 8, 60, 4, COLOR_PANEL);

    y += 6;
    s_tft.setTextSize(1);

    // Network hashrate
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(MARGIN + 2, y);
    s_tft.print("Network: ");
    s_tft.setTextColor(COLOR_FG);
    s_tft.print(strlen(data->networkHashrate) > 0 ? data->networkHashrate : "---");

    // Fee on right
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(w - 90, y);
    s_tft.print("Fee: ");
    s_tft.setTextColor(COLOR_SPARK2);
    s_tft.print(data->halfHourFee > 0 ? String(data->halfHourFee) + " sat" : "---");

    y += 16;

    // Difficulty
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(MARGIN + 2, y);
    s_tft.print("Difficulty: ");
    s_tft.setTextColor(COLOR_FG);
    s_tft.print(strlen(data->networkDifficulty) > 0 ? data->networkDifficulty : "---");

    y += 32;

    // Your mining panel
    s_tft.fillRoundRect(MARGIN - 4, y, w - 2*MARGIN + 8, 55, 4, COLOR_PANEL);
    s_tft.drawRoundRect(MARGIN - 4, y, w - 2*MARGIN + 8, 55, 4, COLOR_ACCENT);

    y += 6;

    s_tft.setTextColor(COLOR_ACCENT);
    s_tft.setCursor(MARGIN + 2, y);
    s_tft.print("Your Mining");

    // Pool workers
    if (data->poolWorkersTotal > 0) {
        s_tft.setTextColor(COLOR_SPARK1);
        s_tft.setCursor(w - 90, y);
        s_tft.print(String(data->poolWorkersTotal) + " on pool");
    }

    y += 14;

    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(MARGIN + 2, y);
    s_tft.print("Rate: ");
    s_tft.setTextColor(COLOR_FG);
    s_tft.print(formatHashrate(data->hashRate));

    y += 14;

    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(MARGIN + 2, y);
    s_tft.print("Best: ");
    s_tft.setTextColor(COLOR_SPARK1);
    s_tft.print(formatDifficulty(data->bestDifficulty));

    // Shares on right
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(w - 90, y);
    s_tft.print("Shares: ");
    s_tft.setTextColor(COLOR_FG);
    s_tft.print(String(data->sharesAccepted));

    drawBottomStatusBar(data);
}

// Phase 3 P3.5 — Burn-in stats screen.
//
// Aggregates lifetime mining counters (from the legacy "amerimine" NVS
// namespace via nvs_stats_get()) with the new operational counters (from
// "am_stats" via am_ops_stats_get()) and lays them out in a compact
// landscape-friendly grid for pre-shipping verification.
//
// Reset gesture: long-press the BOOT button while this screen is showing.
// onButtonLongPressStart() routes to a 5-second countdown that calls
// am_ops_stats_factory_reset() (instead of the usual full-device factory
// reset). Releasing the button cancels.
static void drawBurnInScreen(const display_data_t *data) {
    s_tft.fillScreen(COLOR_BG);
    const int w = s_tft.width();   // 320
    const int h = s_tft.height();  // 240

    constexpr uint16_t C_HDR_BG    = 0x10A4;
    constexpr uint16_t C_RIM_GOLD  = 0xAD60;
    constexpr uint16_t C_LABEL     = 0x8DD7;
    constexpr uint16_t C_VALUE     = 0xFFFF;
    constexpr uint16_t C_HIGHLIGHT = 0xFFE0;
    constexpr uint16_t C_OK        = 0x07E0;
    constexpr uint16_t C_WARN      = 0xFE00;

    // Header
    s_tft.fillRect(0, 0, w, 22, C_HDR_BG);
    s_tft.drawFastHLine(0, 21, w, C_RIM_GOLD);
    s_tft.setTextDatum(ML_DATUM);
    s_tft.setTextColor(C_HIGHLIGHT, C_HDR_BG);
    s_tft.drawString("BURN-IN STATS", 8, 11, 2);
    s_tft.setTextDatum(MR_DATUM);
    s_tft.setTextColor(C_LABEL, C_HDR_BG);
    {
        char hdrVer[32];
        snprintf(hdrVer, sizeof(hdrVer), "AmeriMine %s", AUTO_VERSION);
        s_tft.drawString(hdrVer, w - 8, 11, 1);
    }

    mining_persistence_t *lifetime = nvs_stats_get();
    am_ops_stats_t       *ops      = am_ops_stats_get();

    // Local session stats — folded into lifetime totals for display
    extern volatile uint64_t s_core0Hashes;  // not used here; declared in miner.cpp
    (void)s_core0Hashes;

    // Layout constants
    const int rowH    = 17;
    const int labelX  = 8;
    const int valueX  = 140;
    int y = 28;

    auto row = [&](const char *label, const char *value, uint16_t valColor) {
        s_tft.setTextDatum(ML_DATUM);
        s_tft.setTextColor(C_LABEL, COLOR_BG);
        s_tft.drawString(label, labelX, y, 1);
        s_tft.setTextColor(valColor, COLOR_BG);
        s_tft.drawString(value, valueX, y, 1);
        y += rowH;
    };

    char buf[48];

    // Row: Lifetime uptime  ("3d 12h 45m" / "12h 45m" / "45m 12s")
    {
        uint32_t total = lifetime->totalUptimeSeconds + data->uptimeSeconds;
        uint32_t d = total / 86400;
        uint32_t hh = (total % 86400) / 3600;
        uint32_t mm = (total % 3600) / 60;
        uint32_t ss = total % 60;
        if (d > 0)       snprintf(buf, sizeof(buf), "%lud %02luh %02lum",
                                  (unsigned long)d, (unsigned long)hh, (unsigned long)mm);
        else if (hh > 0) snprintf(buf, sizeof(buf), "%luh %02lum %02lus",
                                  (unsigned long)hh, (unsigned long)mm, (unsigned long)ss);
        else             snprintf(buf, sizeof(buf), "%lum %02lus",
                                  (unsigned long)mm, (unsigned long)ss);
        row("Lifetime Uptime:", buf, C_VALUE);
    }

    // Row: Reboots (and watchdog recoveries)
    snprintf(buf, sizeof(buf), "%u  (wdt: %u)",
             ops->totalReboots, ops->totalWatchdogRecoveries);
    row("Total Reboots:", buf, ops->totalWatchdogRecoveries > 0 ? C_WARN : C_VALUE);

    // Row: Total hashes with K/M/G/T suffix
    {
        double th = (double)(lifetime->lifetimeHashes + data->totalHashes);
        if      (th >= 1e12) snprintf(buf, sizeof(buf), "%.3f T", th / 1e12);
        else if (th >= 1e9)  snprintf(buf, sizeof(buf), "%.3f G", th / 1e9);
        else if (th >= 1e6)  snprintf(buf, sizeof(buf), "%.2f M", th / 1e6);
        else if (th >= 1e3)  snprintf(buf, sizeof(buf), "%.1f K", th / 1e3);
        else                 snprintf(buf, sizeof(buf), "%.0f",   th);
        row("Total Hashes:", buf, C_HIGHLIGHT);
    }

    // Row: Shares acc/rej and accept percentage
    {
        uint32_t acc = lifetime->lifetimeAccepted + data->sharesAccepted;
        uint32_t rej = lifetime->lifetimeRejected + data->sharesRejected;
        uint32_t tot = acc + rej;
        float pct = tot > 0 ? (100.0f * acc / tot) : 100.0f;
        snprintf(buf, sizeof(buf), "%lu acc / %lu rej (%.1f%%)",
                 (unsigned long)acc, (unsigned long)rej, pct);
        row("Total Shares:", buf, pct >= 95.0f ? C_OK :
                                  (pct >= 80.0f ? C_WARN : COLOR_ERROR));
    }

    // Row: Best difficulty ever
    {
        double bd = lifetime->bestDifficultyEver;
        if      (bd >= 1e9) snprintf(buf, sizeof(buf), "%.3f G", bd / 1e9);
        else if (bd >= 1e6) snprintf(buf, sizeof(buf), "%.3f M", bd / 1e6);
        else if (bd >= 1e3) snprintf(buf, sizeof(buf), "%.2f K", bd / 1e3);
        else                snprintf(buf, sizeof(buf), "%.4f",   bd);
        row("Best Difficulty:", buf, C_HIGHLIGHT);
    }

    // Row: Max temp seen, C and F
    {
        if (ops->maxTempCelsiusSeen > 0) {
            int c = ops->maxTempCelsiusSeen;
            int f = (int)(c * 1.8f + 32.0f);
            snprintf(buf, sizeof(buf), "%dC / %dF", c, f);
            uint16_t color = (c >= 70) ? COLOR_ERROR :
                             (c >= 55) ? C_WARN : C_OK;
            row("Max Temp Seen:", buf, color);
        } else {
            row("Max Temp Seen:", "(none recorded)", C_LABEL);
        }
    }

    // Row: WiFi disconnects + Pool switches (two stats on one line)
    snprintf(buf, sizeof(buf), "WiFi DC: %u   Pool SW: %u",
             ops->totalWifiDisconnects, ops->totalPoolSwitches);
    row("Connectivity:", buf, C_VALUE);

    // Row: First boot (timestamp -> YYYY-MM-DD HH:MM if available)
    {
        if (ops->firstBootTimestamp != 0) {
            time_t t = (time_t)ops->firstBootTimestamp;
            struct tm tmInfo;
            localtime_r(&t, &tmInfo);
            snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d",
                     tmInfo.tm_year + 1900, tmInfo.tm_mon + 1, tmInfo.tm_mday,
                     tmInfo.tm_hour, tmInfo.tm_min);
            row("First Boot:", buf, C_VALUE);
        } else {
            row("First Boot:", "(NTP not yet ready)", C_LABEL);
        }
    }

    // Row: Last crash reason (or "none")
    {
        const char *reason = ops->lastCrashReason[0] ? ops->lastCrashReason : "none";
        const bool benign = (reason == nullptr) || strcmp(reason, "none") == 0;
        row("Last Crash:", reason, benign ? C_OK : C_WARN);
    }

    // Footer: hint about reset
    s_tft.fillRect(0, h - 24, w, 24, 0x0841);
    s_tft.drawFastHLine(0, h - 24, w, C_RIM_GOLD);
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextColor(C_LABEL, 0x0841);
    s_tft.drawString("Hold BOOT 5s to RESET STATS (single-click cycles screens)",
                     w / 2, h - 12, 1);
}

// Phase 6 — About screen. Required by GPL-3.0 §5(d): an interactive
// program must display "Appropriate Legal Notices" (copyright + license +
// no-warranty + how to view full license). This is that screen.
//
// Also serves as the "marketing badge" — buyer can show off the brand,
// see the version they're on, scan the repo QR for source code, etc.
static void drawAboutScreen(const display_data_t *data) {
    s_tft.fillScreen(COLOR_BG);
    const int w = s_tft.width();
    const int h = s_tft.height();

    constexpr uint16_t C_HDR_BG  = 0x10A4;
    constexpr uint16_t C_RIM     = 0xAD60;
    constexpr uint16_t C_LABEL_C = 0x8DD7;
    constexpr uint16_t C_VALUE_C = 0xFFFF;
    constexpr uint16_t C_BLUE    = 0x4C9F;

    // Header band
    s_tft.fillRect(0, 0, w, 22, C_HDR_BG);
    s_tft.drawFastHLine(0, 21, w, C_RIM);
    s_tft.setTextDatum(ML_DATUM);
    s_tft.setTextColor(C_BLUE, C_HDR_BG);
    s_tft.drawString("ABOUT", 8, 11, 2);
    s_tft.setTextDatum(MR_DATUM);
    s_tft.setTextColor(C_LABEL_C, C_HDR_BG);
    {
        char hdrVer[24];
        snprintf(hdrVer, sizeof(hdrVer), "AmeriMine %s", AUTO_VERSION);
        s_tft.drawString(hdrVer, w - 8, 11, 1);
    }

    // Brand mark on the left side, small
    display_draw_amerimine_logo(&s_tft, 56, h/2 + 8, 60);

    // Info column on the right
    const int colX = 124;
    int y = 36;

    auto row = [&](const char *label, const char *value) {
        s_tft.setTextDatum(ML_DATUM);
        s_tft.setTextColor(C_LABEL_C, COLOR_BG);
        s_tft.drawString(label, colX, y, 1);
        s_tft.setTextColor(C_VALUE_C, COLOR_BG);
        s_tft.drawString(value, colX, y + 11, 2);
        y += 28;
    };

    // Build date — uses __DATE__ macro
    row("FIRMWARE", AUTO_VERSION);
    row("BUILD",    __DATE__);

    // MAC suffix as the "serial number"
    char macStr[16];
    {
        uint8_t mac[6];
        WiFi.macAddress(mac);
        snprintf(macStr, sizeof(macStr), "%02X%02X%02X",
                 mac[3], mac[4], mac[5]);
    }
    row("SERIAL",   macStr);

    // IP
    row("IP",       (data->ipAddress && data->ipAddress[0]) ? data->ipAddress : "(no link)");

    // License + repo footer band
    s_tft.fillRect(0, h - 50, w, 50, 0x0841);
    s_tft.drawFastHLine(0, h - 50, w, C_RIM);
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextColor(C_BLUE, 0x0841);
    s_tft.drawString("Open Source - GPL-3.0", w/2, h - 38, 2);
    s_tft.setTextColor(C_LABEL_C, 0x0841);
    s_tft.drawString("github.com/ameriuse/amerimine", w/2, h - 20, 1);
    s_tft.drawString("Built by Ameriuse",             w/2, h - 8,  1);
}

static void drawClockScreen(const display_data_t *data) {
    int w = display_get_width();
    int h = display_get_height();

    // Get current time
    struct tm timeinfo;
    if (!getLocalTime(&timeinfo)) {
        s_tft.setTextColor(COLOR_DIM);
        s_tft.setTextSize(2);
        s_tft.setCursor(w / 2 - 60, h / 2 - 10);
        s_tft.print("No Time");
        return;
    }

    // Time panel
    int y = HEADER_HEIGHT + 20;
    s_tft.fillRoundRect(MARGIN - 4, y - 4, w - 2*MARGIN + 8, 60, 6, COLOR_PANEL);
    s_tft.drawRoundRect(MARGIN - 4, y - 4, w - 2*MARGIN + 8, 60, 6, COLOR_ACCENT);

    // Large time display
    char timeStr[16];
    strftime(timeStr, sizeof(timeStr), "%H:%M:%S", &timeinfo);

    int timeW = 220;
    int timeH = 36;
    s_sprite.createSprite(timeW, timeH);
    s_sprite.fillSprite(COLOR_PANEL);
    s_sprite.setTextColor(COLOR_ACCENT, COLOR_PANEL);
    s_sprite.setTextSize(4);
    // Center text in sprite
    int textW = s_sprite.textWidth(timeStr);
    s_sprite.setCursor((timeW - textW) / 2, 4);
    s_sprite.print(timeStr);
    
    // Push centered on screen
    s_sprite.pushSprite(w / 2 - timeW / 2, y + 6);
    s_sprite.deleteSprite();

    y += 70;

    // Date - clear area first to prevent superimposition
    char dateStr[32];
    strftime(dateStr, sizeof(dateStr), "%a, %b %d %Y", &timeinfo);

    int dateW = w - 2*MARGIN;
    s_tft.fillRect(MARGIN - 4, y, dateW + 8, 20, COLOR_BG);

    s_tft.setTextColor(COLOR_FG);
    s_tft.setTextSize(2);
    s_tft.setCursor(w / 2 - 90, y);
    s_tft.print(dateStr);

    // Mining summary panel at bottom
    y = h - (display_is_portrait() ? 90 : 55);
    s_tft.fillRoundRect(MARGIN - 4, y, w - 2*MARGIN + 8, 50, 4, COLOR_PANEL);

    y += 8;
    s_tft.setTextSize(1);

    // Hashrate
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(MARGIN + 2, y);
    s_tft.print("Hash: ");
    s_tft.setTextColor(COLOR_ACCENT);
    s_tft.print(formatHashrate(data->hashRate));

    // BTC price on right
    if (data->btcPrice > 0) {
        s_tft.setTextColor(COLOR_SPARK1);
        s_tft.setCursor(w - 85, y);
        s_tft.print("$");
        s_tft.print(String(data->btcPrice, 0));
    }

    y += 16;

    // Shares
    s_tft.setTextColor(COLOR_DIM);
    s_tft.setCursor(MARGIN + 2, y);
    s_tft.print("Shares: ");
    s_tft.setTextColor(COLOR_FG);
    s_tft.print(String(data->sharesAccepted));

    // Block height on right
    if (data->blockHeight > 0) {
        s_tft.setTextColor(COLOR_DIM);
        s_tft.setCursor(w - 85, y);
        s_tft.print("Blk ");
        s_tft.setTextColor(COLOR_FG);
        s_tft.print(String(data->blockHeight));
    }

    drawBottomStatusBar(data);
}

// ============================================================
// Public API
// ============================================================

TFT_eSPI* display_get_tft() {
    return &s_tft;
}

static volatile bool s_modalPaused = false;

void display_set_modal_pause(bool paused) {
    s_modalPaused = paused;
    if (!paused) {
        // Resume: restore landscape orientation (modal screens use portrait)
        // and force a full redraw so mining UI repaints over modal pixels.
        s_rotation = 1;
        s_tft.setRotation(1);
        s_needsRedraw = true;
    }
}

bool display_is_modal_paused() {
    return s_modalPaused;
}

void display_init(uint8_t rotation, uint8_t brightness) {
    Serial.printf("[DISPLAY] Init with rotation=%d, brightness=%d\n", rotation, brightness);

    // Enable 5V power for T-Display S3 (required before display init)
    #ifdef PIN_ENABLE5V
        pinMode(PIN_ENABLE5V, OUTPUT);
        digitalWrite(PIN_ENABLE5V, HIGH);
        delay(10);  // Allow power to stabilize
    #endif

    // Initialize TFT
    s_tft.init();
    s_rotation = rotation;
    s_tft.setRotation(rotation);
    // CYD panel boots with internal inversion ON (TFT_INVERSION_ON=1 build flag),
    // which makes fillScreen(0x0000) light up WHITE — the boot splash would
    // otherwise show with a glaring white background until display_set_inverted
    // ran from main.cpp setup(). Force the brand's dark-theme polarity here so
    // the splash matches the rest of the UI from the very first frame.
    s_tft.invertDisplay(false);
    s_tft.fillScreen(COLOR_BG);

    // Load DigitalNumbers font for big hashrate display
    s_render.setDrawer(s_tft);
    if (s_render.loadFont(DigitalNumbers, sizeof(DigitalNumbers)) == 0) {
        s_renderReady = true;
        Serial.println("[DISPLAY] DigitalNumbers font loaded");
    } else {
        Serial.println("[DISPLAY] DigitalNumbers font load FAILED, falling back to default font");
    }

    // Touch controller disabled - see memory bank for implementation issues
    // #if defined(ESP32_2432S028)
    //     s_touchSpi.begin(TOUCH_CLK_PIN, TOUCH_MISO_PIN, TOUCH_MOSI_PIN);
    //     s_touch.begin(s_touchSpi);
    //     s_touch.setRotation(rotation);
    // #endif

    // Initialize backlight PWM
    #ifdef LCD_BL_PIN
        ledcSetup(LEDC_CHANNEL, LEDC_FREQ, LEDC_RESOLUTION);
        ledcAttachPin(LCD_BL_PIN, LEDC_CHANNEL);
    #endif

    s_brightness = brightness;
    setBacklight(brightness);

    // ============================================================
    // Boot splash — AmeriMine brand, dark navy gradient, typography-led
    // ============================================================
    constexpr uint16_t C_SPLASH_TOP = 0x0009;   // very dark navy
    constexpr uint16_t C_SPLASH_BOT = 0x0000;   // pure black
    constexpr uint16_t C_BRAND_BLUE = 0x4C9F;   // logo arrow blue
    constexpr uint16_t C_TAGLINE    = 0x9D17;   // muted slate
    // Use whichever rotation was passed; the splash works in portrait or landscape.
    const int w = s_tft.width();
    const int h = s_tft.height();
    drawVerticalGradient(0, 0, w, h, C_SPLASH_TOP, C_SPLASH_BOT);

    // Logo at top-center, occupying ~35% of vertical space.
    const int logoSize = (h <= 240) ? 80 : 110;
    display_draw_amerimine_logo(&s_tft, w / 2, logoSize / 2 + 24, logoSize);

    // Wordmark — large, bold, centred. Two-tone "Ameri" + "Mine" for visual
    // anchor on the "MINE" suffix (matches the brand pun).
    const int wordY = logoSize + 50;
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextSize(3);
    s_tft.setTextColor(0xFFFF, COLOR_BG);
    // textWidth is unreliable across font sizes — hand-tune offsets.
    // "Ameri" ~ 90px @ size 3 ; "Mine" ~ 72px @ size 3 ; total ~162px.
    const int wordW = 162;
    const int wordX = (w - wordW) / 2;
    s_tft.setCursor(wordX, wordY);
    s_tft.setTextColor(0xFFFF, COLOR_BG);   s_tft.print("Ameri");
    s_tft.setTextColor(C_BRAND_BLUE, COLOR_BG); s_tft.print("Mine");

    // Version line below the wordmark.
    s_tft.setTextSize(1);
    s_tft.setTextColor(C_TAGLINE, COLOR_BG);
    s_tft.setTextDatum(MC_DATUM);
    s_tft.drawString(AUTO_VERSION, w / 2, wordY + 36, 2);

    // Tagline at the bottom — concise, professional.
    if (h >= 240) {
        s_tft.setTextColor(C_TAGLINE, COLOR_BG);
        s_tft.drawString("BITCOIN LOTTERY MINER", w / 2, h - 36, 1);
        s_tft.setTextColor(0x528A, COLOR_BG);
        s_tft.drawString("built by Ameriuse", w / 2, h - 22, 1);
    }

    delay(2000);

    s_needsRedraw = true;
    Serial.println("[DISPLAY] Initialized");
}

void display_set_backlight_off() {
    if (!s_backlightOff) {
        setBacklight(0);
        s_backlightOff = true;
    }
}

void display_set_backlight_on() {
    if (s_backlightOff) {
        setBacklight(s_brightness);
        s_backlightOff = false;
        s_needsRedraw = true;
    }
}

bool display_is_backlight_off() {
    return s_backlightOff;
}

void display_update(const display_data_t *data) {
    if (!data) return;

    // Skip rendering when backlight is off (save CPU)
    if (s_backlightOff) return;

    // Phase 3 P3.3: expire pool-switch overlay BEFORE the modal-pause early
    // return, otherwise the overlay would never clear (modalPaused is true
    // while the overlay is up, so we'd skip the rest of update — including
    // this expiry check).
    if (s_poolSwitchOverlayUntilMs != 0 &&
        (int32_t)(millis() - s_poolSwitchOverlayUntilMs) >= 0) {
        s_poolSwitchOverlayUntilMs = 0;
        s_modalPaused = false;
        s_needsRedraw = true;   // force the mining screen to repaint clean
    }

    // Skip while a modal (settings menu / on-device setup) owns the display
    if (s_modalPaused) return;

    // Check if anything changed
    bool dataChanged = (data->totalHashes != s_lastData.totalHashes) ||
        (abs(data->hashRate - s_lastData.hashRate) > 100) ||
        (data->sharesAccepted != s_lastData.sharesAccepted);

    bool statusChanged = (data->poolConnected != s_lastData.poolConnected) ||
        (data->wifiConnected != s_lastData.wifiConnected);

    if (!s_needsRedraw && !dataChanged && !statusChanged) return;

    // Full screen clear only on screen change
    if (s_needsRedraw) {
        s_tft.fillScreen(COLOR_BG);
    }

    // Header: redraw on screen change or status change.
    // SKIPPED for SCREEN_MINING — the Premium Glass mining screen has its own
    // self-contained topbar (temp+clock+uptime+wifi+ping+$BTC) and footer; the
    // legacy header used to overlay duplicate "AmeriMine V2 79C ●dots" content
    // on top of it.
    if ((s_needsRedraw || statusChanged) && s_currentScreen != SCREEN_MINING) {
        drawHeader(data);
    }

    // Content: redraw on any change
    // Each screen's panels use fillRoundRect to clear their areas
    switch (s_currentScreen) {
        case SCREEN_MINING:
            drawMiningScreen(data);
            break;
        case SCREEN_STATS:
            drawStatsScreen(data);
            break;
        case SCREEN_CLOCK:
            drawClockScreen(data);
            break;
        case SCREEN_BURNIN:
            // Phase 3 P3.5: only redraw on screen change or status change.
            // The values shown change at most once per minute (ops-stats
            // heartbeat), so repainting it every monitor tick would just
            // waste cycles.
            if (s_needsRedraw || statusChanged) {
                drawBurnInScreen(data);
            }
            break;
        case SCREEN_ABOUT:
            // Phase 6: static About screen — only repaint on full redraw.
            if (s_needsRedraw) {
                drawAboutScreen(data);
            }
            break;
        default:
            drawMiningScreen(data);
            break;
    }

    // Save last data
    memcpy(&s_lastData, data, sizeof(display_data_t));
    s_needsRedraw = false;
}

void display_set_brightness(uint8_t brightness) {
    s_brightness = brightness > 100 ? 100 : brightness;
    setBacklight(s_brightness);
}

void display_set_screen(uint8_t screen) {
    if (screen != s_currentScreen) {
        s_currentScreen = screen;
        s_needsRedraw = true;
    }
}

uint8_t display_get_screen() {
    return s_currentScreen;
}

void display_next_screen() {
    // Phase 3 P3.5: cycle now includes SCREEN_BURNIN. Order is
    //   Mining -> Stats -> Clock -> BurnIn -> Mining
    s_currentScreen = (s_currentScreen + 1) % SCREEN_USER_COUNT;
    s_needsRedraw = true;
}

void display_redraw() {
    s_needsRedraw = true;
}

uint8_t display_flip_rotation() {
    // Cycle all 4 rotations: 0->1->2->3->0
    s_rotation = (s_rotation + 1) % 4;
    s_tft.setRotation(s_rotation);
    s_tft.fillScreen(COLOR_BG);
    s_needsRedraw = true;
    Serial.printf("[DISPLAY] Screen rotated, rotation=%d\n", s_rotation);
    return s_rotation;
}

void display_set_rotation(uint8_t rotation) {
    if (rotation > 3) rotation = 0;
    s_rotation = rotation;
    s_tft.setRotation(s_rotation);
    s_tft.fillScreen(COLOR_BG);
    s_needsRedraw = true;
    Serial.printf("[DISPLAY] Rotation set to %d\n", s_rotation);
}

void display_set_inverted(bool inverted) {
    // TFT panel default is inverted, so we flip the logic
    // inverted=true means user wants light mode (white bg)
    // inverted=false means user wants dark mode (black bg)
    s_tft.invertDisplay(!inverted);
    Serial.printf("[DISPLAY] Color inversion %s\n", inverted ? "enabled" : "disabled");
}

void display_show_reset_countdown(int seconds) {
    s_tft.fillScreen(COLOR_BG);
    int w = s_tft.width();
    int h = s_tft.height();
    
    s_tft.setTextColor(COLOR_ERROR);  // Red
    s_tft.setTextSize(6);
    s_tft.setCursor(w/2 - 18, h/2 - 40);
    s_tft.print(seconds);
    
    s_tft.setTextSize(2);
    s_tft.setTextColor(COLOR_FG);  // White
    s_tft.setCursor(w/2 - 75, h/2 + 30);
    s_tft.print("Factory Reset");
    
    s_tft.setTextSize(1);
    s_tft.setTextColor(COLOR_DIM);  // Dim
    s_tft.setCursor(w/2 - 65, h/2 + 60);
    s_tft.print("Release button to cancel");
}

void display_show_reset_complete() {
    s_tft.fillScreen(COLOR_BG);
    int w = s_tft.width();
    int h = s_tft.height();

    s_tft.setTextColor(COLOR_SUCCESS);  // Green
    s_tft.setTextSize(2);
    s_tft.setCursor(w/2 - 65, h/2 - 10);
    s_tft.print("Resetting...");
}

void display_show_pool_switch_notification(const char *fromUrl,
                                           const char *toUrl) {
    if (!fromUrl) fromUrl = "?";
    if (!toUrl)   toUrl   = "?";

    display_set_modal_pause(true);
    s_tft.setRotation(1);
    s_tft.fillScreen(COLOR_BG);
    const int w = s_tft.width();

    s_tft.fillRect(0, 0, w, 30, COLOR_WARNING);
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextColor(COLOR_BG, COLOR_WARNING);
    s_tft.drawString("POOL SWITCHED", w / 2, 14, 4);

    s_tft.setTextColor(COLOR_FG, COLOR_BG);
    s_tft.drawString("Failover triggered", w / 2, 50, 2);

    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("From:", w / 2, 84, 1);
    s_tft.setTextColor(COLOR_FG, COLOR_BG);
    s_tft.drawString(fromUrl, w / 2, 102, 2);

    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("To:", w / 2, 134, 1);
    s_tft.setTextColor(COLOR_SUCCESS, COLOR_BG);
    s_tft.drawString(toUrl, w / 2, 152, 2);

    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("Mining will resume in seconds.", w / 2, 200, 1);

    s_poolSwitchOverlayUntilMs = millis() + 5000;
}

// Phase 3 P3.2: full-screen "WiFi Lost" notice. Uses the existing modal-pause
// flag so the mining-screen redraw path will not overpaint it. Cleared from
// the WiFi reconnect task when WiFi.isConnected() goes true again.
void display_show_wifi_warning(int consecutiveFails) {
    display_set_modal_pause(true);
    s_tft.setRotation(1);
    s_tft.fillScreen(COLOR_BG);
    const int w = s_tft.width();

    s_tft.fillRect(0, 0, w, 30, COLOR_ERROR);
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextColor(COLOR_FG, COLOR_ERROR);
    s_tft.drawString("WIFI LOST", w / 2, 14, 4);

    s_tft.setTextColor(COLOR_FG, COLOR_BG);
    s_tft.drawString("Retrying connection...", w / 2, 60, 2);

    char buf[48];
    snprintf(buf, sizeof(buf), "%d consecutive failures", consecutiveFails);
    s_tft.setTextColor(COLOR_WARNING, COLOR_BG);
    s_tft.drawString(buf, w / 2, 96, 2);

    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("Backoff: 1, 2, 4, 8, 16, 32, 60 s",  w / 2, 140, 1);
    s_tft.drawString("Will keep retrying forever.",        w / 2, 158, 1);
    s_tft.drawString("Check your router; auto-resumes",    w / 2, 176, 1);
    s_tft.drawString("mining when WiFi is back.",          w / 2, 194, 1);
    s_tft.drawString("(No factory reset needed.)",         w / 2, 220, 1);
}

void display_hide_wifi_warning() {
    display_set_modal_pause(false);
    display_redraw();  // forces s_needsRedraw = true so the mining screen
                       // repaints fully on the next monitor tick
}

// ============================================================
// Ameriuse brand mark — pre-rendered RGB565 bitmaps from the brand PNG.
//
// Earlier iterations tried to draw the logo procedurally (fillTriangle A
// legs + Bezier-curve swoosh). Both came out visibly blocky/jagged at the
// resolutions the 240-px TFT can show. The PNG-derived bitmap path below
// looks pixel-identical to the source artwork.
//
// scripts/convert_logo.py emits include/media/amerimine_logo.h with two
// arrays: kAmeriMineLogo_100[] (10 000 words, ~20 KB) and
// kAmeriMineLogo_60[] (3 600 words, ~7 KB). Pixels equal to
// kLogoSkipPixel are transparent and skipped during render so the logo
// composites cleanly onto whichever background colour the screen has at
// that moment.
//
// We pick the larger bitmap when size >= 80 px, the smaller one
// otherwise. The `size` parameter is ignored for actual pixel size — the
// bitmaps are pre-rendered at fixed dimensions — so callers should pass
// roughly the dimension they want and we pick the better of the two.
// ============================================================
static void drawLogoBitmap(TFT_eSPI *tft, int cx, int cy,
                           const uint16_t *bmp, int bs) {
    const int x0 = cx - bs / 2;
    const int y0 = cy - bs / 2;
    // Naive drawPixel — fine for splash/welcome (one-shot, off the hot path).
    // ~10 000 calls at ~50 us each on this CYD: under 600 ms which is
    // imperceptible inside the boot delay anyway.
    for (int row = 0; row < bs; row++) {
        for (int col = 0; col < bs; col++) {
            const uint16_t px = bmp[row * bs + col];
            if (px == kLogoSkipPixel) continue;
            tft->drawPixel(x0 + col, y0 + row, px);
        }
    }
}

void display_draw_amerimine_logo(TFT_eSPI *tft, int cx, int cy, int size) {
    if (!tft) return;
    if (size >= 80) {
        drawLogoBitmap(tft, cx, cy, kAmeriMineLogo_100, 100);
    } else {
        drawLogoBitmap(tft, cx, cy, kAmeriMineLogo_60, 60);
    }
}

void display_show_battery_warning(float v_bat) {
    // Force landscape orientation (320x240) for the warning so the message
    // is legible regardless of user-saved rotation.
    s_tft.setRotation(1);
    s_tft.fillScreen(COLOR_BG);

    const int w = s_tft.width();

    // Red banner across the top
    s_tft.fillRect(0, 0, w, 30, COLOR_ERROR);
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextColor(COLOR_FG, COLOR_ERROR);
    s_tft.drawString("WARNING", w / 2, 14, 4);

    // Body
    s_tft.setTextColor(COLOR_FG, COLOR_BG);
    s_tft.drawString("Battery Detected",            w / 2, 50,  2);

    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("AmeriMine is designed for",   w / 2, 82,  1);
    s_tft.drawString("USB-C 5V 1A power ONLY.",     w / 2, 96,  1);
    s_tft.drawString("Operating on battery may",    w / 2, 118, 1);
    s_tft.drawString("cause damage or fire risk.",  w / 2, 132, 1);
    s_tft.drawString("Disconnect the battery and",  w / 2, 154, 1);
    s_tft.drawString("use a USB-C power supply.",   w / 2, 168, 1);

    // Measured voltage (yellow)
    char vbuf[24];
    snprintf(vbuf, sizeof(vbuf), "V_batt = %.2f V", v_bat);
    s_tft.setTextColor(COLOR_WARNING, COLOR_BG);
    s_tft.drawString(vbuf, w / 2, 195, 2);

    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("Mining locked. Auto-restart on battery removal.",
                     w / 2, 224, 1);
}

bool display_touched() {
    // Touch disabled - XPT2046 implementation had issues on CYD
    // See memory bank for details on failed implementation attempts
    return false;
}

void display_handle_touch() {
    // Touch disabled - use button to cycle screens instead
    display_next_screen();
}

void display_show_ap_config(const char *ssid, const char *password, const char *ip) {
    s_tft.fillScreen(COLOR_BG);
    const int w = s_tft.width();
    const int h = s_tft.height();
    const bool landscape = (w >= h);

    // Build WiFi QR payload (Android/iOS standard format)
    char qrText[128];
    snprintf(qrText, sizeof(qrText), "WIFI:T:WPA;S:%s;P:%s;;", ssid, password);

    // Generate QR (version 3 = 29x29 modules, holds ~84 alphanumeric chars)
    QRCode qrcode;
    uint8_t qrData[qrcode_getBufferSize(3)];
    qrcode_initText(&qrcode, qrData, 3, ECC_LOW, qrText);

    // Header bar
    s_tft.fillRect(0, 0, w, 28, COLOR_PANEL);
    s_tft.drawFastHLine(0, 27, w, COLOR_ACCENT);
    s_tft.setTextColor(COLOR_ACCENT);
    s_tft.setTextSize(2);
    s_tft.setCursor((w - 110)/2, 7);
    s_tft.print("WiFi Setup");

    if (landscape) {
        // ===== Landscape layout: QR right, text left =====
        const int moduleSize = 5;                     // 29 * 5 = 145 px
        const int qrPx = qrcode.size * moduleSize;
        const int qrX = w - qrPx - 14;
        const int qrY = (h - qrPx) / 2 + 10;

        // White quiet zone
        s_tft.fillRect(qrX - 6, qrY - 6, qrPx + 12, qrPx + 12, COLOR_FG);
        for (uint8_t y = 0; y < qrcode.size; y++) {
            for (uint8_t x = 0; x < qrcode.size; x++) {
                if (qrcode_getModule(&qrcode, x, y)) {
                    s_tft.fillRect(qrX + x*moduleSize, qrY + y*moduleSize,
                                   moduleSize, moduleSize, COLOR_BG);
                }
            }
        }

        int ty = 42;
        s_tft.setTextColor(COLOR_SPARK1);
        s_tft.setTextSize(2);
        s_tft.setCursor(MARGIN, ty);
        s_tft.print("Scan");
        s_tft.setTextColor(COLOR_FG);
        s_tft.print(" with");
        ty += 22;
        s_tft.setCursor(MARGIN, ty);
        s_tft.print("phone camera");
        ty += 32;

        s_tft.setTextColor(COLOR_DIM);
        s_tft.setTextSize(1);
        s_tft.setCursor(MARGIN, ty);
        s_tft.print("- or manually -");
        ty += 14;

        s_tft.setTextColor(COLOR_FG);
        s_tft.setCursor(MARGIN, ty); s_tft.print("Network:");
        ty += LINE_HEIGHT;
        s_tft.setTextColor(COLOR_ACCENT);
        s_tft.setCursor(MARGIN, ty); s_tft.print(ssid);
        ty += LINE_HEIGHT + 4;
        s_tft.setTextColor(COLOR_FG);
        s_tft.setCursor(MARGIN, ty); s_tft.print("Pass: ");
        s_tft.setTextColor(COLOR_ACCENT);
        s_tft.print(password);
        ty += LINE_HEIGHT + 4;
        s_tft.setTextColor(COLOR_FG);
        s_tft.setCursor(MARGIN, ty); s_tft.print("Open:");
        ty += LINE_HEIGHT;
        s_tft.setTextColor(COLOR_ACCENT);
        s_tft.setCursor(MARGIN, ty); s_tft.print("http://"); s_tft.print(ip);
    } else {
        // ===== Portrait layout (240w x 320h): clean numbered steps =====
        // Layout target — every element fits on a 320 px-tall screen:
        //   y=  0..28    header bar (already drawn)
        //   y= 36..164   QR (128x128, module=4) on white quiet zone
        //   y=170..184   "Scan with your phone camera"
        //   y=190..236   4 numbered steps, font 1
        //   y=246..280   AmeriMine-XXXX / ameri...... text fallback
        //   y=292..312   "Hold screen 2s for keyboard"
        const int moduleSize = 4;                     // 29*4 = 116 px
        const int qrPx = qrcode.size * moduleSize;
        const int qrX = (w - qrPx) / 2;
        const int qrY = 38;

        // White quiet zone + black modules
        s_tft.fillRect(qrX - 6, qrY - 6, qrPx + 12, qrPx + 12, COLOR_FG);
        for (uint8_t y = 0; y < qrcode.size; y++) {
            for (uint8_t x = 0; x < qrcode.size; x++) {
                if (qrcode_getModule(&qrcode, x, y)) {
                    s_tft.fillRect(qrX + x*moduleSize, qrY + y*moduleSize,
                                   moduleSize, moduleSize, COLOR_BG);
                }
            }
        }

        int ty = qrY + qrPx + 12;
        s_tft.setTextDatum(MC_DATUM);
        s_tft.setTextColor(COLOR_ACCENT, COLOR_BG);
        s_tft.drawString("Scan with your phone camera", w / 2, ty, 1);

        // Numbered steps — clear, sequential, friendly.
        ty += 16;
        s_tft.setTextColor(COLOR_FG, COLOR_BG);
        s_tft.drawString("1. Scan the QR above",        w / 2, ty,      1);
        s_tft.drawString("2. Phone auto-joins our WiFi",w / 2, ty + 12, 1);
        s_tft.drawString("3. Browser pops up - tap it", w / 2, ty + 24, 1);
        s_tft.drawString("4. Enter your WiFi + wallet", w / 2, ty + 36, 1);

        // Manual-join fallback (in case auto-popup doesn't work).
        ty += 56;
        s_tft.setTextColor(COLOR_DIM, COLOR_BG);
        s_tft.drawString("If browser doesn't open, connect to:", w / 2, ty, 1);
        char manualSsid[40];
        snprintf(manualSsid, sizeof(manualSsid), "%s / %s", ssid, password);
        s_tft.setTextColor(COLOR_ACCENT, COLOR_BG);
        s_tft.drawString(manualSsid, w / 2, ty + 12, 1);
        char manualUrl[24];
        snprintf(manualUrl, sizeof(manualUrl), "http://%s", ip);
        s_tft.drawString(manualUrl, w / 2, ty + 24, 1);

        // Long-press escape hatch — restarts the device so the welcome
        // screen reappears and the user can pick the keyboard path.
        s_tft.setTextColor(COLOR_DIM, COLOR_BG);
        s_tft.drawString("Hold screen 2s to use keyboard instead",
                         w / 2, h - 14, 1);
    }
}

void display_show_save_success() {
    s_tft.setRotation(0);  // matches the AP screen rotation
    s_tft.fillScreen(COLOR_BG);
    const int w = s_tft.width();
    const int h = s_tft.height();

    // Big green check banner
    s_tft.fillRect(0, 0, w, 60, COLOR_SUCCESS);
    s_tft.setTextDatum(MC_DATUM);
    s_tft.setTextColor(COLOR_BG, COLOR_SUCCESS);
    s_tft.drawString("SAVED", w / 2, 30, 4);

    // Body — short and unambiguous.
    s_tft.setTextColor(COLOR_FG, COLOR_BG);
    s_tft.drawString("Configuration accepted.", w / 2, 100, 2);

    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("Restarting and connecting", w / 2, 140, 2);
    s_tft.drawString("to your WiFi...",            w / 2, 162, 2);

    // Brand mark, small, at the bottom so the user sees they're still in
    // an AmeriMine flow.
    display_draw_amerimine_logo(&s_tft, w / 2, h - 80, 60);
    s_tft.setTextColor(COLOR_DIM, COLOR_BG);
    s_tft.drawString("AmeriMine " AUTO_VERSION, w / 2, h - 14, 1);
}

#endif // USE_DISPLAY
