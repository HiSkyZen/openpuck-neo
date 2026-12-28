# Mode 14 (MODE_SW_JC2): Joy-Con 2 BLE

Port of upstream PR #343 (commit `c341e20` on `512a406`, vendor commit `d306df0`
= libjoycon2 v0.1.0) onto the consolidated mode table
([archive/analysis/0002-mode-consolidation-design.md](archive/analysis/0002-mode-consolidation-design.md), C3).
Audit: [archive/audit/joycon2-ble.md](archive/audit/joycon2-ble.md).

**Hardware status:** Joy-Con 2 BLE mode (mode 14) is verified on real hardware.
HD Rumble 2 and the newer motion/left-mouse additions below remain unverified on
hardware. See [VERIFICATION.md](VERIFICATION.md).

## HD Rumble 2, gyro and the mouse pose (added in OpenPuck-Neo; HD Rumble 2 unverified on hardware)

- **HD Rumble 2 (Switch 2 → Joy-Con 2 → SC2 haptics).** `on_rumble` is
  registered (task context). `jc2_rumble.cpp` decodes each write (0x0012, or
  the 17/33-byte prefix on 0x0016): one 16-byte LRA block after a flag byte,
  `0x50|seq` playing / `0x10|seq` silent, three 5-byte frames of four 10-bit
  fields (low freq, low amp, high freq, high amp; freq code c →
  10·2^((c−1)/96) Hz), per aomona/libjoy2 `joy2-protocol` (verified on
  Joy-Con 2 hardware). Per band the peak of the three frames is played; codes
  below 9 are silence; code 512 and up is full strength (provisional, the
  console's full-strength code is not measured). Left Joy-Con → left
  grip/pad, right → right. The HD style feeds the existing HD renderer
  (`hapticSwitchPitch`, Switch Pro's path; the wave style plays as tones in
  mode 14 because the time-sliced radio has no room for a PCM stream); the
  other rumble styles go through 0x80 rumble. Stops: a silent block, 250 ms
  without a write from that side, a disconnect, and the renderer's own 600 ms
  timeout.
- **Live gyro/accel in the console report.** libjoycon2 v0.1.0 sent captured
  stationary / mouse-rail motion blobs in report 0x07/0x08, so motion never
  reached the console. `jc2_motion.cpp` now builds the 26-byte type-0x0C
  sample every 1 ms from the SC2 IMU: the gyro integrated into a quaternion
  (projective encoding: pivot index + three Q1.24 ratios), Q16.16 accel at
  4096 = 1 g, temperature word. The layout is the Switch 2 Pro Controller's
  0x09 motion block (crazynoob458/openpuck, AGPL-3.0) and decodes libjoycon2's
  captured blobs to unit quaternions with |a| = 1 g. Axes: Switch frame X ←
  +SC2 y, Y ← −SC2 x, Z ← +SC2 z, the same on both Joy-Con. `JC2_IMU` on the
  serial console prints the signs and `JC2_IMU R +--` / `JC2_IMU L +--`
  changes them for the session. Mode 14 is now also in the IMU-on keepalive list.
  Until the controller streams IMU (all-zero accel) the captured blobs stay.
- **One mouse per Joy-Con.** Joy-Con 2 L and R each have an optical mouse.
  The right trackpad (set to Mouse) drives Joy-Con 2 R's mouse fields and the
  left trackpad drives Joy-Con 2 L's, each through its own filter, so both
  can be used at once. The left side's fields in report 0x07 (bytes 9..13,
  motion length at 0x0E) match libjoy2's decoder fixture for a Joy-Con 2 L
  report (mouse dx/dy at 0x09/0x0B, surface at 0x0D, +dx to the right as on
  R); the 0x05 ones (`JC2_OFF05_MOUSE_*`) mirror the right side's layout. Before this the left pad was fed into the
  right Joy-Con's mouse and the left Joy-Con never reported mouse input.
- **Mouse pose lock, per side.** The console accepts Joy-Con 2 mouse input
  only while the Joy-Con lies on its side. While a pad drives a side's mouse
  (including its linger), that Joy-Con reports the pose: its orientation is
  held (no rotation) and its gravity eases over 32 ms to the rail-down pose;
  on release rotation resumes from the held orientation, so neither edge
  shows a rotation spike. The other Joy-Con keeps reporting live motion. The
  right pose is the captured mouse-rail sample (+X ≈ 1 g); the left pose is
  gravity on -X, since its rail is on the opposite edge (`JC2_IMU L ++++`
  switches it to +X).
- **Left Joy-Con 2 mouse fix (left IMU frame).** The left Joy-Con flipped Y
  and Z as a Switch 1 Joy-Con L does, so with the controller face up it
  reported gravity on −Z (upside down) and its rotation about Y and Z ran
  backwards; the console never saw it lying on its rail and dropped its mouse
  input. Joy-Con 2 L and R share one IMU frame: SDL's Switch 2 HID driver
  (`SDL_hidapi_switch2.c`) uses the identical raw transform for both sides,
  and decoding libjoycon2's captured stationary motion blobs gives gravity on
  +Z for both (R ≈ (−0.57, −0.13, +0.79) g, L ≈ (+0.45, +0.22, +0.85) g). The
  left side now uses +X +Y +Z; its rail-down pose stays −X. Not yet checked
  on a console.
- **Joy-Con 2 profiles.** Mode 14 has three button-map profiles of its own
  (`btnmap.h` `BM_JC2`, type 5 in the profile ops; the panel's Switch 2 tab,
  shared with modes 17 and 18), separate from the Switch type's, which Switch
  Pro keeps using. They add the
  buttons only a Joy-Con 2 has as targets: each rail's SL/SR and GameChat
  (`remap.h` `REMAP_CODE_JC2_*`), which any source can take. The defaults put
  R4 on the right SR, R5 on the right SL, L4 on the left SL, L5 on the left SR
  (reports 0x07/0x08 and 0x05) and Quick Access on GameChat. A profile also
  holds the two trackpads, where Mouse is the Joy-Con 2 mouse of that side; the
  pad's click presses that mouse's button (R, L) while the pad is the mouse and
  that side's stick click (R-Stick, L-Stick) otherwise, unless Click is mapped
  to something else.
- **Own haptics, gyro and other settings.** Mode 14 plays its own copy of the
  Switch type's per-type settings (`config.h` `g_jc2Set`, ops 0x46/0x47 in
  PROTOCOL.md section 10.4): trackpad haptics, click and tick strength, D-pad
  feedback, HD trackpad strength, rumble, grip haptic style and strength, LED
  brightness, the grip gyro gate and the Quick Access + Select target. A
  `cfg.bin` from before copies them from the Switch type. The grip gyro gate
  and gyro dampening now apply in mode 14 (the reported gyro and the
  orientation sent to the console), and Quick Access + Select works here as in
  the other emulated modes; neither did before. The gyro trim is always the
  corrected one (the legacy option was never loaded in this mode).
- **Binds and macros.** Button binds and macros (Advanced page) now work in
  mode 14, with a table of their own ("Joy-Con 2" in the binds card); they
  were never applied on its input path before. A bind is one button or two
  held together.
- **Digital ZL/ZR.** ZL and ZR press at a point the panel sets (5-95 % of the
  trigger's travel, 16 % by default, the old fixed point) and let go a little
  under it, so a trigger resting there does not chatter. Trigger click (on by
  default) has the trackpad on that side click as each one presses and lets
  go, the feel of a real ZL/ZR. Both are Joy-Con 2 mode's own (entries 15-16 of
  PROTOCOL.md section 10.4); Switch Pro and HORIPAD modes have theirs on the
  Switch tab (fields 190/191).
- **Migration.** A `btnmap.bin` from before (version 1-3) reads with copies of
  the Switch profiles turned into what mode 14 did with them: a back button on
  its Switch factory code becomes its rail button and an unmapped Quick Access
  becomes GameChat. Mode 14 therefore plays as before until the Joy-Con 2
  profiles are edited, and the Switch profiles no longer pin it to the Pro
  Controller buttons.
- **libjoycon2 local patch** (see `OpenPuck/src/libjoycon2/NOTICE.md`):
  `jc2_input_t.motion_live` + `motion0c[2][26]`, used by
  `jc2_proto_build_report0708`, which then always emits the 0x0C layout;
  `mouse_l_dx` / `mouse_l_dy` / `mouse_l_on_surface` for the left mouse.
- **NFC / amiibo: NOT supported.** No NFC code exists anywhere in the port
  or in libjoycon2 v0.1.0 (docs/FUTURE_PLAN.md).

## Port deviations from PR #343

- `PS_MOUSE` is **6** here, not 3 (3 is `PS_DPAD_TOUCH` on the consolidated
  table). All pad-mouse comparisons use the `PS_MOUSE` symbol; the only
  hardcoded literals were the host-test asserts, updated to 6.
- Bond saving (`ns2_bonds.cpp`, `ns2_ble_dev.cpp`) never writes LittleFS
  while a Bluetooth link is up (audit risk 1: a ~85 ms 4 KB page erase inside
  the 1500 us coex gap would break BLE supervision). Each controller type has
  its own CRC-checked file (`jc2_bonds.bin`, `ns2p_bond.bin`,
  `ns2g_bond.bin`) saved through the settings journal about 0.5 s after
  pairing completes while the link is still up, and before a mode switch,
  reboot, or bootloader command. The journal keeps a `FULL` copy of each
  file, restored if the file is missing or damaged. Pairing anew keeps the
  saved pairing until a console completes the new one (reverting after 120 s,
  on cancel, or on reboot), and a console connecting without pairing no
  longer replaces the saved host.
- The `rfConnFlushRelay` → `hapticPopRelayFrame`/`hapticPopRelayPayload`
  extraction was re-done against the evolved ripps relay ring (PCM retries,
  `requeued` out-param); framing bytes are unchanged.
- WebUSB field 102 from #343 is NOT used (ripps v30 occupies field 102);
  Neo uses ops `0x40`/`0x41` for the `jc2Usb*` contract exported from
  `mode_joycon2_ble.cpp`, only in mode 14. Field 160 remains reserved.
- `tools/test-joycon2.py` falls back to `clang`/`clang++` on Windows and
  drops `-fsanitize=*` there (same local policy as the g++ shim); CI keeps
  UBSan.

## Known gap (documented, not faked)

- **Firmware-update interlock missing.** Mode 14 demotes WDT/TIMER4 to
  priority 2 and parks a RAM VTOR for the priority-0 RADIO/TIMER0 ISRs.
  `fw_update.cpp` NVMC erase/write (WebUSB staging path, ~85 ms CPU halt per
  page) can therefore run while those ISRs are live; the WDT cannot preempt
  priority 0. upstream/ble-test `5681908`'s `bleShutdownForUpdate()` pattern
  has no equivalent here because libjoycon2 v0.1.0 exposes no full radio
  shutdown and the vendor copy must stay unmodified. TODO is left in
  `mode_joycon2_ble.cpp` at the priority-demotion site (audit risk 2).

## Remaining unverified items

The core Joy-Con 2 BLE mode is verified on real hardware. Still unverified on
hardware (reference: [archive/audit/joycon2-ble.md](archive/audit/joycon2-ble.md)):
HD Rumble 2 playback and its amplitude scale (`JC2_RUMBLE_AMP_FULL`), live
gyro/accel acceptance and axis signs, the mouse pose lock, and the left
Joy-Con's mouse fields and pose.
