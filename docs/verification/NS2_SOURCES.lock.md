# Nintendo modes: primary sources (lock file)

The protocol facts, descriptors and golden fixtures behind modes 17, 18, 19, 26 and 27 come from these
revisions. Re-check a fact against the same revision before changing the code or a fixture that cites it.
Recorded 2026-12-10.

| Source | Revision | License | What OpenPuck-Neo takes from it |
|---|---|---|---|
| [notsosaelin/PicoSwitch2](https://github.com/notsosaelin/PicoSwitch2) | `34fc339c` | Apache-2.0 | Switch 2 USB personality (descriptors, WinUSB / MS OS 1.0), the command atlas (0x03 init, 0x08/0x02, SPI reads, LEDs, features), GameCube 0x0A / Pro 2 0x09 report layouts, rumble formats |
| [ndeadly/switch2_controller_research](https://github.com/ndeadly/switch2_controller_research) | `a3306b47` | none stated: facts only, no text or code copied | `bluetooth_interface.md`: the Pro Controller 2 and NSO GameCube advertising data, the four per-device GATT characteristic UUIDs, the Pro Controller 2's `0x0007` cache key and the GameCube `0x0016` layout; `commands.md`, `hid_reports.md` as a cross-check |
| [novakpetya/linux-switch2](https://github.com/novakpetya/linux-switch2) | `8b2611da` | GPL-2.0: facts only | `PROTOCOL.md`: report offsets, USB / BLE motion encoding, command header (cross-check) |
| [joshbirnholz/switch2-pico](https://github.com/joshbirnholz/switch2-pico) | `b90bf7ac` | MIT | USB-side behaviour on the console (cross-check of the init order) |
| [HIDMaestro](https://hidmaestro.org) | `5cf23115` | MIT | Captured descriptors used as golden fixtures: `tests/ns2_usb/fixtures/hidmaestro_switch2_pro.json`, `tests/gc_adapter/fixtures/hidmaestro_gamecube_adapter.json` |
| libjoycon2 (vendored, `OpenPuck/src/libjoycon2`) | see its `NOTICE.md` | MIT | Link layer, ATT, pairing (fixed B1, LTK = A1 ^ B1); the Pro 2 / GameCube profile is an OpenPuck-Neo local patch listed in that `NOTICE.md` |
| esp-cpp espp `switch2_pro` example | reference | MIT | Pairing exchange and the console's command list (cross-check) |
| Owner's genuine pads (Pro Controller 2 fw 2.x, NSO GameCube controller, Joy-Con 2 L / R) | read 2026-12-10 | measurements | USB device / configuration descriptors and strings (`tests/ns2_usb/fixtures/genuine_usb_2026-12-10.json`); Bluetooth advertising, GAP name and appearance; the NSO GameCube controller's full GATT table, ATT read behaviour and `0x0007` cache key (`tests/ns2_ble/fixtures/gc_gatt_probe_2026-12-10.txt`, read with `tools/ns2_gatt_probe`); the Pro Controller 2's 0x0007 cache key and ATT read behaviour (`tests/ns2_ble/fixtures/pro2_gatt_probe_2026-12-10.txt`); the Joy-Con 2 L / R full GATT tables, ATT read behaviour and cache keys (`tests/ns2_ble/fixtures/joycon2_gatt_probe_2026-12-10.txt`) |
| [jmonster/Switch2Kit](https://github.com/jmonster/Switch2Kit) | `1372b433` | facts only | GameCube Bluetooth rumble write form (cross-check) |
| BlueRetro `br_wl_sw2.c` / `br_hidp_sw2.c` (darthcloud) | fetched 2026-12-10 | Apache-2.0, facts only | GameCube Bluetooth rumble write form (cross-check) |
| [trevlars/switch2-controllers-linux](https://github.com/trevlars/switch2-controllers-linux) | `a0a36e6b` | MIT, facts only | Bluetooth command / GATT cross-check |

Golden fixtures are never generated from OpenPuck's own encoders: the descriptor tests compare against the
HIDMaestro captures above (and the wired descriptor tests also compare against the owner's genuine readings),
`tests/ns2_proto` replays captured console exchanges, and `tests/ns2_ble` checks the Pro Controller 2
advertisement and UUIDs byte for byte against `bluetooth_interface.md`.
