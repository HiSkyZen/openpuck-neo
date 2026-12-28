// ns2_bonds.h -- the saved Switch 2 pairings of the Bluetooth modes. Each mode is another controller to the console
// (another product ID and Bluetooth address), so each keeps its own: the console's address, the link key(s), and the
// epoch the puck's own address is derived from. The files go through storage.h, so the settings journal takes them
// while a link is up and keeps a copy that survives a lost or damaged file.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "src/libjoycon2/jc2_types.h"

enum : uint8_t {
	NS2_BOND_JOYCON = 0, // mode 14, the Joy-Con 2 pair
	NS2_BOND_PRO2 = 1, // mode 17
	NS2_BOND_GC = 2, // mode 27
	NS2_BOND_KINDS = 3
};

// The pairing a mode uses, NS2_BOND_KINDS = none (not a Bluetooth mode).
uint8_t ns2BondKindForMode(uint8_t mode);
// Reads a saved pairing, from the kept copy if the file is gone or damaged (which is then written back). False = none.
bool ns2BondLoad(uint8_t kind, jc2_bond_t *out);
bool ns2BondSave(uint8_t kind, const jc2_bond_t *bond);
// Read the files again on the next load (tests: a reboot).
void ns2BondForgetCache();
// The record can be used at all: magic and flags.
bool ns2BondValid(const jc2_bond_t *bond);
// A console is saved: its address and at least one link key.
bool ns2BondPaired(const jc2_bond_t *bond);
// The puck's Bluetooth base address for this kind, from the chip's own.
void ns2BondBaseMac(uint8_t kind, uint8_t mac[6]);
