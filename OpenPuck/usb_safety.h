#pragma once
// usb_safety.h -- keeping the puck reachable over USB. It is sealed: USB is
// the only way in, so a personality that crashes the host or the firmware
// must hand the puck back to MODE_STEAM (WebUSB panel + UF2 reboot) on its
// own.
//
// Descriptor guard: usbDescGuardBeforeAttach() validates the device,
// configuration, BOS / MS OS 2.0 and (GIP) MS OS 1.0 descriptors right before
// every USBDevice.attach() (usb_desc_check.h). In a GIP mode, a Nintendo
// console mode (18 / 19 / 26: byte for byte the genuine device), or for the
// XGIP10-on-a-composite-function error in any mode, a failure never reaches
// the host: the puck saves MODE_STEAM and reboots before attaching. Other
// modes only log it, so a validator gap cannot take away a working mode.
//
// Boot guard (bootGuardBegin / bootGuardTask), counter in cfg.bin:
//   - GIP modes count every boot until the host's GIP driver sends Start
//     and stays up for BG_HEALTHY_MS (or the WebUSB panel connects); a
//     host that bugchecks on enumeration never gets there.
//   - Other modes count only boots that follow a watchdog / lockup /
//     HardFault reset; any other boot clears the count.
//   - BG_MAX_BOOTS in a row -> this boot runs MODE_STEAM, saved as the mode.
//   - In a GIP session, BG_MAX_MOUNTS bus enumerations without the host
//     ever starting GIP (a host rebooting after a crash re-enumerates us
//     from the BIOS on) -> save MODE_STEAM and reboot.
#include <stdint.h>

#define BG_MAX_BOOTS 3u
#define BG_MAX_MOUNTS 5u
#define BG_HEALTHY_MS 5000u

void bootGuardBegin(void);
void bootGuardCommit(void);
void bootGuardTask(void);
// this boot was moved to MODE_STEAM by the boot guard or descriptor guard
bool bootGuardTripped(void);

void usbDescGuardBeforeAttach(void);
// last descriptor check result (UdcErr), UDC_OK when it passed
uint8_t usbDescGuardResult(void);
