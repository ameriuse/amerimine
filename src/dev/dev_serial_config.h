// AmeriMine — dev-only serial config interface.
//
// Compiled into the firmware ONLY when -D AMERIMINE_DEV_SERIAL_CFG=1 is set
// on the PlatformIO command line / build flags. Used to drive the device's
// initial setup from a host script over the UART instead of the on-device
// touch keyboard wizard, so end-to-end mining can be verified in CI / by a
// developer without poking the screen.
//
// MUST NOT be enabled in production / ship builds. Buyer-facing units
// must use the touch wizard so they enter their own credentials.

#pragma once

#if defined(AMERIMINE_DEV_SERIAL_CFG)
void dev_serial_config_start();
#endif
