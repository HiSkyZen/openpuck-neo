// Host-side regression tests for OpenPuck's Switch 2 Joy-Con 2 BLE mode and
// vendored libjoycon2 integration (compiled with -DOPK_HOST_TEST=1).
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bonds.h"
#include "config.h"
#include "gamepad_util.h"
#include "gyro_gate.h"
#include "jc2_motion.h"
#include "jc2_pad_mouse.h"
#include "jc2_rumble.h"
#include "mode_joycon2_ble.h"
#include "remap.h"
#include "rf_link.h"
#include "src/libjoycon2/jc2_crypto.h"
#include "src/libjoycon2/jc2_proto.h"
#include "src/libjoycon2/joycon2.h"
#include "triton.h"

// Minimal OpenPuck global stubs for host-only execution.
PuckInput g_in[NSLOT] = {};
volatile uint8_t g_battery[NSLOT] = {};
volatile uint8_t g_batteryState[NSLOT] = {};
uint8_t g_abSwap = 0;
uint8_t g_back[4] = {};
uint8_t g_qamMap = 0;
uint8_t g_padStick[2] = { PS_OFF, PS_MOUSE };
uint8_t g_qamSelect = 0;
bool g_touchpadDisabled = false;
uint8_t g_shortcutFlags = SHORTCUT_ENABLED;
uint8_t g_gestureMod = GESTURE_MOD_FOLLOW;
uint32_t g_gestureMask = 0;
uint32_t g_paddlePark[4] = {};
// gamepad_util.cpp's digTrigButtons without the trackpad click (counted instead)
uint8_t g_digTrigPct = DTRIG_PCT_DEFAULT;
static uint8_t g_digTrigHeld[NSLOT] = {};
static int g_digTrigEdges = 0;
uint8_t digTrigButtons(uint8_t slot, uint8_t lt, uint8_t rt)
{
	const uint8_t was = g_digTrigHeld[slot];
	const uint8_t now =
		(uint8_t)((digTrigStep(was & 1u, lt, g_digTrigPct) ? 1u : 0u) |
			  (digTrigStep(was & 2u, rt, g_digTrigPct) ? 2u : 0u));
	g_digTrigHeld[slot] = now;
	if (now != was)
		g_digTrigEdges++;
	return now;
}
uint8_t g_usbMode = MODE_SW_JC2;
// stands in for gyro_gate.cpp: true = the grip gate is closed
static bool g_gyroGateClosed = false;
GyroRates gyroSlotRates(int slot)
{
	GyroRates r = { 0, 0, 0 };
	if (slot < 0 || slot >= NSLOT || g_gyroGateClosed)
		return r;
	r.gx = g_in[slot].gx;
	r.gy = g_in[slot].gy;
	r.gz = g_in[slot].gz;
	return r;
}
int g_curSlot = 0;
int g_mDiv = 64;
int g_mFric = 0;

void slotSticks(uint8_t slot, int16_t *lx, int16_t *ly, int16_t *rx,
		int16_t *ry)
{
	if (slot >= NSLOT)
		slot = 0u;
	*lx = g_in[slot].lx;
	*ly = g_in[slot].ly;
	*rx = g_in[slot].rx;
	*ry = g_in[slot].ry;
	for (int p = 0; p < 2; p++) {
		uint8_t mode = g_padStick[p];
		if (mode != PS_LEFT && mode != PS_RIGHT)
			continue;
		bool touch = (g_in[slot].buttons &
			      (p == 0 ? TB_LPADT : TB_RPADT)) != 0u;
		if (!touch)
			continue;
		int16_t px = p == 0 ? g_in[slot].lpx : g_in[slot].rpx;
		int16_t py = p == 0 ? g_in[slot].lpy : g_in[slot].rpy;
		if (mode == PS_LEFT) {
			if (abs((int)px) > abs((int)*lx))
				*lx = px;
			if (abs((int)py) > abs((int)*ly))
				*ly = py;
		} else {
			if (abs((int)px) > abs((int)*rx))
				*rx = px;
			if (abs((int)py) > abs((int)*ry))
				*ry = py;
		}
	}
}

static void reset_globals(void)
{
	memset(g_in, 0, sizeof(g_in));
	memset(g_digTrigHeld, 0, sizeof(g_digTrigHeld));
	for (int i = 0; i < NSLOT; i++) {
		g_battery[i] = 0;
		g_batteryState[i] = 0;
	}
	g_abSwap = 0;
	memset(g_back, 0, sizeof(g_back));
	g_qamMap = 0;
	// the Joy-Con 2 profile defaults: every button as itself, the paddles on
	// the rail SL/SR, QAM on GameChat
	remapDefaultMap(&g_btnMap);
	g_btnMap.target[RS_L4] = REMAP_CODE_JC2_L_SL;
	g_btnMap.target[RS_R4] = REMAP_CODE_JC2_R_SR;
	g_btnMap.target[RS_L5] = REMAP_CODE_JC2_L_SR;
	g_btnMap.target[RS_R5] = REMAP_CODE_JC2_R_SL;
	g_btnMap.target[RS_QAM] = REMAP_CODE_JC2_CHAT;
	g_padStick[0] = PS_OFF;
	g_padStick[1] = PS_MOUSE;
	g_qamSelect = 0;
	g_gyroGateClosed = false;
}

static void test_mode_constants(void)
{
	assert(MODE_SW_JC2 == 14);
	assert(MODE_MAX >= MODE_SW_JC2);
	assert(etypeForMode(MODE_SW_JC2) == ET_SWITCH);
	// PS_MOUSE is 6 on the consolidated table (#343 numbered it 3, which is
	// PS_DPAD_TOUCH here) -- see config.h and docs/archive/analysis/0002 §3.1.
	assert(PS_MOUSE == 6);
	assert(PS_MAX == 7);
}

static void test_input_mapping_buttons_and_chords(void)
{
	reset_globals();

	// Standard Xbox-label face buttons when g_abSwap == 0.
	g_in[0].buttons = TB_A | TB_X | TB_LB | TB_VIEW | TB_MENU | TB_STEAM |
			  TB_QAM;
	jc2_input_t out = jc2InputFromSlot(0);
	assert((out.buttons & JC2_BTN_A) != 0u);
	assert((out.buttons & JC2_BTN_X) != 0u);
	assert((out.buttons & JC2_BTN_L) != 0u);
	assert((out.buttons & JC2_BTN_PLUS) != 0u);
	assert((out.buttons & JC2_BTN_MINUS) != 0u);
	assert((out.buttons & JC2_BTN_HOME) != 0u);
	assert((out.buttons & JC2_BTN_CHAT) != 0u);

	// Nintendo A/B & X/Y swap + QAM remapped to Capture (code 18).
	const uint8_t def[4] = { 5, 6, 7, 8 };
	remapApplyLegacy(&g_btnMap, def, 18, true, true);
	out = jc2InputFromSlot(0);
	assert((out.buttons & JC2_BTN_B) != 0u);
	assert((out.buttons & JC2_BTN_A) == 0u);
	assert((out.buttons & JC2_BTN_Y) != 0u);
	assert((out.buttons & JC2_BTN_X) == 0u);
	assert((out.buttons & JC2_BTN_CAPTURE) != 0u);
	assert((out.buttons & JC2_BTN_CHAT) == 0u);

	// Back-4 mode-switch chord masks face + D-pad so chords don't leak.
	reset_globals();
	g_in[0].buttons = CHORD_BACK4 | TB_A | TB_DUP;
	out = jc2InputFromSlot(0);
	assert((out.buttons & (JC2_BTN_A | JC2_BTN_UP)) == 0u);
	// also with the mode shortcuts off: back 4 + A leaves the mode then too
	g_shortcutFlags = 0;
	out = jc2InputFromSlot(0);
	assert((out.buttons & (JC2_BTN_A | JC2_BTN_UP)) == 0u);
	g_shortcutFlags = SHORTCUT_ENABLED | SHORTCUT_QAM;
	g_in[0].buttons = TB_QAM | TB_A;
	out = jc2InputFromSlot(0);
	assert(out.buttons == 0u);
	g_shortcutFlags = SHORTCUT_ENABLED;

	// The profile gesture's button does not reach the console, and a button
	// held through the switch stays silent until it is let go.
	g_gestureMask = TB_LB | TB_RB;
	g_in[0].buttons = CHORD_BACK4 | TB_RB;
	out = jc2InputFromSlot(0);
	assert((out.buttons & JC2_BTN_R) == 0u);
	assert((out.buttons & JC2_BTN_L_SL) != 0u);
	g_paddlePark[0] = CHORD_BACK4 | TB_RB;
	out = jc2InputFromSlot(0);
	assert(out.buttons == 0u);
	g_in[0].buttons = TB_RB | TB_L4;
	out = jc2InputFromSlot(0);
	assert(out.buttons == 0u);
	g_in[0].buttons = 0;
	jc2InputFromSlot(0);
	g_in[0].buttons = TB_RB;
	out = jc2InputFromSlot(0);
	assert(out.buttons == JC2_BTN_R);
	g_gestureMask = 0;

	// the touchpad toggle turns the trackpad mouse's click off as well
	g_in[0].buttons = TB_RPADC;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_R);
	g_touchpadDisabled = true;
	assert(jc2InputFromSlot(0).buttons == 0u);
	g_touchpadDisabled = false;

	// Analog trigger threshold trips ZL/ZR identically to Switch Pro mode.
	reset_globals();
	g_in[0].lt = SW_TRIG_ON;
	g_in[0].rt = SW_TRIG_ON - 1;
	out = jc2InputFromSlot(0);
	assert((out.buttons & JC2_BTN_ZL) != 0u);
	assert((out.buttons & JC2_BTN_ZR) == 0u);
	assert(out.left_trigger == SW_TRIG_ON);
	assert(out.right_trigger == SW_TRIG_ON - 1);

	// Pad clicks: each side's mouse button while that pad is its Joy-Con 2's
	// mouse (PS_MOUSE), that side's stick click otherwise.
	reset_globals();
	g_in[0].buttons = TB_RPADC | TB_LPADC;
	g_padStick[0] = PS_OFF;
	g_padStick[1] = PS_MOUSE;
	out = jc2InputFromSlot(0);
	assert((out.buttons & JC2_BTN_R) != 0u);
	assert((out.buttons & JC2_BTN_L3) != 0u);

	g_in[0].buttons = TB_LPADC;
	g_padStick[0] = PS_MOUSE;
	out = jc2InputFromSlot(0);
	assert(out.buttons == JC2_BTN_L);

	// the right pad mirrors it: R as the mouse, R-Stick otherwise
	g_in[0].buttons = TB_RPADC;
	g_padStick[1] = PS_OFF;
	out = jc2InputFromSlot(0);
	assert(out.buttons == JC2_BTN_R3);
	g_padStick[1] = PS_MOUSE;
	out = jc2InputFromSlot(0);
	assert(out.buttons == JC2_BTN_R);
}

static void test_back_buttons_to_rail_sl_sr(void)
{
	reset_globals();
	// Switch type defaults (L, R, L3, R3) -> the Joy-Con 2 rail buttons
	const struct {
		uint32_t tb, jc2;
	} rail[4] = { { TB_R4, JC2_BTN_R_SR },
		      { TB_R5, JC2_BTN_R_SL },
		      { TB_L4, JC2_BTN_L_SL },
		      { TB_L5, JC2_BTN_L_SR } };
	for (int i = 0; i < 4; i++) {
		g_in[0].buttons = rail[i].tb;
		jc2_input_t out = jc2InputFromSlot(0);
		assert(out.buttons == rail[i].jc2);
	}

	// each bit lands on its own side's SL/SR in report 0x07/0x08 and 0x05
	g_in[0].buttons = TB_R4 | TB_R5 | TB_L4 | TB_L5;
	jc2_input_t out = jc2InputFromSlot(0);
	jc2_proto_state_t st;
	memset(&st, 0, sizeof(st));
	uint8_t rep[JC2_REPORT0708_SIZE];
	uint8_t r05[JC2_REPORT05_SIZE];
	jc2_proto_build_report0708(&st, JC2_SIDE_RIGHT, 0, &out, 1000u, true,
				   rep);
	assert(rep[3] == (0x80u | 0x40u));
	jc2_proto_build_report0708(&st, JC2_SIDE_LEFT, 0, &out, 1000u, true,
				   rep);
	assert(rep[3] == (0x80u | 0x40u));
	jc2_proto_build_report05(JC2_SIDE_RIGHT, 1, &out, r05);
	assert(r05[JC2_OFF05_BTN_R_1] == (0x10u | 0x20u));
	jc2_proto_build_report05(JC2_SIDE_LEFT, 1, &out, r05);
	assert(r05[JC2_OFF05_BTN_L_2] == (0x10u | 0x20u));

	// a remapped back code is the user's choice and wins
	g_btnMap.target[RS_R4] = 1;
	g_in[0].buttons = TB_R4;
	out = jc2InputFromSlot(0);
	assert(out.buttons == JC2_BTN_A);
	g_btnMap.target[RS_R4] = 0;
	out = jc2InputFromSlot(0);
	assert(out.buttons == 0u);
}

// Mode 14 goes through the common remap table like Switch Pro: any source
// remapped in the active Switch profile reaches the Joy-Con 2 buttons.
static void test_mode14_uses_remap_table(void)
{
	reset_globals();
	// A -> LB, D-pad up -> Home, right pad click -> Capture, L2 -> none
	g_btnMap.target[RS_A] = 5;
	g_btnMap.target[RS_DUP] = 11;
	g_btnMap.target[RS_RPADC] = REMAP_CODE_CAPTURE;
	g_btnMap.target[RS_L2] = 0;
	g_in[0].buttons = TB_A;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_L);
	g_in[0].buttons = TB_DUP;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_HOME);
	g_in[0].buttons = TB_RPADC;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_CAPTURE);
	g_in[0].buttons = TB_L2;
	assert(jc2InputFromSlot(0).buttons == 0u);
	// QAM: GameChat by default, anything else once given another target
	g_in[0].buttons = TB_QAM;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_CHAT);
	g_btnMap.target[RS_QAM] = 4;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_Y);
	g_btnMap.target[RS_QAM] = 0;
	assert(jc2InputFromSlot(0).buttons == 0u);
	// the Joy-Con 2 only buttons are targets any source can take
	const struct {
		uint8_t code;
		uint32_t jc2;
	} only[5] = { { REMAP_CODE_JC2_L_SL, JC2_BTN_L_SL },
		      { REMAP_CODE_JC2_L_SR, JC2_BTN_L_SR },
		      { REMAP_CODE_JC2_R_SL, JC2_BTN_R_SL },
		      { REMAP_CODE_JC2_R_SR, JC2_BTN_R_SR },
		      { REMAP_CODE_JC2_CHAT, JC2_BTN_CHAT } };
	for (int i = 0; i < 5; i++) {
		g_btnMap.target[RS_X] = only[i].code;
		g_in[0].buttons = TB_X;
		assert(jc2InputFromSlot(0).buttons == only[i].jc2);
	}
	g_btnMap.target[RS_X] = 3;
	// a button remapped onto the left pad click follows the pad's mode
	g_btnMap.target[RS_B] = 21;
	g_in[0].buttons = TB_B;
	g_padStick[0] = PS_MOUSE;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_L);
	g_padStick[0] = PS_OFF;
	assert(jc2InputFromSlot(0).buttons == JC2_BTN_L3);
}

static void test_input_mapping_imu_sticks_and_battery(void)
{
	reset_globals();
	g_in[0].lx = 1200;
	g_in[0].ly = -3400;
	g_in[0].rx = 500;
	g_in[0].ry = -600;
	g_in[0].rpx = 22000;
	g_in[0].rpy = -18000;
	g_in[0].buttons = TB_RPADT;

	// PS_MOUSE leaves physical right stick intact (does not overwrite with pad).
	g_padStick[1] = PS_MOUSE;
	jc2_input_t out = jc2InputFromSlot(0);
	assert(out.rx == 500 && out.ry == -600);

	// PS_RIGHT blends touched right pad into right stick.
	g_padStick[1] = PS_RIGHT;
	out = jc2InputFromSlot(0);
	assert(out.rx == 22000 && out.ry == -18000);

	// SC2 IMU rotation (+ay, -ax, +az)/4 and trimmed gyro (0.8, 0.9, 0.9).
	reset_globals();
	g_in[0].ax = 4000;
	g_in[0].ay = -8000;
	g_in[0].az = 16384;
	g_in[0].gx = 1000;
	g_in[0].gy = 2000;
	g_in[0].gz = -1000;
	g_battery[0] = 80;
	g_batteryState[0] = 2;

	out = jc2InputFromSlot(0);
	assert(out.accel_x == -2000);
	assert(out.accel_y == -1000);
	assert(out.accel_z == 4096);
	assert(out.gyro_x == 1600);
	assert(out.gyro_y == -900);
	assert(out.gyro_z == -900);
	assert(out.battery_mv == 4020);
	assert(out.charge_state == 1u);

	// a closed grip gate zeroes the rates; the accelerometer still passes
	g_gyroGateClosed = true;
	out = jc2InputFromSlot(0);
	assert(out.gyro_x == 0 && out.gyro_y == 0 && out.gyro_z == 0);
	assert(out.accel_z == 4096);
}

// Quick Access + Select presses Joy-Con 2 mode's own target instead of
// either button, a Joy-Con 2-only button included
// ZL/ZR press at the set point and let go DTRIG_HYST under it, so a trigger resting there does not chatter
static void test_digital_trigger_point(void)
{
	// the default point is the old fixed one
	assert(digTrigStep(false, SW_TRIG_ON, DTRIG_PCT_DEFAULT));
	assert(!digTrigStep(false, SW_TRIG_ON - 1, DTRIG_PCT_DEFAULT));
	reset_globals();
	g_digTrigPct = 50; // 127 of 255
	g_in[0].lt = 126;
	assert((jc2InputFromSlot(0).buttons & JC2_BTN_ZL) == 0u);
	g_in[0].lt = 127;
	assert((jc2InputFromSlot(0).buttons & JC2_BTN_ZL) != 0u);
	// wobbling just under the point keeps it held, with no new edge
	const int edges = g_digTrigEdges;
	for (int i = 0; i < 6; i++) {
		g_in[0].lt = (i & 1) ? 127 : 120;
		assert((jc2InputFromSlot(0).buttons & JC2_BTN_ZL) != 0u);
	}
	assert(g_digTrigEdges == edges);
	g_in[0].lt = 127 - DTRIG_HYST;
	assert((jc2InputFromSlot(0).buttons & JC2_BTN_ZL) == 0u);
	assert(g_digTrigEdges == edges + 1);
	// the right trigger is its own
	g_in[0].rt = 200;
	const jc2_input_t out = jc2InputFromSlot(0);
	assert((out.buttons & JC2_BTN_ZR) != 0u &&
	       (out.buttons & JC2_BTN_ZL) == 0u);
	g_digTrigPct = DTRIG_PCT_DEFAULT;
	printf("PASS: digital trigger point and hysteresis\n");
}

static void test_qam_select_chord(void)
{
	reset_globals();
	g_in[0].buttons = TB_QAM | TB_MENU;
	jc2_input_t out = jc2InputFromSlot(0);
	// no target: QAM is GameChat and Select is Minus, as mapped
	assert(out.buttons == (JC2_BTN_CHAT | JC2_BTN_MINUS));

	g_qamSelect = 18;
	g_in[0].buttons = 0;
	jc2InputFromSlot(0);
	g_in[0].buttons = TB_QAM | TB_MENU;
	out = jc2InputFromSlot(0);
	assert(out.buttons == JC2_BTN_CAPTURE);

	g_qamSelect = REMAP_CODE_JC2_R_SR;
	out = jc2InputFromSlot(0);
	assert(out.buttons == JC2_BTN_R_SR);
	// letting go of QAM first does not leave a late Minus
	g_in[0].buttons = TB_MENU;
	out = jc2InputFromSlot(0);
	assert(out.buttons == 0u);
	g_in[0].buttons = 0;
	jc2InputFromSlot(0);
}

static void test_pad_mouse_settle_deadband_and_scale(void)
{
	Jc2PadMouseState st;
	jc2PadMouseReset(&st);
	int16_t dx = 0;
	int16_t dy = 0;

	// Touch-down at t=100; small capacitive bloom within 25 ms is suppressed.
	assert(jc2PadMouseStep(&st, true, 1, 0, 0, 1, false, false, 100, 64, 0,
			       &dx, &dy));
	assert(dx == 0 && dy == 0);
	assert(jc2PadMouseStep(&st, true, 1, 600, -500, 2, false, false, 115,
			       64, 0, &dx, &dy));
	assert(dx == 0 && dy == 0);

	// 1.5 s stationary thumb jitter (+-180 raw) produces strictly zero drift.
	uint32_t seq = 3;
	for (uint32_t t = 130; t <= 1630; t += 5) {
		int16_t jx = (int16_t)(600 + ((t & 8u) ? 140 : -140));
		int16_t jy = (int16_t)(-500 + ((t & 4u) ? -120 : 120));
		assert(jc2PadMouseStep(&st, true, 1, jx, jy, seq++, false,
				       false, t, 64, 0, &dx, &dy));
		assert(dx == 0 && dy == 0);
	}

	// Rightward (+X) and upward (+Y on pad) swipe moves +dx, -dy (down-pos).
	int32_t sum_x = 0;
	int32_t sum_y = 0;
	int16_t px = 600;
	int16_t py = -500;
	for (uint32_t t = 1635; t <= 1735; t += 5) {
		px = (int16_t)(px + 400);
		py = (int16_t)(py + 400);
		assert(jc2PadMouseStep(&st, true, 1, px, py, seq++, false,
				       false, t, 64, 0, &dx, &dy));
		sum_x += dx;
		sum_y += dy;
	}
	assert(sum_x > 200);
	assert(sum_y < -200);

	// Lower g_mDiv produces proportionally larger deltas for the same swipe.
	Jc2PadMouseState st_fast;
	jc2PadMouseReset(&st_fast);
	int32_t fast_x = 0;
	assert(jc2PadMouseStep(&st_fast, true, 1, 0, 0, 1, false, false, 100,
			       32, 0, &dx, &dy));
	assert(jc2PadMouseStep(&st_fast, true, 1, 0, 0, 2, false, false, 130,
			       32, 0, &dx, &dy));
	for (uint32_t i = 0; i < 20; i++) {
		assert(jc2PadMouseStep(
			&st_fast, true, 1, (int16_t)((i + 1) * 400), 0, 3 + i,
			false, false, 135 + i * 5, 32, 0, &dx, &dy));
		fast_x += dx;
	}
	assert(fast_x > sum_x + 150);
}

static void test_pad_mouse_click_damp_linger_and_coast(void)
{
	Jc2PadMouseState st;
	jc2PadMouseReset(&st);
	int16_t dx = 0;
	int16_t dy = 0;

	// Settle past 25 ms, then press click with 700-raw thumb squish: damped.
	assert(jc2PadMouseStep(&st, true, 1, 0, 0, 1, false, false, 100, 64, 0,
			       &dx, &dy));
	assert(jc2PadMouseStep(&st, true, 1, 0, 0, 2, false, false, 135, 64, 0,
			       &dx, &dy));
	assert(jc2PadMouseStep(&st, true, 1, 700, 0, 3, true, false, 140, 64, 0,
			       &dx, &dy));
	assert(dx == 0 && dy == 0);

	// Lift-off keeps surface linger alive for < 8000 ms, then drops at 8000 ms.
	assert(jc2PadMouseStep(&st, false, 1, 0, 0, 3, false, false, 200, 64, 0,
			       &dx, &dy));
	assert(jc2PadMouseStep(&st, false, 1, 0, 0, 3, false, false, 8199, 64,
			       0, &dx, &dy));
	assert(!jc2PadMouseStep(&st, false, 1, 0, 0, 3, false, false, 8200, 64,
				0, &dx, &dy));

	// Deliberate stick cancel terminates linger immediately.
	assert(jc2PadMouseStep(&st, true, 1, 0, 0, 4, false, false, 9000, 64, 0,
			       &dx, &dy));
	assert(!jc2PadMouseStep(&st, false, 1, 0, 0, 4, false, true, 9010, 64,
				0, &dx, &dy));

	// Fast flick with m_fric = 85 coasts after lift-off and decays to rest.
	jc2PadMouseReset(&st);
	assert(jc2PadMouseStep(&st, true, 1, -12000, 0, 1, false, false, 100,
			       64, 85, &dx, &dy));
	assert(jc2PadMouseStep(&st, true, 1, -12000, 0, 2, false, false, 130,
			       64, 85, &dx, &dy));
	for (uint32_t i = 0; i < 6; i++) {
		jc2PadMouseStep(&st, true, 1,
				(int16_t)(-12000 + (i + 1) * 3500), 0, 3 + i,
				false, false, 135 + i * 5, 64, 85, &dx, &dy);
	}
	int32_t coast_sum = 0;
	for (uint32_t t = 170; t <= 1200; t += 10) {
		jc2PadMouseStep(&st, false, 1, 0, 0, 9, false, false, t, 64, 85,
				&dx, &dy);
		coast_sum += dx;
	}
	assert(coast_sum > 20);
	assert(st.coast_vx == 0.0f && st.coast_vy == 0.0f);
}

struct MockBondStore {
	jc2_bond_t saved;
	int load_calls;
	int save_calls;
};

static bool mock_load_bond(jc2_bond_t *out, void *ctx)
{
	struct MockBondStore *s = (struct MockBondStore *)ctx;
	s->load_calls++;
	(void)out;
	return false;
}

static bool mock_save_bond(const jc2_bond_t *bond, void *ctx)
{
	struct MockBondStore *s = (struct MockBondStore *)ctx;
	s->save_calls++;
	s->saved = *bond;
	return true;
}

static void test_vendored_libjoycon2_integration(void)
{
	// Verify libjoycon2 mouse-mode Report 0x08 pins quiet 0x0C IMU across skips.
	static const uint8_t mac[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0xC0 };
	jc2_proto_state_t proto;
	jc2_proto_init(&proto, mac, NULL);
	uint8_t cmd03[16] = { 0x03, 0x91, 0x01, 0x0C, 0x00, 0x08, 0x00, 0x00,
			      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
	uint8_t rsp[JC2_CMD_RESP_MAX];
	jc2_cmd_effects_t eff;
	uint16_t rlen = jc2_proto_handle_cmd(&proto, JC2_SIDE_RIGHT, cmd03,
					     sizeof(cmd03), rsp, &eff);
	assert(rlen == 8u);

	jc2_input_t in;
	memset(&in, 0, sizeof(in));
	in.mouse_on_surface = true;
	in.mouse_dx = 12;
	in.mouse_dy = -8;
	in.accel_x = 1234;
	in.gyro_z = -5678;

	uint8_t rep[JC2_REPORT0708_SIZE];
	jc2_proto_build_report0708(&proto, JC2_SIDE_RIGHT, 0u, &in, 1000u, true,
				   rep);
	jc2_proto_build_report0708(&proto, JC2_SIDE_RIGHT, 1u, &in, 31000u,
				   true, rep);
	assert(rep[0] == 1u);
	assert(rep[4] == 0x07u);
	assert(jc2_read_s16_le(&rep[9]) == 12);
	assert(jc2_read_s16_le(&rep[11]) == -8);
	assert(rep[13] == 0x16u);
	assert(rep[15] == 0x1Eu);
	assert(rep[19] == 0x0Cu);

	// Verify Switch 2 captured BLE CCM key derivation + encrypt/decrypt.
	static const uint8_t ltk_be[16] = { 0xc1, 0x27, 0x80, 0x67, 0x1a, 0xfd,
					    0x29, 0xb8, 0x00, 0xe1, 0xdd, 0xc5,
					    0x19, 0xb4, 0xf0, 0x54 };
	static const uint8_t skdm[8] = { 0xf0, 0x24, 0x57, 0xb3,
					 0xa7, 0x56, 0x4c, 0x0b };
	static const uint8_t skds[8] = { 0x80, 0xb8, 0xb9, 0xb6,
					 0x10, 0x7b, 0x9b, 0x73 };
	static const uint8_t iv8[8] = { 0x27, 0x78, 0x26, 0x54,
					0xcd, 0x09, 0x87, 0xc8 };
	static const uint8_t f675_exp[5] = { 0xf2, 0xdb, 0x11, 0x88, 0xda };
	static const uint8_t start_enc_rsp[1] = { 0x06u };
	uint8_t ltk_le[16];
	uint8_t sk_be[16];
	uint8_t out_ct[5];
	uint8_t out_pt[1];
	for (int i = 0; i < 16; i++)
		ltk_le[i] = ltk_be[15 - i];
	jc2_ble_derive_sk(ltk_le, skdm, skds, sk_be);
	jc2_ble_ccm_encrypt(sk_be, iv8, 0ULL, false, 0x07u, start_enc_rsp, 1u,
			    out_ct);
	assert(memcmp(out_ct, f675_exp, sizeof(f675_exp)) == 0);
	assert(jc2_ble_ccm_decrypt(sk_be, iv8, 0ULL, false, 0x07u, out_ct,
				   sizeof(out_ct), out_pt));
	assert(out_pt[0] == 0x06u);

	// Verify caller-allocated jc2_device_t + vtable bond callbacks.
	MockBondStore store = {};
	jc2_device_t dev;
	jc2_config_t cfg;
	jc2_config_default(&cfg);
	cfg.cbs.load_bond = mock_load_bond;
	cfg.cbs.save_bond = mock_save_bond;
	cfg.user_ctx = &store;
	jc2_init(&dev, &cfg);
	assert(store.load_calls == 1);

	jc2_start(&dev, 100u);
	assert(jc2_is_started(&dev));
	jc2_start_pairing(&dev, true, 200u);
	jc2_poll(&dev, 300u);
	// pairing anew saves nothing until a console has paired
	assert(store.save_calls == 0);
	jc2_forget(&dev, 400u);
	jc2_poll(&dev, 500u);
	assert(store.save_calls == 1 && !store.saved.has_host);

	jc2_status_t st;
	jc2_get_status(&dev, &st);
	assert(st.started);
	assert(!st.has_ltk[0] && !st.has_ltk[1]);
}

// ---- live IMU (jc2_motion) ----

static const uint8_t CAPTURED_MOUSE_26[26] = {
	0x03, 0x14, 0x99, 0xA1, 0x00, 0x82, 0xF3, 0xD2, 0x01,
	0xE5, 0x22, 0x6F, 0x10, 0xB8, 0xBE, 0x0F, 0x8E, 0xC8,
	0x99, 0xFE, 0x9C, 0xF8, 0x56, 0xFF, 0x00, 0x04
};

static float quat_angle_deg(const float a[4], const float b[4])
{
	// angle of conj(a) * b; atan2 stays precise for tiny angles, where
	// acos of a float dot product does not
	double w = (double)a[0] * b[0] + (double)a[1] * b[1] +
		   (double)a[2] * b[2] + (double)a[3] * b[3];
	double x = (double)a[0] * b[1] - (double)a[1] * b[0] -
		   (double)a[2] * b[3] + (double)a[3] * b[2];
	double y = (double)a[0] * b[2] + (double)a[1] * b[3] -
		   (double)a[2] * b[0] - (double)a[3] * b[1];
	double z = (double)a[0] * b[3] - (double)a[1] * b[2] +
		   (double)a[2] * b[1] - (double)a[3] * b[0];
	return (float)(2.0 * atan2(sqrt(x * x + y * y + z * z), fabs(w)) *
		       180.0 / 3.14159265358979);
}

static void test_motion_format_and_roundtrip(void)
{
	// the captured libjoycon2 mouse-rail sample decodes to a unit
	// quaternion with its pivot the largest component, and |a| = 1 g
	float q[4], a[3];
	assert(jc2MotionDecode(CAPTURED_MOUSE_26, q, a));
	assert(fabsf(q[3]) >= fabsf(q[0]) && fabsf(q[3]) >= fabsf(q[1]) &&
	       fabsf(q[3]) >= fabsf(q[2]));
	float g = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
	assert(fabsf(g - 1.0f) < 0.03f);
	assert(a[0] > 0.95f);

	// encode -> decode keeps the orientation and the accel
	Jc2Motion m;
	jc2MotionReset(&m);
	m.q[0][0] = 0.3f;
	m.q[0][1] = -0.5f;
	m.q[0][2] = 0.7f;
	m.q[0][3] = 0.1f;
	float n = sqrtf(0.09f + 0.25f + 0.49f + 0.01f);
	for (int i = 0; i < 4; i++)
		m.q[0][i] /= n;
	const int16_t acc[3] = { 1000, -16384, 2000 };
	uint8_t blk[JC2_MOTION_LEN];
	jc2MotionEncode(&m, JC2_MOTION_RIGHT, acc, blk);
	assert(blk[0] == 2);
	assert(jc2MotionDecode(blk, q, a));
	assert(quat_angle_deg(q, m.q[0]) < 0.01f);
	// Switch frame X <- +y, Y <- -x, Z <- +z at 4096 = 1 g
	assert(fabsf(a[0] - (-1.0f)) < 1e-3f);
	assert(fabsf(a[1] - (-1000.0f / 16384.0f)) < 1e-3f);
	assert(fabsf(a[2] - (2000.0f / 16384.0f)) < 1e-3f);
	assert(blk[24] == 0x00 && blk[25] == 0x04);
}

static const bool NONE[JC2_MOTION_SIDES] = { false, false };
static const bool R_ONLY[JC2_MOTION_SIDES] = { true, false };
static const bool L_ONLY[JC2_MOTION_SIDES] = { false, true };

static void test_motion_integration_and_sides(void)
{
	// 90 deg/s about the SC2 z axis for 1 s, in 1 ms steps
	Jc2Motion m;
	jc2MotionReset(&m);
	const int16_t gyr[3] = { 0, 0, (int16_t)(90 * 16.384f) };
	uint32_t t = 1000u;
	for (int i = 0; i <= 1000; i++, t += 1000u)
		jc2MotionStep(&m, gyr, NONE, t);
	const float id[4] = { 1, 0, 0, 0 };
	float r = quat_angle_deg(m.q[JC2_MOTION_RIGHT], id);
	assert(fabsf(r - 90.0f) < 1.0f);
	// about +Z on both sides: Joy-Con 2 L and R share one frame
	assert(m.q[JC2_MOTION_RIGHT][3] > 0.6f);
	assert(m.q[JC2_MOTION_LEFT][3] > 0.6f);

	// a stall is not integrated as motion
	float before[4];
	memcpy(before, m.q[0], sizeof(before));
	jc2MotionStep(&m, gyr, NONE, t + 500000u);
	assert(quat_angle_deg(before, m.q[0]) < 0.01f);
}

// One side's mouse lock: hold, ease gravity to the pose, release cleanly,
// while the other side keeps reporting live motion.
static void check_side_lock(uint8_t side, const bool *lock)
{
	uint8_t other = side ^ 1u;
	Jc2Motion m;
	jc2MotionReset(&m);
	const int16_t still[3] = { 0, 0, 0 };
	const int16_t spin[3] = { 3000, -2000, 1500 };
	// held flat, face up: gravity on SC2 +z
	const int16_t flat[3] = { 0, 0, 16384 };
	uint32_t t = 1000u;
	jc2MotionStep(&m, still, NONE, t);

	// the right side's pose is the captured mouse-rail sample; the left
	// side's is the same gravity on the opposite X
	float q[4], a[3], aFirst[3], aMouse[3], qm[4];
	jc2MotionDecode(CAPTURED_MOUSE_26, qm, aMouse);
	if (side == JC2_MOTION_LEFT)
		aMouse[0] = -aMouse[0];
	// face up reads gravity on +Z on either Joy-Con
	float sideZ = 1.0f;
	float otherZ = 1.0f;

	// touch: orientation holds while the controller still turns, and the
	// reported gravity eases to the lying-on-its-side pose within 32 ms
	float held[4], otherStart[4];
	memcpy(held, m.q[side], sizeof(held));
	memcpy(otherStart, m.q[other], sizeof(otherStart));
	uint8_t blk[JC2_MOTION_LEN];
	t += 1000u;
	jc2MotionStep(&m, spin, lock, t);
	jc2MotionEncode(&m, side, flat, blk);
	jc2MotionDecode(blk, q, aFirst);
	// first frame: still mostly the live pose
	assert(aFirst[2] * sideZ > 0.9f);
	for (int i = 0; i < 40; i++) {
		t += 1000u;
		jc2MotionStep(&m, spin, lock, t);
	}
	assert(quat_angle_deg(held, m.q[side]) < 1e-3f);
	jc2MotionEncode(&m, side, flat, blk);
	jc2MotionDecode(blk, q, a);
	for (int i = 0; i < 3; i++)
		assert(fabsf(a[i] - aMouse[i]) < 1e-3f);
	// the other Joy-Con is not touched: it keeps moving and reports live
	assert(quat_angle_deg(otherStart, m.q[other]) > 1.0f);
	jc2MotionEncode(&m, other, flat, blk);
	jc2MotionDecode(blk, q, a);
	assert(a[2] * otherZ > 0.99f);

	// release: rotation resumes from the held orientation (no jump) and
	// gravity eases back
	t += 1000u;
	jc2MotionStep(&m, still, NONE, t);
	assert(quat_angle_deg(held, m.q[side]) < 1e-3f);
	jc2MotionEncode(&m, side, flat, blk);
	jc2MotionDecode(blk, q, a);
	// still close to the mouse pose one frame later
	assert(a[0] * aMouse[0] > 0.8f);
	for (int i = 0; i < 40; i++) {
		t += 1000u;
		jc2MotionStep(&m, still, NONE, t);
	}
	jc2MotionEncode(&m, side, flat, blk);
	jc2MotionDecode(blk, q, a);
	assert(fabsf(a[2] - sideZ) < 1e-3f && fabsf(a[0]) < 1e-3f);
}

static void test_motion_mouse_pose_lock(void)
{
	check_side_lock(JC2_MOTION_RIGHT, R_ONLY);
	check_side_lock(JC2_MOTION_LEFT, L_ONLY);

	// both pads as mice: both hold, each at its own pose
	Jc2Motion m;
	jc2MotionReset(&m);
	const int16_t spin[3] = { 3000, -2000, 1500 };
	const int16_t flat[3] = { 0, 0, 16384 };
	const bool both[JC2_MOTION_SIDES] = { true, true };
	uint32_t t = 1000u;
	jc2MotionStep(&m, spin, both, t);
	for (int i = 0; i < 40; i++) {
		t += 1000u;
		jc2MotionStep(&m, spin, both, t);
	}
	float q[4], aR[3], aL[3];
	uint8_t blk[JC2_MOTION_LEN];
	assert(m.q[JC2_MOTION_RIGHT][0] == 1.0f &&
	       m.q[JC2_MOTION_LEFT][0] == 1.0f);
	jc2MotionEncode(&m, JC2_MOTION_RIGHT, flat, blk);
	jc2MotionDecode(blk, q, aR);
	jc2MotionEncode(&m, JC2_MOTION_LEFT, flat, blk);
	jc2MotionDecode(blk, q, aL);
	assert(aR[0] > 0.95f && aL[0] < -0.95f);
}

// Input updates run faster than the BLE notifications, so each side gathers its
// mouse motion until its next report. The left side used to keep only the last
// update's delta (0 on most notifications): Joy-Con 2 L's mouse barely moved.
static void test_mouse_accumulates_per_side(void)
{
	static jc2_device_t dev;
	memset(&dev, 0, sizeof(dev));
	jc2_input_t in;
	memset(&in, 0, sizeof(in));
	in.mouse_l_on_surface = true;
	in.mouse_on_surface = true;
	for (int i = 0; i < 4; i++) {
		in.mouse_l_dx = (int16_t)(i == 3 ? 0 : 5);
		in.mouse_l_dy = -2;
		in.mouse_dx = 7;
		in.mouse_dy = 1;
		jc2_set_input(&dev, &in);
	}
	assert(dev.accum_mouse_l_dx == 15 && dev.accum_mouse_l_dy == -8);
	assert(dev.accum_mouse_dx == 28 && dev.accum_mouse_dy == 4);
	// lifting one side drops only that side's motion
	in.mouse_l_on_surface = false;
	jc2_set_input(&dev, &in);
	assert(dev.accum_mouse_l_dx == 0 && dev.accum_mouse_l_dy == 0);
	assert(dev.accum_mouse_dx == 35);
}

// Right trackpad -> Joy-Con 2 R's optical mouse fields, left trackpad ->
// Joy-Con 2 L's, in both report 0x07/0x08 and report 0x05.
static void test_mouse_routed_per_side(void)
{
	jc2_proto_state_t st;
	memset(&st, 0, sizeof(st));
	jc2_input_t in;
	memset(&in, 0, sizeof(in));
	uint8_t rep[JC2_REPORT0708_SIZE];
	uint8_t r05[JC2_REPORT05_SIZE];

	// left pad only
	in.mouse_l_on_surface = true;
	in.mouse_l_dx = -21;
	in.mouse_l_dy = 34;
	jc2_proto_build_report0708(&st, JC2_SIDE_LEFT, 0, &in, 1000u, true,
				   rep);
	jc2_proto_build_report0708(&st, JC2_SIDE_LEFT, 1, &in, 2250u, true,
				   rep);
	assert(rep[4] == 0x08u);
	assert(jc2_read_s16_le(&rep[9]) == -21);
	assert(jc2_read_s16_le(&rep[11]) == 34);
	assert(rep[13] == 0x16u);
	// without live motion the mouse capture stays on the quiet 0x0C rail
	assert(rep[14] == 0x1Eu && rep[15 + 3] == 0x0Cu);
	assert(memcmp(&rep[15 + 4], CAPTURED_MOUSE_26, 26) == 0);
	jc2_proto_build_report0708(&st, JC2_SIDE_RIGHT, 0, &in, 1000u, true,
				   rep);
	jc2_proto_build_report0708(&st, JC2_SIDE_RIGHT, 1, &in, 2250u, true,
				   rep);
	assert(jc2_read_s16_le(&rep[9]) == 0 && jc2_read_s16_le(&rep[11]) == 0);
	assert(rep[13] == 0xFFu);
	jc2_proto_build_report05(JC2_SIDE_LEFT, 1, &in, r05);
	assert(jc2_read_s16_le(&r05[JC2_OFF05_MOUSE_X]) == -21);
	assert(jc2_read_s16_le(&r05[JC2_OFF05_MOUSE_Y]) == 34);
	assert(r05[JC2_OFF05_MOUSE_SURFACE] == 0x16u);
	assert(r05[JC2_OFF05_MOUSE_LIFT] == JC2_SURFACE_LIFT_ON);
	jc2_proto_build_report05(JC2_SIDE_RIGHT, 1, &in, r05);
	assert(r05[JC2_OFF05_MOUSE_SURFACE] == 0x00u);
	assert(r05[JC2_OFF05_MOUSE_LIFT] == JC2_SURFACE_LIFT_AIR);

	// both pads at once, each with its own motion
	in.mouse_on_surface = true;
	in.mouse_dx = 7;
	in.mouse_dy = -3;
	jc2_proto_build_report0708(&st, JC2_SIDE_RIGHT, 2, &in, 3500u, true,
				   rep);
	assert(jc2_read_s16_le(&rep[9]) == 7 &&
	       jc2_read_s16_le(&rep[11]) == -3);
	assert(rep[13] == 0x16u);
	jc2_proto_build_report0708(&st, JC2_SIDE_LEFT, 2, &in, 3500u, true,
				   rep);
	assert(jc2_read_s16_le(&rep[9]) == -21 &&
	       jc2_read_s16_le(&rep[11]) == 34);
	jc2_proto_build_report05(JC2_SIDE_RIGHT, 2, &in, r05);
	assert(jc2_read_s16_le(&r05[JC2_OFF05_MOUSE_X]) == 7);
	jc2_proto_build_report05(JC2_SIDE_LEFT, 2, &in, r05);
	assert(jc2_read_s16_le(&r05[JC2_OFF05_MOUSE_X]) == -21);
}

static void test_report0708_carries_live_motion(void)
{
	jc2_device_t dev;
	jc2_config_t cfg;
	jc2_config_default(&cfg);
	jc2_init(&dev, &cfg);
	jc2_proto_state_t &st = dev.proto;
	jc2_input_t in;
	memset(&in, 0, sizeof(in));
	in.motion_live = true;
	for (int i = 0; i < 26; i++) {
		in.motion0c[JC2_SIDE_RIGHT][i] = (uint8_t)(0xA0 + i);
		in.motion0c[JC2_SIDE_LEFT][i] = (uint8_t)(0x10 + i);
	}
	uint8_t rep[JC2_REPORT0708_SIZE];
	jc2_proto_build_report0708(&st, JC2_SIDE_RIGHT, 0, &in, 1000u, true,
				   rep);
	// a long gap would pick a 36-byte capture; live samples stay 0x0C
	jc2_proto_build_report0708(&st, JC2_SIDE_RIGHT, 1, &in, 40000u, true,
				   rep);
	assert(rep[15] == 0x1E && rep[16 + 3] == 0x0C);
	assert(memcmp(&rep[16 + 4], in.motion0c[JC2_SIDE_RIGHT], 26) == 0);
	jc2_proto_build_report0708(&st, JC2_SIDE_LEFT, 0, &in, 1000u, true,
				   rep);
	jc2_proto_build_report0708(&st, JC2_SIDE_LEFT, 1, &in, 2250u, true,
				   rep);
	assert(rep[14] == 0x1E && rep[15 + 3] == 0x0C);
	assert(memcmp(&rep[15 + 4], in.motion0c[JC2_SIDE_LEFT], 26) == 0);
	// without live motion the captured mouse sample is kept
	in.motion_live = false;
	in.mouse_on_surface = true;
	jc2_proto_build_report0708(&st, JC2_SIDE_RIGHT, 2, &in, 3500u, true,
				   rep);
	assert(memcmp(&rep[16 + 4], CAPTURED_MOUSE_26, 26) == 0);
}

// ---- HD Rumble 2 (jc2_rumble) ----

static void put_frame(uint8_t *f, unsigned lf, unsigned la, unsigned hf,
		      unsigned ha)
{
	uint64_t w = (uint64_t)lf | ((uint64_t)la << 10) |
		     ((uint64_t)hf << 20) | ((uint64_t)ha << 30);
	for (int i = 0; i < 5; i++)
		f[i] = (uint8_t)(w >> (8 * i));
}

static void test_rumble_decode(void)
{
	// joy2-protocol's code for 160 Hz is 1 + 96 * log2(16) = 385
	assert(jc2RumbleCodeToHz(385) == 160);
	assert(jc2RumbleCodeToHz(481) == 320);
	assert(jc2RumbleCodeToHz(1) == 40); // clamped like the encoder
	assert(jc2RumbleCodeToHz(1023) == 1252);

	// 0x0012 write: flag byte, then the LRA block; peak per band across
	// the three frames, with that frame's frequency
	uint8_t pkt[42];
	memset(pkt, 0, sizeof(pkt));
	pkt[1] = 0x53;
	put_frame(&pkt[2], 385, 100, 481, 50);
	put_frame(&pkt[7], 300, 256, 481, 20);
	put_frame(&pkt[12], 385, 8, 600, 512);
	Jc2RumbleBands b;
	assert(jc2RumbleDecode(pkt, sizeof(pkt), &b));
	assert(b.lowAmp == 256u * 65535u / JC2_RUMBLE_AMP_FULL);
	assert(b.lowHz == jc2RumbleCodeToHz(300));
	assert(b.highAmp == 65535u);
	assert(b.highHz == jc2RumbleCodeToHz(600));

	// fade-out dither below the gate is silence
	memset(pkt, 0, sizeof(pkt));
	pkt[1] = 0x54;
	put_frame(&pkt[2], 385, 5, 481, 8);
	assert(jc2RumbleDecode(pkt, sizeof(pkt), &b));
	assert(!b.lowAmp && !b.highAmp && !b.lowHz && !b.highHz);

	// a silent block stops whatever its frames say
	pkt[1] = 0x15;
	put_frame(&pkt[2], 385, 400, 481, 400);
	assert(jc2RumbleDecode(pkt, sizeof(pkt), &b));
	assert(!b.lowAmp && !b.highAmp);

	// 17-byte 0x0016 prefix, and a bare block
	uint8_t pre[17] = { 0x00, 0x51 };
	put_frame(&pre[2], 385, 600, 0, 0);
	assert(jc2RumbleDecode(pre, sizeof(pre), &b) && b.lowAmp == 65535u &&
	       b.lowHz == 160 && !b.highAmp);
	assert(jc2RumbleDecode(pre + 1, 16, &b) && b.lowAmp == 65535u);

	// not a rumble block
	uint8_t junk[20] = { 0x0A, 0x91, 0x01, 0x08 };
	assert(!jc2RumbleDecode(junk, sizeof(junk), &b));
	assert(!jc2RumbleDecode(pre, 10, &b));
	assert(!jc2RumbleDecode(NULL, 0, &b));
}

// Sticks are packed against the calibration the emulation serves (SPI
// 0x130A8): rest = center, full deflection = center + max / center - min,
// so the console sees the whole range only at the end of the stick.
static void test_stick_calibrated_range(void)
{
	struct {
		uint8_t side;
		uint16_t c[2], mx[2], mn[2];
	} cal[2] = {
		{ JC2_SIDE_RIGHT,
		  { 1981, 2020 },
		  { 1171, 1178 },
		  { 1208, 1219 } },
		{ JC2_SIDE_LEFT,
		  { 2034, 1995 },
		  { 1233, 1208 },
		  { 1176, 1194 } },
	};
	for (int k = 0; k < 2; k++) {
		uint8_t s = cal[k].side;
		const int16_t vals[] = { 0, 32767, -32768, 16384 };
		for (int v = 0; v < 4; v++) {
			jc2_input_t in;
			memset(&in, 0, sizeof(in));
			if (s == JC2_SIDE_RIGHT) {
				in.rx = vals[v];
				in.ry = vals[(v + 1) & 3];
			} else {
				in.lx = vals[v];
				in.ly = vals[(v + 1) & 3];
			}
			int32_t want[2];
			for (int a = 0; a < 2; a++) {
				int16_t x = vals[(v + a) & 3];
				want[a] = x == 0 ? cal[k].c[a] :
					  x == 32767 ?
						   cal[k].c[a] + cal[k].mx[a] :
					  x == -32768 ?
						   cal[k].c[a] - cal[k].mn[a] :
						   cal[k].c[a] + (cal[k].mx[a] +
								  1) / 2;
			}
			jc2_proto_state_t st;
			memset(&st, 0, sizeof(st));
			uint8_t rep[JC2_REPORT0708_SIZE];
			jc2_proto_build_report0708(&st, s, 0, &in, 1000u, true,
						   rep);
			uint16_t x12, y12;
			jc2_unpack_stick(&rep[5], &x12, &y12);
			assert(abs((int)x12 - want[0]) <= 1);
			assert(abs((int)y12 - want[1]) <= 1);
			uint8_t r05[JC2_REPORT05_SIZE];
			jc2_proto_build_report05(s, 1, &in, r05);
			jc2_unpack_stick(&r05[s == JC2_SIDE_RIGHT ?
						      JC2_OFF05_RIGHT_STICK :
						      JC2_OFF05_LEFT_STICK],
					 &x12, &y12);
			assert(abs((int)x12 - want[0]) <= 1);
			assert(abs((int)y12 - want[1]) <= 1);
		}
	}
}

int main(void)
{
	test_mode_constants();
	test_input_mapping_buttons_and_chords();
	test_back_buttons_to_rail_sl_sr();
	test_qam_select_chord();
	test_digital_trigger_point();
	test_mode14_uses_remap_table();
	test_input_mapping_imu_sticks_and_battery();
	test_pad_mouse_settle_deadband_and_scale();
	test_pad_mouse_click_damp_linger_and_coast();
	test_vendored_libjoycon2_integration();
	test_motion_format_and_roundtrip();
	test_motion_integration_and_sides();
	test_motion_mouse_pose_lock();
	test_mouse_routed_per_side();
	test_mouse_accumulates_per_side();
	test_report0708_carries_live_motion();
	test_rumble_decode();
	test_stick_calibrated_range();
	printf("PASS: OpenPuck Joy-Con 2 host tests (17/17 suites)\n");
	return 0;
}
