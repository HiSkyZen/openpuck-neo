# Nintendo modes: Switch 2 Pro Controller, NSO GameCube and GameCube Adapter

Five firmware modes emulate Nintendo wired USB and Bluetooth LE controllers:

| Mode | Panel name | Transport | USB VID:PID | Target |
|---|---|---|---|---|
| 17 | Switch 2 Pro Controller (Bluetooth) | Bluetooth LE | — | Switch 2 |
| 18 | Switch 2 Pro Controller | Wired USB | `057E:2069` | Switch 2 |
| 19 | GameCube Adapter | Wired USB | `057E:0337` (WUP-028) | Switch, Switch 2, Wii U, Dolphin (up to 4 controllers, port N = controller slot N) |
| 26 | NSO GameCube Controller | Wired USB | `057E:2073` | Switch 2 |
| 27 | NSO GameCube Controller (Bluetooth) | Bluetooth LE | — | Switch 2 |

**Hardware status:** all five modes are unverified on real consoles.

## Safety and the panel

- **No WebUSB in wired modes (18, 19, 26).** The configurator panel cannot connect while the puck is in these modes. Everything for them is configured from the panel while in Steam mode (or any WebUSB mode).
- **Mode shortcut and lockout guard.** Holding the mode-shortcut modifier (back button 4 by default) + A always returns to Steam mode. Modes 18, 19 and 26 are in the firmware's lockout guard (`config.h` `modeHasWebUsb`): if mode shortcuts are off, "Remember last mode" is turned off by the firmware so a replug returns to Steam mode.
- **Descriptor guard.** Before attaching in modes 18, 19 and 26, the firmware checks its own USB descriptors byte for byte (`usb_safety.cpp`). On a mismatch it saves Steam mode and reboots instead of enumerating. Host tests check every descriptor (total length, interfaces, endpoints, no endpoint collisions) against captures of real devices.
- **Bluetooth modes (17, 27).** The puck keeps its normal USB device (CDC + WebUSB), so the panel stays connected while the controller link runs over Bluetooth LE.

## Wired Switch 2 modes (18, 26)

Source: `OpenPuck/mode_ns2_usb.cpp`, `ns2_usb_desc.h`, `ns2_proto.cpp`.

- **USB configuration:** 80 bytes, two interfaces:
  - HID interface with a 97-byte report descriptor, interrupt IN `0x81` / OUT `0x01`, 64 bytes, 4 ms.
  - Vendor bulk interface (`0x02` / `0x82`, 64 bytes) carrying console commands; Windows binds WinUSB to it through MS OS 1.0 descriptors.
- **Protocol:** the console's init commands (`0x03`), feature/LED/SPI-read commands, and the Pro 2's GL/GR command (`0x08`/`0x02`) are answered by `ns2_proto`, a transport-independent module shared with the Bluetooth modes.
- **Input:** common report `0x05`, then the native report (`0x09` for the Pro Controller 2, `0x0A` for the GameCube controller). Pro Controller 2 reports include the motion block (gyro/accel).
- **Rumble:** Pro Controller 2 HD rumble (output report `0x02`) is decoded and played on the Steam Controller's grips. The GameCube controller's single motor (output report `0x03`) is on/off and played on both grips.
- **Not emulated:** the genuine Pro Controller 2's headset audio interfaces (the real device has more interfaces), so the descriptor differs from a genuine one there.

## GameCube Adapter (19)

Source: `OpenPuck/mode_gc_adapter.cpp`, `gc_adapter_proto.h`.

- Enumerates as `057E:0337` (the WUP-028 adapter) for Switch, Switch 2, Wii U or Dolphin, supporting up to four controllers, one per port (port N = controller slot N).
- Sends nothing until the host sends `0x13`; after that it sends 37-byte input reports (`0x21`: one status byte plus 8 bytes per port). A port with no controller reads as unplugged, and neutral analog values are `0x80`.
- Rumble command `0x11` turns each port's motor on or off, played on that controller.
- Deviation from genuine hardware: the control endpoint reports 64 bytes where a genuine adapter reports 8.

## Bluetooth modes (17, 27)

Source: `OpenPuck/mode_joycon2_ble.cpp`, `ns2_ble.cpp`, and a local patch to the vendored `libjoycon2` (`OpenPuck/src/libjoycon2/jc2_profile.c`, listed in `OpenPuck/src/libjoycon2/NOTICE.md`).

- Uses the same Bluetooth stack as Joy-Con 2 mode (14), parameterized by a profile: a single link (not a left/right pair), advertised product ID `0x2069` (Pro 2) or `0x2073` (GameCube), the four per-device GATT characteristic UUIDs of the real controller, its own Bluetooth address, and its own bond file (`/ns2p_bond.bin` or `/ns2g_bond.bin`) so pairing one mode does not disturb the others.
- Pairing uses the same fixed-key exchange as Joy-Con 2 (`LTK = A1 XOR B1`). Pair from the Switch 2's controller pairing screen while the puck advertises; the panel's **Advanced > Joy-Con 2** card works in these modes as well.
- Uses the same commands and reports as the wired modes (with the Bluetooth command header), and decodes Bluetooth rumble writes the same way.

## Settings and storage

- **Joy-Con 2 tab (modes 14, 17, 18):** the Switch 2 modes share the Joy-Con 2 profiles and settings on the panel's Joy-Con 2 tab. Its **Pro Controller 2** card configures GL / GR:
  - **Pressed by their own buttons** (default): selects the GL button source (default L4) and GR button source (default R4).
  - **Follow the button map**: the back buttons do what the button map says and nothing presses GL or GR.
- **GameCube tab (modes 19, 26, 27):** these modes share the GameCube profiles (a new profile kind with three profiles, like the other kinds) on the panel's GameCube tab:
  - **Default map:** RB → Z, LB → ZL, LT / RT → analog L / R, A/B/X/Y, D-pad, Start → Start, Steam → Home, View (Select) → Capture, QAM → C.
  - **Targets offered:** A, B, X, Y, L (digital), R (digital), L / R (full pull), Z, ZL, C, Start, Home, Capture, D-pad. There is no gyro and no stick clicks (the controller has none).
  - **Other controls:** rumble on/off, grip strength, and **L / R click at** — the percentage of the analog pull where L or R presses its digital end click (5..100, default 90; releases 5 points lower).
- **Storage:** `btnmap.bin` version 7, `profset.bin` with 8 profile kinds, and `binds.bin` version 6 (adding a GameCube binds table). Older files migrate on first boot.

## Tests and firmware budget

All tests are host tests (no hardware required):

- `tests/ns2_proto`: captured console exchanges
- `tests/ns2_reports`
- `tests/ns2_usb`
- `tests/gc_adapter`
- `tests/ns2_ble`: Bluetooth modes exercised through `libjoycon2`'s loopback link layer as a virtual console
- `tests/mode_lockout`

`tools/firmware_budget.py` checks a built `.hex` against the 376,832-byte update limit and the RF journal at `0x86000`.

## Not implemented / open

- All five modes are unverified on real consoles.
- Headset audio (Pro 2 USB), NFC / amiibo, and controller firmware update are not supported.
- The Bluetooth GAP device names (`Pro Controller`, `GameCube Controller`) are inferred, not captured.
- The GATT database cache key (handle `0x0007`) differs from a genuine controller's (its real values are unknown).
- The GameCube rumble byte layout over Bluetooth is inferred from the USB one.

## Sources

Primary source revisions and licenses are recorded in [verification/NS2_SOURCES.lock.md](verification/NS2_SOURCES.lock.md): PicoSwitch2 (Apache-2.0), ndeadly research (facts only), linux-switch2 (GPL-2.0, facts only), switch2-pico (MIT), HIDMaestro captures (MIT), and libjoycon2 (MIT).
