# OpenPuck-Neo documentation

Everything here is documentation; `glyphs/` holds the README's button images (`tools/export_glyphs.mjs`). The
configurator's page and app files live in `panel/` ([PANEL.md](PANEL.md)).

## Using the puck

- [CONTROLLER_FEATURES.md](CONTROLLER_FEATURES.md): trackpad D-pad, mapping profiles, haptic strength, shortcuts
- [DUALSENSE_HAPTICS.md](DUALSENSE_HAPTICS.md): DualSense mode, audio haptics, Linux / Proton notes
- [XBOX_GIP.md](XBOX_GIP.md): Xbox Series X|S and Elite Series 2 modes (20/21, 24/25), the 0x06 opt-out, Elite profiles
- [XBOX360.md](XBOX360.md): Xbox 360 console mode (15)
- [PS5_AUTH.md](PS5_AUTH.md): PS5 console authentication adapter (13)
- [JOYCON2_BLE_MODE.md](JOYCON2_BLE_MODE.md): Joy-Con 2 over BLE (14)
- [WAKE_MODE.md](WAKE_MODE.md): Wake Keyboard (16)
- [PANEL.md](PANEL.md): the configurator, its languages, log levels and firmware update page
- [WEBUSB_LINUX.md](WEBUSB_LINUX.md): WebUSB permissions on Linux

## Building and releasing

- [BUILD_AND_DEPLOY.md](BUILD_AND_DEPLOY.md): toolchain, `make` targets, flashing, factory reset, debug build, CI
- [RELEASES.md](RELEASES.md): nightly and versioned releases, the `firmware` branch and `releases.json`
- [BRANCHES.md](BRANCHES.md): branch model, `side/*` branches, the 2026-12-06 cleanup record
- [TESTING_GUIDE.md](TESTING_GUIDE.md): host tests and hardware checks

## Inside the firmware

- [ARCHITECTURE.md](ARCHITECTURE.md): module map, controller abstraction, storage, how to add a USB personality
- [CODE_MAP.md](CODE_MAP.md): file-by-file reference
- [PROTOCOL.md](PROTOCOL.md): RF link, puck HID, WebUSB config protocol
- [SETTINGS_STORAGE.md](SETTINGS_STORAGE.md): LittleFS, the settings journal, yielding flash writes
- [FIRMWARE_CHANGES.md](FIRMWARE_CHANGES.md): what changed in Valve's controller and puck firmware

## Plans and history

- [FUTURE_PLAN.md](FUTURE_PLAN.md): roadmap
- [BUTTON_MAPPING_PLAN.md](BUTTON_MAPPING_PLAN.md): button mapping design
- `adr/`, `analysis/`, `audit/`, `plan/`, `verification/`: the December 2026 integration (base selection, source
  audits, conflict matrices, the unverified-on-hardware list). Kept as written; firmware comments link into them.
