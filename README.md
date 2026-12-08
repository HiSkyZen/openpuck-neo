# OpenPuck-Neo

OpenPuck-Neo is firmware for nRF52840 boards that impersonates the Steam
Controller 2 USB puck and presents the controller as other USB devices. It
integrates [safijari/openpuck](https://github.com/safijari/openpuck),
[ripps818/openpuck](https://github.com/ripps818/openpuck), other forks, and Neo
fixes. Protocol discovery and the original firmware are upstream work; Neo
keeps credit with those contributors.

- [Configurator](https://hiskyzen.github.io/openpuck-neo/) (Chrome or Edge)
- [Releases](https://github.com/HiSkyZen/openpuck-neo/releases)
- [Documentation index](docs/README.md)
- [Build and deployment](docs/BUILD_AND_DEPLOY.md)
- [Releases and the firmware branch](docs/RELEASES.md)
- [Roadmap](docs/FUTURE_PLAN.md)

`main` holds the mainline nRF52840 puck firmware and the WebUSB configurator.
ReversePuck and the Raytac MDBT50Q-CX-40 build moved to the `side/reversepuck`
and `side/raytac-mdbt50q` branches ([branches](docs/BRANCHES.md)).

| Path | Contents |
|---|---|
| `OpenPuck/` | The puck firmware (Arduino sketch, Adafruit nRF52 core) |
| `panel/` | The configurator: JS modules, the built `index.html`, `sw.js` and `pwa/` ([docs/PANEL.md](docs/PANEL.md)) |
| `tests/` | Host test suites (`tests/*/run.py`) |
| `tools/` | Build and CI scripts, the RF sniffer, pairtui and other side tools ([tools/README.md](tools/README.md)) |
| `docs/` | All documentation ([index](docs/README.md)) |

## Install a release

Choose an image for your board from Releases. The `nightly` pre-release is
experimental, is replaced after firmware pushes to `main`, and uses a
`neo-<8hex>` firmware version. A versioned `x.y.z` release is a separate build.

| Board / purpose | Asset (`<version>` is the firmware version) |
|---|---|
| Feather nRF52840 and compatible Adafruit UF2-bootloader boards | `OpenPuck-<version>-standard.uf2` |
| Same board, one-time settings and pairing reset | `OpenPuck-<version>-factory-reset.uf2` |
| Same board, diagnostics for bug reports | `OpenPuck-<version>-debug.uf2` |

The images also have `.hex` versions for direct flashing. Check
`SHA256SUMS.txt` for file hashes and `BUILDINFO.txt` for the source commit,
upstream base and toolchain. Double-tap reset on a board with an Adafruit UF2
bootloader, then copy its `.uf2` to the mounted drive. Boards already running
compatible firmware can use the configurator's **Firmware update** page.

## Languages

The configurator supports English, Korean, Japanese, Simplified Chinese,
Spanish, German, French and Brazilian Portuguese. Its header language selector
applies immediately; an explicit choice is remembered when browser storage is
available. Otherwise it follows the browser's preferred supported language.

## What Neo includes
- **DualSense 4-channel USB audio & voice-coil haptics:** DualSense mode presents the same USB audio function as a real DualSense (4-channel output, silent 2-channel mic). Channels 3 & 4 (the haptic tracks) are turned into Steam Controller haptic commands in real time and sent over the 2.4GHz RF link. The default **wave** style streams the haptic waveform itself to the grip actuators as PCM; rumble, tone and split (low frequencies as rumble, the rest as tones) remain as options. Linux/Proton setup: [DualSense mode & audio haptics on Linux / Proton](#dualsense-mode--audio-haptics-on-linux--proton).
- **Controller speaker:** in DualSense mode, what a game sends to the DualSense speaker can play through the grips, up to about 1.6 kHz with the bass cut. The grips are vibration actuators, so it is more a vibration trick than a speaker: voices come through but sound buzzy and thin. Off by default; turn it on in the DualSense tab.
- **HD rumble in Switch Pro mode:** each grip plays the game's HD rumble as a waveform at the game's frequencies (both bands, streamed as PCM), and each trackpad plays the high band as tones. Effects keep their texture, closer to a real Pro Controller than motor-style rumble. In the Eden emulator, enable "Direct Pro Controller driver (experimental)" to get the game's real HD rumble data.
- **Grip limiter:** strong grip vibration above a set level (85% by default) is rounded off instead of clipping into a pop. On the Switch and DS5 tabs, with a separate setting for Switch HD rumble and DualSense audio haptics, as is the Haptics style.
- **Trackpad haptic strength:** each mode's tab has click strength, tick spacing and tick strength sliders. With a tick spacing chosen the puck plays the movement ticks and the clicks itself, so both have a strength you set. This is experimental. Details: [docs/CONTROLLER_FEATURES.md](docs/CONTROLLER_FEATURES.md).
- **Per-mode rumble:** each mode keeps its own rumble switch and grip strength, and the rumble style follows the mode. See [Rumble](#rumble) below.
- **Trackpad D-pad and Quick Access + Select:** in every emulated mode, trackpads can act as a D-pad on touch or on click (diagonals included), and Quick Access + Select can act as a button of your choice (a screenshot on the Switch). Details: [docs/CONTROLLER_FEATURES.md](docs/CONTROLLER_FEATURES.md).
- **Full-rate haptic streams in Steam mode:** the controller's PCM haptic commands are relayed at full rate, so audio-to-haptics apps such as Fancy Haptics play as cleanly through OpenPuck as over USB.
- **Trigger deadzone and full-press point:** emulated modes can ignore the first part of the trigger travel and treat a pull past a set point as a full press. This helps games made for DualSense resistive triggers that never see a full pull.
- **Shortcut modifier choice:** mode shortcuts can use Quick Access as the modifier instead of all four back buttons. Shortcuts can also play a confirmation pulse or be turned off entirely. See [Mode shortcuts](#mode-shortcuts).
- **Touchpad toggle:** modifier + either trackpad click turns touchpad reporting on or off (high buzz = on, low buzz = off). Useful to stop accidental trackpad touches when you only use the sticks.
- **Enhanced PlayStation HID & feature reports:** a byte-for-byte copy of a real DualSense's report descriptor, and Feature Reports `0x03`, `0x08`, `0x09` (pairing & MAC), `0x0A`, `0x20` (accurate hardware revision and firmware version fields), `0x21`, and `0x22`, plus `GET_REPORT(0x01)` support for DirectInput game polling.
- **Additional USB modes:** PS5 console authentication through a MAX3421E adapter (mode 13, upstream #342), Joy-Con 2 over BLE with pads as mouse (14), Xbox 360 console xSM3 authentication (15), the one-shot Wake Keyboard (16), Xbox Series X|S and Elite Series 2 over GIP (20, 21; [details](docs/XBOX_GIP.md)) and DualSense Edge (22, 23).
- **Xbox Series X|S / Elite Series 2 (GIP):** one USB device with the genuine wired pad's descriptors and handshake, the MS-GIPUSB security opt-out so Windows needs no `0x06` authentication, and the Elite 2 Accessories-app profiles applied on the puck (Quick Access + Start steps the profile). Host-tested; hardware confirmation pending.
- **Settings saves that keep the controller connected:** panel edits go to an append-only flash journal while a controller is linked and are written back to LittleFS when idle ([details](docs/SETTINGS_STORAGE.md)).
- **Advanced controls:** per-type grip-sense gyro gates, gyro dampening, Lizard gyro mouse, keyboard host setting, analog pressure, button binds and macros, Joy-Con 2 pairing, and a configurable wake hotkey. Hitch-aware channel moves are opt-in and default off.
- **IMU keepalive:** emulated gyro modes re-send IMU-on every 5 seconds, following upstream #308's approach. Upstream #270's Lizard right-stick directions and 64-bit masks are already included, extended with three profiles and grip gyro gates.
- **Wake Keyboard:** [mode 16](docs/WAKE_MODE.md), ported from Saffsanity's upstream PR #235 (which called it mode 10), types a BIOS power-on hotkey and returns to the normal mode. This port has not yet been verified on hardware in Neo.
- **Fork CI:** formatting, host tests and panel checks, Pages deployment, and nightly/versioned firmware releases with hashes and build provenance, mirrored to the `firmware` branch with a `releases.json` the configurator reads ([details](docs/RELEASES.md)).

## Controller and receiver

The Steam Controller 2 has trackpads, gyro and four back buttons. OpenPuck
receives its 2.4 GHz RF reports and can relay the Steam protocol or translate
them into another device personality. The receiver supports four bond slots.
Emulated modes provide input without requiring Steam Input.

### Mode shortcuts
Hold the modifier and press a button. The modifier is all four back buttons by default; the configurator's **Mode shortcuts** card can change it to Quick Access, reassign every shortcut except A, add a confirmation pulse, or turn shortcuts off.

| Modifier (<img src="docs/glyphs/back4.svg" height="18" alt="all four back buttons"> by default) + | Default | Notes |
|---|---|---|
| <img src="docs/glyphs/A.svg" height="18" alt="A"> | Steam | Fixed: always the way back |
| <img src="docs/glyphs/B.svg" height="18" alt="B"> | Lizard | Configurable |
| <img src="docs/glyphs/X.svg" height="18" alt="X"> | Xbox 360 | Configurable |
| <img src="docs/glyphs/Y.svg" height="18" alt="Y"> | Switch Pro | Configurable |
| <img src="docs/glyphs/left.svg" height="18" alt="D-pad"> Left | PS3 | Configurable |
| <img src="docs/glyphs/up.svg" height="18" alt="D-pad"> Up | PS4 DualShock (single HID) | Configurable |
| <img src="docs/glyphs/right.svg" height="18" alt="D-pad"> Right | PS5 DualSense (single HID) | Configurable |
| <img src="docs/glyphs/down.svg" height="18" alt="D-pad"> Down | Switch HORIPAD | Configurable |
| <img src="docs/glyphs/padClickL.svg" height="18" alt="Left"> <img src="docs/glyphs/padClickR.svg" height="18" alt="Right"> Trackpad click | Toggle touchpad | High buzz = on, low buzz = off |

Also in every mode: **Steam + Y held for 2 seconds** turns the controller off. **Quick Access + Select** can act as any button you pick for each mode (a screenshot on the Switch, for example); it does nothing until you choose one in the Button map card.

### USB modes

IDs match `OpenPuck/config.h`. Numbers are never reused; 17 to 19 are
reserved (Switch 2 Pro BLE / USB, Joy-Con 2 USB) and not implemented.

| ID | Mode | Description |
|---|---|---|
| 0 | Steam | Puck protocol for Steam Input; keyboard/mouse fallback without Steam |
| 1 | Xbox 360 | PC XInput controller with right-trackpad mouse |
| 2 | Switch HORIPAD | Basic Switch buttons and sticks; no gyro or rumble |
| 3 | Lizard | Keyboard and mouse even while Steam runs |
| 4 | Switch Pro | Switch Pro Controller with gyro and HD rumble |
| 5 | PS5 DualSense | PC DualSense with gyro, touchpad and four-channel audio haptics |
| 6 | PS4 DualShock | PC DualShock 4 with gyro and touchpad |
| 7 | PS5 DualSense (single HID) | Bare single-HID PC personality; one controller |
| 8 | PS4 DualShock (single HID) | Bare single-HID PC personality; one controller |
| 9 | PS3 DualShock | DualShock 3 / Sixaxis for PS3, with motion and rumble |
| 10 | Original Xbox | Controller S for Original Xbox |
| 11 | DirectInput | Analog inputs split over two joysticks; input only |
| 12 | SInput | Open SDL-native protocol with both trackpads, gyro, triggers and battery |
| 13 | PS5 console auth | P5General authentication over a MAX3421E adapter; [hardware guide](docs/PS5_AUTH.md) |
| 14 | Joy-Con 2 | Bluetooth LE pair with pads as mouse; [pairing and limitations](docs/JOYCON2_BLE_MODE.md) |
| 15 | Xbox 360 console | Console identity with xSM3 authentication; [setup](docs/XBOX360.md) |
| 16 | Wake Keyboard | One-shot boot keyboard for a BIOS power-on hotkey; [guide](docs/WAKE_MODE.md) |
| 20 | Xbox Series X\|S | Genuine wired Series X\|S pad over GIP, impulse triggers; [details](docs/XBOX_GIP.md) |
| 21 | Xbox Elite Series 2 | Genuine Elite 2 over GIP with paddles and on-puck profiles; [details](docs/XBOX_GIP.md) |
| 22 | PS5 DualSense Edge | DualSense Edge with gyro, split trackpad, Fn buttons and paddles, USB audio |
| 23 | PS5 DualSense Edge (single HID) | Clean single-HID Edge with USB audio |
| 24, 25 | Xbox Series X\|S, Elite Series 2 | Same devices as 20 and 21, kept for older saved configs |

Modes 7, 8, 9, 13, 15, 16, 20, 21, 23, 24 and 25 have no WebUSB connection. Use the configured
shortcut modifier + A to return to Steam. Mode 16 also returns automatically
after its hotkey sequence and does not overwrite the persisted mode.

### Advanced settings (configurator)
The **Advanced** page (firmware with WebUSB v31 advanced settings) sets: grip-sense gyro activation per controller type, gyro dampening, the Lizard gyro mouse, hitch-aware RF channel moves (off by default), the keyboard/mouse host, analog pressure for PS3 / Original Xbox, per-button binds (combos, macros, keyboard keys, mouse) with 8 macros of up to 16 steps, Joy-Con 2 pairing, and the wake hotkey (fields 185/186). Paddle profiles stay on the Button mapping page. Protocol: [docs/PROTOCOL.md](docs/PROTOCOL.md) section 10.3.

### Hosting the configurator from your fork
`.github/workflows/pages-deploy.yml` publishes the configurator (`panel/index.html`) to GitHub Pages on every push to `main` that changes the panel. On a fork, first enable workflows in the **Actions** tab (GitHub disables them on new forks), then set **Settings → Pages → Source: GitHub Actions** once; the panel then opens at `https://<owner>.github.io/<repo>/` in Chrome or Edge, and its firmware-update page reads releases from that same repository.

**DirectInput mode** exists because Steam Input funnels everything through XInput, so only a handful of the
controller's analog inputs can be live at once — a problem for flight and space sims, which bind axes through
DirectInput. DirectInput itself caps a device at 8 axes, so this mode presents the controller as **two**
joysticks (two HID collections, one USB interface):

| Device | Axes | Buttons |
|---|---|---|
| #1 | X/Y = left stick, Rx/Ry = right stick, Z/Rz = left/right trigger, hat = D-pad | 1-26: A B X Y, LB RB, LT RT, Start, Select, L3 R3, D-pad U D L R, L4 R4 L5 R5, pad clicks, pad touches, Steam, QAM |
| #2 | X/Y = left trackpad, Rx/Ry = right trackpad, Z/Rz/Slider = gyro X/Y/Z | 1-4: left/right pad click, left/right pad touch |

Trackpad axes **latch**: they hold the last touched position (so a pad works as a throttle/trim slider) and
re-centre when you *click* that pad. No remapping is applied in this mode — every physical button, paddles
included, is its own bindable button, since the sim does the binding. The mode is input-only: DirectInput
force feedback is a separate HID class, so rumble is not wired up here (use another mode if you want rumble).
DirectInput is a Windows API — on Linux/SteamOS the SInput mode below is the one that exposes everything.

**SInput mode** speaks [SInput](https://docs.handheldlegend.com/s/sinput), Hand Held Legend's open gamepad
protocol that SDL3 and Steam Input bind with a dedicated driver. It is the one mode that doesn't impersonate
anybody: sticks, *both* analog triggers, gyro + accelerometer, **both** trackpads (as two touchpads) and the
battery level are all reported natively and simultaneously, with rumble coming back from the host. It needs an
SDL build that ships the SInput driver (SDL 3.4+ / a current Steam client); older hosts fall back to seeing a
plain HID gamepad.

Note: to use the Switch mode on a real Switch you'll need to [enable the pro controller wired communication option](https://www.nintendo.com/en-gb/Support/Troubleshooting/How-to-Enable-Disable-Pro-Controller-Wired-Communication-1516284.html).

### Rumble
In the translated modes (Xbox, Switch, PlayStation) the puck decodes the host's rumble packet itself. Each mode's tab under **Button mapping** has its own rumble on/off switch and **Grip rumble strength** (200% by default, 100% on the Switch tab). The rumble style follows the mode: Switch Pro mode plays HD rumble, the other modes normal rumble. The Switch and DS5 tabs also have a **Haptics style** (Wave, Tone, Split or Rumble; both start on Wave), **Soft boost** (raises quiet haptics such as footsteps so you can feel them; up to 1.5× by default) and **Grip limiter** (85% by default: strong grip vibration above that level is rounded off instead of clipping into a pop; raise it for more punch on the strongest hits, lower it for smoother ones). Both are kept separately for Switch HD rumble and DualSense audio haptics, so each system can use what suits it. The DS5 tab also has **Trigger haptics**: the Steam Controller has no trigger motors, so a game's adaptive-trigger effects play on the trackpads (or the grips, or both) as ticks into the resistance zone and a click when a weapon trigger breaks. The puck reports the trigger state a real DualSense would, so games that fire on it, like Stellar Blade's gun, work with their adaptive triggers on. The **Test rumble** button buzzes the controller at the current mode's strength, and **Test haptic rumble** pans a tone across the grips, left to right and back. Steam mode relays Steam's own haptics untouched, so these settings don't apply there.

### DualSense Mode & Audio Haptics on Linux / Proton
Full notes, measurements and known issues: [docs/DUALSENSE_HAPTICS.md](docs/DUALSENSE_HAPTICS.md).

1. **PipeWire:** no WirePlumber config is needed. The stock DualSense profile gives a 4-channel `...Wireless_Controller-00.Direct__Direct__sink`. Set its haptic channels to 100% once (WirePlumber starts new outputs at about 6% signal):
   ```sh
   pactl set-sink-volume alsa_output.usb-Sony_Interactive_Entertainment_Wireless_Controller-00.Direct__Direct__sink 40% 40% 100% 100%
   ```
   Optional: `make install-wireplumber` installs a hook that does this automatically for a new output.
2. **Proton:** games that open the "Wireless Controller" audio endpoint by name (e.g. *Hi-Fi Rush*) work on any Proton. Sony PC ports using libScePad (e.g. *Stellar Blade*) need GE-Proton 11-6 or newer and Steam Input turned off for the game. Don't set `PROTON_SONY_DUALSENSE_AS_DUALSHOCK4`, which hides the DualSense. Proton-Wineland before `wineland-11.0-20261005` loses DualSense haptics through its PipeWire audio driver: update it, or add `PROTON_USE_PIPEWIRE=0 %command%` on an older build.
3. ***Final Fantasy XIV*:** input and haptics work through its DualSense mode (USB, "PlayStation controller support" on). On Wine 11 builds (GE-Proton 11.x) an older prefix can leave the game with no buttons; close the game and run `tools/fix-dualsense-prefix.py <prefix> --ffxiv-cfg <FFXIV.cfg>` (details in the haptics notes, section 9).
4. **In-game:** enable the controller haptics / controller sound effects option where the game has one. The haptics style and gain are in the web panel's DualSense tab; wave, the default, feels best overall.
### A note on the Lizard mode:
The Lizard mode behaves similarly to how the controller behaves when Steam is closed, but this will work even when Steam is open. This has a few advantages
the biggest one being that you can use inputs when a high privilege application is in the foreground (like the Task Manager, when using Steam if you wanna be able to do that Steam must be run as admin).

Additionally it has some shortcuts that might be useful: Steam + L5/R5 will do volume control, RB is Alt so you can RB + Select to move through windows, LB is Ctrl 
and Steam + L4 is Ctrl + Alt + Delete.

# How to install/use it
### Video demo

[![OpenPuck Installation](https://img.youtube.com/vi/1YyDq-KX3dc/0.jpg)](https://www.youtube.com/watch?v=1YyDq-KX3dc)

The easiest way to install is to grab a uf2 file from the GitHub releases and drag and drop it onto the folder that the microcontroller mounts when in DFU mode. Fresh microcontrollers should already be in DFU mode and present like a flash drive. If they are not in DFU mode you'll need to short the RST and GND pints twice in quick succession. If you've already flashed openpuck you can update it straight from the [webusb configurator](https://hiskyzen.github.io/openpuck-neo/)'s **Firmware update** tab: pick a version from the built-in releases list (with an optional factory-reset variant), or drag and drop a `.uf2` — the firmware is sent to the puck over the same WebUSB connection, verified on-device, and applied automatically on a reboot. A failed or interrupted transfer leaves the running firmware untouched, and even a power cut during the apply just leaves the puck in its UF2 bootloader (drag-and-drop recovery) — it can't end up half-flashed. The `UF2 DFU` button still reboots into the mass-storage bootloader for manual drag-and-drop.

**Neo builds:** firmware pushes to `main` replace the experimental `nightly`
pre-release. Push an `x.y.z` tag, or manually run **Firmware releases (this
fork)** with `channel=release` and a version, to publish a versioned release.
The configurator is the page published from `main`; its release list reads
the repository serving the GitHub Pages site, or `HiSkyZen/openpuck-neo` when
served elsewhere.

See [build instructions document](./docs/BUILD_AND_DEPLOY.md) for  details on how to flash the MCU during development.

# Pairing
Both OpenPuck and the controller need to be hooked up to the same machine with a data capable USB C cable at the same time and Steam must be running. Steam should in most cases automatically pop up a menu to pair the controller. If not, you can go to Settings -> Controllers and press "Add Controller".

If you want to use the second slot for OpenPuck, you'll need to first turn the controller off and then hold LB + A + Steam to turn the controller back on (the chime when the controller comes on in this mode sounds different). Then connect the USB C cable and continue to pair.

Switching slots requires turning the controller off (Steam + Y if steam is running, Steam + Y held for 2 seconds if Steam isn't running or if you're in a different mode, or just hold the Steam button for an eternity until the controller shuts off) and then you hold RB for slot 1 and LB for slot 2 while holding A and Steam to turn the controller back on.

# Status LED
The onboard user LED (P0.15 / Pin 24 on the SuperMini) indicates connection and pairing state:

- **Solid ON**: Connected to controller.
- **Fast blink (5 Hz)**: Scanning, pairing, or connecting.
- **Slow blink (1 Hz)**: Idle / disconnected.
- **Off**: Host PC asleep (flashes 500 ms when waking the PC).

LED behavior can be customized in the [WebUSB configurator](https://hiskyzen.github.io/openpuck-neo/) under the **Status LED** card. You can choose different behaviors (Connection status, Heartbeat pulse, Wake-only flash, Always on, or Always off / stealth mode), select pin presets (SuperMini / Nice!Nano, Nordic Dongle PCA10059, Feather), configure custom GPIO pins with independent behaviors per LED, invert polarity, and trigger a test flash.

# Configuration
A webusb based configuration UI is available [here](https://hiskyzen.github.io/openpuck-neo/). It allows switching the mode manually, remapping buttons with three mapping profiles per controller type and for Lizard mode (switchable from the controller with the shortcut modifier + LB/RB; see [CONTROLLER_FEATURES.md](docs/CONTROLLER_FEATURES.md#mapping-profiles)), adjusting rumble strength (each **Button mapping** tab has a **Reset to defaults** button), configuring status LED behavior, and more. This will likely only work in Chrome and Edge and needs the pro micro to be connected via USB to the same computer for it to function. Note that it might not work in all modes on all machines but should always work in the Steam Controller mode (which you can revert to with modifier + A). Note that in some modes the webusb connection might not work. If you're encountering that try going back to the Steam Controller mode and unplugging and replugging the dongle.

This is this fork's configurator, with its settings (triggers, per-mode rumble, grip limiter, DualSense haptics and speaker, shortcut modifier). Upstream's configurator at safijari.github.io doesn't have them.

If you're running Linux and your browser still shows "disconnected" after selecting the OpenPuck in the device selector, it's probably a permissions issue. Check [this document](./docs/WEBUSB_LINUX.md) for more details.

You can copy configurations between OpenPucks using the export/import card in this webusb UI as well. This allows for some interesting [hotswapping capability](https://www.youtube.com/watch?v=6RnsXVlHAoM) where controllers can switch between pucks without needing to swap slots.

# 3D Printed Cases
- [jaki-gh](https://github.com/jaki-gh) has contributed a 3D printable housing with OpenPuck written on it alongside a Steam logo. You can find that [here](https://www.thingiverse.com/thing:7371668).
- [BOT-Yanni](https://www.reddit.com/user/BOT-Yanni/) designed a slim case with OpenPuck written on it and a cute little glyph of the Steam Controller. You can find that [here](https://www.thingiverse.com/thing:7379316).
- [StonnedModder](https://www.printables.com/model/1760684-openpuck-promicro-nrf52840-case) built a case meant to accomodate a USB C to USB A adapter which you can find [here](https://www.printables.com/model/1760684-openpuck-promicro-nrf52840-case).
- Another plain case for these pro micros can be found [here](https://www.printables.com/model/1285346-pro-micro-nicenano-nrf52840-dongle-case/collections).
- Possibly [the cutest case](https://www.printables.com/model/1830063-openpuck-case-pro-micro-nrf52840) by TheMeanCanEHdian

# ColdBoot Functionality
ColdBoot lets a paired Steam Controller turn the PC on from a fully off state: a short press of the Steam button makes the puck pulse a GPIO pin that closes the motherboard's power-switch circuit, exactly like pressing the case power button. It works because the USB port keeps standby power on the board while the PC is off, so the puck stays awake and keeps listening. It only fires when the host is genuinely off (USB not enumerated), so it can't send a stray power press during normal use.

This needs a little extra wiring (one resistor, one transistor, two wires to the front-panel header) and is off by default in the firmware -- build it with `make uf2 EXTRA_FLAGS="-DOPK_PWR_SWITCH=1"`.

Bill of materials, schematic, and step-by-step wiring instructions: [How to wire up an NRF52 board for cold boot](https://github.com/safijari/openpuck/wiki/How-to-wire-up-an-NRF52-board-for-cold-boot).

# Roadmap

See [docs/FUTURE_PLAN.md](docs/FUTURE_PLAN.md). NFC and the Joy-Con 2 HD Rumble 2
back-channel are planned there and are not implemented. Mode 17 (Switch 2 Pro)
is reserved, not an available USB mode.

# Contributions
The firmware is split into small, single-responsibility modules under `OpenPuck/` (one file per emulated controller, plus the RF, config, and host-interface layers). Start with [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the map of how it all fits together and how to add a new USB personality.

Report the board, firmware version, mode and reproduction steps with an issue. Hardware coverage varies; a successful build or host test does not establish console compatibility.

# Acknowledgements
- [safijari](https://github.com/safijari) for the original firmware and protocol work, and [ripps818](https://github.com/ripps818) for the fork this integration builds on
- [Koutasora](https://github.com/Koutasora), [silevence](https://github.com/silevence), [cadenabelcannon-ctrl](https://github.com/cadenabelcannon-ctrl), [bmmund](https://github.com/bmmund), and the other fork and upstream contributors whose work is integrated here
- [Saffsanity](https://github.com/Saffsanity) for the Wake Keyboard implementation in upstream PR #235
- Valve for putting out the amazing controller
- Whoever wrote the drivers for SDL / Linux
- Alan for not scalping and selling me this controller for $120
- https://github.com/knflrpn/2wiCC for the Switch Pro controller mode help
- Massive thanks to [u/Careful_Tune4744](https://www.reddit.com/user/Careful_Tune4744/) for latency testing as well as testing and giving feedback on the Switch Pro mode
- Thanks to Lawstorant from a mutual discord server for constructive criticism of the repo's state
- Everyone that participated in [issue #17](https://github.com/safijari/openpuck/issues/72) or reported/tested stability issues on various boards
- Froggerdog for [pull request #303](https://github.com/safijari/openpuck/pull/303) (Switch Pro back-button profiles) and cadenabelcannon-ctrl for [pull request #309](https://github.com/safijari/openpuck/pull/309) (on-controller paddle profiles and the profile-switch gesture): this fork's button mapping profiles build on their designs

# * On LLM Use
Upstream's author ([safijari](https://github.com/safijari)) wrote this about the original project:

> Everything from discovery of the protocol to writing the arduino sketch and running various automated benchmarks invovled Claude and Codex. This readme is the only organic, single origin, ethically sourced and humanely slaughtered assemblage of words in this project. I have done my level best to review the code and I invite anyone concerned about the stability or security of this project to do the same. I test thoroughly and obsessively as the primary purpose of this project is to bring some much needed QOL to my own use of the Steam Controller.
>
> I want nothing more than for there to be a fully human coded alternative to OpenPuck that's on par with or better in every way. I would love to stop working on OpenPuck. If someone builds an alternative that matches this criteria I would also happily change the name of this project and archive this repo.

**In this fork,** the README is no longer hand-written. Large parts of it were written with Claude: the fork notes and feature list at the top, the mode shortcut and mode tables, and the DualSense setup notes. This fork's code and other docs were also written with heavy LLM help. The upstream statement above describes upstream's README, not this one.
