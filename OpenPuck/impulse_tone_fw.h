// impulse_tone_fw.h -- the trackpad tone settings (impulse_tone.h) of the three Xbox Series X profiles, kept in
// /imptone.bin. They are a file of their own because a profset.h record has no room for them: its 0xBE frame holds
// three records behind an 8-bit length.
#pragma once
#include "impulse_tone.h"

// Load /imptone.bin, or start every profile from the defaults and its impulse strength. After profsetInit().
void impToneInit();
// The running profile's settings. Every GIP mode plays them.
const ImpToneCfg &impToneLive();
// WebUSB op 0x4D: replace one profile's record. False, changing nothing, when any value is refused.
bool impToneSet(uint8_t profile, const uint8_t rec[IMT_LEN]);
// Profile reset / copy carry the record along with the profile's other settings.
void impToneReset(uint8_t profile);
void impToneCopy(uint8_t from, uint8_t to);
// The 0xBF frame body: [ver=1][IMT_PROFILES][IMT_LEN][active], then the records. Runs on the usbd task.
#define IMT_DUMP_LEN (4u + IMT_PROFILES * IMT_LEN)
void impToneDump(uint8_t out[IMT_DUMP_LEN]);
// Deferred file write, like profsetSaveTask.
void impToneSaveTask(bool flush);
