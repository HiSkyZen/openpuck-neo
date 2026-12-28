# Vendored libjoycon2

Upstream: https://github.com/bmmund/libjoycon2

Pinned release: **v0.1.0**
Pinned git revision: **aef70cb3a4ff42c65b887a62afebdc56895eeea9**

Vendored into OpenPuck on **2026-11-22** via `tools/sync-libjoycon2.sh`, with the
local patches below.
Only `src/*.c`, `src/*.h`, and [LICENSE](LICENSE) are vendored; upstream tests,
examples, and protocol docs live in the upstream repository.

## Licensing and attribution

libjoycon2 is licensed under the **MIT License**. See [LICENSE](LICENSE).

- Copyright (c) 2026 Braden Mund

Protocol notes and Switch 2 Joy-Con 2 BLE / GATT / report documentation live in
[https://github.com/bmmund/libjoycon2/blob/v0.1.0/docs/protocol-map.md](https://github.com/bmmund/libjoycon2/blob/v0.1.0/docs/protocol-map.md).

## Integration contract

- OpenPuck instantiates a static `jc2_device_t` and injects bond persistence
  (`ns2_bonds.cpp`, one file per controller type) via `jc2_callbacks_t`.
- `jc2_ll_nrf52.c` owns `RADIO_IRQHandler`, `TIMER0_IRQHandler`, and
  `SWI0_EGU0_IRQHandler` while Joy-Con 2 BLE mode is active and exposes
  `jc2_ll_acquire_gap()` / `jc2_ll_remaining_gap_us()` / `jc2_ll_release_gap()`
  for 2.4 GHz Steam Controller ESB coexistence.
- To update to a newer upstream release, run:
  `./tools/sync-libjoycon2.sh https://github.com/bmmund/libjoycon2.git <tag>`

## Local patch (OpenPuck-Neo, 2026-12-02)

`tools/sync-libjoycon2.sh` overwrites these; re-apply after a sync:

- `jc2_types.h`: `jc2_input_t` gains `bool motion_live` and
  `uint8_t motion0c[JC2_MAX_LINKS][26]`.
- `jc2_proto.c` `jc2_proto_build_report0708`: with `motion_live` set, the
  motion block always uses the 30-byte type-0x0C layout and copies
  `motion0c[side]` into bytes 4..29 instead of the captured blobs.
- `jc2_types.h`: `jc2_input_t` gains `mouse_l_dx`, `mouse_l_dy` and
  `mouse_l_on_surface` (Joy-Con 2 L's own optical mouse); `jc2_proto.c`
  reports them on the left side in `jc2_proto_build_report0708` (bytes 9..13,
  upstream reports a mouse only on the right) and `jc2_proto_build_report05`.
- `joycon2.h` / `joycon2.c` (2026-12-08): `jc2_device_t` gains
  `accum_mouse_l_dx` / `accum_mouse_l_dy`; `jc2_set_input` accumulates the
  left mouse like the right one, and each side's notification takes and clears
  its own side's sum (`snapshot_effective_input(dev, side)`, `consume_accum`).
  Upstream accumulated the right side only, so the left reported just the last
  update's delta.

- `jc2_proto.c` / `jc2_proto.h`: `jc2_pack_side_stick` packs a stick against
  the factory calibration that `read_flash_block` serves for that side (block
  0x13080 + 40, center / max delta / min delta), and reports 0x05 and
  0x07/0x08 use it. Upstream packed 2048 + v/16 (full range at about 58% of
  the stick on the console) or center + 3/4 of that (about 78%).

## Local patch: Pro Controller 2 / NSO GameCube profile (OpenPuck-Neo, 2026-12-10)

Modes 17 and 27 run the same stack as another Switch 2 controller:

- New `jc2_profile.h` / `jc2_profile.c` (MIT, OpenPuck-Neo): `jc2_profile_t`
  (Joy-Con pair / Pro Controller 2 / NSO GameCube), the advertised PID and
  GAP name per profile, and the UUIDs of the four per-device characteristics
  (0x000E, 0x0012, 0x0016, 0x001E; facts from ndeadly
  switch2_controller_research `bluetooth_interface.md`).
- `jc2_types.h`: `jc2_config_t` gains `profile` and `ext`
  (`jc2_ext_cbs_t`: `handle_cmd`, `build_input`, with `jc2_ext_effects_t`).
- `joycon2.c`: `jc2_init` applies the profile (a non-Joy-Con profile forces
  `JC2_MODE_RIGHT_ONLY`); with a profile, `ll_cb_on_att_write` answers
  commands through `ext.handle_cmd`, and the live / read / first-CCCD input
  of 0x000A / 0x000E comes from `ext.build_input`.
- `jc2_att.c`: `attr_uuid128` takes the profile's UUID where it has one, the
  GAP name comes from `jc2_profile_name`, and the 0x0007 GATT cache key mixes
  in the profile.
- `jc2_proto.c` `jc2_proto_build_adv`: PID from the profile; the
  scan-response buffer is 31 bytes (`jc2_proto.h`, `joycon2.c`
  `start_adv_for_side`). The Pro Controller 2 and GameCube profiles send an
  empty scan response (AdvA only), as the genuine pads do; the Joy-Con pair
  keeps its name there.
- `jc2_profile.c` (2026-12-10, from the owner's genuine pads): GAP Device
  Name "Nintendo Switch 2 Pro Controller" / "DeviceName" and Appearance
  0x03C4 / 0x0A82 (`jc2_profile_appearance`, served by `jc2_att.c` at 0x002F;
  the Joy-Con pair 0x03C4 too, as the owner's Joy-Con 2 L / R; upstream 0). `jc2_profile_cache_key`: the GameCube controller's
  0x0007 value read from the owner's pad (E4 A4 D3 2C 23 C1 19 2E,
  `tests/ns2_ble/fixtures/gc_gatt_probe_2026-12-10.txt`); the Pro Controller
  2's from the owner's 2.x pad (36 80 74 F3 A5 3D 8E 13; ndeadly's
  factory-firmware capture has 44 3D D0 15 F8 9E 93 2E).
- `jc2_att.c` (2026-12-10): Read By Type of the cache service's values
  answers with the declaration's handle (0x0002 / 0x0006), as every genuine
  pad in ndeadly's captures (Joy-Con 2 included) and the owner's pads; upstream
  answered 0x0003 / 0x0007. A plain Read / Read Blob answers only the CCCDs
  and the GAP name / appearance (their declarations reading as the value) and
  is Read Not Permitted (0x02) elsewhere, as the owner's pads (all four). The
  Joy-Con 2 (L) cache key is the owner's L pad's own (35 DC DF EC FC 92 EE 19,
  `tests/ns2_ble/fixtures/joycon2_gatt_probe_2026-12-10.txt`) instead of the
  R key with bit 0 flipped; R is unchanged and matches the owner's R pad.
- `jc2_proto.c` `jc2_proto_unwrap_cmd`: under the GameCube profile a command
  also starts at offset 5 of 0x0016 ([00][4 rumble bytes][command]), the
  GameCube controller's layout.

The Joy-Con 2 pair (profile 0) behaves exactly as before
(tests/ns2_ble checks its PIDs and UUIDs; tests/joycon2 is unchanged).

## Local patch: bonds that last, and console wake (OpenPuck-Neo, 2026-12-28)

- `joycon2.c` `flush_pending_bond`: a changed bond is saved 500 ms after the
  pairing exchange, with the link up. Upstream waited for 2 s of steady input
  from every side, so a pairing the puck was unplugged after was lost.
- `joycon2.c` `jc2_start_pairing(clear)`: the old bond is kept
  (`jc2_device_t.kept_bond`) and stays the stored one until a console pairs;
  it returns after 120 s without one, or with `jc2_cancel_pairing`. Upstream
  saved the wiped bond at once. `jc2_forget` deletes for good, `jc2_save_now`
  saves before a reset. `jc2_status_t` gains `pairing`, `pairing_kept`,
  `pairing_left_s`, `wake_armed`.
- `joycon2.c` `ll_cb_on_connected`: a peer that connects replaces the stored
  console address only while there is no link key. `jc2_init`: a bond that did
  not load is not overwritten with an empty one.
- `jc2_types.h` `jc2_ext_cbs_t.on_identity`: tells the Pro Controller 2 /
  GameCube glue the new address and bond when pairing anew changes them.
- `joycon2.c` `grip_pulse_mask`: L + R for those two profiles (they have no
  rail buttons), and only after pairing anew.
- `jc2_proto.c` `jc2_proto_adv_set_wake`, `joycon2.c` `jc2_request_wake` /
  `jc2_halt`: the wake byte in the advertisement and the end of a wake
  excursion, after the same delta in upstream OpenPuck (MIT).

OpenPuck fills the motion fields from `OpenPuck/jc2_motion.cpp` (live gyro/accel and the
mouse pose lock, docs/JOYCON2_BLE_MODE.md).
