// nintendo_input.h -- what the Nintendo console modes (17/18 Pro Controller 2,
// 19 GameCube adapter, 26/27 NSO GameCube) send for one controller slot.
//
// Both builders use the libjoycon2 button bits (JC2_BTN_*), so the Switch 2
// report packers (ns2_proto.h) and the adapter take the same input.
#pragma once
#include <stdint.h>
#include "src/libjoycon2/jc2_types.h"

// Pro Controller 2: the Joy-Con 2 builder (map BM_JC2, settings g_jc2Set) and,
// with J2_PRO2_GLGR on, the two rear-button sources J2_PRO2_GL_SRC /
// J2_PRO2_GR_SRC pressing GL / GR themselves (and nothing through the map).
jc2_input_t ns2Pro2InputFromSlot(uint8_t slot);

// GameCube: map BM_GC. Codes 28 / 29 press Z / ZL, 27 C; LB / RB are the
// digital L / R; the analog triggers are the analog L / R, and each one's end
// click (JC2_BTN_L / JC2_BTN_R) is pressed at J2_GC_CLICK percent of its pull
// and let go GC_CLICK_HYST_PCT under that. A source mapped to LT / RT pulls
// that trigger full and clicks it. Z is JC2_BTN_ZR, Start JC2_BTN_PLUS, C
// JC2_BTN_CHAT. No stick clicks: the controller has none.
jc2_input_t gcInputFromSlot(uint8_t slot);

// The end-click step (host-tested): held -> still held above pct - hyst,
// released -> pressed at pct; v is the 0..255 trigger.
static inline bool gcClickStep(bool held, uint8_t v, uint8_t pct,
			       uint8_t hystPct)
{
	const uint16_t on = (uint16_t)((uint32_t)pct * 255u / 100u);
	const uint16_t h = (uint16_t)((uint32_t)hystPct * 255u / 100u);
	const uint16_t off = on > h ? (uint16_t)(on - h) : 0u;
	return held ? v > off : v >= on;
}
