# Xbox Series X|S and Elite Series 2 modes (GIP)

Modes 20 (Xbox Series X|S, `045E:0B12`) and 21 (Xbox Elite Wireless Controller Series 2, `045E:0B00`) present
the Steam Controller as a wired Xbox pad speaking MS-GIPUSB, the Gaming Input Protocol over USB. Modes 24 and 25
are single-HID variants of 20 and 21 that expose the GIP data interface alone (one interface instead of the
genuine pad's three). Source: `OpenPuck/mode_xbox_gip.cpp`, `gip_proto.h`, `gip_usb_desc.h`, `elite2_profile.h`.
Host tests: `tests/xbox_gip`, `tests/gip_session`, `tests/usb_desc`, `tests/odr_classes`.

**Hardware status:** mode 20 (Xbox Series X|S) is verified on real hardware; mode 21 (Elite Series 2) is partially
verified (works; not every Elite feature confirmed); mode 24 is verified on a PC (following its base mode 20), and
mode 25 is partially verified on a PC (like its base mode 21).

**Known limit:** Steam lists the Xbox Series X|S modes (20 and 24) as an "Xbox One" controller. Every GIP mode
sends a Hello device ID with the `7E ED 8x` prefix, which the Xbox Accessories app requires (without it, the app
reports the pad as needing an update / "firmware corrupt"). This is an accepted trade-off.

## One device, genuine descriptors

Every GIP mode is a single USB device that serves the genuine wired pad's configuration byte for byte:

- USB 2.00, class `FF/47/D0` on three interfaces with two alternate settings each: IF0 interrupt `0x02`/`0x82`
  (GIP), IF1 isochronous audio (228/64 B), IF2 bulk `0x04`/`0x84`. The one deviation: the IF1 isochronous
  endpoint is EP8, the only isochronous endpoint the nRF52840 has.
- iProduct "Controller", a 28-hex-digit serial, the MS OS 1.0 Extended Compat ID `XGIP10`, and no BOS / MS OS 2.0
  descriptor (a genuine pad has none).
- No wake mouse, no WebUSB, no CDC. The configurator cannot reach the puck in these modes; use the mode shortcut
  (modifier + A) to return to Steam mode first.

Why no composite: an earlier build (`1209:4F58`, GIP plus WebUSB, `XGIP10` in an MS OS 2.0 function subset) let
Windows' `usbccgp` split the GIP interface into a child device. Steam's `steamxbox` filter and Windows'
`dc1-controller` / `xboxgip` stack on that child bugchecked Windows (0x7E). Rule: never put `XGIP10` on a
`usbccgp` function. The GIP + WebUSB composite is no longer built; commit `a1e02a8` in `main`'s
history has it for reference.

Two guards back this up. `usb_desc_check.h` validates the configuration descriptor before the USB stack
attaches (`usbDescGuardBeforeAttach`); a GIP mode that fails falls back to Steam mode. The boot guard
(`usb_safety.cpp`, the `bootGuard` byte at the end of `cfg.bin`) counts GIP boots the host never confirmed
(and fault resets in other modes) and boots Steam mode after too many in a row.

## Handshake

The Series X|S personality reproduces the genuine pad's start-up exchange as captured from a real controller:
Hello (firmware 5.9.2709, hardware 08 04), the genuine 236-byte metadata, chunk ACKs on the first and last chunk
only, the device sequence number on the `0x04` reply, status `83 00` then `83 01`, a 44-byte `0x20` input
report, and the `0x1E` serial exchange. The Elite Series 2 personality announces firmware 5.23.6.0 and sends
the genuine 468-byte metadata of that firmware byte for byte (offset `0xD4744` of the official update image,
SHA-256 `14430bf9…dfab66d`, checked by `tests/xbox_gip`): two classes (`Windows.Xbox.Input.Gamepad`,
`Microsoft.Xbox.Input.ProgrammableGamepad`), twelve interface GUIDs, six client messages (`0x20` 47, `0x0C`
17, `0x09` 60, `0x4D` 64, `0x1E` 64, `0x0E` 9). Its 47-byte `0x20` input report carries paddles and the
active profile, and it answers the `0x0D` clock probe. Host messages split into fragments (any command) are
put back together and handled once, whole.

The protocol state belongs to the loop. A USB bus reset arrives on the USB task, so it only marks the session as over;
the loop starts the protocol again at its next pass and drops whatever it had taken or built for the old session. When
the controller goes away while something is held, the host gets a neutral report (and a Guide release, and a neutral
`0x0C` on the Elite 2). What is still held after a reset or a new Start is reported again, after the neutral first
report. `tests/gip_session` runs `mode_xbox_gip.cpp` through these cases in all four modes.

## Security (0x06) and the USB opt-out

Windows runs a full `0x06` cryptographic authentication with genuine pads, which a third-party device cannot
complete. MS-GIPUSB (2024-09-16), section 5.1 and its note 1, says Windows 10 21H2 and Windows 11 no longer
require a USB device to authenticate: a device opts out by listing
`{7A34CE77-7DE2-45C6-8CA4-0042C08BD94A}` in its metadata's supported interfaces, and the host then treats
authentication as successful. The genuine Elite Series 2 metadata already lists it; the Series X|S
metadata gets it appended.

The device side of `0x06` is still framed correctly for hosts that start it anyway: it acknowledges the Hello,
declines at the first request (error `0x01`, which stops Linux's `xone` driver cleanly), ACKs chunks with
received/remaining counts, and has a relay hook (`authRelay`) for a future pass-through.

## Elite Series 2 profiles

Mode 21 implements the Xbox Accessories app's profile protocol (command `0x4D`, sub-commands 01/02/03/04/05/07):
the app writes pages `0x20..0x2B` (three profiles, mapping and curves) and the puck stores them in `/elite2.bin`.
Only page format `0x11` (mapping 56 B, curves 43 B) is taken. Writes are staged: reads see them, the running
profile and flash change at the commit (`0x4D 03` after the writes), and a restart drops an unfinished save.
With a profile running, its unshifted pages answer status `0x80` and `03` answers `80 <page>`, as captured.

As on the genuine controller, the puck applies the active profile itself: button and paddle codes, a shift
input (code `01`) switching to slot B, LT/RT mapped to a button, the trigger and stick range pairs and the
curve points through the app's own codecs, stick inversion, and the rumble scale per motor. Not applied
(kept byte for byte): keyboard keys (the puck has no keyboard to send them on, so a keyboard-mapped input
sends nothing), the curve modes in curves byte 27 bits 2..7, the paired-nibble data in mapping bytes 19..27
and curves bytes 28..30, and the stored LED colour (the `0x0E` preview is tracked apart from it). What each
of these is inferred from, and what still needs a capture of a genuine 5.23.6.0 controller, is listed in
`OpenPuck/elite2_profile.h`. The Steam Controller has no profile button, so **Quick Access +
Start** steps the profile 0 → 1 → 2 → 3 → 0, pulses the profile number and saves it (Quick Access + Select
stays the Share chord). Standard Series X|S remaps happen on the host;
no traffic reaches the pad for them.

## 3.5 mm audio

A genuine pad carries headset audio as GIP audio on IF1's isochronous alternate setting, not as a USB Audio
Class function; the headset is a separate GIP client. OpenPuck serves the descriptors but does not route audio.
