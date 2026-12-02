// binds_fw.h -- firmware side of binds.h: persistence (/binds.bin), the rf_link.cpp hook, and the WebUSB
// chunk / live-state / diagnostics frames (ops 0x3B..0x3F, frames 0xB2/0xB3/0xB8/0xB9).
//
// /binds.bin is its own file (own magic + version, written atomically through storageWriteFile), so cfg.bin
// and btnmap.bin stay exactly as they were. Without a valid /binds.bin every source is BA_NONE, i.e. the
// btnmap/remap layer alone decides what a button does -- the port is a no-op until a bind is staged.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "binds.h"

#define BINDS_FILE "/binds.bin"
#define BINDS_TMP "/binds.bin.tmp"

// Binds are per mapping profile: profile p of every type keeps its rules in its own file (binds.bin for the
// first, which an older build reads as the only one, then binds1.bin and binds2.bin), with the macros those
// rules play. g_binds is the live view: each type's rules from its active profile, the macros from the running
// type's. A puck from before this gets profiles 2 and 3 as copies of binds.bin.
#define BINDS_PROFILES 3

// Load the binds files (or defaults) and the pressure setting. Call after loadCfg().
void bindsFwInit();
// Refresh the live view after a profile or mode change (applyActiveType calls it).
void bindsFwSync();
// op 0x4A: the profile ops 0x3B / 0x3D / 0x3E read and write from now on; 0xFF = the live view, as before.
bool bindsFwSelectXfer(uint8_t profile);
// Profile reset / copy (ops 0x2F / 0x32): the rules of map kind `kind` (an emulated type or BM_JC2) in that
// profile are cleared / copied. The macros stay, as every type's profile shares them.
bool bindsFwResetRules(uint8_t kind, uint8_t profile);
bool bindsFwCopyRules(uint8_t kind, uint8_t from, uint8_t to);
// Persist g_binds (incl. the pressure setting from g_pressCfg) to /binds.bin, atomically.
void bindsFwSave();
// Mark /binds.bin for a deferred save (the pressure fields 164..169): the write happens from cfgSaveTask() once
// the changes have been quiet for CFG_SAVE_QUIET_MS, like saveCfgSoon, so a slider drag is one flash write.
void bindsFwSaveSoon();
// Loop task (called from cfgSaveTask / cfgSaveFlush): write a pending deferred save (flush = now).
void bindsFwSaveTask(bool flush);

// rf_link.cpp, once per decoded input report of `slot` (raw = decoded 0x45 buttons): remember the raw state,
// apply the binds of the running type, hand the KEY / MOUSE state to kbm_fw, and return the buttons every mode
// must see.
uint32_t bindsFilter(uint8_t slot, uint32_t raw);

// op 0x3F: activate mapping profile `profile` of the running type (btnmap's profile model -- binds actions are
// per type and ride along), refresh the live map, buzz the profile number. False when out of range / no type.
bool bindsFwActivateProfile(uint8_t profile);

// op 0x3B: copy chunk idx of the serialized blob into out, return its length (0 = idx out of range).
uint8_t bindsFwReadChunk(uint8_t idx, uint8_t *out);
// op 0x3D: stage one chunk (idx 0 restarts). False on bad idx/length/order.
bool bindsFwStageChunk(uint8_t idx, const uint8_t *data, uint8_t len);
// op 0x3E: validate + apply + persist the staged blob. False when incomplete or invalid (current binds stay).
bool bindsFwStageCommit();

// Active mapping profile of the running type (0xFF when there is none) -- the last byte of the 0xB3 ack.
uint8_t bindsFwProfileByte();

// Fill f with the 0xB9 live-state frame (27 bytes): [0xB9][25][bindsLiveBody]. slot 0xFF = the controller in
// use (see webusb). Returns false when slot is out of range.
bool bindsFwLiveFrame(uint8_t slot, uint8_t *f);
// Fill f with the 0xB8 diagnostics frame: [0xB8][len][body]. Returns the frame length (0 = cap too small).
size_t bindsFwDiagFrame(uint8_t *f, size_t cap);

// Last raw buttons per slot (before binds), for the live view over WebUSB.
extern uint32_t g_rawButtons[NSLOT];

// Counters since boot for the 0xB8 diagnostics frame.
struct BindsDiag {
	uint32_t calls; // bindsFilter calls
	uint32_t lastRaw, lastOut; // buttons before / after binds, last call
	uint32_t rawSeen,
		outSeen; // every button bit ever seen before / after binds
	uint32_t nonZero; // calls whose KEY / MOUSE state was not empty
	BindsKbm lastNonZero; // that state, last time
};
extern BindsDiag g_bindsDiag;
