// See run.py. storage.cpp, lfs_check.cpp, settings_journal.cpp and bonds.cpp over the real littlefs, on a model of
// the nRF52840 flash and the core's one-page write cache that can lose power at any erase or program step.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include "bonds.h"
#include "InternalFileSystem.h"
#include "settings_journal.h"
#include "storage.h"
#include "lfs_check.h"
using namespace Adafruit_LittleFS_Namespace;

typedef std::vector<uint8_t> Bytes;
typedef std::map<std::string, Bytes> Files;
#define FS_BYTES 28672u
#define PAGE 4096u
#define BS 128u
#define BC 224u

struct PowerLoss {};
uint32_t testFlash[FS_BYTES / 4];
static uint32_t jFlash[SJ_PAGES][1024];
static long budget = -1; // flash steps until power is lost, -1 = never
static long steps = 0, pageErases = 0;
static bool garbageErase = false; // an erase cut short leaves random bits, not a blank page
static bool stuckFlash = false; // the flash takes no write
static void (*onFlush)() = nullptr;

static void step()
{
	if (budget == 0)
		throw PowerLoss();
	if (budget > 0)
		budget--;
	steps++;
}

// ---- the core's flash_nrf5x / flash_cache ----
static uint8_t cacheBuf[PAGE];
static uintptr_t cacheAt = 0;

static void erasePage(uintptr_t at)
{
	uint8_t *p = (uint8_t *)at;
	step();
	if (garbageErase && budget == 0)
		for (uint32_t i = 0; i < PAGE; i++)
			p[i] |= (uint8_t)rand();
	step();
	memset(p, 0xFF, PAGE);
	pageErases++;
}
bool flash_nrf5x_erase(uintptr_t at)
{
	erasePage(at);
	return true;
}
void flash_nrf5x_flush()
{
	if (!cacheAt)
		return;
	const uintptr_t at = cacheAt;
	cacheAt = 0;
	if (stuckFlash || !memcmp((void *)at, cacheBuf, PAGE))
		return;
	erasePage(at);
	// 36 bytes a step: cuts land inside entries, pointers and file data alike
	for (uint32_t i = 0; i < PAGE; i += 36) {
		step();
		memcpy((uint8_t *)at + i, cacheBuf + i,
		       std::min<uint32_t>(36, PAGE - i));
	}
	if (onFlush)
		onFlush();
}
int flash_nrf5x_write(uintptr_t dst, const void *src, uint32_t len)
{
	assert(dst >= (uintptr_t)testFlash &&
	       dst + len <= (uintptr_t)testFlash + FS_BYTES);
	const uint8_t *s = (const uint8_t *)src;
	while (len) {
		const uintptr_t off = (dst - (uintptr_t)testFlash) % PAGE,
				page = dst - off;
		const uint32_t n = std::min<uint32_t>(len, PAGE - off);
		if (page != cacheAt) {
			flash_nrf5x_flush();
			cacheAt = page;
			memcpy(cacheBuf, (void *)page, PAGE);
		}
		memcpy(cacheBuf + off, s, n);
		dst += n;
		s += n;
		len -= n;
	}
	return 0;
}
extern "C" {
static uintptr_t lba(lfs_block_t b, lfs_off_t off)
{
	return (uintptr_t)testFlash + b * BS + off;
}
static int fRead(const struct lfs_config *, lfs_block_t b, lfs_off_t off,
		 void *buf, lfs_size_t n)
{
	const uintptr_t at = lba(b, off);
	const bool hit = cacheAt && at >= cacheAt && at < cacheAt + PAGE;
	memcpy(buf, hit ? cacheBuf + (at - cacheAt) : (uint8_t *)at, n);
	return 0;
}
static int fProg(const struct lfs_config *, lfs_block_t b, lfs_off_t off,
		 const void *buf, lfs_size_t n)
{
	return flash_nrf5x_write(lba(b, off), buf, n);
}
static int fErase(const struct lfs_config *, lfs_block_t b)
{
	uint8_t ff[BS];
	memset(ff, 0xFF, sizeof ff);
	return flash_nrf5x_write(lba(b, 0), ff, BS);
}
static int fSync(const struct lfs_config *)
{
	flash_nrf5x_flush();
	return 0;
}
}
// FreeRTOS's, which the core's lfs_util.h uses
extern "C" void *pvPortMalloc(size_t n)
{
	return malloc(n);
}
extern "C" void vPortFree(void *p)
{
	free(p);
}
static struct lfs_config cfg;
static void cfgInit()
{
	cfg.read = fRead;
	cfg.prog = fProg;
	cfg.erase = fErase;
	cfg.sync = fSync;
	cfg.read_size = cfg.prog_size = cfg.block_size = BS;
	cfg.block_count = BC;
	cfg.lookahead = 128;
}
bool Adafruit_LittleFS::begin()
{
	if (!mounted)
		mounted = lfs_mount(&lfs, &cfg) == 0;
	return mounted;
}
bool Adafruit_LittleFS::format()
{
	return lfs_format(&lfs, &cfg) == 0;
}
InternalFileSystem InternalFS;
bool InternalFileSystem::begin()
{
	if (Adafruit_LittleFS::begin())
		return true;
	for (uint32_t i = 0; i < FS_BYTES; i += PAGE)
		flash_nrf5x_erase((uintptr_t)testFlash + i);
	format();
	return Adafruit_LittleFS::begin();
}

// ---- the journal's flash ----
const volatile uint32_t *sjHwPage(uint8_t p)
{
	return jFlash[p];
}
bool sjHwProgram(uint8_t p, uint16_t w, uint32_t v)
{
	step();
	if ((jFlash[p][w] & v) != v)
		return false;
	jFlash[p][w] = v;
	return true;
}
void sjHwEraseStep(uint8_t p, bool)
{
	step();
	memset(jFlash[p], 0xFF, PAGE);
}
bool sjHwUsable()
{
	return true;
}
bool sjHwBaseWrite(const char *path, const uint8_t *d, size_t n)
{
	return storageWriteFileBase(path, "/sj.tmp", d, n);
}

// ---- the board ----
struct Flash {
	uint32_t fs[FS_BYTES / 4], j[SJ_PAGES][1024];
};
static Flash snap()
{
	Flash f;
	memcpy(f.fs, testFlash, sizeof f.fs);
	memcpy(f.j, jFlash, sizeof f.j);
	return f;
}
static void restore(const Flash &f)
{
	memcpy(testFlash, f.fs, sizeof f.fs);
	memcpy(jFlash, f.j, sizeof f.j);
}

// every file the firmware keeps, at the most it can hold
static const struct {
	const char *path, *tmp;
	size_t len;
} FILES[] = {
	{ "/cfg.bin", "/cfg.tmp", SJ_CAP_CFG },
	{ "/btnmap.bin", "/btnmap.tmp", SJ_CAP_BTNMAP },
	{ "/profset.bin", "/profset.tmp", SJ_CAP_PROFSET },
	{ "/binds.bin", "/binds.bin.tmp", SJ_CAP_BINDS },
	{ "/binds1.bin", "/binds1.bin.tmp", SJ_CAP_BINDS },
	{ "/binds2.bin", "/binds2.bin.tmp", SJ_CAP_BINDS },
	{ "/imptone.bin", "/imptone.tmp", SJ_CAP_IMPTONE },
	{ "/host.bin", "/host.bin.tmp", SJ_CAP_HOST },
	{ "/lizard_map.bin", "/lizard.tmp", SJ_CAP_LIZARD },
	{ "/lizard_map2.bin", "/lizard.tmp", SJ_CAP_LIZARD },
	{ "/lizard_map3.bin", "/lizard.tmp", SJ_CAP_LIZARD },
	{ "/swprocfg.bin", "/swprocfg.tmp", SJ_CAP_SWPRO },
	{ "/swimucal0.bin", "/swcal.tmp", SJ_CAP_SWCAL },
	{ "/swimucal1.bin", "/swcal.tmp", SJ_CAP_SWCAL },
	{ "/swimucal2.bin", "/swcal.tmp", SJ_CAP_SWCAL },
	{ "/swimucal3.bin", "/swcal.tmp", SJ_CAP_SWCAL },
	{ "/elite2.bin", "/elite2.tmp", SJ_CAP_ELITE2 },
	{ "/p5cap.bin", "/p5cap.tmp", SJ_CAP_P5CAP },
	{ "/jc2_bonds.bin", "/jc2.tmp", SJ_CAP_NS2BOND },
	{ "/ns2p_bond.bin", "/ns2p.tmp", SJ_CAP_NS2BOND },
	{ "/ns2g_bond.bin", "/ns2g.tmp", SJ_CAP_NS2BOND },
	{ "/rsttag", "/rsttag.tmp", 8 },
};
#define BONDS "/bonds.bin"

static Bytes pattern(size_t n, int seed)
{
	Bytes v(n);
	for (size_t i = 0; i < n; i++)
		v[i] = (uint8_t)((i * 7 + seed * 13) % 251); // never 0xFF
	return v;
}
static void setBonds(int seed)
{
	for (int s = 0; s < NSLOT; s++) {
		g_slot[s].used = s != 2;
		for (int i = 0; i < 24; i++)
			g_slot[s].rec[i] = (uint8_t)(seed * 40 + s * 24 + i);
	}
}
static Bytes bondsNow()
{
	Bytes v;
	for (int s = 0; s < NSLOT; s++) {
		v.push_back(g_slot[s].used);
		v.insert(v.end(), g_slot[s].rec, g_slot[s].rec + 24);
	}
	return v;
}
static Bytes rd(const char *path, bool *found = nullptr)
{
	uint8_t b[2048];
	const int n = storageReadFile(path, b, sizeof b);
	if (found)
		*found = n >= 0;
	return n < 0 ? Bytes() : Bytes(b, b + n);
}
static bool wr(const char *path, const char *tmp, const Bytes &v)
{
	return storageWriteFile(path, tmp, v.data(), v.size());
}

static uint32_t nowMs = 1;
static long nBoots, nErased;
extern volatile bool s_writing; // storage.cpp
static void boot()
{
	s_writing = false; // RAM
	cacheAt = 0;
	memset(&InternalFS, 0, sizeof InternalFS);
	memset(g_slot, 0, sizeof g_slot);
	g_dirty = false;
	storageBegin();
	sjBegin();
	loadBonds();
}
// the loop with no controller linked, or one linked
static void loop(bool linked, int n = 1)
{
	if (g_dirty) {
		g_dirty = false;
		saveBonds();
	}
	while (n--)
		sjTask(nowMs += 100, linked);
}
static void blank()
{
	memset(testFlash, 0xFF, sizeof testFlash);
	memset(jFlash, 0xFF, sizeof jFlash);
}
static Files fill()
{
	Files want;
	int seed = 1;
	blank();
	boot();
	loop(false);
	setBonds(1);
	saveBonds();
	for (auto &f : FILES) {
		// a calibration the Switch never wrote is all 0xFF, as erased flash is
		want[f.path] = !strcmp(f.path, "/swimucal3.bin") ?
				       Bytes(f.len, 0xFF) :
				       pattern(f.len, seed++);
		assert(wr(f.path, f.tmp, want[f.path]));
	}
	// a save that failed before its rename leaves the file empty
	File e(InternalFS);
	assert(e.open("/empty.bin", FILE_O_WRITE));
	e.close();
	want["/empty.bin"] = Bytes();
	return want;
}
static void allSavesWork()
{
	int seed = 90;
	for (auto &f : FILES) {
		const Bytes v = pattern(f.len, seed++);
		bool w = wr(f.path, f.tmp, v); Bytes g = rd(f.path);
		if (!w || g != v) { fprintf(stderr, "%s w=%d len=%zu got=%zu state=%d boots=%ld\n", f.path, w, v.size(), g.size(), g_storageState, nBoots);
			struct lfs_info in; lfs_dir_t d; lfs_dir_open(&InternalFS.lfs, &d, "/"); while (lfs_dir_read(&InternalFS.lfs, &d, &in) > 0) fprintf(stderr, " %s %u\n", in.name, in.size); }
		assert(w && g == v);
	}
	assert(g_storageState == 1);
}

// ---- which blocks a file and its directory entry live in, read without the library ----
static uint32_t w32(const uint8_t *im, uint32_t at)
{
	uint32_t v;
	memcpy(&v, im + at, 4);
	return v;
}
struct Where {
	std::vector<uint32_t> dirs; // directory blocks up to and including the entry's
	std::vector<uint32_t> blocks; // last to first
};
static std::map<std::string, Where> locate(const uint8_t *im)
{
	std::map<std::string, Where> m;
	std::vector<uint32_t> dirs;
	uint32_t pair[2] = { 0, 1 };
	while (pair[0] != 0xFFFFFFFFu) {
		// sound images only: the newer revision is the current half unless it was never written
		uint32_t b = pair[0];
		for (int i = 0; i < 2; i++) {
			const uint32_t at = pair[i] * BS;
			const uint32_t size = w32(im, at + 4) & 0x7FFFFFFFu;
			uint32_t crc = 0xFFFFFFFFu;
			if (size < 20 || size > BS)
				continue;
			lfs_crc(&crc, im + at, size);
			const uint32_t ob = b * BS,
				       os = w32(im, ob + 4) & 0x7FFFFFFFu;
			uint32_t oc = 0xFFFFFFFFu;
			if (os >= 20 && os <= BS)
				lfs_crc(&oc, im + ob, os);
			if (!crc && (oc || (int32_t)(w32(im, at) -
						     w32(im, ob)) >= 0))
				b = pair[i];
		}
		dirs.push_back(b);
		const uint8_t *p = im + b * BS;
		const uint32_t end = (w32(p, 4) & 0x7FFFFFFFu) - 4;
		for (uint32_t o = 16; o < end;
		     o += 4 + p[o + 1] + p[o + 2] + p[o + 3]) {
			if ((p[o] & 0x7F) != 0x11)
				continue;
			Where w;
			w.dirs = dirs;
			const uint32_t size = w32(p, o + 8);
			uint32_t cur = w32(p, o + 4), i = 0;
			// blocks hold 128 bytes less their pointers
			for (uint32_t left = size; left; i++) {
				const uint32_t room =
					i ? BS - 4 * (__builtin_ctz(i) + 1) :
					    BS;
				left -= std::min(left, room);
			}
			while (i--) {
				w.blocks.push_back(cur);
				cur = w32(im, cur * BS);
			}
			m["/" + std::string((const char *)p + o + 4 + p[o + 1] +
						    p[o + 2],
					    p[o + 3])] = w;
		}
		pair[0] = w32(p, 8);
		pair[1] = w32(p, 12);
	}
	return m;
}



// The damaged flash is on the board: boot, and hold the result against the image it came from.
static void bootAndJudge(const uint8_t *before, const Files &want,
			 const Bytes &bonds)
{
	const std::map<std::string, Where> at = locate(before);
	Bytes damaged((uint8_t *)testFlash, (uint8_t *)testFlash + FS_BYTES);
	const long e0 = pageErases;
	boot();
	nBoots++;
	assert(g_storageState != 0);
	nErased += g_storageState == 4;
	assert(pageErases - e0 <= 20);
	// pairings: always all of them
	assert(bondsNow() == bonds);
	for (auto &w : want) {
		const Where &l = at.at(w.first);
		bool dirsWhole = true, dataWhole = true, chainWhole = true;
		for (uint32_t b : l.dirs)
			dirsWhole &= !memcmp(before + b * BS,
					     &damaged[b * BS], BS);
		for (size_t i = 0; i < l.blocks.size(); i++) {
			const uint32_t b = l.blocks[i] * BS;
			const size_t idx = l.blocks.size() - 1 - i;
			dataWhole &= !memcmp(before + b, &damaged[b], BS);
			if (idx)
				chainWhole &= !memcmp(
					before + b, &damaged[b],
					4 * (__builtin_ctz((unsigned)idx) + 1));
		}
		bool found;
		const Bytes got = rd(w.first.c_str(), &found);
		if (dirsWhole && dataWhole)
			assert(found && got == w.second);
		else if (dirsWhole && chainWhole)
			assert(found && got.size() == w.second.size());
		else if (dirsWhole)
			assert(!found);
	}
	loop(false, 40);
	assert(bondsNow() == bonds && rd(BONDS) == bonds);
	// repaired once: nothing left to do on the next boot
	const long e1 = pageErases;
	boot();
	assert(pageErases == e1 && g_storageState == 1);
	assert(bondsNow() == bonds);
	loop(false);
	allSavesWork();
}

static void damageSweep(const Files &want, const Bytes &bonds)
{
	const Flash good = snap();
	const Bytes before((const uint8_t *)good.fs,
			   (const uint8_t *)good.fs + FS_BYTES);
	// every block on its own: each block of each file, both halves of every directory pair, the superblocks
	for (uint32_t b = 0; b < BC; b++) {
		restore(good);
		memset((uint8_t *)testFlash + b * BS, 0xFF, BS);
		bootAndJudge(before.data(), want, bonds);
	}
	// every flash page, erased from any point to its end
	for (uint32_t p = 0; p < FS_BYTES; p += PAGE)
		for (uint32_t cut = 0; cut < PAGE; cut += 52) {
			restore(good);
			memset((uint8_t *)testFlash + p + cut, 0xFF,
			       PAGE - cut);
			bootAndJudge(before.data(), want, bonds);
		}
	restore(good);
}

// Power lost at every step of one save, then (now and then) at every step of the boot that repairs it.
static void saveSweep(const Files &want, const char *path, const char *tmp,
		      bool linkedFirst)
{
	const Flash good = snap();
	const Bytes bonds = bondsNow();
	setBonds(3);
	const Bytes bondsNew = bondsNow();
	const bool isBonds = !strcmp(path, BONDS);
	const Bytes next = isBonds ? bondsNew :
				     pattern(want.at(path).size(), 77);
	for (long k = 0;; k++) {
		restore(good);
		boot();
		loop(linkedFirst);
		if (linkedFirst) // the journal holds a newer copy before the save under test
			assert(isBonds ? (saveBonds(), true) :
					 wr(path, tmp, want.at(path)));
		loop(false);
		bool lost = false;
		budget = k;
		try {
			if (isBonds) {
				setBonds(3);
				saveBonds();
			} else {
				assert(wr(path, tmp, next));
			}
		} catch (PowerLoss &) {
			lost = true;
		}
		budget = -1;
		const Flash cut = snap();
		for (long k2 = k % 61 ? -1 : 0;; k2++) {
			restore(cut);
			bool again = false;
			if (k2 >= 0) {
				budget = k2;
				try {
					boot();
					loop(false, 40);
				} catch (PowerLoss &) {
					again = true;
				}
				budget = -1;
			}
			boot();
			nBoots++;
			assert(g_storageState != 0);
			const Bytes b = bondsNow();
			assert(b == bonds || (isBonds && b == bondsNew));
			for (auto &w : want) {
				bool found;
				const Bytes got = rd(w.first.c_str(), &found);
				if (!found || got == w.second || got.empty() ||
				    (w.first == path && got == next))
					continue;
				// data blanked where nothing on the image can tell
				assert(got.size() == w.second.size());
				for (size_t i = 0; !garbageErase && i < got.size();
				     i++)
					assert(got[i] == 0xFF ||
					       got[i] == w.second[i] ||
					       (w.first == path &&
						got[i] == next[i]));
			}
			loop(false, 40);
			assert(rd(BONDS) == b);
			boot();
			assert(bondsNow() == b);
			if (k2 < 0 || !again) {
				loop(false);
				allSavesWork();
				break;
			}
		}
		if (!lost)
			break;
	}
	restore(good);
	boot();
}

// Every state a finished page write can leave behind is sound: the check must find nothing in it.
static long nFlushes;
static void flushIsSound()
{
	nFlushes++;
	LfsRepair rep;
	assert(lfsCheckImage((const uint8_t *)testFlash, BS, BC, &rep) ==
	       LFS_CHECK_OK);
}

static void healthySweep()
{
	fill();
	onFlush = flushIsSound;
	std::map<std::string, Bytes> want;
	for (int i = 0; i < 4000; i++) {
		auto &f = FILES[rand() % (sizeof FILES / sizeof FILES[0])];
		const int what = rand() % 12;
		if (what == 0) {
			InternalFS.remove(f.path);
			want.erase(f.path);
		} else if (what == 1) {
			// appended to, as the library's other users do
			File a(InternalFS);
			const Bytes v = pattern(1 + rand() % 300, i);
			assert(a.open(f.path, FILE_O_WRITE));
			assert(a.write(v.data(), v.size()) == v.size());
			a.close();
			want.erase(f.path);
			InternalFS.remove(f.path);
		} else {
			const Bytes v = pattern(rand() % 8 ? f.len :
							     rand() % f.len,
						i);
			assert(wr(f.path, f.tmp, v));
			want[f.path] = v;
		}
		if (i % 40 == 0) {
			const long e = pageErases;
			boot();
			assert(pageErases == e);
			loop(false);
			for (auto &w : want)
				assert(rd(w.first.c_str()) == w.second);
		}
	}
	onFlush = nullptr;
}

static void misc()
{
	// a directory tree another sketch made (Bluefruit keeps its bonds in one) is sound and stays
	Files want = fill();
	Bytes bonds = bondsNow();
	assert(lfs_mkdir(&InternalFS.lfs, "/adafruit") == 0 &&
	       lfs_mkdir(&InternalFS.lfs, "/adafruit/bond_prph") == 0);
	File f(InternalFS);
	const Bytes v = pattern(500, 5);
	assert(f.open("/adafruit/bond_prph/x", FILE_O_WRITE));
	f.write(v.data(), v.size());
	f.close();
	long e = pageErases;
	boot();
	assert(pageErases == e && rd("/adafruit/bond_prph/x") == v);
	for (auto &w : want)
		assert(rd(w.first.c_str()) == w.second);

	// flash that takes no write: storage goes unavailable, at once and on every boot, and the pairings still load
	fill();
	const std::map<std::string, Where> at = locate((uint8_t *)testFlash);
	memset((uint8_t *)testFlash + at.at("/binds.bin").blocks[0] * BS, 0xFF,
	       BS);
	stuckFlash = true;
	for (int i = 0; i < 3; i++) {
		boot();
		assert(g_storageState == 0 && bondsNow() == bonds);
		assert(!wr("/cfg.bin", "/cfg.tmp", v));
		loop(false, 40);
	}
	stuckFlash = false;
	boot();
	assert(g_storageState == 1 && bondsNow() == bonds);

	// a pairing file from firmware without the journal is the current one, not the kept copy
	fill();
	setBonds(5);
	const Bytes other = bondsNow();
	assert(storageWriteFileBase(BONDS, "/b.tmp", other.data(),
				    other.size()));
	boot();
	assert(bondsNow() == other && !g_dirty);
	// and all pairings deleted stays deleted
	memset(g_slot, 0, sizeof g_slot);
	saveBonds();
	boot();
	assert(bondsNow() == Bytes(100, 0));
	// factory erase leaves no copy behind
	fill();
	sjErase();
	InternalFS.format();
	boot();
	assert(bondsNow() == Bytes(100, 0));

	// an update leaves the copy, so the first boot after it is covered too
	fill();
	loop(true);
	setBonds(6);
	saveBonds();
	const Bytes six = bondsNow();
	assert(sjPrepareUpdate());
	memset(testFlash, 0xFF, PAGE);
	boot();
	assert(bondsNow() == six);

	// noise anywhere: no assert, no endless loop, and saving works afterwards
	fill();
	const Flash good = snap();
	for (int i = 0; i < 3000; i++) {
		restore(good);
		uint8_t *p = (uint8_t *)testFlash;
		if (i % 2) {
			for (int n = 1 + rand() % 40; n--;)
				p[rand() % FS_BYTES] ^= (uint8_t)(1 + rand() % 255);
		} else {
			uint8_t *q = p + PAGE * (rand() % 7);
			for (uint32_t k = 0; k < PAGE; k++)
				q[k] |= (uint8_t)(rand() & rand());
		}
		int boots = 0;
		do
			boot();
		while (g_storageState == 0 && ++boots < 8);
		assert(g_storageState != 0);
		loop(false, 40);
		allSavesWork();
	}
}

// run.py runs the parts side by side
#define SAVES 6
static const struct {
	const char *path, *tmp;
	bool linkedFirst;
} SAVE[SAVES] = {
	{ "/cfg.bin", "/cfg.tmp", false },
	{ "/cfg.bin", "/cfg.tmp", true },
	{ "/profset.bin", "/profset.tmp", false },
	{ "/ns2g_bond.bin", "/ns2g.tmp", false },
	{ BONDS, "/bonds.tmp", false },
	{ BONDS, "/bonds.tmp", true },
};

int main(int argc, char **argv)
{
	assert(argc == 2);
	const int part = atoi(argv[1]);
	srand(7);
	cfgInit();
	if (part == 0) {
		healthySweep();
		printf("%ld sound states accepted", nFlushes);
	} else if (part == 1) {
		const Files want = fill();
		damageSweep(want, bondsNow());
		printf("%ld kinds of damage, %ld with the directory gone",
		       nBoots, nErased);
	} else if (part == 2) {
		misc();
		printf("random damage");
	} else {
		const int i = part - 3;
		assert(i < 2 * SAVES);
		garbageErase = i >= SAVES;
		const Files want = fill();
		boot();
		saveSweep(want, SAVE[i % SAVES].path, SAVE[i % SAVES].tmp,
			  SAVE[i % SAVES].linkedFirst);
		printf("save %d cut: %ld boots", i, nBoots);
	}
	return 0;
}
