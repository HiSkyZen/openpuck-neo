# Vendored libjoycon2

Upstream: https://github.com/bmmund/libjoycon2

Pinned release: **v0.1.0**
Pinned git revision: **aef70cb3a4ff42c65b887a62afebdc56895eeea9**

Vendored into OpenPuck on **2026-11-22** via `tools/sync-libjoycon2.sh`, with one
local patch (below).
Only `src/*.c`, `src/*.h`, and [LICENSE](LICENSE) are vendored; upstream tests,
examples, and protocol docs live in the upstream repository.

## Licensing and attribution

libjoycon2 is licensed under the **MIT License**. See [LICENSE](LICENSE).

- Copyright (c) 2026 Braden Mund

Protocol notes and Switch 2 Joy-Con 2 BLE / GATT / report documentation live in
[https://github.com/bmmund/libjoycon2/blob/v0.1.0/docs/protocol-map.md](https://github.com/bmmund/libjoycon2/blob/v0.1.0/docs/protocol-map.md).

## Integration contract

- OpenPuck instantiates a single static `jc2_device_t` and injects LittleFS
  bond persistence (`/jc2_bonds.bin`) via `jc2_callbacks_t`.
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

OpenPuck fills them from `OpenPuck/jc2_motion.cpp` (live gyro/accel and the
mouse pose lock, docs/JOYCON2_BLE_MODE.md).
