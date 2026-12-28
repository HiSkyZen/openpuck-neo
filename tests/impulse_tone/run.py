"""Impulse trigger tones (impulse_tone.cpp): with the default settings every frame is the one the tuned constants
gave (a frozen copy of that code), at every strength and rumble scale and over ramps and pulses; the settings'
validation, file format and update from the older strength; several pitch ranges with their hysteresis; the boosted
curve; and that hapticXboxGipRumble scales the grips, not the trackpads, by PSF_IMP_GAIN. The panel's copy of the
defaults, limits and update rule is compared in panel.cjs, with the lines this test prints with --vectors."""
from pathlib import Path
import re, subprocess, sys, tempfile

r = Path(__file__).resolve().parents[2]
src = r / 'OpenPuck'

test = r'''
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "impulse_tone.h"

// ---- the tuned tone, as it was before it had settings ----
struct Ref { bool on, high; int8_t gain; unsigned long sentMs; };
static int8_t refGain(uint8_t amp, uint16_t scalePct)
{
	uint32_t a = (uint32_t)amp * 65535u / 100u * scalePct / 200u;
	if (a > 65535u) a = 65535u;
	if (!a) return -128;
	int gain = 9;
	while (a < 32768u) { a <<= 1; gain -= 6; }
	static const uint16_t kStep[5] = { 36766, 41252, 46286, 51933, 58274 };
	for (int i = 0; i < 5; i++) if (a < kStep[i]) gain--;
	return (int8_t)gain;
}
static bool refTick(Ref *t, uint8_t side, uint8_t amp, uint16_t scalePct, unsigned long now, uint8_t p[9])
{
	unsigned ms = 120, hz = 160, lfo = 0, depth = 0;
	if (amp) {
		const int8_t gain = refGain(amp, scalePct);
		const unsigned long since = now - t->sentMs;
		const int step = abs(gain - t->gain);
		if (t->on && step < 4 && !(step >= 2 && since >= 32) && since < 50) return false;
		t->high = amp >= 50 - (t->on && t->high ? 5 : 0);
		const unsigned over = amp > 50 ? amp - 50 : 0;
		hz = t->high ? 200 + over * 20 / 50 : 160 + amp * 15 / 50;
		lfo = 20 + amp / 5; depth = 200;
		t->on = true; t->gain = gain; t->sentMs = now;
	} else {
		if (!t->on) return false;
		t->on = false; t->gain = -128; ms = 30;
	}
	const uint8_t f[9] = { side, (uint8_t)t->gain, (uint8_t)hz, 0, (uint8_t)ms, 0, (uint8_t)lfo, 0, (uint8_t)depth };
	memcpy(p, f, 9);
	return true;
}

static ImpToneCfg dflt() { ImpToneCfg c; impToneDefaults(&c); return c; }

static void sameAsTuned()
{
	const ImpToneCfg c = dflt();
	for (unsigned scale = 10; scale <= 500; scale += 10)
		for (unsigned amp = 1; amp <= 100; amp++) {
			ImpTone t = {}; Ref q = {}; uint8_t a[9], b[9];
			if (refGain((uint8_t)amp, (uint16_t)scale) == -128) continue;
			assert(impToneTick(c, &t, 1, (uint8_t)amp, (uint16_t)scale, 1000, a));
			assert(refTick(&q, 1, (uint8_t)amp, (uint16_t)scale, 1000, b));
			assert(!memcmp(a, b, 9));
		}
	// ramps, pulses, random moves and stops, polled every 1..12 ms
	srand(7);
	ImpTone t = {}; Ref q = {};
	unsigned long now = 0;
	int amp = 0, frames = 0;
	for (int i = 0; i < 400000; i++) {
		now += 1 + rand() % 12;
		switch (rand() % 40) {
		case 0: amp = rand() % 101; break;
		case 1: amp = 0; break;
		case 2: case 3: case 4: case 5: amp += rand() % 7 - 3; break;
		}
		if (amp < 0) amp = 0;
		if (amp > 100) amp = 100;
		uint8_t a[9] = {}, b[9] = {};
		const bool x = impToneTick(c, &t, 0, (uint8_t)amp, 200, now, a), y = refTick(&q, 0, (uint8_t)amp, 200, now, b);
		assert(x == y && !memcmp(a, b, 9));
		frames += x;
	}
	assert(frames > 10000);
}

static void validation()
{
	ImpToneCfg c = dflt();
	assert(impToneValid(c));
	uint8_t raw[IMT_LEN];
	memcpy(raw, &c, IMT_LEN);
	const uint8_t want[IMT_LEN] = { 9, 0, 20, 40, 200, 2, 160, 175, 200, 220, 0, 0, 0, 0, 50, 0, 0 };
	assert(!memcmp(raw, want, IMT_LEN));
#define BAD(edit) do { ImpToneCfg c = dflt(); edit; assert(!impToneValid(c)); } while (0)
#define GOOD(edit) do { ImpToneCfg c = dflt(); edit; assert(impToneValid(c)); } while (0)
	GOOD(c.level = -9); GOOD(c.level = 12); BAD(c.level = -10); BAD(c.level = 13);
	GOOD(c.curve = 1); BAD(c.curve = 2);
	GOOD((c.lfoLo = 0, c.lfoHi = 60)); BAD(c.lfoHi = 61); BAD(c.lfoLo = 41);
	GOOD(c.lfoDepth = 0); GOOD(c.lfoDepth = 255);
	BAD(c.ranges = 0); BAD(c.ranges = 5); BAD(c.ranges = 3); BAD(c.ranges = 1);
	GOOD((c.range[0].lo = 40, c.range[1].hi = 250)); BAD(c.range[0].lo = 39); BAD(c.range[1].hi = 251);
	BAD(c.range[0].lo = 176); GOOD(c.range[0].lo = 175);
	GOOD(c.split[0] = 1); GOOD(c.split[0] = 99); BAD(c.split[0] = 0); BAD(c.split[0] = 100);
	BAD(c.split[1] = 60); BAD(c.range[2].hi = 100);
	GOOD((c.ranges = 4, c.range[2] = { 100, 120 }, c.range[3] = { 230, 240 }, c.split[1] = 51, c.split[2] = 52));
	BAD((c.ranges = 3, c.range[2] = { 100, 120 }, c.split[1] = 50));
	GOOD((c.ranges = 1, c.range[1] = { 0, 0 }, c.split[0] = 0));
}

static void file()
{
	ImpToneCfg a[IMT_PROFILES], b[IMT_PROFILES];
	for (unsigned i = 0; i < IMT_PROFILES; i++) { a[i] = dflt(); a[i].level = (int8_t)(i - 4); }
	uint8_t f[IMT_FILE_BYTES + 1];
	impToneSerialize(a, f);
	assert(IMT_FILE_BYTES == 57 && f[0] == 0x54 && f[1] == 1 && f[2] == 3 && f[3] == 17);
	assert(impToneLoad(b, f, IMT_FILE_BYTES) && !memcmp(a, b, sizeof a));
	memset(b, 0x5A, sizeof b);
	assert(!impToneLoad(b, f, IMT_FILE_BYTES - 1) && !impToneLoad(b, f, 0));
	for (unsigned i = 0; i < IMT_FILE_BYTES; i++) {
		f[i] ^= 1;
		assert(!impToneLoad(b, f, IMT_FILE_BYTES));
		f[i] ^= 1;
	}
	assert(b[0].level == 0x5A);
	// one bad record costs that record only
	a[1].ranges = 9;
	impToneSerialize(a, f);
	const ImpToneCfg d = dflt();
	assert(impToneLoad(b, f, IMT_FILE_BYTES) && !memcmp(&b[0], &a[0], IMT_LEN) && !memcmp(&b[1], &d, IMT_LEN) &&
	       !memcmp(&b[2], &a[2], IMT_LEN));
	const int8_t lv[13] = { 9, -3, 3, 7, 9, 9, 9, 9, 9, 9, 9, 9, 9 };
	for (uint8_t g = 0; g < 13; g++) assert(impToneLevelFromGain(g) == lv[g]);
}

static void ranges()
{
	ImpToneCfg c = dflt();
	c.ranges = 4;
	c.range[0] = { 60, 80 }; c.range[1] = { 160, 175 }; c.range[2] = { 200, 220 }; c.range[3] = { 230, 230 };
	c.split[0] = 20; c.split[1] = 50; c.split[2] = 90;
	assert(impToneValid(c));
	auto fresh = [&](uint8_t amp) { ImpTone t = {}; return (int)impToneHz(c, &t, amp); };
	assert(fresh(1) == 61 && fresh(19) == 79 && fresh(20) == 160 && fresh(49) == 174 && fresh(50) == 200 &&
	       fresh(89) == 219 && fresh(90) == 230 && fresh(100) == 230);
	// each start holds 5 % below itself, only while the tone plays
	ImpTone t = {}; t.on = true;
	assert(impToneHz(c, &t, 90) == 230 && t.range == 3);
	assert(impToneHz(c, &t, 85) == 230 && t.range == 3);
	assert(impToneHz(c, &t, 84) == 217 && t.range == 2);
	assert(impToneHz(c, &t, 89) == 219 && t.range == 2);
	assert(impToneHz(c, &t, 45) == 200 && t.range == 2);
	assert(impToneHz(c, &t, 10) < 80 && t.range == 0);
	t.range = 3; t.on = false;
	assert(impToneHz(c, &t, 86) == 218 && t.range == 2);
	// starts closer together than the hysteresis, and every other record the settings accept: always inside a range
	srand(3);
	for (int n = 0; n < 200000; n++) {
		ImpToneCfg x = dflt();
		x.ranges = (uint8_t)(1 + rand() % 4);
		int s = 0;
		for (int i = 0; i < 4; i++) {
			const uint8_t lo = (uint8_t)(40 + rand() % 211);
			x.range[i] = i < x.ranges ? ImpToneRange{ lo, (uint8_t)(lo + rand() % (251 - lo)) } : ImpToneRange{ 0, 0 };
			if (i) { s += 1 + rand() % 30; x.split[i - 1] = i < x.ranges ? (uint8_t)s : 0; }
		}
		assert(impToneValid(x));
		ImpTone q = {};
		for (int k = 0; k < 6; k++) {
			q.on = k > 0;
			const uint8_t hz = impToneHz(x, &q, (uint8_t)(1 + rand() % 100));
			assert(q.range < x.ranges && hz >= x.range[q.range].lo && hz <= x.range[q.range].hi);
		}
	}
	// a changed record while the tone plays in a range that is gone
	ImpToneCfg one = dflt(); one.ranges = 1; one.range[1] = { 0, 0 }; one.split[0] = 0;
	ImpTone g = {}; g.on = true; g.range = 3;
	assert(impToneHz(one, &g, 100) == 175 && g.range == 0);
}

static void curve()
{
	ImpToneCfg c = dflt();
	assert(impToneGain(c, 100, 200) == 9 && impToneGain(c, 50, 200) == 3 && impToneGain(c, 1, 200) == -30);
	c.curve = IMT_CURVE_BOOST;
	assert(impToneGain(c, 100, 200) == 9 && impToneGain(c, 50, 200) == 6 && impToneGain(c, 1, 200) == -10);
	c.level = 12;
	int8_t last = -128;
	for (uint8_t a = 1; a <= 100; a++) { const int8_t g = impToneGain(c, a, 200); assert(g >= last && g <= 12); last = g; }
	// a strength scaled to nothing cuts the tone once and stays silent
	ImpTone t = {}; uint8_t p[9];
	assert(impToneTick(c, &t, 0, 50, 200, 100, p) && impToneTick(c, &t, 0, 50, 0, 101, p) && p[1] == 0x80);
	assert(!impToneTick(c, &t, 0, 50, 0, 200, p));
}

// ---- hapticXboxGipRumble, as shipped ----
#define NSLOT 4
enum { TRIG_HAPTICS_OFF, TRIG_HAPTICS_TRACKPADS, TRIG_HAPTICS_GRIPS, TRIG_HAPTICS_BOTH };
#define IMP_GAIN_DEFAULT 4u
static uint8_t g_trigHaptics, g_impulseGain;
struct TrigToneState { uint8_t amp[2]; unsigned long received; ImpTone tone[2]; };
static TrigToneState g_trigTone[NSLOT];
static uint32_t __get_PRIMASK() { return 0; }
static void __disable_irq() {}
static void __set_PRIMASK(uint32_t) {}
static unsigned long millis() { return 5; }
static unsigned gl, gr;
static void hapticRumbleGrip(uint16_t l, uint16_t r, uint8_t) { gl = l; gr = r; }
@SCALE@
@RUMBLE@
static void routing()
{
	const unsigned half = 50u * 65535u / 100u;
	for (uint8_t mode = 0; mode < 4; mode++)
		for (uint8_t gain = 1; gain <= 12; gain++) {
			memset(g_trigTone, 0, sizeof g_trigTone);
			g_trigHaptics = mode; g_impulseGain = gain;
			hapticXboxGipRumble(1, 0, 0, 50, 20);
			const unsigned g50 = 50u * gain / 4u > 100u ? 100u : 50u * gain / 4u;
			assert(gl == (mode & 2 ? g50 * 65535u / 100u : 0u));
			// as the game sent it, whatever the grips' strength; hapticTrigTask plays it where the output says so
			assert(g_trigTone[1].amp[0] == 50 && g_trigTone[1].amp[1] == 20);
			if (gain == 4 && (mode & 2)) assert(gl == half);
		}
	(void)gr;
}

int main(int argc, char **)
{
	if (argc > 1) {
		// random records and the verdict, then the update levels: panel.cjs reads them
		srand(11);
		for (int n = 0; n < 4000; n++) {
			ImpToneCfg c = dflt();
			uint8_t b[IMT_LEN];
			memcpy(b, &c, IMT_LEN);
			for (int k = rand() % 4; k > 0; k--) b[rand() % IMT_LEN] = (uint8_t)(rand() % (rand() % 2 ? 256 : 70));
			memcpy(&c, b, IMT_LEN);
			for (unsigned i = 0; i < IMT_LEN; i++) printf("%u ", b[i]);
			printf("%d\n", impToneValid(c));
		}
		for (uint8_t g = 0; g < 13; g++) printf("gain %u %d\n", g, impToneLevelFromGain(g));
		return 0;
	}
	sameAsTuned(); validation(); file(); ranges(); curve(); routing();
	puts("impulse_tone: all checks passed");
}
'''


def cut(text, head):
    i = text.index(head)
    return text[i:text.index('\n}\n', i) + 3]


h = (src / 'haptics.cpp').read_text(encoding='utf-8')
scale = next(cut(t, m.group(0)) for t in ((src / 'haptics.h').read_text(encoding='utf-8'), h)
             for m in [re.search(r'^(?:static )?(?:inline )?uint8_t impulseScale\(', t, re.M)] if m)
test = test.replace('@SCALE@', scale).replace('@RUMBLE@', cut(h, 'void hapticXboxGipRumble('))
# the trackpad tones carry the running profile's settings
task = cut(h, 'static void hapticTrigTask()')
assert 'impToneTick(impToneLive(),' in task and 'g_impulseGain' not in task

with tempfile.TemporaryDirectory() as td:
    d = Path(td)
    (d / 't.cpp').write_text(test, encoding='utf-8')
    subprocess.run(['g++', '-std=c++11', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I', str(src), str(d / 't.cpp'), str(src / 'impulse_tone.cpp'),
                    '-o', str(d / 't')], check=True)
    subprocess.run([str(d / 't')] + sys.argv[1:], check=True)
