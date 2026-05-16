/*
 * AmeriMine - Main Entry Point
 * ESP32 Bitcoin Solo Miner
 *
 * A tiny spark of mining power - combining performance with usability
 *
 * Author: Sneeze (github.com/SneezeGUI)
 * GPL v3 License
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_task_wdt.h>
#include <esp_pm.h>
#include <esp_bt.h>            // Bluetooth controller disable (Phase 2 P2.1)
#include <esp_system.h>        // esp_reset_reason for crash tracking (P3.6)
#include <Preferences.h>
#include <OneButton.h>
#include <soc/soc_caps.h>  // For SOC_CPU_CORES_NUM

// For CPU overclocking
#if defined(CONFIG_IDF_TARGET_ESP32)
#include <soc/rtc.h>
#include <soc/rtc_cntl_reg.h>
#include <esp32/rom/rtc.h>
extern "C" {
    #include <esp_private/esp_clk.h>
}
#endif

#include <board_config.h>
#include "mining/miner.h"
#include "stratum/stratum_types.h"
#include "stratum/stratum.h"
#include "config/nvs_config.h"
#include "config/wifi_manager.h"
#include "stats/monitor.h"
#include "display/display.h"
#include "setup/on_device_setup.h"
#if defined(AMERIMINE_DEV_SERIAL_CFG)
#include "dev/dev_serial_config.h"
#endif
#include "ota/ameri_ota.h"

// Task handles
TaskHandle_t miner0Task = NULL;
TaskHandle_t miner1Task = NULL;
TaskHandle_t stratumTask = NULL;
TaskHandle_t monitorTask = NULL;
TaskHandle_t buttonTask = NULL;

// Global state
volatile bool systemReady = false;

// Button handling (OneButton)
#if defined(BUTTON_PIN) && (USE_DISPLAY || USE_OLED_DISPLAY || USE_EINK_DISPLAY)
OneButton button(BUTTON_PIN, true, true);  // active low, enable pullup

// Single click: wake screen if off, otherwise cycle screens
void onButtonClick() {
    monitor_reset_activity();
    if (display_is_backlight_off()) {
        display_set_backlight_on();
        return;  // First click just wakes the screen
    }
    display_next_screen();
}

// Double click: cycle screen rotation (0->1->2->3->0)
void onButtonDoubleClick() {
    monitor_reset_activity();
    if (display_is_backlight_off()) {
        display_set_backlight_on();
        return;
    }
    Serial.println("[BUTTON] Double-click detected - cycling rotation");
    uint8_t newRotation = display_flip_rotation();
    // Save to NVS
    miner_config_t *config = nvs_config_get();
    config->rotation = newRotation;
    nvs_config_save(config);
    Serial.printf("[BUTTON] New rotation saved: %d\n", newRotation);
}

// Triple click: toggle color inversion
void onButtonMultiClick() {
    monitor_reset_activity();
    if (display_is_backlight_off()) {
        display_set_backlight_on();
        return;
    }
    int clicks = button.getNumberClicks();
    if (clicks == 3) {
        Serial.println("[BUTTON] Triple-click detected - toggling color theme");
        miner_config_t *config = nvs_config_get();
        config->invertColors = !config->invertColors;
        display_set_inverted(config->invertColors);
        nvs_config_save(config);
        Serial.printf("[BUTTON] Theme switched to %s mode\n", config->invertColors ? "Dark" : "Light");
    }
}

// Long press: factory reset with 3-second visual countdown
void onButtonLongPressStart() {
    monitor_reset_activity();
    if (display_is_backlight_off()) {
        display_set_backlight_on();
        return;
    }

    // Phase 3 P3.5: when the user holds BOOT while the burn-in screen is
    // showing, we ONLY wipe the lifetime / ops stats (not WiFi / wallet /
    // anything else). This is the pre-shipping "clear burn-in totals"
    // gesture. Threshold is 5 s of continued hold to match the original
    // user spec (vs 3 s for the factory reset countdown on other screens).
    if (display_get_screen() == SCREEN_BURNIN) {
        Serial.println("[RESET-STATS] Long press on burn-in screen — 5 s countdown");
        for (int i = 5; i > 0; i--) {
            display_show_reset_countdown(i);
            delay(1000);
            if (digitalRead(BUTTON_PIN) == HIGH) {
                Serial.println("[RESET-STATS] Cancelled — button released");
                display_redraw();
                return;
            }
        }
        Serial.println("[RESET-STATS] *** Stats wipe triggered ***");
        // Wipe both stats namespaces. Config (WiFi / wallet / pool URLs)
        // is intentionally left alone so the unit can be powered back up
        // straight into mining for the next burn-in run.
        am_ops_stats_factory_reset();
        Preferences prefs;
        if (prefs.begin("amerimine", false)) {
            prefs.remove("stats");
            prefs.end();
            Serial.println("[RESET-STATS] amerimine/stats removed");
        }
        display_show_reset_complete();
        delay(800);
        Serial.println("[RESET-STATS] Restarting to apply...");
        ESP.restart();
        return;  // not reached
    }

    Serial.println("[RESET] Long press detected - starting countdown...");

    // Visual countdown on display
    for (int i = 3; i > 0; i--) {
        display_show_reset_countdown(i);

        delay(1000);

        // Check if button released early
        if (digitalRead(BUTTON_PIN) == HIGH) {
            Serial.println("[RESET] Cancelled - button released");
            display_redraw();  // Trigger redraw of normal screen
            return;
        }
    }

    Serial.println("[RESET] *** FACTORY RESET TRIGGERED ***");

    // Show reset message
    display_show_reset_complete();

    // Clear NVS
    Preferences prefs;
    if (prefs.begin("amerimine", false)) {
        prefs.clear();
        prefs.end();
        Serial.println("[RESET] NVS cleared");
    }

    // Clear WiFi settings
    WiFi.disconnect(true, true);
    Serial.println("[RESET] WiFi settings cleared");

    delay(500);
    Serial.println("[RESET] Restarting...");
    ESP.restart();
}
#endif

#if defined(BUTTON_PIN) && (USE_DISPLAY || USE_OLED_DISPLAY || USE_EINK_DISPLAY)
/**
 * Dedicated button handling task (with display)
 * Runs at higher priority than mining to ensure responsive UI.
 * Also polls the touchscreen for long-press → Settings menu.
 */
void button_task(void *param) {
    Serial.println("[BUTTON] Task started on core 0");
    for (;;) {
        button.tick();

        // Touchscreen long-press (≥1.5s) opens the on-device Settings menu
        if (on_device_long_press_check()) {
            Serial.println("[SETTINGS] Long-press detected — opening menu");
            display_set_modal_pause(true);
            miner_config_t* cfg = nvs_config_get();
            bool changed = settings_menu_open(cfg);
            display_set_modal_pause(false);
            if (changed) {
                // Wallet may have changed → re-arm stratum so next reconnect uses
                // the new credentials.
                stratum_set_pool(cfg->poolUrl, cfg->poolPort, cfg->wallet,
                                 cfg->poolPassword, cfg->workerName);
                Serial.println("[SETTINGS] Stratum re-armed with new credentials");
            }
            display_redraw();
        }

        vTaskDelay(pdMS_TO_TICKS(10));  // 10ms polling = responsive buttons
    }
}

#elif defined(BUTTON_PIN)
/**
 * Headless button handling task
 * Simple long-press detection for factory reset (no OneButton/display dependencies)
 * Hold button for 5 seconds to trigger factory reset
 */
void button_task(void *param) {
    Serial.println("[BUTTON] Headless button task started");
    pinMode(BUTTON_PIN, INPUT_PULLUP);

    unsigned long pressStart = 0;
    bool wasPressed = false;
    const unsigned long RESET_HOLD_MS = 5000;  // 5 seconds to trigger reset

    for (;;) {
        bool pressed = (digitalRead(BUTTON_PIN) == LOW);

        if (pressed && !wasPressed) {
            // Button just pressed
            pressStart = millis();
            wasPressed = true;
            Serial.println("[BUTTON] Press detected - hold 5s for factory reset");
        } else if (pressed && wasPressed) {
            // Button held - check duration
            unsigned long held = millis() - pressStart;
            if (held >= RESET_HOLD_MS) {
                Serial.println("[RESET] *** FACTORY RESET TRIGGERED ***");

                // Clear NVS
                Preferences prefs;
                if (prefs.begin("amerimine", false)) {
                    prefs.clear();
                    prefs.end();
                    Serial.println("[RESET] NVS cleared");
                }

                // Clear WiFi settings
                WiFi.disconnect(true, true);
                Serial.println("[RESET] WiFi settings cleared");

                delay(500);
                Serial.println("[RESET] Restarting...");
                ESP.restart();
            }
        } else if (!pressed && wasPressed) {
            // Button released before 5 seconds
            Serial.println("[BUTTON] Released - normal operation continues");
            wasPressed = false;
        }

        vTaskDelay(pdMS_TO_TICKS(50));  // 50ms polling for headless
    }
}
#endif

// Forward declarations
void setupPowerManagement();
void setupTasks();
void printBanner();
void checkFactoryReset();
uint32_t tryOverclock();

/**
 * Attempt CPU overclock using 320MHz PLL
 * ESP32 valid PLL configs:
 *   - 480MHz PLL / 2 = 240MHz (standard)
 *   - 320MHz PLL / 1 = 320MHz (overclock, may not be stable)
 *   - 320MHz PLL / 2 = 160MHz
 *
 * Returns the achieved frequency
 */
uint32_t tryOverclock() {
#if defined(CONFIG_IDF_TARGET_ESP32)
    Serial.println("[OVERCLOCK] Attempting 320MHz overclock...");
    Serial.flush();  // Ensure message is sent before clock change

    uint32_t baseFreq = getCpuFrequencyMhz();
    Serial.printf("[OVERCLOCK] Base frequency: %u MHz\n", baseFreq);
    Serial.flush();

    // Configure for 320MHz PLL with divider 1
    rtc_cpu_freq_config_t conf;
    conf.source = RTC_CPU_FREQ_SRC_PLL;
    conf.source_freq_mhz = 320;  // 320MHz PLL
    conf.div = 1;                // div=1 = 320MHz output
    conf.freq_mhz = 320;

    // Apply the configuration
    rtc_clk_cpu_freq_set_config(&conf);

    // Adjust serial baud rate for new clock (320/240 ratio)
    // Serial internally uses APB clock which may change
    delay(10);

    // Quick stability test
    volatile uint32_t dummy = 0;
    for (int j = 0; j < 100000; j++) {
        dummy += j * 17;
        dummy ^= (dummy >> 3);
    }

    // Verify the frequency
    uint32_t actualFreq = getCpuFrequencyMhz();

    if (actualFreq >= 300) {
        Serial.printf("[OVERCLOCK] SUCCESS at %u MHz!\n", actualFreq);
        return actualFreq;
    }

    // Failed, revert to 240MHz
    setCpuFrequencyMhz(240);
    Serial.printf("[OVERCLOCK] Failed (got %u MHz), using 240 MHz\n", actualFreq);
    return 240;

#else
    Serial.println("[OVERCLOCK] Not supported on this chip variant");
    return getCpuFrequencyMhz();
#endif
}

/**
 * Check if boot button is held for factory reset
 * Hold BOOT button for 5+ seconds to wipe NVS and restart
 */
void checkFactoryReset() {
    #ifdef BUTTON_PIN
    pinMode(BUTTON_PIN, INPUT_PULLUP);

    // Check if button is pressed at boot
    if (digitalRead(BUTTON_PIN) == LOW) {
        Serial.println();
        Serial.println("[RESET] Boot button held - hold for 5 seconds to factory reset...");

        unsigned long startTime = millis();
        int lastSecond = -1;

        while (digitalRead(BUTTON_PIN) == LOW) {
            unsigned long elapsed = millis() - startTime;
            int seconds = elapsed / 1000;

            // Print countdown
            if (seconds != lastSecond && seconds <= 5) {
                Serial.print("[RESET] "); Serial.print(5 - seconds); Serial.println(" seconds...");
                lastSecond = seconds;
            }

            // Check if 5 seconds have passed
            if (elapsed >= 5000) {
                Serial.println();
                Serial.println("[RESET] *** FACTORY RESET TRIGGERED ***");
                Serial.println("[RESET] Clearing all configuration...");

                // Clear NVS
                Preferences prefs;
                if (prefs.begin("amerimine", false)) {
                    prefs.clear();
                    prefs.end();
                }

                // Also reset WiFiManager settings
                WiFi.disconnect(true, true);

                Serial.println("[RESET] Configuration cleared. Restarting...");
                delay(1000);
                ESP.restart();
            }

            delay(100);
        }

        // Button released before 5 seconds
        Serial.println("[RESET] Button released - normal boot continuing...");
        Serial.println();
    }
    #endif
}

// Phase 3 P3.6 — Map ESP-IDF's esp_reset_reason_t to a short human-readable
// string. This is the value persisted to NVS and shown on the burn-in screen.
// We DELIBERATELY do not overwrite the previously-saved reason with "first_boot"
// or "power_cycle" on a clean cold start — the buyer cares about *crashes*, not
// every normal power-on. So this function returns nullptr for benign reasons,
// and the caller skips the NVS write in that case.
static const char* mapResetReasonToCrashString() {
    const esp_reset_reason_t r = esp_reset_reason();
    switch (r) {
        case ESP_RST_UNKNOWN:    return "unknown";
        case ESP_RST_PANIC:      return "panic";        // crash with backtrace
        case ESP_RST_INT_WDT:    return "wdt_int";      // interrupt watchdog
        case ESP_RST_TASK_WDT:   return "wdt_task";     // task watchdog
        case ESP_RST_WDT:        return "wdt_other";    // generic WDT
        case ESP_RST_BROWNOUT:   return "brownout";     // voltage dipped below threshold
        case ESP_RST_DEEPSLEEP:  return "deepsleep";    // we don't deep-sleep, so this is anomalous
        case ESP_RST_SDIO:       return "sdio";
        case ESP_RST_EXT:        return "ext_reset";    // external pin (e.g. RTS toggle on USB-CDC)
        case ESP_RST_POWERON:    return nullptr;        // benign — first power-up, no crash
        case ESP_RST_SW:         return nullptr;        // benign — intentional ESP.restart()
        default:                 return "unknown";
    }
}

// Phase 3 P3.2 — WiFi reconnect state + task.
//
// State machine: the task polls every 500 ms. While WiFi is up, it sleeps.
// When WiFi.isConnected() is false, it:
//   - sleeps for the current backoff slot (1, 2, 4, 8, 16, 32, 60 s, then
//     stays at 60 s indefinitely)
//   - checks again after the sleep (maybe it came up on its own)
//   - if still down: increments the 5-min window fail counter, shows the
//     warning screen once that counter hits 5, then calls WiFi.reconnect()
// When WiFi.isConnected() goes true again, retry state is cleared and the
// warning screen (if shown) is dismissed.
//
// am_ops_stats_inc_wifi_disconnects() is called from the STA_DISCONNECTED
// event handler — but only on the true up->down edge to avoid counting the
// 2-3 redundant events that ESP-IDF emits during a single logical drop.
static volatile bool     s_wifiUp                = false;
static volatile uint32_t s_wifiFailWindowStartMs = 0;
static volatile uint32_t s_wifiFailCountInWindow = 0;
static volatile bool     s_wifiWarningShown      = false;
static TaskHandle_t      wifiWdtTask             = NULL;

static const uint32_t k_wifiBackoffMs[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000};
static const int      k_wifiBackoffN    = sizeof(k_wifiBackoffMs) / sizeof(k_wifiBackoffMs[0]);

static void wifi_reconnect_task(void *param) {
    int attempt = 0;
    Serial.printf("[WIFI-WDT] Reconnect task started on core %d\n",
                  xPortGetCoreID());

    for (;;) {
        vTaskDelay(500 / portTICK_PERIOD_MS);

        if (WiFi.isConnected()) {
            if (attempt > 0 || s_wifiWarningShown) {
                attempt = 0;
                s_wifiFailCountInWindow = 0;
                if (s_wifiWarningShown) {
                    Serial.println("[WIFI-WDT] WiFi restored — clearing warning");
                    display_hide_wifi_warning();
                    s_wifiWarningShown = false;
                }
            }
            continue;
        }

        const uint32_t delayMs = k_wifiBackoffMs[
            attempt < k_wifiBackoffN ? attempt : (k_wifiBackoffN - 1)
        ];
        Serial.printf("[WIFI-WDT] WiFi down, backoff %u ms (attempt %d)\n",
                      delayMs, attempt + 1);
        vTaskDelay(delayMs / portTICK_PERIOD_MS);

        if (WiFi.isConnected()) continue;  // came up while we waited

        const uint32_t now = millis();
        if ((now - s_wifiFailWindowStartMs) > 300000UL) {
            s_wifiFailWindowStartMs = now;
            s_wifiFailCountInWindow = 0;
        }
        s_wifiFailCountInWindow++;

        if (s_wifiFailCountInWindow >= 5 && !s_wifiWarningShown) {
            Serial.printf("[WIFI-WDT] %u failures in 5 min — showing warning\n",
                          (unsigned)s_wifiFailCountInWindow);
            display_show_wifi_warning((int)s_wifiFailCountInWindow);
            s_wifiWarningShown = true;
        }

        Serial.println("[WIFI-WDT] WiFi.reconnect()");
        WiFi.reconnect();
        attempt++;
    }
}

// Phase 3 P3.1 — Mining-task watchdog.
//
// Runs as a small low-priority FreeRTOS task on Core 0. Polls
// s_stats.hashes (advanced inside both Core 0 and Core 1 mining loops)
// every 5 s. If the counter has not moved for > 30 s while WiFi *and*
// the Stratum pool are both connected (i.e., there is no legitimate
// reason for mining to be idle), record the event and soft-reboot.
//
// We watch the hash counter rather than share submissions because solo
// mining can legitimately go minutes without a submission at low pool
// difficulty.  A stalled hash counter, on the other hand, can only mean
// the mining task is wedged.
static TaskHandle_t miningWdtTask = NULL;
static void mining_watchdog_task(void *param) {
    uint64_t lastHashes   = 0;
    uint32_t lastChangeMs = millis();
    bool     armed        = false;

    Serial.printf("[WATCHDOG] Mining watchdog task started on core %d\n",
                  xPortGetCoreID());

    for (;;) {
        vTaskDelay(5000 / portTICK_PERIOD_MS);  // 5 s poll period

        // Network/pool not up — we don't expect any hashing yet, so
        // re-baseline and keep waiting. Same for any future state where
        // we deliberately pause mining.
        if (!WiFi.isConnected() || !stratum_is_connected() || !miner_is_running()) {
            armed = false;
            lastChangeMs = millis();
            continue;
        }

        mining_stats_t *stats = miner_get_stats();
        const uint64_t h = stats->hashes;

        // Wait for the very first hash before arming the watchdog so that
        // boot delays and on-device setup don't trigger a false positive.
        if (!armed) {
            if (h > 0) {
                armed = true;
                lastHashes = h;
                lastChangeMs = millis();
                Serial.printf("[WATCHDOG] Armed at h=%llu\n",
                              (unsigned long long)h);
            }
            continue;
        }

        if (h != lastHashes) {
            lastHashes   = h;
            lastChangeMs = millis();
            continue;
        }

        const uint32_t stallMs = millis() - lastChangeMs;
        if (stallMs > 30000) {
            Serial.printf("[WATCHDOG] hashes stalled at %llu for %u s — "
                          "rebooting\n", (unsigned long long)h, stallMs / 1000);
            am_ops_stats_inc_watchdog_recoveries();
            am_ops_stats_set_crash_reason("watchdog_mining_hang");
            am_ops_stats_save();
            Serial.flush();
            delay(200);
            ESP.restart();
            // not reached
        }
    }
}

// Battery-presence safety check. On boards with a battery-monitor pin defined
// via BATT_VBAT_PIN (build flag), samples the ADC and refuses to start mining
// if a battery is connected. AmeriMine is rated for USB power only; running
// from a small LiPo can over-discharge the cell, and SHA-peripheral heating
// has been observed to compromise cheap pouch cells.
//
// Boards without BATT_VBAT_PIN (e.g. the JC2432W328 / generic CYD this build
// targets) skip the check entirely — there is no battery hardware to read.
//
// To enable on a battery-capable board, add to that env's build_flags:
//   -D BATT_VBAT_PIN=<gpio>
//   -D BATT_VBAT_DIVIDER=<float>   (default 2.0 for a 100k/100k divider)
static void check_battery_safety() {
#ifdef BATT_VBAT_PIN
    pinMode(BATT_VBAT_PIN, INPUT);
    // Average a few reads to reject ADC noise
    uint32_t acc = 0;
    for (int i = 0; i < 8; i++) { acc += analogRead(BATT_VBAT_PIN); delay(2); }
    const int raw = acc / 8;
    #ifndef BATT_VBAT_DIVIDER
    #define BATT_VBAT_DIVIDER 2.0f
    #endif
    const float v_bat = (raw / 4095.0f) * 3.3f * BATT_VBAT_DIVIDER;
    if (v_bat > 2.5f) {
        Serial.printf("[SAFETY] Battery detected at %.2fV on pin %d - "
                      "refusing to start mining\n", v_bat, BATT_VBAT_PIN);
        #if (USE_DISPLAY || USE_OLED_DISPLAY || USE_EINK_DISPLAY)
            display_show_battery_warning(v_bat);
        #endif
        // Spin until battery is unplugged, then reboot. Mining never starts.
        while (true) {
            delay(2000);
            uint32_t a2 = 0;
            for (int i = 0; i < 8; i++) { a2 += analogRead(BATT_VBAT_PIN); delay(2); }
            const float v2 = ((a2 / 8) / 4095.0f) * 3.3f * BATT_VBAT_DIVIDER;
            if (v2 <= 2.0f) {
                Serial.println("[SAFETY] Battery removed - rebooting");
                ESP.restart();
            }
        }
    }
    Serial.printf("[SAFETY] No battery on VBAT pin (V=%.2fV, OK to mine)\n", v_bat);
#else
    // No VBAT pin defined for this board variant — safety check is a no-op.
#endif
}

/**
 * Arduino setup - runs once at boot
 */
void setup() {
    Serial.begin(115200);

    // Wait for USB CDC to be ready (with timeout for headless operation)
    // On ESP32-S3, Serial only becomes true when USB host enumerates CDC
    // Without timeout, device would block forever if no USB connected
    unsigned long serialWaitStart = millis();
    while (!Serial && (millis() - serialWaitStart < 5000)) {
        delay(10);
    }
    Serial.flush();
    
    // Debug output
    Serial.println();
    Serial.println("[BOOT] Starting...");

    // Disable Bluetooth at boot. AmeriMine does not use BT-classic or BLE
    // anywhere, so the BT controller is pure overhead: it co-shares the 2.4 GHz
    // radio with WiFi and holds ~30 KB of RAM. Calling btStop()+deinit before
    // anything else releases both. Expected hashrate gain: ~3-8 KH/s, mostly
    // from eliminated radio contention during share submission.
    //
    // We cannot compile out CONFIG_BT_ENABLED — Arduino-ESP32 ships libbt
    // pre-built, so runtime disable is the most we can do without a custom
    // IDF rebuild. This is the same approach NerdMiner/Bitaxe upstream uses.
    btStop();
    if (esp_bt_controller_disable() == ESP_OK) {
        esp_bt_controller_deinit();
        esp_bt_mem_release(ESP_BT_MODE_BTDM);
        Serial.println("[INIT] BT controller disabled and memory released");
    } else {
        Serial.println("[INIT] BT controller already off");
    }

    // Check for factory reset (hold BOOT button for 5 seconds)
    checkFactoryReset();

    printBanner();

    // Configure watchdog with longer timeout for mining
    // Mining loops will yield periodically via vTaskDelay(1)
    Serial.println("[INIT] Configuring watchdog timer (30s timeout)...");
    esp_task_wdt_init(30, true);  // 30 second timeout, panic on trigger

    // Disable power management (no CPU throttling/sleep)
    setupPowerManagement();

    // NOTE: ESP32 overclocking via PLL manipulation causes boot loops
    // This ESP32-D0WD-V3 chip cannot exceed 240MHz
    // NMMiner's 1000 KH/s must come from SHA optimization, not overclocking
    Serial.printf("[INIT] Running at %u MHz\n", getCpuFrequencyMhz());

    // Initialize NVS configuration
    nvs_config_init();

    // Phase 6: auto-generate the worker name as "amerimine-XXXX" from the
    // last two bytes of the WiFi MAC, but only if the user hasn't already
    // set one. Lets pool dashboards distinguish each unit on a multi-unit
    // address without the buyer having to type a worker name during setup.
    {
        miner_config_t *cfg = nvs_config_get();
        if (cfg->workerName[0] == '\0' ||
            strcmp(cfg->workerName, "AmeriMine") == 0 ||
            strcmp(cfg->workerName, "SparkMiner") == 0) {
            uint8_t mac[6];
            WiFi.macAddress(mac);
            snprintf(cfg->workerName, sizeof(cfg->workerName),
                     "amerimine-%02X%02X", mac[4], mac[5]);
            nvs_config_save(cfg);
            Serial.printf("[INIT] Auto-set worker name to %s\n", cfg->workerName);
        }
    }

    // Phase 3 P3.4: initialise operational-stats subsystem, bump reboot
    // counter, and force a save so the increment is durable even if we
    // crash before the 60 s heartbeat fires.
    am_ops_stats_init();
    am_ops_stats_inc_reboots();

    // Phase 3 P3.6: read the ESP-IDF reset reason and persist a short string
    // describing why the previous run ended. Benign cases (cold power-on,
    // intentional ESP.restart() for OTA / settings change) return nullptr
    // and we leave the previous crash reason untouched — the field is
    // intended to flag *unexpected* terminations only.
    if (const char *crashStr = mapResetReasonToCrashString()) {
        Serial.printf("[BOOT] Previous run ended with: %s\n", crashStr);
        am_ops_stats_set_crash_reason(crashStr);
    } else {
        Serial.printf("[BOOT] Clean boot (reset_reason=%d)\n",
                      (int)esp_reset_reason());
    }
    am_ops_stats_save();

    // Initialize mining subsystem
    miner_init();

    // Initialize stratum subsystem
    stratum_init();

    // Load pool configuration from NVS
    miner_config_t *config = nvs_config_get();
    stratum_set_pool(config->poolUrl, config->poolPort, config->wallet, config->poolPassword, config->workerName);
    stratum_set_backup_pool(config->backupPoolUrl, config->backupPoolPort,
                           config->backupWallet, config->backupPoolPassword, config->workerName);

    // Initialize display early (needed for WiFi setup screen)
    #if (USE_DISPLAY || USE_OLED_DISPLAY || USE_EINK_DISPLAY)
        display_init(config->rotation, config->brightness);
        display_set_inverted(config->invertColors);
    #endif

    // Safety: refuse to start mining if a battery is connected. On boards
    // without a VBAT pin (JC2432W328 is USB-only) this is a no-op.
    check_battery_safety();

    // On-device setup if no wallet configured yet (skips if already valid).
    // In AMERIMINE_DEV_SERIAL_CFG builds we DELIBERATELY bypass the touch
    // wizard — the dev-serial task on Core 0 will accept setssid / setpass
    // / setwallet / commit commands from the UART instead, so a host driver
    // (or a developer with a serial monitor) can provision the device
    // without ever poking the screen.
    #if USE_DISPLAY && !defined(AMERIMINE_DEV_SERIAL_CFG)
        if (!nvs_config_is_valid()) {
            Serial.println("[INIT] No valid config — entering on-device setup");
            on_device_setup_run(config);
            // After setup the config and ESP-IDF WiFi creds are saved.
            // Re-set stratum pool with the new wallet.
            stratum_set_pool(config->poolUrl, config->poolPort, config->wallet,
                             config->poolPassword, config->workerName);
        }
    #endif
    #if defined(AMERIMINE_DEV_SERIAL_CFG)
        if (!nvs_config_is_valid()) {
            Serial.println("[INIT] DEV MODE: skipping touch wizard.");
            Serial.println("[INIT] DEV MODE: waiting for setssid/setpass/setwallet/commit on UART...");
        }
        dev_serial_config_start();
    #endif

    // Setup button handlers (OneButton)
    #if defined(BUTTON_PIN) && (USE_DISPLAY || USE_OLED_DISPLAY || USE_EINK_DISPLAY)
        button.setClickMs(400);          // Time window for single click (ms)
        button.setPressMs(1500);         // Time for long press to start (1.5s)
        button.setDebounceMs(50);        // Debounce time (ms)
        button.attachClick(onButtonClick);
        button.attachDoubleClick(onButtonDoubleClick);
        button.attachMultiClick(onButtonMultiClick);          // Triple-click for inversion
        button.attachLongPressStart(onButtonLongPressStart);  // Factory reset handler
        Serial.println("[INIT] Button handlers registered (click/double/triple/long-press)");
    #endif

    // Initialize WiFiManager and connect
    wifi_manager_init();
    Serial.println("[INIT] Starting WiFi...");
    wifi_manager_start();

    // Phase 5: arm OTA after WiFi is up. Per-device password (MAC-derived)
    // means a stolen password from one shipped unit doesn't grant flashing
    // rights to any other unit. mDNS hostname is "amerimine-XXXX.local".
    if (WiFi.isConnected()) {
        ameri_ota_setup();
    }

    // Register WiFi event handlers (diagnostics + Phase 3 P3.2 reconnect state)
    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
        Serial.printf("[WIFI] Disconnected, reason: %d\n",
                      info.wifi_sta_disconnected.reason);
        // Only count the up->down transition; ESP-IDF emits 2-3 disconnect
        // events per logical drop (auth fail, assoc fail, giveup).
        if (s_wifiUp) {
            am_ops_stats_inc_wifi_disconnects();
        }
        s_wifiUp = false;
    }, WiFiEvent_t::ARDUINO_EVENT_WIFI_STA_DISCONNECTED);

    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
        Serial.printf("[WIFI] Connected, channel: %d\n", WiFi.channel());
    }, WiFiEvent_t::ARDUINO_EVENT_WIFI_STA_CONNECTED);

    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
        Serial.printf("[WIFI] Got IP: %s\n", WiFi.localIP().toString().c_str());
        s_wifiUp = true;
    }, WiFiEvent_t::ARDUINO_EVENT_WIFI_STA_GOT_IP);

    // Initialize monitor (live stats - display already initialized)
    monitor_init();

    Serial.println("[INIT] Setup complete");

    // Check if configuration is valid
    if (!nvs_config_is_valid()) {
        Serial.println("[WARN] No wallet configured! Please set up via captive portal.");
    }

    // Start FreeRTOS tasks
    setupTasks();

    // Print configuration summary
    Serial.println();
    Serial.println("=== AmeriMine v" AUTO_VERSION " (based on SparkMiner GPL-3) ===");
    Serial.println("SHA-256 Implementation: "
        #if defined(USE_HARDWARE_SHA)
            "Hardware (ESP32-S3/C3)"
        #else
            "Software (Optimized)"
        #endif
    );
    Serial.println("Board: " BOARD_NAME);
    #if (USE_DISPLAY || USE_OLED_DISPLAY || USE_EINK_DISPLAY)
        Serial.println("Display: Enabled");
    #else
        Serial.println("Display: Disabled");
    #endif
    Serial.println();

    systemReady = true;
}

/**
 * Arduino loop - runs continuously
 * Minimal work here - most work done in FreeRTOS tasks
 */
void loop() {
    // Button handling moved to dedicated FreeRTOS task for responsiveness during mining
    // Yield to FreeRTOS tasks
    vTaskDelay(pdMS_TO_TICKS(100));  // Main loop can sleep longer now
}

/**
 * Disable ESP32 power management for consistent performance
 * From BitsyMiner - critical for maintaining hashrate
 */
void setupPowerManagement() {
    #if CONFIG_PM_ENABLE
        esp_pm_lock_handle_t pmLock;
        esp_err_t err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "miner", &pmLock);
        if (err == ESP_OK) {
            esp_pm_lock_acquire(pmLock);
            Serial.println("[INIT] Power management disabled (no sleep)");
        } else {
            Serial.println("[WARN] Could not disable power management");
        }
    #else
        Serial.println("[INIT] Power management not enabled in config");
    #endif
}

/**
 * Create FreeRTOS tasks for mining and pool communication
 * Miner tasks are only created if wallet is configured
 */
void setupTasks() {
    Serial.println("[INIT] Creating FreeRTOS tasks...");

    bool hasValidConfig = nvs_config_is_valid();

    // Stratum task (pool communication) - only if configured
    if (hasValidConfig) {
        xTaskCreatePinnedToCore(
            stratum_task,
            "Stratum",
            STRATUM_STACK,
            NULL,
            STRATUM_PRIORITY,
            &stratumTask,
            STRATUM_CORE
        );
    }

    // Monitor task (display + stats) - always runs for UI
    xTaskCreatePinnedToCore(
        monitor_task,
        "Monitor",
        MONITOR_STACK,
        NULL,
        MONITOR_PRIORITY,
        &monitorTask,
        MONITOR_CORE
    );

    // Button task (responsive UI during mining)
    // Needs 4KB+ stack for NVS writes (rotation save) and display updates
    #if defined(BUTTON_PIN) && (USE_DISPLAY || USE_OLED_DISPLAY || USE_EINK_DISPLAY)
        xTaskCreatePinnedToCore(
            button_task,
            "Button",
            4096,           // 4KB stack for NVS/flash operations in handlers
            NULL,
            5,              // Priority 5: above miner0 (1), below miner1 (19)
            &buttonTask,
            0               // Core 0 with other UI tasks
        );
    #elif defined(BUTTON_PIN)
        // Headless button task for factory reset (Issue #15 fix)
        xTaskCreatePinnedToCore(
            button_task,
            "Button",
            3072,           // Smaller stack for headless (no display calls)
            NULL,
            2,              // Low priority, just needs to run occasionally
            &buttonTask,
            0
        );
    #endif

    // Only create miner tasks if wallet is configured
    if (hasValidConfig) {
        #if (SOC_CPU_CORES_NUM >= 2)
            // Dual-core: Run miners on both cores
            // Miner on Core 1 (high priority, dedicated core)
            xTaskCreatePinnedToCore(
                miner_task_core1,
                "Miner1",
                MINER_1_STACK,
                NULL,
                MINER_1_PRIORITY,
                &miner1Task,
                MINER_1_CORE
            );

            // Miner on Core 0 (lower priority, yields to WiFi/Stratum/Display)
            xTaskCreatePinnedToCore(
                miner_task_core0,
                "Miner0",
                MINER_0_STACK,
                NULL,
                MINER_0_PRIORITY,
                &miner0Task,
                MINER_0_CORE
            );

            Serial.println("[INIT] All tasks created (dual-core mining)");
        #else
            // Single-core (C3, S2): Run only one miner task, not pinned
            // Must yield frequently to let WiFi/Stratum work
            xTaskCreate(
                miner_task_core0,
                "Miner",
                MINER_0_STACK,
                NULL,
                MINER_0_PRIORITY,
                &miner0Task
            );

            Serial.println("[INIT] All tasks created (single-core mining)");
        #endif

        // Phase 3 P3.1: mining watchdog. Sits on Core 0 at low priority,
        // polls s_stats.hashes every 5 s, soft-reboots if no progress for
        // > 30 s while WiFi+pool+miner are all reportedly healthy.
        xTaskCreatePinnedToCore(
            mining_watchdog_task,
            "MineWdt",
            3072,
            NULL,
            2,              // very low priority — must not starve mining
            &miningWdtTask,
            0               // Core 0 (Core 1 is the dedicated miner)
        );

        // Phase 3 P3.2: WiFi reconnect with exponential backoff + warning
        // screen after 5 fails in 5 min. Independent of the mining
        // watchdog so a flaky router doesn't cascade into a mining reset.
        xTaskCreatePinnedToCore(
            wifi_reconnect_task,
            "WifiWdt",
            3072,
            NULL,
            3,              // slightly above mining watchdog
            &wifiWdtTask,
            0
        );
    } else {
        Serial.println("[INIT] Monitor task created (mining disabled - no wallet)");
        Serial.println("[INIT] Configure via captive portal or SD card config.json");
    }
}

/**
 * Print startup banner
 */
void printBanner() {
    Serial.println();
    Serial.println("╔═══════════════════════════════════════════╗");
    Serial.println("║          AmeriMine for ESP32              ║");
    Serial.println("║      Solo BTC Lottery Miner               ║");
    Serial.println("║      Based on SparkMiner (GPL-3)          ║");
    Serial.println("╚═══════════════════════════════════════════╝");
    Serial.println();
}

// Mining functions are implemented in mining/miner.cpp
