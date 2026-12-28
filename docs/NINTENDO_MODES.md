# Nintendo modes: Switch 2 Pro Controller, NSO GameCube and GameCube Adapter

Five firmware modes emulate Nintendo wired USB and Bluetooth LE controllers:

| Mode | Panel name | Transport | USB VID:PID | Target |
|---|---|---|---|---|
| 17 | Switch 2 Pro Controller (Bluetooth) | Bluetooth LE | — | Switch 2 |
| 18 | Switch 2 Pro Controller | Wired USB | `057E:2069` | Switch 2 |
| 19 | GameCube Adapter | Wired USB | `057E:0337` (WUP-028) | Switch, Switch 2, Wii U, Dolphin (up to 4 controllers, port N = controller slot N) |
| 26 | NSO GameCube Controller | Wired USB | `057E:2073` | Switch 2 |
| 27 | NSO GameCube Controller (Bluetooth) | Bluetooth LE | — | Switch 2 |

**Hardware status:** all five modes are verified on hardware. Mode 19 (GameCube Adapter) was tested on a Switch 2 and on a PC with Dolphin.

## Safety and the panel

- **No WebUSB in wired modes (18, 19, 26).** The configurator panel cannot connect while the puck is in these modes. Everything for them is configured from the panel while in Steam mode (or any WebUSB mode).
- **Mode shortcut and lockout guard.** Holding the mode-shortcut modifier (back button 4 by default) + A always returns to Steam mode. Modes 18, 19 and 26 are in the firmware's lockout guard (`config.h` `modeHasWebUsb`): if mode shortcuts are off, "Remember last mode" is turned off by the firmware so a replug returns to Steam mode.
- **Descriptor guard.** Before attaching in modes 18, 19 and 26, the firmware checks its own USB descriptors byte for byte (`usb_safety.cpp`). On a mismatch it saves Steam mode and reboots instead of enumerating. Host tests check every descriptor (total length, interfaces, endpoints, no endpoint collisions) against captures of real devices.
- **Bluetooth modes (17, 27).** The puck keeps its normal USB device (CDC + WebUSB), so the panel stays connected while the controller link runs over Bluetooth LE.

## Wired Switch 2 modes (18, 26)

Source: `OpenPuck/mode_ns2_usb.cpp`, `ns2_usb_desc.h`, `ns2_proto.cpp`.

- **USB configuration:**
  - **NSO GameCube Controller (26):** `bcdDevice` 1.01, 80-byte two-interface configuration (HID with 97-byte report descriptor, interrupt IN `0x81` / OUT `0x01`, 64 bytes, 4 ms; vendor bulk `0x02` / `0x82`, 64 bytes carrying console commands), matching the genuine controller byte for byte.
  - **Pro Controller 2 (18) with USB audio on (default):** `bcdDevice` 2.01 (2.x firmware), 268-byte five-interface configuration: HID (IF0) and vendor bulk (IF1) plus a USB Audio 1.0 headset function (IF2 Audio Control with headphone-out and mic-in mute/volume; IF3/IF4 Audio Streaming, alt 0 no endpoint, alt 1 48 kHz stereo 16-bit isochronous, 192 bytes per 1 ms). Matches the genuine pad byte for byte except the two isochronous endpoint addresses: genuine `0x03`/`0x83`, puck `0x08`/`0x88` (the nRF52840's only isochronous endpoint is EP8).
  - **Pro Controller 2 (18) with USB audio off:** `bcdDevice` 1.01 (factory-firmware pad), 80-byte two-interface configuration, so Windows gets no audio device to route sound to.
- **Strings and descriptors:** both modes use device class `EF/02/01`, `bMaxPacketSize0` 64, LANGIDs `0x0409` `0x0402` `0x0801`, MS OS 1.0 string `0xEE` (vendor code `0x01`; Windows binds WinUSB to the vendor bulk interface), no BOS, and strings 1 `"Nintendo"`, 2 product name, 3 serial `"00"`, 4 `"Config_0"` (`iConfiguration`), 5 `"If_Hid"` (HID interface), 6 product name (vendor interface).
- **Protocol:** the console's init commands (`0x03`), feature/LED/SPI-read commands, and the Pro 2's GL/GR command (`0x08`/`0x02`) are answered by `ns2_proto`, a transport-independent module shared with the Bluetooth modes. Replies are sent from the USB task as each command arrives, never from `loop()`: SDL and Steam wait 100 ms per read and pair replies with requests by order only, so a late one is taken for the next block (a late serial block read as the C-stick calibration put its centre at about -16380).
- **Input:** common report `0x05`, then the native report (`0x09` for the Pro Controller 2, `0x0A` for the GameCube controller). Pro Controller 2 reports include the motion block (gyro/accel).
- **Rumble:** Pro Controller 2 HD rumble (output report `0x02`) is decoded and played on the Steam Controller's grips. The GameCube controller's single motor (output report `0x03`) is on/off and played on both grips.
- **USB audio setting (Pro Controller 2):** no audio is played or recorded — the puck discards what the host plays and sends silence, while mute/volume requests are accepted and remembered. Configured on the panel's **Joy-Con 2** tab under the **Pro Controller 2** card (**USB audio**: On by default, or Off; firmware setting `J2_PRO2_AUDIO`, Joy-Con 2 settings field 196). Read at boot and takes effect the next time the puck enumerates in mode 18; older firmware (21 entries in frame `0xBD`) does not show it. The descriptor guard (`usb_safety.cpp`, `ns2UsbCheckLayout` in `ns2_usb_desc.h`) accepts exactly the variant the setting selects, byte for byte.

## GameCube Adapter (19)

Source: `OpenPuck/mode_gc_adapter.cpp`, `gc_adapter_proto.h`.

- Enumerates as `057E:0337` (the WUP-028 adapter) for Switch, Switch 2, Wii U or Dolphin, supporting up to four controllers, one per port (port N = controller slot N).
- Sends nothing until the host sends `0x13`; after that it sends 37-byte input reports (`0x21`: one status byte plus 8 bytes per port). A port with no controller reads as unplugged, and neutral analog values are `0x80`.
- Rumble command `0x11` turns each port's motor on or off, played on that controller.
- `bMaxPacketSize0` is 64, the core's own EP0 size and the value a genuine WUP-028 (strings `WUP-028` / `15/07/2014`) reports to macOS ioreg (node-hid issue #241); HIDMaestro's profile has 8. Every other byte of the device, configuration and report descriptors is the genuine one, and the descriptor guard requires exactly them. An earlier build served 8 by repacking each EP0 data stage into 8-byte packets under TinyUSB; Windows failed it with Code 43, so that layer is gone.
- On Windows without Zadig, a genuine adapter shows Code 10 in Device Manager ("A top level collection was declared without a usage or with more than one usage"): Windows' HID parser rejects its report descriptor, and Dolphin / Slippi / SDL use it through WinUSB. Mode 19 does the same. Code 43 means enumeration itself failed, which is never expected. Windows then suspends the port, so the puck sees a sleeping host: its LED goes dark. The mode shortcuts still work there: in a mode without WebUSB the chord switches modes on a suspended bus too (it was refused before, which left a sealed puck unreachable until it was unplugged).

## Bluetooth modes (17, 27)

Source: `OpenPuck/mode_joycon2_ble.cpp`, `ns2_ble.cpp`, and a local patch to the vendored `libjoycon2` (`OpenPuck/src/libjoycon2/jc2_profile.c`, listed in `OpenPuck/src/libjoycon2/NOTICE.md`).

- Uses the same Bluetooth stack as Joy-Con 2 mode (14), parameterized by a profile: a single link (not a left/right pair), advertised product ID `0x2069` (Pro 2) or `0x2073` (GameCube), the four per-device GATT characteristic UUIDs of the real controller, its own Bluetooth address, and its own bond file (`/ns2p_bond.bin` or `/ns2g_bond.bin`) so pairing one mode does not disturb the others.
- Pairing uses the same fixed-key exchange as Joy-Con 2 (`LTK = A1 XOR B1`). Pair from the Switch 2's controller pairing screen while the puck advertises; the panel's **Advanced > Switch 2 BLE** tab manages pairings and links across modes 14, 17, and 27. Each controller type stores its own CRC-checked pairing file (`jc2_bonds.bin`, `ns2p_bond.bin`, `ns2g_bond.bin`), saved about 0.5 s after pairing completes while the link is still up via the settings journal (no LittleFS write next to a Bluetooth link), and also before a mode switch, reboot, or bootloader command. The journal keeps a `FULL` copy of each file, restored if the file is missing or damaged. Pairing anew keeps the old pairing until a console completes the new one; after 120 s without one, or on cancel or reboot, the old pairing returns. A console that connects without pairing does not replace the saved host. Commands that report the controller's address now give the address actually advertised for the current epoch, so modes 17 and 27 reconnect after a reboot.
- Uses the same commands and reports as the wired modes (with the Bluetooth command header), and decodes Bluetooth rumble writes the same way.
- **Genuine-device details (checked against the owner's pads on 2026-12-10):**
  - GAP Device Name is `"Nintendo Switch 2 Pro Controller"` (17) and `"DeviceName"` (27 — the genuine NSO GameCube controller reports that literal string); GAP Appearance is `0x03C4` (Pro 2) and `0x0A82` (GameCube).
  - Scan response is empty (address only), matching both genuine pads (Joy-Con 2 mode keeps its name there). Advertising data (including the reconnect form carrying the console address) matches both genuine pads.
  - GATT cache key (handle `0x0007`): the keys were read from the owner's genuine pads on 2026-12-10 with a spare nRF52840 running `tools/ns2_gatt_probe` via ATT Read By Type (identical before and after Nintendo pairing and encryption). The NSO GameCube controller (mode 27) serves `E4 A4 D3 2C 23 C1 19 2E` (fixture `tests/ns2_ble/fixtures/gc_gatt_probe_2026-12-10.txt`), and Pro Controller 2 (mode 17) serves the 2.x value `36 80 74 F3 A5 3D 8E 13` (fixture `tests/ns2_ble/fixtures/pro2_gatt_probe_2026-12-10.txt`; ndeadly's factory-firmware capture had `44 3D D0 15 F8 9E 93 2E`, showing the key follows the firmware). Joy-Con 2 (mode 14) serves `35 DC DF EC FC 92 EE 19` for L and `29 31 95 87 06 4C 0A 9F` for R (fixture `tests/ns2_ble/fixtures/joycon2_gatt_probe_2026-12-10.txt`).
  - Genuine-pad ATT behaviour: in modes 14, 17 and 27, ATT Read By Type of the cache key answers with handle `0x0006` (the characteristic declaration, not the value handle `0x0007`), matching every genuine pad (also seen in ndeadly's Pro Controller 2 and Joy-Con 2 captures); there is no Database Hash (`0x2B2A`, Attribute Not Found). In modes 14, 17 and 27, plain ATT Read / Read Blob answers only the CCCDs and GAP name / appearance and returns Read Not Permitted (`0x02`) for every other handle. `tests/ns2_ble` checks the full 48-attribute GameCube and Joy-Con 2 L / R tables and every read against the fixtures.
  - GameCube rumble and `0x0016` writes: the USB form is `[03][5x][a][b]` while Bluetooth writers (BlueRetro, Switch2Kit) put the motor state in byte `a`; the decoder reads either byte (2 stops, 1 runs, 0/0 is off), as PicoSwitch2 does. GameCube `0x0016` writes carry `[00][4 rumble bytes]` ahead of a command, and the command at offset 5 is answered (`ndeadly` `bluetooth_interface.md`).

## Console wake

Source: `OpenPuck/ns2_wake.{h,cpp}`, `ns2_ble_dev.{h,cpp}`.

- Hold the four back buttons + QAM for 500 ms to wake a sleeping Switch 2 (or trigger it from the panel's **Advanced > Switch 2 BLE** tab). Controlled by setting field 236 (`cfg.bin` tail `ns2Wake`, on by default; read back in status blob `p[254]` bit 2, JS `p[252]`).
- **Bluetooth modes (14, 17, 27):** adds the wake byte to the running advertisement until the console connects or 15 s pass.
- **USB modes (4, 18, 26):** Bluetooth takes the radio for a few seconds using a saved pairing (preferring the mode's own controller type first), connects, presses HOME then B four times to leave the lock screen, disconnects, and returns the radio.
- While a wake is possible, holding the five buttons together is suppressed so they reach neither the host, the console, nor the profile gesture.
- **Hardware status:** not confirmed on hardware. Prior art worked with Joy-Con 2 only, so Pro Controller 2 and NSO GameCube pairings are unproven.

## Settings and storage

- **Switch 2 tab (modes 14, 17, 18):** the Switch 2 modes share profiles and settings on the panel's **Switch 2** tab (Wave haptic style is offered here; over Bluetooth it plays as Tone). Under it, **Pro Controller 2** is its own tab (like the Elite 2 and DualSense Edge tabs), shown when the firmware reports Nintendo settings:
  - **Native GL / GR** (on/off toggle, default on): when on, GL and GR are pressed by their source buttons; when off, the back buttons follow the button map and nothing presses GL or GR.
  - **GL** and **GR** source selects: L4, R4, L5, R5, or QAM (defaults L4 and R4); disabled while **Native GL / GR** is off.
  - **USB audio** (on/off, `J2_PRO2_AUDIO`, settings field 196): on = genuine 268-byte five-interface descriptor with UAC1, off = 80-byte two-interface descriptor without audio. Takes effect on the next enumeration in mode 18; hidden on older firmware that sends 21 entries in frame `0xBD`.
- **GameCube tab (modes 19, 26, 27):** these modes share the GameCube profiles (a new profile kind with three profiles, like the other kinds) on the panel's GameCube tab:
  - **Default map:** RB → Z, LB → ZL, LT / RT → analog L / R, A/B/X/Y, D-pad, Start → Start, Steam → Home, View (Select) → Capture, QAM → C. L3 / R3 and the back buttons are unmapped.
  - **Targets offered:** A, B, X, Y, L (digital), R (digital), L / R (full pull), Z, ZL, C, Start, Home, Capture, D-pad. There is no gyro and no stick clicks (the controller has none). The firmware refuses any other code for a GameCube profile (stick clicks 7 / 8, Minus 9, PlayStation touchpad / mute, Joy-Con 2 rail buttons), and a stored profile holding one loads with that source unmapped: the first GameCube defaults left L3 / R3 on codes 7 / 8, which the panel showed as "Other (7)" / "Other (8)" and which pressed nothing.
  - **Other controls:** rumble on/off, grip strength, **L / R click at** — the percentage of the analog pull where L or R presses its digital end click (5..100, default 90; releases 5 points lower), one setting for all three modes — and **Click haptic** (per GameCube profile, record field 10, default on, `WB_CAP4` bit4): the end click pulses the trackpad on its side going down and, 6 dB softer, coming back up, as the Switch ZL / ZR click does.
  - **Analog triggers on the wire (modes 26 / 27):** a host reads each trigger against the zero point at flash `0x13140` (L, R) and full at 232: `(raw - zero) / (232 - zero)` (SDL `MapTriggerAxis`, Linux `hid-switch2`). The firmware serves the captured controller's zero points `24 25` and sends a 0..255 pull as `zero..232` (`ns2GcTriggerRaw`), so the host reads it linearly. Before, `0x13140` read as unwritten `FF FF`: every pull under about 91 % read as full and the last 9 % fell back to 0. `tests/ns2_reports` sweeps every pull through that formula.
  - **Octagonal Gate tab** (Korean "팔각 스틱", shown when the firmware reports `WB_CAP4` bit3): the GameCube stick's octagonal gate in software (`OpenPuck/gc_octagon.h`, logic; `gc_octagon_fw.cpp`, live input), with Main Stick and C-Stick set apart, per GameCube profile (profset fields 50..73):
    - **Octagonal Gate:** the output stays inside an octagon with corners at 0°, 45°, …, 315°; the radius along a direction comes from the side between its two corners (not a per-axis clamp). **Diagonal Radius** sizes the diagonal corners (70..100 %, default 100).
    - **Virtual Notches:** at the rim (**Snap Activation Radius**, default 90 % of the gate) a direction within **Notch Snap Angle** (default ±4°) of a corner is turned onto it, held until it leaves **Notch Release Angle** (default ±7°), the pull fading out between the two.
    - **Notch Haptics / Edge Haptics / Exit Haptics:** a short 0x83 tick on entering a notch, on a trackpad's first contact with the gate edge (**Edge Contact Point**, default 100 %, set apart from the clamp), and (off by default) on leaving a notch. Once per transition, never while held, at most one per 40 ms per stick. A physical stick ticks on the trackpad on its side (Main left, C right); a trackpad ticks on the trackpad that was touched, whichever stick it drives. **Haptic Strength** (default 35 %, a square-root curve onto -30..+6 dB) and **Haptic Duration** (default 18 ms). The ticks go through the relay queue at low priority: dropped when the link is down or blocked, the relay is off, USB is suspended, or two messages are already queued, so they never evict or delay rumble or other haptics.
    - **Trackpads:** in the GameCube modes a touched trackpad assigned to a stick (Trackpads tab, mirrored on this tab) drives it with its whole vector; lifting hands the stick back to the physical stick at once. Two pads on one stick: the one touched last wins (the left one on a tie). Pad coordinates are normalized so full deflection is 90 % of the pad's half-width, the margin being what Edge Haptics feels. The other modes keep their per-axis blend.
- **Storage:** `btnmap.bin` version 7, `profset.bin` with 8 profile kinds of 74 fields (1782 bytes; 75 fields / 1806 bytes and journal slot 1808 since the Xbox left-trackpad scroll), and `binds.bin` version 6 (adding a GameCube binds table). Older files migrate on first boot; a `profset.bin` with fewer fields gets the gate defaults.

## Tests and firmware budget

All tests are host tests (no hardware required):

- `tests/ns2_proto`: captured console exchanges
- `tests/ns2_reports`
- `tests/ns2_usb`: checks all three wired variants (Pro 2 audio on, Pro 2 audio off, GameCube) with the validator (total length, interfaces, endpoints, no endpoint collisions) and against the owner's genuine readings (`tests/ns2_usb/fixtures/genuine_usb_2026-12-10.json`)
- `tests/gc_adapter`
- `tests/gc_octagon`: the octagon's corners and sides, clamp, notch hysteresis, single ticks, edge contact, the actuator each tick plays on, pad priority and hand-back, the 40 ms limit, the four Adapter ports kept apart
- `tests/ns2_ble`: Bluetooth modes exercised through `libjoycon2`'s loopback link layer as a virtual console, and the GameCube controller's attribute table, reads and cache key against the owner's genuine pad (`fixtures/gc_gatt_probe_2026-12-10.txt`), the Pro Controller 2's cache key (`fixtures/pro2_gatt_probe_2026-12-10.txt`), and each Joy-Con 2 side's attribute table, reads and cache key (`fixtures/joycon2_gatt_probe_2026-12-10.txt`)
- `tests/mode_lockout`

`tools/firmware_budget.py` checks a built `.hex` against the 376,832-byte update limit and the RF journal at `0x86000`.

## Not implemented / open

- NFC / amiibo (long-term plan), controller firmware update, and headset audio streaming (the Pro 2 USB audio interfaces exist when enabled, but carry silence) are not supported.
- Pro Controller 2 USB audio endpoints are `0x08`/`0x88`, not `0x03`/`0x83` (nRF52840 hardware).

## Sources

Primary source revisions and licenses are recorded in [verification/NS2_SOURCES.lock.md](verification/NS2_SOURCES.lock.md): PicoSwitch2 (Apache-2.0), ndeadly research (facts only), linux-switch2 (GPL-2.0, facts only), switch2-pico (MIT), HIDMaestro captures (MIT), and libjoycon2 (MIT).
