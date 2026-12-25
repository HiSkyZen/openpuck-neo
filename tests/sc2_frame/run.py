"""The controller's F1 reply decoder (sc2_frame.cpp, triton.cpp), compiled whole.

  - frames of the lengths sniffed on air (49 = 0x45, 57 = 0x42, 66 = 0x45 + a 15-byte 0x43): every record is
    found and every field lands where docs/PROTOCOL.md section 8 puts it;
  - a record is bounded by the received LENGTH, not by the buffer, where an older frame still lies;
  - fuzz: random and mutated frames in exact-size heap blocks, so ASan sees one byte too many.

  python3 tests/sc2_frame/run.py
"""
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
fw = R / "OpenPuck"

src = r'''
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#include "sc2_frame.h"
typedef std::vector<uint8_t> Bytes;

static Bytes report(uint8_t id, int len)
{
	Bytes r(len);
	for (int i = 0; i < len; i++)
		r[i] = (uint8_t)(i * 37 + 11); // distinct, high bits set in some
	r[0] = id;
	return r;
}
static void add(Bytes &f, uint8_t tag, const Bytes &body)
{
	f.push_back((uint8_t)body.size());
	f.push_back(tag);
	f.insert(f.end(), body.begin(), body.end());
	f[0] = (uint8_t)(f.size() - 2);
}
static Bytes f1() { return { 1, 0x07, 0xF1 }; }
static int u16(const Bytes &r, int at) { return r[at] | r[at + 1] << 8; }
static int16_t s16(const Bytes &r, int at) { return (int16_t)u16(r, at); }
static uint8_t trig(int v) { return (uint8_t)(v / 128 > 255 ? 255 : v / 128); }

static void checkFields(const Bytes &r, const PuckInput &in, int pads)
{
	assert(in.lt == trig(u16(r, 0x06)) && in.rt == trig(u16(r, 0x08)));
	assert(in.lx == s16(r, 0x0A) && in.ly == s16(r, 0x0C));
	assert(in.rx == s16(r, 0x0E) && in.ry == s16(r, 0x10));
	assert(in.lpx == s16(r, pads) && in.lpy == s16(r, pads + 2) &&
	       in.lpp == u16(r, pads + 4));
	assert(in.rpx == s16(r, pads + 6) && in.rpy == s16(r, pads + 8) &&
	       in.rpp == u16(r, pads + 10));
	assert(in.ax == s16(r, 0x22) && in.ay == s16(r, 0x24) &&
	       in.az == s16(r, 0x26));
	assert(in.gx == s16(r, 0x28) && in.gy == s16(r, 0x2A) &&
	       in.gz == s16(r, 0x2C));
}

static void known()
{
	const Bytes r45 = report(0x45, 46), r42 = report(0x42, 54),
		    r43 = report(0x43, 15);
	Sc2Record r;
	Bytes f = f1();
	add(f, 6, r45);
	assert(f[0] == 49);
	Sc2FrameWalk a(f.data(), f.size());
	assert(a.next(&r) && r.kind == SC2_REC_INPUT && r.len == 46);
	PuckInput in = {};
	in.buttons = 0x1234;
	sc2DecodeInput(0, r.body, r.len, &in);
	checkFields(r45, in, 0x12);
	assert(in.imuTimestampUs == ((uint32_t)u16(r45, 0x1E) |
				     (uint32_t)u16(r45, 0x20) << 16));
	assert(in.buttons == 0x1234 && !in.qw && !in.qx && !in.qy && !in.qz);
	assert(!a.next(&r) && !a.next(&r));

	add(f, 6, r43);
	assert(f[0] == 66);
	Sc2FrameWalk b(f.data(), f.size());
	assert(b.next(&r) && r.kind == SC2_REC_INPUT);
	assert(b.next(&r) && r.kind == SC2_REC_STATUS && r.len == 15 &&
	       r.body[0] == 0x43);
	assert(!b.next(&r));

	f = f1();
	add(f, 6, r42);
	assert(f[0] == 57);
	Sc2FrameWalk c(f.data(), f.size());
	assert(c.next(&r) && r.kind == SC2_REC_INPUT && r.len == 54);
	in = {};
	sc2DecodeInput(0, r.body, r.len, &in);
	checkFields(r42, in, 0x12);
	assert(in.qw == s16(r42, 0x2E) && in.qx == s16(r42, 0x30) &&
	       in.qy == s16(r42, 0x32) && in.qz == s16(r42, 0x34));

	// 0x47: a trackpad timestamp pushes the pads up by two, and its IMU clock is a wrapping u16 of 32 us
	Bytes r47 = report(0x47, 46);
	r47[32] = 0xFE;
	r47[33] = 0xFF;
	in = {};
	sc2DecodeInput(1, r47.data(), 46, &in);
	checkFields(r47, in, 0x14);
	const uint32_t t0 = in.imuTimestampUs;
	r47[32] = 3;
	r47[33] = 0;
	sc2DecodeInput(1, r47.data(), 46, &in);
	assert(in.imuTimestampUs - t0 == 5 * 32);

	// a report without its motion tail keeps the last motion
	const PuckInput before = in;
	std::unique_ptr<uint8_t[]> shortRep(new uint8_t[28]);
	memcpy(shortRep.get(), r45.data(), 28);
	sc2DecodeInput(0, shortRep.get(), 28, &in);
	assert(in.lx == s16(r45, 0x0A) && in.rpy == s16(r45, 0x1A));
	assert(in.ax == before.ax && in.gz == before.gz &&
	       in.imuTimestampUs == before.imuTimestampUs);

	const struct { uint8_t tag, id, len; Sc2RecordKind kind; } k[] = {
		{ 6, 0x45, 27, SC2_REC_REPORT }, { 6, 0x45, 28, SC2_REC_INPUT },
		{ 6, 0x47, 45, SC2_REC_REPORT }, { 6, 0x47, 47, SC2_REC_REPORT },
		{ 6, 0x43, 1, SC2_REC_REPORT },	 { 6, 0x44, 3, SC2_REC_STATUS },
		{ 6, 0x79, 9, SC2_REC_REPORT },	 { 2, 0x45, 46, SC2_REC_RESULT },
		{ 4, 0x83, 40, SC2_REC_RESPONSE }, { 9, 0x45, 46, SC2_REC_OTHER },
	};
	for (auto &t : k) {
		f = f1();
		add(f, t.tag, report(t.id, t.len));
		Sc2FrameWalk w(f.data(), f.size());
		assert(w.next(&r) && r.kind == t.kind && r.len == t.len);
	}
}

static void bounds()
{
	Sc2Record r;
	// the radio buffer: 100 bytes, an older frame behind the received one
	uint8_t buf[100];
	const Bytes rep = report(0x45, 46);
	for (int cut = 0; cut < 48; cut++) {
		memset(buf, 0x11, sizeof buf);
		buf[2] = 0xF1;
		buf[3] = 46;
		buf[4] = 6;
		memcpy(buf + 5, rep.data(), 46);
		buf[0] = (uint8_t)(49 - cut);
		Sc2FrameWalk w(buf, sizeof buf);
		assert(w.next(&r) == (cut == 0));
	}
	// an oversized record after a good one: only the good one
	Bytes f = f1();
	add(f, 6, rep);
	f.push_back(16);
	f.push_back(6);
	f.resize(3 + 48 + 2 + 15, 0x43);
	f[0] = (uint8_t)(f.size() - 2);
	f.resize(100, 0x43);
	Sc2FrameWalk w(f.data(), f.size());
	assert(w.next(&r) && r.len == 46 && !w.next(&r));
	// a zero length ends it, 0xFE does not wrap, LENGTH beyond the buffer stops at the buffer
	memset(buf, 0, sizeof buf);
	buf[0] = 60;
	assert(!Sc2FrameWalk(buf, sizeof buf).next(&r));
	buf[3] = 0xFE;
	buf[4] = 6;
	assert(!Sc2FrameWalk(buf, sizeof buf).next(&r));
	memset(buf, 1, sizeof buf);
	buf[0] = 255;
	Sc2FrameWalk big(buf, sizeof buf);
	int n = 0;
	while (big.next(&r))
		assert(r.body + r.len <= buf + sizeof buf && ++n < 100);
	assert(n == 32);
	for (size_t cap = 0; cap < 6; cap++) {
		std::unique_ptr<uint8_t[]> s(new uint8_t[cap]);
		memset(s.get(), 0xFF, cap);
		assert(!Sc2FrameWalk(s.get(), cap).next(&r));
	}
}

static uint32_t s_rng = 0x2545F491;
static uint32_t rnd()
{
	s_rng ^= s_rng << 13;
	s_rng ^= s_rng >> 17;
	return s_rng ^= s_rng << 5;
}

static void fuzz()
{
	Bytes seed[4];
	for (auto &s : seed)
		s = f1();
	add(seed[0], 6, report(0x45, 46));
	add(seed[0], 6, report(0x43, 15));
	add(seed[1], 6, report(0x42, 54));
	add(seed[2], 6, report(0x47, 46));
	add(seed[2], 2, report(0, 4));
	add(seed[3], 4, report(0x83, 63));
	PuckInput in = {};
	uint32_t seen[6] = {};
	for (int i = 0; i < 300000; i++) {
		Bytes f = i % 4 ? seed[rnd() % 4] : Bytes(rnd() % 101);
		if (i % 4 == 0)
			for (auto &b : f)
				b = (uint8_t)rnd();
		else
			for (uint32_t m = rnd() % 4; m; m--)
				f[rnd() % (rnd() % 2 ? 6 : f.size())] =
					(uint8_t)rnd();
		if (rnd() % 8 == 0)
			f.resize(rnd() % (f.size() + 1));
		const size_t cap = f.size();
		std::unique_ptr<uint8_t[]> p(new uint8_t[cap]);
		if (cap)
			memcpy(p.get(), f.data(), cap);
		const size_t end =
			cap && (size_t)f[0] + 2 < cap ? f[0] + 2u : cap;
		Sc2FrameWalk w(p.get(), cap);
		Sc2Record r;
		size_t at = 3;
		while (w.next(&r)) {
			assert(r.len && r.body == p.get() + at + 2);
			at += 2 + r.len;
			assert(at <= end);
			seen[r.kind]++;
			if (r.kind != SC2_REC_INPUT)
				continue;
			std::unique_ptr<uint8_t[]> rep(new uint8_t[r.len]);
			memcpy(rep.get(), r.body, r.len);
			sc2DecodeInput((uint8_t)(rnd() % 6), rep.get(), r.len,
				       &in);
		}
	}
	for (uint32_t n : seen) // the corpus reaches every kind
		assert(n > 100);
}

int main()
{
	known();
	bounds();
	fuzz();
	puts("sc2_frame: OK");
}
'''
with tempfile.TemporaryDirectory() as td:
    t = Path(td)
    (t / "t.cpp").write_text(src)
    subprocess.run(["g++", "-std=c++14", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unknown-pragmas", "-O1", "-g",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    f"-I{fw}", str(t / "t.cpp"), str(fw / "sc2_frame.cpp"),
                    str(fw / "triton.cpp"), "-o", str(t / "t")], check=True)
    subprocess.run([str(t / "t")], check=True)
