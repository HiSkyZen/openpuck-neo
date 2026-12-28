// ns2_ble.h -- the glue between libjoycon2's Pro Controller 2 / NSO GameCube
// profile (src/libjoycon2/jc2_profile.h, jc2_ext_cbs_t) and ns2_proto: modes
// 17 and 27. Pure, so tests/ns2_ble drives it through the libjoycon2
// loopback link layer exactly as the firmware does (mode_joycon2_ble.cpp).
#pragma once
#include "ns2_proto.h"
#include "src/libjoycon2/jc2_types.h"

struct Ns2BleState {
	Ns2Dev dev;
	uint32_t count05;
	uint8_t count09;
	uint16_t motionIdx;
	uint32_t motionUs;
};

// One command written to 0x0014 / 0x0016: ns2HandleCmd with the Bluetooth
// header, then the bond libjoycon2 encrypts with (host address, this side's
// LTK) and the effects it acts on (bond saved after 15/03 or 18/07, player
// LEDs, reports on).
uint16_t ns2BleCommand(Ns2BleState *s, uint8_t side, const uint8_t *cmd,
		       uint16_t len, uint8_t *resp, jc2_ext_effects_t *eff,
		       jc2_bond_t *bond);

// A notification / read of 0x000A (common 0x05, padded to the Joy-Con 2's
// 64 bytes) or 0x000E (native 0x09 / 0x0A, 63 bytes; motion block = 12-bit
// index and 1.25 ms ticks since the last sample, type 0x0C, then
// in->motion0c[JC2_SIDE_RIGHT] when in->motion_live). Returns the length.
uint16_t ns2BleInput(Ns2BleState *s, uint16_t handle, const jc2_input_t *in,
		     uint8_t *out, uint16_t maxLen, uint32_t nowUs);

// The controller's own address and the console's address and link key, from the bond: at start, and whenever pairing
// anew changes them. The console stores the address 15/01 answers, so it must be the advertised one.
void ns2BleSetIdentity(Ns2BleState *s, const uint8_t mac[6],
		       const jc2_bond_t *bond, uint8_t side);

// Bluetooth rumble writes carry 0x00 where USB has the report ID: decode
// them with ns2_proto's USB decoders. GameCube: 1 run, 0 stop, -1 not rumble.
int ns2BleGcRumble(const uint8_t *data, uint16_t len);
bool ns2BlePro2Rumble(const uint8_t *data, uint16_t len, uint8_t left[16],
		      uint8_t right[16]);
