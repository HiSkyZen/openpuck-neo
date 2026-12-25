// WebUSB configuration channel: a vendor interface present in EVERY mode so the browser config panel can
// read/set runtime tunables. Binary framed protocol:
//   host->dev:  0x01                 GET  -> reply status blob
//               0x02 <field> <value> SET one byte field (see webusb_fields.cpp; lengths: webusb_ops.h)
//               0x03 <mode>          switch USB mode (0..6): persist + reboot
//               0x0B                 reboot into serial DFU (adafruit-nrfutil)
//               0x0C                 reboot into UF2 bootloader (USB mass storage)
//               0x16                 test rumble: buzz every connected controller with the current
//                                    style/strength for RUMBLE_TEST_MS (auto-stops)
//               0x35                 grip PCM stream counters -> 0xB1 frame (debug)
//               0x36                 Switch Pro HD pan test: a tone panned left-right-left twice
//               0x40 <cmd>           (v31) Joy-Con 2 pairing command: 1 = start pairing, 2 = grip pulse
//               0x41                 (v31) Joy-Con 2 status detail request -> 0xBA frame (9 bytes)
//               0x43                 (v31) hitch/connection-quality detail request -> 0xBB frame
//               0x44                 (v31) reset the quality counters/move log (acks with a blob)
//               0x45                 (v31) advanced-settings readback -> 0xBC frame (fields 170..184)
//               0x37                 (v31) paddle-profiles dump -> 0xB6 frame
//               0x38 <et> <prof> <L4> <R4> <L5> <R5>   (v31) replace one profile's paddle codes -> 0xB6
//               0x39 <et> <prof>     (v31) make a paddle profile active -> 0xB6
//               0x3B <idx>           (v31) binds blob chunk read -> 0xB2 frame (binds_fw.h)
//               0x3C <slot|0xFF>     (v31) binds live state -> 0xB9 frame (0xFE -> 0xB8 diagnostics)
//               0x3D <idx> <len> <data> (v31) binds blob chunk stage (idx 0 restarts) -> 0xB3 ack
//               0x3E                 (v31) staged binds verify/apply/save -> 0xB3 ack
//               0x3F <profile>       (v31) activate the running type's mapping profile -> 0xB3 ack
//               0x3A, 0x42           (v31) reserved: accepted and consumed as no-ops, no reply
//                                    (0x3A's link-quality snapshot already lives at 0x43/0x44 -> 0xBB)
//               0x20 <size u32> <crc32 u32>        firmware update: begin staging (disarms any previous)
//               0x21 <off u32> <len> <data...>     firmware update: sequential chunk (len<=128, %4==0)
//               0x22                 firmware update: verify staged image + COMMIT (applies on next reboot)
//               0x23                 clean reboot (after 0x22: boots into the freshly staged firmware)
//               0x24                 firmware update: abort/disarm
//               0x25 "WIPE"          FULL BOARD WIPE (debug): erase app+config+bond+bl-settings, reboot app-less
//                                    -> mounts as UF2 every boot until re-flashed (see fwupArmFullWipe)
//   dev->host:  0xA5 <len> <payload>  status blob (mode/tunables/link state/rates)
//               0xAD <len> <payload>  RF recovery status frame (see RfRecoveryStatus)
//               0xAB 5 <status> <nextOff u32>  firmware-update ack, one per 0x20/0x21/0x22/0x24 (fw_update.h)
//               0xBA 9 <payload>      (v31) Joy-Con 2 status detail, answering 0x41
//               0xBB <len> <payload>  (v31) hitch/connection-quality readout, answering 0x43
//               0xBC 16 <payload>     (v31) advanced settings, answering 0x45 (docs/PROTOCOL.md 10.3)
//               0xB2 <2+n> <idx> <total> <data>  (v31) binds blob chunk, answering 0x3B
//               0xB3 3 <op> <ok> <profile>       (v31) ack for 0x3D / 0x3E / 0x3F
//               0xB6 <len> <payload>  (v31) paddle profiles (ver, profile count, active per type, then
//                                    per type per profile L4 R4 L5 R5), answering 0x37..0x39
//               0xB8 <len> <payload>             (v31) binds/kbm diagnostics, answering 0x3C 0xFE
//               0xB9 25 <payload>                (v31) binds live state, answering 0x3C
// No setLandingPage() on purpose -- it would pop a Chrome "open <url>?" notification on every plug-in.
#pragma once
#include <Adafruit_TinyUSB.h>

extern Adafruit_USBD_WebUSB usb_web;

void webusbInit(); // register the SOF-driven blob sender; call once from setup() after usbTxBegin()
void webusbPoll(); // drain host commands + reply; call every loop()
