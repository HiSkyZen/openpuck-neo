#include "profset.h"
#include "config.h"
#include "gc_octagon.h"
#include "pressure.h"
#include <string.h>

// the factory feedback of each type (config.cpp g_typeDefault, g_typeRumbleScaleDefault, g_typeHaptic); Joy-Con 2
// starts as the Switch
static const uint8_t kPadHapDefault[ET_COUNT] = {
	PAD_HAPTICS_ON, PAD_HAPTICS_OFF, PAD_HAPTICS_ON, PAD_HAPTICS_ON
};
static const uint8_t kRumble2Default[ET_COUNT] = { 100, 50, 100, 100 };
static uint8_t psHapDefault(uint8_t h, uint8_t et)
{
	switch (h) {
	case HAP_KNEE:
		return HAPTIC_LIMIT_KNEE_DEFAULT;
	case HAP_STYLE:
		return AUDIO_STYLE_WAVE;
	case HAP_CLICK:
		return PAD_CLICK_DEFAULT;
	case HAP_TICK:
		return PAD_TICK_DEFAULT;
	case HAP_TICKGAIN:
		return PAD_TICKGAIN_DEFAULT;
	case HAP_LIFT:
		return et == ET_DS5 ? HAPTIC_LIFT_DS5_DEFAULT :
				      HAPTIC_LIFT_DEFAULT;
	case HAP_TRIG:
		return TRIG_HAPTICS_DEFAULT;
	default:
		return DPAD_CLICK_DEFAULT;
	}
}

void profsetDefaults(uint8_t kind, ProfSetRec *r)
{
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
	const uint8_t et = kind < ET_COUNT ? kind :
			   kind == PS_XBSX ? ET_XBOX :
					     ET_SWITCH;
	r->v[PSF_PAD_HAP] = kind == PS_LIZARD ? PAD_HAPTICS_ON :
						kPadHapDefault[et];
	r->v[PSF_RUMBLE] = 1;
	r->v[PSF_RUMBLE2] = kRumble2Default[et];
	for (uint8_t h = 0; h < HAP_COUNT; h++)
		r->v[PSF_HAP + h] = psHapDefault(h, et);
	r->v[PSF_AUD_HAP] = 1;
	r->v[PSF_SPK_OUT] = SPK_OUT_PADS;
	r->v[PSF_HD_PAD2] = 50;
	r->v[PSF_M_DIV] = 64;
	r->v[PSF_M_FRIC] = 94;
	r->v[PSF_EXT_NATIVE] = 1;
	r->v[PSF_IMP_GAIN] = IMP_GAIN_DEFAULT;
	// the octagonal gate (every kind carries the bytes; only the GameCube kind uses them)
	static const GcoSettings kGo = GCO_DEFAULT_SETTINGS;
	static_assert(sizeof kGo == GCO_FIELDS,
		      "GcoSettings is the field block");
	memcpy(&r->v[PSF_GO_M], &kGo, GCO_FIELDS);
	memcpy(&r->v[PSF_GO_C], &kGo, GCO_FIELDS);
	r->v[PSF_X_SCROLL] = 1;
	if (kind == PS_XBSX) {
		// Elite 2 default: L4=P3(UL), R4=P1(UR), L5=P4(LL), R5=P2(LR)
		r->v[PSF_EXT_BACK_L4] = 3;
		r->v[PSF_EXT_BACK_R4] = 1;
		r->v[PSF_EXT_BACK_L5] = 4;
		r->v[PSF_EXT_BACK_R5] = 2;
	} else if (kind == ET_DS5) {
		// DualSense Edge default: L4=Left Paddle, R4=Right Paddle, L5=Left Fn, R5=Right Fn
		r->v[PSF_EXT_BACK_L4] = 1;
		r->v[PSF_EXT_BACK_R4] = 2;
		r->v[PSF_EXT_BACK_L5] = 3;
		r->v[PSF_EXT_BACK_R5] = 4;
	}
}

// which kinds have a feedback field
static bool psFeedbackApplies(uint8_t kind, uint8_t id)
{
	if (id >= PSF_EXT_NATIVE)
		return kind == ET_DS5 || kind == PS_XBSX;
	if (id >= PSF_HAP && id < PSF_HAP + HAP_COUNT) {
		const uint8_t h = (uint8_t)(id - PSF_HAP);
		if (kind == PS_LIZARD)
			return h == HAP_CLICK || h == HAP_TICK ||
			       h == HAP_TICKGAIN;
		const uint8_t et = kind == PS_XBSX  ? ET_XBOX :
				   kind >= ET_COUNT ? ET_SWITCH :
						      kind;
		return (kTypeHaptic[h].types & (1u << et)) != 0;
	}
	switch (id) {
	case PSF_PAD_HAP:
		return true;
	case PSF_LED:
	case PSF_RUMBLE:
	case PSF_RUMBLE2:
		return kind != PS_LIZARD;
	case PSF_SW_GYRO:
		return kind == ET_SWITCH;
	case PSF_HD_PAD2:
		return kind == ET_SWITCH || kind == PS_JC2;
	case PSF_M_DIV:
	case PSF_M_FRIC:
		return kind == ET_XBOX || kind == PS_LIZARD;
	default: // the DualSense audio haptics and speaker
		return kind == ET_DS5;
	}
}

uint8_t profsetPressMode(uint8_t kind)
{
	return kind == ET_DS4 ? PRESS_PS3 : kind == ET_XBOX ? PRESS_XOG : 0xFF;
}

bool profsetFieldApplies(uint8_t kind, uint8_t id)
{
	if (kind >= PS_KINDS || id >= PSF_COUNT)
		return false;
	// the left-trackpad scroll wheel belongs to the Xbox mode's trackpad mouse
	if (id == PSF_X_SCROLL)
		return kind == ET_XBOX;
	// the virtual octagonal gate is the GameCube controller's
	if (id >= PSF_GO_M)
		return kind == PS_GC;
	// the Switch kinds' ZL/ZR are digital already
	if (id == PSF_DT_ON)
		return kind != PS_LIZARD && kind != ET_SWITCH &&
		       kind != PS_JC2 && kind != PS_GC;
	// the GameCube triggers stay analog, with their own end click point (J2_GC_CLICK); PSF_DT_CLICK is
	// whether that click pulses the trackpad on its side
	if (kind == PS_GC && id == PSF_DT_PCT)
		return false;
	// impulse triggers exist in the GIP modes only
	if (id == PSF_IMP_GAIN)
		return kind == PS_XBSX;
	if (id >= PSF_FEEDBACK)
		return psFeedbackApplies(kind, id);
	if (id >= PSF_PRESS_ON)
		return profsetPressMode(kind) != 0xFF;
	if (id >= PSF_LZ_FLAGS)
		return kind == PS_LIZARD;
	if (id >= PSF_DT_CLICK)
		return kind != PS_LIZARD;
	// Lizard mode's gyro is the mouse, always live
	if (id == PSF_GATE)
		return kind != PS_LIZARD;
	return true;
}

// one octagonal gate field: on/off switches, the entry angle under the exit angle, and the percent / ms ranges
static bool goFieldValid(uint8_t id, uint8_t v, const ProfSetRec &r)
{
	const uint8_t base = id >= PSF_GO_C ? PSF_GO_C : PSF_GO_M;
	switch (id - base) {
	case GOF_GATE:
	case GOF_SNAP:
	case GOF_NHAP:
	case GOF_EHAP:
	case GOF_XHAP:
		return v <= 1;
	case GOF_ENTER:
		return v >= GCO_ENTER_MIN && v < r.v[base + GOF_EXIT];
	case GOF_EXIT:
		return v > r.v[base + GOF_ENTER] && v <= GCO_ANGLE_MAX;
	case GOF_RADIUS:
		return v >= GCO_RADIUS_MIN && v <= GCO_RADIUS_MAX;
	case GOF_DIAG:
		return v >= GCO_DIAG_MIN && v <= GCO_DIAG_MAX;
	case GOF_EDGE:
		return v >= GCO_EDGE_MIN && v <= GCO_EDGE_MAX;
	case GOF_STR:
		return v >= GCO_STRENGTH_MIN && v <= GCO_STRENGTH_MAX;
	default: // GOF_DUR
		return v >= GCO_DUR_MIN && v <= GCO_DUR_MAX;
	}
}

bool profsetFieldValid(uint8_t kind, uint8_t id, uint8_t v, const ProfSetRec &r)
{
	if (!profsetFieldApplies(kind, id))
		return false;
	if (id >= PSF_GO_M && id < PSF_GO_C + GCO_FIELDS)
		return goFieldValid(id, v, r);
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
	case PSF_PAD_HAP:
		return v <= PAD_HAPTICS_CLICK;
	case PSF_LED:
		return v <= 100;
	case PSF_RUMBLE:
	case PSF_AUD_HAP:
	case PSF_SW_GYRO:
		return v <= 1;
	case PSF_RUMBLE2: // RUMBLE_SCALE_MIN..MAX (haptics.h) in halves
		return v >= PS_RUMBLE2_MIN && v <= PS_RUMBLE2_MAX;
	case PSF_AUD_GAIN:
	case PSF_SPK2:
		return v <= 100;
	case PSF_SPK_OUT:
		return v <= SPK_OUT_BOTH;
	case PSF_HD_PAD2:
		return v <= 250;
	case PSF_M_DIV:
		return v >= 4;
	case PSF_M_FRIC:
		return v <= 99;
	case PSF_EXT_NATIVE:
	case PSF_DT_ON:
	case PSF_X_SCROLL:
		return v <= 1;
	case PSF_EXT_BACK_L4:
	case PSF_EXT_BACK_R4:
	case PSF_EXT_BACK_L5:
	case PSF_EXT_BACK_R5:
		return v <= 4;
	case PSF_EXT_PAD_L:
	case PSF_EXT_PAD_R:
		return v <= EXT_PAD_MAX;
	case PSF_IMP_GAIN:
		return v >= 1 && v <= IMP_GAIN_MAX;
	default:
		if (id >= PSF_HAP && id < PSF_HAP + HAP_COUNT)
			return typeHapticInRange((uint8_t)(id - PSF_HAP), v);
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
	// the gate's angle pair the same way
	for (uint8_t base = PSF_GO_M; base <= PSF_GO_C; base += GCO_FIELDS) {
		const uint8_t en = r->v[base + GOF_ENTER],
			      ex = r->v[base + GOF_EXIT];
		if (en < GCO_ENTER_MIN || ex > GCO_ANGLE_MAX || en >= ex) {
			r->v[base + GOF_ENTER] = def.v[base + GOF_ENTER];
			r->v[base + GOF_EXIT] = def.v[base + GOF_EXIT];
		}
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
		 size_t len, uint8_t *fieldsOut)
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
	if (fieldsOut)
		*fieldsOut = fields;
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
