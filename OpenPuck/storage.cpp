#include "storage.h"
#include "fault_diag.h"
#include "lfs_check.h"
#include "settings_journal.h"
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <flash/flash_nrf5x.h>
#include <string.h>
using namespace Adafruit_LittleFS_Namespace;

uint8_t g_storageState;

#define STORAGE_FLASH_BASE 0xED000
#define STORAGE_FLASH_PAGE 4096UL
#define STORAGE_FLASH_PAGES 7UL
// the core's InternalFS geometry (InternalFileSystem.cpp)
#define STORAGE_LFS_BLOCK 128UL
#define STORAGE_LFS_BLOCKS \
	(STORAGE_FLASH_PAGES * STORAGE_FLASH_PAGE / STORAGE_LFS_BLOCK)

static bool storageFlashBlank()
{
	const volatile uint32_t *flash =
		reinterpret_cast<const volatile uint32_t *>(STORAGE_FLASH_BASE);
	for (size_t i = 0;
	     i < (STORAGE_FLASH_PAGES * STORAGE_FLASH_PAGE) / sizeof(uint32_t);
	     i++)
		if (flash[i] != 0xFFFFFFFF)
			return false;
	return true;
}

// Longest repair in one boot, ~130 ms a step. Damage from one lost flash page needs a step per directory block that
// names something on it; whatever is left continues on the next boot.
#define STORAGE_REPAIR_STEPS 16u

// Drop what LittleFS could not walk, one directory block at a time. False if the image still is not sound; *erase is
// then set when nothing on it can be reached any more.
static bool storageRepair(bool *erase)
{
	static LfsRepair rep;
	const uint8_t *image =
		reinterpret_cast<const uint8_t *>(STORAGE_FLASH_BASE);
	*erase = false;
	for (uint32_t step = 0;; step++) {
		const LfsCheckResult r = lfsCheckImage(
			image, STORAGE_LFS_BLOCK, STORAGE_LFS_BLOCKS, &rep);
		if (r == LFS_CHECK_OK)
			return true;
		uartPrintf("[UART] settings filesystem damaged (%u), %s\r\n",
			   (unsigned)r,
			   rep.block == LFS_CHECK_NO_BLOCK ? "erasing" :
							     "repairing");
		if (rep.block == LFS_CHECK_NO_BLOCK) {
			*erase = true;
			return false;
		}
		if (step == STORAGE_REPAIR_STEPS)
			return false;
		const uint32_t at = rep.block * STORAGE_LFS_BLOCK;
		flash_nrf5x_write(STORAGE_FLASH_BASE + at, rep.data,
				  STORAGE_LFS_BLOCK);
		flash_nrf5x_flush();
		// flash that does not take the write would fail the same way again
		if (memcmp(image + at, rep.data, STORAGE_LFS_BLOCK) != 0)
			return false;
	}
}

bool storageBegin()
{
	// LittleFS v1 asserts on a damaged image (on the board: hangs, before USB comes up if a file read at boot is
	// hit) instead of returning an error, so damage is dealt with here, before anything mounts it. It comes from
	// power lost while the core rewrites a 4 KB flash page, which blanks up to 32 blocks of unrelated files and
	// directories, and from the library itself when a rename has to add an entry to a full metadata block
	// (storageWriteFile avoids that). Damaged files are dropped and the rest stays; only an image without a
	// superblock or root directory is erased.
	bool repaired = false;
	if (!storageFlashBlank()) {
		bool erase;
		if (!storageRepair(&erase)) {
			if (!erase) {
				g_storageState = 0;
				return false;
			}
			for (uint32_t i = 0; i < STORAGE_FLASH_PAGES; i++)
				flash_nrf5x_erase(STORAGE_FLASH_BASE +
						  i * STORAGE_FLASH_PAGE);
			repaired = storageFlashBlank();
			if (!repaired) {
				g_storageState = 0;
				return false;
			}
		}
	}
	// InternalFileSystem::begin erases on any mount failure. Only blank
	// flash may be initialized automatically; failed mounts retain data.
	if (!repaired && InternalFS.Adafruit_LittleFS::begin()) {
		g_storageState = 1;
		return true;
	}
	if (!storageFlashBlank()) {
		g_storageState = 0;
		return false;
	}
	bool mounted = InternalFS.begin();
	g_storageState = mounted ? (repaired ? 4 : 2) : 0;
	return mounted;
}

static volatile bool s_writing;

bool storageBusy()
{
	return s_writing;
}

static bool storageWriteFileInner(const char *path, const char *temporary,
				  const uint8_t *data, size_t length);

bool storageWriteFileBase(const char *path, const char *temporary,
			  const uint8_t *data, size_t length)
{
	// Not reentrant: the controller poll that runs between page flushes (flash_yield.cpp) must not start a
	// second LittleFS operation in the middle of this one. saveCfg defers instead of getting here.
	if (g_storageState == 0 || s_writing)
		return false;
	s_writing = true;
	const bool ok = storageWriteFileInner(path, temporary, data, length);
	s_writing = false;
	faultDiagFlashProgress();
	return ok;
}

bool storageWriteFile(const char *path, const char *temporary,
		      const uint8_t *data, size_t length)
{
	// the settings files a panel edit rewrites go to the append-only journal while a controller is linked
	// (settings_journal.h): only the changed bytes, no page erase, no CPU stop
	if (g_storageState == 0 || s_writing)
		return false;
	if (sjWrite(path, data, length))
		return true;
	if (!storageWriteFileBase(path, temporary, data, length))
		return false;
	sjKeepBackup(path, data, length);
	return true;
}

int storageReadFile(const char *path, uint8_t *buf, size_t max)
{
	const int j = sjRead(path, buf, max);
	if (j >= 0)
		return j;
	if (g_storageState == 0)
		return -1;
	File f(InternalFS);
	if (!f.open(path, FILE_O_READ))
		return -1;
	const int n = f.read(buf, (uint16_t)(max > 0xFFFF ? 0xFFFF : max));
	f.close();
	return n;
}

static bool storageWriteFileInner(const char *path, const char *temporary,
				  const uint8_t *data, size_t length)
{
	// A rename onto an existing file replaces its directory entry in place. Onto a missing one it adds an entry,
	// and adding one to a full metadata block is the case LittleFS v1 gets wrong (see storageBegin), so the
	// destination is created empty first. A save that fails after this leaves an empty file, which every loader
	// already treats as missing.
	{
		File existing(InternalFS);
		if (existing.open(path, FILE_O_READ))
			existing.close();
		else if (existing.open(path, FILE_O_WRITE))
			existing.close();
	}
	InternalFS.remove(temporary);
	File file(InternalFS);
	bool complete = file.open(temporary, FILE_O_WRITE);
	if (complete)
		complete = file.write(data, length) == length;
	file.close();
	if (complete) {
		complete = file.open(temporary, FILE_O_READ);
		if (complete)
			complete = file.size() == length;
		uint8_t check[32];
		size_t offset = 0;
		while (complete && offset < length) {
			size_t n = length - offset;
			if (n > sizeof check)
				n = sizeof check;
			complete = file.read(check, n) == (int)n &&
				   memcmp(check, data + offset, n) == 0;
			offset += n;
		}
		file.close();
	}
	// LittleFS rename atomically replaces the old file after verification.
	if (complete)
		complete = InternalFS.rename(temporary, path);
	if (!complete) {
		g_storageState = 3;
		return false;
	}
	g_storageState = 1;
	return true;
}
