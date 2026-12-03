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

static uint32_t flash[2][1024];
static int eraseLeft[2] = {0, 0}; // partial steps still needed
static long budget = -1;          // program ops until "power loss", -1 = never
static long programs = 0;
struct PowerLoss {};
std::map<std::string, std::vector<uint8_t>> base; // LittleFS
static int baseWrites = 0;

const volatile uint32_t *sjHwPage(uint8_t p) { return flash[p]; }
bool sjHwProgram(uint8_t p, uint16_t w, uint32_t v)
{
	assert(p < 2 && w < 1024);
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
	eraseLeft[0] = eraseLeft[1] = 0;
	base.clear();
	budget = -1;
	reboot();
}
static uint32_t now = 1000;
static void tick(bool link, int n = 1)
{
	for (int i = 0; i < n; i++) { now += 10; sjTask(now, link); }
}

int main()
{
	const char *CFG = "/cfg.bin", *PS = "/profset.bin";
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
	for (int i = 0; i < 400; i++) {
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
					if (s2.used + 300 > 4096) break;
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
	for (int p = 0; p < 2; p++) {
		bool blank = true;
		for (int i = 2; i < 1024; i++) blank &= flash[p][i] == 0xFFFFFFFFu;
		assert(blank); // at most a header left, the spare fully erased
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
	assert(!sjWrite("/bonds.bin", tmp, 4));
	return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
	p = Path(td) / 'test.cpp'
	p.write_text(test)
	subprocess.run(['g++', '-std=c++14', '-Wall', '-Wextra', '-Werror', '-DSJ_HOST_TEST',
			'-fsanitize=address,undefined', '-I' + str(r / 'OpenPuck'), str(p),
			str(r / 'OpenPuck/settings_journal.cpp'), '-o', td + '/t'], check=True)
	subprocess.run([td + '/t'], check=True, env={'ASAN_OPTIONS': 'detect_leaks=0'})
print('Settings journal: patch/full records, compaction, power loss at every write, idle write-back, update prep')
