# Unverified items in the 2026-12 integration wave

Everything in this integration wave is validated by host-side gates only
(`make build`, the host logic suites, `make check`, the hitch simulator).
No item below has been touched by real hardware. This file is the honest
ledger: each entry names what is unproven and how to prove it. When an
item is verified on hardware, move it to the "verified" table at the
bottom with the date, firmware commit and procedure used.

## 1. Mode ID table (C1, fbba213 / d019c48)

| # | Unverified item | How to verify |
|---|---|---|
| 1.1 | Modes 13..15 have landed controller ports; mode 16 (wake) is allocated but unported -- the switch is refused (modeSwitchable, 29c4667) while stored chord targets keep loading. Chord entries stored with 13..16 surviving save/load round-trips on flash is host-tested only | Boot the device, set chord targets to modes 13..16 via the panel, power-cycle, confirm persistence and boot mode; try switching to 16 and confirm the refusal |
| 1.2 | `PS_MOUSE 6` is per-type validated (Switch etype only, padStickAllowed); its runtime consumer is mode 14's pad-mouse. A cfg.bin with a Switch-etype mouse value reading back intact is host-tested only | Save a pad->mouse profile on the Switch type, dump cfg.bin, reload |
| 1.3 | Panel status blob v30 parsing is byte-identical to before for an old panel build | Load the shipped docs/index.html (pre-v31) against this firmware over WebUSB |

## 2. silevence gyro port (53fb165 / 3aa52b5)

| # | Unverified item | How to verify |
|---|---|---|
| 2.1 | Grip-gate zeroes gyro rates when the chosen grip condition is not met, per emulated type | Enter DS4/DS5/Switch emulation with grip gating set to each of ALWAYS/EITHER/BOTH/LEFT/RIGHT; check gyro readout in a host gyro viewer |
| 2.2 | Dampening feel: trigger/bumper/face/back/stick/dpad/pad groups scale rates to pct% while held and for hold x 10 ms after release | Same setup; hold each group; observe rate scaling and release-hold timing |
| 2.3 | Lizard gyro mouse aim feel per steering style (yaw/roll/player-space), invert flags, deadzone, precision mode, mixer, dots/360 | Lizard mode with a gyro binding; aim in a desktop/mouse test; check each style, invert, precision toggle |
| 2.4 | IMU power-on landing only when the active Lizard map has a gyro binding | Scope the IMU power rail or read the IMU ID over time with/without gyro bindings |
| 2.5 | Player-space steering direction with a tilted grip | Aim test holding the controller tilted ~45 degrees; player-space should stay screen-upright |

## 3. RF hitch layer (#332 port, 859cd7c / accfa01)

| # | Unverified item | How to verify |
|---|---|---|
| 3.1 | Hitch moves under real Wi-Fi congestion: policy moves only when another channel is better beyond bounds, respects the mask and journal | Play next to active Wi-Fi traffic; capture channel moves via the quality log (once the v31 readout lands) and the RF journal |
| 3.2 | Mode 14 (BLE) with `pollRadioCoex()` skipping `rfLinkTask()`: hitch stats are not collected during BLE sessions (acceptance gap, not a bug) — confirm the gap is benign | Enter mode 14, connect a Joy-Con 2, return to a radio mode, confirm stats resume and no stale-channel move fires on resume |
| 3.3 | Two-controller cohort: per-slot stats and the sole-controller gate behave with both slots active | Pair two pucks; check per-slot quality numbers against single-controller baselines |
| 3.4 | hitch-sim numbers (README CSV) reflect the model, not real RF; treat them as sanity, not evidence | On-device 3.1 covers this |
| 3.5 | WebUSB readout wired (8bd1bb4: ops 0x43/0x44, frame 0xBB, blob p[258], WB_CAP2 bit 3) but never exercised against hardware; the consuming panel page is still a follow-up (protocol.js API live) | Panel/protocol-level test against this firmware; then the quality page iteration |

## 4. Wave B ports (in flight while this file was written; update rows when merged)

| # | Unverified item | How to verify |
|---|---|---|
| 4.1 | Mode 13 PS5 auth (landed efdc74b/e3727f3): P5General handshake over MAX3421E with a real PS5 | docs/PS5_AUTH.md procedure on hardware |
| 4.2 | Mode 14 Joy-Con 2 BLE (landed 0ca388e): pairing, 200 Hz notification rate (5.0 ms connection interval), BLE/ESB coexistence, supervision-timer survival with the bond-erase deferral | docs/audit/joycon2-ble.md acceptance procedures |
| 4.3 | Mode 15 Xbox 360: xSM3 auth and console input | docs/XBOX360.md procedure |
| 4.4 | WebUSB v31 (landed e13f505): v30 panel + v31 firmware and v31 panel + v30 firmware both degrade one-way-safely | Cross-matrix in the design's section 4.3 |
| 4.5 | v31 TX buffer 512: RAM ceiling checked per build (95,892 B / 40% at the final tip, 141,676 B free) | Keep watching .map RAM as features land |
| 4.6 | caden paddle port (caae0a0/2dfcd51): on-controller paddle learn flow (modifier+Start-side entry, tap paddle then target, 30 s timeout, input blocked while learning), paddle report behavior on a real controller, 0xB6 panel round-trip | Learn + use a paddle profile on hardware; dump/replace/activate from the panel |
| 4.7 | Koutasora binds port (da6873a/56ee10e): on-device bind execution (KEY/MOUSE over a real host), macro timing on the wire, host_detect switching + keyboard re-enumeration, pressure behavior on PS3/OG-Xbox, 0xB2/0xB3/0xB8/0xB9 panel round-trip | Bind a paddle to a key and a macro on hardware; check /binds.bin and /host.bin round-trips |
| 4.8 | The composed host path (binds-filtered word + paddle parking mask, rf_link) behaves correctly when a bound source is held across a profile switch | Hold a bound paddle, switch profiles on-device; no re-emit until release |

## 5. Standing project-level items

- `hd_rumble`, `pad_ticks` host suites fail to compile by baseline design
  (clang++ -Werror, unused functions); they are pinned as known failures,
  not fixed. Revisit only with an explicit decision.
- No CI in this fork yet ("CI verified" must never be claimed).
- Sanitizers: host suites run without ASan/UBSan on this toolchain;
  memory-safety claims are from review + simulators only.

## Verified on hardware

| Date | Firmware commit | Item | Procedure | Result |
|---|---|---|---|---|
| — | — | — | — | — |
