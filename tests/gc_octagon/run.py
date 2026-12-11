"""GameCube virtual octagonal gate (gc_octagon.cpp): the octagon's corners and sides in every quadrant, the
neutral point, the clamp of large inputs, notch entry / exit hysteresis with one event per entry, notch haptics
without the snap, edge contact on a trackpad, the actuator each event plays on (stick: Main left / C right;
trackpad: the pad touched, also when crossed over), whole-vector pad priority and the hand-back to the stick on
release, the last-touched pad winning a shared stick, the 40 ms repeat limit, the four Adapter ports kept apart,
the 0x83 gain curve, and that only the GameCube input path calls it (the other modes keep padStickBlend)."""
from pathlib import Path
import re, shutil, subprocess, tempfile

r = Path(__file__).resolve().parents[2]
src = r / 'OpenPuck'

test = r'''
#include <cassert>
#include <cmath>
#include <cstdio>
#include "gc_octagon.h"

static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
static const float D2R = 3.14159265f / 180.0f;

static GcoSettings dflt() { GcoSettings s = GCO_DEFAULT_SETTINGS; return s; }
static GcoGeom geomOf(const GcoSettings &s) { GcoGeom g; gcoGeomFrom(s, &g); return g; }
// a point at angle deg and length len
static void at(float deg, float len, float *x, float *y) { *x = len * std::cos(deg * D2R); *y = len * std::sin(deg * D2R); }

static void geometry()
{
	GcoSettings s = dflt();
	s.snap = 0; s.notchHap = 0; s.exitHap = 0;
	GcoGeom g = geomOf(s);
	// octants in every quadrant
	assert(gcoOctant(1, 0.1f) == 0 && gcoOctant(0.1f, 1) == 1 && gcoOctant(-0.1f, 1) == 2 && gcoOctant(-1, 0.1f) == 3);
	assert(gcoOctant(-1, -0.1f) == 4 && gcoOctant(-0.1f, -1) == 5 && gcoOctant(0.1f, -1) == 6 && gcoOctant(1, -0.1f) == 7);
	// the eight corners sit on the gate (rho 1), the side midpoints at cos(22.5) of the corner radius
	for (int k = 0; k < 8; k++) {
		float ux, uy; gcoCorner(k, &ux, &uy);
		assert(near(gcoRho(g, ux, uy), 1.0f));
		float x, y; at(22.5f + 45.0f * k, 1.0f, &x, &y);
		assert(near(gcoRho(g, x, y), 1.0f / std::cos(22.5f * D2R), 2e-3f));
	}
	// neutral point and small inputs pass unchanged
	GcoTrack t; gcoTrackReset(&t);
	GcoMapOut o = gcoMap(g, &t, 0, 0);
	assert(o.x == 0 && o.y == 0 && o.notch == -1);
	o = gcoMap(g, &t, 0.3f, -0.2f);
	assert(near(o.x, 0.3f) && near(o.y, -0.2f));
	// a full push between two corners is clamped onto the side, keeping its direction (sign in every quadrant)
	for (int q = 0; q < 4; q++) {
		float x, y; at(22.5f + 90.0f * q, 1.0f, &x, &y);
		o = gcoMap(g, &t, x, y);
		const float len = std::sqrt(o.x * o.x + o.y * o.y);
		assert(near(len, std::cos(22.5f * D2R), 2e-3f));
		assert((o.x > 0) == (x > 0) && (o.y > 0) == (y > 0));
		assert(near(gcoRho(g, o.x, o.y), 1.0f));
	}
	// axis and diagonal inputs at full scale stay on their corner; a huge input lands on the gate
	o = gcoMap(g, &t, 1.0f, 0); assert(near(o.x, 1) && near(o.y, 0));
	o = gcoMap(g, &t, 0.7071f, 0.7071f); assert(near(o.x, 0.7071f) && near(o.y, 0.7071f));
	o = gcoMap(g, &t, -3.0f, -0.2f); assert(near(gcoRho(g, o.x, o.y), 1.0f) && o.x < 0 && o.y < 0);
	assert(o.rawRho > 2.5f); // the raw radius is kept for the edge contact
	// a not-quite-regular gate: smaller diagonal corners
	s.diagPct = 80; g = geomOf(s);
	o = gcoMap(g, &t, 1.0f, 1.0f);
	assert(near(std::sqrt(o.x * o.x + o.y * o.y), 0.8f) && near(o.x, o.y));
	o = gcoMap(g, &t, 0, -1.0f); assert(near(o.y, -1.0f));
	// gate off: no clamp at all
	s.gate = 0; g = geomOf(s);
	o = gcoMap(g, &t, 0.9f, 0.9f); assert(near(o.x, 0.9f) && near(o.y, 0.9f));
}

static void notches()
{
	GcoSettings s = dflt();
	GcoGeom g = geomOf(s);
	GcoTrack t; gcoTrackReset(&t);
	float x, y;
	// inside the snap radius nothing latches, the small angle stays as it is
	at(93, 0.5f, &x, &y); GcoMapOut o = gcoMap(g, &t, x, y);
	assert(o.notch == -1 && !o.notchIn && near(o.x, x));
	// at the rim within 4 degrees: corner 2 (up), the output turned onto it, one entry
	at(93, 1.0f, &x, &y); o = gcoMap(g, &t, x, y);
	assert(o.notch == 2 && o.notchIn && near(o.x, 0, 1e-4f) && near(o.y, 1.0f));
	// held there or moved inside the exit angle: no new entry (no repeated tick)
	for (int i = 0; i < 5; i++) { at(93.5f - i * 0.2f, 1.0f, &x, &y); o = gcoMap(g, &t, x, y); assert(o.notch == 2 && !o.notchIn && !o.notchOut); }
	// between 4 and 7 degrees it stays latched, the pull fading: at 5.5 degrees about half way
	at(95.5f, 1.0f, &x, &y); o = gcoMap(g, &t, x, y);
	assert(o.notch == 2 && !o.notchIn);
	{ const float a = std::atan2(o.y, o.x) / D2R; assert(a > 91.0f && a < 95.0f); }
	// a fresh approach at 5.5 degrees does not latch (entry 4)
	GcoTrack t2; gcoTrackReset(&t2); o = gcoMap(g, &t2, x, y); assert(o.notch == -1 && !o.notchIn);
	// past 7 degrees it lets go, continuously (the output is the gated input there)
	at(97.5f, 1.0f, &x, &y); o = gcoMap(g, &t, x, y);
	assert(o.notch == -1 && o.notchOut && !o.notchIn);
	{ const float a = std::atan2(o.y, o.x) / D2R; assert(near(a, 97.5f, 0.05f)); }
	// back to 6 degrees: not again until within 4
	at(96, 1.0f, &x, &y); o = gcoMap(g, &t, x, y); assert(o.notch == -1 && !o.notchIn);
	at(93.8f, 1.0f, &x, &y); o = gcoMap(g, &t, x, y); assert(o.notch == 2 && o.notchIn);
	// pulling in under the snap radius (with its hysteresis) lets go too
	at(90, 0.88f, &x, &y); o = gcoMap(g, &t, x, y); assert(o.notch == 2);
	at(90, 0.80f, &x, &y); o = gcoMap(g, &t, x, y); assert(o.notch == -1 && o.notchOut);
	// sweeping round the rim enters each of the eight corners once, in every quadrant, signs intact
	gcoTrackReset(&t);
	int entries = 0, last = -1;
	for (float a = 0.5f; a < 350.0f; a += 0.5f) {
		at(a, 1.0f, &x, &y); o = gcoMap(g, &t, x, y);
		if (o.notchIn) { entries++; assert(o.notch != last); last = o.notch; }
		if (o.notch >= 0) { float ux, uy; gcoCorner(o.notch, &ux, &uy); assert(ux * o.x + uy * o.y > 0); }
	}
	assert(entries == 8); // corner 0 at the first sample (0.5 degrees), then 1..7
	// Virtual Notches off, Notch Haptics on: the notch is still detected, the output not turned
	s.snap = 0; g = geomOf(s); gcoTrackReset(&t);
	at(43, 1.0f, &x, &y); o = gcoMap(g, &t, x, y);
	assert(o.notch == 1 && o.notchIn);
	{ const float a = std::atan2(o.y, o.x) / D2R; assert(near(a, 43.0f, 0.05f)); }
	// everything about notches off: nothing tracked
	s.notchHap = 0; s.exitHap = 0; g = geomOf(s); gcoTrackReset(&t);
	o = gcoMap(g, &t, x, y); assert(o.notch == -1 && !o.notchIn);
	// snap without the gate: turned onto the corner, keeping its length
	s = dflt(); s.gate = 0; g = geomOf(s); gcoTrackReset(&t);
	at(182, 0.95f, &x, &y); o = gcoMap(g, &t, x, y);
	assert(o.notch == 4 && near(o.x, -0.95f) && near(o.y, 0, 1e-4f));
}

static void edges()
{
	GcoGeom g = geomOf(dflt());
	GcoTrack t; gcoTrackReset(&t);
	GcoMapOut o = gcoMap(g, &t, 0.5f, 0); assert(!o.edgeIn);
	o = gcoMap(g, &t, 1.05f, 0); assert(o.edgeIn && near(o.x, 1.0f));
	// sliding along the edge: no repeat (no continuous buzz), new corners still enter
	for (float a = 0; a < 40; a += 1) { float x, y; at(a, 1.1f, &x, &y); o = gcoMap(g, &t, x, y); assert(!o.edgeIn); }
	// in a little: still on (hysteresis), in far enough: off, out again: a new contact
	o = gcoMap(g, &t, 0.97f, 0); assert(!o.edgeIn);
	o = gcoMap(g, &t, 0.90f, 0); o = gcoMap(g, &t, 1.0f, 0); assert(o.edgeIn);
	// the contact point apart from the clamp: at 90 % the edge is felt before the output reaches the gate
	GcoSettings s = dflt(); s.edgePct = 90; g = geomOf(s); gcoTrackReset(&t);
	o = gcoMap(g, &t, 0.92f, 0); assert(o.edgeIn && near(o.x, 0.92f));
}

static GcoFrameIn frame()
{
	GcoFrameIn in = {};
	in.padStick[0] = 1; // left pad -> Main
	in.padStick[1] = 2; // right pad -> C
	return in;
}
static int16_t S(float v) { return (int16_t)std::lrint(v * 32767.0f); }
static int16_t P(float v) { return (int16_t)std::lrint(v * kGcoPadCal.sx); } // pad units for a normalized value

static void frames()
{
	GcoSettings set[2] = { dflt(), dflt() };
	GcoGeom geom[2]; gcoGeomFrom(set[0], &geom[0]); gcoGeomFrom(set[1], &geom[1]);
	GcoSlot sl; gcoSlotReset(&sl);
	GcoFrameOut out;
	uint32_t now = 1000;
	GcoFrameIn in = frame();

	// physical Main stick into the up notch: one notch tick on the LEFT pad; C stick into a notch: RIGHT pad
	in.stick[0][1] = 32767;
	gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.nEvents == 1 && out.ev[0].type == GCO_EV_NOTCH && out.ev[0].side == GCO_SIDE_L && out.ev[0].stick == GCO_MAIN);
	assert(out.src[0] == GCO_SRC_STICK && out.stick[0][1] == 32767);
	now += 100; gcoFrame(&sl, in, geom, set, now, &out); assert(out.nEvents == 0); // held: no repeat
	in.stick[1][0] = -32767;
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.nEvents == 1 && out.ev[0].side == GCO_SIDE_R && out.ev[0].stick == GCO_C);

	// left pad touched: its whole vector drives Main (not per-axis blending with the stick at full up)
	in.touch[0] = true; in.pad[0][0] = P(0.3f); in.pad[0][1] = P(0.0f);
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.src[0] == GCO_SRC_LPAD && std::abs(out.stick[0][0] - S(0.3f)) <= 2 && out.stick[0][1] == 0);
	// out to the edge and past it: edge contact on the LEFT pad, output held on the gate
	in.pad[0][0] = P(1.08f);
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.stick[0][0] == 32767);
	// at 0 degrees that is also the right notch: the notch wins the frame (one event)
	assert(out.nEvents == 1 && out.ev[0].type == GCO_EV_NOTCH && out.ev[0].side == GCO_SIDE_L);
	// release: Main goes straight back to the physical stick (still up), nothing stuck at the last touch
	in.touch[0] = false;
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.src[0] == GCO_SRC_STICK && out.stick[0][1] == 32767 && out.stick[0][0] == 0 && out.nEvents == 0);
	// a pad between corners at the edge: edge contact only
	in.touch[0] = true; in.pad[0][0] = 0; in.pad[0][1] = 0;
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	{ float x, y; at(22.5f, 1.1f, &x, &y); in.pad[0][0] = P(x); in.pad[0][1] = P(y); }
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.nEvents == 1 && out.ev[0].type == GCO_EV_EDGE && out.ev[0].side == GCO_SIDE_L);
	in.touch[0] = false; now += 100; gcoFrame(&sl, in, geom, set, now, &out);

	// crossed over: left pad -> C, right pad -> Main. The touched pad's actuator plays, not the stick's side
	in = frame(); in.padStick[0] = 2; in.padStick[1] = 1;
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	in.touch[0] = true; in.pad[0][0] = 0; in.pad[0][1] = P(1.0f);
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.src[1] == GCO_SRC_LPAD && out.nEvents == 1 && out.ev[0].stick == GCO_C && out.ev[0].side == GCO_SIDE_L);
	in.touch[1] = true; in.pad[1][0] = P(-1.0f); in.pad[1][1] = 0;
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.src[0] == GCO_SRC_RPAD && out.nEvents == 1 && out.ev[0].stick == GCO_MAIN && out.ev[0].side == GCO_SIDE_R);

	// both pads on Main: the one touched last wins; touched in the same frame: the left one
	in = frame(); in.padStick[0] = 1; in.padStick[1] = 1;
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	in.touch[0] = in.touch[1] = true; in.pad[0][0] = P(0.2f); in.pad[1][0] = P(-0.2f);
	now += 100; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.src[0] == GCO_SRC_LPAD);
	in.touch[0] = false; now += 100; gcoFrame(&sl, in, geom, set, now, &out); assert(out.src[0] == GCO_SRC_RPAD);
	in.touch[0] = true; now += 100; gcoFrame(&sl, in, geom, set, now, &out); assert(out.src[0] == GCO_SRC_LPAD);
	in.touch[0] = false; now += 100; gcoFrame(&sl, in, geom, set, now, &out); assert(out.src[0] == GCO_SRC_RPAD);
	// a pad not mapped to a stick never takes it
	in = frame(); in.padStick[0] = 0; in.touch[0] = true; in.pad[0][0] = P(1.0f); in.stick[0][0] = S(0.1f);
	now += 100; gcoFrame(&sl, in, geom, set, now, &out); assert(out.src[0] == GCO_SRC_STICK && out.stick[0][0] == S(0.1f));

	// the repeat limit: two notches 20 ms apart on one stick -> one event; 40 ms later -> allowed
	gcoSlotReset(&sl); in = frame();
	in.stick[0][0] = 32767; now = 5000; gcoFrame(&sl, in, geom, set, now, &out); assert(out.nEvents == 1);
	{ float x, y; at(45, 1.0f, &x, &y); in.stick[0][0] = S(x); in.stick[0][1] = S(y); }
	now += 20; gcoFrame(&sl, in, geom, set, now, &out); assert(out.nEvents == 0);
	in.stick[0][0] = 0; in.stick[0][1] = 32767;
	now += 40; gcoFrame(&sl, in, geom, set, now, &out); assert(out.nEvents == 1);
	// per stick: the C stick is not held back by Main's event
	in.stick[1][1] = -32767; now += 5; gcoFrame(&sl, in, geom, set, now, &out);
	assert(out.nEvents == 1 && out.ev[0].stick == GCO_C);

	// haptics off: geometry unchanged, no events; exit pulse when asked for
	GcoSettings quiet[2] = { dflt(), dflt() };
	quiet[0].notchHap = 0; quiet[0].edgeHap = 0; quiet[0].exitHap = 1;
	GcoGeom qg[2]; gcoGeomFrom(quiet[0], &qg[0]); gcoGeomFrom(quiet[1], &qg[1]);
	gcoSlotReset(&sl); in = frame(); now = 9000;
	in.stick[0][1] = 32767; gcoFrame(&sl, in, qg, quiet, now, &out); assert(out.nEvents == 0 && out.stick[0][1] == 32767);
	in.stick[0][1] = 0; now += 100; gcoFrame(&sl, in, qg, quiet, now, &out);
	assert(out.nEvents == 1 && out.ev[0].type == GCO_EV_EXIT && out.ev[0].side == GCO_SIDE_L);

	// the four Adapter ports: each slot's state is its own
	GcoSlot ports[4];
	for (auto &p : ports) gcoSlotReset(&p);
	in = frame(); in.stick[0][1] = 32767; now = 20000;
	gcoFrame(&ports[0], in, geom, set, now, &out); assert(out.nEvents == 1);
	gcoFrame(&ports[0], in, geom, set, now + 100, &out); assert(out.nEvents == 0);
	gcoFrame(&ports[2], in, geom, set, now + 100, &out); assert(out.nEvents == 1);
	in.touch[0] = true; in.pad[0][0] = P(0.5f);
	gcoFrame(&ports[1], in, geom, set, now + 200, &out); assert(out.src[0] == GCO_SRC_LPAD);
	in.touch[0] = false;
	gcoFrame(&ports[3], in, geom, set, now + 200, &out); assert(out.src[0] == GCO_SRC_STICK);
	assert(ports[1].touch[0] && !ports[3].touch[0] && !ports[0].touch[0]);

	// a new pad assignment (profile change) drops the pad's touch state
	gcoSlotReset(&sl); in = frame(); in.touch[0] = true; in.pad[0][0] = P(0.5f);
	gcoFrame(&sl, in, geom, set, 100, &out); assert(out.src[0] == GCO_SRC_LPAD);
	in.padStick[0] = 2; gcoFrame(&sl, in, geom, set, 200, &out);
	assert(out.src[0] == GCO_SRC_STICK && out.src[1] == GCO_SRC_LPAD);
}

static void gains()
{
	assert(gcoGainDb(0) == -30 && gcoGainDb(100) == 6 && gcoGainDb(250) == 6);
	int prev = -100;
	for (int p = 0; p <= 100; p += 5) { int d = gcoGainDb(p); assert(d >= prev && d >= -30 && d <= 6); prev = d; }
	assert(gcoGainDb(35) < -5 && gcoGainDb(35) > -12);
}

int main()
{
	geometry();
	notches();
	edges();
	frames();
	gains();
	std::puts("gc_octagon: all checks passed");
	return 0;
}
'''

# the GameCube input path is the only caller: the other modes keep padStickBlend's per-axis blend untouched
callers = []
for f in sorted(src.glob('*.cpp')):
    t = f.read_text(encoding='utf-8')
    if re.search(r'\bgcOctApply\s*\(', t) and f.name != 'gc_octagon_fw.cpp':
        callers.append(f.name)
assert callers == ['nintendo_input.cpp'], callers
ni = (src / 'nintendo_input.cpp').read_text(encoding='utf-8')
fn = ni[ni.index('jc2_input_t gcInputFromSlot('):]
assert 'gcOctApply(' in fn, 'gcInputFromSlot must run the gate'
gu = (src / 'gamepad_util.cpp').read_text(encoding='utf-8')
assert 'gco' not in gu.lower().replace('gcode', ''), 'gamepad_util.cpp must not depend on the GameCube gate'

cxx = shutil.which('g++') or shutil.which('clang++')
assert cxx, 'g++ or clang++ is needed'
with tempfile.TemporaryDirectory() as d:
    d = Path(d)
    (d / 't.cpp').write_text(test)
    exe = d / 't'
    cmd = [cxx, '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
           '-fno-sanitize-recover=all', '-I', str(src), str(d / 't.cpp'), str(src / 'gc_octagon.cpp'), '-o', str(exe),
           '-lm']
    subprocess.run(cmd, check=True)
    subprocess.run([str(exe)], check=True)
