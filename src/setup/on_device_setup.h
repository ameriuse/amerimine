#pragma once

#include <Arduino.h>

#include "config/nvs_config.h"

// Run the FULL on-device setup flow (welcome → WiFi → wallet). Used at first
// boot when no valid config exists. Blocks until user completes; returns true
// if NVS was newly populated, false if aborted.
bool on_device_setup_run(miner_config_t* config);

// Re-edit JUST the WiFi credentials (used by Settings menu). Disconnects current
// network, runs scan/select/keyboard/connect, saves to NVS. Returns true on success.
bool on_device_setup_wifi_only(miner_config_t* config);

// Re-edit JUST the BTC wallet address. Pre-fills with the current saved address.
// Validates BTC format. Saves to NVS. Returns true on success.
bool on_device_setup_wallet_only(miner_config_t* config);

// Poll-based long-press detector. Call regularly (e.g. every 10–50ms) from a
// background task. Returns true ONCE per completed ≥1.5s screen press, then
// resets internally. Works regardless of display rotation (uses pressure only).
bool on_device_long_press_check();

// Open the modal Settings menu (Change WiFi / Change Wallet / Reboot / Back).
// Blocks until user picks something. Switches to portrait while open and
// returns to landscape on close. Returns true if config was modified, false
// on plain Back.
bool settings_menu_open(miner_config_t* config);

// Validate a Bitcoin address string against the same length/prefix rules the
// on-device keyboard uses (1.../3...: 26-35 chars; bc1q.../bc1p...: 42-62
// chars lowercase). Exposed for the dev-mode serial-config path.
bool isValidBtcAddress(const char* addr);

// Spawn (idempotent) a low-priority task that polls the touch panel and
// ESP.restart()s the device on any long press. Called by wifi_manager.cpp
// when entering AP-config mode so the buyer who picked the phone/QR path
// can long-press the screen to bail out back to the welcome wizard
// (otherwise WiFiManager's blocking captive portal has no exit).
void start_long_press_to_restart_watcher();
