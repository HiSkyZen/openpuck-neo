"""Paddle-assign mode (paddle_learn.cpp) over the shipped mapping profiles, decoder and input policy.

In every mode a controller assigns its paddles by tapping; the binding must land in the profile that mode runs, and
in its file, and in no other profile. Targets the mode's controller lacks are refused. While assigning, nothing
reaches the host, but the shortcut to Steam mode does.

  python3 tests/paddle_learn/run.py
"""
import re
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
fw = R / "OpenPuck"
hid = "#pragma once\n" + "".join(
    f"#define HID_KEY_{k} {0x40 + i}\n" for i, k in enumerate(
        "ARROW_DOWN ARROW_LEFT ARROW_RIGHT ARROW_UP DELETE ENTER ESCAPE O PAGE_DOWN PAGE_UP TAB".split()))

test = r'''
#include <cassert>
#include <algorithm>
#include <cstdio>
#include "binds.h"
#include "binds_fw.h"
#include "btnmap.h"
#include "config.h"
#include "haptics.h"
#include "paddle_learn.h"
#include "rf_link.h"
#include "sc2_input.h"
#include <Adafruit_TinyUSB.h>

bool mountOk = false, failWrite = false, failRead = false, failRename = false;
int formats = 0, erases = 0;
std::map<std::string, std::vector<uint8_t> > files;
InternalFileSystem InternalFS;
uint32_t testFlash[7168];
FakeUsb USBDevice;
static uint32_t now = 1000;
uint32_t millis() { return now; }

TypeCfg g_type[ET_COUNT];
const TypeCfg g_typeDefault[ET_COUNT] = {
	{ { 5, 6, 7, 8 }, 0, 0, 1, 0, 1 },
	{ { 5, 6, 7, 8 }, 18, 1, 0, 0, 1 },
	{ { 5, 6, 7, 8 }, 0, 0, 1, 0, 1 },
	{ { 5, 6, 7, 8 }, 0, 0, 1, 0, 1 },
};
uint8_t g_padStickCfg[ET_COUNT][2], g_createAsTouch, g_jc2Set[J2_COUNT];
uint8_t g_etype = ET_NONE, g_shortcutFlags = SHORTCUT_ENABLED, g_usbMode;
uint8_t g_trigInner = 0, g_trigOuter = 100, g_chordBtn[3], g_chordDpad[4], g_qamSelect;
bool g_touchpadDisabled;
volatile uint8_t g_battery[NSLOT], g_batteryState[NSLOT];
void applyActiveType() { btnmapUpdateGestureMask(); }
bool ps5AudioStreaming() { return false; }
uint32_t bindsFilter(uint8_t, uint32_t raw) { return raw; }
void hapticSendShutdown(uint8_t) {}
bool hapticSteamRumble(uint16_t, uint16_t, uint8_t) { return true; }
void captureFeedbackChord(uint8_t, uint32_t) {}
void pcmDiagEvent(int, uint8_t) {}
static int pulse, steam;
void hapticShortcutFeedback(uint8_t, uint8_t n, bool) { pulse = n; }
bool ns2WakeInput(uint8_t, uint32_t, uint32_t) { return false; }
bool ns2WakeHolds(uint8_t) { return false; }
void shortcutModeRequest(uint8_t mode, uint8_t) { steam += mode == MODE_STEAM; }

// one F1 reply, as rf_link.cpp (rep) and jc2_esb_coex.cpp (no rep, after the radio gap) handle it
static uint8_t seq, rep[46];
static void reply(uint32_t b, uint16_t lt = 0)
{
	now += 5;
	memset(rep, 0, sizeof rep);
	rep[0] = 0x45;
	rep[1] = ++seq;
	for (int i = 0; i < 4; i++)
		rep[2 + i] = (uint8_t)(b >> 8 * i);
	rep[7] = (uint8_t)(lt >> 8);
	sc2InputReport(0, rep, sizeof rep);
#ifdef REP_OPTIONAL
	paddleLearnOnInput(0, b, modeIsNs2Ble(g_usbMode) ? nullptr : rep);
#else
	paddleLearnOnInput(0, b, rep);
#endif
	sc2InputActions(0);
}
static void hold(uint32_t b, int n, uint16_t lt = 0)
{
	while (n--)
		reply(b, lt);
}
// 0 = nothing happened, 1 = paddle chosen, 2 = bound, 3 = paddle off
static int tap(uint32_t b, uint16_t lt = 0)
{
	pulse = 0;
	reply(b, lt);
	assert(!g_in[0].buttons && !g_in[0].lt && !g_in[0].rt); // hidden from the game
	assert(modeIsNs2Ble(g_usbMode) || !(rep[2] | rep[3] | rep[4] | rep[5] | rep[7]));
	reply(0);
	return pulse;
}
static uint32_t modifier() { return g_shortcutFlags & SHORTCUT_QAM ? TB_QAM : CHORD_BACK4; }
static bool enter()
{
	pulse = 0;
	hold(modifier() | TB_VIEW, 12);
	const bool in = pulse == 1;
	reply(0);
	reply(0);
	return in;
}
static void leave()
{
	hold(modifier() | TB_VIEW, 12);
	hold(0, 2);
}

struct All {
	MapProfile p[ET_COUNT + 4][BM_PROFILES];
};
static MapProfile *profiles(uint8_t kind)
{
	return kind == BM_JC2  ? g_jc2Profile :
	       kind == BM_XBSX ? g_xbsxProfile :
	       kind == BM_GC   ? g_gcProfile :
				 g_profile[kind];
}
static All snap()
{
	static All a;
	memset(&a, 0, sizeof a);
	for (uint8_t k = 0; k < ET_COUNT + 4; k++)
		if (k != BM_LIZARD)
			memcpy(a.p[k], profiles(k), sizeof a.p[k]);
	return a;
}
static uint8_t kindOf(uint8_t m)
{
	switch (m) {
	case 14: case 17: case 18:
		return BM_JC2;
	case 19: case 26: case 27:
		return BM_GC;
	case 20: case 21: case 24: case 25:
		return BM_XBSX;
	}
	return etypeForMode(m);
}
static void boot(uint8_t m)
{
	files.clear();
	for (int et = 0; et < ET_COUNT; et++)
		g_type[et] = g_typeDefault[et];
	g_usbMode = m;
	g_etype = etypeForMode(m);
	btnmapLoad();
	btnmapFlush();
	USBDevice.sleep = false;
	g_shortcutFlags = SHORTCUT_ENABLED;
	memset(g_jc2Set, 0, sizeof g_jc2Set);
}

static void eachMode(uint8_t m)
{
	const uint8_t kind = kindOf(m);
	boot(m);
	if (kind == ET_NONE) {
		assert(!enter());
		return;
	}
	const uint8_t active = m % BM_PROFILES;
	assert(btnmapSelect(kind, active));
	btnmapFlush();
	const bool gc = kind == BM_GC, sw2 = kind == BM_JC2;
	const bool ds = kind == ET_DS4 || kind == ET_DS5;
	MapProfile *own = profiles(kind);
	// physical button -> stored target; 0xFF = this controller has no such button
	const struct { uint32_t b; uint16_t lt; uint8_t code; } T[] = {
		{ TB_LB, 0, (uint8_t)(gc ? REMAP_CODE_GC_ZL : 5) },
		{ TB_RB, 0, (uint8_t)(gc ? REMAP_CODE_GC_Z : 6) },
		{ TB_L3, 0, (uint8_t)(gc ? 0xFF : 7) },
		{ TB_R3, 0, (uint8_t)(gc ? 0xFF : 8) },
		{ TB_MENU, 0, (uint8_t)(gc ? 18 : 9) },
		{ TB_VIEW, 0, 10 },
		{ TB_STEAM, 0, 11 },
		{ TB_DUP, 0, 12 },
		{ TB_DRT, 0, 15 },
		{ 0, 0x7F00, 19 },
		{ TB_R2, 0, 20 },
		{ TB_QAM, 0,
		  (uint8_t)(gc || sw2			       ? REMAP_CODE_JC2_CHAT :
			    kind == ET_SWITCH || kind == BM_XBSX ? REMAP_CODE_CAPTURE :
			    ds					       ? REMAP_CODE_TOUCHPAD :
								 0xFF) },
		// the paddle does what the face button does, or on Xbox is that button
		{ TB_A, 0, own[active].map.target[RS_A] },
		{ TB_Y, 0, own[active].map.target[RS_Y] },
	};
	const uint32_t PAD[4] = { TB_L4, TB_R4, TB_L5, TB_R5 };
	for (uint8_t k = 0; k < 4; k++) {
		assert(enter());
		for (auto &t : T) {
			All want = snap();
			uint8_t &e = want.p[kind][active].map.target[RS_L4 + k];
			assert(tap(PAD[k]) == 1);
			if (t.code == 0xFF) {
				assert(tap(t.b, t.lt) == 0);
				// still waiting for a target: B is one everywhere
				assert(tap(TB_B) == 2);
				e = own[active].map.target[RS_B];
			} else {
				assert(tap(t.b, t.lt) == 2);
				e = t.code;
			}
			const All got = snap();
			assert(!memcmp(&got, &want, sizeof got));
		}
		assert(tap(PAD[k]) == 1 && tap(PAD[k]) == 3);
		assert(own[active].map.target[RS_L4 + k] == 0);
		assert(tap(PAD[k]) == 1 && tap(TB_DLF) == 2);
		leave();
	}
	// kept across a reboot
	btnmapTask(now);
	btnmapTask(now + 10);
	const All before = snap();
	memset(g_profile, 0, sizeof g_profile);
	memset(g_jc2Profile, 0, sizeof g_jc2Profile);
	memset(g_xbsxProfile, 0, sizeof g_xbsxProfile);
	memset(g_gcProfile, 0, sizeof g_gcProfile);
	btnmapLoad();
	const All after = snap();
	assert(!memcmp(&before, &after, sizeof after));
	assert(own[active].map.target[RS_R5] == 14);

	// the way back to Steam works while assigning, and closes it
	assert(enter());
	steam = 0;
	hold(CHORD_BACK4 | TB_A, 20);
	assert(steam == 1);
	hold(0, 2);
	reply(TB_X);
	assert(g_in[0].buttons == TB_X);
	reply(0);
	// a sleeping PC holds the USB modes only
	USBDevice.sleep = true;
	assert(enter() == modeIsNs2Ble(m));
	USBDevice.sleep = false;
	hold(0, 2);
	now += 30001;
	paddleLearnTask(now);
	reply(TB_X);
	assert(g_in[0].buttons == TB_X);
	reply(0);
}

static void nativeGlGr()
{
	boot(MODE_SW_PRO2_USB);
	g_jc2Set[J2_PRO2_GLGR] = 1;
	g_jc2Set[J2_PRO2_GL_SRC] = RS_L4;
	g_jc2Set[J2_PRO2_GR_SRC] = RS_R4;
	const All before = snap();
	assert(enter());
	// these two press GL / GR whatever the map says, so there is nothing to assign
	assert(tap(TB_L4) == 0 && tap(TB_A) == 0 && tap(TB_R4) == 0);
	const All after = snap();
	assert(!memcmp(&before, &after, sizeof after));
	assert(tap(TB_L5) == 1 && tap(TB_DUP) == 2);
	assert(g_jc2Profile[g_jc2Active].map.target[RS_L5] == 12);
	leave();
}

int main()
{
	std::fill(testFlash, testFlash + 7168, 0xFFFFFFFF);
	assert(storageBegin());
	for (int m = 0; m <= MODE_MAX; m++)
		if (modeValid((uint8_t)m))
			eachMode((uint8_t)m);
	nativeGlGr();
	puts("paddle_learn: OK");
}
'''
read = lambda n: (fw / n).read_text(encoding="utf-8")
learn = read("paddle_learn.cpp")
with tempfile.TemporaryDirectory() as td:
    t = Path(td)
    (t / "class/hid").mkdir(parents=True)
    (t / "class/hid/hid.h").write_text(hid)
    (t / "Arduino.h").write_text("#pragma once\n#include <stdint.h>\n#include <stdlib.h>\n"
                                 "#include <string.h>\nuint32_t millis();\n")
    (t / "Adafruit_TinyUSB.h").write_text(
        "#pragma once\nstruct FakeUsb { bool sleep = false; bool suspended() { return sleep; } };\n"
        "extern FakeUsb USBDevice;\n")
    storage = read("storage.cpp").replace("0xED000", "(uintptr_t)testFlash")
    (t / "t.cpp").write_text("#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n" +
                             storage + read("remap.cpp") + read("lizard_map.cpp") +
                             read("btnmap.cpp") + test)
    subprocess.run(["g++", "-std=c++14", "-Wall", "-Wextra", "-Werror", "-Wno-unused",
                    "-Wno-unknown-pragmas", "-O1", "-g", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all"] +
                   (["-DREP_OPTIONAL"] if "if (rep)" in learn else []) +
                   [f"-I{t}", f"-I{R / 'tests/storage/stubs'}", f"-I{fw}", str(t / "t.cpp")] +
                   [str(fw / n) for n in ("paddle_learn.cpp", "sc2_input.cpp", "sc2_frame.cpp",
                                          "triton.cpp", "lfs_check.cpp")] +
                   ["-o", str(t / "t")], check=True)
    subprocess.run([str(t / "t")], check=True, env={"ASAN_OPTIONS": "detect_leaks=0"})

# Both radio paths run it, and the Bluetooth one only outside the radio gap: a binding rebuilds the live settings.
strip = lambda s: re.sub(r"//[^\n]*", "", s)
assert "paddleLearnOnInput(" in strip(read("rf_link.cpp"))
coex = strip(read("jc2_esb_coex.cpp"))
step = coex[coex.index("jc2_ll_release_gap()"):]
assert coex.count("paddleLearnOnInput(") == 1 and \
    step.index("paddleLearnOnInput(") < step.index("sc2InputActions(")
