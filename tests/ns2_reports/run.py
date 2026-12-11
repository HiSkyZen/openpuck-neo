"""Switch 2 input / rumble reports (ns2_proto.cpp) against the reports a
Pro Controller 2 and an NSO GameCube controller sent a Switch 2 over USB
(tests/ns2_proto/fixtures/usb_in_*.txt, usb_out_*.txt: ndeadly capture,
facts only).

Input (0x09 Pro Controller 2, 0x0A GameCube; 63 bytes after the ID):
  - our report has the captured ID, length and power byte (0x23 / 0x1F);
  - any button bit the genuine pad set is one ns2PadButtons maps; the sticks are 12-bit pairs near the
    centre in the capture and exactly at 2048 in ours at rest;
  - byte 0x0B is 0x30, or 0x38 once the console enabled feature 0x20, and
    the motion block appears (length 0x1E, type 0x0C at +3) only while
    feature 0x04 is on, in the capture and in ours;
  - the GameCube's analog triggers at 0x0C / 0x0D (0x3C / 0x3D in 0x05),
    swept over every pull 0..255 and read back the way SDL and Linux
    hid-switch2 do, against the zero points our flash serves at 0x13140:
    0 reads 0, 255 reads full, and each step in between rises and stays
    within one count of v / 255 (a report checked only at its two ends let
    an inverted ramp through: FF zero points read every pull under ~91 %
    as full, and the rest falling to 0);
  - each button bit lands where ns2PadButtons puts it (one bit each, no
    overlap) and the GameCube report leaves L3 / R3 / GL / GR clear.
Rumble:
  - every captured Pro Controller 2 output (0x02) splits into two 16-byte
    HD Rumble 2 blocks that jc2RumbleDecode accepts;
  - the captured GameCube outputs (0x03) decode to run (03 6x 00 01) or
    stop (03 5x 02 00) and nothing else.

  python3 tests/ns2_reports/run.py
"""

import re
import shutil
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
fw = R / "OpenPuck"
lib = fw / "src" / "libjoycon2"
fix = R / "tests" / "ns2_proto" / "fixtures"
CC = shutil.which("gcc") or "gcc"
CXX = shutil.which("g++") or "g++"


def lines(name):
    return [bytes.fromhex(l.strip()) for l in (fix / name).read_text().splitlines()
            if l.strip()]


harness = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "ns2_proto.h"
#include "jc2_rumble.h"

extern "C" bool jc2_port_aes128_ecb_be(const uint8_t *, const uint8_t *,
				       uint8_t *)
{
	return false;
}

static void hex(const uint8_t *p, int n)
{
	for (int i = 0; i < n; i++)
		printf("%02x", p[i]);
	printf("\n");
}

static std::string rd()
{
	char b[512];
	if (!fgets(b, sizeof b, stdin))
		return "";
	std::string s(b);
	while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
		s.pop_back();
	return s;
}

static int unhex(const std::string &s, uint8_t *o)
{
	int n = 0;
	for (size_t i = 0; i + 1 < s.size(); i += 2)
		o[n++] = (uint8_t)std::stoi(s.substr(i, 2), nullptr, 16);
	return n;
}

int main(int argc, char **argv)
{
	const char serial[16] = "HEW10000000000";
	const uint8_t addr[6] = { 1, 2, 3, 4, 5, 0xC6 };
	if (argc > 1 && std::string(argv[1]) == "in") {
		// "<pad> <features>": one idle report, and one with features
		for (int pad = 0; pad < 2; pad++) {
			Ns2Dev d;
			ns2Init(&d, (uint8_t)pad, NS2_TRANSPORT_USB, serial,
				addr);
			uint8_t out[NS2_REPORT_LEN];
			jc2_input_t in;
			memset(&in, 0, sizeof in);
			uint8_t motion[NS2_MOTION_LEN];
			memset(motion, 0, sizeof motion);
			motion[3] = 0x0C;
			ns2BuildPadReport(&d, 0, &in, motion, out);
			hex(out, NS2_REPORT_LEN);
			d.featureEnabled = 0x04 | 0x20;
			in.left_trigger = 0x21;
			in.right_trigger = 0x22;
			ns2BuildPadReport(&d, 1, &in, motion, out);
			hex(out, NS2_REPORT_LEN);
		}
		// button bits: one line per JC2 button, "pad bit b0b1b2"
		for (int pad = 0; pad < 2; pad++)
			for (int bit = 0; bit < 32; bit++) {
				uint8_t b[3];
				ns2PadButtons((uint8_t)pad, 1u << bit, b);
				printf("%d %d ", pad, bit);
				hex(b, 3);
			}
		return 0;
	}
	if (argc > 1 && std::string(argv[1]) == "trig") {
		// the zero points a host reads, then "v l0A r0A l05 r05" per pull
		Ns2Dev d;
		ns2Init(&d, NS2_PAD_GC, NS2_TRANSPORT_USB, serial, addr);
		uint8_t z[2];
		ns2ReadFlash(&d, 0x13140, 2, z);
		hex(z, 2);
		for (int v = 0; v < 256; v++) {
			jc2_input_t in;
			memset(&in, 0, sizeof in);
			in.left_trigger = (uint8_t)v;
			in.right_trigger = (uint8_t)v;
			uint8_t a[NS2_REPORT_LEN], b[NS2_REPORT_LEN];
			ns2BuildPadReport(&d, 0, &in, nullptr, a);
			ns2BuildCommonReport(&d, 0, &in, b);
			printf("%d %d %d %d %d\n", v, a[0x0C], a[0x0D], b[0x3C],
			       b[0x3D]);
		}
		return 0;
	}
	if (argc > 1 && std::string(argv[1]) == "out") {
		for (;;) {
			std::string s = rd();
			if (s.empty())
				break;
			uint8_t d[128];
			const int n = unhex(s, d);
			const uint8_t *l, *r;
			Jc2RumbleBands bl, br;
			if (d[0] == 0x02) {
				const bool ok =
					ns2Pro2RumbleBlocks(d, (uint16_t)n, &l,
							    &r) &&
					jc2RumbleDecode(l, 16, &bl) &&
					jc2RumbleDecode(r, 16, &br);
				printf("pro2 %d %u %u\n", ok ? 1 : 0,
				       ok ? bl.lowAmp : 0, ok ? br.lowAmp : 0);
			} else if (d[0] == 0x03) {
				printf("gc %d\n", ns2GcRumble(d, (uint16_t)n));
			} else {
				printf("none %d\n", ns2GcRumble(d, (uint16_t)n));
			}
		}
		return 0;
	}
	return 1;
}
'''


def trig_raw(v, zero):
    # ns2GcTriggerRaw
    return zero + (v * (232 - zero) + 127) // 255


def host_trigger(raw, zero):
    # SDL MapTriggerAxis / hid-switch2 switch2_report_trigger, as 0..1
    return min(1.0, max(0.0, (raw - zero) / (232 - zero)))


def stick(b):
    return b[0] | ((b[1] & 0x0F) << 8), (b[1] >> 4) | (b[2] << 4)


def main():
    bad = []
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "t.cpp").write_text(harness)
        objs = []
        for c in ("jc2_crypto.c", "jc2_proto.c", "jc2_profile.c"):
            o = td / (c + ".o")
            subprocess.run([CC, "-std=c11", "-O1", "-c", "-I", str(lib),
                            str(lib / c), "-o", str(o)], check=True)
            objs.append(str(o))
        exe = td / "t"
        subprocess.run([CXX, "-std=c++14", "-Wall", "-Wextra", "-O1",
                        "-I", str(fw), "-I", str(lib), str(td / "t.cpp"),
                        str(fw / "ns2_proto.cpp"), str(fw / "jc2_rumble.cpp")]
                       + objs + ["-o", str(exe)], check=True)
        out = subprocess.run([str(exe), "in"], capture_output=True, text=True,
                             check=True).stdout.split("\n")
        ours = {0: [bytes.fromhex(out[0]), bytes.fromhex(out[1])],
                1: [bytes.fromhex(out[2]), bytes.fromhex(out[3])]}
        btn = {}
        for l in out[4:]:
            if l.strip():
                p, bit, b = l.split()
                btn[(int(p), int(bit))] = bytes.fromhex(b)

        caps_btn_all = {}
        for pad, name, rid, power in ((0, "pro2", 0x09, 0x23), (1, "gc", 0x0A, 0x1F)):
            caps = lines(f"usb_in_{name}.txt")
            caps_btn = []
            idle, feat = ours[pad]
            assert len(idle) == 63 and len(feat) == 63
            for c in caps:
                if c[0] != rid or len(c) != 64:
                    bad.append(f"{name}: report {c[:2].hex()} len {len(c)}")
                    continue
                body = c[1:]
                if body[1] != power or idle[1] != power:
                    bad.append(f"{name}: power {body[1]:02x} vs ours {idle[1]:02x}")
                caps_btn.append(body[2:5])
                for off in (5, 8):
                    x, y = stick(body[off:off + 3])
                    if abs(x - 2048) > 300 or abs(y - 2048) > 300:
                        bad.append(f"{name}: captured stick {x},{y}")
                    if stick(idle[off:off + 3]) != (2048, 2048):
                        bad.append(f"{name}: our rest stick {stick(idle[off:off+3])}")
                if body[0x0B] not in (0x30, 0x38):
                    bad.append(f"{name}: byte 0x0B {body[0x0B]:02x}")
                if body[0x0E] not in (0, 0x1E):
                    bad.append(f"{name}: motion length {body[0x0E]:02x}")
                if body[0x0E] == 0x1E and body[0x0F + 3] != 0x0C:
                    bad.append(f"{name}: motion type {body[0x12]:02x}")
                if pad == 1 and not (body[0x0C] and body[0x0D]):
                    bad.append(f"{name}: no trigger bytes")
                if pad == 0 and body[0x0C:0x0E] != b"\0\0":
                    bad.append(f"{name}: Pro2 bytes 0x0C/0x0D set")
            # our states: no features -> 0x30, no motion; 0x04|0x20 -> 0x38 + motion
            if idle[0x0B] != 0x30 or idle[0x0E] != 0 or any(idle[0x0F:]):
                bad.append(f"{name}: our idle report {idle.hex()}")
            if feat[0x0B] != 0x38 or feat[0x0E] != 0x1E or feat[0x12] != 0x0C:
                bad.append(f"{name}: our feature report {feat.hex()}")
            if pad == 1 and feat[0x0C:0x0E] != bytes([trig_raw(0x21, 0x24), trig_raw(0x22, 0x25)]):
                bad.append(f"gc: triggers not at 0x0C/0x0D: {feat[0x0C:0x0E].hex()}")
            if pad == 0 and feat[0x0C:0x0E] != b"\0\0":
                bad.append("pro2: trigger bytes set")
            caps_btn_all[pad] = caps_btn
            # both capture states seen (motion off at first, on later)
            if not any(c[1 + 0x0E] == 0x1E for c in caps):
                bad.append(f"{name}: capture never enabled motion")

        # the GameCube triggers swept 0..255 and read as SDL / Linux read them
        tr = subprocess.run([str(exe), "trig"], capture_output=True, text=True,
                            check=True).stdout.split("\n")
        zero = bytes.fromhex(tr[0])
        if zero != bytes([0x24, 0x25]):
            bad.append(f"gc: flash 0x13140 zero points {zero.hex()}, captured 2425")
        prev = [-1.0] * 4
        for l in tr[1:257]:
            v, *raws = map(int, l.split())
            for k, raw in enumerate(raws):
                got = host_trigger(raw, zero[k % 2])
                if got < prev[k]:
                    bad.append(f"gc trigger {k} falls at {v}: {got:.3f} < {prev[k]:.3f}")
                if abs(got * 255 - v) > 1.0:
                    bad.append(f"gc trigger {k} at {v} reads {got * 255:.1f}")
                prev[k] = got
            if v == 0 and any(host_trigger(r, zero[k % 2]) != 0 for k, r in enumerate(raws)):
                bad.append("gc trigger at rest is not 0")
            if v == 255 and any(host_trigger(r, zero[k % 2]) != 1 for k, r in enumerate(raws)):
                bad.append("gc trigger full pull is not full")

        # button bits: one bit each, no two buttons on one bit
        for pad in (0, 1):
            seen = {}
            for bit in range(32):
                b = btn[(pad, bit)]
                n = sum(bin(x).count("1") for x in b)
                if n > 1:
                    bad.append(f"pad {pad} bit {bit}: {b.hex()}")
                if n == 1:
                    if b in seen:
                        bad.append(f"pad {pad}: bits {seen[b]} and {bit} share {b.hex()}")
                    seen[b] = bit
            if pad == 1:
                for b in seen:
                    if b in (bytes([0x80, 0, 0]), bytes([0, 0x80, 0]),
                             bytes([0, 0, 0x04]), bytes([0, 0, 0x08])):
                        bad.append(f"gc: Pro2-only bit {b.hex()}")
            # every button bit the genuine pad set is one we map
            mask = bytes(3)
            for v in seen:
                mask = bytes(x | y for x, y in zip(mask, v))
            for cb in caps_btn_all[pad]:
                if any(c & ~m for c, m in zip(cb, mask)):
                    bad.append(f"pad {pad}: captured button bits {cb.hex()} not mapped")
            # the 0x09 / 0x0A layout: 21 bits used on the Pro2, 17 on the GC
            want = 21 if pad == 0 else 17
            if len(seen) != want:
                bad.append(f"pad {pad}: {len(seen)} button bits, want {want}")

        # rumble
        outs = lines("usb_out_pro2.txt") + lines("usb_out_gc.txt")
        inp = "\n".join(o.hex() for o in outs) + "\n"
        res = subprocess.run([str(exe), "out"], input=inp, capture_output=True,
                             text=True, check=True).stdout.split("\n")
        for o, r in zip(outs, res):
            f = r.split()
            if o[0] == 0x02 and f[:2] != ["pro2", "1"]:
                bad.append(f"pro2 rumble {o[:20].hex()}: {r}")
            if o[0] == 0x03:
                want = "1" if o[3] & 1 else "0"
                if f != ["gc", want]:
                    bad.append(f"gc rumble {o[:6].hex()}: {r}")
                if want == "1" and not (o[1] & 0xF0 == 0x60 and o[2] == 0):
                    bad.append(f"gc rumble form {o[:6].hex()}")
            if o[0] == 0x00 and f != ["none", "-1"]:
                bad.append(f"zero output decoded: {r}")
        if not any(o[0] == 0x03 and o[3] & 1 for o in outs):
            bad.append("gc capture has no run command")
        if not any(r.startswith("pro2 1") and r.split()[2] != "0" for r in res):
            bad.append("no audible Pro2 rumble in the capture decoded")

    # the GameCube triggers click once, at J2_GC_CLICK: gcInputFromSlot pulses its end click, and the Switch 2
    # builder it starts from (jc2InputFromSlotEx) must not press / pulse the Switch ZL / ZR point too (it did, at
    # 16 %, so a pull clicked twice)
    j = (fw / "mode_joycon2_ble.cpp").read_text(encoding="utf-8")
    body = j[j.index("jc2_input_t jc2InputFromSlotEx("):]
    body = body[:body.index("\n}\n") if "\n}\n" in body else body.index("\r\n}\r\n")]
    if "digTrigButtons(" in body and not re.search(r"modeIsGc\(g_usbMode\)\s*\?\s*0u\s*:\s*digTrigButtons\(", body):
        bad.append("jc2InputFromSlotEx clicks the Switch ZL / ZR in the GameCube modes")
    n = (fw / "nintendo_input.cpp").read_text(encoding="utf-8")
    g = n[n.index("jc2_input_t gcInputFromSlot("):]
    if g.count("digTrigPulse(") != 1 or "digTrigButtons(" in g:
        bad.append("gcInputFromSlot: the end click must pulse exactly once")

    if bad:
        print("\n".join(bad))
        raise SystemExit("ns2_reports: FAIL")
    print("ns2_reports: OK")


if __name__ == "__main__":
    main()
