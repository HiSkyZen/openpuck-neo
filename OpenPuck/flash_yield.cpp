// Keep the controller poll running while a settings file is written.
//
// The core's InternalFS (LittleFS v1 over flash_nrf5x) buffers one 4 KB flash page in RAM and writes it back --
// erase (~85 ms) + program -- every time LittleFS moves to another page or syncs. A storageWriteFile() does about
// six of those (temp file entry, its data block, the directory commits of close and rename), and the CPU stops
// for each one, so a save was ~700 ms with no RF poll at all: longer than the controller's link supervision, so
// every panel setting change dropped the controller, and the panel's status blob showed the whole save as a
// "loop stall". The page write-backs themselves cannot be shortened, but they are separate: between two of them
// the CPU is ours. Both core entry points that can trigger a write-back are wrapped (Makefile --wrap) and, while
// a storageWriteFile() runs, followed by one rfFlashKeepalive() -- a cycle-gated poll that only fires once
// g_pollUs has passed, i.e. after a write-back, and is a no-op for the cheap cached writes in between.
#include <stdint.h>
#include "rf_link.h"
#include "storage.h"

extern "C" int __real_flash_nrf5x_write(uint32_t dst, void const *src,
					uint32_t len);
extern "C" void __real_flash_nrf5x_flush(void);

extern "C" int __wrap_flash_nrf5x_write(uint32_t dst, void const *src,
					uint32_t len)
{
	const int r = __real_flash_nrf5x_write(dst, src, len);
	if (storageBusy())
		rfFlashKeepalive();
	return r;
}

extern "C" void __wrap_flash_nrf5x_flush(void)
{
	__real_flash_nrf5x_flush();
	if (storageBusy())
		rfFlashKeepalive();
}
