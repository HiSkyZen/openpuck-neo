"""What a PC host makes of the sticks and triggers in modes 18 / 26, end to end.

The shipped USB code (mode_ns2_usb.cpp: command, reply queue, transfer
callback) and protocol (ns2_proto.cpp) answer the exact start-up exchange of
SDL's hidapi_switch2 driver, which Steam uses: write a request, read with a
100 ms timeout, pair the reply with the request by order alone. The flash
blocks SDL ends up with then go through its own axis formula together with
our input reports:

  - every reply is there on the first read although loop() never runs (it is
    busy that long after the attach, or in a flash save), also when a host
    writes several requests before it reads, and in order;
  - both sticks read 0 at rest and full scale at both ends, in the pad's own
    report (0x09 / 0x0A) and in the common one (0x05), and rise all the way;
    the GameCube triggers read 0 and full;
  - the formula is SDL's: the genuine GameCube pad's captured reports read
    near 0 through the calibration captured from the same pad;
  - three replies late by one read each reproduce the reported fault (C-stick
    centre at -16xxx, main stick fine), so the check above can see it.

  python3 tests/ns2_host_axes/run.py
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

usb = (fw / "mode_ns2_usb.cpp").read_text(encoding="utf-8")


def cut(a, b):
    i = usb.index(a)
    return usb[i:usb.index(b, i)]


shipped = (cut("#define NS2U_REPLY_Q", "// GameCube rumble is a motor")
           + cut("struct Ns2Reply {", "// isochronous buffers")
           + "static Ns2UsbState g_ns2u;\n"
           + "static uint32_t s_isoOut32[48], s_isoIn32[48];\n"
           + "static void ns2uRumble(const uint8_t *, uint16_t) {}\n"
           + cut("static void ns2uReplySend(void)", "static void ns2uRumble(")
           + cut("static bool ns2uXfer(", "static const usbd_class_driver_t"))

harness = r'''
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "ns2_proto.h"
#include "ns2_usb_desc.h"

extern "C" bool jc2_port_aes128_ecb_be(const uint8_t *, const uint8_t *,
				       uint8_t *)
{
	return false;
}
#define CFG_TUD_MEM_ALIGN
enum xfer_result_t { XFER_RESULT_SUCCESS, XFER_RESULT_FAILED };
// the device controller: one transfer per endpoint
struct Ep {
	bool claimed, busy;
	uint8_t *buf;
	uint16_t len;
} g_ep[256];
static bool usbd_edpt_claim(uint8_t, uint8_t ep)
{
	if (g_ep[ep].claimed || g_ep[ep].busy)
		return false;
	return g_ep[ep].claimed = true;
}
static void usbd_edpt_release(uint8_t, uint8_t ep) { g_ep[ep].claimed = false; }
static bool usbd_edpt_xfer(uint8_t, uint8_t ep, uint8_t *b, uint16_t n)
{
	assert(!g_ep[ep].busy);
	g_ep[ep] = { true, true, b, n };
	return true;
}
''' + shipped + r'''
static void complete(uint8_t ep, uint32_t n)
{
	g_ep[ep].busy = g_ep[ep].claimed = false;
	ns2uXfer(0, ep, XFER_RESULT_SUCCESS, n);
}
static void hostWrite(const std::vector<uint8_t> &c)
{
	Ep &e = g_ep[NS2_USB_EP_BULK_OUT];
	assert(e.busy && c.size() <= e.len);
	memcpy(e.buf, c.data(), c.size());
	complete(NS2_USB_EP_BULK_OUT, (uint32_t)c.size());
}
// empty: the read timed out
static std::vector<uint8_t> hostRead()
{
	Ep &e = g_ep[NS2_USB_EP_BULK_IN];
	if (!e.busy)
		return {};
	std::vector<uint8_t> v(e.buf, e.buf + e.len);
	complete(NS2_USB_EP_BULK_IN, e.len);
	return v;
}
static std::vector<uint8_t> flashCmd(uint32_t a)
{
	return { 0x02, 0x91, 0, 1, 0, 8, 0, 0, 0, 0, 0, 0,
		 (uint8_t)a, (uint8_t)(a >> 8), (uint8_t)(a >> 16),
		 (uint8_t)(a >> 24) };
}
static void hex(const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++)
		printf("%02x", p[i]);
	printf("\n");
}
static int16_t ax(int v) { return (int16_t)(v > 32767 ? 32767 : v); }

// argv: pad, late (replies withheld for the first `late` reads)
int main(int, char **argv)
{
	const int pad = atoi(argv[1]), late = atoi(argv[2]);
	const char serial[16] = "HHW50000000000";
	const uint8_t addr[6] = { 1, 2, 3, 4, 5, 0xC6 };
	ns2Init(&g_ns2u.dev, (uint8_t)pad, NS2_TRANSPORT_USB, serial, addr);
	g_ns2u.bulkOpen = true;
	usbd_edpt_xfer(0, NS2_USB_EP_BULK_OUT, g_ns2u.bulkOut, 64);

	// SDL HIDAPI_DriverSwitch2_InitUSB, its reads in its order
	static const uint32_t rd[] = { 0x13000, 0x13040, 0x13080, 0x130C0,
				       0x13100, 0x13140, 0x1FC040, 0x1FC080 };
	std::vector<std::vector<uint8_t> > pend;
	int n = 0;
	for (uint32_t a : rd) {
		if (a == 0x13140 && pad != NS2_PAD_GC)
			continue;
		hostWrite(flashCmd(a));
		std::vector<uint8_t> r = hostRead();
		if (late) { // the old firmware: replies only once loop() ran
			pend.push_back(r);
			r.clear();
			if (n >= late) {
				r = pend.front();
				pend.erase(pend.begin());
			}
		} else {
			assert(r.size() == 80);
			assert(r[12] == (uint8_t)a && r[13] == (uint8_t)(a >> 8) &&
			       r[14] == (uint8_t)(a >> 16));
		}
		n++;
		printf("%x ", (unsigned)a);
		if (r.empty())
			printf("-\n");
		else
			hex(r.data() + 16, 64);
	}
	if (late)
		return 0;

	// four requests before the first read: answered in order
	for (int i = 0; i < 4; i++)
		hostWrite(flashCmd(rd[i]));
	for (int i = 0; i < 4; i++) {
		std::vector<uint8_t> r = hostRead();
		assert(r.size() == 80 && r[12] == (uint8_t)rd[i]);
	}
	assert(hostRead().empty());

	// the sticks and triggers swept: "S v pad-report common-report"
	for (int v = -32768; v <= 32768; v += 256) {
		jc2_input_t in;
		memset(&in, 0, sizeof in);
		in.lx = in.ly = in.rx = in.ry = ax(v);
		in.left_trigger = in.right_trigger =
			(uint8_t)(v < 0 ? 0 : v >= 32768 ? 255 : v >> 7);
		uint8_t a[NS2_REPORT_LEN], b[NS2_REPORT_LEN];
		ns2BuildPadReport(&g_ns2u.dev, 0, &in, nullptr, a);
		ns2BuildCommonReport(&g_ns2u.dev, 0, &in, b);
		printf("S %d ", v);
		for (uint8_t x : a)
			printf("%02x", x);
		printf(" ");
		hex(b, sizeof b);
	}
	return 0;
}
'''


# ---- SDL_hidapi_switch2.c ----
def pair(b):
    return b[0] | (b[1] & 0x0F) << 8, b[1] >> 4 | b[2] << 4


def parse_cal(d):
    """ParseStickCalibration: per axis (neutral, max, min)"""
    n, hi, lo = pair(d), pair(d[3:]), pair(d[6:])
    return [(n[k], hi[k], lo[k]) for k in (0, 1)]


def map_axis(cal, v, invert):
    """MapJoystickAxis"""
    n, hi, lo = cal
    if n and hi and lo:
        v -= n
        v = v / lo if v < 0 else v / hi
        m = int(max(-32768, min(32767, v * 32767)))
    else:
        m = int(-32768 + v / 4096 * 65535)
    return ~m if invert else m


def map_trigger(zero, v):
    return int(-32768 + max(0, min(1, (v - zero) / (232 - zero))) * 65535)


NOCAL = [(0, 0, 0)] * 2


def host_cal(blocks):
    left, right, zero = NOCAL, NOCAL, (0, 0)
    for addr, d in blocks:
        if d is None:
            continue
        if addr == 0x13080:
            left = parse_cal(d[0x28:])
        elif addr == 0x130C0:
            right = parse_cal(d[0x28:])
        elif addr == 0x13140:
            zero = (d[0], d[1])
        elif addr in (0x1FC040, 0x1FC080) and d[:2] == b"\xb2\xa1":
            if addr == 0x1FC040:
                left = parse_cal(d[2:])
            else:
                right = parse_cal(d[2:])
    return left, right, zero


def axes(rep, off, left, right):
    """LX LY RX RY; rep without the report ID"""
    l, r = pair(rep[off:]), pair(rep[off + 3:])
    return (map_axis(left[0], l[0], False), map_axis(left[1], l[1], True),
            map_axis(right[0], r[0], False), map_axis(right[1], r[1], True))


def run(exe, pad, late):
    out = subprocess.run([str(exe), str(pad), str(late)], capture_output=True,
                         text=True)
    if out.returncode:
        raise SystemExit("ns2_host_axes: FAIL\n" + out.stderr)
    blocks, sweep = [], []
    for l in out.stdout.splitlines():
        f = l.split()
        if f[0] == "S":
            sweep.append((int(f[1]), bytes.fromhex(f[2]), bytes.fromhex(f[3])))
        else:
            blocks.append((int(f[0], 16), None if f[1] == "-" else bytes.fromhex(f[1])))
    return blocks, sweep


def main():
    bad = []

    # the formula itself, on the genuine pad's own bytes
    cap = {}
    for l in (fix / "usb_bulk_gc.tsv").read_text().splitlines():
        if l.startswith("I\t0201000400f80000"):
            b = bytes.fromhex(l.split("\t")[1])
            cap[int.from_bytes(b[12:16], "little") & 0xFFFFFF] = b[16:]
    left, right, _ = host_cal(sorted(cap.items()))
    if NOCAL in (left, right):
        bad.append("capture: no stick calibration found")
    reps = [bytes.fromhex(l) for l in (fix / "usb_in_gc.txt").read_text().split()]
    for r in reps:
        a = axes(r[1:], 5, left, right)
        if max(map(abs, a)) > 2500:
            bad.append(f"capture: genuine pad at rest reads {a}")
            break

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
        subprocess.run([CXX, "-std=c++14", "-Wall", "-O1",
                        "-Wno-missing-field-initializers",
                        "-fsanitize=address,undefined", "-I", str(fw),
                        "-I", str(lib), str(td / "t.cpp"),
                        str(fw / "ns2_proto.cpp")] + objs + ["-o", str(exe)],
                       check=True)

        for pad, name in ((0, "pro2"), (1, "gc")):
            blocks, sweep = run(exe, pad, 0)
            left, right, zero = host_cal(blocks)
            for which, off, trig in (("own", 5, 0x0C), ("common", 0x0A, 0x3C)):
                prev = None
                for v, own, common in sweep:
                    rep = own if which == "own" else common
                    lx, ly, rx, ry = a = axes(rep, off, left, right)
                    # Y is inverted by SDL (up is negative)
                    up = (lx, ~ly, rx, ~ry)
                    want = max(-32767, min(32767, v))
                    if max(abs(x - want) for x in up) > 40:
                        bad.append(f"{name} {which}: stick {v} reads {a}")
                    if v == 0 and max(map(abs, a)) > 1:
                        bad.append(f"{name} {which}: rest reads {a}")
                    if prev and any(x < y for x, y in zip(up, prev)):
                        bad.append(f"{name} {which}: falls at {v}: {a}")
                    prev = up
                    if pad == 1:
                        t = [map_trigger(z, x) for z, x in zip(zero, rep[trig:trig + 2])]
                        if v <= 0 and t != [-32768] * 2 or v == 32768 and t != [32767] * 2:
                            bad.append(f"{name} {which}: triggers at {v} read {t}")

        # the reported fault, from late replies
        blocks, _ = run(exe, 1, 3)
        left, right, _ = host_cal(blocks)
        a = axes(bytes(5) + bytes.fromhex("000880000880") + bytes(52), 5, left, right)
        if max(map(abs, a[:2])) > 1 or not all(16000 < abs(x) < 17000 for x in a[2:]):
            bad.append(f"late replies read {a}, expected the C-stick alone off")

    # replies leave from the usbd task only: the loop's drain must not touch the bulk IN endpoint again
    drain = re.sub(r"//[^\n]*", "", cut("static void ns2uTxDrain(void)", "\n}\n"))
    if "BULK_IN" in drain or "ns2uReplySend" in drain or "qCount" in drain:
        bad.append("ns2uTxDrain (loop) sends command replies")

    if bad:
        print("\n".join(bad[:20]))
        raise SystemExit("ns2_host_axes: FAIL")
    print("ns2_host_axes: OK")


if __name__ == "__main__":
    main()
