// impulse_tone.h -- the Xbox impulse triggers played on the trackpads: the Steam Controller has no trigger
// motors, and the grips carry the main motors. Each trigger motor is an OUTPUT 0x83 tone on the trackpad of its
// side. The settings are per profile of the Xbox Series X kind (impulse_tone_fw.h). Pure C++: the settings, their
// validation and file format, and the frames; tests/impulse_tone runs it.
//
// The game sends only a strength per motor, so the puck picks the pitch. The strength runs through up to
// IMT_RANGES pitch ranges in order: range i covers the strengths from its start up to the next range's, and the
// pitch rises from its low to its high end over them. A gap between two ranges is a pitch the pads never play, so
// it keeps them off the frequencies they ring at (135, 185 and 190 Hz).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define IMT_RANGES 4u
// What the settings accept. 0x83 takes more, but outside this the trackpads are not felt or have not been tried.
#define IMT_HZ_MIN 40u
#define IMT_HZ_MAX 250u
#define IMT_LEVEL_MIN (-9)
#define IMT_LEVEL_MAX 12
#define IMT_LFO_MAX 60u

// how the motor strength becomes a level: 6 dB less per halving, or 3 dB, which lifts weak signals
enum { IMT_CURVE_LINEAR, IMT_CURVE_BOOST, IMT_CURVE_COUNT };

struct ImpToneRange {
	uint8_t lo, hi; // Hz, lo <= hi
};

// One profile's settings, byte for byte what the file and ops 0x4C / 0x4D carry
struct ImpToneCfg {
	int8_t level; // dB at full strength
	uint8_t curve; // IMT_CURVE_*
	uint8_t lfoLo, lfoHi; // Hz at zero and at full strength
	uint8_t lfoDepth;
	uint8_t ranges; // 1..IMT_RANGES in use, the rest are 0
	ImpToneRange range[IMT_RANGES];
	// split[i]: the strength (1..99 %) range i + 1 starts at, rising
	uint8_t split[IMT_RANGES - 1];
};
#define IMT_LEN 17u
static_assert(sizeof(ImpToneCfg) == IMT_LEN, "ImpToneCfg is all bytes");

void impToneDefaults(ImpToneCfg *c);
// False when any value is out of range or the ranges' starts do not rise. Unused ranges must be 0.
bool impToneValid(const ImpToneCfg &c);
// The level that keeps a turned-down impulse strength (profset.h PSF_IMP_GAIN, 25 % steps), which used to scale the
// trackpads too and now scales the grips only: the same dB below the default level. One turned up gets the default,
// which is louder than the old 300 %.
int8_t impToneLevelFromGain(uint8_t gain);

// /imptone.bin: [magic][version][profiles][IMT_LEN], the records, then a u16 LE sum of every byte before it.
#define IMT_MAGIC 0x54
#define IMT_VERSION 1
#define IMT_PROFILES 3u
#define IMT_FILE_BYTES (4u + IMT_PROFILES * IMT_LEN + 2u)
void impToneSerialize(const ImpToneCfg *recs, uint8_t out[IMT_FILE_BYTES]);
// False, recs untouched, for a bad header, length or sum; an invalid record loads as the defaults.
bool impToneLoad(ImpToneCfg *recs, const uint8_t *buf, size_t len);

// OUTPUT 0x83 [side][gain dB][Hz u16][ms u16][LFO Hz u16][LFO depth]; side 0 is the left trackpad, 1 the right one
#define IMT_FRAME_LEN 9u
struct ImpTone {
	bool on;
	uint8_t range; // the range the last frame played in
	int8_t gain;
	unsigned long sentMs;
};
// Level for a motor at amp (1..100) and the rumble strength in percent (200 = the default)
int8_t impToneGain(const ImpToneCfg &c, uint8_t amp, uint16_t scalePct);
// Pitch for a motor at amp (1..100); moves t->range
uint8_t impToneHz(const ImpToneCfg &c, ImpTone *t, uint8_t amp);
// Keeps the tone of one side (0 left, 1 right) in step with its motor. True when p holds a frame to send. amp 0
// cuts a playing tone, once.
bool impToneTick(const ImpToneCfg &c, ImpTone *t, uint8_t side, uint8_t amp,
		 uint16_t scalePct, unsigned long nowMs,
		 uint8_t p[IMT_FRAME_LEN]);
