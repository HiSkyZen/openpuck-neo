#include "impulse_tone.h"
#include <string.h>

// A tone lasts IMT_TONE_MS and is refreshed well before that, so neither a lost stop strands one nor a lost refresh
// leaves a gap
#define IMT_TONE_MS 120u
#define IMT_REFRESH_MS 50u
// A jump up or down goes out at once, so a pulsing effect (ABS) keeps its edges; smaller changes at most this often,
// because steps every few ms stutter
#define IMT_STEP_MS 32u
#define IMT_STEP_DB 2
#define IMT_JUMP_DB 4
// how far below a range's start the strength must fall to go back to the range before
#define IMT_SPLIT_HYST 5
// ends a playing tone within ~25..50 ms
#define IMT_CUT_DB (-128)
#define IMT_LEVEL_DEFAULT 9

void impToneDefaults(ImpToneCfg *c)
{
	// Tuned by feel: 155..225 Hz is felt best (above that a tone is heard more than felt), and the two ranges jump
	// over the pads' ring at 185..190 Hz. The LFO gives the tone the roughness of a motor.
	static const ImpToneCfg kDefault = {
		IMT_LEVEL_DEFAULT,
		IMT_CURVE_LINEAR,
		20,
		40,
		200,
		2,
		{ { 160, 175 }, { 200, 220 }, { 0, 0 }, { 0, 0 } },
		{ 50, 0, 0 }
	};
	*c = kDefault;
}

bool impToneValid(const ImpToneCfg &c)
{
	if (c.level < IMT_LEVEL_MIN || c.level > IMT_LEVEL_MAX ||
	    c.curve >= IMT_CURVE_COUNT || c.lfoLo > c.lfoHi ||
	    c.lfoHi > IMT_LFO_MAX || !c.ranges || c.ranges > IMT_RANGES)
		return false;
	uint8_t start = 0;
	for (uint8_t i = 0; i < IMT_RANGES; i++) {
		const ImpToneRange &r = c.range[i];
		if (i >= c.ranges) {
			if (r.lo || r.hi || c.split[i - 1])
				return false;
			continue;
		}
		if (r.lo < IMT_HZ_MIN || r.lo > r.hi || r.hi > IMT_HZ_MAX)
			return false;
		if (!i)
			continue;
		if (c.split[i - 1] <= start || c.split[i - 1] > 99)
			return false;
		start = c.split[i - 1];
	}
	return true;
}

int8_t impToneLevelFromGain(uint8_t gain)
{
	// 25, 50 and 75 % are 12, 6 and 2.5 dB below 100 %
	static const int8_t kBelow[4] = { 0, 12, 6, 2 };
	return (int8_t)(IMT_LEVEL_DEFAULT - (gain < 4 ? kBelow[gain] : 0));
}

static uint16_t imtSum(const uint8_t *b, size_t n)
{
	uint16_t s = 0;
	while (n--)
		s = (uint16_t)(s + *b++);
	return s;
}

void impToneSerialize(const ImpToneCfg *recs, uint8_t out[IMT_FILE_BYTES])
{
	const size_t body = 4u + IMT_PROFILES * IMT_LEN;
	out[0] = IMT_MAGIC;
	out[1] = IMT_VERSION;
	out[2] = IMT_PROFILES;
	out[3] = IMT_LEN;
	memcpy(out + 4, recs, IMT_PROFILES * IMT_LEN);
	const uint16_t s = imtSum(out, body);
	out[body] = (uint8_t)s;
	out[body + 1] = (uint8_t)(s >> 8);
}

bool impToneLoad(ImpToneCfg *recs, const uint8_t *buf, size_t len)
{
	const size_t body = 4u + IMT_PROFILES * IMT_LEN;
	if (len != IMT_FILE_BYTES || buf[0] != IMT_MAGIC ||
	    buf[1] != IMT_VERSION || buf[2] != IMT_PROFILES ||
	    buf[3] != IMT_LEN ||
	    imtSum(buf, body) != (uint16_t)(buf[body] | buf[body + 1] << 8))
		return false;
	memcpy(recs, buf + 4, IMT_PROFILES * IMT_LEN);
	for (uint8_t p = 0; p < IMT_PROFILES; p++)
		if (!impToneValid(recs[p]))
			impToneDefaults(&recs[p]);
	return true;
}

int8_t impToneGain(const ImpToneCfg &c, uint8_t amp, uint16_t scalePct)
{
	uint32_t a = (uint32_t)amp * 65535u / 100u * scalePct / 200u;
	if (a > 65535u)
		a = 65535u;
	if (!a)
		return IMT_CUT_DB;
	int below = 0;
	while (a < 32768u) {
		a <<= 1;
		below += 6;
	}
	// 1 dB steps within the octave
	static const uint16_t kStep[5] = { 36766, 41252, 46286, 51933, 58274 };
	for (uint8_t i = 0; i < 5; i++)
		if (a < kStep[i])
			below++;
	return (int8_t)(c.level -
			(c.curve == IMT_CURVE_BOOST ? below / 2 : below));
}

uint8_t impToneHz(const ImpToneCfg &c, ImpTone *t, uint8_t amp)
{
	uint8_t i = 0;
	while (i + 1 < c.ranges) {
		const int hold = t->on && t->range > i ? IMT_SPLIT_HYST : 0;
		if ((int)amp < (int)c.split[i] - hold)
			break;
		i++;
	}
	t->range = i;
	const ImpToneRange &r = c.range[i];
	const uint8_t from = i ? c.split[i - 1] : 0;
	const uint8_t to = i + 1 < c.ranges ? c.split[i] : 100;
	uint8_t over = amp > from ? amp - from : 0;
	if (over > to - from)
		over = to - from;
	return (uint8_t)(r.lo + (uint32_t)over * (r.hi - r.lo) / (to - from));
}

bool impToneTick(const ImpToneCfg &c, ImpTone *t, uint8_t side, uint8_t amp,
		 uint16_t scalePct, unsigned long nowMs,
		 uint8_t p[IMT_FRAME_LEN])
{
	uint16_t ms = IMT_TONE_MS;
	uint8_t hz = c.range[0].lo, lfoHz = 0, lfoDepth = 0;
	const int8_t gain = amp ? impToneGain(c, amp, scalePct) : IMT_CUT_DB;
	if (gain != IMT_CUT_DB) {
		const unsigned long since = nowMs - t->sentMs;
		const int step = gain > t->gain ? gain - t->gain :
						  t->gain - gain;
		if (t->on && step < IMT_JUMP_DB &&
		    !(step >= IMT_STEP_DB && since >= IMT_STEP_MS) &&
		    since < IMT_REFRESH_MS)
			return false;
		hz = impToneHz(c, t, amp);
		lfoHz = (uint8_t)(c.lfoLo +
				  (uint32_t)amp * (c.lfoHi - c.lfoLo) / 100u);
		lfoDepth = c.lfoDepth;
		t->on = true;
		t->gain = gain;
		t->sentMs = nowMs;
	} else {
		if (!t->on)
			return false;
		t->on = false;
		t->gain = IMT_CUT_DB;
		ms = 30;
	}
	p[0] = side;
	p[1] = (uint8_t)t->gain;
	p[2] = hz;
	p[3] = 0;
	p[4] = (uint8_t)ms;
	p[5] = (uint8_t)(ms >> 8);
	p[6] = lfoHz;
	p[7] = 0;
	p[8] = lfoDepth;
	return true;
}
