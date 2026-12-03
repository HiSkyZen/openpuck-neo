#include "settings_journal.h"
#include <string.h>

// See settings_journal.h for the why and the layout.
#define SJ_WORDS (SJ_PAGE_BYTES / 4u)
#define SJ_HDR_WORDS 2u
#define SJ_MAGIC 0x4E524A53u // "SJRN"
#define SJ_TAG 0x5Au
enum : uint8_t { SJ_REC_FULL = 1, SJ_REC_PATCH = 2, SJ_REC_BASE = 3 };
#define SJ_NONE 0xFFu
// a span patch larger than this share of the file is written as a FULL record instead
#define SJ_PATCH_MAX_PCT 50u
// the idle write-back waits this long after the last journal write, so a burst of edits is one write-back
#define SJ_IDLE_SETTLE_MS 3000u
// loop-paced background erase: one partial erase (2 ms of CPU stop) at most this often
#define SJ_ERASE_STEP_MS 8u
// a page still not blank after this many partial erases (85 ms page erase = ~43 steps) is given up on
#define SJ_ERASE_STEP_MAX 400u

struct SjFile {
	const char *path;
	uint16_t cap;
};
static const SjFile kFiles[] = { { "/cfg.bin", 320 },
				 { "/profset.bin", 1600 } };
#define SJ_FILES ((uint8_t)(sizeof kFiles / sizeof kFiles[0]))
static uint8_t s_img0[320], s_img1[1600];
static uint8_t *const kImg[SJ_FILES] = { s_img0, s_img1 };

static bool s_usable;
static uint8_t s_active = SJ_NONE;
static uint32_t s_gen;
static uint16_t s_wp; // next free word in the active page
static bool s_have[SJ_FILES];
static uint16_t s_len[SJ_FILES];
static bool s_unsynced; // the journal holds content LittleFS does not
static bool s_eraseDue[SJ_PAGES];
static uint16_t s_eraseSteps[SJ_PAGES];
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
static uint32_t sjCrcWord(uint32_t w0, uint32_t w1, const uint8_t *data,
			  uint16_t len)
{
	uint8_t h[8];
	memcpy(h, &w0, 4);
	memcpy(h + 4, &w1, 4);
	uint32_t c = sjCrc(sjCrc(0, h, 8), data, len);
	return c == 0xFFFFFFFFu ? 0xFFFFFFFEu : c;
}

static void sjCopyOut(uint8_t page, uint16_t word, uint8_t *dst, uint16_t len)
{
	const volatile uint32_t *p = sjHwPage(page) + word;
	for (uint16_t i = 0; i < len; i += 4) {
		const uint32_t w = p[i / 4];
		const uint16_t n = (uint16_t)(len - i < 4 ? len - i : 4);
		memcpy(dst + i, &w, n);
	}
}

static bool sjBlank(uint8_t page)
{
	const volatile uint32_t *p = sjHwPage(page);
	for (uint16_t i = 0; i < SJ_WORDS; i++)
		if (p[i] != 0xFFFFFFFFu)
			return false;
	return true;
}

static bool sjHeaderValid(uint8_t page, uint32_t *gen)
{
	const volatile uint32_t *p = sjHwPage(page);
	if (p[0] != SJ_MAGIC || p[1] == 0xFFFFFFFFu)
		return false;
	*gen = p[1];
	return true;
}

// Replay the active page's records into the images; s_wp ends after the last good record. Anything unexpected
// (a torn record, a bad tag) ends the log there and marks the page full, so the next write compacts.
static void sjScan(uint8_t page)
{
	const volatile uint32_t *p = sjHwPage(page);
	uint16_t i = SJ_HDR_WORDS;
	static uint8_t data[1600];
	while (i < SJ_WORDS) {
		const uint32_t w0 = p[i];
		if (w0 == 0xFFFFFFFFu)
			break;
		const uint8_t type = (uint8_t)(w0 >> 16),
			      file = (uint8_t)(w0 >> 8);
		if ((w0 >> 24) != SJ_TAG || type < SJ_REC_FULL ||
		    type > SJ_REC_BASE || file >= SJ_FILES ||
		    i + 3u > SJ_WORDS) {
			i = SJ_WORDS;
			break;
		}
		const uint32_t w1 = p[i + 1];
		const uint16_t off = (uint16_t)(w1 >> 16), len = (uint16_t)w1;
		const uint16_t n = (uint16_t)((len + 3u) / 4u);
		if (len > sizeof data || (uint32_t)i + 3u + n > SJ_WORDS) {
			i = SJ_WORDS;
			break;
		}
		sjCopyOut(page, (uint16_t)(i + 2), data, len);
		if (p[i + 2 + n] != sjCrcWord(w0, w1, data, len)) {
			i = SJ_WORDS; // torn: its words are not erased any more, never append after it
			break;
		}
		const uint16_t cap = kFiles[file].cap;
		if (type == SJ_REC_FULL && len <= cap) {
			memcpy(kImg[file], data, len);
			s_len[file] = len;
			s_have[file] = true;
		} else if (type == SJ_REC_PATCH && s_have[file] &&
			   (uint32_t)off + len <= cap) {
			memcpy(kImg[file] + off, data, len);
			if (off + len > s_len[file])
				s_len[file] = (uint16_t)(off + len);
		} else if (type == SJ_REC_BASE) {
			s_have[file] = false;
		}
		i = (uint16_t)(i + 3u + n);
	}
	s_wp = i;
}

static bool sjProgramBytes(uint8_t page, uint16_t word, const uint8_t *data,
			   uint16_t len)
{
	for (uint16_t i = 0; i < len; i += 4) {
		uint32_t w = 0xFFFFFFFFu;
		memcpy(&w, data + i, (size_t)(len - i < 4 ? len - i : 4));
		if (!sjHwProgram(page, (uint16_t)(word + i / 4), w))
			return false;
	}
	return true;
}

static uint16_t sjRecWords(uint16_t len)
{
	return (uint16_t)(3u + (len + 3u) / 4u);
}

// Append one record at *wp. On a failed program the page is treated as full (the words are no longer erased).
static bool sjAppend(uint8_t page, uint16_t *wp, uint8_t type, uint8_t file,
		     uint16_t off, const uint8_t *data, uint16_t len)
{
	const uint16_t need = sjRecWords(len);
	if ((uint32_t)*wp + need > SJ_WORDS)
		return false;
	const uint32_t w0 = ((uint32_t)SJ_TAG << 24) | ((uint32_t)type << 16) |
			    ((uint32_t)file << 8);
	const uint32_t w1 = ((uint32_t)off << 16) | len;
	const uint16_t at = *wp;
	*wp = SJ_WORDS; // until the commit word is in
	if (!sjHwProgram(page, at, w0) || !sjHwProgram(page, at + 1u, w1) ||
	    !sjProgramBytes(page, (uint16_t)(at + 2u), data, len) ||
	    !sjHwProgram(page, (uint16_t)(at + 2u + (len + 3u) / 4u),
			 sjCrcWord(w0, w1, data, len)))
		return false;
	*wp = (uint16_t)(at + need);
	s_appends++;
	return true;
}

static void sjEraseNow(uint8_t page)
{
	if (sjBlank(page)) {
		s_eraseDue[page] = false;
		return;
	}
	sjHwEraseStep(page, false);
	s_eraseDue[page] = !sjBlank(page);
	s_eraseSteps[page] = 0;
}

// Make `page` the active one: its records (already written) are followed by the header, generation word first
// and the magic last, so a page only counts once everything before it is in. Then the old page is invalidated
// (magic -> 0, a 1 -> 0 write) and queued for the background erase.
static bool sjActivate(uint8_t page, uint16_t wp)
{
	const uint32_t gen = s_gen + 1u;
	if (!sjHwProgram(page, 1, gen) || !sjHwProgram(page, 0, SJ_MAGIC))
		return false;
	const uint8_t old = s_active;
	s_active = page;
	s_gen = gen;
	s_wp = wp;
	if (old != SJ_NONE) {
		(void)sjHwProgram(old, 0, 0);
		s_eraseDue[old] = true;
		s_eraseSteps[old] = 0;
	}
	return true;
}

static uint8_t sjSpare()
{
	return s_active == SJ_NONE ? 0 : (uint8_t)(s_active ^ 1u);
}

// Write the current images as FULL records into the spare page and switch to it. The spare is normally already
// erased by the background task; if not, it is erased here (the one blocking erase, only when edits outran it).
static bool sjCompact()
{
	const uint8_t page = sjSpare();
	if (!sjBlank(page))
		sjEraseNow(page);
	if (!sjBlank(page))
		return false;
	uint16_t wp = SJ_HDR_WORDS;
	for (uint8_t f = 0; f < SJ_FILES; f++)
		if (s_have[f] &&
		    !sjAppend(page, &wp, SJ_REC_FULL, f, 0, kImg[f], s_len[f]))
			return false;
	if (!sjActivate(page, wp))
		return false;
	s_compactions++;
	return true;
}

static bool sjAppendOrCompact(uint8_t type, uint8_t file, uint16_t off,
			      const uint8_t *data, uint16_t len)
{
	if (s_active == SJ_NONE) {
		const uint8_t page = sjSpare();
		if (!sjBlank(page))
			sjEraseNow(page);
		if (!sjBlank(page) || !sjActivate(page, SJ_HDR_WORDS))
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
	return sjAppendOrCompact(SJ_REC_BASE, f, 0, nullptr, 0);
}

void sjBegin()
{
	s_usable = sjHwUsable();
	s_active = SJ_NONE;
	s_gen = 0;
	s_wp = 0;
	for (uint8_t f = 0; f < SJ_FILES; f++) {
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
		sjScan(s_active);
	for (uint8_t p = 0; p < SJ_PAGES; p++)
		s_eraseDue[p] = p != s_active && !sjBlank(p);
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

// Write every journaled file back to LittleFS and start an empty journal page. Blocking (~0.7 s per file);
// only called while no controller is linked or before a firmware update.
static bool sjWriteBack()
{
	for (uint8_t f = 0; f < SJ_FILES; f++)
		if (s_have[f] &&
		    !sjHwBaseWrite(kFiles[f].path, kImg[f], s_len[f]))
			return false;
	s_unsynced = false;
	if (s_active != SJ_NONE) {
		// an empty page: LittleFS is the truth again. Until it is active the journal's copies stay in force
		// (they equal LittleFS now), so s_have only drops once it is.
		const uint8_t page = sjSpare();
		if (!sjBlank(page))
			sjEraseNow(page);
		if (!sjBlank(page) || !sjActivate(page, SJ_HDR_WORDS))
			return false;
	}
	for (uint8_t f = 0; f < SJ_FILES; f++)
		s_have[f] = false;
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
		for (uint8_t p = 0; p < SJ_PAGES; p++)
			if (s_eraseDue[p] && p != s_active)
				sjEraseNow(p);
		return;
	}
	// linked: erase the spare in 2 ms steps between loop iterations
	if ((uint32_t)(nowMs - s_lastStepMs) < SJ_ERASE_STEP_MS)
		return;
	for (uint8_t p = 0; p < SJ_PAGES; p++) {
		if (!s_eraseDue[p] || p == s_active)
			continue;
		s_lastStepMs = nowMs;
		sjHwEraseStep(p, true);
		if (sjBlank(p)) {
			s_eraseDue[p] = false;
		} else if (++s_eraseSteps[p] >= SJ_ERASE_STEP_MAX) {
			s_eraseDue[p] =
				false; // give up; a compaction erases it whole if it ever needs it
		}
		break;
	}
}

bool sjPrepareUpdate()
{
	if (!s_usable)
		return true;
	if (s_unsynced && !sjWriteBack())
		return false;
	for (uint8_t p = 0; p < SJ_PAGES; p++)
		if (p != s_active && !sjBlank(p))
			sjEraseNow(p);
	return true;
}

void sjErase()
{
	for (uint8_t p = 0; p < SJ_PAGES; p++)
		if (!sjBlank(p))
			sjHwEraseStep(p, false);
	s_active = SJ_NONE;
	for (uint8_t f = 0; f < SJ_FILES; f++)
		s_have[f] = false;
	s_unsynced = false;
	s_eraseDue[0] = s_eraseDue[1] = false;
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
// fw_update.cpp stages an image downward from its meta page at 0xEC000, at most 0x60000 long: its lowest page
// is 0x8C000, so the journal window sits between both and no update path ever erases or writes it
static_assert(SJ_BASE + SJ_PAGES * SJ_PAGE_BYTES <= 0x8C000UL,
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
