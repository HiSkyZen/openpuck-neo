"""Per-profile settings (profset.h / profset.cpp): the host-testable half of profset_fw.

Compiles the REAL profset.cpp (and pressure.cpp, whose field check it uses) against the real config.h and
pins:

  - the factory record of every kind passes its own validation;
  - which fields mean something for which kind (pressure on Xbox / DS4, the gyro mouse on Lizard, the
    digital trigger on Switch / Joy-Con 2, no grip gate on Lizard) and that the others are refused;
  - the range checks, the trigger pair kept ordered;
  - /profset.bin round-trips; a bad magic, version, length or sum is refused without touching the records;
  - a file with fewer fields per record (an older layout) loads with the rest at the defaults, and one with
    more (a newer layout) loads the fields this build knows;
  - out-of-range values in a file load as the defaults;
  - the 0xBE frame body;
  - the feedback block (PSF_PAD_HAP on): which kinds have each field, the ranges, the per-type factory values,
    and that an older file reports its field count, so the firmware can fill the block from the settings in force.

  python3 tests/profset/run.py
"""

from pathlib import Path
import subprocess, tempfile

r = Path(__file__).resolve().parents[2]

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "config.h"
#include "pressure.h"
#include "profset.h"

static ProfSetRec recs[PS_KINDS][PS_PROFILES];

static void fill()
{
	for (uint8_t k = 0; k < PS_KINDS; k++)
		for (uint8_t p = 0; p < PS_PROFILES; p++)
			profsetDefaults(k, &recs[k][p]);
}

int main()
{
	// defaults are valid wherever they apply
	for (uint8_t k = 0; k < PS_KINDS; k++) {
		ProfSetRec d;
		profsetDefaults(k, &d);
		for (uint8_t i = 0; i < PSF_COUNT; i++)
			if (profsetFieldApplies(k, i))
				assert(profsetFieldValid(k, i, d.v[i], d));
		ProfSetRec s = d;
		profsetSanitize(k, &s);
		assert(!memcmp(&s, &d, sizeof d));
	}

	// applicability
	assert(profsetFieldApplies(ET_XBOX, PSF_PRESS_ON));
	assert(profsetFieldApplies(ET_DS4, PSF_PRESS_TGT));
	assert(!profsetFieldApplies(ET_SWITCH, PSF_PRESS_ON));
	assert(!profsetFieldApplies(ET_DS5, PSF_PRESS_SRC));
	assert(!profsetFieldApplies(PS_JC2, PSF_PRESS_ON));
	assert(profsetFieldApplies(PS_LIZARD, PSF_LZ_DOTS));
	assert(!profsetFieldApplies(ET_XBOX, PSF_LZ_DOTS));
	assert(profsetFieldApplies(ET_SWITCH, PSF_DT_PCT));
	assert(profsetFieldApplies(PS_JC2, PSF_DT_CLICK));
	// the Xbox and PlayStation kinds' digital triggers carry the press point and click too
	assert(profsetFieldApplies(ET_DS4, PSF_DT_CLICK) &&
	       profsetFieldApplies(PS_XBSX, PSF_DT_PCT));
	assert(!profsetFieldApplies(PS_LIZARD, PSF_DT_CLICK));
	// GameCube: the L / R end click pulses the trackpad (PSF_DT_CLICK, default on); its point is J2_GC_CLICK
	assert(profsetFieldApplies(PS_GC, PSF_DT_CLICK) && !profsetFieldApplies(PS_GC, PSF_DT_PCT));
	{
		ProfSetRec gc;
		profsetDefaults(PS_GC, &gc);
		assert(gc.v[PSF_DT_CLICK] == 1);
		assert(profsetFieldValid(PS_GC, PSF_DT_CLICK, 0, gc) && !profsetFieldValid(PS_GC, PSF_DT_CLICK, 2, gc));
	}
	assert(profsetFieldApplies(ET_XBOX, PSF_DT_ON) &&
	       profsetFieldApplies(ET_DS4, PSF_DT_ON) &&
	       profsetFieldApplies(ET_DS5, PSF_DT_ON) &&
	       profsetFieldApplies(PS_XBSX, PSF_DT_ON));
	assert(!profsetFieldApplies(ET_SWITCH, PSF_DT_ON) &&
	       !profsetFieldApplies(PS_JC2, PSF_DT_ON) &&
	       !profsetFieldApplies(PS_LIZARD, PSF_DT_ON));
	// impulse triggers: the GIP kind only
	assert(profsetFieldApplies(PS_XBSX, PSF_IMP_GAIN) &&
	       !profsetFieldApplies(ET_XBOX, PSF_IMP_GAIN) &&
	       !profsetFieldApplies(ET_DS5, PSF_IMP_GAIN));
	assert(!profsetFieldApplies(PS_LIZARD, PSF_GATE));
	assert(profsetFieldApplies(PS_JC2, PSF_GATE));
	for (uint8_t k = 0; k < PS_KINDS; k++)
		assert(profsetFieldApplies(k, PSF_TRIG_IN) &&
		       profsetFieldApplies(k, PSF_DZ_R) &&
		       profsetFieldApplies(k, PSF_DAMP_BTNS));
	assert(!profsetFieldApplies(PS_KINDS, PSF_TRIG_IN));
	assert(!profsetFieldApplies(ET_XBOX, PSF_COUNT));
	assert(profsetPressMode(ET_DS4) == PRESS_PS3);
	assert(profsetPressMode(ET_XBOX) == PRESS_XOG);
	assert(profsetPressMode(ET_DS5) == 0xFF);
	// the feedback block
	for (uint8_t k = 0; k < PS_KINDS; k++)
		assert(profsetFieldApplies(k, PSF_PAD_HAP) &&
		       profsetFieldApplies(k, PSF_HAP + HAP_CLICK) &&
		       profsetFieldApplies(k, PSF_HAP + HAP_TICKGAIN));
	assert(!profsetFieldApplies(PS_LIZARD, PSF_LED) && !profsetFieldApplies(PS_LIZARD, PSF_RUMBLE2) &&
	       !profsetFieldApplies(PS_LIZARD, PSF_HAP + HAP_DPAD));
	assert(profsetFieldApplies(PS_JC2, PSF_RUMBLE2) && profsetFieldApplies(PS_JC2, PSF_HAP + HAP_KNEE) &&
	       !profsetFieldApplies(PS_JC2, PSF_HAP + HAP_TRIG) && profsetFieldApplies(PS_JC2, PSF_HD_PAD2));
	assert(profsetFieldApplies(ET_DS5, PSF_HAP + HAP_TRIG) && !profsetFieldApplies(ET_SWITCH, PSF_HAP + HAP_TRIG));
	assert(!profsetFieldApplies(ET_XBOX, PSF_HAP + HAP_KNEE) && profsetFieldApplies(ET_SWITCH, PSF_HAP + HAP_LIFT));
	for (uint8_t id = PSF_AUD_HAP; id <= PSF_SPK_OUT; id++)
		for (uint8_t k = 0; k < PS_KINDS; k++)
			assert(profsetFieldApplies(k, id) == (k == ET_DS5));
	for (uint8_t k = 0; k < PS_KINDS; k++) {
		assert(profsetFieldApplies(k, PSF_SW_GYRO) == (k == ET_SWITCH));
		assert(profsetFieldApplies(k, PSF_HD_PAD2) == (k == ET_SWITCH || k == PS_JC2));
		assert(profsetFieldApplies(k, PSF_M_DIV) == (k == ET_XBOX || k == PS_LIZARD));
		assert(profsetFieldApplies(k, PSF_M_FRIC) == (k == ET_XBOX || k == PS_LIZARD));
		// the left-trackpad scroll wheel: the Xbox kind's trackpad mouse only (Lizard scrolls by binding)
		assert(profsetFieldApplies(k, PSF_X_SCROLL) == (k == ET_XBOX));
	}
	{
		ProfSetRec x;
		profsetDefaults(ET_XBOX, &x);
		assert(x.v[PSF_X_SCROLL] == 1 && PSF_X_SCROLL == 74 && PSF_COUNT == 75);
		assert(profsetFieldValid(ET_XBOX, PSF_X_SCROLL, 0, x) && profsetFieldValid(ET_XBOX, PSF_X_SCROLL, 1, x));
		assert(!profsetFieldValid(ET_XBOX, PSF_X_SCROLL, 2, x) && !profsetFieldValid(PS_LIZARD, PSF_X_SCROLL, 1, x));
	}
	{
		// factory values: each type's (config.cpp g_typeDefault and friends)
		ProfSetRec x, s, d5, j, l;
		profsetDefaults(ET_XBOX, &x);
		profsetDefaults(ET_SWITCH, &s);
		profsetDefaults(ET_DS5, &d5);
		profsetDefaults(PS_JC2, &j);
		profsetDefaults(PS_LIZARD, &l);
		assert(x.v[PSF_PAD_HAP] == PAD_HAPTICS_ON && s.v[PSF_PAD_HAP] == PAD_HAPTICS_OFF && j.v[PSF_PAD_HAP] == PAD_HAPTICS_OFF);
		assert(x.v[PSF_RUMBLE2] == 100 && s.v[PSF_RUMBLE2] == 50 && x.v[PSF_RUMBLE] == 1 && x.v[PSF_LED] == 0);
		assert(d5.v[PSF_HAP + HAP_LIFT] == HAPTIC_LIFT_DS5_DEFAULT && s.v[PSF_HAP + HAP_LIFT] == HAPTIC_LIFT_DEFAULT);
		assert(s.v[PSF_HAP + HAP_STYLE] == AUDIO_STYLE_WAVE && d5.v[PSF_SPK_OUT] == SPK_OUT_PADS && d5.v[PSF_AUD_HAP] == 1);
		assert(l.v[PSF_PAD_HAP] == PAD_HAPTICS_ON && l.v[PSF_HAP + HAP_CLICK] == PAD_CLICK_DEFAULT);
		assert(x.v[PSF_M_DIV] == 64 && x.v[PSF_M_FRIC] == 94 && s.v[PSF_HD_PAD2] == 50);
	}

	{
		// the GameCube octagonal gate: two 12-field blocks (Main, C) on the GameCube kind only,
		// on by default (gate, notches, notch and edge haptics; exit off), +-4/7 degrees, 90 %, 35 %, 18 ms
		for (uint8_t k = 0; k < PS_KINDS; k++)
			for (uint8_t i = PSF_GO_M; i < PSF_GO_C + GCO_FIELDS; i++)
				assert(profsetFieldApplies(k, i) == (k == PS_GC));
		ProfSetRec g;
		profsetDefaults(PS_GC, &g);
		const uint8_t want[GCO_FIELDS] = { 1, 1, 1, 1, 0, 4, 7, 90, 100, 100, 35, 18 };
		assert(!memcmp(&g.v[PSF_GO_M], want, GCO_FIELDS) && !memcmp(&g.v[PSF_GO_C], want, GCO_FIELDS));
		// toggles are 0/1, the entry angle stays under the release angle, ranges hold
		assert(profsetFieldValid(PS_GC, PSF_GO_M + GOF_GATE, 1, g) && !profsetFieldValid(PS_GC, PSF_GO_M + GOF_GATE, 2, g));
		assert(profsetFieldValid(PS_GC, PSF_GO_C + GOF_ENTER, 6, g) && !profsetFieldValid(PS_GC, PSF_GO_C + GOF_ENTER, 7, g));
		assert(!profsetFieldValid(PS_GC, PSF_GO_C + GOF_ENTER, 0, g));
		assert(profsetFieldValid(PS_GC, PSF_GO_M + GOF_EXIT, 22, g) && !profsetFieldValid(PS_GC, PSF_GO_M + GOF_EXIT, 23, g));
		assert(!profsetFieldValid(PS_GC, PSF_GO_M + GOF_EXIT, 4, g));
		assert(!profsetFieldValid(PS_GC, PSF_GO_M + GOF_RADIUS, 49, g) && profsetFieldValid(PS_GC, PSF_GO_M + GOF_RADIUS, 50, g));
		assert(!profsetFieldValid(PS_GC, PSF_GO_M + GOF_STR, 101, g) && !profsetFieldValid(PS_GC, PSF_GO_M + GOF_DUR, 61, g));
		// Main and C are stored apart
		g.v[PSF_GO_C + GOF_GATE] = 0;
		g.v[PSF_GO_C + GOF_STR] = 80;
		profsetSanitize(PS_GC, &g);
		assert(g.v[PSF_GO_M + GOF_GATE] == 1 && g.v[PSF_GO_C + GOF_GATE] == 0 && g.v[PSF_GO_C + GOF_STR] == 80);
		// a crossed angle pair from a file falls back to the defaults
		g.v[PSF_GO_M + GOF_ENTER] = 9;
		g.v[PSF_GO_M + GOF_EXIT] = 5;
		profsetSanitize(PS_GC, &g);
		assert(g.v[PSF_GO_M + GOF_ENTER] == 4 && g.v[PSF_GO_M + GOF_EXIT] == 7);
	}

	// ranges
	ProfSetRec r;
	profsetDefaults(ET_XBOX, &r);
	assert(profsetFieldValid(ET_XBOX, PSF_TRIG_IN, 99, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_TRIG_IN, 100, r));
	r.v[PSF_TRIG_IN] = 40;
	assert(!profsetFieldValid(ET_XBOX, PSF_TRIG_OUT, 40, r));
	assert(profsetFieldValid(ET_XBOX, PSF_TRIG_OUT, 41, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_TRIG_OUT, 101, r));
	assert(profsetFieldValid(ET_XBOX, PSF_GATE, GYRO_GATE_MAX, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_GATE, GYRO_GATE_MAX + 1, r));
	assert(profsetFieldValid(ET_XBOX, PSF_DAMP_BTNS, GYRO_DAMP_ALL, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_DAMP_BTNS, 0x80, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_DAMP_PCT, 101, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_DAMP_HOLD,
				  GYRO_DAMP_HOLD_MAX + 1, r));
	assert(profsetFieldValid(ET_XBOX, PSF_DZ_L, STICK_DZ_MAX, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_DZ_R, STICK_DZ_MAX + 1, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_DZO_L, STICK_DZ_OUTER_MAX + 1,
				  r));
	assert(profsetFieldValid(ET_SWITCH, PSF_DT_PCT, DTRIG_PCT_MIN, r));
	assert(!profsetFieldValid(ET_SWITCH, PSF_DT_PCT, DTRIG_PCT_MIN - 1, r));
	assert(!profsetFieldValid(ET_SWITCH, PSF_DT_CLICK, 2, r));
	assert(profsetFieldValid(ET_DS5, PSF_DT_ON, 1, r) &&
	       !profsetFieldValid(ET_DS5, PSF_DT_ON, 2, r));
	assert(profsetFieldValid(PS_XBSX, PSF_IMP_GAIN, 1, r) &&
	       profsetFieldValid(PS_XBSX, PSF_IMP_GAIN, IMP_GAIN_MAX, r) &&
	       !profsetFieldValid(PS_XBSX, PSF_IMP_GAIN, 0, r) &&
	       !profsetFieldValid(PS_XBSX, PSF_IMP_GAIN, IMP_GAIN_MAX + 1, r));
	{
		ProfSetRec d;
		profsetDefaults(PS_XBSX, &d);
		assert(d.v[PSF_IMP_GAIN] == IMP_GAIN_DEFAULT);
	}
	assert(profsetFieldValid(PS_LIZARD, PSF_LZ_FLAGS,
				 LZG_STYLE_PLAYER | LZG_INVERT_Y, r));
	assert(!profsetFieldValid(PS_LIZARD, PSF_LZ_FLAGS, 3, r));
	assert(!profsetFieldValid(PS_LIZARD, PSF_LZ_DOTS, 3, r));
	assert(!profsetFieldValid(PS_LIZARD, PSF_LZ_SENS, 0, r));
	assert(profsetFieldValid(ET_DS4, PSF_PRESS_TGT, PRESS_PS3_COUNT - 1,
				 r));
	assert(!profsetFieldValid(ET_DS4, PSF_PRESS_TGT, PRESS_PS3_COUNT, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_PRESS_TGT, PRESS_XOG_COUNT, r));
	assert(profsetFieldValid(ET_XBOX, PSF_PRESS_SRC, PRESS_SRC_PADS, r));
	assert(profsetFieldValid(ET_XBOX, PSF_PAD_HAP, PAD_HAPTICS_CLICK, r) && !profsetFieldValid(ET_XBOX, PSF_PAD_HAP, 3, r));
	assert(profsetFieldValid(ET_XBOX, PSF_LED, 100, r) && !profsetFieldValid(ET_XBOX, PSF_LED, 101, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_RUMBLE, 2, r));
	assert(profsetFieldValid(ET_XBOX, PSF_RUMBLE2, PS_RUMBLE2_MIN, r) && !profsetFieldValid(ET_XBOX, PSF_RUMBLE2, PS_RUMBLE2_MIN - 1, r));
	assert(profsetFieldValid(ET_XBOX, PSF_RUMBLE2, PS_RUMBLE2_MAX, r) && !profsetFieldValid(ET_XBOX, PSF_RUMBLE2, PS_RUMBLE2_MAX + 1, r));
	assert(profsetFieldValid(ET_XBOX, PSF_HAP + HAP_CLICK, PAD_CLICK_MAX, r) && !profsetFieldValid(ET_XBOX, PSF_HAP + HAP_CLICK, PAD_CLICK_MAX + 1, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_HAP + HAP_KNEE, 85, r)); // not an Xbox setting
	assert(profsetFieldValid(ET_SWITCH, PSF_HAP + HAP_KNEE, 50, r) && !profsetFieldValid(ET_SWITCH, PSF_HAP + HAP_KNEE, 49, r));
	assert(!profsetFieldValid(ET_DS5, PSF_HAP + HAP_TRIG, TRIG_HAPTICS_BOTH + 1, r));
	assert(profsetFieldValid(ET_DS5, PSF_SPK_OUT, SPK_OUT_BOTH, r) && !profsetFieldValid(ET_DS5, PSF_SPK_OUT, SPK_OUT_BOTH + 1, r));
	assert(!profsetFieldValid(ET_DS5, PSF_AUD_GAIN, 101, r) && !profsetFieldValid(ET_DS5, PSF_SPK2, 101, r));
	assert(profsetFieldValid(ET_SWITCH, PSF_HD_PAD2, 250, r) && !profsetFieldValid(ET_SWITCH, PSF_HD_PAD2, 251, r));
	assert(!profsetFieldValid(ET_SWITCH, PSF_SW_GYRO, 2, r));
	assert(!profsetFieldValid(ET_XBOX, PSF_M_DIV, 3, r) && profsetFieldValid(ET_XBOX, PSF_M_DIV, 255, r));
	assert(!profsetFieldValid(PS_LIZARD, PSF_M_FRIC, 100, r));
	assert(!profsetFieldValid(PS_LIZARD, PSF_HAP + HAP_TICK, PAD_TICK_MAX + 1, r));

	// round trip
	fill();
	recs[ET_SWITCH][2].v[PSF_DT_PCT] = 40;
	recs[ET_DS4][1].v[PSF_PRESS_ON] = 1;
	recs[PS_LIZARD][0].v[PSF_LZ_DOTS] = 120;
	recs[PS_JC2][2].v[PSF_TRIG_IN] = 12;
	uint8_t buf[PROFSET_FILE_BYTES + 64];
	const size_t n = profsetSerialize(recs, buf, sizeof buf);
	assert(n == PROFSET_FILE_BYTES);
	assert(profsetSerialize(recs, buf, PROFSET_FILE_BYTES - 1) == 0);
	static ProfSetRec back[PS_KINDS][PS_PROFILES];
	assert(profsetLoad(back, buf, n));
	assert(!memcmp(back, recs, sizeof recs));

	// refused files leave the records alone
	static ProfSetRec keep[PS_KINDS][PS_PROFILES];
	memset(keep, 0xAA, sizeof keep);
	uint8_t bad[sizeof buf];
	memcpy(bad, buf, n);
	bad[0] ^= 1;
	assert(!profsetLoad(keep, bad, n));
	memcpy(bad, buf, n);
	bad[1] = 2;
	assert(!profsetLoad(keep, bad, n));
	memcpy(bad, buf, n);
	bad[10] ^= 0x40;
	assert(!profsetLoad(keep, bad, n));
	assert(!profsetLoad(keep, buf, n - 1));
	assert(!profsetLoad(keep, buf, 3));
	for (size_t i = 0; i < sizeof keep; i++)
		assert(((uint8_t *)keep)[i] == 0xAA);

	// an older layout: fewer fields, the rest default; fewer kinds, the rest default
	{
		const uint8_t kinds = 4, fields = 6;
		uint8_t old[4 + 4 * PS_PROFILES * 6 + 2];
		uint8_t *q = old;
		*q++ = PROFSET_MAGIC;
		*q++ = PROFSET_VERSION;
		*q++ = kinds;
		*q++ = fields;
		for (int k = 0; k < kinds; k++)
			for (int p = 0; p < PS_PROFILES; p++) {
				const uint8_t v[6] = { 5, 90, 1, 3, 50, 20 };
				memcpy(q, v, 6);
				q += 6;
			}
		uint16_t s = 0;
		for (uint8_t *b = old; b < q; b++)
			s = (uint16_t)(s + *b);
		*q++ = (uint8_t)s;
		*q++ = (uint8_t)(s >> 8);
		uint8_t got = 0;
		assert(profsetLoad(back, old, (size_t)(q - old), &got) && got == 6);
		ProfSetRec d;
		profsetDefaults(ET_DS5, &d);
		assert(back[ET_DS5][1].v[PSF_TRIG_IN] == 5 &&
		       back[ET_DS5][1].v[PSF_TRIG_OUT] == 90 &&
		       back[ET_DS5][1].v[PSF_GATE] == 1 &&
		       back[ET_DS5][1].v[PSF_DAMP_HOLD] == 20);
		assert(back[ET_DS5][1].v[PSF_DZ_L] == d.v[PSF_DZ_L]);
		profsetDefaults(PS_JC2, &d);
		assert(!memcmp(&back[PS_JC2][0], &d, sizeof d));
		// the feedback block of a file from before it: the defaults here, the settings in force in the firmware
		profsetDefaults(ET_SWITCH, &d);
		assert(!memcmp(&back[ET_SWITCH][2].v[PSF_FEEDBACK], &d.v[PSF_FEEDBACK], PSF_COUNT - PSF_FEEDBACK));
	}

	// a newer layout: an extra field per record is skipped
	{
		const uint8_t fields = PSF_COUNT + 1;
		static uint8_t nw[4 + PS_KINDS * PS_PROFILES * (PSF_COUNT + 1) + 2];
		uint8_t *q = nw;
		*q++ = PROFSET_MAGIC;
		*q++ = PROFSET_VERSION;
		*q++ = PS_KINDS;
		*q++ = fields;
		for (int k = 0; k < PS_KINDS; k++)
			for (int p = 0; p < PS_PROFILES; p++) {
				memcpy(q, recs[k][p].v, PSF_COUNT);
				q[PSF_COUNT] = 0x77;
				q += fields;
			}
		uint16_t s = 0;
		for (uint8_t *b = nw; b < q; b++)
			s = (uint16_t)(s + *b);
		*q++ = (uint8_t)s;
		*q++ = (uint8_t)(s >> 8);
		assert(profsetLoad(back, nw, (size_t)(q - nw)));
		assert(!memcmp(back, recs, sizeof recs));
	}

	// out-of-range values load as the defaults, the trigger pair as a pair
	{
		fill();
		recs[ET_XBOX][0].v[PSF_GATE] = 9;
		recs[ET_XBOX][1].v[PSF_TRIG_IN] = 80;
		recs[ET_XBOX][1].v[PSF_TRIG_OUT] = 60;
		recs[ET_DS5][0].v[PSF_PRESS_ON] = 1; // not a DS5 field
		recs[PS_LIZARD][2].v[PSF_LZ_SENS] = 0;
		recs[ET_XBOX][2].v[PSF_HAP + HAP_KNEE] = 60; // not an Xbox field
		recs[ET_DS5][1].v[PSF_SPK_OUT] = 9;
		recs[PS_LIZARD][1].v[PSF_M_DIV] = 20; // in range: kept
		const size_t m = profsetSerialize(recs, buf, sizeof buf);
		assert(profsetLoad(back, buf, m));
		assert(back[ET_XBOX][0].v[PSF_GATE] == GYRO_ALWAYS);
		assert(back[ET_XBOX][1].v[PSF_TRIG_IN] == 0 &&
		       back[ET_XBOX][1].v[PSF_TRIG_OUT] == 100);
		assert(back[ET_DS5][0].v[PSF_PRESS_ON] == 0);
		assert(back[PS_LIZARD][2].v[PSF_LZ_SENS] == 10);
		assert(back[ET_XBOX][2].v[PSF_HAP + HAP_KNEE] == HAPTIC_LIMIT_KNEE_DEFAULT);
		assert(back[ET_DS5][1].v[PSF_SPK_OUT] == SPK_OUT_PADS && back[PS_LIZARD][1].v[PSF_M_DIV] == 20);
	}

	// the 0xBE body
	{
		fill();
		recs[ET_DS4][2].v[PSF_DZ_R] = 7;
		uint8_t out[PROFSET_DUMP_LEN];
		assert(profsetDump(ET_DS4, 2, recs, out) == PROFSET_DUMP_LEN);
		assert(out[0] == 1 && out[1] == ET_DS4 && out[2] == PS_PROFILES &&
		       out[3] == PSF_COUNT && out[4] == 2);
		assert(out[5 + 2 * PSF_COUNT + PSF_DZ_R] == 7);
		assert(profsetDump(PS_KINDS, 0, recs, out) == 0);
		assert(PROFSET_DUMP_LEN <= 255);
	}
	puts("profset: ok");
	return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory() as td:
        p = Path(td) / 'test.cpp'
        p.write_text(test)
        subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Wno-unused',
                        '-I' + str(r / 'OpenPuck'), str(p),
                        str(r / 'OpenPuck/profset.cpp'),
                        str(r / 'OpenPuck/pressure.cpp'),
                        '-o', td + '/test'], check=True)
        subprocess.run([td + '/test'], check=True)


if __name__ == '__main__':
    main()
