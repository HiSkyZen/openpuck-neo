// profset_fw.h -- the per-profile settings (profset.h) against the live settings of config.h.
//
// The live globals (g_trigInner, g_gyroGateCfg[], g_stickDz[], ...) stay what every mode reads and what cfg.bin
// and the older WebUSB fields write. They hold the active profile's record: a profile switch or a mode change
// loads it (profsetSync, from applyActiveType), and every settings save stores the globals back into it
// (profsetCapture, from saveCfgSoon / saveCfg), so an older panel's field write lands in the active profile.
//
// Settings with a copy per type (gyro gate, digital trigger, pressure) follow each kind's active profile; the
// single ones (triggers, dampening, stick deadzones, the Lizard gyro mouse) follow the running mode's kind:
// Lizard in Lizard mode, Joy-Con 2 in mode 14, the emulated type, and the Xbox type for the other puck modes.
#pragma once
#include <stdint.h>
#include "profset.h"

extern ProfSetRec g_profset[PS_KINDS][PS_PROFILES];

// Load /profset.bin, or build it from the current settings (every profile starts as a copy of them). Call
// after loadCfg() and bindsFwInit(), then applyActiveType().
void profsetInit();
// Load the active records into the live settings where a profile or the running kind changed.
void profsetSync();
// Apply active mode-specific profset overrides (Xbox Series X / Elite 2 feedback & native ext, DualSense Edge ext).
void profsetApplyLive();
// The running Xbox / PlayStation kind's digital triggers from its active record: out = {on, click, percent}.
// False in Lizard, the Switch modes and before profsetInit.
bool profsetDigTrig(uint8_t out[3]);
// The GameCube modes' trigger click pulse (PSF_DT_CLICK of the active PS_GC record): 1 = the L / R end click
// pulses that side's trackpad. 1 before profsetInit.
uint8_t profsetGcTrigClick();
// Store the live settings into the records they came from.
void profsetCapture();

// WebUSB op 0x49: write one field of any record. False, changing nothing, when out of range or refused.
bool profsetSetField(uint8_t kind, uint8_t profile, uint8_t id, uint8_t v);
// Profile reset / copy (ops 0x2F / 0x32) carry the record along with the button map.
bool profsetReset(uint8_t kind, uint8_t profile);
bool profsetCopy(uint8_t kind, uint8_t from, uint8_t to);
// The 0xBE frame body for kind (PROFSET_DUMP_LEN), 0 for a bad kind. Runs on the usbd task (the SOF drain), so it
// only copies: the caller takes profsetCapture() on the loop task first, when the request arrives.
size_t profsetDumpKind(uint8_t kind, uint8_t *out);

// Deferred file write, like saveCfgSoon (loop task from cfgSaveTask / cfgSaveFlush).
void profsetSaveTask(bool flush);
