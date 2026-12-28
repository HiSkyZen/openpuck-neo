// sc2_input.cpp -- see sc2_input.h
#pragma GCC optimize("O2")

#include "sc2_input.h"
#include "binds.h" // CHORD_NONE
#include "binds_fw.h"
#include "bonds.h"
#include "btnmap.h"
#include "config.h"
#include "haptics.h"
#include "host_sleep.h"
#include "ns2_wake.h"
#include "rf_link.h"
#include "sc2_frame.h"
#include <Arduino.h>
#include <string.h>

#define POWER_OFF_HOLD_MS 2000u
// F1 replies in a row that must show the same shortcut
#define CHORD_REPLIES 12u

// Per slot throughout: the poll cycles through the controllers, and a shared timer or counter would be reset by
// every other controller's report.
static uint8_t s_lastRid[NSLOT]; // 0 = none yet
static uint8_t s_lastSeq[NSLOT];

bool sc2ReportFresh(uint8_t slot, const uint8_t *rep)
{
	if (slot >= NSLOT)
		return false;
	// a change of report id is new input too
	const bool fresh = rep[0] != s_lastRid[slot] ||
			   rep[1] != s_lastSeq[slot];
	s_lastRid[slot] = rep[0];
	s_lastSeq[slot] = rep[1];
	return fresh;
}

// Steam + Y held 2 s turns this controller off, once per hold. Timed, as the poll rate varies.
static bool powerOffChord(uint8_t slot, uint32_t raw)
{
	static unsigned long sinceMs[NSLOT];
	static bool holding[NSLOT], fired[NSLOT];
	if ((raw & (TB_STEAM | TB_Y)) != (TB_STEAM | TB_Y)) {
		holding[slot] = fired[slot] = false;
		return false;
	}
	if (!holding[slot]) {
		holding[slot] = true;
		sinceMs[slot] = millis();
	} else if (!fired[slot] &&
		   (uint32_t)(millis() - sinceMs[slot]) >= POWER_OFF_HOLD_MS) {
		fired[slot] = true;
		hapticSendShutdown(slot);
	}
	return true;
}

void sc2InputReport(uint8_t slot, const uint8_t *rep, uint8_t len)
{
	if (slot >= NSLOT)
		return;
	PuckInput &in = g_in[slot];
	const uint32_t raw = btnsOf(rep);
	// The binds (binds.h) replace a bound source's bit here, before anything reads it. With all four back
	// buttons held the word passes through, so the chords below see the real buttons.
	uint32_t buttons = bindsFilter(slot, raw);
	// Steam mode forwards the raw report and Steam owns that button; elsewhere the host must not see the chord
	if (powerOffChord(slot, raw) && g_usbMode != MODE_STEAM)
		buttons &= ~(uint32_t)(TB_STEAM | TB_Y);
	in.buttons = buttons;
	sc2DecodeInput(slot, rep, len, &in);
	in.lt = trigInput(in.lt);
	in.rt = trigInput(in.rt);
}

void sc2StatusReport(uint8_t slot, const uint8_t *rep, uint8_t len)
{
	if (slot >= NSLOT || len < 3)
		return;
	if (rep[0] == SC2_REP_BATTERY) {
		// EChargeState, then percent
		g_batteryState[slot] = rep[1];
		g_battery[slot] = rep[2];
	} else if (rep[0] == SC2_REP_EVENT) {
		// [channel][event] (PROTOCOL.md section 9.1)
		pcmDiagEvent(slot, rep[2]);
	}
}

bool sc2SteamChord(uint32_t b)
{
	if (!(b & TB_A))
		return false;
	// The Bluetooth modes play on a console, away from the panel: all four back buttons + A reaches Steam mode
	// there whatever the shortcut settings are (shortcutModeTask lets it through too).
	if (modeIsNs2Ble(g_usbMode) && (b & CHORD_BACK4) == CHORD_BACK4)
		return true;
	return shortcutHeld(b) && !(b & TB_MENU);
}

// The mode the held shortcut asks for, or 0xFF.
static uint8_t chordMode(uint32_t b)
{
	if (sc2SteamChord(b))
		return MODE_STEAM;
	if (!shortcutHeld(b) || (b & TB_MENU))
		return 0xFF;
	uint8_t want = 0xFF;
	if (b & TB_B)
		want = g_chordBtn[0];
	else if (b & TB_X)
		want = g_chordBtn[1];
	else if (b & TB_Y)
		want = g_chordBtn[2];
	else if (b & TB_DLF)
		want = g_chordDpad[CHD_LEFT];
	else if (b & TB_DUP)
		want = g_chordDpad[CHD_UP];
	else if (b & TB_DDN)
		want = g_chordDpad[CHD_DOWN];
	else if (b & TB_DRT)
		want = g_chordDpad[CHD_RIGHT];
	return want == CHORD_NONE ? 0xFF : want;
}

static void touchpadToggle(uint8_t slot, uint32_t b)
{
	static bool latched[NSLOT];
	const bool held = shortcutTouchpadToggleEnabled() &&
			  shortcutModifierHeld(b) &&
			  (b & (TB_LPADC | TB_RPADC));
	if (held && !latched[slot]) {
		g_touchpadDisabled = !g_touchpadDisabled;
		const uint16_t amp = g_touchpadDisabled ? 0x2000 : 0x6000;
		hapticSteamRumble(amp, amp, slot);
	}
	latched[slot] = held;
}

static void modeShortcut(uint8_t slot, uint32_t b)
{
	static uint8_t last[NSLOT], count[NSLOT];
	const uint8_t want = chordMode(b);
	if (want == 0xFF) {
		count[slot] = 0;
	} else if (!count[slot] || want != last[slot]) {
		last[slot] = want;
		count[slot] = 1;
	} else if (count[slot] < CHORD_REPLIES &&
		   ++count[slot] == CHORD_REPLIES) {
		shortcutModeRequest(want, slot);
	}
}

void sc2InputActions(uint8_t slot)
{
	if (slot >= NSLOT)
		return;
	const uint32_t b = g_in[slot].buttons;
	captureFeedbackChord(slot, b);
	touchpadToggle(slot, b);
	modeShortcut(slot, b);
	if (ns2WakeInput(slot, b, millis()))
		hapticShortcutFeedback(slot, 1, true);
	// a profile gesture may use one of these buttons: held together they are the console wake
	if (ns2WakeHolds(slot))
		return;
	const uint8_t profile = btnmapGesture(slot, b, millis(), hostAsleep());
	// the controller that did it buzzes the profile number (its own setting, not the shortcuts' feedback one)
	if (profile && g_gesturePulse)
		hapticShortcutFeedback(slot, profile, true);
}

void sc2InputDrop(uint8_t slot)
{
	if (slot >= NSLOT)
		return;
	memset(&g_in[slot], 0, sizeof g_in[slot]);
	tritonTimestamp47Reset(slot);
	s_lastRid[slot] = 0;
}
