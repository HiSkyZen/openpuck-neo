# Switch Pro trackpad D-pad, shortcuts, HD rumble and mapping profiles

## Trackpads

Every emulated mode can use a trackpad as a D-pad, on touch or while clicked, including diagonals. On click, the click presses the D-pad instead of its own mapping (touchpad click, mouse button). Each type's **D-pad feedback** pulses the pad each time its direction changes, even without lifting your finger, so sliding from down to down-right is felt, and on each D-pad click while Trackpad haptics is Off (with it on, every click already pulses). A pad on a D-pad mode has its Click setting greyed out. The Switch Pro-only settings (Quick Access + Minus target, gyro mapping) are on the Switch tab of Button mapping in the configurator.

The Switch Pro back-button profiles from the upstream PR were removed in OpenPuck-Neo. Every emulated type now has mapping profiles of its own (below).

### Pressure-sensitive buttons from the trackpads (PS3, Original Xbox)

The DualShock 3 and the Original Xbox controller report how hard each face button (and, on the DS3, each D-pad direction) is pressed. Under **Analog pressure** on the Advanced page, either mode can take that pressure from a trigger (as before) or from the **Trackpads**. Trackpads cuts each pad into four with an X: the left pad's top, right, bottom and left are D-pad Up, Right, Down and Left, and the right pad's are the face button in that place (Triangle, Circle, Cross, Square on the DS3; Y, B, A, X on the Original Xbox). The button is pressed as hard as the pad is pressed, from the pad pressure the controller reports, and pressing the pad down to its click is a full press (that also sets the pad's full scale). The pads then do nothing else in that mode (no D-pad, stick or click mapping of their own), and the triggers stay L2/R2. The Original Xbox D-pad has no pressure, so there it is on past a light press. The pad pressure's scale on the Steam Controller 2 is untested on hardware.

### Trackpad haptic strength

Each mode's tab has three sliders under **Trackpads**. **Click strength** sets the clicks the puck sends itself (Clicks only mode, the PlayStation modes, the D-pad feedback and the test haptic), from -20 dB to +12 dB, +7 dB by default; Steam's own range tops out at 12 dB. **Tick spacing** and **Tick strength** are for the movement ticks with Trackpad haptics On. The controller plays its own ticks and clicks at a fixed strength, and Controller's own, the lowest spacing, leaves them that way. Any other spacing (Sparse, Normal, Dense, Densest) makes the puck play both itself, the ticks at Tick strength and the clicks at Click strength, with the ticks paused around a click so it stands out. To do that the puck sets the controller's tick spacing to its maximum and its trackpad click pressure to -1, which turns off its own tick and click pulses; going back to Controller's own restores them at once. Clicks only has no ticks. Tick spacing and strength are untested on the Steam Controller 2. Steam mode relays Steam's own settings, so these sliders don't apply there. All three are part of the per-type haptic settings in [PROTOCOL.md](PROTOCOL.md). Lizard mode has the same four controls of its own in a **Trackpad feedback** card on the Lizard tab: Trackpad haptics (On by default, so the controller's own ticks and clicks play), Click strength, Tick spacing and Tick strength. Steam mode's lizard (Steam closed) leaves the trackpads to Steam.

## Rumble

Rumble follows the mode: Switch Pro mode plays HD rumble, every other emulated mode plays normal rumble, and Steam mode relays Steam's own haptics. Each mode's tab in Button mapping has its rumble on/off switch and grip rumble strength; HD trackpad strength is on the Switch tab, and Haptics style and Grip limiter on the Switch and DS5 tabs, each kept per controller type (below). A config from before per-mode strength gives every mode the previous global strength.

HD rumble plays the game's HD rumble at the game's frequencies. Each grip actuator, where a Pro Controller has its actuators, plays its side's low and high bands summed into one waveform, streamed as 4 kHz PCM. Each trackpad plays its side's high band as a tone. Grip rumble strength scales the grip waveform and HD trackpad strength the pad tones, independently. The Switch tab's **Haptics style** (protocol 30, separate from the DualSense's) changes how the grips play it: **Wave** (the default) is the streamed waveform above; **Tone** plays each side's stronger band as a smooth 0x83 tone; **Split** plays the low band as 0x80 rumble and the high band as a tone; **Rumble** plays the stronger band of each side as plain 0x80 rumble. The pads always play the high band, and the Grip limiter only shapes the Wave style.

Amplitude follows Nintendo's scale: amplitude code 100 (`0xC8`, what SDL and the public amplitude table use for full strength) is 1.0, and codes above it play at full scale. Until 2026-10-05 the firmware put 1.0 at code 127, so every effect played at 0.56× of its intended level. Where the two bands sum past the Grip limiter level (default 85% of full scale, on the Switch and DS5 tabs, a separate setting for each), the waveform is rounded off toward full scale instead of clipping, which played as pops. In a 205 s Super Mario Odyssey capture at the default 200% grip strength the band sum reached the knee in 0.8% of updates and passed full scale in 0.2%; the median was 5% of full scale.

**Emulators:** Eden through SDL sends only plain two-motor rumble in HD format (fixed ~150 Hz frequencies, a report every ~50 ms). For the game's real HD rumble (changing frequencies, a report every ~3-4 ms), enable "Direct Pro Controller driver" in Eden's controller settings, then reselect the puck as player 1's input device ("Pro Controller 1"): the old SDL bindings stop working once the direct driver owns the pad. The driver reads the device-type byte at SPI `0x6012` and gets no input unless it reads 3 (Pro Controller), which the firmware returns since 2026-10-05.

The grip stream starts about 35 ms after the first rumble (estimated; the controller holds 24 ms of it in its PCM buffer) and stays up through gaps of up to 500 ms, so later effects in a scene start without that delay. It stops 500 ms after the game goes silent. In gameplay it made each effect's intent easier to tell apart than grip tones did, which is why it replaced them.

Pad tones last 120 ms. A tone is re-sent at once on a hit (+6 dB), on a retune or a 2 dB step at most every 32 ms, and otherwise every 50 ms, so small amplitude jitter doesn't restart it. An actuator whose band goes quiet is cut within about 25-50 ms. A stale report, silence, suspend or disabled rumble stops output, and the finite duration bounds output even if an RF stop is lost.

The trackpad command ceiling is −15 dB from 250–300 Hz, returning gradually to −3 dB over 230–250 and 300–320 Hz. This frequency-dependent ceiling came from controller calibration and gameplay testing; it is not a measured acoustic limit or a guarantee for every controller. Effects already quieter than the ceiling keep their level. The grip waveform has no ceiling. Packed rumble timing is approximated. Trackpad strength 0 disables HD pad output; native pad feedback remains separate.

The other shaping styles (Mono, Heavy, Light, Swapped, Punchy, Soft) remain in the firmware only as a diagnostic: the serial console's `RY<n>` applies one until the next settings change.

## Shortcuts

Hold the modifier (Quick Access or all four back buttons) plus a button to switch mode; the toggles are in the configurator's Mode shortcuts card. Shortcuts, confirmation pulses and the Quick Access + Select action can be disabled separately. Defaults keep the original arrangement: all four back buttons, with confirmation pulses and Quick Access + Select off. Modifier + trackpad click toggles the touchpad with either modifier.

| Modifier + button | Action |
| --- | --- |
| B / X / Y | Assigned mode |
| D-pad Left / Up / Right / Down | Assigned mode |
| A | Return to Steam |

Quick Access + Minus/Select/Menu has a target of its own for each controller type, in the Button map card beside the Quick Access mapping. It is always on and defaults to none for every type, so nothing changes until you pick a button (on the Switch, Take screenshot is the usual choice; Guide, Home or PS gives the Steam button's role). It works with either modifier setting. Minus is suppressed until release, including if Quick Access is released first. Holding Capture retains the console's normal capture hold behavior.

Quick Access retains its normal per-type mapping when it is not reserved as the enabled modifier. Selecting the four-back modifier suppresses the four paddles while held together; otherwise normal paddle mappings apply.

The upstream PR's D-pad haptic shortcuts (cycling rumble styles and strength steps) were removed in OpenPuck-Neo, along with its rumble presets and strength steps.

## Mapping profiles

Each emulated controller type (Xbox, Switch, DS4, DS5) has three mapping profiles, and one of them is in use. A profile sets what each of 24 buttons acts as: the face buttons, bumpers, stick clicks, the Select- and Start-side buttons, Steam, the D-pad, the four back buttons, Quick Access, both trackpad clicks and each trigger's full-pull click. It also holds what touching each trackpad does. A button can act as nothing, as any button the emulated controller has, or, where the mode has something to click, as a trackpad click: the touchpad on the PlayStation tabs, the mouse buttons on Xbox. The PlayStation tabs name the face buttons Cross, Circle, Square and Triangle.

In the configurator, each type's Button mapping tab edits one profile at a time: choose it in the profile strip, change its buttons, then **Use this profile** to put it in use. A dot marks the profile in use. **Copy over this profile** replaces the profile being edited with another one, and **Reset this profile** returns it to the factory mapping. **Reset to defaults** in the header resets all three profiles and puts profile 1 in use.

**Apply Nintendo layout** exchanges what the four face buttons act as in the profile being edited: A and B, and X and Y (on the PlayStation tabs, Cross and Circle, and Square and Triangle, which the button's tooltip spells out). It changes only those four entries. While they are exchanged the button reads **Revert Nintendo layout** and puts them back as themselves. It replaces the old A/B + X/Y swap switch.

On the PlayStation tabs, **Create = touchpad click** makes the Create button press the touchpad in the profile being edited (it changes that one entry; while it is set the button reads **Revert Create button**). It replaces the old Create = touchpad click switch; a puck that had the switch on carries it into its profiles on the first boot with profiles.

The **Trackpads** card has a column for each pad. *Touch* is what touching the pad does: the touchpad on the PlayStation types, the mouse on Xbox's right pad (its speed and glide are in the same card), a stick, or the D-pad. **Disabled** (PlayStation pads and the Xbox right pad) ignores the touch altogether; the other pads already do nothing when Touch is Off. *Click* is what the click acts as, the same setting as the button map used to hold, so a pad that drives a stick, or is disabled, can keep or change its click; set Click to none to silence the pad entirely. Trackpad haptics, D-pad feedback, and on the Switch types HD trackpad strength, are in the card too. In Xbox 360 mode a click is the mouse's left button on the right pad and the right button on the left pad, unless you map it elsewhere.

To switch profiles on the controller, hold the profile switch's modifier (all four back buttons or Quick Access) and press the previous or next profile button, LB and RB by default. With its confirmation pulse on, the controller buzzes the new profile's number. While the modifier is held, those two buttons do not reach the game. This works whether or not mode shortcuts are on. The **Profile switch shortcut** card turns it off, picks other buttons (LB, RB, L3, R3, Select or Start), and sets its own modifier and confirmation pulse, separate from the Mode shortcuts'; it is one setting for every type. Until you set them, it uses the Mode shortcuts' modifier and buzzes, as older firmware always does. The new profile is saved 3 seconds after the last switch, so stepping through several writes flash once.

Lizard mode has three profiles of its own, each a whole set of keyboard and mouse bindings. The Lizard tab of Button mapping shows a profile strip above the bindings editor: choose the profile to edit, **Use this profile** to make Lizard mode use it, or **Copy this profile** over another one. **Reset to defaults** in the editor resets the profile on screen. The same controller shortcut steps through them while the puck is in Lizard mode. Profile 1 is the map older firmware reads, so a downgrade keeps it; profiles 2 and 3 start as copies of it. Steam mode's seamless lizard (Steam closed) keeps the built-in bindings and has no profiles.

The profiles build on Froggerdog's Switch Pro back-button profiles ([pull request #303](https://github.com/safijari/openpuck/pull/303)) and cadenabelcannon-ctrl's on-controller paddle profiles and profile-switch gesture ([pull request #309](https://github.com/safijari/openpuck/pull/309)).

## Button binds and macros

The binds card on the Advanced page lists only the binds you add, per controller type, plus one table for the Switch 2 modes (14, 17, 18) and one for the GameCube modes (19, 26, 27). Each bind is one button, or two buttons held together, and what it does: a button combo, a macro, a keyboard key or a mouse button / wheel notch (keyboard and mouse need a PC host). A one-button bind takes the button over in every mode of that type. A two-button bind takes both buttons only while both are held: each button still works alone (it passes through until the second arrives), and a one-button bind on either waits while the pair is held. Up to 16 binds per type. Binds saved by older firmware load as one-button binds. Untested on hardware: two-button binds and the Switch 2 and GameCube tables.

## Mode notes

### DirectInput

DirectInput mode exists because Steam Input funnels everything through XInput, limiting how many analog inputs can be live at once. Flight and space sims bind axes through DirectInput, which caps a single device at 8 axes, so this mode presents the controller as two joysticks (two HID collections on one USB interface):

| Device | Axes | Buttons |
|---|---|---|
| #1 | X/Y = left stick, Rx/Ry = right stick, Z/Rz = left/right trigger, hat = D-pad | 1-26: A B X Y, LB RB, LT RT, Start, Select, L3 R3, D-pad U D L R, L4 R4 L5 R5, pad clicks, pad touches, Steam, QAM |
| #2 | X/Y = left trackpad, Rx/Ry = right trackpad, Z/Rz/Slider = gyro X/Y/Z | 1-4: left/right pad click, left/right pad touch |

Trackpad axes latch: they hold the last touched position (so a pad works as a throttle or trim slider), and a click does not move them, so the click can be bound on its own. **Advanced > DirectInput trackpads** can recenter both pads' axes when the finger lifts, or on a click until the finger lifts; both are off by default. No remapping is applied in this mode; every physical button, paddles included, is its own bindable button for the sim to bind. The mode is input-only: DirectInput force feedback uses a separate HID class, so rumble is not wired up (use another mode for rumble). DirectInput is a Windows API; on Linux and SteamOS, use SInput mode to expose all inputs.

### SInput

SInput mode speaks [SInput](https://docs.handheldlegend.com/s/sinput), Hand Held Legend's open gamepad protocol that SDL3 and Steam Input bind with a dedicated driver. It does not impersonate another controller: sticks, both analog triggers, gyro and accelerometer, both trackpads (as two touchpads), and battery level are reported natively and simultaneously, with rumble returned from the host. It requires an SDL build that ships the SInput driver (SDL 3.4+ or a current Steam client); older hosts fall back to seeing a plain HID gamepad.

### Lizard

Lizard mode behaves similarly to how the controller works when Steam is closed, except it stays active even while Steam is running. This allows controller input when a high-privilege application (such as Task Manager) is in the foreground without running Steam as administrator.

Built-in shortcuts:

- **Steam + L5 / R5**: volume control
- **RB**: Alt (for example, **RB + Select** moves through windows)
- **LB**: Ctrl
- **Steam + L4**: Ctrl + Alt + Delete

### Switch on a console

To use Switch mode on a real Nintendo Switch, enable [Pro Controller Wired Communication](https://www.nintendo.com/en-gb/Support/Troubleshooting/How-to-Enable-Disable-Pro-Controller-Wired-Communication-1516284.html) in the console settings.

### Rumble and haptics settings

In the translated modes (Xbox, Switch, PlayStation), the puck decodes the host's rumble packets itself. Each mode's tab under **Button mapping** has its own rumble on/off switch and **Grip rumble strength** (200% by default, 100% on the Switch tab). The rumble style follows the mode: Switch Pro plays HD rumble, and the other translated modes play normal rumble.

The Switch and DS5 tabs also include **Haptics style** (Wave, Tone, Split, or Rumble; both start on Wave), **Soft boost** (raises quiet haptics such as footsteps; up to 1.5x by default), and **Grip limiter** (85% by default: strong grip vibration above that level is rounded off instead of clipping into a pop; raise it for more punch on the strongest hits, lower it for smoother output). These settings are stored separately for Switch HD rumble and DualSense audio haptics.

The DS5 tab also has **Trigger haptics**: because the Steam Controller has no trigger motors, a game's adaptive-trigger effects play on the trackpads, the grips, or both as ticks into the resistance zone and a click when a weapon trigger breaks. The puck reports the trigger state a real DualSense would, so games that fire on it (such as *Stellar Blade*'s gun) work with adaptive triggers on.

**Test rumble** buzzes the controller at the current mode's strength, and **Test haptic rumble** pans a tone across the grips from left to right and back. Steam mode relays Steam's own haptics untouched, so these settings do not apply there.

## Upgrade and legacy behavior

The first boot with profiles builds `btnmap.bin` from the existing settings: all three profiles of a type start as copies of its back-button, Quick Access, swap and trackpad-to-stick settings. An A/B swap that was on carries over as swapped face-button entries. Older configurators, backups and the serial console keep working through those older settings, which now read and edit the profile in use. Backups from this configurator carry every profile, the three Lizard binding maps and the profile-switch buttons (backup version 3). Restoring one sends only the entries that differ, and firmware without profiles restores its single mapping from the older settings.


Configuration fields are appended after the extension bytes, so an existing cfg.bin keeps every setting and the new fields start at their defaults. Bytes of removed settings (profiles, rumble presets, strength steps, per-type rumble style) stay in the layout as reserved space.

Settings, bonds and lizard maps use verified temporary-file writes before replacement. Nonblank storage is not automatically formatted after a failed mount. The configurator reports unavailable storage and failed saves.

These settings ride a separate `0xAE` frame requested with op `0x27`, and their WebUSB fields are 230-240 (the upstream PR's numbers plus 90, because fields 97-101 were already in use). Fields of removed settings (190-229 profiles, 241-252 shortcut presets and steps, 39 and 104-107 rumble style) are ignored but still answered. See PROTOCOL.md section 10. Backups no longer include those settings, and an older backup's copies are skipped on import. A backup carrying shortcut settings is rejected on firmware without the `0xAE` frame before any write.

## Host verification

```sh
python3 tests/hd_rumble/run.py
python3 tests/switch_pro_shortcuts/run.py
python3 tests/final_webusb/run.py
python3 tests/shortcut_modes/run.py
python3 tests/storage/run.py
python3 tests/lizard_map/run.py
python3 tests/button_map/run.py
python3 tests/button_profiles/run.py
npm install --prefix /tmp/openpuck-ui-tests jsdom@26
NODE_PATH=/tmp/openpuck-ui-tests/node_modules node tests/switch_pro_shortcuts/configurator.cjs
NODE_PATH=/tmp/openpuck-ui-tests/node_modules node tests/button_profiles/panel.cjs
make check
make build
```

The C++ helper tests require g++ and use AddressSanitizer/UndefinedBehaviorSanitizer. Configurator tests use jsdom. Host checks cannot validate actuator feel or console pairing; test those on physical hardware.
