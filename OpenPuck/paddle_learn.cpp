// paddle_learn.cpp -- see paddle_learn.h. Ported from caden PR #333's paddle_profiles.cpp assign
// mode, re-targeted onto this tree's consolidated mapping engine: a binding is written with
// btnmapSetActivePaddle() into the active profile of the map kind the mode runs
// (btnmapRunningKind), never into a separate paddle-only store, and the live map is refreshed with
// applyActiveType().
//
// Runs in loop context only (the radio paths' decode and loop()), never on usbd/ISR, so no locking.
#include "paddle_learn.h"
#include "btnmap.h"
#include "config.h"
#include "triton.h"
#include "haptics.h"
#include "host_sleep.h"
#include "sc2_input.h" // sc2SteamChord()
#include <Arduino.h>
#include <string.h>

// how long the enter/exit chord must be held before it fires
#define PL_CHORD_STABLE_MS 40u
// assign mode closes itself after this long without input
#define PL_LEARN_TIMEOUT_MS 30000u
// analog trigger pull (of 255) that counts as a trigger tap in assign mode
#define PL_TRIG_ON 200

// Paddle target codes, in the remap target space (remap.h): 0 none, 1-4 A/B/X/Y, 5-8 LB/RB/L3/R3,
// 9 Select-side, 10 Start-side, 11 Steam, 12-15 D-pad, 16 PS touchpad click, 18 Capture / Share,
// 19/20 LT/RT, 27 GameChat / C, 28/29 GameCube Z / ZL.
#define CODE_OFF 0
#define CODE_SELECT 9
#define CODE_START 10
#define CODE_HOME 11
#define CODE_LT 19
#define CODE_RT 20
#define CODE_NONE 0xFF // not assignable in this map kind

// back[] index order: L4 (upper-left), R4 (upper-right), L5 (lower-left), R5 (lower-right)
static const uint32_t PADDLE_BIT[4] = { TB_L4, TB_R4, TB_L5, TB_R5 };

// Virtual bits for trigger pulls: bits 30/31 are PS-only virtual targets the controller never sets;
// here they only mark the triggers inside the learn accumulator, never in g_in.
#define VB_LT 0x40000000u
#define VB_RT 0x80000000u

// Every physical input that can be a paddle or a paddle's target.
#define LEARN_MASK                                                        \
	(TB_A | TB_B | TB_X | TB_Y | TB_QAM | TB_R3 | TB_VIEW | TB_RB |   \
	 TB_DDN | TB_DRT | TB_DLF | TB_DUP | TB_MENU | TB_L3 | TB_STEAM | \
	 TB_LB | CHORD_BACK4 | VB_LT | VB_RT)

static uint8_t s_learnSlot = 0xFF; // controller in assign mode (one at a time)
static bool s_learnWaitRelease =
	false; // ignore input until everything is let go
static uint32_t s_learnAcc =
	0; // everything pressed since the last all-released moment
static uint8_t s_learnPaddle = 0xFF; // selected paddle (0..3) awaiting a target
static unsigned long s_learnLastMs = 0;

// the enter/exit chord, per slot: held-stable for PL_CHORD_STABLE_MS, fired once per hold
static bool s_chord[NSLOT];
static unsigned long s_chordSince[NSLOT];
static bool s_chordFired[NSLOT];

static void learnEnter(uint8_t slot)
{
	s_learnSlot = slot;
	s_learnWaitRelease = true;
	s_learnAcc = 0;
	s_learnPaddle = 0xFF;
	s_learnLastMs = millis();
	hapticShortcutFeedback(slot, 1, true);
}

static void learnExit()
{
	if (s_learnSlot < NSLOT)
		hapticShortcutFeedback(s_learnSlot, 1, true);
	s_learnSlot = 0xFF;
	s_learnPaddle = 0xFF;
	s_learnAcc = 0;
}

// The remap target a physical input stands for in a map kind (btnmap.h), or CODE_NONE.
static uint8_t codeForBit(uint32_t bit, uint8_t kind)
{
	// a GameCube controller's shoulders are Z and ZL and its Select-side button Capture, as in the
	// factory map
	if (kind == BM_GC) {
		if (bit == TB_LB)
			return REMAP_CODE_GC_ZL;
		if (bit == TB_RB)
			return REMAP_CODE_GC_Z;
		if (bit == TB_MENU)
			return REMAP_CODE_CAPTURE;
	}
	switch (bit) {
	case TB_A:
		return 1;
	case TB_B:
		return 2;
	case TB_X:
		return 3;
	case TB_Y:
		return 4;
	case TB_LB:
		return 5;
	case TB_RB:
		return 6;
	case TB_L3:
		return 7;
	case TB_R3:
		return 8;
	case TB_MENU: // Select-side button (triton.h names TB_VIEW/TB_MENU backwards)
		return CODE_SELECT;
	case TB_VIEW: // Start-side button
		return CODE_START;
	case TB_STEAM:
		return CODE_HOME;
	case TB_DUP:
		return 12;
	case TB_DDN:
		return 13;
	case TB_DLF:
		return 14;
	case TB_DRT:
		return 15;
	case VB_LT:
		return CODE_LT;
	case VB_RT:
		return CODE_RT;
	case TB_QAM:
		// the "..." button stands in for the target controller's extra button
		if (kind == ET_SWITCH || kind == BM_XBSX)
			return REMAP_CODE_CAPTURE;
		if (kind == BM_JC2 || kind == BM_GC)
			return REMAP_CODE_JC2_CHAT;
		if (kind == ET_DS4 || kind == ET_DS5)
			return REMAP_CODE_TOUCHPAD;
		return CODE_NONE; // Xbox 360 has no extra button
	default:
		return CODE_NONE;
	}
}

static inline bool oneBit(uint32_t v)
{
	return v && !(v & (v - 1));
}

// Write one paddle binding into the running kind's active profile and refresh the live map. False
// when the kind does not offer the target.
static bool learnAssign(uint8_t paddle, uint8_t code)
{
	if (!btnmapSetActivePaddle(btnmapRunningKind(), paddle, code))
		return false;
	applyActiveType();
	return true;
}

// The Pro Controller 2 modes press GL / GR from two sources of their own setting, ahead of the map: a
// binding stored for such a paddle would do nothing.
static bool paddleIsNativeGlGr(uint8_t paddle)
{
	const uint8_t source = (uint8_t)(RS_L4 + paddle);
	return modeIsPro2(g_usbMode) && g_jc2Set[J2_PRO2_GLGR] &&
	       (g_jc2Set[J2_PRO2_GL_SRC] == source ||
		g_jc2Set[J2_PRO2_GR_SRC] == source);
}

// One tap (everything pressed between two all-released moments) in assign mode.
static void learnTap(uint8_t slot, uint32_t acc)
{
	uint32_t paddles = acc & CHORD_BACK4, others = acc & ~CHORD_BACK4;
	if (oneBit(paddles) && !others) {
		uint8_t p = 0;
		while (PADDLE_BIT[p] != paddles)
			p++;
		if (paddleIsNativeGlGr(p))
			return;
		if (p == s_learnPaddle) { // same paddle twice -> paddle off
			learnAssign(p, CODE_OFF);
			s_learnPaddle = 0xFF;
			hapticShortcutFeedback(slot, 3, true);
		} else {
			s_learnPaddle = p;
			hapticShortcutFeedback(slot, 1, true);
		}
		return;
	}
	if (!paddles && oneBit(others) && s_learnPaddle < 4) {
		uint8_t code = codeForBit(others, btnmapRunningKind());
		if (code != CODE_NONE && learnAssign(s_learnPaddle, code)) {
			s_learnPaddle = 0xFF;
			hapticShortcutFeedback(slot, 2, true);
		}
	}
	// anything else (several buttons at once, a target with no paddle selected) is ignored
}

void paddleLearnOnInput(uint8_t slot, uint32_t raw, uint8_t *rep)
{
	if (slot >= NSLOT)
		return;
	// Steam / Lizard / DirectInput / SInput have no profiles: hands off
	if (btnmapRunningKind() == ET_NONE) {
		s_learnSlot = 0xFF;
		return;
	}
	const unsigned long now = millis();

	// ---- enter/exit chord: modifier + the Start-side button, held stable (runs in assign mode
	// too, so the same chord closes it) ----
	const bool chord = shortcutModifierHeld(raw) && (raw & TB_VIEW);
	if (chord != s_chord[slot]) {
		s_chord[slot] = chord;
		s_chordSince[slot] = now;
		s_chordFired[slot] = false;
	} else if (chord && !s_chordFired[slot] &&
		   now - s_chordSince[slot] >= PL_CHORD_STABLE_MS &&
		   !hostAsleep()) {
		s_chordFired[slot] = true;
		if (s_learnSlot == slot)
			learnExit();
		else if (s_learnSlot >= NSLOT)
			learnEnter(slot);
	}

	if (s_learnSlot != slot)
		return;

	// the way back to Steam mode is the only exit of the modes without a panel, so it works here too
	if (sc2SteamChord(raw)) {
		learnExit();
		return;
	}

	// ---- assign mode: watch taps, send the host nothing ----
	uint32_t pressed = raw & LEARN_MASK;
	const PuckInput &in = g_in[slot];
	if (in.lt >= PL_TRIG_ON || (raw & TB_L2))
		pressed |= VB_LT;
	if (in.rt >= PL_TRIG_ON || (raw & TB_R2))
		pressed |= VB_RT;
	pressed &= LEARN_MASK;
	if (pressed)
		s_learnLastMs = now;
	if (s_learnWaitRelease) {
		if (!pressed)
			s_learnWaitRelease = false;
	} else if (shortcutModifierHeld(raw)) {
		// a modifier chord is never a tap; let it go first
		s_learnAcc = 0;
		s_learnWaitRelease = true;
	} else if (pressed) {
		s_learnAcc |= pressed;
	} else if (s_learnAcc) {
		learnTap(slot, s_learnAcc);
		s_learnAcc = 0;
	}
	g_in[slot].buttons = 0;
	g_in[slot].lt = 0;
	g_in[slot].rt = 0;
	// buttons rep[2..5] and the analog triggers rep[6..9], for the push-style modes
	if (rep)
		memset(rep + 2, 0, 8);
}

void paddleLearnTask(uint32_t now)
{
	if (s_learnSlot < NSLOT && now - s_learnLastMs >= PL_LEARN_TIMEOUT_MS)
		learnExit();
}
