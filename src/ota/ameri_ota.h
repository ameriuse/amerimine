// AmeriMine — over-the-air firmware update.
//
// Wraps Arduino's ArduinoOTA with a per-device password derived from the
// WiFi MAC (same scheme as the AP password), and an MDNS hostname of
// "amerimine-XXXX" so the device shows up by name in `arduino-cli` /
// `pio device list`.
//
// Call ameri_ota_setup() once after WiFi is connected. The library spawns
// its own background task; we don't need to call ArduinoOTA.handle() from
// the main loop.

#pragma once

void ameri_ota_setup();
