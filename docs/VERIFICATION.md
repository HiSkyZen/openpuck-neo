# Hardware verification status and known limits

Host test suites (`tests/*/run.py`) and firmware builds run in CI, but host tests do not replace physical hardware testing. This page records which modes have been verified on real hardware, known limits, and features that still await hardware confirmation. For sealed-puck recovery paths, see [RECOVERY.md](RECOVERY.md). Modes inherited from upstream OpenPuck (0-13) count as Verified because they work on hardware there (mode 13 passed authentication on a real PS5 with a P5 NEX Plus adapter). A single-HID variant follows its base mode on a PC.

## Per-mode verification status

Mode IDs match `OpenPuck/config.h`.

| ID | Mode | WebUSB | Hardware status | Notes / limits |
|---|---|---|---|---|
| 0 | Steam | yes | Verified | Puck protocol for Steam Input; keyboard/mouse fallback without Steam. Only mode supporting in-panel firmware updates. |
| 1 | Xbox 360 (PC) | yes | Verified | PC XInput controller with right-trackpad mouse. |
| 2 | Switch HORIPAD | yes | Verified | Basic Switch buttons and sticks; no gyro or rumble. |
| 3 | Lizard | yes | Verified | Keyboard and mouse even while Steam runs. |
| 4 | Switch Pro | yes | Verified | Gyro and HD rumble. |
| 5 | DualSense | yes | Verified | Gyro, touchpad, 4-channel USB audio haptics, controller speaker. |
| 6 | DualShock 4 | yes | Verified | Gyro and touchpad. |
| 7 | DualSense (single HID) | no | Verified | Single-HID PC personality; one controller; disconnects panel. |
| 8 | DualShock 4 (single HID) | no | Verified | Single-HID PC personality; one controller; disconnects panel. |
| 9 | DualShock 3 / PS3 | no | Verified | Motion and rumble for PS3; disconnects panel. |
| 10 | Original Xbox | yes | Verified | Controller S for Original Xbox. |
| 11 | DirectInput | yes | Verified | Two joysticks exposing all analog axes; input only. |
| 12 | SInput | yes | Verified | Open SDL-native protocol (requires SDL 3.4+ / current Steam). |
| 13 | DualSense console (PS5) | no | Verified | Requires MAX3421E adapter and P5General auth adapter ([PS5_AUTH.md](PS5_AUTH.md)); disconnects panel. |
| 14 | Joy-Con 2 (BLE) | yes | Verified | Core BLE mode verified on hardware; HD Rumble 2 remains unverified ([JOYCON2_BLE_MODE.md](JOYCON2_BLE_MODE.md)). |
| 15 | Xbox 360 console | no | Verified (PC only) | Verified on a PC only; acceptance by a real Xbox 360 console is NOT verified ([XBOX360.md](XBOX360.md)); disconnects panel. |
| 16 | (reserved) | - | - | Kept for Xbox Series X (Auth Adapter). |
| 17 | Switch 2 Pro Controller (Bluetooth) | yes | Verified | Switch 2 Pro Controller over Bluetooth ([NINTENDO_MODES.md](NINTENDO_MODES.md)). |
| 18 | Switch 2 Pro Controller (USB) | no | Verified | Wired `057E:2069` with optional USB audio ([NINTENDO_MODES.md](NINTENDO_MODES.md)); disconnects panel. |
| 19 | GameCube Adapter | no | Verified | WUP-028 (`057E:0337`), 4 ports ([NINTENDO_MODES.md](NINTENDO_MODES.md)); disconnects panel. |
| 20 | Xbox Series X\|S (GIP) | no | Verified | Genuine wired pad over GIP with impulse triggers; listed by Steam as "Xbox One" (see Known limits); disconnects panel ([XBOX_GIP.md](XBOX_GIP.md)). |
| 21 | Xbox Elite Series 2 (GIP) | no | Partially verified | Works on hardware; not every Elite feature confirmed ([XBOX_GIP.md](XBOX_GIP.md)); disconnects panel. |
| 22 | DualSense Edge | yes | Verified (PC only) | Gyro, split trackpad, Fn buttons, paddles, and USB audio. |
| 23 | DualSense Edge (single HID) | no | Verified (PC only) | Single-HID Edge with USB audio; one controller; disconnects panel. |
| 24 | Xbox Series X\|S (single HID) | no | Verified (PC only) | GIP data interface alone (one interface instead of three); disconnects panel. |
| 25 | Xbox Elite Series 2 (single HID) | no | Partially verified (PC only) | GIP data interface alone (one interface instead of three); disconnects panel. |
| 26 | NSO GameCube Controller (USB) | no | Verified | Wired `057E:2073` for Switch 2 ([NINTENDO_MODES.md](NINTENDO_MODES.md)); disconnects panel. |
| 27 | NSO GameCube Controller (Bluetooth) | yes | Verified | NSO GameCube Controller over Bluetooth ([NINTENDO_MODES.md](NINTENDO_MODES.md)). |

## Known limits

- **Steam lists Xbox Series X|S modes (20, 24) as an "Xbox One" controller:** every GIP mode sends a Hello device ID with the `7E ED 8x` prefix, which the Xbox Accessories app requires; without it, the app reports the pad as needing an update ("firmware corrupt"). This is an accepted trade-off.
- **In-panel firmware updates require Steam mode:** a transfer in PS5 mode stalled, so the panel asks you to switch to Steam mode first.
- **Modes without WebUSB disconnect the panel:** modes 7, 8, 9, 13, 15, 18, 19, 20, 21, 23, 24, 25, and 26 do not expose the WebUSB interface. Return to Steam mode with the shortcut modifier + A.
- **Single-HID PlayStation and GIP modes present one controller:** the single-HID PlayStation modes (7, 8, 23) and the GIP modes (20, 21, 24, 25) present one controller rather than multi-slot dynamic mounting.
- **Console hardware requirements and limits:** Xbox 360 console acceptance (mode 15) is unverified on a real console. PS5 console mode (13) requires an external MAX3421E USB host shield and a P5General auth adapter ([PS5_AUTH.md](PS5_AUTH.md)).

## Features still unverified on hardware

The following subsystems pass host tests (`tests/*/run.py`) and firmware compilation (`make build`), but still need confirmation on physical hardware:

| Area | Unverified items | How to verify |
|---|---|---|
| Joy-Con 2 additions (mode 14) | HD Rumble 2 playback and amplitude scale (`JC2_RUMBLE_AMP_FULL`), live gyro/accel axis signs, mouse pose lock, left Joy-Con mouse fields and pose | Test on a Switch 2 with rumble, gyro aiming, and both trackpads as mice ([JOYCON2_BLE_MODE.md](JOYCON2_BLE_MODE.md)) |
| Elite Series 2 features (mode 21) | Full Xbox Accessories app profile write/commit round-trips, shift slot B, stick/trigger curves, and Quick Access + Start profile stepping | Edit profiles in the Xbox Accessories app, commit, power-cycle, and step profiles with Quick Access + Start |
| Gyro gates, dampening, and Lizard gyro mouse | Grip-sense gyro gating (ALWAYS/EITHER/BOTH/LEFT/RIGHT), button-group dampening and release-hold timing, Lizard gyro mouse steering styles (yaw/roll/player-space) and tilted-grip player-space | Test in DS4/DS5/Switch modes with a host gyro viewer, and in Lizard mode on a desktop aim test |
| RF hitch-aware channel moves | Hitch moves under real Wi-Fi congestion (opt-in, default off), two-controller cohort stats, `0x43`/`0x44` (`0xBB`) quality readout on the Advanced page | Enable hitch moves next to active Wi-Fi traffic; check `0xBB` readout and move log in the panel |
| Console mode (15) | Xbox 360 xSM3 auth on a real Xbox 360 | Follow [XBOX360.md](XBOX360.md) |
| Button binds, macros, and paddle profiles | On-device KEY/MOUSE bind execution, two-button binds, macro timing, Joy-Con 2 binds table, host detection (`/host.bin`), on-controller paddle learn flow, and `/binds.bin` persistence | Bind keys, combos, two-button binds, and macros on the Advanced page; test across reboot and profile switches |
| Analog pressure and trackpad haptics | Trackpad pressure scale for PS3/Original Xbox analog pressure (fields 164..169); puck-generated trackpad tick spacing and tick strength | Test analog pressure on PS3 / Original Xbox; test non-default tick spacing and click/tick strength sliders |
| WebUSB v30/v31 cross-version | Older v30 panel against v31 firmware and v31 panel against v30 firmware degrading safely | Connect a v30 panel build to current firmware and current panel to a v30 firmware build |
| Advanced settings round-trip | Fields 170..188 and op `0x45` (`0xBC`) persistence across reboot on real hardware | Change settings on the Advanced page, wait 2 seconds, power-cycle, and confirm readback |
| Switch 2 BLE pairing persistence (modes 14, 17, 27) | Saving pairings through the settings journal (~0.5 s after pairing with the link up), reconnect after mode switch, reboot, or power loss in modes 14, 17, and 27, keeping the old pairing during pair-anew, and backup restore; checked only by host tests (`tests/ns2_pairing`) | Pair in each of modes 14, 17, and 27, wait 1 second, then test reconnect after a mode switch, reboot, and power loss; test pair-anew cancel/timeout and panel export/import |
| Switch 2 console wake (modes 4, 14, 17, 18, 26, 27) | Waking a sleeping Switch 2 by holding the four back buttons + QAM for 500 ms in Bluetooth modes (14, 17, 27) and USB modes (4, 18, 26), across Joy-Con 2, Pro Controller 2, and NSO GameCube pairings (prior art worked with Joy-Con 2 only, so Pro Controller 2 and NSO GameCube pairings are unproven); checked only by host tests (`tests/ns2_wake`) | Put a paired Switch 2 to sleep and trigger wake in each of modes 4, 14, 17, 18, 26, and 27 with each pairing type, confirming wake, lock-screen unlock in USB modes, and clean radio return |
