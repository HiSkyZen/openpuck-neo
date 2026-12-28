"""Settings journal (settings_journal.cpp) against a RAM model of the nRF52840 flash.

The model enforces the hardware rules the journal relies on: a program can only clear bits, an erase is
per page, and a partial erase only finishes after enough 2 ms steps. Power loss is modelled by aborting at
every program operation in turn and rebooting (sjBegin): the file must read either the old or the new
content, never a mix, and the journal must keep working afterwards.
"""
from pathlib import Path
import subprocess, sys, tempfile

r = Path(__file__).resolve().parents[2]
test = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "settings_journal.h"

// the journal window: 8 pages (2 banks of 4). Every access is checked against it, so the journal can never
// program or erase anything outside its own pages.
#define NP 8
#define BANK_BYTES ((int)(SJ_BANK_PAGES * SJ_PAGE_BYTES))
static_assert(NP == SJ_PAGES, "model window");
static uint32_t flash[NP][1024];
static int eraseLeft[NP];         // partial steps still needed
static long erases[NP];
static long budget = -1;          // program ops until "power loss", -1 = never
static long programs = 0;
struct PowerLoss {};
std::map<std::string, std::vector<uint8_t>> base; // LittleFS
static int baseWrites = 0;

const volatile uint32_t *sjHwPage(uint8_t p)
{
	assert(p < NP);
	return flash[p];
}
bool sjHwProgram(uint8_t p, uint16_t w, uint32_t v)
{
	assert(p < NP && w < 1024);
	if (budget == 0)
		throw PowerLoss();
	if (budget > 0)
		budget--;
	programs++;
	if ((flash[p][w] & v) != v)
		return false;
	flash[p][w] &= v;
	return true;
}
void sjHwEraseStep(uint8_t p, bool stepwise)
{
	assert(p < NP);
	erases[p]++;
	if (!stepwise) {
		for (auto &w : flash[p]) w = 0xFFFFFFFFu;
		eraseLeft[p] = 0;
		return;
	}
	if (eraseLeft[p] <= 0)
		eraseLeft[p] = 43;
	// a partial erase lifts bits gradually: the page reads garbage until the last step
	for (int i = 0; i < 1024; i += 7) flash[p][i] |= 1u << (eraseLeft[p] % 32);
	if (--eraseLeft[p] == 0)
		for (auto &w : flash[p]) w = 0xFFFFFFFFu;
}
bool sjHwUsable() { return true; }
bool sjHwBaseWrite(const char *path, const uint8_t *d, size_t n)
{
	base[path] = std::vector<uint8_t>(d, d + n);
	baseWrites++;
	return true;
}

static std::vector<uint8_t> rd(const char *path)
{
	uint8_t b[2048];
	int n = sjRead(path, b, sizeof b);
	if (n < 0) {
		auto it = base.find(path);
		return it == base.end() ? std::vector<uint8_t>() : it->second;
	}
	return std::vector<uint8_t>(b, b + n);
}
static std::vector<uint8_t> pattern(size_t n, int seed)
{
	std::vector<uint8_t> v(n);
	for (size_t i = 0; i < n; i++) v[i] = (uint8_t)(i * 7 + seed);
	return v;
}
static bool wr(const char *path, const std::vector<uint8_t> &v)
{
	return sjWrite(path, v.data(), v.size());
}
static void reboot() { sjBegin(); }
static void fresh()
{
	for (auto &p : flash) for (auto &w : p) w = 0xFFFFFFFFu;
	for (int i = 0; i < NP; i++) eraseLeft[i] = 0;
	base.clear();
	budget = -1;
	reboot();
}
static uint32_t now = 1000;
static uint8_t tmp8[8];
static void tick(bool link, int n = 1)
{
	for (int i = 0; i < n; i++) { now += 10; sjTask(now, link); }
}

static bool allBlank()
{
	for (auto &p : flash)
		for (auto w : p)
			if (w != 0xFFFFFFFFu) return false;
	return true;
}

// every journaled file at its real size: cfg, profset, btnmap, binds x3, then what play writes besides the
// panel: bonds, host, the Lizard maps, the Switch Pro motion setting and calibrations, the Elite 2 profiles and
// the PS5 auth capture, and the impulse trigger tones
static const char *const ALL[] = { "/cfg.bin", "/profset.bin", "/btnmap.bin", "/binds.bin", "/binds1.bin", "/binds2.bin",
	"/bonds.bin", "/host.bin", "/lizard_map.bin", "/lizard_map2.bin", "/lizard_map3.bin", "/swprocfg.bin",
	"/swimucal0.bin", "/swimucal1.bin", "/swimucal2.bin", "/swimucal3.bin", "/elite2.bin", "/p5cap.bin", "/imptone.bin" };
static const size_t SZ[] = { 300, 1436, 406, 1436, 1436, 1436, 100, 4, 771, 771, 771, 2, 256, 256, 256, 256, 634, 428, 57 };
#define NF ((int)(sizeof ALL / sizeof ALL[0]))

static void allFiles()
{
	std::vector<uint8_t> v[NF];
	fresh();
	tick(true);
	for (int f = 0; f < NF; f++) {
		v[f] = pattern(SZ[f], 30 + f);
		assert(wr(ALL[f], v[f]));
	}
	reboot();
	tick(true);
	for (int f = 0; f < NF; f++) assert(rd(ALL[f]) == v[f]);
	// a long session of edits: several compactions, each a snapshot of every file
	long e0[NP];
	memcpy(e0, erases, sizeof e0);
	for (int i = 0; i < 3000; i++) {
		const int f = i % NF;
		v[f][(i * 31) % SZ[f]] ^= (uint8_t)(1 + i);
		assert(wr(ALL[f], v[f]));
		tick(true);
		if (i % 97 == 0) {
			reboot();
			tick(true);
			for (int g = 0; g < NF; g++) assert(rd(ALL[g]) == v[g]);
		}
	}
	SjStats st;
	sjStats(&st);
	assert(st.compactions >= 3);
	for (int p = 0; p < NP; p++) assert(erases[p] > e0[p]); // both banks, every page of each, got recycled
	reboot();
	tick(true);
	for (int f = 0; f < NF; f++) assert(rd(ALL[f]) == v[f]);

	// power loss at every program op of a compaction that carries every file
	for (long k = 0;; k++) {
		fresh();
		tick(true);
		for (int f = 0; f < NF; f++) assert(wr(ALL[f], pattern(SZ[f], 50 + f)));
		auto c = pattern(SZ[1], 51);
		for (;;) {
			SjStats s2;
			sjStats(&s2);
			if (s2.used + 620 > BANK_BYTES) break;
			c[k % 7] ^= 0xFF;
			assert(wr(ALL[1], c));
		}
		auto oldc = c, newc = c;
		// a 600-byte span patch (a 612-byte record) that no longer fits: compaction
		for (int i = 300; i < 900; i++) newc[i] ^= 0x3C;
		budget = k;
		bool lost = false;
		try {
			wr(ALL[1], newc);
		} catch (PowerLoss &) {
			lost = true;
		}
		budget = -1;
		reboot();
		tick(true);
		auto got = rd(ALL[1]);
		assert(got == oldc || got == newc);
		for (int f = 0; f < NF; f++)
			if (f != 1) assert(rd(ALL[f]) == pattern(SZ[f], 50 + f));
		if (!lost) break;
	}

	// a file over its journal slot goes to LittleFS, and the journal forgets its old copy
	fresh();
	tick(true);
	assert(wr(ALL[3], v[3]));
	auto big = pattern(SJ_CAP_BINDS + 4, 1);
	assert(!wr(ALL[3], big));
	base[ALL[3]] = big;
	reboot();
	assert(rd(ALL[3]) == big);

	// controller gone (the old way): every save is a LittleFS write, the journal keeps nothing
	fresh();
	tick(false);
	for (int f = 0; f < NF; f++) assert(!wr(ALL[f], v[f]));
	assert(allBlank());

	// TRIM: a session's edits to every file, then the controller goes away: after the settle time each file is
	// written back once and the journal holds nothing; the next link journals again
	fresh();
	tick(true);
	for (int f = 0; f < NF; f++) assert(wr(ALL[f], v[f]));
	for (int f = 0; f < NF; f++) {
		v[f][0] ^= 0x11;
		assert(wr(ALL[f], v[f]));
	}
	baseWrites = 0;
	base.clear();
	tick(false, 400);
	assert(baseWrites == NF);
	for (int f = 0; f < NF; f++) assert(base[ALL[f]] == v[f] && sjRead(ALL[f], tmp8, sizeof tmp8) == -1);
	tick(true);
	v[6][3] ^= 0x40;
	assert(wr(ALL[6], v[6]));
	reboot();
	assert(rd(ALL[6]) == v[6]);

	// before a firmware update: all six written back, the whole window empty apart from one bank header
	fresh();
	tick(true);
	for (int f = 0; f < NF; f++) assert(wr(ALL[f], v[f]));
	for (int i = 0; i < 400; i++) { // until a compaction has left a used bank to erase
		v[4][i] ^= 1;
		assert(wr(ALL[4], v[4]));
	}
	baseWrites = 0;
	base.clear();
	assert(sjPrepareUpdate());
	assert(baseWrites == NF);
	for (int f = 0; f < NF; f++) assert(base[ALL[f]] == v[f]);
	int nonBlank = 0;
	for (int p = 0; p < NP; p++)
		for (int i = 0; i < 1024; i++) nonBlank += flash[p][i] != 0xFFFFFFFFu;
	// the active bank's magic + generation, and the kept copy of the pairings (a FULL and a BASE record)
	assert(nonBlank == 2 + 28 + 3);
	reboot();
	for (int f = 0; f < NF; f++) assert(sjRead(ALL[f], tmp8, sizeof tmp8) == -1 && rd(ALL[f]) == v[f]);

	// factory erase: every page blank, nothing left to replay
	fresh();
	tick(true);
	for (int f = 0; f < NF; f++) assert(wr(ALL[f], v[f]));
	for (int i = 0; i < 400; i++) {
		v[1][i] ^= 2;
		assert(wr(ALL[1], v[1]));
	}
	sjErase();
	assert(allBlank());
	base.clear();
	reboot();
	for (int f = 0; f < NF; f++) assert(sjRead(ALL[f], tmp8, sizeof tmp8) == -1);
}

// a journal left by the first build (one 4 KB page per log, magic "SJRN"): replayed into LittleFS, then wiped
static uint32_t crc32(uint32_t c, const uint8_t *p, size_t n)
{
	c = ~c;
	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
	}
	return ~c;
}
static int v1Rec(int page, int at, int type, int file, int off, const std::vector<uint8_t> &d)
{
	uint32_t w0 = 0x5Au << 24 | (uint32_t)type << 16 | (uint32_t)file << 8, w1 = (uint32_t)off << 16 | d.size();
	uint8_t h[8];
	memcpy(h, &w0, 4);
	memcpy(h + 4, &w1, 4);
	uint32_t c = crc32(crc32(0, h, 8), d.data(), d.size());
	if (c == 0xFFFFFFFFu) c = 0xFFFFFFFEu;
	flash[page][at++] = w0;
	flash[page][at++] = w1;
	for (size_t i = 0; i < d.size(); i += 4) {
		uint32_t w = 0xFFFFFFFFu;
		memcpy(&w, d.data() + i, d.size() - i < 4 ? d.size() - i : 4);
		flash[page][at++] = w;
	}
	flash[page][at++] = c;
	return at;
}
static void legacy()
{
	for (int newer = 0; newer < 2; newer++) {
		for (auto &p : flash) for (auto &w : p) w = 0xFFFFFFFFu;
		base.clear();
		base["/cfg.bin"] = pattern(244, 1); // what LittleFS had before the journal's edits
		// one older, invalidated log and the live one, on either page
		auto c = pattern(244, 2), ps = pattern(1436, 3);
		const int live = newer ? 1 : 0, dead = live ^ 1;
		flash[dead][0] = 0;
		flash[dead][1] = 4;
		v1Rec(dead, 2, 1, 0, 0, pattern(244, 99));
		flash[live][0] = 0x4E524A53u;
		flash[live][1] = 5;
		int at = v1Rec(live, 2, 1, 0, 0, c);
		at = v1Rec(live, at, 1, 1, 0, ps);
		c[10] ^= 0x77;
		v1Rec(live, at, 2, 0, 10, std::vector<uint8_t>(c.begin() + 10, c.begin() + 11));
		baseWrites = 0;
		reboot();
		assert(baseWrites == 2 && base["/cfg.bin"] == c && base["/profset.bin"] == ps);
		assert(allBlank());
		assert(rd("/cfg.bin") == c && sjRead("/cfg.bin", tmp8, sizeof tmp8) == -1);
		// and the banked journal works from there
		tick(true);
		c[0] ^= 1;
		assert(wr("/cfg.bin", c));
		reboot();
		assert(rd("/cfg.bin") == c);
	}
}

// a journal left by the first banked build ("SRJ2": banks of two pages at pages 0 and 2): replayed into
// LittleFS, then the whole window wiped, from either bank
static void legacyV2()
{
	for (int newer = 0; newer < 2; newer++) {
		for (auto &p : flash) for (auto &w : p) w = 0xFFFFFFFFu;
		base.clear();
		base["/btnmap.bin"] = pattern(406, 5);
		auto c = pattern(300, 6), b1 = pattern(1436, 7);
		const int live = newer ? 2 : 0, dead = live ^ 2;
		flash[dead][0] = 0;
		flash[dead][1] = 8;
		v1Rec(dead, 2, 1, 0, 0, pattern(300, 99));
		flash[live][0] = 0x324A5253u;
		flash[live][1] = 9;
		int at = v1Rec(live, 2, 1, 0, 0, c);
		at = v1Rec(live, at, 1, 4, 0, b1);
		c[20] ^= 0x5A;
		v1Rec(live, at, 2, 0, 20, std::vector<uint8_t>(c.begin() + 20, c.begin() + 21));
		baseWrites = 0;
		reboot();
		assert(baseWrites == 2 && base["/cfg.bin"] == c && base["/binds1.bin"] == b1);
		assert(base["/btnmap.bin"] == pattern(406, 5));
		assert(allBlank());
		assert(sjRead("/cfg.bin", tmp8, sizeof tmp8) == -1);
		// the new layout works from there, the new files too
		tick(true);
		auto bo = pattern(100, 8);
		assert(wr("/bonds.bin", bo));
		reboot();
		assert(rd("/bonds.bin") == bo && rd("/cfg.bin") == c);
	}
}

// bonds.bin as bonds.cpp lays it out: per slot [used][24-byte record], four slots
static std::vector<uint8_t> bondsImg(const int ctl[4])
{
	std::vector<uint8_t> v(4 * 25, 0);
	for (int s = 0; s < 4; s++)
		if (ctl[s]) {
			v[s * 25] = 1;
			for (int i = 0; i < 24; i++)
				v[s * 25 + 1 + i] = (uint8_t)(ctl[s] * 31 + i);
		}
	return v;
}

// Four slots through the journal while a controller is linked: pair all four, move slot 3's controller to slot 1
// (the Device page swap), delete slot 2, and each state must come back whole after a reboot and after the
// unlinked write-back into LittleFS -- slot 1 included (the first record byte of the file).
static void bondSlots()
{
	fresh();
	tick(true);
	const int all[4] = { 1, 2, 3, 4 };
	auto b = bondsImg(all);
	assert(wr("/bonds.bin", b));
	reboot();
	assert(rd("/bonds.bin") == b);
	const int moved[4] = { 3, 2, 1, 4 }; // swap slot 1 and slot 3
	b = bondsImg(moved);
	assert(wr("/bonds.bin", b));
	reboot();
	assert(rd("/bonds.bin") == b && rd("/bonds.bin")[0] == 1);
	const int deleted[4] = { 3, 0, 1, 4 }; // delete slot 2
	b = bondsImg(deleted);
	assert(wr("/bonds.bin", b));
	reboot();
	auto got = rd("/bonds.bin");
	assert(got == b);
	int mask = 0;
	for (int s = 0; s < 4; s++)
		if (got[s * 25])
			mask |= 1 << s;
	assert(mask == 0xD); // slots 1, 3, 4
	// only slot 1 left: the smallest edit still lands on the first byte
	const int one[4] = { 3, 0, 0, 0 };
	b = bondsImg(one);
	assert(wr("/bonds.bin", b));
	reboot();
	assert(rd("/bonds.bin") == b);
	// controller gone: the journal writes back and LittleFS holds the same four slots
	tick(false, 400);
	assert(base["/bonds.bin"] == b);
}

// Each pairing file has its own kept copy, through write-back and compaction, next to the others'.
static void everyPairingKept()
{
	const char *P[4] = { "/bonds.bin", "/jc2_bonds.bin", "/ns2p_bond.bin", "/ns2g_bond.bin" };
	const size_t N[4] = { 100, 52, 52, 48 };
	uint8_t t[128];
	auto check = [&](int from) {
		for (int i = from; i < 4; i++) {
			const auto w = pattern(N[i], 10 + i);
			assert(sjReadBackup(P[i], t, sizeof t) == (int)N[i] && !memcmp(t, w.data(), N[i]));
			assert(sjRead(P[i], t, sizeof t) == -1);
		}
	};
	fresh();
	tick(false);
	assert(!sjTakesSaves());
	for (int i = 0; i < 4; i++)
		sjKeepBackup(P[i], pattern(N[i], 10 + i).data(), N[i]);
	check(0);
	reboot();
	check(0);
	// one of them saved while linked: the journal's own content, the others' copies stay
	tick(true);
	assert(sjTakesSaves());
	assert(wr(P[0], pattern(100, 50)));
	check(1);
	for (int i = 0; i < 3000; i++) {
		assert(wr("/cfg.bin", pattern(300, i)));
		tick(true);
	}
	check(1);
	reboot();
	assert(rd(P[0]) == pattern(100, 50));
	check(1);
	tick(false, 400);
	check(1);
	assert(sjReadBackup(P[0], t, sizeof t) == 100 && !memcmp(t, pattern(100, 50).data(), 100));
}

// The kept copy of bonds.bin: never in force (sjRead stays -1, no write-back), there after every way the file goes
// back to LittleFS, and whole at every point of a power loss.
static void bondsBackup()
{
	const char *B = "/bonds.bin", *CFG = "/cfg.bin";
	uint8_t t[128];
	auto kept = [&]() {
		const int n = sjReadBackup(B, t, sizeof t);
		return n < 0 ? std::vector<uint8_t>() : std::vector<uint8_t>(t, t + n);
	};
	auto a = pattern(100, 1), b = pattern(100, 2), c = pattern(100, 3);
	fresh();
	tick(false);
	assert(kept().empty());
	sjKeepBackup(CFG, a.data(), a.size()); // no copy of any other file
	assert(allBlank());
	sjKeepBackup(B, a.data(), a.size());
	const long p0 = programs;
	sjKeepBackup(B, a.data(), a.size());
	assert(programs == p0); // unchanged: nothing written
	baseWrites = 0;
	for (int i = 0; i < 3; i++) {
		reboot();
		assert(kept() == a && sjRead(B, t, sizeof t) == -1);
		tick(false, 400);
	}
	assert(baseWrites == 0);
	// linked: the journal's own content is in force and no copy is offered; written back, it becomes the copy
	tick(true);
	assert(wr(B, b) && kept().empty() && rd(B) == b);
	sjKeepBackup(B, a.data(), a.size());
	assert(rd(B) == b);
	tick(false, 400);
	assert(base[B] == b && kept() == b);
	reboot();
	assert(kept() == b);
	// through compactions of other files
	tick(true);
	for (int i = 0; i < 3000; i++) {
		assert(wr(CFG, pattern(300, i)));
		tick(true);
	}
	assert(kept() == b);
	reboot();
	assert(kept() == b && sjRead(B, t, sizeof t) == -1);
	for (long k = 0;; k++) {
		fresh();
		tick(false);
		sjKeepBackup(B, a.data(), a.size());
		tick(true);
		assert(wr(CFG, pattern(300, 1)));
		budget = k;
		bool lost = false;
		try {
			sjKeepBackup(B, c.data(), c.size());
			tick(false, 400); // and the bank switch of the write-back
		} catch (PowerLoss &) {
			lost = true;
		}
		budget = -1;
		reboot();
		const auto got = sjRead(B, t, sizeof t) < 0 ? kept() : rd(B);
		assert(got == a || got == c);
		if (!lost)
			break;
	}
	sjErase();
	reboot();
	assert(kept().empty());
}

int main()
{
	bondsBackup();
	everyPairingKept();
	const char *CFG = "/cfg.bin", *PS = "/profset.bin";
	bondSlots();
	// no controller linked: the journal stays out of the way, LittleFS takes the file
	fresh();
	tick(false);
	auto a = pattern(244, 1);
	assert(!wr(CFG, a));
	uint8_t tmp[8];
	assert(sjRead(CFG, tmp, sizeof tmp) == -1);
	// linked: the first save is a FULL record, later ones patch only the changed span
	tick(true);
	assert(wr(CFG, a));
	assert(rd(CFG) == a);
	SjStats st;
	sjStats(&st);
	const uint16_t used0 = st.used;
	auto b = a;
	b[17] ^= 0x55;
	long p0 = programs;
	assert(wr(CFG, b));
	assert(programs - p0 <= 4); // header, offset/len, one data word, crc
	sjStats(&st);
	assert(st.used == used0 + 16);
	p0 = programs;
	assert(wr(CFG, b) && programs == p0); // unchanged: nothing written
	reboot();
	tick(true);
	assert(rd(CFG) == b);
	auto ps = pattern(1436, 3);
	assert(wr(PS, ps));
	reboot();
	tick(true);
	assert(rd(CFG) == b && rd(PS) == ps);

	// many edits: the page fills, compacts into the other one, and the old page is erased in steps
	for (int i = 0; i < 1600; i++) {
		b[i % 244] = (uint8_t)(b[i % 244] + 1);
		assert(wr(CFG, b));
		if (i % 3 == 0) {
			ps[(i * 13) % 1436] ^= 1;
			assert(wr(PS, ps));
		}
		tick(true);
	}
	sjStats(&st);
	assert(st.compactions >= 1);
	tick(true, 200);
	reboot();
	tick(true);
	assert(rd(CFG) == b && rd(PS) == ps);

	// power loss at every program op of a patch, a FULL write and a compaction: old or new, never a mix
	for (int scenario = 0; scenario < 3; scenario++) {
		for (long k = 0;; k++) {
			fresh();
			tick(true);
			auto oldc = pattern(244, 9);
			assert(wr(CFG, oldc));
			assert(wr(PS, pattern(1436, 4)));
			if (scenario == 2) {
				// fill up to just before a compaction
				SjStats s2;
				auto c = oldc;
				for (;;) {
					sjStats(&s2);
					if (s2.used + 90 > BANK_BYTES) break;
					c[5] ^= 0xFF;
					assert(wr(CFG, c));
				}
				oldc = c;
			}
			auto newc = oldc;
			if (scenario == 1)
				newc = pattern(244, 77); // whole-file change: a FULL record
			else
				for (int i = 40; i < 120; i++) newc[i] ^= 0xA5; // a span patch (forces compaction in 2)
			budget = k;
			bool lost = false;
			try {
				wr(CFG, newc);
			} catch (PowerLoss &) {
				lost = true;
			}
			budget = -1;
			reboot();
			tick(true);
			auto got = rd(CFG);
			assert(got == oldc || got == newc);
			assert(rd(PS) == pattern(1436, 4));
			// and it keeps working
			auto after = newc;
			after[0] ^= 1;
			assert(wr(CFG, after));
			reboot();
			tick(true);
			assert(rd(CFG) == after);
			if (!lost) break;
		}
	}

	// controller gone: saves go to LittleFS and the journal forgets its copy (BASE record)...
	fresh();
	tick(true);
	auto c1 = pattern(244, 20), c2 = pattern(244, 21);
	assert(wr(CFG, c1));
	tick(false);
	assert(!wr(CFG, c2));
	base[CFG] = c2; // what storageWriteFile then writes
	reboot();
	tick(true);
	assert(rd(CFG) == c2);
	// ...and the idle cleanup writes the journal back to LittleFS and leaves it empty
	fresh();
	tick(true);
	assert(wr(CFG, c1) && wr(PS, ps));
	baseWrites = 0;
	tick(false, 400);
	assert(baseWrites == 2 && base[CFG] == c1 && base[PS] == ps);
	assert(sjRead(CFG, tmp, sizeof tmp) == -1);
	reboot();
	assert(sjRead(CFG, tmp, sizeof tmp) == -1 && rd(CFG) == c1);
	for (int p = 0; p < NP; p++) {
		bool blank = true;
		for (int i = p % SJ_BANK_PAGES ? 0 : 2; i < 1024; i++) blank &= flash[p][i] == 0xFFFFFFFFu;
		assert(blank); // at most a bank header left, the spare fully erased
	}

	// before a firmware update: written back and erased even while linked
	fresh();
	tick(true);
	assert(wr(CFG, c2));
	assert(sjPrepareUpdate());
	assert(base[CFG] == c2);
	reboot();
	assert(sjRead(CFG, tmp, sizeof tmp) == -1);

	// factory erase drops the journal
	fresh();
	tick(true);
	assert(wr(CFG, c1));
	sjErase();
	reboot();
	assert(sjRead(CFG, tmp, sizeof tmp) == -1);
	// files the journal does not handle always go to LittleFS
	tick(true);
	assert(!sjWrite("/rsttag", tmp, 4));

	allFiles();
	legacy();
	legacyV2();
	return 0;
}
'''
# Every journaled file must be read through storageReadFile and written through storageWriteFile: a direct
# LittleFS open would miss what the journal holds (a read) or stall play with a page erase (a write). Only these
# files open LittleFS themselves: storage.cpp (the base) and the recovery build's reset tag (boot only).
import re
direct_ok = {'storage.cpp', 'config.cpp'}
for src in sorted((r / 'OpenPuck').glob('*.cpp')):
	text = src.read_text()
	if src.name not in direct_ok:
		assert not re.search(r'FILE_O_(READ|WRITE)|InternalFS\.remove', text), \
			f'{src.name} opens LittleFS directly; use storageReadFile / storageWriteFile'
journaled = re.findall(r'\{ "(/[\w.]+)", SJ_CAP_\w+ \}', (r / 'OpenPuck/settings_journal.cpp').read_text())
assert len(journaled) == 22, journaled

with tempfile.TemporaryDirectory() as td:
	p = Path(td) / 'test.cpp'
	p.write_text(test)
	subprocess.run(['g++', '-std=c++14', '-Wall', '-Wextra', '-Werror', '-DSJ_HOST_TEST',
			'-fsanitize=address,undefined', '-I' + str(r / 'OpenPuck'), str(p),
			str(r / 'OpenPuck/settings_journal.cpp'), '-o', td + '/t'], check=True)
	subprocess.run([td + '/t'], check=True, env={'ASAN_OPTIONS': 'detect_leaks=0'})
print('Settings journal: 22 files in 2x16 KB banks, patch/full records, compaction, power loss at every write, '
      'idle write-back (TRIM), kept copy of the pairings, update prep, factory erase, window bounds, v1 and v2 layout migration')
