// jc2_rumble.h -- HD Rumble 2 frames the Switch 2 writes to a Joy-Con 2 (mode 14).
//
// A write carries one 16-byte LRA block per actuator, after a 1-byte flag:
// byte 0 = 0x50 | seq while playing, 0x10 | seq for silence, then three 5-byte
// little-endian frames of four 10-bit fields: low-band frequency, low-band
// amplitude, high-band frequency, high-band amplitude. Frequency code
// c -> 10 * 2^((c - 1) / 96) Hz. Layout from aomona/libjoy2 (joy2-protocol
// rumble encoder, verified on Joy-Con 2 hardware) and novakpetya/linux-switch2.
#pragma once
#include <stdint.h>

struct Jc2RumbleBands {
	// 0..65535, the scale hapticSwitchPitch takes
	uint16_t lowAmp;
	uint16_t highAmp;
	// Hz; 0 when that band is silent
	uint16_t lowHz;
	uint16_t highHz;
};

// Amplitude code that maps to full strength. libjoy2 caps its encoder at
// 450 to protect the actuators; what the console sends at full strength is
// not measured yet, so codes from 512 up play at full strength.
#define JC2_RUMBLE_AMP_FULL 512u
// Fade-out tails dither a few codes above zero; treat them as silence so the
// RF relay is not kept busy after a pulse ends.
#define JC2_RUMBLE_AMP_GATE 9u

// Returns false when no LRA block is found (the write is not a rumble frame).
// A silent block decodes to all zeros and returns true.
bool jc2RumbleDecode(const uint8_t *data, uint16_t len, Jc2RumbleBands *out);

uint16_t jc2RumbleCodeToHz(uint16_t code);
