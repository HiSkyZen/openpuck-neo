"""Switch 2 command protocol (ns2_proto.cpp) against a real console exchange.

Compiles OpenPuck/ns2_proto.cpp with the vendored libjoycon2 crypto / packing
on the host, then replays every command a Switch 2 sent a Pro Controller 2
and an NSO GameCube controller over USB (fixtures/usb_bulk_*.tsv, ndeadly
capture, facts only) and compares each reply with the one the genuine
controller gave, byte for byte, except the fields that belong to one unit
and that this firmware deliberately does not copy:

  - 15/01: the controller's Bluetooth address (ours is the puck's)
  - 15/02: the pairing challenge answer (keyed by an LTK from a pairing the
    capture does not hold)
  - 02/04 flash reads of the factory calibration (0x13040, 0x13080, 0x130C0,
    0x13100, and 0x13140 on the Pro Controller 2) and the identity block's
    serial: the reply's length, address echo and layout must match, the data
    is ours (HIDMaestro's synthetic full-range calibration). The GameCube's
    0x13140 (trigger zero points) must be the captured bytes: a host scales
    the analog triggers against them (ns2GcTriggerRaw)
  - 0C/06: the sensor reading in the configure-feature reply
  - 11/03 on the Pro Controller 2: that unit's own 29 bytes differ from the
    value libjoycon2, HIDMaestro and the captured GameCube controller share

Also checks the state the commands drive: no input before 03/0D, 03/0A's
report selection, the feature mask (0C/02, 0C/04, 0C/05), player LEDs, and
that NFC (01) / firmware update (0D) answer unsupported, and the EP0
identity / info blocks against the captured ones (serial / address masked).

  python3 tests/ns2_proto/run.py
"""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
fw = root / "OpenPuck"
lib = fw / "src" / "libjoycon2"
fix = Path(__file__).resolve().parent / "fixtures"

CXX = shutil.which("g++") or shutil.which("c++") or shutil.which("clang++")
CC = shutil.which("gcc") or shutil.which("cc") or shutil.which("clang")

harness = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "ns2_proto.h"

// no hardware AES block on the host: libjoycon2 falls back to its software one
extern "C" bool jc2_port_aes128_ecb_be(const uint8_t *, const uint8_t *,
				       uint8_t *)
{
	return false;
}

static std::vector<uint8_t> hex(const std::string &s)
{
	std::vector<uint8_t> v;
	for (size_t i = 0; i + 1 < s.size(); i += 2)
		v.push_back((uint8_t)strtoul(s.substr(i, 2).c_str(), 0, 16));
	return v;
}

static void dump(const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++)
		printf("%02x", p[i]);
	printf("\n");
}

int main(int argc, char **argv)
{
	// replay mode: argv[1] = pad, stdin = command hex per line
	if (argc == 2) {
		Ns2Dev d;
		const char serial[16] = "XXX00000000000";
		const uint8_t addr[6] = { 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6 };
		ns2Init(&d, (uint8_t)atoi(argv[1]), NS2_TRANSPORT_USB, serial,
			addr);
		char line[512];
		while (fgets(line, sizeof line, stdin)) {
			std::string s(line);
			while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
				s.pop_back();
			std::vector<uint8_t> c = hex(s);
			uint8_t r[NS2_REPLY_MAX];
			uint16_t n = ns2HandleCmd(&d, c.data(), (uint16_t)c.size(), r);
			dump(r, n);
		}
		return 0;
	}

	// state checks
	for (uint8_t pad = 0; pad < 2; pad++) {
		Ns2Dev d;
		const char serial[16] = "HEW10000000001";
		const uint8_t addr[6] = { 1, 2, 3, 4, 5, 6 };
		ns2Init(&d, pad, NS2_TRANSPORT_USB, serial, addr);
		uint8_t r[NS2_REPLY_MAX];
		assert(!ns2Streaming(&d));
		assert(ns2ReportId(&d) == (pad ? 0x0A : 0x09));
		// malformed: too short / wrong marker
		const uint8_t shortc[4] = { 0x03, 0x91, 0, 0x0D };
		assert(ns2HandleCmd(&d, shortc, 4, r) == 0);
		const uint8_t bad[8] = { 0x03, 0x90, 0, 0x0D, 0, 0, 0, 0 };
		assert(ns2HandleCmd(&d, bad, 8, r) == 0);
		assert(!ns2Streaming(&d));
		// 03/0D starts input
		std::vector<uint8_t> c = hex("0391000d000800000100f3b9348c8178");
		assert(ns2HandleCmd(&d, c.data(), c.size(), r) == 12);
		assert(ns2Streaming(&d));
		// 03/0A: 0x05 is taken, the other pad's report is not
		c = hex("0391000a0004000005000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		assert(ns2ReportId(&d) == 0x05);
		c = hex(pad ? "0391000a0004000009000000" : "0391000a000400000a000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		assert(ns2ReportId(&d) == 0x05);
		c = hex(pad ? "0391000a000400000a000000" : "0391000a0004000009000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		assert(ns2ReportId(&d) == (pad ? 0x0A : 0x09));
		// features: enable only what the mask allows
		c = hex("0c9100020004000027000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		c = hex("0c91000400040000ff000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		assert(d.featureEnabled == 0x27 && ns2MotionOn(&d));
		c = hex("0c9100050004000004000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		assert(d.featureEnabled == 0x23 && !ns2MotionOn(&d));
		// LEDs
		c = hex("09910007000800000300000000000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		assert(d.playerLeds == 3 && d.ledsNew);
		// unsupported: NFC other than status, firmware update
		c = hex("0191000100000000");
		assert(ns2HandleCmd(&d, c.data(), c.size(), r) == 8 && r[1] == 0x04);
		c = hex("0d91000100000000");
		assert(ns2HandleCmd(&d, c.data(), c.size(), r) == 8 && r[1] == 0x04);
		// flash: reads never run past the reply buffer
		c = hex("0291000400080000ff7e000000300100");
		assert(ns2HandleCmd(&d, c.data(), c.size(), r) == 16 + 80);
		// pairing: 15/04 then 15/02 is AES-128 under LTK = A1 ^ B1
		c = hex("1591000400110000" "00" "00112233445566778899aabbccddeeff");
		assert(ns2HandleCmd(&d, c.data(), c.size(), r) == 25 && d.hasLtk);
		c = hex("1591000200110000" "00" "00000000000000000000000000000000");
		assert(ns2HandleCmd(&d, c.data(), c.size(), r) == 25 && r[8] == 1);
		c = hex("159100030001000000");
		ns2HandleCmd(&d, c.data(), c.size(), r);
		assert(d.bondNew);
		// session reset keeps the bond
		ns2SessionReset(&d);
		assert(!ns2Streaming(&d) && d.featureEnabled == 0 && d.hasLtk);
		// BLE header
		Ns2Dev b;
		ns2Init(&b, pad, NS2_TRANSPORT_BLE, serial, addr);
		c = hex("1091010100000000");
		assert(ns2HandleCmd(&b, c.data(), c.size(), r) == 20);
		assert(r[2] == 1 && r[4] == 0x10 && r[5] == 0x78);
		c = hex("1191010100000000");
		ns2HandleCmd(&b, c.data(), c.size(), r);
		assert(r[8] == 0x01);
		// EP0
		uint8_t id[64], info[16];
		ns2Ep0Identity(&d, id);
		dump(id, 64);
		ns2Ep0Info(&d, info);
		dump(info, 16);
	}
	return 0;
}
'''


def cmp_masked(ours, real, mask):
    if len(ours) != len(real):
        return False
    return all(i in mask or ours[i] == real[i] for i in range(len(real)))


def masks(cmd, real, pad):
    c = bytes.fromhex(cmd)
    op, sub = c[0], c[3]
    m = set()
    if op == 0x15 and sub == 0x01:
        m |= set(range(11, 17))
    if op == 0x15 and sub == 0x02:
        m |= set(range(9, 25))
    if op == 0x02 and sub == 0x04:
        addr = int.from_bytes(c[12:16], "little")
        n = c[8]
        for i in range(n):
            a = addr + i
            unit = (0x13040 <= a < 0x13060 or 0x13080 <= a < 0x13100 or
                    0x13100 <= a < 0x13140 or
                    (pad == 0 and 0x13140 <= a < 0x13150) or
                    0x13002 <= a < 0x13012)
            if unit:
                m.add(16 + i)
    if op == 0x0C and sub == 0x06:
        m |= set(range(9, 48))
        m.discard(12)
    if op == 0x11 and sub == 0x03 and pad == 0:
        m |= set(range(8, 37))
    return m


def load(path):
    rows = [l.rstrip("\n").split("\t") for l in open(path) if l.strip()]
    pairs = []
    for i, (d, h) in enumerate(rows):
        if d != "O":
            continue
        reply = rows[i + 1][1] if i + 1 < len(rows) and rows[i + 1][0] == "I" else None
        pairs.append((h, reply))
    return pairs


# Captured EP0 vendor reads (bRequest 3 identity, 2 info) of the two units
EP0 = {
    0: ("0100484557313030303131393037393200007e056920010601232323a0a0a0e6e6e6323232"
        + "ff" * 27,
        "0101050000000c0000009e2bababa93c"),
    1: ("0100484857353030303130363139333700007e057320010401" + "ff" * 39,
        "0101020000000c00000002bb5eaba93c"),
}


def main():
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
                        str(fw / "ns2_proto.cpp")] + objs + ["-o", str(exe)],
                       check=True)

        bad = 0
        for pad, name in ((0, "pro2"), (1, "gc")):
            pairs = load(fix / f"usb_bulk_{name}.tsv")
            inp = "\n".join(p[0] for p in pairs) + "\n"
            out = subprocess.run([str(exe), str(pad)], input=inp,
                                 capture_output=True, text=True,
                                 check=True).stdout.split("\n")
            checked = 0
            for (cmd, real), ours in zip(pairs, out):
                if real is None:
                    continue
                o, r = bytes.fromhex(ours), bytes.fromhex(real)
                if not cmp_masked(o, r, masks(cmd, r, pad)):
                    bad += 1
                    print(f"{name}: {cmd}\n  real {real}\n  ours {ours}")
                checked += 1
            print(f"{name}: {checked} captured replies compared")

        st = subprocess.run([str(exe)], capture_output=True, text=True,
                            check=True).stdout.split()
        for pad in (0, 1):
            ident, info = st[2 * pad], st[2 * pad + 1]
            ri, rf = EP0[pad]
            mi = set(range(2, 18))
            if not cmp_masked(bytes.fromhex(ident), bytes.fromhex(ri), mi):
                bad += 1
                print(f"EP0 identity {pad}:\n  real {ri}\n  ours {ident}")
            if not cmp_masked(bytes.fromhex(info), bytes.fromhex(rf),
                              set(range(10, 16))):
                bad += 1
                print(f"EP0 info {pad}:\n  real {rf}\n  ours {info}")
        if bad:
            sys.exit(f"ns2_proto: {bad} mismatches")
        print("ns2_proto: OK")


main()
