# tools/

Build helpers, CI scripts and the side tools that are not part of the puck firmware.

| Path | What |
|---|---|
| `gen_version.sh` | Writes `OpenPuck/git_version.h` (version + git provenance). `make build` runs it when the header is missing or from another commit; run it yourself to refresh the dirty flag or a new tag on the same commit. |
| `gen_uf2.sh` | `.hex` → `.uf2` for drag-and-drop flashing (`make uf2` calls it). |
| `ci_build_firmware.sh` | Builds every published image with hashes and BUILDINFO ([docs/RELEASES.md](../docs/RELEASES.md)). |
| `firmware_mirror.py` | Writes `manifest.json` / `releases.json` on the `firmware` branch. |
| `build_panel.py` | Builds the panel site (`index.html` + modules under `js/<build>/`, `sw.js`, `pwa/`) and writes the PWA manifests (`make panel`; `--out DIR` for Pages, `--check` for CI). |
| `build_pwa_icons.py`, `export_glyphs.mjs`, `sc2_mesh.py` | Panel icons, README glyphs, the 3D controller mesh. |
| `i18n_check.py` | Translation catalog check (CI gate). |
| `i18n_roundtrip.mjs` | Runs `panel/i18n.js` over every catalog: English shows each key as written after any language was shown (run by `i18n_check.py`, needs Node). |
| `check-trailing-comments.py` | The 80-column trailing-comment rule from AGENTS.md. |
| `puck_sniffer/` | Passive RF sniffer firmware for a second nRF52840 board, with its web app `sniffer.html` (published at `/sniffer.html` next to the configurator). |
| `ns2_gatt_probe/` | BLE central probe for a spare nRF52840 board that reads a genuine Switch 2 controller's GATT cache key and attribute table, with its web app `gatt_probe.html` (published at `/gatt_probe.html`). |
| `pairtui/` | macOS terminal tool to read and edit a puck's bond slots without Steam. |
| `hitch-sim/` | Host simulator for the RF hitch (stutter-aware channel) policy. |
| `fw_inspect.py` | Fingerprints and diffs Valve controller/puck firmware images ([docs/FIRMWARE_CHANGES.md](../docs/FIRMWARE_CHANGES.md)). |
| `test-joycon2.py`, `test-xinput.py` | Host compile/regression runners for the Joy-Con 2 and XInput code (no SDK, no hardware). |
| `check-xinput-usb.py`, `switch_hd_test.py`, `p5_check.py` | Bench checks against a connected puck or adapter. |
| `fix-dualsense-prefix.py` | Repairs a Wine/Proton prefix for DualSense mode ([docs/DUALSENSE_HAPTICS.md](../docs/DUALSENSE_HAPTICS.md)). |
| `sync-libjoycon2.sh` | Refreshes the vendored `OpenPuck/src/libjoycon2`. |
| `wireplumber/` | Optional PipeWire hook for DualSense haptic volume (`make install-wireplumber`). |
| `win-gxx-shim/` | Windows-only `g++.exe` shim for running the host tests with Visual Studio's clang (no sanitizers); CI's Linux g++ is the authority. |
