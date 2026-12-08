# Wake Keyboard (mode 16)

Mode 16 presents a bare USB boot-protocol keyboard and types a BIOS/embedded
controller power-on hotkey when a paired controller connects. The default is
**Alt+P**, used by Lenovo ThinkCentre Smart Power On. It then reboots into the
normal receiver mode. This is different from USB remote wakeup from sleep:
it requires host firmware that accepts a keyboard hotkey while powered off.

This is a port of Saffsanity's
[upstream PR #235](https://github.com/safijari/openpuck/pull/235), where it was
mode 10. OpenPuck-Neo uses **16** because 10 is Original Xbox; mode numbers are
not reused. **The port has not yet been verified on hardware in OpenPuck-Neo.**
Upstream's ThinkCentre M90q Gen 6 results describe upstream testing.

## Requirements

- Host firmware with a USB keyboard power-on hotkey enabled. On the tested
  upstream ThinkCentre: **Setup > Power > Smart Power On > Enabled**.
- An always-powered USB port serviced by that feature while the PC is off.
- A paired controller. Any bonded controller connecting can trigger the key.

Test the chosen port and hotkey with a real keyboard first. If the PC will
not start from that keyboard, mode 16 cannot supply the missing BIOS support.

## Configure and arm

While in a mode exposing WebUSB, open the configurator's **Advanced > Wake
keyboard (mode 16)** card. Set the modifier checkboxes and HID key. They are
WebUSB op `0x02` fields **185** and **186**, persist in `cfg.bin`, and are
read back as bytes 16/17 of the 18-byte `0xBC` advanced-settings payload.
The default modifier is left Alt (`0x04`); the default key is P (`0x13`).

Select **Wake Keyboard** on the Mode page, assign mode 16 to a configurable
shortcut, or use the CDC console command `x16` when a console is available.
The receiver reboots as a keyboard with **no wake mouse, WebUSB or CDC**.
The panel disconnects until the receiver returns to a normal mode.

1. Enter mode 16 before shutting the PC down.
2. Turn all paired controllers off, then shut the PC down. The mode needs
   **5 seconds of observed RF-link silence** before it arms. Radio startup
   adds time after a mode switch; wait about 10 seconds before trying it.
3. Turn a paired controller on. The first connect after arming starts the
   hotkey sequence, then the receiver reboots back to its normal mode.

Entering mode 16 is one-shot even with **persist last mode** enabled. A wake
trip does not overwrite the persisted mode. The default `WAKE_RETURN_MODE`
(`0xFF`) follows the normal boot policy: the persisted mode if persistence is
enabled, Steam otherwise.

## Leaving and troubleshooting

The back4 + A chord returns to Steam; the configured shortcut modifier
applies. Chords can enter or leave mode 16 even while USB is suspended.
Escape before arming with the already-connected controller: after arming, a
fresh connect starts the hotkey immediately. On a running PC that can type
the hotkey into the active session before returning to normal mode.

The LED stays dark in steady wake-mode states and pulses for each hotkey
press (default: four presses). No pulse can mean the receiver was not armed,
another controller was still linked, or the host never configured the USB
keyboard. Pulses with no power-on suggest the wrong port/hotkey or incompatible
host key timing. Upstream defaults send the modifier first, hold the chord,
and restate it while held; timing constants live in `mode_wake.h`.

## Optional automatic re-arming

`WAKE_AUTO_REARM` is a compile-time option, **off by default**:

```bash
make build EXTRA_FLAGS="-DWAKE_AUTO_REARM=1"
```

It watches USB shutdown/suspend state in normal modes and can reboot into
mode 16 after shutdown, or on a later controller-connect gesture. A dead bus
has a longer re-arm timer. The implementation distinguishes sleep from
shutdown using USB remote-wakeup arming and includes a post-wake handoff
grace so POST is not treated as another shutdown.

That distinction depends on the host: disabling device wakeup, using a mode
without remote wakeup, or restarting the receiver while the host is asleep
can make sleep resemble shutdown. The resumed host may then see a keyboard;
return with the escape chord. Do not assume upstream's automatic re-arm
hardware results also validate the Neo port. See `mode_wake.h` and
`mode_wake.cpp` for the timing and host-specific constraints.
