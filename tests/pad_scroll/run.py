"""Trackpad scroll wheel (pad_scroll.h): Lizard mode's left-pad scroll and Xbox mode's trackpad mouse share it.

Compiles the real pad_scroll.h and pins:
  - a touch-down records its start point and never scrolls; lifting the finger scrolls nothing;
  - finger up (+Y) scrolls up (+wheel), down scrolls down, scaled by the trackpad mouse speed (g_mDiv x 24 per
    notch), the fraction carried to the next report;
and checks the sources that use it:
  - Xbox mode (mode_xinput.cpp): the left pad scrolls only with the profile switch on (g_padScroll, PSF_X_SCROLL)
    and the left pad left to the mouse (g_padStick[0] == PS_OFF), slot 0 only, and the wheel reaches the report;
  - the USB descriptor does not change: the Xbox mouse interface is still TinyUSB's boot mouse, which already
    carries the wheel byte (hid_mouse_report_t.wheel);
  - Lizard mode (mode_lizard.cpp) uses the same helper.

  python3 tests/pad_scroll/run.py
"""
from pathlib import Path
import re, subprocess, tempfile

r = Path(__file__).resolve().parents[2]
O = r / 'OpenPuck'

test = r'''
#include <cassert>
#include "pad_scroll.h"

int main()
{
	const int div = 64, notch = div * 24; // 1536 pad units per notch at the default speed
	PadScrollPad p = {};
	float acc = 0;
	// touch-down: no travel yet
	acc += padScrollStep(p, true, 1000, div);
	assert(acc == 0 && p.touch && p.y == 1000);
	// up by one and a half notches: one notch out, half kept
	acc += padScrollStep(p, true, 1000 + notch + notch / 2, div);
	assert(padScrollTake(acc) == 1);
	assert(acc > 0.49f && acc < 0.51f);
	// another half: the carry completes the next notch
	acc += padScrollStep(p, true, 1000 + 2 * notch, div);
	assert(padScrollTake(acc) == 1);
	// down three notches
	acc = 0;
	acc += padScrollStep(p, true, 1000 - notch, div);
	assert(padScrollTake(acc) == -3);
	// lift-off scrolls nothing, and the next touch-down starts afresh wherever it lands
	acc = 0;
	acc += padScrollStep(p, false, 30000, div);
	assert(acc == 0 && !p.touch);
	acc += padScrollStep(p, true, -30000, div);
	assert(acc == 0);
	// a faster trackpad mouse (smaller divider) scrolls more for the same travel
	PadScrollPad q = {};
	float fast = 0;
	padScrollStep(q, true, 0, 16);
	fast += padScrollStep(q, true, notch, 16);
	assert(padScrollTake(fast) == 4);
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    p = Path(td) / 'test.cpp'
    p.write_text(test)
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I' + str(O), str(p), '-o', td + '/test'], check=True)
    subprocess.run([td + '/test'], check=True, env={'ASAN_OPTIONS': 'detect_leaks=0'})

xi = (O / 'mode_xinput.cpp').read_text()
mouse = xi[xi.index('static void rfXboxMouse('):xi.index('// ===================== IController')]
assert re.search(r'g_padScroll\s*&&\s*g_padStick\[0\]\s*==\s*PS_OFF\s*&&\s*\(b & TB_LPADT\)', mouse), 'Xbox scroll gate'
assert 'padScrollStep(lps, ltouch, s16off(r, 18), g_mDiv)' in mouse, 'left pad Y (raw offset 18) feeds the wheel'
assert 'm.wheel = (int8_t)dw;' in mouse and re.search(r'if \(dx \|\| dy \|\| dw \|\| mb != pmb\)', mouse)
assert 'static const uint8_t MOUSE_HID_DESC[] = { TUD_HID_REPORT_DESC_MOUSE() };' in xi, 'Xbox mouse descriptor unchanged'
assert re.search(r'if \(slot == 0\)\s*\n\s*rfXboxMouse\(rep\)', xi), 'slot 0 drives the one mouse'
lz = (O / 'mode_lizard.cpp').read_text()
assert 'padScrollStep(lps[s], ltouch, in.lpy, g_mDiv)' in lz and 'dw = padScrollTake(sacc);' in lz
fw = (O / 'profset_fw.cpp').read_text()
assert 'g_padScroll = r.v[PSF_X_SCROLL];' in fw and 'r.v[PSF_X_SCROLL] = g_padScroll;' in fw
print('pad scroll: Lizard and Xbox share the left-pad wheel; Xbox gates it on the profile switch, descriptor unchanged')
