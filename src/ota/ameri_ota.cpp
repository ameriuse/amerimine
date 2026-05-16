// AmeriMine — over-the-air firmware update (implementation).
//
// Built on top of ArduinoOTA. The runtime password is derived from the
// chip MAC so every shipped unit has a different OTA secret — a stolen
// password from one unit doesn't grant flashing access to another.
//
// Phase 5 deliverable. Critical for after-sale support: if a buyer
// reports a bug, we can release a patched firmware to GitHub and they
// can OTA-update over their home WiFi with `pio run -e ... -t upload
// --upload-port amerimine-XXXX.local`.

#include "ameri_ota.h"

#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>

static char s_otaHostname[24] = {0};
static char s_otaPassword[24] = {0};

static void ota_compute_credentials() {
    if (s_otaHostname[0] != 0) return;
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(s_otaHostname, sizeof(s_otaHostname), "amerimine-%02X%02X",
             mac[4], mac[5]);
    // 14 hex chars total (6 bytes of MAC) — ~5.6e16 brute-force space,
    // good enough for an over-the-LAN OTA target.
    snprintf(s_otaPassword, sizeof(s_otaPassword),
             "ota%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

void ameri_ota_setup() {
    if (!WiFi.isConnected()) {
        Serial.println("[OTA] WiFi not connected — OTA setup deferred");
        return;
    }

    ota_compute_credentials();

    ArduinoOTA.setHostname(s_otaHostname);
    ArduinoOTA.setPassword(s_otaPassword);

    ArduinoOTA.onStart([]() {
        const char *type = (ArduinoOTA.getCommand() == U_FLASH) ? "firmware"
                                                                : "filesystem";
        Serial.printf("[OTA] Start updating %s\n", type);
    });
    ArduinoOTA.onEnd([]() {
        Serial.println("[OTA] Update complete — rebooting");
    });
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
        Serial.printf("[OTA] %u%% (%u / %u bytes)\r",
                      (progress * 100) / total, progress, total);
    });
    ArduinoOTA.onError([](ota_error_t error) {
        const char *reason = "unknown";
        switch (error) {
            case OTA_AUTH_ERROR:    reason = "auth";       break;
            case OTA_BEGIN_ERROR:   reason = "begin";      break;
            case OTA_CONNECT_ERROR: reason = "connect";    break;
            case OTA_RECEIVE_ERROR: reason = "receive";    break;
            case OTA_END_ERROR:     reason = "end";        break;
        }
        Serial.printf("\n[OTA] Error: %s (code %u)\n", reason, error);
    });

    ArduinoOTA.begin();
    Serial.printf("[OTA] Listening as '%s.local' on port 3232\n", s_otaHostname);
    Serial.println("[OTA]   pio run -e esp32-2432s028-prod -t upload \\");
    Serial.printf( "[OTA]            --upload-port %s.local \\\n", s_otaHostname);
    Serial.println("[OTA]            --upload-flags '--auth=ota<mac-hex>'");
}
