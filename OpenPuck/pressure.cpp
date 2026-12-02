#include "pressure.h"
#include <string.h>
#include "triton.h"

PressureCfg g_pressCfg[PRESS_MODES] = {};

bool pressureFieldValid(uint8_t mode, uint8_t k, uint8_t v)
{
	if (mode >= PRESS_MODES)
		return false;
	if (k == 0)
		return v <= 1;
	if (k == 1)
		return v <= PRESS_SRC_PADS;
	return k == 2 &&
	       v < (mode == PRESS_PS3 ? PRESS_PS3_COUNT : PRESS_XOG_COUNT);
}

void pressureCfgLoad(PressureCfg *c, uint8_t mode, const uint8_t raw[3])
{
	bool ok = true;
	for (uint8_t k = 0; k < 3; k++)
		ok = ok && pressureFieldValid(mode, k, raw[k]);
	c->on = ok ? raw[0] : 0;
	c->src = ok ? raw[1] : 0;
	c->target = ok ? raw[2] : 0;
}

uint8_t pressureTake(const PressureCfg *c, uint32_t *buttons, uint8_t *lt,
		     uint8_t *rt)
{
	if (!c->on || c->src == PRESS_SRC_PADS)
		return 0;
	uint8_t pv;
	if (c->src == PRESS_SRC_LT) {
		pv = *lt;
		*lt = 0;
		*buttons &= ~(uint32_t)TB_L2;
	} else {
		pv = *rt;
		*rt = 0;
		*buttons &= ~(uint32_t)TB_R2;
	}
	return pv;
}

void pressurePs3Apply(const PressureCfg *c, uint8_t pv, uint8_t out[48])
{
	// pressure byte offset, digital byte offset and bit, per PRESS_PS3_* target
	static const struct {
		uint8_t press, byte, bit;
	} T[PRESS_PS3_COUNT] = {
		{ 24, 2, 0x80 }, { 21, 2, 0x10 }, { 22, 2, 0x20 },
		{ 23, 2, 0x40 }, { 19, 2, 0x04 }, { 20, 2, 0x08 },
		{ 13, 1, 0x10 }, { 14, 1, 0x20 }, { 15, 1, 0x40 },
		{ 16, 1, 0x80 },
	};
	if (!c->on || c->target >= PRESS_PS3_COUNT)
		return;
	const auto &t = T[c->target];
	if (pv > out[t.press])
		out[t.press] = pv;
	if (pv >= PRESS_DIGITAL_MIN)
		out[t.byte] |= t.bit;
}

void pressureXogApply(const PressureCfg *c, uint8_t pv, uint8_t *const f[6])
{
	if (!c->on || c->target >= PRESS_XOG_COUNT)
		return;
	if (pv > *f[c->target])
		*f[c->target] = pv;
}

static uint16_t s_padFull[2] = { PRESS_PAD_FULL, PRESS_PAD_FULL };

void pressurePadReset()
{
	s_padFull[0] = s_padFull[1] = PRESS_PAD_FULL;
}

uint8_t pressurePadLevel(uint8_t pad, uint16_t p, bool click)
{
	if (pad > 1)
		return 0;
	if (click) {
		// where the click goes in is a full press on this pad
		if (p >= PRESS_PAD_FULL_MIN)
			s_padFull[pad] = p;
		return 0xFF;
	}
	const uint32_t v = (uint32_t)p * 255u / s_padFull[pad];
	// short of the click, never quite full
	return (uint8_t)(v > 254u ? 254u : v);
}

// the quarter of the X a touch is in: 0 top, 1 right, 2 bottom, 3 left
static uint8_t padQuarter(int16_t x, int16_t y)
{
	const int32_t ax = x < 0 ? -(int32_t)x : x,
		      ay = y < 0 ? -(int32_t)y : y;
	if (ay >= ax)
		return y >= 0 ? 0 : 2;
	return x >= 0 ? 1 : 3;
}

bool pressurePadsTake(const PressureCfg *c, uint32_t *buttons, int16_t lpx,
		      int16_t lpy, uint16_t lpp, int16_t rpx, int16_t rpy,
		      uint16_t rpp, PadPress *pp)
{
	memset(pp, 0, sizeof *pp);
	if (!c->on || c->src != PRESS_SRC_PADS)
		return false;
	const uint32_t b = *buttons;
	if (b & TB_LPADT)
		pp->v[0][padQuarter(lpx, lpy)] =
			pressurePadLevel(0, lpp, (b & TB_LPADC) != 0);
	if (b & TB_RPADT)
		pp->v[1][padQuarter(rpx, rpy)] =
			pressurePadLevel(1, rpp, (b & TB_RPADC) != 0);
	*buttons = b & ~(uint32_t)(TB_LPADT | TB_LPADC | TB_RPADT | TB_RPADC);
	return true;
}

void pressurePadsPs3Apply(const PadPress *pp, uint8_t out[48])
{
	// top, right, bottom, left of each pad: { pressure byte, digital byte, bit }
	static const uint8_t T[2][4][3] = {
		{ { 13, 1, 0x10 },
		  { 14, 1, 0x20 },
		  { 15, 1, 0x40 },
		  { 16, 1, 0x80 } },
		{ { 21, 2, 0x10 },
		  { 22, 2, 0x20 },
		  { 23, 2, 0x40 },
		  { 24, 2, 0x80 } },
	};
	for (int p = 0; p < 2; p++)
		for (int q = 0; q < 4; q++) {
			const uint8_t v = pp->v[p][q];
			if (v > out[T[p][q][0]])
				out[T[p][q][0]] = v;
			if (v >= PRESS_DIGITAL_MIN)
				out[T[p][q][1]] |= T[p][q][2];
		}
}

uint8_t pressurePadsXogApply(const PadPress *pp, uint8_t *const f[4])
{
	// the right pad's top, right, bottom, left: Y, B, A, X (f = {a, b, x, y})
	static const uint8_t face[4] = { 3, 1, 0, 2 };
	uint8_t dpad = 0;
	for (int q = 0; q < 4; q++) {
		if (pp->v[0][q] >= PRESS_DIGITAL_MIN)
			dpad |= (uint8_t)(1u << q);
		const uint8_t v = pp->v[1][q];
		if (v > *f[face[q]])
			*f[face[q]] = v;
	}
	return dpad;
}
