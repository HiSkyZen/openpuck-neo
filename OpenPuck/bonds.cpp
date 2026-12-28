#include "bonds.h"
#include "settings_journal.h"
#include "storage.h"
#include <string.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
using namespace Adafruit_LittleFS_Namespace;

Slot g_slot[NSLOT];
unsigned long g_connReplyMs[NSLOT] = { 0 };
volatile bool g_dirty = false;
bool g_pairing = false;

#define BOND_FILE "/bonds.bin"

bool recEmpty(const uint8_t *r)
{
	for (int i = 0; i < 24; i++)
		if (r[i])
			return false;
	return true;
}

void saveBonds()
{
	uint8_t data[NSLOT * 25];
	static_assert(sizeof data <= SJ_CAP_BONDS,
		      "bonds.bin outgrew its journal slot");
	for (int i = 0; i < NSLOT; i++) {
		data[i * 25] = g_slot[i].used ? 1 : 0;
		memcpy(data + i * 25 + 1, g_slot[i].rec, 24);
	}
	storageWriteFile(BOND_FILE, "/bonds.tmp", data, sizeof data);
}

// Only 0 and 1 are ever written as a slot's used byte: anything else is erased or half-erased flash.
static bool bondsValid(const uint8_t *data)
{
	for (int i = 0; i < NSLOT; i++)
		if (data[i * 25] > 1)
			return false;
	return true;
}

// Power lost while LittleFS rewrote the file's flash page: the kept copy up to some byte, erased flash after it.
// Anything else that differs from the copy is a file another firmware wrote, and counts.
static bool bondsTorn(const uint8_t *data, const uint8_t *kept, size_t len)
{
	size_t i = 0;
	while (i < len && data[i] == kept[i])
		i++;
	if (i == len)
		return false;
	while (i < len && data[i] == 0xFF)
		i++;
	return i == len;
}

void loadBonds()
{
	// through storageReadFile: a pairing made while a controller was linked may still be in the settings journal
	uint8_t data[NSLOT * 25], kept[NSLOT * 25];
	int n = storageReadFile(BOND_FILE, data, sizeof data);
	const int k = sjReadBackup(BOND_FILE, kept, sizeof kept);
	// the file is never removed or left empty by a finished save, so without content it was lost; this also serves
	// a boot whose filesystem could not be mounted
	if (k == (int)sizeof kept &&
	    (n <= 0 || (n == k && (!bondsValid(data) ||
				   bondsTorn(data, kept, sizeof data))))) {
		memcpy(data, kept, sizeof data);
		n = k;
		// the loop saves it back
		g_dirty = g_storageState != 0;
	} else if (n == (int)sizeof data && bondsValid(data)) {
		sjKeepBackup(BOND_FILE, data, sizeof data);
	}
	for (int i = 0; i < NSLOT && (i + 1) * 25 <= n; i++) {
		g_slot[i].used = data[i * 25] == 1;
		memcpy(g_slot[i].rec, data + i * 25 + 1, 24);
	}
}

int bondedSlotCount()
{
	int n = 0;
	for (int i = 0; i < NSLOT; i++)
		if (g_slot[i].used)
			n++;
	return n;
}
