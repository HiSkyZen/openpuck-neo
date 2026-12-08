# OpenPuck-Neo future plan

This is the roadmap for things that are **not implemented**. Nothing on this page is in the firmware today
unless a line says so. Status as of December 2026 (OpenPuck-Neo `main`).

Sources surveyed: safijari/openpuck `main` and its open pull requests, the `ps5-latency-dfu-chord` branch,
ripps818/openpuck, Koutasora, silevence, cadenabelcannon-ctrl, bmmund, Canpake59, StonedModder, danielarlt,
andrewjfenson, Yuge-Sun and the libjoycon2 repository.

## 1. Joy-Con 2 HD Rumble 2 and gyro (mode 14): implemented 2026-12-02, unverified on hardware

Done in firmware (details in `docs/JOYCON2_BLE_MODE.md`): the console's HD Rumble 2 writes are decoded
(`OpenPuck/jc2_rumble.cpp`) and played on the SC2 through the existing HD renderer; report 0x07/0x08 carries
live gyro/accel (`OpenPuck/jc2_motion.cpp`) instead of libjoycon2's captured blobs; while a pad drives the
mouse that side's Joy-Con reports the lying-on-its-side pose. Each trackpad drives the Joy-Con on its
own side (Joy-Con 2 L and R both have an optical mouse). Host tests cover the decoder, the motion
encoding, the pose lock and the report layout.

Still open, all needing a Switch 2:

1. Confirm the console plays rumble through this path at all, then calibrate `JC2_RUMBLE_AMP_FULL` (512 now)
   against a game's strongest and weakest effects.
2. Confirm the console accepts the live 0x0C motion samples (gyro aiming) and fix the axis signs per side
   with `JC2_IMU`; then make the measured signs the defaults.
3. Confirm Joy-Con mouse still engages and stays engaged with the live pose lock, on each side, and that
   the left Joy-Con's mouse fields and pose (-X) are right.
4. Rumble during sustained input with both pads as mouse: no BLE supervision drops, no added input latency
   (compare the 0xBB hitch readout with rumble on and off).
5. A mode 14 "Rumble" strength control in the panel (the per-type Switch rumble settings apply today).

References: [novakpetya/linux-switch2 PROTOCOL.md](https://github.com/novakpetya/linux-switch2/blob/main/PROTOCOL.md)
(vibration packets, NFC init), [joy2-protocol `rumble`](https://docs.rs/joy2-protocol/latest/joy2_protocol/rumble/)
(HD Rumble 2 encoder verified on hardware; the decoder is its inverse),
[joshbirnholz/switch2-pico](https://github.com/joshbirnholz/switch2-pico) (controller communication and rumble,
no amiibo), crazynoob458/openpuck (Switch 2 Pro motion encoder and HD rumble handling, AGPL-3.0 like Neo).

## 2. NFC / amiibo in mode 14: future only

No NFC code exists in Neo or in libjoycon2 v0.1.0, and none is planned for now. The references for a later
attempt are the NFC initialisation commands in
[linux-switch2 PROTOCOL.md](https://github.com/novakpetya/linux-switch2/blob/main/PROTOCOL.md) and
[joy2-protocol `nfc`](https://docs.rs/joy2-protocol/latest/joy2_protocol/nfc/) (NFC state machine and NTAG215
handling). The SC2 has no NFC reader, so this would need a tag source on the puck side (a stored NTAG215 dump
chosen from the panel) and a clear policy on what dumps the panel accepts. Do not start this before
section 1 ships.

## 3. Candidates from upstream and other forks

Already in Neo (checked line by line, no action): every commit on safijari/openpuck `main` up to #342
(#273 RF recovery, #295 DualSense identity, #296 Xbox 360, #308 raw IMU, plus a 5 s IMU-on keepalive, #311
clone pairings, #313 fading-slot polling, #314 Lizard drops, #270 Lizard mapping in an extended form), open
PRs #235 (as mode 16), #238 (audio haptics / PCM relay), #257 (ES modules), #290 (status LEDs, PCA10059
preset), #303 (Switch Pro profiles / HD rumble emulation), #309/#333 (paddle profiles, paddle-assign, trackpad
D-pad), #316, #332 (hitch-aware channel moves), #343 (as mode 14), #346 (0x88 grip PCM relay); Koutasora's
analog pressure (fields 164..169); silevence's grip-sense gyro and gyro dampening; StonedModder's software
bootloader reboot.

Not in Neo, worth doing (rough priority order):

| Item | Source | Why | Notes |
|---|---|---|---|
| Mode 13 latency: no flash writes during play, sign each report as soon as input arrives | safijari `ps5-latency-dfu-chord` (8217333, 66964be), PR #347 | LittleFS writes stalled `loop()` 25 ms+ and the console held the last stick value (camera keeps turning) | Port once #347 settles upstream; needs the PS5 + P5General adapter to verify |
| Hold-to-bootloader chord (4 back buttons + both triggers + A + D-pad down, 3 s) | safijari cdf395e, PR #347 | Reflash a puck in a panel-less console mode (13, 15, 16) without the reset pin | Must not collide with the back4 mode chords; Neo's chord table needs a check |
| Layout-flip gesture | cadenabelcannon-ctrl PR #333 (the part not yet ported) | Left-handed / swapped layouts without the panel | Paddle-assign half is already in Neo |
| ReversePuck: show as a Steam Controller through a puck, per-slot pairing commands, Deck app without sudo | MisterAnderson91 PRs #325, #326, #327 | ReversePuck side has had no updates in Neo | Out of scope for `main` since the 2026-12-06 reorganization; work on the `side/reversepuck` branch |
| Extra boards: nRF52840 Dongle PCA10059 build target, XIAO nRF52840, Makerdiary MDK / ConnectKit | PRs #310, #219, #236, #268, #217 | Cheaper hardware | Neo has a PCA10059 LED preset but no build target. `main` builds only the mainline puck; a board port goes on a `side/<board>` branch (BRANCHES.md), as the Raytac MDBT50Q-CX-40 target did |
| Per-section "reset to defaults" buttons in the panel | nabaxo PR #245 | Fewer factory resets for a single bad setting | Needs a firmware-side default per field or a panel-side table |
| Optional tabbed panel layout | nabaxo PR #336 | The single page is long | Must keep element ids (tests and i18n select by id) |
| 1000 Hz RF poll as a selectable rate | Canpake59 169cd06 | Lower input latency | Neo already has a live `PR<hz>` console command; needs the controller's ~270 Hz report rate, battery and channel-quality data before exposing it |
| Steam puck runtime and transport reliability | ixelyth PR #267 | Large, overlaps with Neo's RF work | Review piece by piece; most of it likely conflicts |

Not planned: the Svelte + Skeleton panel rewrite (PR #260), because the panel is a single self-contained page
built from ES modules and that would replace it wholesale.

## 4. Switch 2 Pro Controller: BLE mode (17) and wired USB mode (18), planned, not started

Goal: the puck presents itself to a Switch 2 as a wireless Switch 2 Pro Controller over BLE, with the SC2 as the
input. Basic wireless Pro 2 support is a port of known work, not new research: libjoycon2's own link layer
already accepts the 5 ms connection interval (`jc2_ll_core.c:238`), and its 0x15 pairing uses the same fixed
key (B1, LTK = A1 ^ B1) as the espp `switch2_pro` example.

Stages:

1. **Complete mode 14 hardware checks on a Switch 2.** Core Joy-Con 2 BLE mode (mode 14) is verified on hardware;
   HD Rumble 2 and the newer live-gyro / mouse-pose additions still need confirmation before Pro 2 work builds on them.
2. **Pro 2 profile in libjoycon2, then `MODE_SW_PRO2` = 17 in Neo.** Single link (not a left/right pair),
   PID 0x2069 in the advertising data, GATT services/characteristics
   `7492866c-ec3e-4619-8258-32755ffcc0f8`, `cc483f51-9258-427d-a939-630c31f72b05`,
   `3dacbc7e-6955-40b5-8eaf-6f9809e8b379`, the Pro flash block, and a 0x09 input-report builder (C / GL / GR at
   byte 0x04, bits 0x10 / 0x08 / 0x04). Use espp's command list as the reference for what the console sends.
3. **Gyro, as a separate console-verified stage.** Mode 14 now sends live 0x0C motion samples
   (`jc2_motion.cpp`, the same 30-byte layout as Pro 2's 0x09 block), so the encoder can be shared. No emulator
   has yet shown live IMU accepted by a console: **known risk until mode 14's gyro is verified on a Switch 2.**
4. **HD Rumble 2 → SC2 haptics, as a separate console-verified stage.** The decoder from section 1
   (`jc2_rumble.cpp`) serves Pro 2 as well (two LRA blocks, left then right).

Not planned for mode 17: NFC, headset audio, real controller firmware update.

### 4a. Wired USB Pro 2 mode (planned, proposed mode 18)

Part of this item, not optional: the puck enumerates on the Switch 2's USB port as a wired Switch 2 Pro
Controller. No BLE coexistence is involved, so this stage can start before the BLE mode if mode 14 hardware
verification is delayed.

- USB identity: VID/PID **057e:2069**, HID interface.
- Reports over USB HID: native input report **0x09**, common report **0x05**, output report **0x02** (console
  commands, rumble).
- Init / handshake: follow Alia5/VIIPER `docs/devices/ns2pro.md` (GPL-3.0, read as reference, no code copied) and
  the crazynoob458 fork's wired Pro 2 mode (AGPL, reference only). **Console acceptance of an emulated wired Pro 2
  is unverified** in either source; that is the first thing to test.
- Relation to the existing Switch 1 Pro USB mode (`mode_switch_pro.cpp`): different VID/PID, report set and
  handshake, so it is a new mode, not a variant. Switch 1 Pro has no C / GL / GR buttons; in Pro 2 they map
  from SC2 controls (C to a free face/grip button, GL / GR to the back paddles by default), configurable like the
  other mapping profiles.
- Shared between BLE (mode 17) and USB (18): the 0x09 report builder (button bits including C / GL / GR at byte
  0x04, sticks, motion block), the console command handler (parsing the commands in espp's list and building the
  replies, flash-block reads), the button-mapping profile, and later the gyro encoder and HD Rumble 2 decoder.
  Transport-specific: BLE advertising, GATT and pairing (libjoycon2) versus USB descriptors and endpoints
  (TinyUSB). Put the shared parts in one module with no transport dependency and host tests for each report.
- Mode numbers are never reused; 18 is a proposal and is fixed when the mode lands.

References and licenses:

| Reference | Use | License |
|---|---|---|
| ndeadly/switch2_controller_research | protocol facts | none stated: use facts only, copy no text or code |
| esp-cpp espp, `switch2_pro` example | pairing, command list | MIT |
| zhantss | reference | MIT |
| aomona/libjoy2 | motion decoder | MIT / Apache-2.0 |
| libjoycon2 (vendored in Neo) | link layer, pairing, base for the profile | MIT |
| Alia5/VIIPER `ns2pro.md` | reference only | GPL-3.0: do not copy code |
| crazynoob458 fork | quaternion encoder, `hapticSwitchHd`, wired Pro 2 | AGPL: reference only, do not copy code |

## 5. Neo's own follow-ups

- Hardware verification of mode 16 (wake keyboard), the IMU-on keepalive, and the first CI release/nightly.
- Native-speaker review of the configurator translations (ko, ja, zh-Hans, es, de, fr, pt-BR).
