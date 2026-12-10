# NS2 GATT Probe

Firmware for a **spare** nRF52840 board (not the puck) that connects to a genuine Switch 2 controller as a BLE
central and reads what Windows cannot: the GATT cache key at handle `0x0007`
(UUID `00c5af5d-1964-4e30-8f51-1956f96bd283`, the value the console reads with ATT Read By Type; a plain Read from
Windows gets *Read Not Permitted*). It also tries the standard Database Hash `0x2B2A`, a plain Read of `0x0007`,
and dumps the whole attribute table with every readable value.

With **Probe + Nintendo pairing** it then runs the `0x15` key exchange (LTK = A1 XOR B1, see
`OpenPuck/src/libjoycon2/jc2_proto.c`), encrypts the link with that LTK and repeats the reads. The controller may
then treat this board as its host: sync it with the Switch 2 again afterwards.

## Flash
1. Get the board into the UF2 bootloader without touching its pins:
   - it runs OpenPuck (upstream or this fork): open the panel or `gatt_probe.html`, connect, and use
     **UF2 DFU** / **Reboot to UF2 bootloader** (WebUSB op `0x0C`);
   - it runs this probe: the same button, or a 1200-baud open/close of its serial port.
2. Copy `ns2_gatt_probe.uf2` onto the drive that appears.

Build it yourself from the repo root (Git Bash):
```
arduino-cli compile -b adafruit:nrf52:feather52840 \
  --build-property "build.extra_flags=-DNRF52840_XXAA {build.flags.usb}" \
  --output-dir build/ns2_gatt_probe tools/ns2_gatt_probe
tools/gen_uf2.sh build/ns2_gatt_probe/ns2_gatt_probe.ino.hex build/ns2_gatt_probe/ns2_gatt_probe.uf2
```

## Use
Open `gatt_probe.html` (https://hiskyzen.github.io/openpuck-neo/gatt_probe.html, or locally:
`python -m http.server` in this folder, then http://localhost:8000/gatt_probe.html) in Chrome or Edge, click
**Connect**, pick *OpenPuck NS2 GATT Probe*, click the probe button for your controller (GameCube, Pro Controller 2, Joy-Con 2 L or R) and press the
controller's sync button. Use **Download log** for the full attribute table (`ATTR` lines).
`RESULT ... value=` lines carry the answers. The same text log is on the USB serial port (115200), with the
one-letter commands listed at the top of `ns2_gatt_probe.ino`.
