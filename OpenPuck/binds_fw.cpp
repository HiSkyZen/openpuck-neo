#include "binds_fw.h"
#include "config.h"
#include "bonds.h"
#include "btnmap.h"
#include "haptics.h"
#include "host_detect.h"
#include "kbm_fw.h"
#include "pressure.h"
#include "profset_fw.h"
#include "rf_link.h" // g_curSlot, g_connReplyMs, g_battery
#include "settings_journal.h"
#include "storage.h"
#include "triton.h"
#include "usb_mount.h" // g_usbMountCount
#include "wake_hid.h"
#include <Arduino.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <string.h>
using namespace Adafruit_LittleFS_Namespace;

uint32_t g_rawButtons[NSLOT];
BindsDiag g_bindsDiag;

// Serialize / stage buffers are static: loop task stack is small and the blob is ~1.4 KB.
static uint8_t s_io[BINDS_BLOB_BYTES];
static_assert(BINDS_BLOB_BYTES <= SJ_CAP_BINDS,
	      "binds files outgrew their journal slot");
static BindsStage s_stage;

// ---- persistence ----
static void pressureSyncFromFw()
{
	for (int m = 0; m < PRESS_MODES; m++)
		pressureCfgLoad(&g_pressCfg[m], (uint8_t)m,
				g_binds.pressure[m]);
}

// One full BindsCfg per profile number: a type's rules come from its active profile's copy, the macros (shared by
// the types, as the rules address them by index) from the running type's. g_binds is the live view of them.
static BindsCfg s_prof[BINDS_PROFILES];
static uint8_t s_liveFrom[BINDS_TYPES], s_macroFrom = 0xFF;
static bool s_profReady;
// profiles whose file is out of date (bit p)
static uint8_t s_dirty;
// the profile ops 0x3B / 0x3D / 0x3E address; 0xFF = the live view (an older panel)
static uint8_t s_xfer = 0xFF;

static const char *const BINDS_PATH[BINDS_PROFILES] = { BINDS_FILE,
							"/binds1.bin",
							"/binds2.bin" };
static const char *const BINDS_TMP_PATH[BINDS_PROFILES] = { BINDS_TMP,
							    "/binds1.bin.tmp",
							    "/binds2.bin.tmp" };

static uint8_t bindsActiveOf(uint8_t table)
{
	if (table < ET_COUNT)
		return g_profileActive[table];
	if (table == BINDS_JC2)
		return g_jc2Active;
	if (table == BINDS_XBSX)
		return g_xbsxActive;
	if (table == BINDS_GC)
		return g_gcActive;
	return 0;
}

static uint8_t bindsRunningTable()
{
	if (modeIsSw2(g_usbMode))
		return BINDS_JC2;
	if (modeIsGc(g_usbMode))
		return BINDS_GC;
	if (modeIsXboxGip(g_usbMode))
		return BINDS_XBSX;
	return g_etype;
}

static uint8_t bindsTableOfKind(uint8_t kind)
{
	if (kind < ET_COUNT)
		return kind;
	if (kind == BM_JC2)
		return BINDS_JC2;
	if (kind == BM_XBSX)
		return BINDS_XBSX;
	if (kind == BM_GC)
		return BINDS_GC;
	return 0xFF;
}

static void bindsRebuild(bool force)
{
	if (!s_profReady)
		return;
	bool changed = false;
	for (uint8_t t = 0; t < BINDS_TYPES; t++) {
		const uint8_t a = bindsActiveOf(t);
		if (a >= BINDS_PROFILES || (!force && a == s_liveFrom[t]))
			continue;
		memcpy(g_binds.rule[t], s_prof[a].rule[t],
		       sizeof g_binds.rule[t]);
		s_liveFrom[t] = a;
		changed = true;
	}
	const uint8_t rt = bindsRunningTable();
	const uint8_t m = rt < BINDS_TYPES ? bindsActiveOf(rt) : 0;
	if (m < BINDS_PROFILES && (force || m != s_macroFrom)) {
		memcpy(g_binds.macro, s_prof[m].macro, sizeof g_binds.macro);
		s_macroFrom = m;
		changed = true;
	}
	if (changed)
		bindsResetRuntime();
}

void bindsFwSync()
{
	bindsRebuild(false);
}

static bool s_savePending;
static uint32_t s_saveRequestedMs;

void bindsFwSaveSoon()
{
	s_dirty |= 1;
	s_savePending = true;
	s_saveRequestedMs = millis();
	// the pressure fields are per profile too (profset_fw.h)
	profsetCapture();
}

void bindsFwSaveTask(bool flush)
{
	if (!s_savePending)
		return;
	if (flush ||
	    (!ps5AudioStreaming() &&
	     (uint32_t)(millis() - s_saveRequestedMs) >= CFG_SAVE_QUIET_MS))
		bindsFwSave();
}

void bindsFwSave()
{
	s_savePending = false;
	for (int m = 0; m < PRESS_MODES; m++) {
		g_binds.pressure[m][0] = g_pressCfg[m].on;
		g_binds.pressure[m][1] = g_pressCfg[m].src;
		g_binds.pressure[m][2] = g_pressCfg[m].target;
	}
	if (!s_profReady) {
		s_dirty = 0;
		return;
	}
	for (uint8_t p = 0; p < BINDS_PROFILES; p++) {
		if (!(s_dirty & (1u << p)))
			continue;
		// every file carries the pressure setting in force, so binds.bin still has it for an older build
		memcpy(s_prof[p].pressure, g_binds.pressure,
		       sizeof g_binds.pressure);
		if (!bindsSerialize(s_prof[p], s_io, sizeof s_io))
			continue;
		// temp + verify + rename: a torn write can never replace a good file
		storageWriteFile(BINDS_PATH[p], BINDS_TMP_PATH[p], s_io,
				 BINDS_BLOB_BYTES);
	}
	s_dirty = 0;
}

static bool bindsReadFile(uint8_t p, BindsCfg &c)
{
	const int got = storageReadFile(BINDS_PATH[p], s_io, sizeof s_io);
	return bindsLoad(c, s_io, got > 0 ? (size_t)got : 0);
}

void bindsFwInit()
{
	// binds.bin is profile 1's (and what an older build reads); a puck from before the per-profile binds gets
	// profiles 2 and 3 as copies of it
	bindsReadFile(0, s_prof[0]);
	for (uint8_t p = 1; p < BINDS_PROFILES; p++)
		if (!bindsReadFile(p, s_prof[p])) {
			s_prof[p] = s_prof[0];
			s_dirty |= (uint8_t)(1u << p);
		}
	g_binds = s_prof[0];
	s_profReady = true;
	memset(s_liveFrom, 0xFF, sizeof s_liveFrom);
	s_macroFrom = 0xFF;
	bindsRebuild(true);
	bindsResetRuntime();
	pressureSyncFromFw();
	if (s_dirty)
		bindsFwSave();
}

bool bindsFwSelectXfer(uint8_t profile)
{
	if (profile != 0xFF && profile >= BINDS_PROFILES)
		return false;
	s_xfer = profile;
	return true;
}

bool bindsFwResetRules(uint8_t kind, uint8_t profile)
{
	const uint8_t t = bindsTableOfKind(kind);
	if (!s_profReady || t >= BINDS_TYPES || profile >= BINDS_PROFILES)
		return false;
	static BindsCfg blank;
	bindsInitDefaults(blank);
	memcpy(s_prof[profile].rule[t], blank.rule[t], sizeof blank.rule[t]);
	s_dirty |= (uint8_t)(1u << profile);
	bindsRebuild(true);
	bindsFwSave();
	return true;
}

bool bindsFwCopyRules(uint8_t kind, uint8_t from, uint8_t to)
{
	const uint8_t t = bindsTableOfKind(kind);
	if (!s_profReady || t >= BINDS_TYPES || from >= BINDS_PROFILES ||
	    to >= BINDS_PROFILES)
		return false;
	memcpy(s_prof[to].rule[t], s_prof[from].rule[t],
	       sizeof s_prof[to].rule[t]);
	s_dirty |= (uint8_t)(1u << to);
	bindsRebuild(true);
	bindsFwSave();
	return true;
}

// ---- per-report hook (rf_link.cpp) ----
uint32_t bindsFilter(uint8_t slot, uint32_t raw)
{
	if (slot >= NSLOT)
		return raw;
	g_rawButtons[slot] = raw;
	BindsKbm kbm;
	const uint8_t table = bindsRunningTable();
	const uint32_t out = bindsApply(slot, raw, table, millis(), &kbm);
	kbmFwSubmit(slot, kbm);
	g_bindsDiag.calls++;
	g_bindsDiag.lastRaw = raw;
	g_bindsDiag.lastOut = out;
	g_bindsDiag.rawSeen |= raw;
	g_bindsDiag.outSeen |= out;
	if (kbm.mods || kbm.buttons || kbm.wheel || kbm.keys[0]) {
		g_bindsDiag.nonZero++;
		g_bindsDiag.lastNonZero = kbm;
	}
	return out;
}

// ---- op 0x3F ----
uint8_t bindsFwProfileByte()
{
	if (modeIsXboxGip(g_usbMode))
		return g_xbsxActive;
	if (modeIsSw2(g_usbMode))
		return g_jc2Active;
	if (modeIsGc(g_usbMode))
		return g_gcActive;
	if (g_etype < ET_COUNT)
		return g_profileActive[g_etype];
	if (g_usbMode == MODE_LIZARD)
		return g_lizardActive;
	return 0xFF;
}

bool bindsFwActivateProfile(uint8_t profile)
{
	bool ok = false;
	if (modeIsXboxGip(g_usbMode)) {
		ok = btnmapSelect(BM_XBSX, profile);
		if (ok)
			applyActiveType();
	} else if (modeIsSw2(g_usbMode)) {
		ok = btnmapSelect(BM_JC2, profile);
		if (ok)
			applyActiveType();
	} else if (modeIsGc(g_usbMode)) {
		ok = btnmapSelect(BM_GC, profile);
		if (ok)
			applyActiveType();
	} else if (g_etype < ET_COUNT) {
		ok = btnmapSelect(g_etype, profile);
		if (ok)
			applyActiveType();
	} else if (g_usbMode == MODE_LIZARD) {
		ok = btnmapLizardSelect(profile);
	}
	if (!ok)
		return false;
	// confirm like the on-controller gesture does: the profile number as short buzzes
	int cs = (g_curSlot >= 0 && g_curSlot < NSLOT) ? g_curSlot : 0;
	hapticShortcutFeedback((uint8_t)cs, (uint8_t)(profile + 1), true);
	return true;
}

// ---- WebUSB chunk transfer (ops 0x3B / 0x3D / 0x3E) ----
uint8_t bindsFwReadChunk(uint8_t idx, uint8_t *out)
{
	if (s_xfer < BINDS_PROFILES) {
		memcpy(s_prof[s_xfer].pressure, g_binds.pressure,
		       sizeof g_binds.pressure);
		return bindsReadChunk(s_prof[s_xfer], idx, s_io, out);
	}
	return bindsReadChunk(g_binds, idx, s_io, out);
}

bool bindsFwStageChunk(uint8_t idx, const uint8_t *data, uint8_t len)
{
	return bindsStageChunk(s_stage, idx, data, len);
}

bool bindsFwStageCommit()
{
	BindsCfg t;
	if (!bindsStageCommit(s_stage, t))
		return false;
	if (s_xfer < BINDS_PROFILES) {
		// one profile's rules and macros; the pressure setting is the profile settings' (op 0x49)
		memcpy(s_prof[s_xfer].rule, t.rule, sizeof t.rule);
		memcpy(s_prof[s_xfer].macro, t.macro, sizeof t.macro);
		s_dirty |= (uint8_t)(1u << s_xfer);
		bindsRebuild(true);
		bindsFwSave();
		return true;
	}
	// the live view: each type's rules go to its active profile, the macros to the running type's
	for (uint8_t ty = 0; ty < BINDS_TYPES; ty++) {
		const uint8_t a = bindsActiveOf(ty);
		if (a >= BINDS_PROFILES)
			continue;
		memcpy(s_prof[a].rule[ty], t.rule[ty], sizeof t.rule[ty]);
		s_dirty |= (uint8_t)(1u << a);
	}
	const uint8_t rt = bindsRunningTable();
	const uint8_t m = rt < BINDS_TYPES ? bindsActiveOf(rt) : 0;
	if (m < BINDS_PROFILES) {
		memcpy(s_prof[m].macro, t.macro, sizeof t.macro);
		s_dirty |= (uint8_t)(1u << m);
	}
	g_binds = t;
	bindsResetRuntime();
	pressureSyncFromFw();
	profsetCapture();
	s_dirty |= 1;
	bindsRebuild(true);
	bindsFwSave();
	return true;
}

// ---- frames ----
// 0xFF = the controller in use. g_curSlot is only the slot the poll happens to be on and cycles through every
// linked one, so pick a linked slot with input in hand, else the first linked one.
static uint8_t pickLiveSlot(uint8_t slot)
{
	if (slot < NSLOT)
		return slot;
	slot = (g_curSlot >= 0 && g_curSlot < NSLOT) ? (uint8_t)g_curSlot : 0;
	bool found = false;
	for (uint8_t i = 0; i < NSLOT; i++) {
		if (!g_slot[i].used || !g_connReplyMs[i] ||
		    (millis() - g_connReplyMs[i]) >= 300u)
			continue;
		const PuckInput &p = g_in[i];
		const bool busy = g_rawButtons[i] || p.lt || p.rt ||
				  abs(p.lx) > 3000 || abs(p.ly) > 3000 ||
				  abs(p.rx) > 3000 || abs(p.ry) > 3000;
		if (!found || busy) {
			slot = i;
			found = true;
		}
		if (busy)
			break;
	}
	return slot;
}

bool bindsFwLiveFrame(uint8_t slot, uint8_t *f)
{
	slot = pickLiveSlot(slot);
	if (slot >= NSLOT)
		return false;
	const PuckInput &in = g_in[slot];
	const int16_t st[4] = { in.lx, in.ly, in.rx, in.ry };
	const uint8_t linked = (g_slot[slot].used && g_connReplyMs[slot] != 0 &&
				(millis() - g_connReplyMs[slot]) < 300u) ?
				       1 :
				       0;
	f[0] = 0xB9;
	f[1] = 25;
	bindsLiveBody(f + 2, g_rawButtons[slot], in.buttons, in.lt, in.rt, st,
		      bindsFwProfileByte(), slot, g_etype, linked,
		      g_battery[slot], g_batteryState[slot], kbmFwHostByte());
	return true;
}

// 0xB8 diagnostics body: [ver][mode][etype][profile][hostKind][hostWhy][hostSetting][flags][mountCount]
//   [calls u32][lastRaw u32][lastOut u32][nonZero u32][lastNonZero: mods, keys[6], buttons, wheel]
//   [rawSeen u32][outSeen u32]
#define BINDS_DIAG_BODY 45u
size_t bindsFwDiagFrame(uint8_t *f, size_t cap)
{
	if (cap < 2 + BINDS_DIAG_BODY)
		return 0;
	uint8_t *q = f;
	*q++ = 0xB8;
	*q++ = BINDS_DIAG_BODY;
	*q++ = 1; // layout version
	*q++ = g_usbMode;
	*q++ = g_etype;
	*q++ = bindsFwProfileByte();
	*q++ = hostKind();
	*q++ = hostWhy();
	*q++ = hostSetting();
	*q++ = (uint8_t)((kbmFwKeyboardMounted() ? 1 : 0) |
			 (wakeHidPresent() ? 4 : 0) | (wakeHidReady() ? 8 : 0));
	*q++ = g_usbMountCount;
	const uint32_t v32[6] = { g_bindsDiag.calls,   g_bindsDiag.lastRaw,
				  g_bindsDiag.lastOut, g_bindsDiag.nonZero,
				  g_bindsDiag.rawSeen, g_bindsDiag.outSeen };
	for (int k = 0; k < 6; k++) {
		*q++ = (uint8_t)v32[k];
		*q++ = (uint8_t)(v32[k] >> 8);
		*q++ = (uint8_t)(v32[k] >> 16);
		*q++ = (uint8_t)(v32[k] >> 24);
	}
	*q++ = g_bindsDiag.lastNonZero.mods;
	for (int k = 0; k < BINDS_KEYS_MAX; k++)
		*q++ = g_bindsDiag.lastNonZero.keys[k];
	*q++ = g_bindsDiag.lastNonZero.buttons;
	*q++ = (uint8_t)g_bindsDiag.lastNonZero.wheel;
	return (size_t)(q - f);
}
