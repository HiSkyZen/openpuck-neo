#include "settings_journal.h"
#include <string.h>

// See settings_journal.h for the why and the layout.
#define SJ_PAGE_WORDS (SJ_PAGE_BYTES / 4u)
#define SJ_BANKS (SJ_PAGES / SJ_BANK_PAGES)
// words per bank: header and record offsets are bank words, and a record may run on into the bank's next page
#define SJ_WORDS (SJ_BANK_PAGES * SJ_PAGE_WORDS)
#define SJ_HDR_WORDS 2u
#define SJ_MAGIC 0x334A5253u // "SRJ3": two banks of four pages
// "SRJ2": the first banked layout, two banks of two pages (pages 0-1 and 2-3), the first six files
#define SJ_MAGIC_V2 0x324A5253u
#define SJ_V2_BANK_PAGES 2u
// "SJRN": the first journal build's layout, one 4 KB page per log (pages 0 and 1), same record format
#define SJ_MAGIC_V1 0x4E524A53u
#define SJ_TAG 0x5Au
enum : uint8_t { SJ_REC_FULL = 1, SJ_REC_PATCH = 2, SJ_REC_BASE = 3 };
#define SJ_NONE 0xFFu
// a span patch larger than this share of the file is written as a FULL record instead
#define SJ_PATCH_MAX_PCT 50u
// the idle write-back waits this long after the last journal write, so a burst of edits is one write-back
#define SJ_IDLE_SETTLE_MS 3000u
// loop-paced background erase: one partial erase (2 ms of CPU stop) at most this often
#define SJ_ERASE_STEP_MS 8u
// a bank still not blank after this many partial erases (85 ms page erase = ~43 steps a page) is given up on
#define SJ_ERASE_STEP_MAX 400u

struct SjFile {
	const char *path;
	uint16_t cap;
};
// Each file's whole content is kept in RAM, so a save can be diffed against it. A record names its file by the
// index here: files are only ever appended (the first six are the v2 layout's, which its migration relies on).
static constexpr SjFile kFiles[] = {
	{ "/cfg.bin", SJ_CAP_CFG },
	{ "/profset.bin", SJ_CAP_PROFSET },
	{ "/btnmap.bin", SJ_CAP_BTNMAP },
	{ "/binds.bin", SJ_CAP_BINDS },
	{ "/binds1.bin", SJ_CAP_BINDS },
	{ "/binds2.bin", SJ_CAP_BINDS },
	{ "/bonds.bin", SJ_CAP_BONDS },
	{ "/host.bin", SJ_CAP_HOST },
	{ "/lizard_map.bin", SJ_CAP_LIZARD },
	{ "/lizard_map2.bin", SJ_CAP_LIZARD },
	{ "/lizard_map3.bin", SJ_CAP_LIZARD },
	{ "/swprocfg.bin", SJ_CAP_SWPRO },
	{ "/swimucal0.bin", SJ_CAP_SWCAL },
	{ "/swimucal1.bin", SJ_CAP_SWCAL },
	{ "/swimucal2.bin", SJ_CAP_SWCAL },
	{ "/swimucal3.bin", SJ_CAP_SWCAL },
	{ "/elite2.bin", SJ_CAP_ELITE2 },
	{ "/p5cap.bin", SJ_CAP_P5CAP },
	{ "/imptone.bin", SJ_CAP_IMPTONE },
	{ "/jc2_bonds.bin", SJ_CAP_NS2BOND },
	{ "/ns2p_bond.bin", SJ_CAP_NS2BOND },
	{ "/ns2g_bond.bin", SJ_CAP_NS2BOND },
};
#define SJ_FILES ((uint8_t)(sizeof kFiles / sizeof kFiles[0]))
#define SJ_V2_FILES 6u
// the files whose last content outlives its BASE record as a backup: every pairing (bonds.bin, the consoles')
#define SJ_FILE_BONDS 6u
#define SJ_FILE_NS2_FIRST 19u
#define SJ_FILE_NS2_LAST 21u
static constexpr bool sjKept(uint8_t f)
{
	return f == SJ_FILE_BONDS ||
	       (f >= SJ_FILE_NS2_FIRST && f <= SJ_FILE_NS2_LAST);
}
static_assert(SJ_FILES == SJ_FILE_NS2_LAST + 1u,
	      "a new journal file: check the kept range");
#define SJ_REC_WORDS(len) (3u + ((len) + 3u) / 4u)
static constexpr uint32_t sjSnapshotWords(uint8_t i)
{
	return i >= SJ_FILES ?
		       0u :
		       SJ_REC_WORDS(kFiles[i].cap) + sjSnapshotWords(i + 1);
}
static constexpr uint32_t sjImageBytes(uint8_t i)
{
	return i >= SJ_FILES ?
		       0u :
		       ((kFiles[i].cap + 3u) & ~3u) + sjImageBytes(i + 1);
}
// a compaction writes every file as a FULL record; it must fit a bank with room left for the patches after it
static_assert(SJ_HDR_WORDS + sjSnapshotWords(0) <= SJ_WORDS - 512u,
	      "settings journal snapshot does not fit a bank");
static uint32_t s_imgPool[sjImageBytes(0) / 4u];
static uint8_t *kImg[SJ_FILES];
// the bank geometry sjRd / sjProg use: SJ_BANK_PAGES, or the v2 layout's while it is migrated
static uint8_t s_bankPages = SJ_BANK_PAGES;

static bool s_usable;
static uint8_t s_active = SJ_NONE;
static uint32_t s_gen;
static uint16_t s_wp; // next free word in the active bank
static bool s_have[SJ_FILES];
static uint16_t s_len[SJ_FILES];
// the image of a sjKept file is its content as of its last BASE record
static bool s_backup[SJ_FILES];
static bool s_unsynced; // the journal holds content LittleFS does not
static bool s_eraseDue[SJ_BANKS];
static uint16_t s_eraseSteps[SJ_BANKS];
static bool s_linkUp;
static uint32_t s_lastWriteMs, s_lastStepMs;
static uint16_t s_appends, s_compactions;

void sjErase();
static void sjFail(uint8_t skip);

static int sjFind(const char *path)
{
	for (uint8_t i = 0; i < SJ_FILES; i++)
		if (strcmp(path, kFiles[i].path) == 0)
			return i;
	return -1;
}

static uint32_t sjCrc(uint32_t crc, const uint8_t *p, size_t n)
{
	crc = ~crc;
	while (n--) {
		crc ^= *p++;
		for (int k = 0; k < 8; k++)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

// the crc word must never read as erased, or a committed record would look torn
static uint32_t sjCrcFinal(uint32_t c)
{
	return c == 0xFFFFFFFFu ? 0xFFFFFFFEu : c;
}

static uint32_t sjCrcWord(uint32_t w0, uint32_t w1, const uint8_t *data,
			  uint16_t len)
{
	uint8_t h[8];
	memcpy(h, &w0, 4);
	memcpy(h + 4, &w1, 4);
	return sjCrcFinal(sjCrc(sjCrc(0, h, 8), data, len));
}

static uint8_t sjPageOf(uint8_t bank, uint16_t w)
{
	return (uint8_t)(bank * s_bankPages + w / SJ_PAGE_WORDS);
}

static uint32_t sjRd(uint8_t bank, uint16_t w)
{
	return sjHwPage(sjPageOf(bank, w))[w % SJ_PAGE_WORDS];
}

static bool sjProg(uint8_t bank, uint16_t w, uint32_t v)
{
	return sjHwProgram(sjPageOf(bank, w), (uint16_t)(w % SJ_PAGE_WORDS), v);
}

static void sjCopyOut(uint8_t bank, uint16_t word, uint8_t *dst, uint16_t len)
{
	for (uint16_t i = 0; i < len; i += 4) {
		const uint32_t w = sjRd(bank, (uint16_t)(word + i / 4));
		const uint16_t n = (uint16_t)(len - i < 4 ? len - i : 4);
		memcpy(dst + i, &w, n);
	}
}

// the crc of a record still in flash, so a scan needs no buffer as big as the largest file
static uint32_t sjCrcFlash(uint8_t bank, uint16_t at, uint16_t len)
{
	uint8_t b[8];
	const uint32_t w0 = sjRd(bank, at), w1 = sjRd(bank, (uint16_t)(at + 1));
	memcpy(b, &w0, 4);
	memcpy(b + 4, &w1, 4);
	uint32_t c = sjCrc(0, b, 8);
	for (uint16_t i = 0; i < len; i += 4) {
		const uint32_t w = sjRd(bank, (uint16_t)(at + 2u + i / 4));
		memcpy(b, &w, 4);
		c = sjCrc(c, b, (size_t)(len - i < 4 ? len - i : 4));
	}
	return sjCrcFinal(c);
}

static bool sjPageBlank(uint8_t page)
{
	const volatile uint32_t *p = sjHwPage(page);
	for (uint16_t i = 0; i < SJ_PAGE_WORDS; i++)
		if (p[i] != 0xFFFFFFFFu)
			return false;
	return true;
}

static bool sjBlank(uint8_t bank)
{
	for (uint8_t i = 0; i < SJ_BANK_PAGES; i++)
		if (!sjPageBlank((uint8_t)(bank * SJ_BANK_PAGES + i)))
			return false;
	return true;
}

static bool sjHeaderValid(uint8_t bank, uint32_t *gen)
{
	if (sjRd(bank, 0) != SJ_MAGIC || sjRd(bank, 1) == 0xFFFFFFFFu)
		return false;
	*gen = sjRd(bank, 1);
	return true;
}

// Replay the records in bank words [from, end) into the images; s_wp ends after the last good record. Anything
// unexpected (a torn record, a bad tag) ends the log there and marks the bank full, so the next write compacts.
static void sjScan(uint8_t bank, uint16_t from, uint16_t end)
{
	uint16_t i = from;
	while (i < end) {
		const uint32_t w0 = sjRd(bank, i);
		if (w0 == 0xFFFFFFFFu)
			break;
		const uint8_t type = (uint8_t)(w0 >> 16),
			      file = (uint8_t)(w0 >> 8);
		if ((w0 >> 24) != SJ_TAG || type < SJ_REC_FULL ||
		    type > SJ_REC_BASE || file >= SJ_FILES || i + 3u > end) {
			i = SJ_WORDS;
			break;
		}
		const uint32_t w1 = sjRd(bank, (uint16_t)(i + 1));
		const uint16_t off = (uint16_t)(w1 >> 16), len = (uint16_t)w1;
		const uint16_t n = (uint16_t)((len + 3u) / 4u);
		if ((uint32_t)i + 3u + n > end ||
		    sjRd(bank, (uint16_t)(i + 2u + n)) !=
			    sjCrcFlash(bank, i, len)) {
			// torn: its words are not erased any more, never append after it
			i = SJ_WORDS;
			break;
		}
		const uint16_t cap = kFiles[file].cap;
		if (type == SJ_REC_FULL && len <= cap) {
			sjCopyOut(bank, (uint16_t)(i + 2u), kImg[file], len);
			s_len[file] = len;
			s_have[file] = true;
		} else if (type == SJ_REC_PATCH && s_have[file] &&
			   (uint32_t)off + len <= cap) {
			sjCopyOut(bank, (uint16_t)(i + 2u), kImg[file] + off,
				  len);
			if (off + len > s_len[file])
				s_len[file] = (uint16_t)(off + len);
		} else if (type == SJ_REC_BASE) {
			if (sjKept(file) && s_have[file])
				s_backup[file] = true;
			s_have[file] = false;
		}
		i = (uint16_t)(i + 3u + n);
	}
	s_wp = i;
}

static bool sjProgramBytes(uint8_t bank, uint16_t word, const uint8_t *data,
			   uint16_t len)
{
	for (uint16_t i = 0; i < len; i += 4) {
		uint32_t w = 0xFFFFFFFFu;
		memcpy(&w, data + i, (size_t)(len - i < 4 ? len - i : 4));
		if (!sjProg(bank, (uint16_t)(word + i / 4), w))
			return false;
	}
	return true;
}

// Append one record at *wp. On a failed program the bank is treated as full (the words are no longer erased).
static bool sjAppend(uint8_t bank, uint16_t *wp, uint8_t type, uint8_t file,
		     uint16_t off, const uint8_t *data, uint16_t len)
{
	const uint16_t need = (uint16_t)SJ_REC_WORDS(len);
	if ((uint32_t)*wp + need > SJ_WORDS)
		return false;
	const uint32_t w0 = ((uint32_t)SJ_TAG << 24) | ((uint32_t)type << 16) |
			    ((uint32_t)file << 8);
	const uint32_t w1 = ((uint32_t)off << 16) | len;
	const uint16_t at = *wp;
	*wp = SJ_WORDS; // until the commit word is in
	if (!sjProg(bank, at, w0) || !sjProg(bank, (uint16_t)(at + 1u), w1) ||
	    !sjProgramBytes(bank, (uint16_t)(at + 2u), data, len) ||
	    !sjProg(bank, (uint16_t)(at + 2u + (len + 3u) / 4u),
		    sjCrcWord(w0, w1, data, len)))
		return false;
	*wp = (uint16_t)(at + need);
	s_appends++;
	return true;
}

static void sjEraseNow(uint8_t bank)
{
	for (uint8_t i = 0; i < SJ_BANK_PAGES; i++) {
		const uint8_t pg = (uint8_t)(bank * SJ_BANK_PAGES + i);
		if (!sjPageBlank(pg))
			sjHwEraseStep(pg, false);
	}
	s_eraseDue[bank] = !sjBlank(bank);
	s_eraseSteps[bank] = 0;
}

// One 2 ms partial erase on the bank's first page that is not blank yet. The header page goes first, so a bank
// whose erase was cut short never shows its old header over half-erased records.
static void sjEraseStep(uint8_t bank)
{
	for (uint8_t i = 0; i < SJ_BANK_PAGES; i++) {
		const uint8_t pg = (uint8_t)(bank * SJ_BANK_PAGES + i);
		if (!sjPageBlank(pg)) {
			sjHwEraseStep(pg, true);
			return;
		}
	}
}

// Make `bank` the active one: its records (already written) are followed by the header, generation word first
// and the magic last, so a bank only counts once everything before it is in. Then the old bank is invalidated
// (magic -> 0, a 1 -> 0 write) and queued for the background erase.
static bool sjActivate(uint8_t bank, uint16_t wp)
{
	const uint32_t gen = s_gen + 1u;
	if (!sjProg(bank, 1, gen) || !sjProg(bank, 0, SJ_MAGIC))
		return false;
	const uint8_t old = s_active;
	s_active = bank;
	s_gen = gen;
	s_wp = wp;
	if (old != SJ_NONE) {
		(void)sjProg(old, 0, 0);
		s_eraseDue[old] = true;
		s_eraseSteps[old] = 0;
	}
	return true;
}

// The backup as records: the content, then "LittleFS holds this file", so firmware that knows no backup reads the
// file from LittleFS and drops the copy.
static bool sjAppendBackup(uint8_t bank, uint16_t *wp, uint8_t f)
{
	return sjAppend(bank, wp, SJ_REC_FULL, f, 0, kImg[f], s_len[f]) &&
	       sjAppend(bank, wp, SJ_REC_BASE, f, 0, nullptr, 0);
}

static uint8_t sjSpare()
{
	return s_active == SJ_NONE ? 0 : (uint8_t)(s_active ^ 1u);
}

// Write the current images as FULL records into the spare bank and switch to it. The spare is normally already
// erased by the background task; if not, it is erased here (the one blocking erase, only when edits outran it).
static bool sjCompact()
{
	const uint8_t bank = sjSpare();
	if (!sjBlank(bank))
		sjEraseNow(bank);
	if (!sjBlank(bank))
		return false;
	uint16_t wp = SJ_HDR_WORDS;
	for (uint8_t f = 0; f < SJ_FILES; f++)
		if (s_have[f] &&
		    !sjAppend(bank, &wp, SJ_REC_FULL, f, 0, kImg[f], s_len[f]))
			return false;
	for (uint8_t f = 0; f < SJ_FILES; f++)
		if (s_backup[f] && !s_have[f] && !sjAppendBackup(bank, &wp, f))
			return false;
	if (!sjActivate(bank, wp))
		return false;
	s_compactions++;
	return true;
}

static bool sjAppendOrCompact(uint8_t type, uint8_t file, uint16_t off,
			      const uint8_t *data, uint16_t len)
{
	if (s_active == SJ_NONE) {
		const uint8_t bank = sjSpare();
		if (!sjBlank(bank))
			sjEraseNow(bank);
		if (!sjBlank(bank) || !sjActivate(bank, SJ_HDR_WORDS))
			return false;
	}
	if (sjAppend(s_active, &s_wp, type, file, off, data, len))
		return true;
	// full: the images already hold the new content (the caller applied it), so the snapshot carries it
	return sjCompact();
}

// The journal stops holding this file: LittleFS is about to get it (or already has it).
static bool sjDrop(uint8_t f)
{
	if (!s_have[f])
		return true;
	s_have[f] = false;
	if (sjKept(f))
		s_backup[f] = true;
	return sjAppendOrCompact(SJ_REC_BASE, f, 0, nullptr, 0);
}

// A journal left by the first (one-page) layout: replay its newest page, write the files to LittleFS and wipe
// the window, so the banked layout starts empty. Power lost midway leaves the old page to redo it from.
static void sjMigrateV1()
{
	uint32_t g[2] = { 0, 0 };
	bool v[2];
	for (uint8_t p = 0; p < 2; p++) {
		const volatile uint32_t *w = sjHwPage(p);
		v[p] = w[0] == SJ_MAGIC_V1 && w[1] != 0xFFFFFFFFu;
		g[p] = w[1];
	}
	if (!v[0] && !v[1])
		return;
	const uint8_t p = v[0] && (!v[1] || (int32_t)(g[0] - g[1]) > 0) ? 0 : 1;
	sjScan(0, (uint16_t)(p * SJ_PAGE_WORDS + SJ_HDR_WORDS),
	       (uint16_t)((p + 1u) * SJ_PAGE_WORDS));
	for (uint8_t f = 0; f < SJ_FILES; f++)
		if (s_have[f] &&
		    !sjHwBaseWrite(kFiles[f].path, kImg[f], s_len[f])) {
			// keep serving the replayed files this boot, but leave the flash alone
			s_usable = false;
			return;
		}
	sjErase();
}

// A journal left by the first banked layout ("SRJ2", two banks of two pages): replay its newest bank, write the
// files to LittleFS and wipe the window, so this layout starts empty. Power lost midway redoes it next boot.
static bool sjMigrateV2()
{
	uint32_t g[2] = { 0, 0 };
	bool v[2];
	for (uint8_t b = 0; b < 2; b++) {
		const volatile uint32_t *w =
			sjHwPage((uint8_t)(b * SJ_V2_BANK_PAGES));
		v[b] = w[0] == SJ_MAGIC_V2 && w[1] != 0xFFFFFFFFu;
		g[b] = w[1];
	}
	if (!v[0] && !v[1])
		return false;
	const uint8_t b = v[0] && (!v[1] || (int32_t)(g[0] - g[1]) > 0) ? 0 : 1;
	s_bankPages = SJ_V2_BANK_PAGES;
	sjScan(b, SJ_HDR_WORDS, (uint16_t)(SJ_V2_BANK_PAGES * SJ_PAGE_WORDS));
	s_bankPages = SJ_BANK_PAGES;
	for (uint8_t f = 0; f < SJ_V2_FILES; f++)
		if (s_have[f] &&
		    !sjHwBaseWrite(kFiles[f].path, kImg[f], s_len[f])) {
			s_usable = false;
			return true;
		}
	sjErase();
	return true;
}

void sjBegin()
{
	if (!kImg[0]) {
		uint8_t *p = (uint8_t *)s_imgPool;
		for (uint8_t f = 0; f < SJ_FILES; f++) {
			kImg[f] = p;
			p += (kFiles[f].cap + 3u) & ~3u;
		}
	}
	s_bankPages = SJ_BANK_PAGES;
	s_usable = sjHwUsable();
	s_active = SJ_NONE;
	s_gen = 0;
	s_wp = 0;
	for (uint8_t f = 0; f < SJ_FILES; f++) {
		s_backup[f] = false;
		s_have[f] = false;
		s_len[f] = 0;
	}
	uint32_t g0 = 0, g1 = 0;
	const bool v0 = sjHeaderValid(0, &g0), v1 = sjHeaderValid(1, &g1);
	if (v0 && (!v1 || (int32_t)(g0 - g1) > 0)) {
		s_active = 0;
		s_gen = g0;
	} else if (v1) {
		s_active = 1;
		s_gen = g1;
	}
	if (s_active != SJ_NONE)
		sjScan(s_active, SJ_HDR_WORDS, SJ_WORDS);
	else if (s_usable && !sjMigrateV2())
		sjMigrateV1();
	for (uint8_t b = 0; b < SJ_BANKS; b++) {
		s_eraseDue[b] = b != s_active && !sjBlank(b);
		s_eraseSteps[b] = 0;
	}
	s_unsynced = false;
	for (uint8_t f = 0; f < SJ_FILES; f++)
		s_unsynced |= s_have[f];
}

int sjRead(const char *path, uint8_t *buf, size_t max)
{
	const int f = sjFind(path);
	if (f < 0 || !s_have[f])
		return -1;
	const size_t n = s_len[f] < max ? s_len[f] : max;
	memcpy(buf, kImg[f], n);
	return (int)n;
}

int sjReadBackup(const char *path, uint8_t *buf, size_t max)
{
	const int f = sjFind(path);
	if (f < 0 || s_have[f] || !s_backup[f])
		return -1;
	const size_t n = s_len[f] < max ? s_len[f] : max;
	memcpy(buf, kImg[f], n);
	return (int)n;
}

void sjKeepBackup(const char *path, const uint8_t *data, size_t len)
{
	const int fi = sjFind(path);
	if (fi < 0 || !sjKept((uint8_t)fi) || !s_usable || len > kFiles[fi].cap)
		return;
	const uint8_t f = (uint8_t)fi;
	// a copy the journal holds in force is newer than anything LittleFS has
	if (s_have[f] ||
	    (s_backup[f] && s_len[f] == len && memcmp(kImg[f], data, len) == 0))
		return;
	memcpy(kImg[f], data, len);
	s_len[f] = (uint16_t)len;
	s_have[f] = true;
	if (!sjAppendOrCompact(SJ_REC_FULL, f, 0, kImg[f], (uint16_t)len) ||
	    !sjDrop(f))
		sjFail(f);
}

bool sjTakesSaves()
{
	return s_usable && s_linkUp;
}

bool sjWrite(const char *path, const uint8_t *data, size_t len)
{
	const int fi = sjFind(path);
	if (fi < 0)
		return false;
	const uint8_t f = (uint8_t)fi;
	// No controller linked: a CPU stop costs nothing, so the file goes to LittleFS the old way and the journal
	// forgets its copy. Same when the journal cannot take it.
	if (!s_usable || !s_linkUp || len > kFiles[f].cap) {
		if (s_usable && !sjDrop(f))
			sjFail(f);
		return false;
	}
	uint8_t *img = kImg[f];
	s_lastWriteMs = 0; // stamped by sjTask's clock below
	if (s_have[f] && s_len[f] == len) {
		size_t a = 0, b = len;
		while (a < len && img[a] == data[a])
			a++;
		if (a == len)
			return true; // nothing changed: nothing to write
		while (b > a && img[b - 1] == data[b - 1])
			b--;
		// one span per save keeps a save atomic: power lost mid-record loses the whole edit, never half of it
		if ((b - a) * 100u <= len * SJ_PATCH_MAX_PCT) {
			memcpy(img + a, data + a, b - a);
			s_unsynced = true;
			if (sjAppendOrCompact(SJ_REC_PATCH, f, (uint16_t)a,
					      img + a, (uint16_t)(b - a)))
				return true;
			sjFail(f);
			return false;
		}
	}
	memcpy(img, data, len);
	s_len[f] = (uint16_t)len;
	s_have[f] = true;
	s_unsynced = true;
	if (sjAppendOrCompact(SJ_REC_FULL, f, 0, img, (uint16_t)len))
		return true;
	sjFail(f);
	return false;
}

// Write every journaled file back to LittleFS and start an empty journal bank. Blocking (~0.7 s per file);
// only called while no controller is linked or before a firmware update.
static bool sjWriteBack()
{
	for (uint8_t f = 0; f < SJ_FILES; f++)
		if (s_have[f] &&
		    !sjHwBaseWrite(kFiles[f].path, kImg[f], s_len[f]))
			return false;
	s_unsynced = false;
	if (s_active != SJ_NONE) {
		// an empty bank: LittleFS is the truth again. Until it is active the journal's copies stay in force
		// (they equal LittleFS now), so s_have only drops once it is.
		const uint8_t bank = sjSpare();
		if (!sjBlank(bank))
			sjEraseNow(bank);
		uint16_t wp = SJ_HDR_WORDS;
		if (!sjBlank(bank))
			return false;
		for (uint8_t f = 0; f < SJ_FILES; f++)
			if (sjKept(f) && (s_backup[f] || s_have[f]) &&
			    !sjAppendBackup(bank, &wp, f))
				return false;
		if (!sjActivate(bank, wp))
			return false;
	}
	for (uint8_t f = 0; f < SJ_FILES; f++) {
		s_backup[f] |= sjKept(f) && s_have[f];
		s_have[f] = false;
	}
	return true;
}

// The flash refused a write (should not happen): the journal may now hold a copy older than what LittleFS is
// about to get, which a later boot would replay over it. Move every other journaled file to LittleFS and wipe the
// journal, then stop using it this boot. `skip` is the file the caller writes to LittleFS itself.
static void sjFail(uint8_t skip)
{
	for (uint8_t f = 0; f < SJ_FILES; f++)
		if (f != skip && s_have[f])
			(void)sjHwBaseWrite(kFiles[f].path, kImg[f], s_len[f]);
	sjErase();
	s_usable = false;
}

void sjTask(uint32_t nowMs, bool linkUp)
{
	if (!s_usable)
		return;
	if (linkUp != s_linkUp || s_lastWriteMs == 0)
		s_lastWriteMs = nowMs | 1u;
	s_linkUp = linkUp;
	if (!linkUp) {
		// nothing to keep alive: finish the housekeeping now (write-back, then the spare erase in one go)
		if (s_unsynced &&
		    (uint32_t)(nowMs - s_lastWriteMs) >= SJ_IDLE_SETTLE_MS)
			(void)sjWriteBack();
		for (uint8_t b = 0; b < SJ_BANKS; b++)
			if (s_eraseDue[b] && b != s_active)
				sjEraseNow(b);
		return;
	}
	// linked: erase the spare in 2 ms steps between loop iterations
	if ((uint32_t)(nowMs - s_lastStepMs) < SJ_ERASE_STEP_MS)
		return;
	for (uint8_t b = 0; b < SJ_BANKS; b++) {
		if (!s_eraseDue[b] || b == s_active)
			continue;
		s_lastStepMs = nowMs;
		sjEraseStep(b);
		// past the step limit: give up; a compaction erases it whole if it ever needs it
		if (sjBlank(b) || ++s_eraseSteps[b] >= SJ_ERASE_STEP_MAX)
			s_eraseDue[b] = false;
		break;
	}
}

bool sjPrepareUpdate()
{
	if (!s_usable)
		return true;
	if (s_unsynced && !sjWriteBack())
		return false;
	for (uint8_t b = 0; b < SJ_BANKS; b++)
		if (b != s_active && !sjBlank(b))
			sjEraseNow(b);
	return true;
}

void sjErase()
{
	for (uint8_t p = 0; p < SJ_PAGES; p++)
		if (!sjPageBlank(p))
			sjHwEraseStep(p, false);
	s_active = SJ_NONE;
	for (uint8_t f = 0; f < SJ_FILES; f++)
		s_have[f] = s_backup[f] = false;
	s_unsynced = false;
	for (uint8_t b = 0; b < SJ_BANKS; b++)
		s_eraseDue[b] = false;
}

void sjStats(SjStats *out)
{
	out->used = s_active == SJ_NONE ? 0 : (uint16_t)(s_wp * 4u);
	out->generation = s_gen;
	out->appends = s_appends;
	out->compactions = s_compactions;
	out->usable = s_usable;
}

#ifndef SJ_HOST_TEST
// ---- hardware backend: raw NVMC on the fixed window, like the RF channel journal (rf_link.cpp) ----
#include <Arduino.h>
#include "rf_journal_layout.h"
#include "storage.h"
#include <nrf_soc.h>

static_assert((SJ_BASE & (SJ_PAGE_BYTES - 1u)) == 0, "journal page aligned");
static_assert(SJ_BASE >= RF_CHANNEL_JOURNAL_END,
	      "settings journal overlaps the RF journal / application");
// fw_update.cpp stages an image downward from its meta page at 0xEC000, at most FWUP_MAX_IMG (0x5C000) long:
// its lowest page is 0x90000, so the journal window sits between both and no update path ever erases or
// writes it (fw_update.cpp asserts the same from its side)
static_assert(SJ_BASE + SJ_PAGES * SJ_PAGE_BYTES <= 0x90000UL,
	      "settings journal overlaps the WebUSB update staging area");

const volatile uint32_t *sjHwPage(uint8_t page)
{
	return (const volatile uint32_t *)(SJ_BASE +
					   (uint32_t)page * SJ_PAGE_BYTES);
}

static void sjNvmcWait()
{
	while (!NRF_NVMC->READY) {
	}
}

bool sjHwProgram(uint8_t page, uint16_t word, uint32_t value)
{
	// never outside the journal window, whatever a caller computes
	if (page >= SJ_PAGES || word >= SJ_PAGE_WORDS)
		return false;
	volatile uint32_t *a = (volatile uint32_t *)(sjHwPage(page) + word);
	if ((*a & value) != value)
		return false; // would need a 0 -> 1
	const uint32_t pm = __get_PRIMASK();
	__disable_irq();
	NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
	sjNvmcWait();
	*a = value;
	sjNvmcWait();
	NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
	sjNvmcWait();
	__set_PRIMASK(pm);
	return *a == value;
}

void sjHwEraseStep(uint8_t page, bool stepwise)
{
	if (page >= SJ_PAGES)
		return;
	const uint32_t addr = (uint32_t)sjHwPage(page);
	NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een;
	sjNvmcWait();
	if (stepwise) {
		NRF_NVMC->ERASEPAGEPARTIALCFG = 2; // ms
		NRF_NVMC->ERASEPAGEPARTIAL = addr;
	} else {
		NRF_NVMC->ERASEPAGE = addr;
	}
	sjNvmcWait();
	NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
	sjNvmcWait();
}

bool sjHwUsable()
{
	uint8_t en = 1;
	return sd_softdevice_is_enabled(&en) == NRF_SUCCESS && !en;
}

bool sjHwBaseWrite(const char *path, const uint8_t *data, size_t len)
{
	return storageWriteFileBase(path, "/sj.tmp", data, len);
}
#endif
