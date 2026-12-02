// jc2_rumble.cpp -- HD Rumble 2 decoder, see jc2_rumble.h
#include "jc2_rumble.h"
#include <math.h>
#include <string.h>

#define OP_PLAY 0x50u
#define OP_SILENT 0x10u

uint16_t jc2RumbleCodeToHz(uint16_t code)
{
	if (!code)
		return 0;
	float hz = 10.0f * exp2f((float)(code - 1) / 96.0f);
	if (hz < 40.0f)
		hz = 40.0f;
	else if (hz > 1252.0f)
		hz = 1252.0f;
	return (uint16_t)lrintf(hz);
}

static uint16_t ampScale(uint16_t code)
{
	if (code < JC2_RUMBLE_AMP_GATE)
		return 0;
	uint32_t v = (uint32_t)code * 65535u / JC2_RUMBLE_AMP_FULL;
	return v > 65535u ? 65535u : (uint16_t)v;
}

static bool isBlockHead(uint8_t b)
{
	return (b & 0xF0u) == OP_PLAY || (b & 0xF0u) == OP_SILENT;
}

bool jc2RumbleDecode(const uint8_t *data, uint16_t len, Jc2RumbleBands *out)
{
	memset(out, 0, sizeof(*out));
	if (!data)
		return false;
	// Writes to 0x0012 and the 0x0016 prefix both start with a flag byte;
	// accept a bare block too.
	const uint8_t *blk;
	if (len >= 17 && isBlockHead(data[1]))
		blk = data + 1;
	else if (len >= 16 && isBlockHead(data[0]))
		blk = data;
	else
		return false;
	if ((blk[0] & 0xF0u) == OP_SILENT)
		return true;

	// The three frames are consecutive samples; keep each band's peak so a
	// short accent inside the block is not lost to the next write.
	uint16_t lowCode = 0, highCode = 0, lowF = 0, highF = 0;
	for (uint8_t i = 0; i < 3; i++) {
		const uint8_t *f = blk + 1 + 5 * i;
		uint64_t w = (uint64_t)f[0] | ((uint64_t)f[1] << 8) |
			     ((uint64_t)f[2] << 16) | ((uint64_t)f[3] << 24) |
			     ((uint64_t)f[4] << 32);
		uint16_t lf = (uint16_t)(w & 0x3FFu);
		uint16_t la = (uint16_t)((w >> 10) & 0x3FFu);
		uint16_t hf = (uint16_t)((w >> 20) & 0x3FFu);
		uint16_t ha = (uint16_t)((w >> 30) & 0x3FFu);
		if (la > lowCode) {
			lowCode = la;
			lowF = lf;
		}
		if (ha > highCode) {
			highCode = ha;
			highF = hf;
		}
	}
	out->lowAmp = ampScale(lowCode);
	out->highAmp = ampScale(highCode);
	out->lowHz = out->lowAmp ? jc2RumbleCodeToHz(lowF) : 0;
	out->highHz = out->highAmp ? jc2RumbleCodeToHz(highF) : 0;
	return true;
}
