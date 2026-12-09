# OpenPuck-Neo documentation

Documentation for OpenPuck-Neo. Button glyph images used in the README live in `glyphs/` (`tools/export_glyphs.mjs`). The configurator source and built page live in `panel/` ([PANEL.md](PANEL.md)).

## Using

- [PANEL.md](PANEL.md): the WebUSB configurator, its 8 languages, log levels, and firmware update page
- [CONTROLLER_FEATURES.md](CONTROLLER_FEATURES.md): trackpad D-pad, mapping profiles, binds and macros, haptic strength, and shortcuts
- [RECOVERY.md](RECOVERY.md): recovery paths for a sealed puck, lockout guard, boot and descriptor guards
- [VERIFICATION.md](VERIFICATION.md): per-mode hardware verification status, known limits, and unverified features
- [WEBUSB_LINUX.md](WEBUSB_LINUX.md): udev rules and WebUSB permissions on Linux

## Modes

- [DUALSENSE_HAPTICS.md](DUALSENSE_HAPTICS.md): DualSense mode, 4-channel audio haptics, controller speaker, and Linux/Proton setup
- [XBOX_GIP.md](XBOX_GIP.md): Xbox Series X|S and Elite Series 2 over GIP (modes 20, 21, 24, 25), auth opt-out, and Elite profiles
- [XBOX360.md](XBOX360.md): Xbox 360 console mode with xSM3 authentication (mode 15)
- [PS5_AUTH.md](PS5_AUTH.md): PS5 console authentication via MAX3421E adapter (mode 13)
- [JOYCON2_BLE_MODE.md](JOYCON2_BLE_MODE.md): Joy-Con 2 over BLE (mode 14), trackpad mice, and HD Rumble 2
- [NINTENDO_MODES.md](NINTENDO_MODES.md): Switch 2 Pro Controller, NSO GameCube controller and GameCube adapter (modes 17, 18, 19, 26, 27)
- [WAKE_MODE.md](WAKE_MODE.md): Wake Keyboard for BIOS power-on hotkeys (mode 16)

## Building and releasing

- [BUILD_AND_DEPLOY.md](BUILD_AND_DEPLOY.md): toolchain, `make` targets, flashing, factory reset, debug build, and CI
- [RELEASES.md](RELEASES.md): CalVer releases, nightly pre-releases, the `firmware` branch, and `releases.json`
- [TESTING_GUIDE.md](TESTING_GUIDE.md): host test suites and manual hardware checks
- [BRANCHES.md](BRANCHES.md): branch model, `side/*` branches, and the 2026-12-06 cleanup record

## Internals

- [ARCHITECTURE.md](ARCHITECTURE.md): module map, `IController` abstraction, storage, and how to add a USB personality
- [CODE_MAP.md](CODE_MAP.md): file-by-file firmware reference
- [PROTOCOL.md](PROTOCOL.md): RF link, puck HID, and WebUSB v31 configuration protocol
- [SETTINGS_STORAGE.md](SETTINGS_STORAGE.md): LittleFS, the append-only settings journal, and yielding flash writes
- [FIRMWARE_CHANGES.md](FIRMWARE_CHANGES.md): changes in Valve's controller and puck firmware

## Plans

- [FUTURE_PLAN.md](FUTURE_PLAN.md): roadmap for unimplemented features and follow-ups

## Archive

- [archive/](archive/): December 2026 integration records (`adr/`, `analysis/`, `audit/`), kept as written
