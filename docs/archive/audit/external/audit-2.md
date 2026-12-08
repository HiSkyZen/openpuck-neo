# OpenPuck-Neo integration audit (integration @ `fa0cdfd`)

The integration is directionally sound, but several things presented as safe or verified are not. The worst is a WebUSB command that can start the Bluetooth stack in any mode. I read the repo without changing anything. I could not re-run the host suites here: this shell has no host C++ compiler (no clang or g++), so every gate result below is checked against the code and commit history, not reproduced.

## Findings

**1. CRITICAL — The Joy-Con 2 pairing command starts Bluetooth in every mode, and the firmware tells clients it is available everywhere.**
- **Evidence:**
  - Op `0x40` calls `jc2UsbPairingTrigger()` with no mode check (`webusb_config.cpp:1323-1325`).
  - That reaches `ensure_ble_started()` (`mode_joycon2_ble.cpp:339-343` → `317-322` → `128-157`). It runs `jc2_start()`, lowers the watchdog interrupt priority to 2 and, for action 1, clears the Joy-Con 2 bonds.
  - The RF-sharing gate only applies when the active controller is the Joy-Con 2 one (`OpenPuck.ino:452,513`). In Steam mode the normal 2.4 GHz link task keeps driving the radio alongside Bluetooth.
  - `WB_CAP2` bit0 is a hard-coded 1 in every mode (`webusb_config.cpp:109-112`), and `jc2Capable()` trusts it (`panel/protocol.js:195,198`).
  - Upstream's field 102 had the same missing guard (`c341e20`). The integration made it worse by advertising it as a capability.
- **Action:** Refuse `0x40`/`0x41` unless `g_usbMode == MODE_SW_JC2`, and set `WB_CAP2` bit0 only in mode 14.

**2. MAJOR — Reserved v31 commands are read as 1 byte, so their argument bytes run as live commands.**
- **Evidence:** The length table treats `0x37..0x3F` and `0x42` as 1 byte (`webusb_config.cpp:1231-1252`, `PROTOCOL.md:948`), but they are documented as 2, 3, 7 or variable length. For example, `[0x39][03][02]` (activate profile 2 for type 3) becomes `[0x03][0x02]`, which is "switch to mode 2" and reboots. A type byte of 2 instead turns the next bytes into an arbitrary `0x02` field write.
  - This becomes real once the in-flight caden and Koutasora panels talk to a v31 firmware without their port.
- **Action:** Give the reserved commands their documented lengths in the parser now.

**3. MAJOR (E) — The "golden" config fixture is a round-trip test, not a golden one.**
- **Evidence:**
  - The harness insists the fixtures match the current struct size: "the committed fixtures must pin the CURRENT layout" (`tests/storage/run.py:402-411`). It also builds them through the live struct (`makeFull()`, line 394).
  - `cfg_v30_full.bin` was regenerated from 196 to 209 bytes (`a189143`). No fixture now has the length that every deployed ripps v30 device actually has on flash.
  - Even the original never came from a v30 device: it stores chord targets 13..15 (`run.py:428`), which v30 firmware cannot write.
  - A field inserted mid-struct passes after `--update-golden`.
- **On binary versus text:** Binary is a review and merge cost, especially with two in-flight branches both appending to the config tail. Text is not strictly better, though; the real defect is regenerating the fixture.
- **Action:** Freeze one image per layout version and never regenerate it, and build it from a byte spec that doesn't use `struct Cfg`. Add a hex sidecar for review.

**4. MAJOR (D) — The panel's v31 read sizes are wrong.**
- **Evidence:**
  - `readHitchQuality()` asks for 64 bytes (`protocol.js:207`), but the `0xBB` frame is 200 bytes (`link_stats.h:56` gives 198 + 2). It returns null unless it happens to inherit a longer pending read, and the leftover 136 bytes go to the next reader.
  - A pending 256-byte read left by the motion, RF or profile pages can be inherited by the 384-byte status read (`protocol.js:120-121`). A 262-byte v31 status frame then gets truncated and dropped. The comment at `motion.js:202` ("same read size as the status poll") has been false since the v31 commit `4222ed2`.
  - No panel test sends a v31 frame; the jsdom tests build 250-byte payloads (`tests/button_profiles/panel.cjs:160`).
- **Action:** Make every read at least 384 bytes, and add a jsdom test with a 262-byte frame and a split transfer.

**5. MAJOR (A) — Mode 16 is not "a working puck, not a brick".**
- **Evidence:**
  - `controllerFor(16)` returns the Steam-puck controller (`controllers.cpp:58-66`), but `g_xbox = !modeIsPuck(16)` is true (`OpenPuck.ino:206`). As a result:
    - the 0xB4 connection probe always answers "not connected" (`puck_hid.cpp:549`);
    - there is no keyboard/mouse fallback when Steam is closed (`puck_hid.cpp:240-244`);
    - the haptic-stop path is suppressed (`haptics.cpp:1315`).
  - Mode 16 is reachable even though its panel button is hidden: the chord dropdowns list every mode without capability gating (`panel/types.js:437-440`), and op `0x03` only checks `modeValid`.
  - Allocating 13..16 early was the right call (no renumbering churn). The defect is that placeholder modes can be selected.
- **Action:** Make `modeValid()` (or the setters) reject modes that aren't implemented yet, or route placeholders to `MODE_STEAM`.

**6. MAJOR — Switching to mode 13 or 15 from the panel gives no warning that the panel will disconnect.**
- **Evidence:**
  - Mode 13 drops WebUSB through `modeIsCleanPS` and mode 15 through `xboxClean` (`OpenPuck.ino:225-228,315`). The panel warns only for modes 7, 8 and 9 (`app.js:209`).
  - The descriptions for 13–15 still say "(lands with … port)" and lack the "panel can't connect" note (`status.js:33-35`).
  - `WB_CAP` bit4 advertises mode 13 to every user whether or not they have the MAX3421E adapter (`webusb_config.cpp:101`). The design's adapter-present bit (WB_CAP2 bit1) was never built.
  - The panel's copy of `etypeForMode` was never updated for the new modes (`types.js:43`).
- **Action:** Mirror the firmware's clean-mode set in the panel, and gate mode 13 on adapter presence.

**7. MAJOR (C) — Several RF claims are wrong or unsupported.**
- **(a) "rfHopTo applies the mask filter" (`859cd7c`) is false.** `rfHopTo` only checks even channels 4..80 and the live-controller mask (`rf_link.cpp:3543-3555`). The hitch layer still cannot pick a masked-out channel, but only because of its own candidate filter (`rf_link.cpp:4433`; `hitch_policy.cpp:12-15`, used in all three target passes). One edge case: a handoff already under way still completes onto a channel the user just disabled (`rf_link.cpp:912-922`).
- **(b) rfHopTo is not the single move path.** The session channel is also written at `rf_link.cpp:2211` (retune with no controllers), `3421`/`3497` (handoff commit/rollback) and `serial_console.cpp:316`. The serial `h` command at `:434` bypasses the mask.
- **(c) The two policies can plausibly fight.** I have not demonstrated this.
  - `externalMove()` clears the hitch layer's judging flag without arming its back-off or marking the channel to avoid (`hitch_policy.cpp:381-392`).
  - ripps' recovery fires after about 3 s below 55% delivery (0001 line 19). A channel only counts as measured after 10 s (`:143-146`), and judging takes 30 s.
  - So: hitch explores channel B, ripps moves away, B stays "unmeasured", and hitch re-picks it about 10 s later. Its futile-move counter never grows, so the cycle is unbounded.
- **(d) The simulator does not model the shipped firmware.** Its "firmware (hitch + 0.9.67 backstop)" row uses a 14-channel pool (`tools/hitch-sim/sim.cpp:317-321`). That is the rejected #273 selection; ripps uses a masked 39-channel history (`rf_link.cpp:106-150`).
- **Action:** In `externalMove()`, if we leave our own move within the judging window, set the avoid timer and cooldown. Add an rf_hitch test for that, and port the simulator's recovery model to ripps.

**8. MAJOR (B) — The PS_MOUSE 3→6 renumber is incompletely protected.**
- **Evidence:**
  - Good news: no literal-3 mouse consumer remains. Only `mode_joycon2_ble.cpp:265,530-556` uses the symbol.
  - `PS_MAX` is the only validity check and ignores controller type (`config.cpp:550`, `btnmap.cpp:150,246,429`, `webusb_config.cpp:1821`). So 6 is accepted for Xbox/DS4/DS5, where it silently disables the pad (`mode_ps5.cpp:529`, `mode_xinput.cpp:357`).
  - The panel never offers 6 (`types.js:55-62`), so mode 14's headline pad-mouse cannot be enabled from the panel.
  - **Downgrade loses data:** `bmParse()` rejects the entire mapping-profile file if any pad value is above the old limit of 5 (`btnmap.cpp:150-151`). Flashing back to ripps v30 after using PS_MOUSE wipes every mapping profile.
  - The pins (`tests/storage/run.py:391`, `tests/button_profiles/run.py:242`) check only the constants.
- **Action:** Validate the value per controller type, add the option to the panel, and document or handle the downgrade.

**9. MAJOR (F) — "Every merge point was gated with full gates" is not supported by the record.**
- **Evidence:**
  - Merge commits `efdc74b`, `0ca388e`, `e13f505`, `2891d58` and `accfa01` record no gates. `e3727f3` records only `make build`; `a189143` only the storage suite.
  - The reported suite counts are 14, 16, 15, 16, 14, 14, 14 and "15-suite batch", although the number of suite directories only grows.
  - At `2891d58`, mode 15 was merged without vendor-request dispatch ("would stall on hardware", per `fa0cdfd`) and with `fixtures.json` missing (the suite "could not run from a fresh clone").
  - `fa0cdfd` claims a "full native UBSan-trap suite", while the ledger says the host suites run without sanitizers (`INTEGRATION-UNVERIFIED.md:54`).
  - `hd_rumble` and `pad_ticks` are described as failing "by baseline design" (`:50`), but they are in ripps' CI loop (`pr-check.yml:57`). Most likely they fail only under the local clang -Werror toolchain. They compile slices of `haptics.cpp` (`tests/hd_rumble/run.py:4-8`), and `524c33e` refactored about 138 lines of the haptic relay code there with no working host coverage.
- **Action:** Record gate output on the merge commits, and fix the toolchain so those two suites run.

**10. MINOR — `tests/final_webusb` is cited as a v31 gate but tests no v31 feature.** It only covers field 231 (`run.py:4`). The v31 op round-trip test that design 0002 §4.2 required was never added.

**11. MINOR (D) — The weak-link setup is fragile.**
- The strong definitions now exist and always compile (`mode_joycon2_ble.cpp:339,375`), so the override should win. But `4222ed2`'s "verified W symbols" check was done before the merge, and nothing after the merge confirms it.
- If that file ever drops out of a build, the cap bit still says Joy-Con 2 works and the commands silently do nothing.
- Status byte `p[256]` is hard-coded to 0 (`webusb_config.cpp:467`) even though `jc2UsbStatusNibble()` exists.
- **Action:** Delete the weak fallbacks so a missing implementation fails the link, and wire `p[256]`.

**12. MINOR — The v31 tail is documented as `p[252..259]`, but the frame carries `p[252..261]`.** `p[260..261]` go out as undocumented zeros (`PROTOCOL.md:912-923`). The `Makefile:29` comment still says the TX buffer is 256. The "one-way safe" claim is untested: a v30 panel reads 256 bytes and leaves a 6-byte remainder on every poll (ripps `protocol.js:120`).

**13. MINOR — The `.gitignore` root cause is unfixed.** `*.json` is still ignored globally (line 4); `fixtures.json` was only force-added. **Action:** Add `!tests/**/*.json`.

**14. MINOR — Vendored libjoycon2 is not excluded from `make format`.** `libxsm3` is pruned but `libjoycon2` is not (`Makefile:18-21`). Running `make format`, as AGENTS.md requires, could rewrite code that is supposed to stay byte-identical to upstream.

**15. MINOR — The mode-14 firmware-update interlock exists only in the panel.** The panel requires Steam mode for updates (`firmware.js:207-209`), but the firmware does not refuse update ops `0x20..0x24` in mode 14. Together with finding 1, Bluetooth can be active even in Steam mode.

**16. NOTE — Claims I verified as true.**
- The base is ripps/main `ea8cf8b`, with nothing newer on ripps/main.
- Both vendored libraries match their upstream commits exactly (empty diffs against `d306df0` and `37444c2`).
- #273 really is the same lineage: `rf_journal_layout.h` is identical in `1db59dd` and `d2f7581`.
- The gyro gate is applied in every mode that sends gyro data.
- The config tail grew by exactly 13 bytes.
- The v31 status buffer's `static_assert` holds.
- The ledger is honest about having no hardware verification.

**17. NOTE — The in-flight branches cannot be audited yet.** `feat/koutasora-binds` and `vibe/port-caden-paddle-profile` have zero commits beyond `fa0cdfd`. caden's `0x3A`/`0xB7` link-quality readout duplicates the hitch readout (`0x43`/`0xBB`), which contradicts 0001's single-implementation principle. Both branches will append to the config tail and regenerate the same binary fixtures (see finding 3).

**18. NOTE — Stale text.**
- `controllers.cpp:58-61` sits above the mode 15 case and says ports "have not landed".
- Ledger rows 1.1 and 1.2 are outdated.
- Design 0002 ends at op `0x42`/frame `0xBA`; `0x43`/`0x44`/`0xBB` were added later in `8bd1bb4`, so your summary of 0002 overstates what it allocated.

## G. The three facts that would break the most if wrong

1. **"Capability bits mean the feature is safe to use now."**
   - Check: `webusb_config.cpp:98-112` (constant bits), then `mode_joycon2_ble.cpp:128-157,339` (no mode guard).
   - About 3 minutes.
2. **"v31 framing is one-way safe and the panel reads the whole status frame."**
   - Check: `panel/protocol.js:120-167,207`, `motion.js:202`, and `git show ripps/main:panel/protocol.js | grep readLen`.
   - Do the arithmetic: 262 > 256, and 200 > 64. About 5 minutes.
3. **"Every merge passed the full gates."**
   - Run `git log --format=%B d019c48^..HEAD | grep -n "suites\|Gates"`, read `git log -1 fa0cdfd`, and compare against `ls tests/*/run.py` and `pr-check.yml:57`.
   - About 5 minutes.
   - A close fourth: "hitch moves inherit mask and journal rules via rfHopTo" (`rf_link.cpp:3543-3555` against `4433`).

## Verdict

The strategic calls hold up: ripps as the single RF implementation, number allocation with no renumbering, an append-only protocol, and a ledger that admits nothing has been tested on hardware. I could not prove any of them wrong.

The tactical execution claims more safety than it has.
- **Contracts:** The capability bits advertise availability rather than safety, which produces finding 1. Reserved commands are not length-safe (finding 2).
- **Tests:** The "golden" config test regenerates itself (finding 3). The panel's v31 read path is untested and already broken (finding 4).
- **RF reasoning:** The coherence argument rests on a wrong premise about `rfHopTo` and a simulator of the rejected lineage (finding 7).
- **Process:** Gate claims vary from commit to commit, and two suites that cover changed code have been blind for the whole wave (finding 9).

None of this calls for reversing a decision. Before caden and Koutasora land, fix 1, 2 and 4, freeze real per-version config fixtures, and make merge-time gate evidence reproducible.
