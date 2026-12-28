// settings_journal.h -- append-only journal for every file the puck rewrites while a controller is in use: the
// panel settings (cfg.bin, profset.bin, imptone.bin, btnmap.bin, the three binds files, the Lizard maps,
// swprocfg.bin), the
// pairings (bonds.bin), the detected host (host.bin), and what a console writes (the Switch's motion calibration
// swimucal0..3.bin, the Elite 2 on-controller profiles elite2.bin, the PS5 auth capture p5cap.bin), and the Switch 2
// pairings of the Bluetooth modes (ns2_bonds.h).
//
// Why: a LittleFS save writes the core's 4 KB flash cache page back about six times (each an ~85 ms page erase +
// program with the CPU stopped), so changing one setting froze loop() -- and with it the controller poll -- for
// ~0.7 s per file. nRF52840 flash can only be erased a whole 4 KB page at a time and programmed 1 -> 0, so a byte
// can never be rewritten in place; what CAN be cheap is writing new data into already-erased space. This journal
// does that: a save diffs the new file against the last saved one and appends only the changed bytes as a record
// (a few words, ~40 us each to program, no erase), so a setting change costs well under a millisecond.
//
// Layout: two banks of four 4 KB pages each at SJ_BASE (inside the gap the WebUSB updater leaves free between the
// RF journal and the staged image, fw_update.cpp). One bank is active: [magic][generation] then records. A record is
//   [0x5A | type | file | 0] [offset u16 | length u16] [data, padded to words] [crc32]
// and the crc word is programmed last, so a record torn by power loss is simply where the log ends. Types:
// FULL (the whole file), PATCH (bytes at an offset), BASE (forget the journal copy: LittleFS holds the file).
// When the active bank fills, the current images are written as FULL records into the other bank, its header goes
// in last, and the old bank is invalidated and then erased in the background with partial erases (2 ms each,
// loop-paced), so no step ever stops the CPU for a whole page erase. A bank is 16 KB so that a snapshot of every
// file (~11.5 KB at most) still leaves room for a few hundred edits between compactions.
//
// LittleFS keeps the files as the base: a file with no journal record reads from LittleFS, so settings from older
// firmware load unchanged. When the puck is idle (no controller linked for a while) the journaled files are
// written back to LittleFS and the journal starts empty, so a downgrade to firmware without the journal still
// finds current settings.
//
// The pairings are the exception: the journal keeps a copy of bonds.bin and of the Switch 2 pairings when it hands the file back to LittleFS (a
// FULL record followed by a BASE one). A save that loses power while LittleFS rewrites a flash page can take the
// directory with it, and the pairings are the part that costs the most to lose. The copy is only used when the file is
// missing or damaged (loadBonds, ns2BondLoad).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifndef SJ_BASE
#define SJ_BASE 0x88000UL
#endif
#define SJ_PAGE_BYTES 4096u
#define SJ_PAGES 8u
#define SJ_BANK_PAGES 4u
// the largest content each journaled file may have (a bigger one is written to LittleFS instead)
#define SJ_CAP_CFG 320u
// 8 kinds x 3 profiles x 75 fields + 6 (1806 B)
#define SJ_CAP_PROFSET 1808u
#define SJ_CAP_BTNMAP 640u
#define SJ_CAP_BINDS 1696u
// bonds.bin: NSLOT x [used][24-byte record]
#define SJ_CAP_BONDS 100u
#define SJ_CAP_HOST 4u
// a Lizard map: [magic][version][count] + 32 bindings of 24 bytes
#define SJ_CAP_LIZARD 772u
#define SJ_CAP_SWPRO 4u
// one Switch Pro slot's SPI user-calibration mirror
#define SJ_CAP_SWCAL 256u
#define SJ_CAP_ELITE2 640u
#define SJ_CAP_P5CAP 432u
// the impulse trigger tones: 3 profiles x 17 bytes + 6
#define SJ_CAP_IMPTONE 60u
// a Switch 2 pairing (ns2_bonds.h): the 48-byte record + crc32
#define SJ_CAP_NS2BOND 52u

// Scan the journal. Call once after storageBegin(), before any settings file is read.
void sjBegin();
// The file's current content if the journal holds it: its length (0..max), or -1 = read it from LittleFS.
int sjRead(const char *path, uint8_t *buf, size_t max);
// Record a new file content. False = not a journaled file, or the journal cannot take it: write it to LittleFS
// (the caller does; sjWrite has then already made the journal forget its copy, or the journal is unusable).
bool sjWrite(const char *path, const uint8_t *data, size_t len);
// The kept copy of a file LittleFS holds: its length, or -1 = none kept, or the journal's own content is in force.
int sjReadBackup(const char *path, uint8_t *buf, size_t max);
// LittleFS now holds this content: refresh the kept copy (no-op for a file without one, or an unchanged one).
void sjKeepBackup(const char *path, const uint8_t *data, size_t len);
// True while a save of a journaled file is appended to the journal. False = it would go to LittleFS, whose page erase
// stops the CPU long enough to drop a Bluetooth link.
bool sjTakesSaves();
// Loop. linkUp = a controller (or a console over Bluetooth) is linked: saves go to the journal and the spare bank is erased in 2 ms steps.
// Without one, saves go straight to LittleFS (a CPU stop costs nothing then) and the journal is written back
// and its spare erased right away -- the idle cleanup.
void sjTask(uint32_t nowMs, bool linkUp);
// Before a firmware update: write the journal back to LittleFS and leave an empty, fully erased journal, so the
// update starts from settings LittleFS alone holds (blocking). False if the write-back failed.
bool sjPrepareUpdate();
// Factory erase: drop every journal record (blocking; the caller reformats LittleFS and reboots).
void sjErase();
// Diagnostics: bytes used in the active bank, generation, records appended since boot.
struct SjStats {
	uint16_t used;
	uint32_t generation;
	uint16_t appends;
	uint16_t compactions;
	uint8_t usable;
};
void sjStats(SjStats *out);

// ---- flash backend (hardware in settings_journal.cpp; a RAM model in tests/settings_journal) ----
// The page's mapped words (page 0..SJ_PAGES-1 of the window).
const volatile uint32_t *sjHwPage(uint8_t page);
// Program one word (only 1 -> 0 bits change). False if the flash cannot be written now.
bool sjHwProgram(uint8_t page, uint16_t word, uint32_t value);
// One erase step on a page: a partial erase when stepwise is true, else a whole page erase.
void sjHwEraseStep(uint8_t page, bool stepwise);
// False while the flash cannot be programmed directly (SoftDevice enabled).
bool sjHwUsable();
// Write a file to LittleFS, bypassing the journal (the idle write-back).
bool sjHwBaseWrite(const char *path, const uint8_t *data, size_t len);
