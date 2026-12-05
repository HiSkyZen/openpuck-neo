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
