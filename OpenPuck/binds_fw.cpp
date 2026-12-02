#include "binds_fw.h"
#include "config.h"
#include "bonds.h"
#include "btnmap.h"
#include "haptics.h"
#include "host_detect.h"
#include "kbm_fw.h"
#include "pressure.h"
#include "rf_link.h" // g_curSlot, g_connReplyMs, g_battery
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
static BindsStage s_stage;

// ---- persistence ----
static void pressureSyncFromFw()
{
	for (int m = 0; m < PRESS_MODES; m++)
		pressureCfgLoad(&g_pressCfg[m], (uint8_t)m,
				g_binds.pressure[m]);
}

static bool s_savePending;
static uint32_t s_saveRequestedMs;

void bindsFwSaveSoon()
{
	s_savePending = true;
	s_saveRequestedMs = millis();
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
	if (!bindsSerialize(g_binds, s_io, sizeof s_io))
		return;
	// temp + verify + rename: a torn write can never replace a good binds.bin
	storageWriteFile(BINDS_FILE, BINDS_TMP, s_io, BINDS_BLOB_BYTES);
}

void bindsFwInit()
{
	int got = 0;
	File f(InternalFS);
	if (f.open(BINDS_FILE, FILE_O_READ)) {
		got = f.read(s_io, sizeof s_io);
		f.close();
	}
	bindsLoad(g_binds, s_io, got > 0 ? (size_t)got : 0);
	bindsResetRuntime();
	pressureSyncFromFw();
}

// ---- per-report hook (rf_link.cpp) ----
uint32_t bindsFilter(uint8_t slot, uint32_t raw)
{
	if (slot >= NSLOT)
		return raw;
	g_rawButtons[slot] = raw;
	BindsKbm kbm;
	// Joy-Con 2 mode is the Switch type to the rest of the firmware, but has binds of its own
	const uint8_t table = g_usbMode == MODE_SW_JC2 ? BINDS_JC2 : g_etype;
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
	if (g_etype < ET_COUNT)
		return g_profileActive[g_etype];
	if (g_usbMode == MODE_LIZARD)
		return g_lizardActive;
	return 0xFF;
}

bool bindsFwActivateProfile(uint8_t profile)
{
	bool ok = false;
	if (g_etype < ET_COUNT) {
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
	g_binds = t;
	bindsResetRuntime();
	pressureSyncFromFw();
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
