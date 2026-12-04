"""DualSense Edge mode identity, extra buttons (Paddles + Fn), and trackpad
suppression tests.

Compiles config.h / triton.h on the host and verifies:
  - MODE_PS5_EDGE (22) and MODE_PS5_EDGE_GAME (23) helpers;
  - Edge default back mapping (L4=Left Paddle, R4=Right Paddle, L5=Left Fn,
    R5=Right Fn) mapped onto USB report 0x01 byte 10 (out[9] bits 4..7);
  - Native toggle OFF passes back buttons through to standard Button map;
  - Trackpad click/touch/split mappings (top=Paddle, bottom=Fn) set consumeBtn
    and suppressPad cleanly;
  - Holding CHORD_BACK4 preserves shortcut masking (consumeBtn &= live).

  python3 tests/ps5_edge/run.py
"""

from pathlib import Path
import subprocess
import tempfile

r = Path(__file__).resolve().parents[2]

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "config.h"
#include "triton.h"

uint8_t g_shortcutFlags = SHORTCUT_ENABLED;
uint8_t g_qamSelect = 0;
uint8_t g_gestureMod = GESTURE_MOD_FOLLOW;
uint32_t g_gestureMask = 0;
uint32_t g_paddlePark[4] = {};

static uint8_t edgeOut9(uint8_t extMask)
{
	uint8_t out9 = 0;
	if (extMask & 0x01u)
		out9 |= 0x40u; // Left Paddle
	if (extMask & 0x02u)
		out9 |= 0x80u; // Right Paddle
	if (extMask & 0x04u)
		out9 |= 0x10u; // Left Fn
	if (extMask & 0x08u)
		out9 |= 0x20u; // Right Fn
	return out9;
}

int main()
{
	// Mode classification helpers
	assert(modeIsDualSenseEdge(MODE_PS5_EDGE));
	assert(modeIsDualSenseEdge(MODE_PS5_EDGE_GAME));
	assert(!modeIsDualSenseEdge(MODE_PS5));
	assert(!modeIsDualSenseEdge(MODE_PS5_GAME));
	assert(modeIsPS(MODE_PS5_EDGE) && !modeIsCleanPS(MODE_PS5_EDGE));
	assert(modeIsPS(MODE_PS5_EDGE_GAME) && modeIsCleanPS(MODE_PS5_EDGE_GAME));
	assert(etypeForMode(MODE_PS5_EDGE) == ET_DS5);
	assert(etypeForMode(MODE_PS5_EDGE_GAME) == ET_DS5);

	// DualSense Edge split: L top=Left Paddle(0), L bot=Left Fn(2), R top=Right Paddle(1), R bot=Right Fn(3)
	const uint8_t edgeSplit[4] = { 0, 2, 1, 3 };
	const uint8_t backDef[4] = { 1, 2, 3, 4 };
	const uint8_t padOff[2] = { EXT_PAD_OFF, EXT_PAD_OFF };
	uint8_t ext = 0, sup = 0;
	uint32_t consume = 0;

	// Default back mapping -> out[9] bits 4..7
	extEvalButtons(TB_L4 | TB_R5, 0, 0, 1, backDef, padOff, edgeSplit, &ext, &consume, &sup);
	assert(edgeOut9(ext) == (0x40u | 0x20u)); // Left Paddle | Right Fn
	assert((consume & (TB_L4 | TB_R4 | TB_L5 | TB_R5)) == (TB_L4 | TB_R4 | TB_L5 | TB_R5));
	assert(sup == 0);

	extEvalButtons(TB_R4 | TB_L5, 0, 0, 1, backDef, padOff, edgeSplit, &ext, &consume, &sup);
	assert(edgeOut9(ext) == (0x80u | 0x10u)); // Right Paddle | Left Fn

	// Native OFF -> nothing consumed, no extra Edge buttons
	extEvalButtons(TB_L4 | TB_R4 | TB_L5 | TB_R5, 0, 0, 0, backDef, padOff, edgeSplit, &ext, &consume, &sup);
	assert(ext == 0 && consume == 0 && sup == 0);

	// Trackpad split click on left pad, split touch on right pad
	const uint8_t padSplit[2] = { EXT_PAD_SPLIT_CLICK, EXT_PAD_SPLIT_TOUCH };
	extEvalButtons(TB_LPADC | TB_RPADT, -8000, 9000, 0, backDef, padSplit, edgeSplit, &ext, &consume, &sup);
	// Left click bottom -> Left Fn (0x10); Right touch top -> Right Paddle (0x80)
	assert(edgeOut9(ext) == (0x10u | 0x80u));
	assert((consume & TB_LPADC) == TB_LPADC);
	assert(sup == 0x02u); // right pad touch suppressed

	// Back-4 chord held -> shortcutHostButtonsParked strips CHORD_BACK4, so Edge buttons stay 0 and consumeBtn &= live keeps chord intact
	uint32_t rawChord = CHORD_BACK4 | TB_A;
	uint32_t live = shortcutHostButtonsParked(0, rawChord);
	assert((live & CHORD_BACK4) == 0);
	extEvalButtons(live, 0, 0, 1, backDef, padOff, edgeSplit, &ext, &consume, &sup);
	consume &= live;
	assert(ext == 0);
	assert((rawChord & ~consume) == rawChord);

	puts("ps5_edge: all tests passed");
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    src = Path(td) / 'test.cpp'
    exe = Path(td) / 'test'
    src.write_text(test, encoding='utf-8')
    subprocess.run(
        ['g++', '-std=c++14', '-Wall', '-Wextra', '-I', str(r / 'OpenPuck'),
         str(src), '-o', str(exe)],
        check=True,
    )
    subprocess.run([str(exe)], check=True)
