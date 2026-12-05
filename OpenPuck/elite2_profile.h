#pragma once
// elite2_profile.h -- the Elite Series 2's on-controller profile store, as the
// Xbox Accessories app reads and writes it over GIP 0x4D (pure, host-tested).
//
// Byte layouts and defaults come from USB captures of a genuine Elite 2 (fw
// 5.17) talking to the Windows Accessories app (lemonxah/xbelite2 dumps/,
// docs/protocol.md), checked packet by packet in tests/xbox_gip:
//   pages 0x20..0x2B: profile p (1..3) slot A mapping 0x20 + 2(p-1), curves
//   +1; slot B (shift) mapping 0x26 + 2(p-1), curves +1.
//   mapping page 56 B, curves page 43 B. Name: 32 B UTF-16LE.
// The app writes all four pages of a profile after an unlock (sub 0x03),
// then re-sends sub 0x07 and a second sub 0x03, which commits to flash.
#include <stdint.h>
#include <string.h>

#define E2_PAGE_FIRST 0x20u
#define E2_PAGE_LAST 0x2Bu
#define E2_MAP_LEN 56u
#define E2_CURVE_LEN 43u
#define E2_NAME_LEN 32u
#define E2_SLOTS 6u
#define E2_STORE_MAGIC 0x32455445u // "ETE2"
#define E2_STORE_VERSION 1u

struct Elite2Store {
	uint32_t magic;
	uint8_t version;
	// hardware profile the controller runs (0 = default, no mapping)
	uint8_t active;
	uint8_t rsv[2];
	// [slot] = page pair (page - 0x20) / 2: profiles 1..3 slot A, then B
	uint8_t map[E2_SLOTS][E2_MAP_LEN];
	uint8_t curve[E2_SLOTS][E2_CURVE_LEN];
	uint8_t name[E2_NAME_LEN];
};

// The pages "Restore defaults" writes (captured): flags 0x11 = unmodified,
// paddles P1..P4 -> B Y A X, face A B X Y, ext D-pad / bumpers / stick
// clicks, rumble scale 100 %, full trigger / stick range (0xFF), LED 100 %
// default colour, vibration 48 / 48.
static const uint8_t E2_DEFAULT_MAP[E2_MAP_LEN] = {
	0x11, 0x05, 0x07, 0x04, 0x06, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
	0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x64, 0x64, 0x64, 0x64, 0xFF, 0x00, 0xFF, 0x00,
	0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x64, 0xFF, 0x00, 0x00,
	0x00, 0x30, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00
};
// linear curves (2B,2B)(7F,7F)(BF,BF) on all four axes, no inversion
static const uint8_t E2_DEFAULT_CURVE[E2_CURVE_LEN] = {
	0x11, 0x2B, 0x2B, 0x7F, 0x7F, 0xBF, 0xBF, 0x2B, 0x2B, 0x7F, 0x7F,
	0xBF, 0xBF, 0x2B, 0x2B, 0x7F, 0x7F, 0xBF, 0xBF, 0x2B, 0x2B, 0x7F,
	0x7F, 0xBF, 0xBF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static inline void e2Defaults(Elite2Store *s)
{
	memset(s, 0, sizeof(*s));
	s->magic = E2_STORE_MAGIC;
	s->version = E2_STORE_VERSION;
	for (unsigned i = 0; i < E2_SLOTS; i++) {
		memcpy(s->map[i], E2_DEFAULT_MAP, E2_MAP_LEN);
		memcpy(s->curve[i], E2_DEFAULT_CURVE, E2_CURVE_LEN);
	}
}

static inline bool e2Valid(const Elite2Store *s)
{
	return s->magic == E2_STORE_MAGIC && s->version == E2_STORE_VERSION &&
	       s->active <= 3u;
}

// 0 for a page the controller does not have
static inline uint8_t e2PageLen(uint8_t page)
{
	if (page < E2_PAGE_FIRST || page > E2_PAGE_LAST)
		return 0;
	return ((page - E2_PAGE_FIRST) & 1u) ? E2_CURVE_LEN : E2_MAP_LEN;
}

static inline uint8_t *e2Page(Elite2Store *s, uint8_t page)
{
	const uint8_t i = (uint8_t)((page - E2_PAGE_FIRST) >> 1);
	return ((page - E2_PAGE_FIRST) & 1u) ? s->curve[i] : s->map[i];
}

// Copy page bytes out; false if the page / size pair is not one the
// controller has (the size must be the page's full length).
static inline bool e2ReadPage(Elite2Store *s, uint8_t page, uint8_t size,
			      uint8_t *out)
{
	const uint8_t n = e2PageLen(page);
	if (!n || size != n)
		return false;
	memcpy(out, e2Page(s, page), n);
	return true;
}

static inline bool e2WritePage(Elite2Store *s, uint8_t page, uint8_t size,
			       const uint8_t *data, uint8_t avail)
{
	const uint8_t n = e2PageLen(page);
	if (!n || size != n || avail < n)
		return false;
	memcpy(e2Page(s, page), data, n);
	return true;
}

// ---- applying the active profile (what a genuine Elite 2 does on-board) ----
// Layout per xbelite2 docs/protocol.md, checked against the captured
// default and "unmapped paddle" pages: map[1..4] = what P1..P4 send,
// map[5..8] = what A B X Y send, map[9..16] = what D-pad up/down/left/
// right, LB, RB, L3, R3 send; codes 04..0F = A B X Y, D-pad U D L R, LB RB
// L3 R3. A face / D-pad / bumper / stick-click code 00 disables the button;
// a paddle code 00 leaves the paddle unmapped (reported as a paddle).
// Not applied: slot B (shift), keyboard codes, rumble scaling, LED.
struct E2Pad {
	uint8_t btn0; // GIP 0x20 byte 0 (A 0x10, B 0x20, X 0x40, Y 0x80)
	uint8_t btn1; // GIP 0x20 byte 1 (D-pad, LB, RB, L3, R3)
	uint8_t paddles; // P1..P4 = bits 0..3
	uint16_t lt, rt; // 0..1023
	int16_t lx, ly, rx, ry;
};

static inline void e2CodeBits(uint8_t code, uint8_t *b0, uint8_t *b1)
{
	if (code >= 0x04u && code <= 0x07u)
		*b0 |= (uint8_t)(0x10u << (code - 0x04u));
	else if (code >= 0x08u && code <= 0x0Fu)
		*b1 |= (uint8_t)(1u << (code - 0x08u));
}

// Piecewise linear through (0,0), the page's three points and (255,255),
// on the axis magnitude.
static inline int16_t e2Curve(int16_t v, const uint8_t pts[6], bool invert)
{
	int32_t m = v < 0 ? -(int32_t)v : v;
	if (m > 32767)
		m = 32767;
	const uint32_t x = (uint32_t)m * 255u / 32767u;
	uint8_t px[5] = { 0, pts[0], pts[2], pts[4], 255 };
	uint8_t py[5] = { 0, pts[1], pts[3], pts[5], 255 };
	uint32_t y = 255;
	for (int i = 0; i < 4; i++) {
		if (x <= px[i + 1]) {
			const uint32_t dx = (uint32_t)(px[i + 1] - px[i]);
			y = dx ? py[i] + (int32_t)(py[i + 1] - py[i]) *
						    (int32_t)(x - px[i]) /
						    (int32_t)dx :
				 py[i + 1];
			break;
		}
	}
	// the curve's gain at this point keeps the input's resolution
	int32_t out;
	if (x)
		out = (int32_t)((uint32_t)m * y / x);
	else
		out = px[1] ? (int32_t)((uint32_t)m * py[1] / px[1]) : m;
	if (out > 32767)
		out = 32767;
	if (v < 0)
		out = -out;
	if (invert)
		out = out == -32768 ? 32767 : -out;
	return (int16_t)out;
}

// Max-output saturation: 0xFF = full range, lower reaches full output
// earlier in the travel, 0x00 = binary.
static inline uint16_t e2SatTrigger(uint16_t v, uint8_t sat)
{
	if (sat == 0xFFu)
		return v;
	if (!sat)
		return v ? 1023u : 0u;
	const uint32_t o = (uint32_t)v * 255u / sat;
	return (uint16_t)(o > 1023u ? 1023u : o);
}

static inline int16_t e2SatAxis(int16_t v, uint8_t sat)
{
	if (sat == 0xFFu || !v)
		return v;
	int32_t o = sat ? (int32_t)v * 255 / sat : (v > 0 ? 32767 : -32767);
	if (o > 32767)
		o = 32767;
	if (o < -32767)
		o = -32767;
	return (int16_t)o;
}

static inline void e2Apply(const Elite2Store *s, uint8_t profile, E2Pad *p)
{
	if (!profile || profile > 3u)
		return;
	const uint8_t *m = s->map[profile - 1u];
	const uint8_t *c = s->curve[profile - 1u];
	uint8_t b0 = (uint8_t)(p->btn0 & 0x0Fu), b1 = 0, pad = 0;
	for (uint8_t i = 0; i < 4; i++) {
		if (!(p->paddles & (1u << i)))
			continue;
		if (m[1 + i])
			e2CodeBits(m[1 + i], &b0, &b1);
		else
			pad |= (uint8_t)(1u << i);
	}
	for (uint8_t i = 0; i < 4; i++)
		if (p->btn0 & (0x10u << i))
			e2CodeBits(m[5 + i], &b0, &b1);
	for (uint8_t i = 0; i < 8; i++)
		if (p->btn1 & (1u << i))
			e2CodeBits(m[9 + i], &b0, &b1);
	p->btn0 = b0;
	p->btn1 = b1;
	p->paddles = pad;
	p->lt = e2SatTrigger(p->lt, m[32]);
	p->rt = e2SatTrigger(p->rt, m[38]);
	p->lx = e2SatAxis(e2Curve(p->lx, c + 1, false), m[34]);
	p->ly = e2SatAxis(e2Curve(p->ly, c + 7, c[27] & 1u), m[34]);
	p->rx = e2SatAxis(e2Curve(p->rx, c + 13, false), m[40]);
	p->ry = e2SatAxis(e2Curve(p->ry, c + 19, c[27] & 2u), m[40]);
}
