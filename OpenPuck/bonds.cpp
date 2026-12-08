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

void loadBonds()
{
	if (g_storageState == 0)
		return;
	// through storageReadFile: a pairing made while a controller was linked may still be in the settings journal
	uint8_t data[NSLOT * 25];
	const int n = storageReadFile(BOND_FILE, data, sizeof data);
	for (int i = 0; i < NSLOT && (i + 1) * 25 <= n; i++) {
		g_slot[i].used = data[i * 25];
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
