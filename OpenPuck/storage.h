#pragma once
#include <stddef.h>
#include <stdint.h>

// 0 = unavailable, 1 = mounted, 2 = initialized blank flash, 3 = save failed,
// 4 = a corrupted filesystem was erased and initialized (see storageBegin).
extern uint8_t g_storageState;
bool storageBegin();
bool storageWriteFile(const char *path, const char *temporary,
		      const uint8_t *data, size_t length);
// True while storageWriteFile runs. A save stops the CPU for one 4 KB page erase + program at a time
// (~85-130 ms each, ~700 ms per file); flash_yield.cpp runs the controller poll between those page
// flushes while this is set, and a save asked for from inside that poll is deferred (saveCfg).
bool storageBusy();
