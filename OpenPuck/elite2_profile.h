#pragma once
// elite2_profile.h -- the Elite Series 2's on-controller profile store, as the
// Xbox Accessories app reads and writes it over GIP 0x4D (pure, host-tested).
//
// Byte layouts and defaults come from USB captures of a genuine Elite 2
// talking to the Windows Accessories app (lemonxah/xbelite2 dumps/), checked
// packet by packet in tests/xbox_gip, and from the app's own page codec
// (Devices.App.dll, function addresses below):
//   pages 0x20..0x2B: profile p (1..3) slot A mapping 0x20 + 2(p-1), curves
//   +1; slot B (shift) mapping 0x26 + 2(p-1), curves +1.
//   Byte 0 of both pages is the page format. Format 0x11 (firmware
//   5.21.3242 and later, and every capture): mapping 56 B, curves 43 B;
//   format 0x10 has a 28-byte curves page and is not taken.
//   Name: 32 B UTF-16LE.
// The app writes all four pages of a profile after an unlock (sub 0x03),
// then re-sends sub 0x07 and a second sub 0x03, which commits to flash.
#include <stdint.h>
#include <string.h>

#define E2_PAGE_FIRST 0x20u
#define E2_PAGE_LAST 0x2Bu
#define E2_MAP_LEN 56u
#define E2_CURVE_LEN 43u
#define E2_FORMAT 0x11u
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

// The pages "Restore defaults" writes (captured): format 0x11, paddles
// P1..P4 -> B Y A X, face A B X Y, D-pad / bumpers / stick clicks as they
// are, triggers analog, rumble scale 100 %, full trigger / stick range
// (0xFF..0x00), LED 100 % default colour, bytes 49/50 0x30.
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

// A write the controller takes: a page it has, its full length, the
// current page format
static inline bool e2PageWritable(uint8_t page, uint8_t size,
				  const uint8_t *data, uint16_t avail)
{
	const uint8_t n = e2PageLen(page);
	return n && size == n && avail >= n && data[0] == E2_FORMAT;
}

static inline bool e2WritePage(Elite2Store *s, uint8_t page, uint8_t size,
			       const uint8_t *data, uint16_t avail)
{
	if (!e2PageWritable(page, size, data, avail))
		return false;
	memcpy(e2Page(s, page), data, size);
	return true;
}

// ---- the app's value codecs ----
// Range bytes (mapping 32..43) hold a 10-bit model value >> 2; the app
// widens them back with the low two bits repeated (0x180dbac88 writes,
// the derived parser reads), so 0xFF is 1023 and 0x00 is 0.
static inline uint16_t e2RangeToModel(uint8_t w)
{
	return (uint16_t)(((uint16_t)w << 2) | (w & 3u));
}

static inline uint8_t e2RangeFromModel(uint16_t v)
{
	return (uint8_t)((v > 1023u ? 1023u : v) >> 2);
}

// Curve coordinates (curves 1..24) hold a 15-bit model value >> 7, read
// back with the low seven bits repeated (writer 0x180fbfd90, reader
// 0x180dc0790): 0 -> 0, 127 -> 16383, 128 -> 16384, 255 -> 32767.
static inline uint16_t e2CurveToModel(uint8_t w)
{
	return (uint16_t)(((uint16_t)w << 7) | (w & 0x7Fu));
}

static inline uint8_t e2CurveFromModel(uint16_t v)
{
	return (uint8_t)((v > 32767u ? 32767u : v) >> 7);
}

// The app's parser (0x180fbac64) rejects a page whose range pairs are
// inverted: max at 32, 34 .. 42 must not be below min at 33, 35 .. 43.
static inline bool e2RangesValid(const uint8_t *map)
{
	for (uint8_t i = 32; i < 44; i += 2)
		if (map[i] < map[i + 1])
			return false;
	return true;
}

// Curves byte 27 (writer 0x180fbfe38, parser 0x180dc00d4): bits 0..3 four
// on/off transforms, bits 4..5 and 6..7 two modes of 0..2. Captured: bit 1
// = right stick Y inverted; bit 0 taken as left stick Y. Bits 2..3 and both
// modes are kept but not applied: what they compute is not known.
#define E2_CURVE_FLAGS_AT 27u
#define E2_INVERT_LY 0x01u
#define E2_INVERT_RY 0x02u

// ---- applying the active profile (what a genuine Elite 2 does on-board) ----
// Mapping page bytes 1..18 hold one output code for each input, in the
// order of the app's 18-button set (the paired-nibble writer 0x180dbc970
// and curves bytes 28..30 walk the same order): P1..P4, A B X Y, D-pad up
// down left right, LB RB, L3 R3, LT RT. Codes: 00 = none (a paddle stays a
// paddle, a trigger stays analog, any other button is disabled), 01 = the
// shift button (captured), 04..0F = A B X Y, D-pad U D L R, LB RB L3 R3.
// A code whose bit in the 32-bit mask at bytes 52..55 is set is a keyboard
// usage instead (captured: RT -> F wrote 09 at byte 18 and bit 31). Bit
// 13 + n for input n is inferred from that one capture and the 18-button
// order; the puck has no keyboard to send it on, so such an input sends
// nothing. Bytes 19..27 (paired keyboard-modifier nibbles) and curves
// bytes 28..30 are kept but not applied.
#define E2_INPUTS 18u
#define E2_CODE_NONE 0x00u
#define E2_CODE_SHIFT 0x01u
#define E2_KBD_MASK_AT 52u
// a trigger counts as pressed (as a button, or held as shift) past this
// much travel: inferred, the genuine threshold is not known
#define E2_TRIGGER_PRESS 256u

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

// Input n (1..18) of the 18-button order held in the raw pad
static inline bool e2InputHeld(const E2Pad *p, uint8_t n)
{
	if (n <= 4u)
		return (p->paddles >> (n - 1u)) & 1u;
	if (n <= 8u)
		return (p->btn0 >> (n - 1u)) & 1u;
	if (n <= 16u)
		return (p->btn1 >> (n - 9u)) & 1u;
	return (n == 17u ? p->lt : p->rt) > E2_TRIGGER_PRESS;
}

static inline bool e2IsKeyboard(const uint8_t *map, uint8_t n)
{
	const uint32_t mask = (uint32_t)map[E2_KBD_MASK_AT] |
			      ((uint32_t)map[E2_KBD_MASK_AT + 1] << 8) |
			      ((uint32_t)map[E2_KBD_MASK_AT + 2] << 16) |
			      ((uint32_t)map[E2_KBD_MASK_AT + 3] << 24);
	return (mask >> (13u + n)) & 1u;
}

// The range pair (max, min) on 0..full: below min nothing, from max on
// full output; max == min is a binary trigger. Inferred: applied to the
// physical travel before the curve.
static inline uint32_t e2Range(uint32_t v, uint32_t full, uint8_t maxW,
			       uint8_t minW)
{
	const uint32_t hi = (uint32_t)e2RangeToModel(maxW) * full / 1023u;
	const uint32_t lo = (uint32_t)e2RangeToModel(minW) * full / 1023u;
	if (v <= lo)
		return 0;
	if (hi <= lo || v >= hi)
		return full;
	return (v - lo) * full / (hi - lo);
}

static inline int16_t e2RangeAxis(int16_t v, uint8_t maxW, uint8_t minW)
{
	const uint32_t m = v < 0 ? (uint32_t)(-(int32_t)v) : (uint32_t)v;
	const int32_t o =
		(int32_t)e2Range(m > 32767u ? 32767u : m, 32767u, maxW, minW);
	return (int16_t)(v < 0 ? -o : o);
}

// Piecewise linear through (0,0), the page's three points and the full
// corner, on the axis magnitude, in the app's 15-bit curve model.
static inline int16_t e2Curve(int16_t v, const uint8_t pts[6], bool invert)
{
	int32_t m = v < 0 ? -(int32_t)v : v;
	if (m > 32767)
		m = 32767;
	const int32_t px[5] = { 0, e2CurveToModel(pts[0]),
				e2CurveToModel(pts[2]), e2CurveToModel(pts[4]),
				32767 };
	const int32_t py[5] = { 0, e2CurveToModel(pts[1]),
				e2CurveToModel(pts[3]), e2CurveToModel(pts[5]),
				32767 };
	int32_t y = 32767;
	for (int i = 0; i < 4; i++) {
		if (m <= px[i + 1]) {
			const int32_t dx = px[i + 1] - px[i];
			y = dx > 0 ? py[i] + (py[i + 1] - py[i]) * (m - px[i]) /
						     dx :
				     py[i + 1];
			break;
		}
	}
	if (y < 0)
		y = 0;
	if (y > 32767)
		y = 32767;
	const int32_t out = v < 0 ? -y : y;
	return (int16_t)(invert ? -out : out);
}

// Rumble scale per motor (mapping 28..31, 0..100 %). Order taken from
// xbelite2 (28 small/right, 29 large/left, 30 RT, 31 LT); not checked
// against a capture. motors: LM, RM, LT, RT as in GipRumbleState.
static inline void e2ScaleRumble(const Elite2Store *s, uint8_t profile,
				 uint8_t motors[4])
{
	if (!profile || profile > 3u)
		return;
	const uint8_t *m = s->map[profile - 1u];
	const uint8_t sc[4] = { m[29], m[28], m[31], m[30] };
	for (uint8_t i = 0; i < 4; i++) {
		const uint8_t k = sc[i] > 100u ? 100u : sc[i];
		motors[i] = (uint8_t)((uint16_t)motors[i] * k / 100u);
	}
}

// True while an input set to shift on the profile's slot A is held
static inline bool e2ShiftHeld(const Elite2Store *s, uint8_t profile,
			       const E2Pad *p)
{
	if (!profile || profile > 3u)
		return false;
	const uint8_t *a = s->map[profile - 1u];
	for (uint8_t n = 1; n <= E2_INPUTS; n++)
		if (a[n] == E2_CODE_SHIFT && !e2IsKeyboard(a, n) &&
		    e2InputHeld(p, n))
			return true;
	return false;
}

// Map the raw pad through the active profile. Holding a shift input runs
// slot B (its mapping, ranges and curves); the shift input itself sends
// nothing. Every output is rebuilt from the raw state each report, so a
// release, a shift change or a profile change leaves nothing stuck.
static inline void e2Apply(const Elite2Store *s, uint8_t profile, E2Pad *p)
{
	if (!profile || profile > 3u)
		return;
	const uint8_t *a = s->map[profile - 1u];
	const bool shift = e2ShiftHeld(s, profile, p);
	const uint8_t slot = (uint8_t)(profile - 1u + (shift ? 3u : 0u));
	const uint8_t *m = s->map[slot];
	const uint8_t *c = s->curve[slot];
	uint8_t b0 = (uint8_t)(p->btn0 & 0x0Fu), b1 = 0, pad = 0;
	bool ltNative = false, rtNative = false;
	for (uint8_t n = 1; n <= E2_INPUTS; n++) {
		const bool kbd = e2IsKeyboard(m, n);
		const uint8_t code = m[n];
		if (n >= 17u && code == E2_CODE_NONE && !kbd) {
			if (n == 17u)
				ltNative = true;
			else
				rtNative = true;
			continue;
		}
		if (!e2InputHeld(p, n) || kbd)
			continue;
		if (a[n] == E2_CODE_SHIFT && !e2IsKeyboard(a, n))
			continue;
		if (code == E2_CODE_NONE) {
			if (n <= 4u)
				pad |= (uint8_t)(1u << (n - 1u));
		} else {
			e2CodeBits(code, &b0, &b1);
		}
	}
	uint16_t lt = ltNative ? p->lt : 0, rt = rtNative ? p->rt : 0;
	int16_t lx = p->lx, ly = p->ly, rx = p->rx, ry = p->ry;
	if (e2RangesValid(m)) {
		lt = (uint16_t)e2Range(lt, 1023u, m[32], m[33]);
		rt = (uint16_t)e2Range(rt, 1023u, m[38], m[39]);
		lx = e2RangeAxis(lx, m[34], m[35]);
		ly = e2RangeAxis(ly, m[34], m[35]);
		rx = e2RangeAxis(rx, m[40], m[41]);
		ry = e2RangeAxis(ry, m[40], m[41]);
	}
	const uint8_t inv = c[E2_CURVE_FLAGS_AT];
	p->btn0 = b0;
	p->btn1 = b1;
	p->paddles = pad;
	p->lt = lt;
	p->rt = rt;
	p->lx = e2Curve(lx, c + 1, false);
	p->ly = e2Curve(ly, c + 7, inv & E2_INVERT_LY);
	p->rx = e2Curve(rx, c + 13, false);
	p->ry = e2Curve(ry, c + 19, inv & E2_INVERT_RY);
}
