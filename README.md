# OpenPuck-Neo

OpenPuck-Neo is nRF52840 firmware (Adafruit Feather nRF52840 class boards, Adafruit nRF52 core 1.7.0) that impersonates the Valve Steam Controller 2 USB puck and can present the controller as 22 other USB and BLE devices. It supports four bond slots and pairs with a browser-based WebUSB configurator in 8 languages, installable as an app.

- [WebUSB Configurator](https://hiskyzen.github.io/openpuck-neo/) (Chrome or Edge)
- [Releases](https://github.com/HiSkyZen/openpuck-neo/releases)
- [Documentation index](docs/README.md)
- [Hardware verification status](docs/VERIFICATION.md)
- [Recovery paths](docs/RECOVERY.md)
- [Build and deployment](docs/BUILD_AND_DEPLOY.md)
- [Roadmap](docs/FUTURE_PLAN.md)

## Features

- **28 device personalities from one puck:** switch between Steam, Xbox, PlayStation, Switch, Joy-Con 2, Switch 2 Pro Controller, GameCube, DirectInput, SInput, Lizard, and Wake Keyboard from the configurator or directly from the controller with mode shortcuts.
- **DualSense audio and voice-coil haptics:** 4-channel USB audio (plus silent 2-channel mic) converts haptic channels 3 and 4 into Steam Controller haptic commands in real time (wave, rumble, tone, or split style). Includes controller speaker playback through the trackpads or grips, trigger haptics (adaptive-trigger effects felt on trackpads or grips), and DualSense Edge support. See [DUALSENSE_HAPTICS.md](docs/DUALSENSE_HAPTICS.md).
- **Switch Pro HD rumble:** streams both HD rumble bands as waveforms to the grip actuators and plays the high band as tones on the trackpads, with per-mode rumble toggles, grip strength, soft boost, and a grip limiter.
- **Xbox Series X|S and Elite Series 2 over GIP:** presents the genuine wired pad's USB descriptors and handshake with the MS-GIPUSB authentication opt-out (no `0x06` authentication needed on Windows), impulse triggers, Elite paddles, and Xbox Accessories app profiles applied on the puck (Quick Access + Start steps the profile). See [XBOX_GIP.md](docs/XBOX_GIP.md).
- **Console modes:** PS5 with P5General authentication via a MAX3421E adapter ([mode 13](docs/PS5_AUTH.md)), Xbox 360 console with xSM3 authentication ([mode 15](docs/XBOX360.md)), PS3 (mode 9), Original Xbox (mode 10), and Switch HORIPAD (mode 2).
- **Joy-Con 2 over BLE (mode 14):** pairs as a left and right Joy-Con 2 with trackpads as optical mice and HD Rumble 2 decoded to SC2 haptics (HD Rumble 2 is implemented, unverified on hardware). See [JOYCON2_BLE_MODE.md](docs/JOYCON2_BLE_MODE.md).
- **Switch 2 Pro Controller and GameCube:** Switch 2 Pro Controller over BLE (mode 17) and wired USB (mode 18, optional USB audio), plus GameCube Adapter (mode 19) and NSO GameCube Controller over USB (mode 26) and BLE (mode 27). Modes 17, 18, 26, and 27 are verified; mode 19 is unverified on hardware. See [NINTENDO_MODES.md](docs/NINTENDO_MODES.md).
- **Mapping profiles, binds, and tuning:** three mapping profiles per controller type and for Lizard mode (switchable on the controller), button binds, combos, macros (8 macros x 16 steps), keyboard and mouse binds, paddle profiles, trackpad D-pad, Quick Access + Select as any button, trigger deadzone and full-press point, inner and outer stick deadzones, gyro grip gates and dampening, Lizard gyro mouse, and analog pressure for PS3 and Original Xbox. See [CONTROLLER_FEATURES.md](docs/CONTROLLER_FEATURES.md).
- **Full-rate Steam haptics:** relays Steam's PCM haptic streams at full rate in Steam mode.
- **Link-safe settings saves:** writes panel edits to an append-only flash journal while a controller is connected and flushes to LittleFS when idle, avoiding link drops during saves. See [SETTINGS_STORAGE.md](docs/SETTINGS_STORAGE.md).
- **Configurator and device tools:** in-panel firmware updates from the release list (verified on-device; an interrupted transfer leaves the running firmware intact, and a power cut during apply leaves the UF2 bootloader), backup and restore, pairing management (swap or delete slots, Steam-less WebHID pairing), RF channel tools, customizable status LEDs, Wake Keyboard ([mode 16](docs/WAKE_MODE.md)), and optional ColdBoot power-on (`-DOPK_PWR_SWITCH=1`).
- **Sealed-puck self-protection:** mode lockout guard, descriptor validation, and boot guards prevent a sealed puck from getting stuck in a panel-less mode. See [Recovery](#recovery).

## Modes

Mode IDs match `OpenPuck/config.h`. Full hardware status and known limits are in [docs/VERIFICATION.md](docs/VERIFICATION.md), and per-mode notes (DirectInput, SInput, Lizard shortcuts, Switch console setup, and rumble/haptics settings) are in [docs/CONTROLLER_FEATURES.md](docs/CONTROLLER_FEATURES.md#mode-notes).

| ID | Mode | WebUSB | Hardware status | Notes |
|---|---|---|---|---|
| 0 | Steam | yes | Verified | Puck protocol for Steam Input; keyboard/mouse fallback without Steam |
| 1 | Xbox 360 | yes | Verified | PC XInput controller with right-trackpad mouse |
| 2 | Switch HORIPAD | yes | Verified | Basic Switch buttons and sticks; no gyro or rumble |
| 3 | Lizard | yes | Verified | Keyboard and mouse even while Steam runs |
| 4 | Switch Pro | yes | Verified | Switch Pro Controller with gyro and HD rumble |
| 5 | DualSense | yes | Verified | PC DualSense with gyro, touchpad, and 4-ch audio haptics ([guide](docs/DUALSENSE_HAPTICS.md)) |
| 6 | DualShock 4 | yes | Verified | PC DualShock 4 with gyro and touchpad |
| 7 | DualSense (single HID) | no | Verified | Single-HID PC personality; one controller |
| 8 | DualShock 4 (single HID) | no | Verified | Single-HID PC personality; one controller |
| 9 | DualShock 3 / PS3 | no | Verified | DualShock 3 / Sixaxis for PS3 with motion and rumble |
| 10 | Original Xbox | yes | Verified | Controller S for Original Xbox |
| 11 | DirectInput | yes | Verified | Two joysticks exposing all analog axes; input only |
| 12 | SInput | yes | Verified | Open SDL-native protocol with both trackpads, gyro, triggers, and battery |
| 13 | DualSense console (PS5) | no | Verified | P5General auth via MAX3421E adapter ([hardware guide](docs/PS5_AUTH.md)) |
| 14 | Joy-Con 2 (BLE) | yes | Verified | BLE pair with trackpads as mouse; HD Rumble 2 unverified ([notes](docs/JOYCON2_BLE_MODE.md)) |
| 15 | Xbox 360 console | no | Verified (PC only) | xSM3 auth; verified on PC only, console acceptance unverified ([setup](docs/XBOX360.md)) |
| 16 | Wake Keyboard | no | Unverified | One-shot boot keyboard for a BIOS power-on hotkey ([guide](docs/WAKE_MODE.md)) |
| 17 | Switch 2 Pro Controller (Bluetooth) | yes | Verified | Switch 2 Pro Controller over Bluetooth ([details](docs/NINTENDO_MODES.md)) |
| 18 | Switch 2 Pro Controller (USB) | no | Verified | Wired `057E:2069` with optional USB audio ([details](docs/NINTENDO_MODES.md)) |
| 19 | GameCube Adapter | no | Unverified | WUP-028 (`057E:0337`), 4 ports ([details](docs/NINTENDO_MODES.md)) |
| 20 | Xbox Series X\|S (GIP) | no | Verified | Genuine wired pad over GIP with impulse triggers ([details](docs/XBOX_GIP.md)) |
| 21 | Xbox Elite Series 2 (GIP) | no | Partially verified | Works; not every Elite feature confirmed ([details](docs/XBOX_GIP.md)) |
| 22 | DualSense Edge | yes | Verified (PC only) | Gyro, split trackpad, Fn buttons, paddles, and USB audio |
| 23 | DualSense Edge (single HID) | no | Verified (PC only) | Single-HID Edge with USB audio; one controller |
| 24 | Xbox Series X\|S (single HID) | no | Verified (PC only) | GIP data interface alone (one interface instead of three) |
| 25 | Xbox Elite Series 2 (single HID) | no | Partially verified (PC only) | GIP data interface alone (one interface instead of three) |
| 26 | NSO GameCube Controller (USB) | no | Verified | Wired `057E:2073` for Switch 2 ([details](docs/NINTENDO_MODES.md)) |
| 27 | NSO GameCube Controller (Bluetooth) | yes | Verified | NSO GameCube Controller over Bluetooth ([details](docs/NINTENDO_MODES.md)) |

Modes without WebUSB (7, 8, 9, 13, 15, 16, 18, 19, 20, 21, 23, 24, 25, 26) disconnect the configurator. Hold the shortcut modifier + A to return to Steam mode. Mode 16 also returns automatically after typing its hotkey.

## Mode shortcuts

Hold the modifier and press a button. The modifier is all four back buttons by default; the configurator's **Mode shortcuts** card can change it to Quick Access, reassign every shortcut except A, add a confirmation pulse, or turn shortcuts off.

| Modifier (<img src="docs/glyphs/back4.svg" height="18" alt="all four back buttons"> by default) + | Default | Notes |
|---|---|---|
| <img src="docs/glyphs/A.svg" height="18" alt="A"> | Steam | Fixed: always returns to Steam mode |
| <img src="docs/glyphs/B.svg" height="18" alt="B"> | Lizard | Configurable |
| <img src="docs/glyphs/X.svg" height="18" alt="X"> | Xbox 360 | Configurable |
| <img src="docs/glyphs/Y.svg" height="18" alt="Y"> | Switch Pro | Configurable |
| <img src="docs/glyphs/left.svg" height="18" alt="D-pad"> Left | PS3 | Configurable |
| <img src="docs/glyphs/up.svg" height="18" alt="D-pad"> Up | DualShock 4 (single HID) | Configurable |
| <img src="docs/glyphs/right.svg" height="18" alt="D-pad"> Right | DualSense (single HID) | Configurable |
| <img src="docs/glyphs/down.svg" height="18" alt="D-pad"> Down | Switch HORIPAD | Configurable |
| <img src="docs/glyphs/padClickL.svg" height="18" alt="Left"> <img src="docs/glyphs/padClickR.svg" height="18" alt="Right"> Trackpad click | Toggle touchpad | High buzz = on, low buzz = off |

In every mode, **Steam + Y held for 2 seconds** turns the controller off. **Quick Access + Select** can be mapped to any button per controller type in the Button map card.

## Install and update

[![OpenPuck Installation](https://img.youtube.com/vi/1YyDq-KX3dc/0.jpg)](https://www.youtube.com/watch?v=1YyDq-KX3dc)

Download a `.uf2` image from [Releases](https://github.com/HiSkyZen/openpuck-neo/releases). Versioned releases use CalVer `YY.M.N` (for example `26.12.0`). The `nightly` pre-release (`neo-<8 hex>`) is rebuilt from firmware pushes to `main` and is experimental.

| Asset (`<version>` is `YY.M.N` or `neo-<8 hex>`) | Purpose |
|---|---|
| `OpenPuck-<version>-standard.uf2` / `.hex` | Standard firmware for Adafruit Feather nRF52840 class boards |
| `OpenPuck-<version>-factory-reset.uf2` / `.hex` | Wipes settings and pairings once on first boot, then runs normally |
| `OpenPuck-<version>-debug.uf2` / `.hex` | Diagnostics enabled for bug reports |

`SHA256SUMS.txt` and `BUILDINFO.txt` are included with every release.

- **First install (UF2 drag-and-drop):** double-tap reset (or short RST and GND twice) on a board with the Adafruit UF2 bootloader so it mounts as a USB drive, then copy `OpenPuck-<version>-standard.uf2` onto the drive.
- **Updating an existing puck:** open the [WebUSB configurator](https://hiskyzen.github.io/openpuck-neo/) in **Steam mode** (panel updates work only in Steam mode) and use the **Firmware update** tab to pick a release or drop a `.uf2` file. The image is verified on-device before applying; an interrupted transfer leaves the running firmware intact, and a power cut during apply leaves the UF2 bootloader for drag-and-drop recovery.
- **Building from source:** see [docs/BUILD_AND_DEPLOY.md](docs/BUILD_AND_DEPLOY.md) and [docs/RELEASES.md](docs/RELEASES.md).

### Pairing

Connect both the puck and the Steam Controller to the same PC with data-capable USB cables while Steam is running (or use Steam-less WebHID pairing in the configurator). Steam opens a pairing prompt automatically, or you can use **Settings > Controllers > Add Controller**.

To pair to slot 2, turn the controller off, turn it back on while holding **LB + A + Steam**, then connect USB and pair. To switch slots later, turn the controller off (hold **Steam + Y** for 2 seconds) and turn it back on with **RB + A + Steam** (slot 1) or **LB + A + Steam** (slot 2).

## Recovery

A sealed puck has USB as its only interface. Five recovery paths keep it reachable (full details in [docs/RECOVERY.md](docs/RECOVERY.md)):

1. **Mode shortcut:** hold the shortcut modifier (all four back buttons, or Quick Access if chosen) + A to return to Steam mode from any mode while shortcuts are on (default on).
2. **Replug:** with "Remember last mode" off (default), every power-on boots into Steam mode.
3. **Lockout guard:** the firmware automatically turns "Remember last mode" off if mode shortcuts are off and the saved mode has no WebUSB (at mode switch, settings write, or boot).
4. **Boot and descriptor guards:** invalid GIP descriptors, 3 consecutive unhealthy boots, or 5 GIP enumerations without host Start automatically fall back to Steam mode.
5. **Bootloader and factory reset:** from Steam mode, the configurator can update firmware or reboot into the UF2 bootloader (UF2 DFU button); flashing a `-factory-reset.uf2` wipes settings and pairings once. Unsealed boards can also double-tap reset.

## Configurator

The WebUSB configurator is published at [https://hiskyzen.github.io/openpuck-neo/](https://hiskyzen.github.io/openpuck-neo/) (Chrome or Edge) and can be installed as a standalone app. It supports 8 languages: English, Korean, Japanese, Simplified Chinese, Spanish, German, French, and Brazilian Portuguese.

It handles mode switching, button mapping profiles, macros and binds, rumble and haptic tuning, status LED configuration (connection status, heartbeat, wake-only, always on, or stealth, with board presets and custom GPIO pins), RF channel tools, backup/restore, pairing management, and firmware updates.

- Linux WebUSB permissions: [docs/WEBUSB_LINUX.md](docs/WEBUSB_LINUX.md)
- Panel details, log levels, and local hosting: [docs/PANEL.md](docs/PANEL.md)

## Hardware extras

- **ColdBoot (optional build flag):** short-pressing Steam while the PC is off pulses a GPIO wired to the motherboard power-switch header. Build with `make uf2 EXTRA_FLAGS="-DOPK_PWR_SWITCH=1"`. Wiring guide: [How to wire up an NRF52 board for cold boot](https://github.com/safijari/openpuck/wiki/How-to-wire-up-an-NRF52-board-for-cold-boot).
- **3D printed cases:** [jaki-gh](https://www.thingiverse.com/thing:7371668), [BOT-Yanni](https://www.thingiverse.com/thing:7379316), [StonnedModder (USB-C to USB-A)](https://www.printables.com/model/1760684-openpuck-promicro-nrf52840-case), [plain Pro Micro case](https://www.printables.com/model/1285346-pro-micro-nicenano-nrf52840-dongle-case/collections), [TheMeanCanEHdian](https://www.printables.com/model/1830063-openpuck-case-pro-micro-nrf52840).

## Repository layout and roadmap

`main` holds the mainline nRF52840 puck firmware (`OpenPuck/`), the configurator (`panel/`), host tests (`tests/`), side tools (`tools/`), and documentation (`docs/`). ReversePuck and the Raytac MDBT50Q-CX-40 target live on `side/reversepuck` and `side/raytac-mdbt50q` ([docs/BRANCHES.md](docs/BRANCHES.md)).

See [docs/FUTURE_PLAN.md](docs/FUTURE_PLAN.md) for the roadmap. Joy-Con 2 HD Rumble 2 and the Switch 2 Pro and GameCube modes are implemented (modes 17, 18, 26, and 27 are verified; mode 19 and Joy-Con 2 HD Rumble 2 are unverified on hardware); NFC/amiibo remains future work. For architecture and adding a new USB personality, start with [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Acknowledgements

OpenPuck-Neo builds on upstream protocol discovery, firmware, and community contributions:

- [safijari/openpuck](https://github.com/safijari/openpuck) for the original OpenPuck firmware and RF/HID protocol discovery
- [ripps818/openpuck](https://github.com/ripps818/openpuck) for the fork this project builds on, including its haptics stack
- [Koutasora](https://github.com/Koutasora), [silevence](https://github.com/silevence), [bmmund](https://github.com/bmmund), and [Saffsanity](https://github.com/Saffsanity) (Wake Keyboard, PR #235)
- Froggerdog (Switch Pro profiles, PR #303) and [cadenabelcannon-ctrl](https://github.com/cadenabelcannon-ctrl) (on-controller paddle profiles and the profile-switch gesture, PR #309), whose designs the button mapping profiles build on
- [2wiCC](https://github.com/knflrpn/2wiCC) for Switch Pro mode help
- Valve, the SDL and Linux controller driver authors, [u/Careful_Tune4744](https://www.reddit.com/user/Careful_Tune4744/) for latency and Switch Pro testing, Lawstorant, Alan, and everyone who tested and reported stability issues

## On LLM use

Upstream's author ([safijari](https://github.com/safijari)) wrote this about the original project:

> Everything from discovery of the protocol to writing the arduino sketch and running various automated benchmarks invovled Claude and Codex. This readme is the only organic, single origin, ethically sourced and humanely slaughtered assemblage of words in this project. I have done my level best to review the code and I invite anyone concerned about the stability or security of this project to do the same. I test thoroughly and obsessively as the primary purpose of this project is to bring some much needed QOL to my own use of the Steam Controller.
>
> I want nothing more than for there to be a fully human coded alternative to OpenPuck that's on par with or better in every way. I would love to stop working on OpenPuck. If someone builds an alternative that matches this criteria I would also happily change the name of this project and archive this repo.

In OpenPuck-Neo, the README, documentation, and code are all written and maintained with heavy LLM assistance. The upstream statement above describes the original upstream README, not this one.
