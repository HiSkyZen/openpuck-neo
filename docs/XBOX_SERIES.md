# Xbox Series X|S mode (mode 14)

Presents the Steam Controller as a wired Xbox Series X|S controller (`045E:0B12`) speaking MS-GIPUSB, the
Gaming Input Protocol over USB. **PC only**: an Xbox console authenticates the controller's security chip, which
the puck does not have.

**Status: experimental.** The host tests and the firmware build pass, but this build has not been tested on
hardware yet. See the checklist below.

What it adds over the Xbox 360 mode: a Share button (map a back paddle or QAM to "Share (Series X|S)" on the
panel's Mapping page) and impulse triggers, which play on the grip of their side because the Steam Controller has
no trigger motors. One controller at a time; the first bonded one that is on is used.

## Getting in and out

Select **Xbox Series X|S** on the panel's Modes page, or assign it to a back-4 chord. The mode has no WebUSB, so
the panel disconnects. Hold all four back buttons and press **A** to return to Steam mode; this works while the
PC sleeps or has refused the device, too.

## USB: one device, the genuine descriptors

The mode serves the genuine wired controller's descriptors byte for byte (`gip_usb_desc.h`): USB 2.00, class
`FF/47/D0`, three interfaces (GIP data, headset audio, bulk), the MS OS 1.0 compatible ID `XGIP10` and no BOS. The
one difference is the audio endpoint number, because the nRF52840 has isochronous only on EP8. Audio is not
routed: the endpoints are there because the genuine controller has them.

> **Do not add an interface to this mode.** With WebUSB or the wake mouse next to it the device becomes a
> composite one. Windows' `usbccgp` then splits the GIP interface off, and `dc1-controller` starting on that child
> device **blue-screens Windows** (0x7E in `Wdf01000`) every time the puck enumerates.

A puck may have USB as its only way in, so three things guard against that state:

- **Attach guard** (`xboxSeriesCheckBeforeAttach`): right before attaching, the live descriptors are compared with
  the expected bytes. On any difference the puck saves Steam mode and reboots without the host having seen it.
- **Boot guard** (`gip_guard.h`): with "Persist last mode" on, each boot into this mode counts until the host's
  driver has started the controller and kept it up for 5 s. The third unconfirmed boot in a row runs Steam mode.
- **Enumeration guard**: a PC that crashes and reboots enumerates the puck again without resetting it. After five
  enumerations without a running driver the puck goes back to Steam mode by itself.

With "Persist last mode" off, a replug lands in Steam mode anyway.

## Protocol

`gip_proto.h` holds the protocol without any Arduino dependency:

- Hello (firmware 5.9.2709) every 500 ms, chunked metadata, status, input `0x20` (44 bytes), Guide `0x07`, clock
  probe `0x0D`, extended commands `0x1E`, four-motor rumble `0x09` with duration, delay and repeat.
- The device ID and the serial are hashes of the board's own hardware ID. The device ID keeps the `7E ED 8x`
  prefix of genuine controllers; without it the Xbox Accessories app reports "update required". The cost is that
  Steam may list the controller as an Xbox One one.
- **Security (`0x06`)**: MS-GIPUSB 5.1 lets a USB controller opt out of authentication on PCs (Windows 10 21H2 and
  later) by listing `{7A34CE77-7DE2-45C6-8CA4-0042C08BD94A}` in its metadata. The puck does, and declines the
  exchange cleanly if a host starts it anyway.

## Validation

```sh
python3 tools/test-gip.py
```

needs Python 3 and a C++17 compiler (`CXX`). It replays a genuine controller's start-up exchange, and checks the
descriptors, both guards, security, rumble, power states and malformed input. It does not run the USB class driver
in `mode_xbox_series.cpp`.

Hardware checklist. For the first run keep "Persist last mode" **off** and save your work on the PC:

1. Switch to the mode on Windows 11: no blue screen, and Device Manager shows one "Xbox Gaming Device" / "Xbox
   Controller" without a warning sign.
2. Every button, both triggers and both sticks in the Xbox Accessories app or a gamepad tester; Guide; a paddle
   mapped to Share.
3. Rumble in a game, including one longer than three seconds, and that it stops when the game does.
4. Back-4 + A returns to Steam mode, also while the PC sleeps.
5. Sleep and wake, a PC reboot with the puck plugged in, and a replug with "Persist last mode" on.
6. Steam open and closed; Linux (`xpad`).
