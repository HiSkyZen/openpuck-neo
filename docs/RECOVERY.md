# Recovery paths

A puck inside a sealed case has USB as its only access, with no reachable reset pins. OpenPuck-Neo provides five recovery paths so a misconfiguration, a mode without WebUSB, or a bad descriptor cannot lock you out.

## 1. Mode shortcut (controller chord)

Hold the shortcut modifier (all four back buttons by default, or Quick Access if configured) and press **A**. This switches to Steam mode from every mode, including panel-less modes (7, 8, 9, 13, 15, 16, 20, 21, 23, 24, 25), as long as mode shortcuts are enabled (default on).

## 2. Replug

With **Remember last mode** turned off (the default), every power-on starts in Steam mode. Unplugging and replugging the puck returns it to Steam mode and restores WebUSB access.

## 3. Mode lockout guard

The firmware never allows **Remember last mode** to stay enabled while mode shortcuts are off and the saved mode has no WebUSB. That combination would otherwise leave a sealed puck unreachable after a replug.

The guard turns **Remember last mode** off automatically in three situations:

- At a mode switch into a mode without WebUSB.
- At any settings write (from the configurator, a settings restore, an older panel, or the serial console).
- At boot, if a stored configuration would have locked the puck out (it boots into Steam mode instead).

The single source of truth is `modeHasWebUsb()` and `persistLocksOut()` in `OpenPuck/config.h`. The firmware stores the reason in `cfg.bin` (`persistGuard`) and reports it in status blob byte `p[254]` (JS payload `p[252]`): bit 7 indicates the guard is present, and bits 0..1 hold the reason (`1` = mode switch, `2` = boot, `3` = settings write). The configurator reads this back and explains why the toggle was turned off under **Remember last mode**.

## 4. Boot and descriptor guards

Implemented in `OpenPuck/usb_safety.h`:

- **Descriptor guard:** before every `USBDevice.attach()`, the firmware validates the USB descriptors (`usbDescGuardBeforeAttach()`). If a GIP mode fails validation (or any mode hits the `XGIP10`-on-composite error), the puck saves Steam mode and reboots before attaching to the host.
- **Boot guard:** tracked via the `bootGuard` counter in `cfg.bin`.
  - In GIP modes, every boot counts until the host's GIP driver sends Start and stays up for 5 seconds (`BG_HEALTHY_MS`), or the WebUSB panel connects.
  - In other modes, only boots following a watchdog, lockup, or HardFault reset count; any clean boot clears the counter.
  - After **3 unhealthy boots in a row** (`BG_MAX_BOOTS`), the puck falls back to Steam mode and saves it.
  - In a GIP session, **5 bus enumerations without host Start** (`BG_MAX_MOUNTS`) also save Steam mode and reboot.

## 5. Bootloader and factory reset

- **In-panel update and UF2 DFU:** from Steam mode, the configurator can update firmware over WebUSB or reboot the puck into the Adafruit UF2 bootloader with the **UF2 DFU** button. Panel firmware updates work only in Steam mode.
- **Update failure safety:** nothing is armed until the staged image passes CRC32 verification in flash, so an interrupted transfer leaves the running firmware untouched. During apply, the vector page is erased first and rewritten last; a power cut mid-apply leaves the board in its UF2 bootloader for drag-and-drop recovery.
- **Factory reset:** flashing `OpenPuck-<version>-factory-reset.uf2` wipes settings and pairings once on first boot (`cfg.bin` and `bonds.bin`), then runs normally; it does not wipe the RF channel journal. **Factory erase** on the configurator's Device page likewise keeps the firmware and the RF channel journal. As a last resort, **Wipe board** erases the whole flash, firmware included, leaving a blank UF2 drive.
- **Unsealed boards:** double-tap the RST button (or short RST to GND twice quickly) to enter the UF2 bootloader directly.
