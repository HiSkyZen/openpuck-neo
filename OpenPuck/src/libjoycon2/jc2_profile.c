/*
 * SPDX-License-Identifier: MIT
 * OpenPuck-Neo local addition to libjoycon2 (NOTICE.md); see jc2_profile.h.
 */
#include "jc2_profile.h"
#include "jc2_types.h"

#include <stddef.h>

static jc2_profile_t s_profile = JC2_PROFILE_JOYCON;

/* 7492866c-ec3e-4619-8258-32755ffcc0f8 */
static const uint8_t UUID_PRO2_INPUT[16] = {
	0xF8, 0xC0, 0xFC, 0x5F, 0x75, 0x32, 0x58, 0x82, 0x19, 0x46, 0x3E, 0xEC, 0x6C, 0x86, 0x92, 0x74
};
/* cc483f51-9258-427d-a939-630c31f72b05 */
static const uint8_t UUID_PRO2_VIB[16] = {
	0x05, 0x2B, 0xF7, 0x31, 0x0C, 0x63, 0x39, 0xA9, 0x7D, 0x42, 0x58, 0x92, 0x51, 0x3F, 0x48, 0xCC
};
/* 3dacbc7e-6955-40b5-8eaf-6f9809e8b379 */
static const uint8_t UUID_PRO2_RUMBLE_CMD[16] = {
	0x79, 0xB3, 0xE8, 0x09, 0x98, 0x6F, 0xAF, 0x8E, 0xB5, 0x40, 0x55, 0x69, 0x7E, 0xBC, 0xAC, 0x3D
};
/* 506d9f7d-4278-4e95-a549-326ba77657e0 */
static const uint8_t UUID_PRO2_EXT_RESP[16] = {
	0xE0, 0x57, 0x76, 0xA7, 0x6B, 0x32, 0x49, 0xA5, 0x95, 0x4E, 0x78, 0x42, 0x7D, 0x9F, 0x6D, 0x50
};
/* 8261cba1-9435-420c-84d6-f0c75a2c8e4d */
static const uint8_t UUID_GC_INPUT[16] = {
	0x4D, 0x8E, 0x2C, 0x5A, 0xC7, 0xF0, 0xD6, 0x84, 0x0C, 0x42, 0x35, 0x94, 0xA1, 0xCB, 0x61, 0x82
};
/* 3f8fb670-ab25-45bf-b540-38c72834d064 */
static const uint8_t UUID_GC_VIB[16] = {
	0x64, 0xD0, 0x34, 0x28, 0xC7, 0x38, 0x40, 0xB5, 0xBF, 0x45, 0x25, 0xAB, 0x70, 0xB6, 0x8F, 0x3F
};
/* af95885e-44b3-4a24-9cf0-483cc129469a */
static const uint8_t UUID_GC_RUMBLE_CMD[16] = {
	0x9A, 0x46, 0x29, 0xC1, 0x3C, 0x48, 0xF0, 0x9C, 0x24, 0x4A, 0xB3, 0x44, 0x5E, 0x88, 0x95, 0xAF
};
/* 46f6ad29-cdaf-4569-a2fe-339020b94604 */
static const uint8_t UUID_GC_EXT_RESP[16] = {
	0x04, 0x46, 0xB9, 0x20, 0x90, 0x33, 0xFE, 0xA2, 0x69, 0x45, 0xAF, 0xCD, 0x29, 0xAD, 0xF6, 0x46
};

void jc2_profile_set(jc2_profile_t p)
{
	s_profile = (p == JC2_PROFILE_PRO2 || p == JC2_PROFILE_NSO_GC) ?
			    p :
			    JC2_PROFILE_JOYCON;
}

jc2_profile_t jc2_profile_get(void)
{
	return s_profile;
}

uint16_t jc2_profile_pid(uint8_t side)
{
	if (s_profile == JC2_PROFILE_PRO2)
		return 0x2069u;
	if (s_profile == JC2_PROFILE_NSO_GC)
		return 0x2073u;
	return (side & 1u) == JC2_SIDE_RIGHT ? 0x2066u : 0x2067u;
}

const char *jc2_profile_name(uint8_t side)
{
	/* the genuine pads' GAP Device Name (0x2A00), read 2026-12-10 */
	if (s_profile == JC2_PROFILE_PRO2)
		return "Nintendo Switch 2 Pro Controller";
	if (s_profile == JC2_PROFILE_NSO_GC)
		return "DeviceName";
	return (side & 1u) == JC2_SIDE_RIGHT ? "Joy-Con 2 (R)" :
					       "Joy-Con 2 (L)";
}

uint16_t jc2_profile_appearance(void)
{
	/*
	 * GAP Appearance (0x2A01) of the genuine pads, read 2026-12-10: 0x03C4
	 * (gamepad) on the Joy-Con 2 L / R and the Pro Controller 2
	 */
	if (s_profile == JC2_PROFILE_NSO_GC)
		return 0x0A82u;
	return 0x03C4u;
}

const uint8_t *jc2_profile_cache_key(void)
{
	/*
	 * 0x0007 (00c5af5d-...): the GameCube controller's read from the
	 * owner's pads by Read By Type (2026-12-10, the same before and after
	 * pairing). The key follows the firmware: the owner's Pro Controller
	 * 2 on 2.x gives 36 80 74 F3 A5 3D 8E 13, ndeadly's factory-firmware
	 * capture 44 3D D0 15 F8 9E 93 2E.
	 */
	static const uint8_t PRO2[8] = { 0x36, 0x80, 0x74, 0xF3,
					 0xA5, 0x3D, 0x8E, 0x13 };
	static const uint8_t GC[8] = { 0xE4, 0xA4, 0xD3, 0x2C,
				       0x23, 0xC1, 0x19, 0x2E };

	if (s_profile == JC2_PROFILE_PRO2)
		return PRO2;
	return s_profile == JC2_PROFILE_NSO_GC ? GC : NULL;
}

const uint8_t *jc2_profile_uuid(uint16_t handle)
{
	const int gc = s_profile == JC2_PROFILE_NSO_GC;

	if (s_profile == JC2_PROFILE_JOYCON)
		return NULL;
	switch (handle) {
	case 0x000Du: /* characteristic declarations carry the value UUID */
	case 0x000Eu:
		return gc ? UUID_GC_INPUT : UUID_PRO2_INPUT;
	case 0x0011u:
	case 0x0012u:
		return gc ? UUID_GC_VIB : UUID_PRO2_VIB;
	case 0x0015u:
	case 0x0016u:
		return gc ? UUID_GC_RUMBLE_CMD : UUID_PRO2_RUMBLE_CMD;
	case 0x001Du:
	case 0x001Eu:
		return gc ? UUID_GC_EXT_RESP : UUID_PRO2_EXT_RESP;
	default:
		return NULL;
	}
}
