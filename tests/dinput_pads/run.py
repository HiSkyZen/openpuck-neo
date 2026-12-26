"""DirectInput trackpad axes: held as they are by default, centering on lift / on click opt-in (upstream #312).

Runs the shipped report builder (mode_dinput.cpp), the shipped WebUSB fields 234 / 235, and the panel's reading of
blob p[255] (panel/dinput.js, with node).

  python3 tests/dinput_pads/run.py
"""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(R / "tests/webusb_fields"))
import link  # the shipped field setter, linked

s = (R / "OpenPuck/mode_dinput.cpp").read_text(encoding="utf-8")
build = s[s.index("struct PadAxis {"):s.index("// Dynamic-mount mode: begin()")]
build = build[:build.index("static void diBuildStick")] + build[build.index("static void diBuildMotion"):]
build = build[:build.index("// Buttons 1..26")] + build[build.index("static void diBuildMotion"):]

src = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "config.h"
#include "triton.h"
#include "webusb_fields.h"
#define DI_REPLEN 15
uint8_t g_diPadFlags = 0;
static int saves;
void saveCfgSoon() { saves++; }
static struct { uint32_t buttons; int16_t lpx, lpy, rpx, rpy; } in_[NSLOT];
#define PuckInput decltype(in_[0])
#define g_in in_
struct GyroRates_ { int16_t gx, gy, gz; };
#define GyroRates GyroRates_
#define gyroSlotRates(b) GyroRates_{}
#define le16 le16_
static void le16_(uint8_t *p, int16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)((uint16_t)v >> 8); }
""" + build + r"""
static uint8_t rep[DI_REPLEN];
static int ax(int i) { return (int16_t)(rep[i * 2] | rep[i * 2 + 1] << 8); }
static void at(uint32_t b, int16_t x, int16_t y)
{
	// the left pad on slot 0; the right pad mirrors it on slot 1, so both sides take every step
	in_[0] = { b, x, y, 0, 0 };
	diBuildMotion(0, rep);
}
static void is(int x, int y) { assert(ax(0) == x && ax(1) == -y && ax(2) == 0 && ax(3) == 0); }
static void set(uint8_t f, uint8_t v)
{
	uint8_t page = 0;
	assert(webusbSetField(f, v, &page) == WB_REPLY_BLOB);
}

int main()
{
	const uint32_t T = TB_LPADT, C = TB_LPADC;
	// default: the axis is the finger's position, clicks included, and stays there after the lift
	at(T, 1000, 2000); is(1000, 2000);
	at(T | C, 1100, 2100); is(1100, 2100); assert(rep[14] == 0x05);
	at(T | C, 1200, 2200); is(1200, 2200);
	at(T, 1300, 2300); is(1300, 2300);
	at(0, 0, 0); is(1300, 2300); assert(rep[14] == 0);
	at(0, 0, 0); is(1300, 2300);

	// 234: lifting centers, clicking does not
	set(234, 1); assert(g_diPadFlags == DI_PAD_CENTER_LIFT);
	at(T | C, 500, 600); is(500, 600);
	at(T, 500, 600); is(500, 600);
	at(0, 0, 0); is(0, 0);
	set(234, 0); assert(g_diPadFlags == 0);

	// 235: a click centers, and the finger still on the pad doesn't undo it; the next touch moves it again
	set(235, 1); assert(g_diPadFlags == DI_PAD_CENTER_CLICK);
	at(T, 700, 800); is(700, 800);
	at(0, 0, 0); is(700, 800);
	at(T, 700, 800);
	at(T | C, 700, 800); is(0, 0);
	at(T, 710, 810); is(0, 0);
	at(0, 0, 0); is(0, 0);
	at(T, 50, 60); is(50, 60);
	// switched off while parked: the finger is followed at once
	at(T | C, 50, 60); is(0, 0);
	set(235, 0);
	at(T, 70, 80); is(70, 80);

	// both on; an invalid value is ignored; each write is saved
	set(234, 1); set(235, 1); assert(g_diPadFlags == DI_PAD_ALL);
	set(234, 2); set(235, 0xFF); assert(g_diPadFlags == DI_PAD_ALL);
	assert(saves == 8);
	g_diPadFlags = 0;

	// the right pad and another slot keep their own state
	in_[1] = { TB_RPADT | TB_RPADC, 0, 0, -300, 400 };
	diBuildMotion(1, rep);
	assert(ax(0) == 0 && ax(1) == 0 && ax(2) == -300 && ax(3) == -400 && rep[14] == 0x0A);
	at(0, 0, 0); is(70, 80);
	puts("dinput_pads: ok");
}
"""
with tempfile.TemporaryDirectory() as td:
    t = Path(td)
    (t / "t.cpp").write_text(src, encoding="utf-8")
    link.build(t / "t.cpp", t / "t", std="c++17")
    subprocess.run([str(t / "t")], check=True, env={"ASAN_OPTIONS": "detect_leaks=0"})

    web = (R / "OpenPuck/webusb_config.cpp").read_text(encoding="utf-8")
    assert re.search(r"p\[255\] = \(uint8_t\)\(0x80u \| \(g_diPadFlags & DI_PAD_ALL\)\);", web), "blob p[255]"

    # the panel: hidden on firmware without the settings, the two bits otherwise
    node = shutil.which("node")
    if not node:
        print("dinput_pads: panel part skipped (node not installed)")
        sys.exit(0)
    shutil.copy(R / "panel/dinput.js", t / "dinput.js")
    (t / "package.json").write_text('{"type":"module"}')
    (t / "util.js").write_text("export const els={}; export const $=q=>els[q]??={hide:null,classList:{toggle:(c,v)=>{els[q].hide=v;}}};")
    (t / "protocol.js").write_text("export const sent=[]; export const setField=(f,v)=>sent.push([f,v]);")
    (t / "onoff.js").write_text("export const makeOnOff=()=>{};")
    (t / "m.js").write_text("""
import assert from "node:assert";
import { diPadFlags, dinputApply, initDinput } from "./dinput.js";
import { els } from "./util.js";
import { sent } from "./protocol.js";
const blob=(v,ver=31,n=260)=>{ const p=new Uint8Array(n); p[0]=ver; if(n>253) p[253]=v; return p; };
assert.equal(diPadFlags(blob(0)), null);           // older firmware: reserved byte, 0
assert.equal(diPadFlags(blob(0x80, 30)), null);
assert.equal(diPadFlags(blob(0, 31, 250)), null);
for(const v of [0,1,2,3]) assert.equal(diPadFlags(blob(0x80|v)), v);
initDinput();
dinputApply(blob(0)); assert.equal(els["#advDiCard"].hide, true);
dinputApply(blob(0x82)); assert.equal(els["#advDiCard"].hide, false);
assert.deepEqual([els["#advDiLift"].value, els["#advDiClick"].value], [0, 1]);
els["#advDiLift"].value="1"; els["#advDiLift"].onchange(); els["#advDiClick"].value="0"; els["#advDiClick"].onchange();
assert.deepEqual(sent, [[234,1],[235,0]]);
""")
    subprocess.run([node, str(t / "m.js")], check=True)
    b = (R / "panel/backup.js").read_text(encoding="utf-8")
    assert "cfg.dinputPads=[dip&1, dip>>1]" in b and "sf(DI_PAD_FIELD0+k, c.dinputPads[k]?1:0)" in b, "backup / restore"
print("dinput_pads: panel ok")
