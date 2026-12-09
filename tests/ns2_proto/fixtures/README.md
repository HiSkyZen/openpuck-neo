# NS2 USB fixtures

Extracted from the USB low-level capture `rumble.pcapng` published with
ndeadly/switch2_controller_research (commit a3306b473acff0d6844fb1e288883a3940df0baf,
`captures/`), reassembled into transfers with tshark. Device 7 is a Pro
Controller 2 (057E:2069), device 8 an NSO GameCube controller (057E:2073).
The repository carries no licence, so only protocol facts (byte sequences
the hardware sent and received) are kept here, not the capture itself.

- `usb_bulk_<pad>.tsv`: bulk EP 0x02 / 0x82 command (O) and reply (I)
  transfers, de-duplicated, in capture order.
- `usb_out_<pad>.txt`: distinct interrupt OUT (rumble) reports.
- `usb_in_<pad>.txt`: sampled interrupt IN reports (every 997th).
