#include "profset.h"
#include "config.h"
#include "pressure.h"
#include <string.h>

void profsetDefaults(uint8_t kind, ProfSetRec *r)
{
	(void)kind;
	memset(r->v, 0, sizeof r->v);
	r->v[PSF_TRIG_OUT] = 100;
	r->v[PSF_GATE] = GYRO_ALWAYS;
	r->v[PSF_DAMP_PCT] = GYRO_DAMP_PCT_DEFAULT;
	r->v[PSF_DAMP_HOLD] = GYRO_DAMP_HOLD_DEFAULT;
	r->v[PSF_DT_CLICK] = 1;
	r->v[PSF_DT_PCT] = DTRIG_PCT_DEFAULT;
	r->v[PSF_LZ_FLAGS] = LZG_STYLE_YAW;
	r->v[PSF_LZ_DOTS] = 43;
	r->v[PSF_LZ_SENS] = 10;
	r->v[PSF_LZ_MIX] = 100;
	r->v[PSF_LZ_DZ] = 15;
}

uint8_t profsetPressMode(uint8_t kind)
{
	return kind == ET_DS4 ? PRESS_PS3 : kind == ET_XBOX ? PRESS_XOG : 0xFF;
}

bool profsetFieldApplies(uint8_t kind, uint8_t id)
{
	if (kind >= PS_KINDS || id >= PSF_COUNT)
		return false;
	if (id >= PSF_PRESS_ON)
		return profsetPressMode(kind) != 0xFF;
	if (id >= PSF_LZ_FLAGS)
		return kind == PS_LIZARD;
	if (id >= PSF_DT_CLICK)
		return kind == ET_SWITCH || kind == PS_JC2;
	// Lizard mode's gyro is the mouse, always live
	if (id == PSF_GATE)
		return kind != PS_LIZARD;
	return true;
}

bool profsetFieldValid(uint8_t kind, uint8_t id, uint8_t v, const ProfSetRec &r)
{
	if (!profsetFieldApplies(kind, id))
		return false;
	switch (id) {
	case PSF_TRIG_IN:
		return v < r.v[PSF_TRIG_OUT];
	case PSF_TRIG_OUT:
		return v > r.v[PSF_TRIG_IN] && v <= 100;
	case PSF_GATE:
		return v <= GYRO_GATE_MAX;
	case PSF_DAMP_BTNS:
		return (v & ~GYRO_DAMP_ALL) == 0;
	case PSF_DAMP_PCT:
		return v <= 100;
	case PSF_DAMP_HOLD:
		return v <= GYRO_DAMP_HOLD_MAX;
	case PSF_DZ_L:
	case PSF_DZ_R:
		return v <= STICK_DZ_MAX;
	case PSF_DZO_L:
	case PSF_DZO_R:
		return v <= STICK_DZ_OUTER_MAX;
	case PSF_DT_CLICK:
		return v <= 1;
	case PSF_DT_PCT:
		return v >= DTRIG_PCT_MIN && v <= DTRIG_PCT_MAX;
	case PSF_LZ_FLAGS:
		return (v & ~LZG_FLAGS_ALL) == 0 &&
		       (v & LZG_STYLE_MASK) <= LZG_STYLE_PLAYER;
	case PSF_LZ_DOTS:
		return v >= 4 && v <= 200;
	case PSF_LZ_SENS:
		return v >= 1 && v <= 100;
	case PSF_LZ_MIX:
		return v <= 200;
	case PSF_LZ_DZ:
		return v <= 50;
	case PSF_LZ_PREC:
		return v <= 100;
	default:
		return pressureFieldValid(profsetPressMode(kind),
					  (uint8_t)(id - PSF_PRESS_ON), v);
	}
}

void profsetSanitize(uint8_t kind, ProfSetRec *r)
{
	ProfSetRec def;
	profsetDefaults(kind, &def);
	// the trigger pair first, as each half is checked against the other
	if (r->v[PSF_TRIG_OUT] > 100 || r->v[PSF_TRIG_OUT] == 0 ||
	    r->v[PSF_TRIG_IN] >= r->v[PSF_TRIG_OUT]) {
		r->v[PSF_TRIG_IN] = def.v[PSF_TRIG_IN];
		r->v[PSF_TRIG_OUT] = def.v[PSF_TRIG_OUT];
	}
	for (uint8_t i = PSF_GATE; i < PSF_COUNT; i++)
		if (!profsetFieldValid(kind, i, r->v[i], *r))
			r->v[i] = def.v[i];
}

static uint16_t psSum(const uint8_t *b, size_t n)
{
	uint16_t s = 0;
	for (size_t i = 0; i < n; i++)
		s = (uint16_t)(s + b[i]);
	return s;
}

size_t profsetSerialize(const ProfSetRec (*recs)[PS_PROFILES], uint8_t *buf,
			size_t cap)
{
	if (cap < PROFSET_FILE_BYTES)
		return 0;
	uint8_t *q = buf;
	*q++ = PROFSET_MAGIC;
	*q++ = PROFSET_VERSION;
	*q++ = PS_KINDS;
	*q++ = PSF_COUNT;
	for (int k = 0; k < PS_KINDS; k++)
		for (int p = 0; p < PS_PROFILES; p++) {
			memcpy(q, recs[k][p].v, PSF_COUNT);
			q += PSF_COUNT;
		}
	const uint16_t s = psSum(buf, (size_t)(q - buf));
	*q++ = (uint8_t)s;
	*q++ = (uint8_t)(s >> 8);
	return (size_t)(q - buf);
}

bool profsetLoad(ProfSetRec (*recs)[PS_PROFILES], const uint8_t *buf,
		 size_t len)
{
	if (len < 6 || buf[0] != PROFSET_MAGIC || buf[1] != PROFSET_VERSION)
		return false;
	const uint8_t kinds = buf[2], fields = buf[3];
	if (!kinds || !fields)
		return false;
	const size_t body = 4u + (size_t)kinds * PS_PROFILES * fields;
	if (len < body + 2 ||
	    psSum(buf, body) != (uint16_t)(buf[body] | buf[body + 1] << 8))
		return false;
	for (uint8_t k = 0; k < PS_KINDS; k++)
		for (uint8_t p = 0; p < PS_PROFILES; p++) {
			ProfSetRec r;
			profsetDefaults(k, &r);
			if (k < kinds) {
				const uint8_t *src =
					buf + 4 +
					((size_t)k * PS_PROFILES + p) * fields;
				for (uint8_t i = 0; i < PSF_COUNT && i < fields;
				     i++)
					r.v[i] = src[i];
			}
			profsetSanitize(k, &r);
			recs[k][p] = r;
		}
	return true;
}

size_t profsetDump(uint8_t kind, uint8_t active,
		   const ProfSetRec (*recs)[PS_PROFILES], uint8_t *out)
{
	if (kind >= PS_KINDS)
		return 0;
	uint8_t *q = out;
	*q++ = 1;
	*q++ = kind;
	*q++ = PS_PROFILES;
	*q++ = PSF_COUNT;
	*q++ = active;
	for (int p = 0; p < PS_PROFILES; p++) {
		memcpy(q, recs[kind][p].v, PSF_COUNT);
		q += PSF_COUNT;
	}
	return (size_t)(q - out);
}
