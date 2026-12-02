# Mode 14 (MODE_SW_JC2) — Joy-Con 2 BLE: port notes and unsupported items

Port of upstream PR #343 (commit `c341e20` on `512a406`, vendor commit `d306df0`
= libjoycon2 v0.1.0) onto the consolidated mode table
(`docs/analysis/0002-mode-consolidation-design.md`, C3). Audit:
`docs/audit/joycon2-ble.md`.

## Deliberately NOT supported in this port

- **HD rumble reverse path (Switch 2 → Joy-Con 2 → SC2 haptics): NOT
  supported.** libjoycon2 receives and parses the rumble frames
  (`JC2_HDL_VIB_VAL` 0x0012 / `JC2_HDL_RUMBLE_CMD_VAL` 0x0016) and would
  dispatch them to `cbs.on_rumble` / `cbs.on_rumble_isr`, but
  `mode_joycon2_ble.cpp` intentionally leaves both **unregistered**, so a
  Switch 2 rumble command is received and dropped — the SC2 never buzzes.
  Registering `on_rumble` and relaying to the ESB gap TX is future work.
- **NFC / amiibo: NOT supported.** No NFC code exists anywhere in the port
  or in libjoycon2 v0.1.0.

## Port deviations from PR #343

- `PS_MOUSE` is **6** here, not 3 (3 is `PS_DPAD_TOUCH` on the consolidated
  table). All pad-mouse comparisons use the `PS_MOUSE` symbol; the only
  hardcoded literals were the host-test asserts, updated to 6.
- `save_bond_fs` no longer touches LittleFS while a Joy-Con 2 link is
  connected: the remove+rewrite can trigger a ~85 ms 4 KB page erase inside
  the 1500 us coex gap, which would break BLE supervision (audit risk 1).
  The bond is stashed in RAM and flushed on disconnect / from `task()` when
  no link is up, keeping it durable across reboot.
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

## Unverified on hardware (no bench time in this port)

All items in `docs/audit/joycon2-ble.md` §1 Acceptance 1–7 remain
unverified: on-device L+R pairing, the 200 Hz notification rate at the 5.0 ms
connection interval (ci=4), BLE/ESB coexistence behavior (gap grants/skips,
SC2 poll rate ~200–270 Hz), supervision-timer survival, bond auto-reconnect
across reboot, and the expected no-op HD rumble reverse path.
