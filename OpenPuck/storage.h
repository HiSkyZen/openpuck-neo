#pragma once
#include <stddef.h>
#include <stdint.h>

// 0 = unavailable, 1 = mounted, 2 = initialized blank flash, 3 = save failed,
// 4 = a corrupted filesystem was erased and initialized (see storageBegin).
extern uint8_t g_storageState;
bool storageBegin();
// Settings files (cfg.bin, profset.bin) go to the append-only journal while a controller is linked
// (settings_journal.h); everything else, and those files otherwise, to LittleFS.
bool storageWriteFile(const char *path, const char *temporary,
		      const uint8_t *data, size_t length);
// LittleFS only, bypassing the journal.
bool storageWriteFileBase(const char *path, const char *temporary,
			  const uint8_t *data, size_t length);
// A file's current content (the journal's copy if it holds one, else LittleFS): its length, -1 = no such file.
int storageReadFile(const char *path, uint8_t *buf, size_t max);
// True while storageWriteFile runs. A save stops the CPU for one 4 KB page erase + program at a time
// (~85-130 ms each, ~700 ms per file); flash_yield.cpp runs the controller poll between those page
// flushes while this is set, and a save asked for from inside that poll is deferred (saveCfg).
bool storageBusy();
