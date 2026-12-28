"""What the puck does with a controller report (sc2_input.cpp), compiled whole with sc2_frame.cpp / triton.cpp.

The same code runs on the ESB path and in the Bluetooth modes (14, 17, 27), so each rule is checked per mode:
trigger range, Steam + Y power-off, mode shortcuts and the Bluetooth modes' fixed way back to Steam, touchpad
toggle, profile gesture, report freshness. Both radio paths must really go through it (checked at the end).

  python3 tests/sc2_input/run.py
"""
import re
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
fw = R / "OpenPuck"

src = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "binds.h"
#include "binds_fw.h"
#include "btnmap.h"
#include "config.h"
#include "haptics.h"
#include "rf_link.h"
#include "sc2_frame.h"
#include "sc2_input.h"
#include <Adafruit_TinyUSB.h>

FakeUsb USBDevice;
static uint32_t now = 1000;
uint32_t millis() { return now; }

uint8_t g_usbMode, g_shortcutFlags = SHORTCUT_ENABLED;
uint8_t g_trigInner = 0, g_trigOuter = 100;
uint8_t g_chordBtn[3], g_chordDpad[4];
uint8_t g_gestureMod = GESTURE_MOD_FOLLOW, g_gesturePulse = 1, g_qamSelect;
uint32_t g_gestureMask, g_paddlePark[4];
bool g_touchpadDisabled;
volatile uint8_t g_battery[NSLOT], g_batteryState[NSLOT];

static std::vector<int> offs, modes, pulses, rumbles, pcm;
static int gestureSuspended = -1;
static uint8_t gestureResult;
uint32_t bindsFilter(uint8_t, uint32_t raw) { return raw; }
void hapticSendShutdown(uint8_t slot) { offs.push_back(slot); }
bool hapticSteamRumble(uint16_t lo, uint16_t, uint8_t)
{
	rumbles.push_back(lo);
	return true;
}
void hapticShortcutFeedback(uint8_t slot, uint8_t n, bool force)
{
	assert(force);
	pulses.push_back(slot * 10 + n);
}
void captureFeedbackChord(uint8_t, uint32_t) {}
void shortcutModeRequest(uint8_t mode, uint8_t slot)
{
	assert(slot < NSLOT);
	modes.push_back(mode);
}
uint8_t btnmapGesture(uint8_t, uint32_t, uint32_t, bool suspended)
{
	gestureSuspended = suspended;
	return gestureResult;
}
static bool wakeHolds, wakeFires;
bool ns2WakeInput(uint8_t, uint32_t, uint32_t) { return wakeFires; }
bool ns2WakeHolds(uint8_t) { return wakeHolds; }
void pcmDiagEvent(int, uint8_t event) { pcm.push_back(event); }

static uint8_t seq;
static void put(uint8_t slot, uint32_t b, uint16_t lt = 0, uint16_t rt = 0)
{
	uint8_t r[46] = { 0x45, ++seq };
	for (int i = 0; i < 4; i++)
		r[2 + i] = (uint8_t)(b >> 8 * i);
	r[6] = (uint8_t)lt;
	r[7] = (uint8_t)(lt >> 8);
	r[8] = (uint8_t)rt;
	r[9] = (uint8_t)(rt >> 8);
	sc2InputReport(slot, r, sizeof r);
}
static void reply(uint8_t slot, uint32_t b, int n = 1)
{
	while (n--) {
		put(slot, b);
		sc2InputActions(slot);
	}
}
static bool ble(uint8_t m) { return m == 14 || m == 17 || m == 27; }

static void triggers()
{
	for (int m = 0; m <= MODE_MAX; m++) {
		g_usbMode = (uint8_t)m;
		const bool raw = m == MODE_DINPUT || m == MODE_SINPUT;
		for (int v = 0; v < 256; v++) {
			g_trigInner = 0;
			g_trigOuter = 100;
			put(0, 0, (uint16_t)(v << 7), (uint16_t)((255 - v) << 7));
			assert(g_in[0].lt == v && g_in[0].rt == 255 - v);
			g_trigInner = 10;
			g_trigOuter = 90;
			put(0, 0, (uint16_t)(v << 7), 0);
			// 10 % = 25, 90 % = 229; applied twice it would start near 45
			const int want = raw	  ? v :
					 v <= 25  ? 0 :
					 v >= 229 ? 255 :
						    (v - 25) * 255 / (229 - 25);
			assert(abs(g_in[0].lt - want) <= 1);
		}
	}
	g_trigInner = 0;
	g_trigOuter = 100;
}

static void powerOff(uint8_t m)
{
	g_usbMode = m;
	const uint32_t off = TB_STEAM | TB_Y;
	// 0 is a valid start time, and the clock may wrap during the hold
	for (uint32_t start : { 0u, 5000u, 0xFFFFFC00u }) {
		offs.clear();
		now = start;
		for (int t = 0; t < 3000; t += 4, now += 4) {
			put(2, off | TB_LB);
			put(1, TB_Y); // the other controller resets nothing
			assert(offs.size() == (t >= 2000 ? 1u : 0u));
			const uint32_t left = g_in[2].buttons;
			assert(left == (m == MODE_STEAM ? off | TB_LB : TB_LB));
			assert(g_in[1].buttons == TB_Y);
		}
		assert(offs[0] == 2);
		put(2, 0);
		put(2, off);
		now += 1999;
		put(2, off);
		assert(offs.size() == 1);
		now += 1;
		put(2, off);
		assert(offs.size() == 2);
		put(2, 0);
	}
}

static void shortcuts(uint8_t m)
{
	g_usbMode = m;
	g_chordBtn[0] = 1;
	g_chordBtn[1] = 2;
	g_chordBtn[2] = 3;
	g_chordDpad[CHD_LEFT] = 5;
	g_chordDpad[CHD_UP] = 6;
	g_chordDpad[CHD_RIGHT] = 8;
	g_chordDpad[CHD_DOWN] = CHORD_NONE;
	const struct { uint32_t b; int mode; } k[] = {
		{ TB_A, MODE_STEAM }, { TB_B, 1 },   { TB_X, 2 },   { TB_Y, 3 },
		{ TB_DLF, 5 },	      { TB_DUP, 6 }, { TB_DRT, 8 }, { TB_DDN, -1 },
	};
	for (uint8_t flags : { (uint8_t)SHORTCUT_ENABLED,
			       (uint8_t)(SHORTCUT_ENABLED | SHORTCUT_QAM),
			       (uint8_t)0, (uint8_t)SHORTCUT_QAM }) {
		g_shortcutFlags = flags;
		const uint32_t mod = flags & SHORTCUT_QAM ? TB_QAM : CHORD_BACK4;
		for (auto &t : k) {
			const bool escape = ble(m) && t.b == TB_A &&
					    mod == CHORD_BACK4;
			const bool on = (flags & SHORTCUT_ENABLED) || escape;
			modes.clear();
			reply(0, mod | t.b, 11);
			assert(modes.empty());
			reply(0, mod | t.b, 30); // once per hold
			assert(modes.size() == (on && t.mode >= 0 ? 1u : 0u));
			assert(modes.empty() || modes[0] == t.mode);
			reply(0, 0);
		}
		// the way back needs neither the shortcuts nor their modifier
		modes.clear();
		reply(0, CHORD_BACK4 | TB_A, 12);
		const bool any = ble(m) || flags == SHORTCUT_ENABLED;
		assert(modes.size() == (any ? 1u : 0u));
		assert(modes.empty() || modes[0] == MODE_STEAM);
		reply(0, 0);
	}
	g_shortcutFlags = SHORTCUT_ENABLED;
	modes.clear();
	// a glitch starts over; two controllers count on their own
	reply(0, CHORD_BACK4 | TB_B, 11);
	reply(0, CHORD_BACK4);
	reply(0, CHORD_BACK4 | TB_B, 11);
	assert(modes.empty());
	reply(0, 0);
	for (int i = 0; i < 12; i++) {
		assert(modes.empty());
		reply(0, CHORD_BACK4 | TB_B);
		reply(1, 0);
		reply(3, TB_A);
	}
	assert(modes.size() == 1);
	reply(0, 0);
	modes.clear();
	reply(0, CHORD_BACK4 | TB_B | TB_MENU, 30);
	assert(modes.empty());
	reply(0, 0);
	// three of the four back buttons are no modifier
	reply(0, (CHORD_BACK4 & ~TB_L5) | TB_A, 30);
	assert(modes.empty());
	reply(0, 0);
}

static void toggleAndGesture(uint8_t m)
{
	g_usbMode = m;
	g_shortcutFlags = SHORTCUT_ENABLED;
	g_touchpadDisabled = false;
	rumbles.clear();
	reply(0, CHORD_BACK4 | TB_LPADC, 20);
	assert(g_touchpadDisabled && rumbles == std::vector<int>{ 0x2000 });
	reply(0, CHORD_BACK4);
	reply(0, CHORD_BACK4 | TB_RPADC, 20);
	assert(!g_touchpadDisabled && rumbles.size() == 2 &&
	       rumbles[1] == 0x6000);
	reply(0, 0);
	g_shortcutFlags = SHORTCUT_ENABLED | SHORTCUT_NO_TOUCHPAD;
	reply(0, CHORD_BACK4 | TB_LPADC, 5);
	assert(rumbles.size() == 2);
	reply(0, 0);
	g_shortcutFlags = SHORTCUT_ENABLED;

	for (bool s : { false, true }) {
		USBDevice.sleep = s;
		reply(0, 0);
		assert(gestureSuspended == (s && !ble(m)));
	}
	USBDevice.sleep = false;
	pulses.clear();
	gestureResult = 3;
	g_gesturePulse = 0;
	reply(1, 0);
	assert(pulses.empty());
	g_gesturePulse = 1;
	reply(1, 0);
	assert(pulses == std::vector<int>{ 13 });
	// the console wake buzzes once and keeps the profile gesture out
	pulses.clear();
	wakeHolds = wakeFires = true;
	reply(1, 0);
	assert(pulses == std::vector<int>{ 11 });
	wakeFires = false;
	reply(1, 0);
	assert(pulses.size() == 1);
	wakeHolds = false;
	gestureResult = 0;
}

static void freshness()
{
	uint8_t a[2] = { 0x45, 0 }, b[2] = { 0x42, 0 };
	sc2InputDrop(0);
	assert(sc2ReportFresh(0, a) && !sc2ReportFresh(0, a));
	assert(sc2ReportFresh(1, a)); // per slot
	assert(sc2ReportFresh(0, b) && !sc2ReportFresh(0, b));
	put(0, TB_A, 0x7000);
	sc2InputDrop(0);
	const PuckInput zero = {};
	assert(!memcmp(&g_in[0], &zero, sizeof zero));
	assert(sc2ReportFresh(0, b));

	const uint8_t batt[3] = { 0x43, 2, 77 }, ev[3] = { 0x44, 1, 9 };
	sc2StatusReport(1, batt, 3);
	assert(g_batteryState[1] == 2 && g_battery[1] == 77);
	sc2StatusReport(1, ev, 3);
	assert(pcm == std::vector<int>{ 9 } && g_battery[1] == 77);
	sc2StatusReport(1, ev, 2);
	assert(pcm.size() == 1);

	const uint8_t rep[46] = { 0x45 };
	for (uint8_t s : { (uint8_t)NSLOT, (uint8_t)0xFF }) {
		assert(!sc2ReportFresh(s, rep));
		sc2InputReport(s, rep, sizeof rep);
		sc2StatusReport(s, batt, 3);
		sc2InputActions(s);
		sc2InputDrop(s);
	}
}

static void fuzz()
{
	uint32_t x = 0x9E3779B9;
	auto rnd = [&] {
		x ^= x << 13;
		x ^= x >> 17;
		return x ^= x << 5;
	};
	for (int i = 0; i < 150000; i++) {
		uint8_t f[100];
		for (auto &c : f)
			c = (uint8_t)rnd();
		f[3] = rnd() % 2 ? 46 : 54;
		f[4] = 6;
		f[5] = (uint8_t)(0x42 + rnd() % 6);
		g_usbMode = (uint8_t)(rnd() % (MODE_MAX + 1));
		now += rnd() % 9;
		const uint8_t slot = (uint8_t)(rnd() % NSLOT);
		Sc2FrameWalk w(f, sizeof f);
		Sc2Record r;
		while (w.next(&r)) {
			if (r.kind == SC2_REC_INPUT) {
				sc2ReportFresh(slot, r.body);
				sc2InputReport(slot, r.body, r.len);
			} else if (r.kind == SC2_REC_STATUS) {
				sc2StatusReport(slot, r.body, r.len);
			}
		}
		sc2InputActions(slot);
	}
}

int main()
{
	triggers();
	for (uint8_t m : { (uint8_t)MODE_STEAM, (uint8_t)MODE_XBOX, (uint8_t)14,
			   (uint8_t)17, (uint8_t)26, (uint8_t)27 }) {
		powerOff(m);
		shortcuts(m);
		toggleAndGesture(m);
	}
	freshness();
	fuzz();
	puts("sc2_input: OK");
}
'''
with tempfile.TemporaryDirectory() as td:
    t = Path(td)
    (t / "Arduino.h").write_text("#pragma once\n#include <stdint.h>\n#include <stdlib.h>\n"
                                 "#include <string.h>\nuint32_t millis();\n")
    (t / "Adafruit_TinyUSB.h").write_text(
        "#pragma once\nstruct FakeUsb { bool sleep = false; bool suspended() { return sleep; } };\n"
        "extern FakeUsb USBDevice;\n")
    (t / "t.cpp").write_text(src)
    subprocess.run(["g++", "-std=c++14", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unknown-pragmas", "-O1", "-g",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    f"-I{t}", f"-I{fw}", str(t / "t.cpp"),
                    str(fw / "sc2_input.cpp"), str(fw / "sc2_frame.cpp"),
                    str(fw / "triton.cpp"), "-o", str(t / "t")], check=True)
    subprocess.run([str(t / "t")], check=True)

# Neither radio path may grow its own decoder again.
for name in ("rf_link.cpp", "jc2_esb_coex.cpp"):
    s = re.sub(r"//[^\n]*", "", (fw / name).read_text(encoding="utf-8"))
    for need in ("Sc2FrameWalk", "sc2InputReport(", "sc2StatusReport(",
                 "sc2InputActions(", "sc2InputDrop("):
        assert need in s, f"{name}: {need} is not used"
    for own in ("s16off(", "u16off(", "trigU8(", "imuFrom45(", "bindsFilter("):
        assert own not in s, f"{name}: decodes a report by itself ({own})"
