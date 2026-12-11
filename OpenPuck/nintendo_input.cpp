// nintendo_input.cpp -- see nintendo_input.h
#include "nintendo_input.h"
#include "bonds.h"
#include "config.h"
#include "gamepad_util.h"
#include "gc_octagon_fw.h"
#include "mode_joycon2_ble.h"
#include "remap.h"
#include "triton.h"

jc2_input_t ns2Pro2InputFromSlot(uint8_t slot)
{
	if (slot >= NSLOT)
		slot = 0u;
	if (!g_jc2Set[J2_PRO2_GLGR])
		return jc2InputFromSlot(slot);
	const uint32_t raw = g_in[slot].buttons;
	const uint32_t gl = remapSourceTb(g_jc2Set[J2_PRO2_GL_SRC]);
	const uint32_t gr = remapSourceTb(g_jc2Set[J2_PRO2_GR_SRC]);
	// the back-paddle chord (back4 + A to Steam) stays a chord: while all
	// four are held none of them is GL / GR
	const bool chord = (raw & CHORD_BACK4) == CHORD_BACK4;
	jc2_input_t out = jc2InputFromSlotEx(slot, chord ? 0u : (gl | gr));
	if (!chord) {
		if (raw & gl)
			out.buttons |= JC2_BTN_GL;
		if (raw & gr)
			out.buttons |= JC2_BTN_GR;
	}
	return out;
}

static uint32_t gcOnlyButton(uint8_t code)
{
	switch (code) {
	case REMAP_CODE_JC2_CHAT:
		return JC2_BTN_CHAT;
	case REMAP_CODE_GC_Z:
		return JC2_BTN_ZR;
	case REMAP_CODE_GC_ZL:
		return JC2_BTN_ZL;
	default:
		return 0u;
	}
}

jc2_input_t gcInputFromSlot(uint8_t slot)
{
	static bool s_clickHeld[NSLOT][2];
	if (slot >= NSLOT)
		slot = 0u;
	// sticks, motion and battery as the Switch 2 builder makes them; the
	// buttons and triggers are rebuilt below from the GameCube map
	jc2_input_t out = jc2InputFromSlotEx(slot, 0u);
	const PuckInput &in = g_in[slot];

	uint32_t raw = in.buttons;
	if ((raw & CHORD_BACK4) == CHORD_BACK4)
		raw &= ~(uint32_t)(TB_A | TB_B | TB_X | TB_Y | TB_DUP | TB_DDN |
				   TB_DLF | TB_DRT);
	const bool qamSelect = qamSelectShortcut(slot, raw);
	if (qamSelect)
		raw &= ~(uint32_t)TB_QAM;

	uint32_t b = 0u;
	for (uint8_t s = 0; s < RS_COUNT; s++)
		if (raw & remapSourceTb(s))
			b |= gcOnlyButton(g_btnMap.target[s]);
	bool capture = false;
	uint32_t m = remapButtons(raw, &capture);
	if (qamSelect) {
		const uint32_t only = gcOnlyButton(g_qamSelect);
		if (only) {
			b |= only;
		} else {
			const RemapTarget t = remapTarget(
				g_qamSelect, remapFacesSwapped(g_btnMap));
			m |= t.tb;
			capture |= t.capture;
		}
	}
	if (m & TB_A)
		b |= JC2_BTN_A;
	if (m & TB_B)
		b |= JC2_BTN_B;
	if (m & TB_X)
		b |= JC2_BTN_X;
	if (m & TB_Y)
		b |= JC2_BTN_Y;
	if (m & TB_LB)
		b |= JC2_BTN_L;
	if (m & TB_RB)
		b |= JC2_BTN_R;
	if (m & TB_VIEW)
		b |= JC2_BTN_PLUS;
	if (m & TB_MENU)
		b |= JC2_BTN_MINUS;
	if (m & TB_STEAM)
		b |= JC2_BTN_HOME;
	if (m & TB_DUP)
		b |= JC2_BTN_UP;
	if (m & TB_DDN)
		b |= JC2_BTN_DOWN;
	if (m & TB_DLF)
		b |= JC2_BTN_LEFT;
	if (m & TB_DRT)
		b |= JC2_BTN_RIGHT;
	if (capture)
		b |= JC2_BTN_CAPTURE;

	uint8_t lt = in.lt, rt = in.rt;
	if (m & TB_L2)
		lt = 0xFF;
	if (m & TB_R2)
		rt = 0xFF;
	const uint8_t pct = g_jc2Set[J2_GC_CLICK];
	const uint8_t was = (uint8_t)((s_clickHeld[slot][0] ? 1u : 0u) |
				      (s_clickHeld[slot][1] ? 2u : 0u));
	s_clickHeld[slot][0] =
		gcClickStep(s_clickHeld[slot][0], lt, pct, GC_CLICK_HYST_PCT);
	s_clickHeld[slot][1] =
		gcClickStep(s_clickHeld[slot][1], rt, pct, GC_CLICK_HYST_PCT);
	const uint8_t now = (uint8_t)((s_clickHeld[slot][0] ? 1u : 0u) |
				      (s_clickHeld[slot][1] ? 2u : 0u));
	// the end click on the trackpad of its side, as the Switch ZL/ZR click (profile setting, PSF_DT_CLICK)
	digTrigPulse(slot, now & ~was, now ^ was);
	if (s_clickHeld[slot][0])
		b |= JC2_BTN_L;
	if (s_clickHeld[slot][1])
		b |= JC2_BTN_R;

	out.buttons = b;
	out.left_trigger = lt;
	out.right_trigger = rt;
	// the sticks through the virtual octagonal gate: a touched trackpad assigned to a stick drives it with its
	// whole vector (not slotSticks' per-axis blend), and the notch / edge ticks play on the trackpads
	int16_t lx, ly, rx, ry;
	gcOctApply(slot, &lx, &ly, &rx, &ry);
	out.lx = lx;
	out.ly = ly;
	out.rx = rx;
	out.ry = ry;
	return out;
}
