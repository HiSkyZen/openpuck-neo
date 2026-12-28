// ns2_panel.h -- the panel's Switch 2 BLE tab: ops 0x4E / 0x4F, frames 0xC0 / 0xC1 (docs/PROTOCOL.md 10.6). In every
// mode with WebUSB; what needs a running Bluetooth mode is ignored elsewhere and reads back unchanged.
#pragma once
#include <stdint.h>

enum Ns2PanelAction : uint8_t {
	NS2P_READ = 0,
	NS2P_PAIR, // pair anew; the saved pairing stays until a console has paired
	NS2P_CANCEL, // back to it
	NS2P_DELETE, // the saved pairing of kind
	NS2P_GRIP, // press L + R (SL + SR) for Change Grip/Order
	NS2P_WAKE,
	NS2P_EXPORT, // answered with 0xC1
};

#define NS2P_STATUS_LEN 28 // [0xC0][26]...
#define NS2P_EXPORT_LEN 58 // [0xC1][56]...
#define NS2P_IMPORT_LEN 55 // [kind][base address 6][pairing 48]

// Loop task. Run one action for pairing kind (ns2_bonds.h) and write the answer frame; returns its length.
uint8_t ns2PanelOp(uint8_t action, uint8_t kind, uint8_t out[NS2P_EXPORT_LEN]);
// Loop task. A pairing out of a backup of this same puck: the console knows the controller by an address made from
// the chip's own, so another puck's is refused. Takes effect with the next reboot. Answers with the status frame.
uint8_t ns2PanelImport(const uint8_t in[NS2P_IMPORT_LEN],
		       uint8_t out[NS2P_EXPORT_LEN]);
