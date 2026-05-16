/*
 * AmeriMine - Display Driver
 * TFT display support for CYD (Cheap Yellow Display) boards
 *
 * Based on BitsyMiner by Justin Williams (GPL v3)
 */

#ifndef DISPLAY_H
#define DISPLAY_H

#include <Arduino.h>
#include <board_config.h>
#include "display/display_interface.h"

// Screen types (also defined in display_interface.h)
#ifndef SCREEN_MINING
#define SCREEN_MINING       0
#define SCREEN_STATS        1
#define SCREEN_CLOCK        2
#endif
#define SCREEN_BURNIN       3  // Phase 3 P3.5 — lifetime ops stats screen
#define SCREEN_ABOUT        4  // Phase 6 — brand / version / license / repo
#define SCREEN_AP_CONFIG    5
#define SCREEN_USER_COUNT   5  // Number of screens the single-click cycle visits

// Display data structure
// NOTE: Using fixed char arrays instead of Arduino String to prevent heap fragmentation
// The struct tag display_data_s is used by display_interface.h forward declaration
struct display_data_s {
    // Mining stats
    uint64_t totalHashes;
    double hashRate;
    double bestDifficulty;
    uint32_t sharesAccepted;
    uint32_t sharesRejected;
    uint32_t templates;
    uint32_t blocks32;
    uint32_t blocksFound;
    uint32_t uptimeSeconds;
    uint32_t avgLatency;        // Average pool latency in ms
    uint32_t cpuMhz;            // CPU frequency in MHz

    // Pool info
    bool poolConnected;
    const char *poolName;
    double poolDifficulty;
    int poolFailovers;          // Number of failovers (for warning color)

    // Pool stats (from API) - fixed char arrays
    int poolWorkersTotal;       // Total workers on pool
    int poolWorkersAddress;     // Workers on your address
    char poolHashrate[24];      // Pool total hashrate
    char workerHashrate[24];    // Your combined worker hashrate
    char addressBestDiff[24];   // Your best difficulty on pool

    // Network info
    bool wifiConnected;
    int8_t wifiRssi;            // WiFi signal strength in dBm
    const char *ipAddress;

    // Live stats (from API) - fixed char arrays
    float btcPrice;
    uint32_t blockHeight;
    char networkHashrate[24];
    char networkDifficulty[24];
    int halfHourFee;
    
    // Difficulty Adjustment
    float difficultyProgress;
    float difficultyChange;
    uint32_t difficultyRetargetBlocks;
};

#if USE_DISPLAY

class TFT_eSPI;
TFT_eSPI* display_get_tft();

// Pause/resume mining-screen rendering. Used while a modal screen (Settings
// menu, on-device setup) is taking over the display.
void display_set_modal_pause(bool paused);
bool display_is_modal_paused();

/**
 * Initialize display hardware
 * @param rotation Screen rotation (0-3)
 * @param brightness Initial brightness (0-100)
 */
void display_init(uint8_t rotation, uint8_t brightness);

/**
 * Update display with current data
 * Call periodically from monitor task
 */
void display_update(const display_data_t *data);

/**
 * Set display brightness
 * @param brightness 0-100
 */
void display_set_brightness(uint8_t brightness);

/**
 * Set current screen
 * @param screen SCREEN_* constant
 */
void display_set_screen(uint8_t screen);

/**
 * Get current screen
 */
uint8_t display_get_screen();

/**
 * Cycle to next screen
 */
void display_next_screen();

/**
 * Force full redraw
 */
void display_redraw();

/**
 * Cycle screen rotation (0 -> 1 -> 2 -> 3 -> 0)
 * @return New rotation value (0-3)
 */
uint8_t display_flip_rotation();

/**
 * Set screen rotation to specific value
 * @param rotation Rotation value (0-3)
 */
void display_set_rotation(uint8_t rotation);

/**
 * Get current display width
 */
uint16_t display_get_width();

/**
 * Get current display height
 */
uint16_t display_get_height();

/**
 * Check if display is in portrait mode
 */
bool display_is_portrait();

/**
 * Check if screen was touched
 */
bool display_touched();

/**
 * Handle touch input
 */
void display_handle_touch();

/**
 * Show AP configuration screen with QR code
 */
void display_show_ap_config(const char *ssid, const char *password, const char *ip);

/**
 * Set display color inversion
 * @param inverted true to invert colors, false for normal
 */
void display_set_inverted(bool inverted);

/**
 * Show factory reset countdown
 * @param seconds Seconds remaining (3, 2, 1)
 */
void display_show_reset_countdown(int seconds);

/**
 * Show factory reset complete message
 */
void display_show_reset_complete();

/**
 * Brief "Saved! Connecting to your WiFi..." confirmation drawn right
 * before ESP.restart() in the WiFi-config save callback. Stays on
 * screen for ~2 seconds (caller is expected to delay + restart).
 */
void display_show_save_success();

/**
 * Show a full-screen battery-detected warning. Used when the safety check at
 * boot finds voltage on a board's VBAT pin. Mining is locked out until the
 * battery is disconnected.
 * @param v_bat Measured battery voltage to display ("Vbatt = X.XX V")
 */
void display_show_battery_warning(float v_bat);

/**
 * Show a full-screen "WiFi Lost" warning (Phase 3 P3.2).
 * Sets the modal pause so the mining screen does not overpaint it.
 * @param consecutiveFails Recent failed reconnect attempts (shown to user).
 */
void display_show_wifi_warning(int consecutiveFails);

/**
 * Clear the WiFi warning and resume normal mining-screen drawing.
 */
void display_hide_wifi_warning();

/**
 * Show a 5-second pool-switch notification overlay (Phase 3 P3.3).
 * Called from the stratum task when failover happens (in either
 * direction). Non-blocking: returns immediately; the overlay clears
 * itself on the next display update after 5 s.
 * @param fromUrl  URL we were connected to (just left)
 * @param toUrl    URL we just connected to
 */
void display_show_pool_switch_notification(const char *fromUrl,
                                           const char *toUrl);

/**
 * Procedurally render the Ameriuse brand mark — a stylised "A" cut by
 * a blue arrow swoosh — at (cx, cy) with overall height = size pixels.
 * Used on the boot splash, the welcome wizard, and the About screen so
 * we don't need to ship a pre-converted PNG. Width is roughly 0.85 * size.
 * @param tft    TFT instance (caller provides — works in either rotation)
 * @param cx     centre x of the logo
 * @param cy     centre y of the logo
 * @param size   overall height in pixels (60-120 looks best)
 */
class TFT_eSPI;
void display_draw_amerimine_logo(TFT_eSPI *tft, int cx, int cy, int size);

/**
 * Turn off display backlight (screen timeout)
 */
void display_set_backlight_off();

/**
 * Turn on display backlight (restore saved brightness)
 */
void display_set_backlight_on();

/**
 * Check if backlight is currently off
 * @return true if backlight is off
 */
bool display_is_backlight_off();

#else

// Declarations for non-TFT builds
// Implementations provided by:
// - display_oled.cpp (when USE_OLED_DISPLAY=1)
// - display_manager.cpp (headless/LED-only builds)
// - display_eink.cpp (when USE_EINK_DISPLAY=1)
void display_init(uint8_t rotation, uint8_t brightness);
void display_update(const display_data_t *data);
void display_set_brightness(uint8_t brightness);
void display_set_screen(uint8_t screen);
uint8_t display_get_screen();
void display_next_screen();
void display_redraw();
uint8_t display_flip_rotation();
void display_set_rotation(uint8_t rotation);
uint16_t display_get_width();
uint16_t display_get_height();
bool display_is_portrait();
bool display_touched();
void display_handle_touch();
void display_show_ap_config(const char *ssid, const char *password, const char *ip);
void display_set_inverted(bool inverted);
void display_show_reset_countdown(int seconds);
void display_show_reset_complete();
void display_show_save_success();
void display_show_battery_warning(float v_bat);
void display_show_wifi_warning(int consecutiveFails);
void display_hide_wifi_warning();
void display_show_pool_switch_notification(const char *fromUrl, const char *toUrl);
void display_set_backlight_off();
void display_set_backlight_on();
bool display_is_backlight_off();

#endif // USE_DISPLAY

#endif // DISPLAY_H
