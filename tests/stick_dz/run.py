# Stick deadzone (gamepad_util.h stickDeadzone): sliced verbatim out of the header and run on the host.
from pathlib import Path
import subprocess, tempfile

root = Path(__file__).resolve().parents[2]
h = (root / 'OpenPuck/gamepad_util.h').read_text()
fn = h[h.index('// STICK_DZ_BEGIN'):h.index('// STICK_DZ_END')]

src = '''#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#define STICK_DZ_MAX 50
''' + fn + '''
static void dz(int16_t x, int16_t y, uint8_t pct, int16_t *ox, int16_t *oy)
{
	*ox = x;
	*oy = y;
	stickDeadzone(ox, oy, pct);
}

int main()
{
	int16_t x, y;
	// 0 = off: every value passes through untouched
	for (int v = -32768; v <= 32767; v += 97) {
		dz((int16_t)v, (int16_t)(v / 3), 0, &x, &y);
		assert(x == v && y == v / 3);
	}
	// inside the circle reads centered, on both axes and diagonally
	dz(3200, 0, 10, &x, &y);
	assert(x == 0 && y == 0);
	dz(-2300, 2300, 10, &x, &y); // radius ~3253 < 3277
	assert(x == 0 && y == 0);
	// just past the edge the output starts from ~0: no step
	dz(3300, 0, 10, &x, &y);
	assert(x > 0 && x < 40 && y == 0);
	// continuity: output rises monotonically across the whole travel, in small steps
	int prev = 0;
	for (int v = 0; v <= 32767; v += 16) {
		dz((int16_t)v, 0, 20, &x, &y);
		assert(x >= prev && x - prev <= 22);
		prev = x;
	}
	// full deflection still reaches full scale, both signs, at every setting
	for (int p = 1; p <= STICK_DZ_MAX; p++) {
		dz(32767, 0, (uint8_t)p, &x, &y);
		assert(x == 32767 && y == 0);
		dz(0, -32767, (uint8_t)p, &x, &y);
		assert(x == 0 && y == -32767);
	}
	// a diagonal keeps its direction; a corner past the circle is clamped, not wrapped
	dz(20000, 20000, 15, &x, &y);
	assert(x == y && x > 0);
	dz(32767, 32767, 30, &x, &y);
	assert(x == 32767 && y == 32767);
	dz(-32768, -32768, 30, &x, &y);
	assert(x == -32767 && y == -32767);
	// settings above the maximum act as the maximum
	dz(16000, 0, 200, &x, &y);
	assert(x == 0);
	puts("stick deadzone: off passes through, inside reads 0, no step at the edge, full deflection kept");
	return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
    f = Path(td) / 'test.cpp'
    f.write_text(src)
    subprocess.run(['g++', '-std=c++11', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', str(f), '-o', td + '/test'], check=True)
    subprocess.run([td + '/test'], check=True)
