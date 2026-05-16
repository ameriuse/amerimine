// AmeriMine — dev-only serial config interface (implementation).
// See dev_serial_config.h for purpose / safety notes.

#include "dev_serial_config.h"

#if defined(AMERIMINE_DEV_SERIAL_CFG)

#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <board_config.h>
#include "../config/nvs_config.h"
#include "../stratum/stratum.h"

// on_device_setup.cpp defines isValidBtcAddress inside an anonymous namespace,
// so we can't link to it from this TU. Duplicate the (tiny) logic here.
static bool isValidBtcAddress(const char *addr) {
    if (!addr || !addr[0]) return false;
    const size_t len = strlen(addr);
    if (len < 26 || len > 62) return false;
    if (addr[0] == '1' || addr[0] == '3') {
        return len >= 26 && len <= 35;
    }
    if (len >= 4 && addr[0] == 'b' && addr[1] == 'c' && addr[2] == '1' &&
        (addr[3] == 'q' || addr[3] == 'p')) {
        for (size_t i = 0; i < len; i++) {
            const char c = addr[i];
            if (c >= 'A' && c <= 'Z') return false;
        }
        return len >= 42 && len <= 62;
    }
    return false;
}

static char s_pendingSsid[64]   = {0};
static char s_pendingPass[80]   = {0};
static char s_pendingWallet[96] = {0};

static String readLine(uint32_t timeoutMs) {
    String line;
    const uint32_t start = millis();
    while (millis() - start < timeoutMs) {
        while (Serial.available()) {
            char c = (char)Serial.read();
            if (c == '\n') {
                line.trim();
                return line;
            }
            if (c == '\r') continue;
            if (line.length() < 200) line += c;
        }
        vTaskDelay(10 / portTICK_PERIOD_MS);
    }
    return line;
}

static void cmd_help() {
    Serial.println("[DEV] commands:");
    Serial.println("[DEV]   setssid <text>     - set WiFi SSID (spaces allowed)");
    Serial.println("[DEV]   setpass <text>     - set WiFi password");
    Serial.println("[DEV]   setwallet <addr>   - set BTC wallet (validated)");
    Serial.println("[DEV]   show               - dump pending config");
    Serial.println("[DEV]   commit             - persist to NVS and reboot");
    Serial.println("[DEV]   wipe               - clear NVS and reboot");
    Serial.println("[DEV]   status             - print runtime state");
}

static void cmd_status() {
    Serial.printf("[DEV] heap=%u  uptime=%lus  wifi=%d  pool=%d\n",
                  ESP.getFreeHeap(),
                  (unsigned long)(millis() / 1000),
                  WiFi.isConnected() ? 1 : 0,
                  stratum_is_connected() ? 1 : 0);
    miner_config_t *cfg = nvs_config_get();
    Serial.printf("[DEV] saved ssid='%s' wallet=%.10s...\n",
                  cfg->ssid, cfg->wallet);
}

static void cmd_wipe() {
    Serial.println("[DEV] Wiping all NVS namespaces...");
    Preferences p;
    if (p.begin("sparkminer", false)) { p.clear(); p.end(); Serial.println("[DEV]   sparkminer cleared"); }
    if (p.begin("am_stats", false))   { p.clear(); p.end(); Serial.println("[DEV]   am_stats cleared"); }
    WiFi.disconnect(true, true);
    Serial.println("[DEV] Done. Restarting in 1s.");
    delay(1000);
    ESP.restart();
}

static void cmd_show() {
    Serial.printf("[DEV] pending: ssid='%s' (%dB)  pass=%s (%dB)  wallet=%.10s... (%dB)\n",
                  s_pendingSsid,   (int)strlen(s_pendingSsid),
                  strlen(s_pendingPass) > 0 ? "(set)" : "(unset)",
                                   (int)strlen(s_pendingPass),
                  s_pendingWallet, (int)strlen(s_pendingWallet));
}

static void cmd_commit() {
    if (s_pendingSsid[0] == 0) {
        Serial.println("[DEV] commit FAILED — no ssid set");
        return;
    }
    if (s_pendingWallet[0] == 0) {
        Serial.println("[DEV] commit FAILED — no wallet set");
        return;
    }
    if (!isValidBtcAddress(s_pendingWallet)) {
        Serial.println("[DEV] commit FAILED — wallet failed validation");
        return;
    }
    miner_config_t *cfg = nvs_config_get();
    strncpy(cfg->ssid,         s_pendingSsid,   MAX_SSID_LENGTH);
    cfg->ssid[MAX_SSID_LENGTH] = '\0';
    strncpy(cfg->wifiPassword, s_pendingPass,   MAX_PASSWORD_LEN);
    cfg->wifiPassword[MAX_PASSWORD_LEN] = '\0';
    strncpy(cfg->wallet,       s_pendingWallet, MAX_WALLET_LEN);
    cfg->wallet[MAX_WALLET_LEN] = '\0';

    // Pool defaults — only fill if blank so a previous setting wins.
    if (cfg->poolUrl[0] == 0)      strncpy(cfg->poolUrl,      DEFAULT_POOL_URL,  MAX_POOL_URL_LEN);
    if (cfg->poolPort == 0)        cfg->poolPort = DEFAULT_POOL_PORT;
    if (cfg->poolPassword[0] == 0) strncpy(cfg->poolPassword, DEFAULT_POOL_PASS, MAX_PASSWORD_LEN);
    if (cfg->workerName[0] == 0)   snprintf(cfg->workerName, sizeof(cfg->workerName), "amerimine-dev");
    cfg->usePoolFailover = true;

    if (!nvs_config_save(cfg)) {
        Serial.println("[DEV] commit FAILED — nvs_config_save() returned false");
        return;
    }
    Serial.println("[DEV] *** COMMITTED ***");
    Serial.printf("[DEV] ssid='%s'  wallet=%.10s...%.6s\n",
                  cfg->ssid, cfg->wallet, cfg->wallet + strlen(cfg->wallet) - 6);
    Serial.println("[DEV] Restarting in 2s — mining should start within 30-60s.");
    delay(2000);
    ESP.restart();
}

static void handle_command(const String &line_in) {
    String line = line_in;
    line.trim();
    if (line.length() == 0) return;

    const int sp = line.indexOf(' ');
    String cmd  = (sp >= 0) ? line.substring(0, sp) : line;
    String arg  = (sp >= 0) ? line.substring(sp + 1) : String("");
    arg.trim();
    cmd.toLowerCase();

    if (cmd == "help" || cmd == "?") { cmd_help();   return; }
    if (cmd == "status")             { cmd_status(); return; }
    if (cmd == "show")               { cmd_show();   return; }
    if (cmd == "wipe")               { cmd_wipe();   return; }
    if (cmd == "commit")             { cmd_commit(); return; }

    if (cmd == "setssid") {
        if (arg.length() == 0) { Serial.println("[DEV] setssid: empty arg rejected"); return; }
        strncpy(s_pendingSsid, arg.c_str(), sizeof(s_pendingSsid) - 1);
        s_pendingSsid[sizeof(s_pendingSsid) - 1] = '\0';
        Serial.printf("[DEV] ssid set to: '%s' (%d chars)\n",
                      s_pendingSsid, (int)strlen(s_pendingSsid));
        return;
    }
    if (cmd == "setpass") {
        // Empty pass means open WiFi network, allow it.
        strncpy(s_pendingPass, arg.c_str(), sizeof(s_pendingPass) - 1);
        s_pendingPass[sizeof(s_pendingPass) - 1] = '\0';
        Serial.printf("[DEV] pass set (%d chars, hidden)\n", (int)strlen(s_pendingPass));
        return;
    }
    if (cmd == "setwallet") {
        if (!isValidBtcAddress(arg.c_str())) {
            Serial.printf("[DEV] setwallet REJECTED: '%s' fails BTC validation\n",
                          arg.c_str());
            return;
        }
        strncpy(s_pendingWallet, arg.c_str(), sizeof(s_pendingWallet) - 1);
        s_pendingWallet[sizeof(s_pendingWallet) - 1] = '\0';
        Serial.printf("[DEV] wallet set: %.10s...%.6s\n",
                      s_pendingWallet,
                      s_pendingWallet + strlen(s_pendingWallet) - 6);
        return;
    }

    Serial.printf("[DEV] unknown command: '%s' (type 'help')\n", cmd.c_str());
}

static void dev_serial_task(void *param) {
    // Give the rest of boot a moment to settle so we don't interleave with
    // the boot banner.
    vTaskDelay(800 / portTICK_PERIOD_MS);

    Serial.println();
    Serial.println("============================================================");
    Serial.println("[DEV] AmeriMine SERIAL CONFIG ACTIVE");
    Serial.println("[DEV]   Build flag AMERIMINE_DEV_SERIAL_CFG=1 was set.");
    Serial.println("[DEV]   Type 'help' for commands.");
    Serial.println("[DEV]   DO NOT ship a unit built with this flag.");
    Serial.println("============================================================");
    Serial.println();

    for (;;) {
        const String line = readLine(2000);
        if (line.length() > 0) {
            handle_command(line);
        }
    }
}

void dev_serial_config_start() {
    xTaskCreatePinnedToCore(dev_serial_task, "DevSer", 4096, NULL,
                            1,         // very low priority — must not starve mining
                            NULL,
                            0);        // Core 0 (UI / network core)
}

#endif // AMERIMINE_DEV_SERIAL_CFG
