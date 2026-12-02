"""Binds engine host suite (binds.cpp / host_detect.cpp / pressure.cpp, the Koutasora port).

Compiles the REAL pure modules against the real config.h / triton.h / remap.h on the host g++
(the .tools g++ shim under run-tests.bat) and pins:

  - chunk read/write round-trip: serialize -> bindsReadChunk all chunks -> bindsStageChunk ->
    bindsStageCommit reproduces the cfg exactly (the 0x3B / 0x3D / 0x3E framing);
  - the verify-apply flow: incomplete / corrupt / out-of-order staging is refused and leaves the
    current cfg untouched, a full valid staging applies (and resets runtime);
  - macro slot 128+ encoding: a BA_MACRO arg is the remap.h slot code REMAP_CODE_MACRO_BASE+idx
    (128..135), survives the blob, and drives macro[idx]; playback runs to the end once, release
    does not abort, a press while running is ignored;
  - CHORD_NONE semantics: bindsChordValid accepts 0xFE, combo/macro masks refuse CHORD_BACK4, and
    while all four paddles are held bindsApply returns the raw word untouched;
  - the live-state frame body (bindsLiveBody, the 0xB9 payload) at pinned offsets;
  - KEY / MOUSE / COMBO application, ET_NONE passthrough;
  - blob validation: bad magic / version (incl. Koutasora v1-v2 layouts) / length / checksum all
    reject without touching the target;
  - host_detect: strong events, the probe timer, manual setting, remembered value;
  - pressure: take / DS3 apply / OG-Xbox apply / field validity.

  python3 tests/binds/run.py
"""

from pathlib import Path
import subprocess, tempfile

r = Path(__file__).resolve().parents[2]

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "binds.h"
#include "host_detect.h"
#include "pressure.h"

uint8_t kbmPackByteForTest(); // defined below, mirrors kbm_fw.cpp's kbmFwHostByte()

#define CHECK(x) do { if (!(x)) { \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int failures = 0;
#define EXPECT(x) do { if (!(x)) { \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

// ---- a cfg with one of everything ----
static void fillCfg(BindsCfg &c)
{
	bindsInitDefaults(c);
	EXPECT(bindsSetAction(c, ET_DS5, RS_L4, BA_KEY, 0x06, KM_LCTRL | KM_LSHIFT)); // ctrl+shift+C
	EXPECT(bindsSetAction(c, ET_DS5, RS_R4, BA_MOUSE, BMO_LEFT, 0));
	EXPECT(bindsSetAction(c, ET_DS5, RS_L5, BA_MOUSE, BMO_WHEEL_UP_REP, 0));
	EXPECT(bindsSetAction(c, ET_XBOX, RS_R5, BA_COMBO, 0, TB_A | TB_B));
	EXPECT(bindsSetAction(c, ET_XBOX, RS_QAM, BA_MACRO, REMAP_CODE_MACRO_BASE + 3, 0));
	MacroStep st[BINDS_STEPS];
	for (int k = 0; k < BINDS_STEPS; k++) {
		st[k].mask = (k % 2) ? TB_A : TB_B;
		st[k].ms = (uint16_t)(10 * (k + 1));
	}
	EXPECT(bindsSetMacro(c, 3, st, 4));
	EXPECT(bindsSetMacro(c, 7, st, BINDS_STEPS));
	EXPECT(bindsSetRule(c, BINDS_JC2, 3, RS_B, RS_A, BA_COMBO, 0, TB_X | TB_Y));
	c.pressure[PRESS_PS3][0] = 1;
	c.pressure[PRESS_PS3][1] = PRESS_SRC_RT;
	c.pressure[PRESS_PS3][2] = PRESS_PS3_CROSS;
	c.pressure[PRESS_XOG][0] = 1;
	c.pressure[PRESS_XOG][1] = PRESS_SRC_LT;
	c.pressure[PRESS_XOG][2] = PRESS_XOG_WHITE;
}

static bool cfgEqual(const BindsCfg &a, const BindsCfg &b)
{
	return memcmp(&a, &b, sizeof a) == 0;
}

static int testSetters()
{
	BindsCfg c;
	bindsInitDefaults(c);
	// defaults: everything passthrough, no macros, pressure off
	for (int e = 0; e < BINDS_TYPES; e++)
		for (int k = 0; k < BINDS_RULES; k++)
			EXPECT(c.rule[e][k].act.type == BA_NONE &&
			       c.rule[e][k].src[0] == BINDS_SRC_NONE &&
			       c.rule[e][k].src[1] == BINDS_SRC_NONE);
	// out-of-range refusals leave the action unchanged
	EXPECT(!bindsSetAction(c, BINDS_TYPES, 0, BA_KEY, 0x04, 0));
	EXPECT(!bindsSetAction(c, 0, RS_COUNT, BA_KEY, 0x04, 0));
	EXPECT(!bindsSetAction(c, 0, RS_A, 99, 0, 0));
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_COMBO, 0, CHORD_BACK4)); // paddle bits refused
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_COMBO, 0, TB_A | TB_L4));
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_MACRO, REMAP_CODE_MACRO_BASE - 1, 0));
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_MACRO,
			       REMAP_CODE_MACRO_BASE + BINDS_MACROS, 0));
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_KEY, BINDS_KEY_MIN - 1, 0));
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_KEY, BINDS_KEY_MAX + 1, 0));
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_KEY, 0x04, 0x100)); // mask is one byte
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_MOUSE, 0, 0));
	EXPECT(!bindsSetAction(c, 0, RS_A, BA_MOUSE, BMO_MAX + 1, 0));
	EXPECT(!bindsFind(c, 0, RS_A));
	// macro arg encoding: 128+ slot, kept as-is (remap.h's reserved macro space)
	EXPECT(bindsSetAction(c, 0, RS_A, BA_MACRO, REMAP_CODE_MACRO_BASE + 5, 0));
	EXPECT(bindsFind(c, 0, RS_A)->act.arg == 128 + 5);
	// two-button binds: two different sources, kept in one order; BA_NONE clears the rule
	EXPECT(!bindsSetRule(c, 0, 1, RS_A, RS_A, BA_KEY, 0x04, 0));
	EXPECT(!bindsSetRule(c, 0, 1, RS_A, RS_COUNT, BA_KEY, 0x04, 0));
	EXPECT(!bindsSetRule(c, 0, BINDS_RULES, RS_A, RS_B, BA_KEY, 0x04, 0));
	EXPECT(bindsSetRule(c, BINDS_JC2, 1, RS_RB, RS_LB, BA_KEY, 0x04, 0));
	EXPECT(c.rule[BINDS_JC2][1].src[0] == RS_LB && c.rule[BINDS_JC2][1].src[1] == RS_RB);
	EXPECT(bindsFind(c, BINDS_JC2, RS_RB, RS_LB) == &c.rule[BINDS_JC2][1]);
	EXPECT(!bindsFind(c, 0, RS_LB, RS_RB)); // another table
	EXPECT(bindsSetRule(c, BINDS_JC2, 1, 0, 0, BA_NONE, 0, 0));
	EXPECT(c.rule[BINDS_JC2][1].src[0] == BINDS_SRC_NONE && !bindsFind(c, BINDS_JC2, RS_LB, RS_RB));
	// a full table takes no more one-button binds; removing one that is not there is fine
	BindsCfg f;
	bindsInitDefaults(f);
	for (int k = 0; k < BINDS_RULES; k++)
		EXPECT(bindsSetAction(f, 0, (uint8_t)k, BA_MOUSE, BMO_LEFT, 0));
	EXPECT(!bindsSetAction(f, 0, RS_QAM, BA_MOUSE, BMO_LEFT, 0));
	EXPECT(bindsSetAction(f, 0, RS_QAM, BA_NONE, 0, 0));
	EXPECT(bindsSetAction(f, 0, 0, BA_MOUSE, BMO_RIGHT, 0)); // replaces in place
	EXPECT(f.rule[0][0].act.arg == BMO_RIGHT);
	// macros
	MacroStep st[2] = { { TB_X, 100 }, { 0, 50 } };
	EXPECT(!bindsSetMacro(c, BINDS_MACROS, st, 1));
	EXPECT(!bindsSetMacro(c, 0, st, BINDS_STEPS + 1));
	EXPECT(!bindsSetMacro(c, 0, nullptr, 1));
	MacroStep bad[1] = { { TB_L4, 10 } };
	EXPECT(!bindsSetMacro(c, 0, bad, 1)); // paddle bit in a step refused
	EXPECT(bindsSetMacro(c, 0, st, 2));
	EXPECT(c.macro[0].count == 2 && c.macro[0].step[1].ms == 50);
	EXPECT(bindsSetMacro(c, 0, nullptr, 0)); // clears
	EXPECT(c.macro[0].count == 0);
	return failures;
}

static int testSerialize()
{
	BindsCfg c, d;
	fillCfg(c);
	uint8_t blob[BINDS_BLOB_BYTES];
	EXPECT(bindsSerialize(c, blob, sizeof blob) == BINDS_BLOB_BYTES);
	EXPECT(bindsSerialize(c, blob, BINDS_BLOB_BYTES - 1) == 0);
	EXPECT(bindsDeserialize(d, blob, BINDS_BLOB_BYTES));
	EXPECT(cfgEqual(c, d));
	// macro slot encoding survives the blob: 128+3 on RS_QAM
	EXPECT(bindsFind(d, ET_XBOX, RS_QAM)->act.type == BA_MACRO &&
	       bindsFind(d, ET_XBOX, RS_QAM)->act.arg == REMAP_CODE_MACRO_BASE + 3);
	EXPECT(bindsFind(d, BINDS_JC2, RS_A, RS_B)->act.type == BA_COMBO);
	// pressure tail survives
	EXPECT(d.pressure[PRESS_PS3][2] == PRESS_PS3_CROSS);
	// corruption rejects and leaves the target untouched
	BindsCfg keep = d;
	uint8_t bad[BINDS_BLOB_BYTES];
	memcpy(bad, blob, sizeof bad);
	bad[0] = 0x00; // magic
	EXPECT(!bindsDeserialize(d, bad, sizeof bad) && cfgEqual(d, keep));
	memcpy(bad, blob, sizeof bad);
	bad[1] = 1; // Koutasora v1 layout: rejected, no migration (never shipped here)
	EXPECT(!bindsDeserialize(d, bad, sizeof bad) && cfgEqual(d, keep));
	memcpy(bad, blob, sizeof bad);
	bad[1] = 2; // Koutasora v2 layout: rejected too
	EXPECT(!bindsDeserialize(d, bad, sizeof bad) && cfgEqual(d, keep));
	memcpy(bad, blob, sizeof bad);
	bad[BINDS_BLOB_BYTES - 1] ^= 0xFF; // checksum
	EXPECT(!bindsDeserialize(d, bad, sizeof bad) && cfgEqual(d, keep));
	memcpy(bad, blob, sizeof bad);
	bad[4] ^= 0x01; // payload bit flip -> checksum mismatch
	EXPECT(!bindsDeserialize(d, bad, sizeof bad) && cfgEqual(d, keep));
	EXPECT(!bindsDeserialize(d, blob, BINDS_BLOB_BYTES - 1)); // short
	EXPECT(!bindsDeserialize(d, nullptr, 0));
	// a bad blob through bindsLoad yields defaults
	BindsCfg e;
	EXPECT(!bindsLoad(e, bad, sizeof bad));
	for (int k = 0; k < BINDS_RULES; k++)
		EXPECT(e.rule[0][k].act.type == BA_NONE);
	EXPECT(bindsLoad(e, blob, BINDS_BLOB_BYTES) && cfgEqual(e, c));
	return failures;
}

static int testChunkRoundTrip()
{
	BindsCfg c, d;
	fillCfg(c);
	uint8_t scratch[BINDS_BLOB_BYTES];
	uint8_t chunk[BINDS_CHUNK];
	BindsStage st;
	st.staged = 0;
	// out-of-order / restart semantics
	EXPECT(bindsReadChunk(c, 1, scratch, chunk) > 0);
	EXPECT(!bindsStageChunk(st, 1, chunk, BINDS_CHUNK)); // must start at 0
	EXPECT(bindsStageChunk(st, 0, chunk, 0) == false); // len 0 refused
	// full round trip: read every chunk, stage in order, commit
	for (uint8_t i = 0; i < BINDS_CHUNKS; i++) {
		uint8_t n = bindsReadChunk(c, i, scratch, chunk);
		EXPECT(n > 0);
		EXPECT((uint16_t)((i + 1) * BINDS_CHUNK) >= BINDS_BLOB_BYTES ||
		       n == BINDS_CHUNK);
		EXPECT(bindsStageChunk(st, i, chunk, n));
	}
	EXPECT(st.staged == BINDS_BLOB_BYTES);
	EXPECT(bindsStageCommit(st, d));
	EXPECT(cfgEqual(c, d));
	EXPECT(st.staged == 0); // stage cleared after commit
	// idx out of range reads nothing
	EXPECT(bindsReadChunk(c, BINDS_CHUNKS, scratch, chunk) == 0);
	// incomplete commit refused, target untouched
	bindsInitDefaults(c);
	BindsStage st2 = { {}, 0 };
	uint8_t n0 = bindsReadChunk(c, 0, scratch, chunk);
	EXPECT(bindsStageChunk(st2, 0, chunk, n0));
	BindsCfg keep = c;
	EXPECT(!bindsStageCommit(st2, c));
	EXPECT(cfgEqual(c, keep));
	// corrupt staged blob refused
	BindsStage st3 = { {}, 0 };
	for (uint8_t i = 0; i < BINDS_CHUNKS; i++) {
		uint8_t n = bindsReadChunk(c, i, scratch, chunk);
		if (i == 2)
			chunk[0] ^= 0xFF;
		EXPECT(bindsStageChunk(st3, i, chunk, n));
	}
	EXPECT(!bindsStageCommit(st3, c));
	EXPECT(cfgEqual(c, keep));
	// idx 0 restarts staging
	EXPECT(bindsStageChunk(st3, 0, chunk, n0));
	EXPECT(st3.staged == n0);
	return failures;
}

static int testApply()
{
	bindsInitDefaults(g_binds);
	bindsResetRuntime();
	// ET_NONE / bad slot: passthrough, kbm zeroed
	BindsKbm k;
	EXPECT(bindsApply(0, TB_A | TB_L4, ET_NONE, 10, &k) == (TB_A | TB_L4));
	EXPECT(k.mods == 0 && k.buttons == 0 && k.wheel == 0 && k.keys[0] == 0);
	EXPECT(bindsApply(NSLOT, TB_A, 0, 10, &k) == TB_A);
	// passthrough by default
	EXPECT(bindsApply(0, TB_A | TB_L4, ET_DS5, 10, &k) == (TB_A | TB_L4));
	// COMBO: source bit cleared, mask ORed in while held
	EXPECT(bindsSetAction(g_binds, ET_DS5, RS_L4, BA_COMBO, 0, TB_X | TB_Y));
	EXPECT(bindsApply(0, TB_L4, ET_DS5, 20, &k) == (TB_X | TB_Y));
	EXPECT(bindsApply(0, 0, ET_DS5, 30, &k) == 0);
	// KEY: held -> mods + usage in kbm, source bit cleared; released -> nothing
	EXPECT(bindsSetAction(g_binds, ET_DS5, RS_R4, BA_KEY, 0x06, KM_LCTRL));
	EXPECT(bindsApply(0, TB_R4, ET_DS5, 40, &k) == 0);
	EXPECT(k.mods == KM_LCTRL && k.keys[0] == 0x06);
	EXPECT(bindsApply(0, 0, ET_DS5, 50, &k) == 0);
	EXPECT(k.mods == 0 && k.keys[0] == 0);
	// MOUSE button held with the source
	EXPECT(bindsSetAction(g_binds, ET_DS5, RS_L5, BA_MOUSE, BMO_RIGHT, 0));
	EXPECT(bindsApply(0, TB_L5, ET_DS5, 60, &k) == 0);
	EXPECT(k.buttons == (1u << (BMO_RIGHT - 1)));
	// wheel: one notch per press (non-repeat), repeat code notches every 100 ms while held
	EXPECT(bindsSetAction(g_binds, ET_DS5, RS_R5, BA_MOUSE, BMO_WHEEL_UP, 0));
	EXPECT(bindsApply(0, TB_R5, ET_DS5, 70, &k) == 0);
	EXPECT(k.wheel == 1);
	EXPECT(bindsApply(0, TB_R5, ET_DS5, 80, &k) == 0); // held, no repeat
	EXPECT(k.wheel == 0);
	EXPECT(bindsSetAction(g_binds, ET_DS5, RS_R5, BA_MOUSE, BMO_WHEEL_DOWN_REP, 0));
	EXPECT(bindsApply(0, 0, ET_DS5, 90, &k) == 0); // released: nothing
	EXPECT(k.wheel == 0);
	EXPECT(bindsApply(0, TB_R5, ET_DS5, 100, &k) == 0);
	EXPECT(k.wheel == -1);
	EXPECT(bindsApply(0, TB_R5, ET_DS5, 150, &k) == 0);
	EXPECT(k.wheel == 0); // 50 ms later: not yet
	EXPECT(bindsApply(0, TB_R5, ET_DS5, 200, &k) == 0);
	EXPECT(k.wheel == -1); // 100 ms after the press
	// the full modifier chord passes through untouched (chord detection downstream)
	EXPECT(bindsApply(0, CHORD_BACK4 | TB_A, ET_DS5, 210, &k) ==
	       (uint32_t)(CHORD_BACK4 | TB_A));
	EXPECT(k.mods == 0 && k.buttons == 0 && k.wheel == 0);
	return failures;
}

static int testMacro()
{
	bindsInitDefaults(g_binds);
	bindsResetRuntime();
	MacroStep st[3] = { { TB_A, 100 }, { TB_B, 100 }, { 0, 100 } };
	EXPECT(bindsSetMacro(g_binds, 2, st, 3));
	// BA_MACRO with the 128+ encoding drives macro[arg-128]
	EXPECT(bindsSetAction(g_binds, ET_XBOX, RS_QAM, BA_MACRO,
			      REMAP_CODE_MACRO_BASE + 2, 0));
	BindsKbm k;
	// press at t=1000: step 0 (TB_A) plays
	EXPECT(bindsApply(0, TB_QAM, ET_XBOX, 1000, &k) == TB_A);
	// still held at 1050: same step
	EXPECT(bindsApply(0, TB_QAM, ET_XBOX, 1050, &k) == TB_A);
	// released at 1100: the macro keeps playing (no abort on release); step 0's 100 ms
	// elapsed exactly, so step 1 (TB_B) is now current
	EXPECT(bindsApply(0, 0, ET_XBOX, 1100, &k) == TB_B);
	// re-press while running at 1150: ignored (macro continues, step 1 still current)
	EXPECT(bindsApply(0, TB_QAM, ET_XBOX, 1150, &k) == TB_B);
	// 1200: step 2 (pause, mask 0)
	EXPECT(bindsApply(0, 0, ET_XBOX, 1200, &k) == 0);
	// 1300: macro done; a new press restarts it
	EXPECT(bindsApply(0, 0, ET_XBOX, 1300, &k) == 0);
	EXPECT(bindsApply(0, TB_QAM, ET_XBOX, 1400, &k) == TB_A);
	// the source bit itself never reaches the host while macro-bound
	// chord transparency: full back4 passes through even with macro-bound sources
	EXPECT(bindsApply(0, CHORD_BACK4, ET_XBOX, 1500, &k) == CHORD_BACK4);
	// an empty macro slot does not start
	EXPECT(bindsSetAction(g_binds, ET_XBOX, RS_L4, BA_MACRO,
			      REMAP_CODE_MACRO_BASE + 5, 0));
	EXPECT(bindsApply(0, TB_L4, ET_XBOX, 1600, &k) == 0);
	return failures;
}

// a bind on two buttons: each alone passes through until the other arrives, then both are taken; a
// one-button bind on either does not fire while the pair is held; Joy-Con 2 mode has its own table
static int testTwoButtonBinds()
{
	bindsInitDefaults(g_binds);
	bindsResetRuntime();
	BindsKbm k;
	EXPECT(bindsSetRule(g_binds, ET_SWITCH, 0, RS_LB, RS_RB, BA_KEY, 0x06, 0));
	EXPECT(bindsSetAction(g_binds, ET_SWITCH, RS_LB, BA_COMBO, 0, TB_X));
	EXPECT(bindsApply(0, TB_RB, ET_SWITCH, 10, &k) == TB_RB); // RB alone: itself
	EXPECT(k.keys[0] == 0);
	EXPECT(bindsApply(0, TB_RB | TB_LB | TB_A, ET_SWITCH, 20, &k) == TB_A); // the pair: the key
	EXPECT(k.keys[0] == 0x06);
	EXPECT(bindsApply(0, TB_LB, ET_SWITCH, 30, &k) == TB_X); // LB alone: its own bind
	EXPECT(k.keys[0] == 0);
	// a macro on a pair starts when the pair is complete, whichever button came last
	MacroStep st[1] = { { TB_Y, 100 } };
	EXPECT(bindsSetMacro(g_binds, 0, st, 1));
	EXPECT(bindsSetRule(g_binds, ET_SWITCH, 1, RS_A, RS_B, BA_MACRO, REMAP_CODE_MACRO_BASE, 0));
	EXPECT(bindsApply(0, TB_B, ET_SWITCH, 40, &k) == TB_B);
	EXPECT(bindsApply(0, TB_B | TB_A, ET_SWITCH, 50, &k) == TB_Y);
	EXPECT(bindsApply(0, TB_B | TB_A, ET_SWITCH, 60, &k) == TB_Y);
	EXPECT(bindsApply(0, 0, ET_SWITCH, 200, &k) == 0);
	// Joy-Con 2 mode: the Switch binds do not apply, its own do
	EXPECT(bindsApply(0, TB_LB, BINDS_JC2, 300, &k) == TB_LB);
	EXPECT(bindsSetAction(g_binds, BINDS_JC2, RS_LB, BA_COMBO, 0, TB_B));
	EXPECT(bindsApply(0, TB_LB, BINDS_JC2, 310, &k) == TB_B);
	EXPECT(bindsApply(0, TB_LB, BINDS_TYPES, 320, &k) == TB_LB); // past the tables: unchanged
	return failures;
}

// a version 3 blob (one action per type per source) loads as one-button binds
static int testV3Migration()
{
	uint8_t b[BINDS_BLOB_BYTES_V3] = {};
	b[0] = BINDS_MAGIC;
	b[1] = BINDS_VERSION_V3;
	b[2] = (uint8_t)(BINDS_PAYLOAD_BYTES_V3 & 0xFF);
	b[3] = (uint8_t)(BINDS_PAYLOAD_BYTES_V3 >> 8);
	uint8_t *p = b + 4;
	// Xbox: QAM -> macro 2; DS5: R4 -> mouse left
	uint8_t *q = p + (ET_XBOX * RS_COUNT + RS_QAM) * BINDS_ACTION_BYTES;
	q[0] = BA_MACRO;
	q[1] = REMAP_CODE_MACRO_BASE + 2;
	q = p + (ET_DS5 * RS_COUNT + RS_R4) * BINDS_ACTION_BYTES;
	q[0] = BA_MOUSE;
	q[1] = BMO_LEFT;
	// the tail: pressure on for the PS3
	uint8_t *tail = p + ET_COUNT * RS_COUNT * BINDS_ACTION_BYTES +
			BINDS_MACROS * (2 + BINDS_STEPS * BINDS_STEP_BYTES);
	tail[0] = 1;
	uint16_t sum = 0;
	for (int i = 0; i < BINDS_PAYLOAD_BYTES_V3; i++)
		sum = (uint16_t)(sum + p[i]);
	p[BINDS_PAYLOAD_BYTES_V3] = (uint8_t)sum;
	p[BINDS_PAYLOAD_BYTES_V3 + 1] = (uint8_t)(sum >> 8);
	BindsCfg c;
	EXPECT(bindsLoad(c, b, sizeof b));
	EXPECT(bindsFind(c, ET_XBOX, RS_QAM) == &c.rule[ET_XBOX][0] &&
	       c.rule[ET_XBOX][0].act.arg == REMAP_CODE_MACRO_BASE + 2);
	EXPECT(bindsFind(c, ET_DS5, RS_R4)->act.type == BA_MOUSE);
	EXPECT(c.rule[BINDS_JC2][0].act.type == BA_NONE);
	EXPECT(c.pressure[PRESS_PS3][0] == 1);
	// saved again it is version 4
	uint8_t v4[BINDS_BLOB_BYTES];
	EXPECT(bindsSerialize(c, v4, sizeof v4) == BINDS_BLOB_BYTES && v4[1] == BINDS_VERSION);
	BindsCfg d;
	EXPECT(bindsDeserialize(d, v4, sizeof v4) && cfgEqual(c, d));
	// a v3 blob of the wrong length is refused
	EXPECT(!bindsDeserialize(d, b, sizeof b - 1));
	return failures;
}

static int testChordNone()
{
	EXPECT(bindsChordValid(CHORD_NONE));
	EXPECT(bindsChordValid(MODE_STEAM));
	EXPECT(bindsChordValid(MODE_MAX));
	EXPECT(!bindsChordValid(0xFF)); // 0xFF stays "no value"
	EXPECT(!bindsChordValid(MODE_MAX + 1));
	EXPECT(CHORD_NONE == 0xFE);
	return failures;
}

static int testLiveBody()
{
	uint8_t o[25];
	memset(o, 0xAA, sizeof o);
	const int16_t st[4] = { -1, 2, -300, 400 };
	bindsLiveBody(o, 0x11223344, 0x55667788, 0x11, 0x22, st, 2, 3, ET_DS5, 1,
		      77, 5, 0xA5);
	EXPECT(o[0] == 0x44 && o[1] == 0x33 && o[2] == 0x22 && o[3] == 0x11);
	EXPECT(o[4] == 0x88 && o[5] == 0x77 && o[6] == 0x66 && o[7] == 0x55);
	EXPECT(o[8] == 0x11 && o[9] == 0x22);
	EXPECT(o[10] == 0xFF && o[11] == 0xFF); // -1
	EXPECT(o[12] == 0x02 && o[13] == 0x00);
	EXPECT(o[14] == (uint8_t)-300 && o[15] == 0xFE);
	EXPECT(o[16] == (uint8_t)400 && o[17] == 0x01);
	EXPECT(o[18] == 2 && o[19] == 3 && o[20] == ET_DS5 && o[21] == 1);
	EXPECT(o[22] == 77 && o[23] == 5 && o[24] == 0xA5);
	return failures;
}

static int testHostDetect()
{
	hostDetectInit(HOSTSET_AUTO, HOST_UNKNOWN);
	EXPECT(hostKind() == HOST_UNKNOWN && hostWhy() == HOSTWHY_NONE);
	hostEvent(HE_MSOS2, 100);
	EXPECT(hostKind() == HOST_PC && hostWhy() == HOSTWHY_MSOS2);
	hostEvent(HE_AUTH, 200); // strong beats strong, latest wins
	EXPECT(hostKind() == HOST_CONSOLE && hostWhy() == HOSTWHY_AUTH);
	hostEvent(HE_WEBUSB, 300);
	EXPECT(hostKind() == HOST_PC && hostWhy() == HOSTWHY_WEBUSB);
	// probe timer: no strong event, probe at 1000 -> PC after 5000 ms
	hostDetectInit(HOSTSET_AUTO, HOST_UNKNOWN);
	hostEvent(HE_PROBE, 1000);
	hostTick(1000 + HOST_PROBE_PC_MS - 1);
	EXPECT(hostKind() == HOST_UNKNOWN);
	hostTick(1000 + HOST_PROBE_PC_MS);
	EXPECT(hostKind() == HOST_PC && hostWhy() == HOSTWHY_PROBE);
	// a strong event landing during the probe window wins over the timer
	hostDetectInit(HOSTSET_AUTO, HOST_UNKNOWN);
	hostEvent(HE_PROBE, 1000);
	hostEvent(HE_AUTH, 2000);
	hostTick(1000 + HOST_PROBE_PC_MS + 100);
	EXPECT(hostKind() == HOST_CONSOLE);
	// manual setting forces the answer
	hostDetectInit(HOSTSET_CONSOLE, HOST_UNKNOWN);
	EXPECT(hostKind() == HOST_CONSOLE && hostWhy() == HOSTWHY_MANUAL);
	hostEvent(HE_MSOS2, 100); // auto events do not override the setting
	EXPECT(hostKind() == HOST_CONSOLE);
	hostSetSetting(HOSTSET_PC);
	EXPECT(hostKind() == HOST_PC);
	// remembered value from the last session
	hostDetectInit(HOSTSET_AUTO, HOST_PC);
	EXPECT(hostKind() == HOST_PC && hostWhy() == HOSTWHY_REMEMBERED);
	EXPECT(!hostDetectedFresh()); // remembered is not fresh this session
	hostEvent(HE_WEBUSB, 50);
	EXPECT(hostDetectedFresh());
	// host byte packing
	hostDetectInit(HOSTSET_AUTO, HOST_UNKNOWN);
	hostEvent(HE_MSOS2, 10);
	EXPECT(kbmPackByteForTest() == (HOST_PC | (HOSTSET_AUTO << 2) | (HOSTWHY_MSOS2 << 4)));
	return failures;
}

static int testPressure()
{
	PressureCfg off = { 0, 0, 0 };
	PressureCfg on = { 1, PRESS_SRC_LT, PRESS_PS3_CROSS };
	uint32_t b = TB_L2 | TB_A;
	uint8_t lt = 0x80, rt = 0x10;
	EXPECT(pressureTake(&off, &b, &lt, &rt) == 0);
	EXPECT(b == (TB_L2 | TB_A) && lt == 0x80); // off: nothing changes
	const uint8_t pv = pressureTake(&on, &b, &lt, &rt);
	EXPECT(pv == 0x80 && lt == 0 && rt == 0x10);
	EXPECT((b & TB_L2) == 0 && (b & TB_A)); // click bit dropped, others kept
	// field validity
	EXPECT(pressureFieldValid(PRESS_PS3, 0, 1) && !pressureFieldValid(PRESS_PS3, 0, 2));
	EXPECT(pressureFieldValid(PRESS_PS3, 2, PRESS_PS3_COUNT - 1));
	EXPECT(!pressureFieldValid(PRESS_PS3, 2, PRESS_PS3_COUNT));
	EXPECT(!pressureFieldValid(PRESS_MODES, 0, 1));
	// cfg load: 0xFF (short file) -> off
	uint8_t raw[3] = { 0xFF, 0xFF, 0xFF };
	PressureCfg c;
	pressureCfgLoad(&c, PRESS_PS3, raw);
	EXPECT(c.on == 0);
	raw[0] = 1; raw[1] = 1; raw[2] = 3;
	pressureCfgLoad(&c, PRESS_XOG, raw);
	EXPECT(c.on == 1 && c.src == PRESS_SRC_RT && c.target == 3);
	// DS3 apply: cross pressure byte at out[23], digital bit 0x40 in out[2]
	uint8_t out[48] = {};
	out[23] = 0x10;
	pressurePs3Apply(&on, 0x80, out);
	EXPECT(out[23] == 0x80); // raised, never lowered
	EXPECT(out[2] & 0x40);
	out[23] = 0xFF; // a physical press stays 0xFF
	pressurePs3Apply(&on, 0x05, out);
	EXPECT(out[23] == 0xFF);
	EXPECT(out[2] & 0x40); // 5 >= PRESS_DIGITAL_MIN? no: 5 < 10 -> bit stays from before
	// XOG apply
	uint8_t f[6] = { 0, 0, 0, 0, 0, 0 };
	uint8_t *fp[PRESS_XOG_COUNT] = { &f[0], &f[1], &f[2], &f[3], &f[4], &f[5] };
	PressureCfg xog = { 1, PRESS_SRC_LT, PRESS_XOG_WHITE };
	pressureXogApply(&xog, 0x42, fp);
	EXPECT(f[PRESS_XOG_WHITE] == 0x42 && f[0] == 0);
	pressureXogApply(&off, 0xFF, fp);
	EXPECT(f[PRESS_XOG_WHITE] == 0x42); // off: no change

	// the trackpads, cut by an X: left pad -> D-pad, right pad -> face buttons by place, pressed by force
	EXPECT(pressureFieldValid(PRESS_PS3, 1, PRESS_SRC_PADS) && !pressureFieldValid(PRESS_PS3, 1, PRESS_SRC_PADS + 1));
	pressurePadReset();
	PressureCfg pads = { 1, PRESS_SRC_PADS, 0 };
	PadPress pp;
	// a pad source leaves the triggers alone
	b = TB_L2; lt = 0x80; rt = 0x10;
	EXPECT(pressureTake(&pads, &b, &lt, &rt) == 0 && lt == 0x80 && (b & TB_L2));
	// setting off, or a trigger source: the pads are untouched
	b = TB_LPADT | TB_LPADC;
	EXPECT(!pressurePadsTake(&on, &b, 0, 30000, 16384, 0, 0, 0, &pp) && b == (TB_LPADT | TB_LPADC));
	// left pad touched high (y up) at half pressure, right pad on its left quarter, clicked
	b = TB_LPADT | TB_RPADT | TB_RPADC | TB_A;
	EXPECT(pressurePadsTake(&pads, &b, 1000, 20000, 16384, -20000, 3000, 9000, &pp));
	EXPECT(b == TB_A); // the pads' own bits are taken
	EXPECT(pp.v[0][0] == 127 && pp.v[0][1] == 0 && pp.v[0][2] == 0 && pp.v[0][3] == 0);
	EXPECT(pp.v[1][3] == 0xFF); // the click is a full press
	// the click set that pad's full scale: half of it now reads half
	b = TB_RPADT;
	pressurePadsTake(&pads, &b, 0, -20000, 4500, 0, -20000, 4500, &pp);
	EXPECT(pp.v[0][2] == 0 && pp.v[1][2] == 127); // the left pad is not touched; right bottom
	// never full short of the click
	b = TB_RPADT;
	pressurePadsTake(&pads, &b, 0, 0, 0, 20000, 0, 60000, &pp);
	EXPECT(pp.v[1][1] == 254);
	// a click on a light touch does not shrink the scale
	b = TB_RPADT | TB_RPADC;
	pressurePadsTake(&pads, &b, 0, 0, 0, 20000, 0, 100, &pp);
	b = TB_RPADT;
	pressurePadsTake(&pads, &b, 0, 0, 0, 20000, 0, 4500, &pp);
	EXPECT(pp.v[1][1] == 127);
	// DS3: left top -> Up (out[13], out[1] 0x10), right left -> Square (out[24], out[2] 0x80)
	PadPress q = {};
	q.v[0][0] = 0x60; q.v[1][3] = 0x08; q.v[1][0] = 0x30;
	uint8_t o3[48] = {};
	pressurePadsPs3Apply(&q, o3);
	EXPECT(o3[13] == 0x60 && (o3[1] & 0x10) && o3[24] == 0x08 && !(o3[2] & 0x80));
	EXPECT(o3[21] == 0x30 && (o3[2] & 0x10)); // top of the right pad: Triangle
	// Original Xbox: right pad top/right/bottom/left = Y/B/A/X, left pad as D-pad bits
	uint8_t a4[4] = {};
	uint8_t *const abxy[4] = { &a4[0], &a4[1], &a4[2], &a4[3] };
	PadPress x = {};
	x.v[0][1] = 0x40; x.v[0][3] = 0x05; x.v[1][0] = 0x50; x.v[1][2] = 0x70;
	EXPECT(pressurePadsXogApply(&x, abxy) == 2); // Right only: 5 is under PRESS_DIGITAL_MIN
	EXPECT(a4[3] == 0x50 && a4[0] == 0x70 && a4[1] == 0 && a4[2] == 0);
	pressurePadReset();
	return failures;
}

int main()
{
	testSetters();
	testSerialize();
	testChunkRoundTrip();
	testApply();
	testMacro();
	testTwoButtonBinds();
	testV3Migration();
	testChordNone();
	testLiveBody();
	testHostDetect();
	testPressure();
	if (failures) {
		printf("binds: %d FAILURES\n", failures);
		return 1;
	}
	printf("binds: all ok (blob %d B, %d chunks)\n", (int)BINDS_BLOB_BYTES,
	       (int)BINDS_CHUNKS);
	return 0;
}
'''

# small helper so the host test can read the packed host byte without dragging kbm_fw in
helper = r'''
#include "host_detect.h"
uint8_t kbmPackByteForTest()
{
	return (uint8_t)((hostKind() & 3) | ((hostSetting() & 3) << 2) |
			 (hostWhy() << 4));
}
'''


def main():
    with tempfile.TemporaryDirectory() as td:
        p = Path(td) / 'test.cpp'
        p.write_text(test + '\n' + helper)
        subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Wno-unused',
                        '-I' + str(r / 'OpenPuck'), str(p),
                        str(r / 'OpenPuck/binds.cpp'),
                        str(r / 'OpenPuck/host_detect.cpp'),
                        str(r / 'OpenPuck/pressure.cpp'),
                        str(r / 'OpenPuck/remap.cpp'),
                        '-o', td + '/test'], check=True)
        subprocess.run([td + '/test'], check=True)


if __name__ == '__main__':
    main()
