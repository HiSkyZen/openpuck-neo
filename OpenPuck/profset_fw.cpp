#include "profset_fw.h"
#include "binds.h"
#include "binds_fw.h"
#include "btnmap.h"
#include "config.h"
#include "pressure.h"
#include "storage.h"
#include <Arduino.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <string.h>
using namespace Adafruit_LittleFS_Namespace;

#define PROFSET_PATH "/profset.bin"
#define PROFSET_TMP "/profset.tmp"

ProfSetRec g_profset[PS_KINDS][PS_PROFILES];

static bool s_ready;
// the profile whose record each kind's own settings hold, and the record the single settings hold (0xFF = none
// yet, so the next sync loads it)
static uint8_t s_kindLoaded[PS_KINDS];
static uint8_t s_sharedKind = 0xFF, s_sharedProf = 0xFF;
static bool s_savePending;
static uint32_t s_saveRequestedMs;
static uint8_t s_io[PROFSET_FILE_BYTES];

static uint8_t psActive(uint8_t kind)
{
	if (kind < ET_COUNT)
		return g_profileActive[kind];
	return kind == PS_LIZARD ? g_lizardActive : g_jc2Active;
}

static uint8_t psSharedKind()
{
	if (g_usbMode == MODE_LIZARD)
		return PS_LIZARD;
	if (g_usbMode == MODE_SW_JC2)
		return PS_JC2;
	return g_etype < ET_COUNT ? g_etype : ET_XBOX;
}

// a kind's own copies: the gyro gate, the digital trigger and the pressure mode it drives
static void psLoadKind(uint8_t kind, const ProfSetRec &r)
{
	if (kind < ET_COUNT)
		g_gyroGateCfg[kind] = r.v[PSF_GATE];
	if (kind == PS_JC2) {
		g_jc2Set[J2_GYRO_GATE] = r.v[PSF_GATE];
		g_jc2Set[J2_DTRIG_CLICK] = r.v[PSF_DT_CLICK];
		g_jc2Set[J2_DTRIG_PCT] = r.v[PSF_DT_PCT];
	}
	if (kind == ET_SWITCH) {
		g_swDigTrig[0] = r.v[PSF_DT_CLICK];
		g_swDigTrig[1] = r.v[PSF_DT_PCT];
	}
	const uint8_t m = profsetPressMode(kind);
	if (m < PRESS_MODES) {
		pressureCfgLoad(&g_pressCfg[m], m, &r.v[PSF_PRESS_ON]);
		// the binds blob (op 0x3B) is an older panel's readback of these
		g_binds.pressure[m][0] = g_pressCfg[m].on;
		g_binds.pressure[m][1] = g_pressCfg[m].src;
		g_binds.pressure[m][2] = g_pressCfg[m].target;
	}
}

static void psStoreKind(uint8_t kind, ProfSetRec &r)
{
	if (kind < ET_COUNT)
		r.v[PSF_GATE] = g_gyroGateCfg[kind];
	if (kind == PS_JC2) {
		r.v[PSF_GATE] = g_jc2Set[J2_GYRO_GATE];
		r.v[PSF_DT_CLICK] = g_jc2Set[J2_DTRIG_CLICK];
		r.v[PSF_DT_PCT] = g_jc2Set[J2_DTRIG_PCT];
	}
	if (kind == ET_SWITCH) {
		r.v[PSF_DT_CLICK] = g_swDigTrig[0];
		r.v[PSF_DT_PCT] = g_swDigTrig[1];
	}
	const uint8_t m = profsetPressMode(kind);
	if (m < PRESS_MODES) {
		r.v[PSF_PRESS_ON] = g_pressCfg[m].on;
		r.v[PSF_PRESS_SRC] = g_pressCfg[m].src;
		r.v[PSF_PRESS_TGT] = g_pressCfg[m].target;
	}
}

// the single settings: triggers, dampening, deadzones, and the gyro mouse when the kind is Lizard
static void psLoadShared(uint8_t kind, const ProfSetRec &r)
{
	g_trigInner = r.v[PSF_TRIG_IN];
	g_trigOuter = r.v[PSF_TRIG_OUT];
	g_gyroDampBtns = r.v[PSF_DAMP_BTNS];
	g_gyroDampPct = r.v[PSF_DAMP_PCT];
	g_gyroDampHold = r.v[PSF_DAMP_HOLD];
	g_stickDz[0] = r.v[PSF_DZ_L];
	g_stickDz[1] = r.v[PSF_DZ_R];
	g_stickDzOuter[0] = r.v[PSF_DZO_L];
	g_stickDzOuter[1] = r.v[PSF_DZO_R];
	if (kind == PS_LIZARD) {
		g_lzGyroFlags = r.v[PSF_LZ_FLAGS];
		g_lzGyroDots = r.v[PSF_LZ_DOTS];
		g_lzGyroSens = r.v[PSF_LZ_SENS];
		g_lzGyroMix = r.v[PSF_LZ_MIX];
		g_lzGyroDz = r.v[PSF_LZ_DZ];
		g_lzGyroPrec = r.v[PSF_LZ_PREC];
	}
}

static void psStoreShared(uint8_t kind, ProfSetRec &r)
{
	r.v[PSF_TRIG_IN] = g_trigInner;
	r.v[PSF_TRIG_OUT] = g_trigOuter;
	r.v[PSF_DAMP_BTNS] = g_gyroDampBtns;
	r.v[PSF_DAMP_PCT] = g_gyroDampPct;
	r.v[PSF_DAMP_HOLD] = g_gyroDampHold;
	r.v[PSF_DZ_L] = g_stickDz[0];
	r.v[PSF_DZ_R] = g_stickDz[1];
	r.v[PSF_DZO_L] = g_stickDzOuter[0];
	r.v[PSF_DZO_R] = g_stickDzOuter[1];
	if (kind == PS_LIZARD) {
		r.v[PSF_LZ_FLAGS] = g_lzGyroFlags;
		r.v[PSF_LZ_DOTS] = g_lzGyroDots;
		r.v[PSF_LZ_SENS] = g_lzGyroSens;
		r.v[PSF_LZ_MIX] = g_lzGyroMix;
		r.v[PSF_LZ_DZ] = g_lzGyroDz;
		r.v[PSF_LZ_PREC] = g_lzGyroPrec;
	}
}

static void psSaveSoon()
{
	s_savePending = true;
	s_saveRequestedMs = millis();
}

static void psSave()
{
	s_savePending = false;
	const size_t n = profsetSerialize(g_profset, s_io, sizeof s_io);
	if (n)
		storageWriteFile(PROFSET_PATH, PROFSET_TMP, s_io, n);
}

void profsetSaveTask(bool flush)
{
	if (!s_savePending)
		return;
	if (flush ||
	    (!ps5AudioStreaming() &&
	     (uint32_t)(millis() - s_saveRequestedMs) >= CFG_SAVE_QUIET_MS))
		psSave();
}

void profsetInit()
{
	int got = 0;
	File f(InternalFS);
	if (f.open(PROFSET_PATH, FILE_O_READ)) {
		got = f.read(s_io, sizeof s_io);
		f.close();
	}
	if (got <= 0 || !profsetLoad(g_profset, s_io, (size_t)got)) {
		// first boot with per-profile settings: every profile of a kind takes the settings in force now. The
		// single settings were one for all, so each kind gets the same copy of them.
		for (uint8_t k = 0; k < PS_KINDS; k++)
			for (uint8_t p = 0; p < PS_PROFILES; p++) {
				ProfSetRec &r = g_profset[k][p];
				profsetDefaults(k, &r);
				psStoreShared(PS_LIZARD, r);
				psStoreKind(k, r);
				profsetSanitize(k, &r);
			}
		psSave();
	}
	memset(s_kindLoaded, 0xFF, sizeof s_kindLoaded);
	s_sharedKind = s_sharedProf = 0xFF;
	s_ready = true;
}

void profsetSync()
{
	if (!s_ready)
		return;
	for (uint8_t k = 0; k < PS_KINDS; k++) {
		const uint8_t a = psActive(k);
		if (a >= PS_PROFILES || a == s_kindLoaded[k])
			continue;
		psLoadKind(k, g_profset[k][a]);
		s_kindLoaded[k] = a;
	}
	const uint8_t sk = psSharedKind(), sp = psActive(sk);
	if (sp < PS_PROFILES && (sk != s_sharedKind || sp != s_sharedProf)) {
		psLoadShared(sk, g_profset[sk][sp]);
		s_sharedKind = sk;
		s_sharedProf = sp;
	}
}

void profsetCapture()
{
	if (!s_ready)
		return;
	bool changed = false;
	for (uint8_t k = 0; k < PS_KINDS; k++) {
		if (s_kindLoaded[k] >= PS_PROFILES)
			continue;
		ProfSetRec &r = g_profset[k][s_kindLoaded[k]];
		const ProfSetRec was = r;
		psStoreKind(k, r);
		changed |= memcmp(&was, &r, sizeof r) != 0;
	}
	if (s_sharedKind < PS_KINDS && s_sharedProf < PS_PROFILES) {
		ProfSetRec &r = g_profset[s_sharedKind][s_sharedProf];
		const ProfSetRec was = r;
		psStoreShared(s_sharedKind, r);
		changed |= memcmp(&was, &r, sizeof r) != 0;
	}
	if (changed)
		psSaveSoon();
}

// after a record changed: the live settings reload from it if it is in force, then cfg.bin follows them
static void psChanged(uint8_t kind, uint8_t profile)
{
	if (profile == s_kindLoaded[kind])
		s_kindLoaded[kind] = 0xFF;
	if (kind == s_sharedKind && profile == s_sharedProf)
		s_sharedKind = 0xFF;
	applyActiveType();
	saveCfgSoon();
	if (profsetPressMode(kind) != 0xFF)
		bindsFwSaveSoon();
	psSaveSoon();
}

bool profsetSetField(uint8_t kind, uint8_t profile, uint8_t id, uint8_t v)
{
	if (!s_ready || kind >= PS_KINDS || profile >= PS_PROFILES)
		return false;
	profsetCapture();
	ProfSetRec &r = g_profset[kind][profile];
	if (!profsetFieldValid(kind, id, v, r))
		return false;
	r.v[id] = v;
	psChanged(kind, profile);
	return true;
}

bool profsetReset(uint8_t kind, uint8_t profile)
{
	if (!s_ready || kind >= PS_KINDS || profile >= PS_PROFILES)
		return false;
	profsetCapture();
	profsetDefaults(kind, &g_profset[kind][profile]);
	psChanged(kind, profile);
	return true;
}

bool profsetCopy(uint8_t kind, uint8_t from, uint8_t to)
{
	if (!s_ready || kind >= PS_KINDS || from >= PS_PROFILES ||
	    to >= PS_PROFILES)
		return false;
	profsetCapture();
	g_profset[kind][to] = g_profset[kind][from];
	psChanged(kind, to);
	return true;
}

size_t profsetDumpKind(uint8_t kind, uint8_t *out)
{
	if (!s_ready || kind >= PS_KINDS)
		return 0;
	profsetCapture();
	return profsetDump(kind, psActive(kind), g_profset, out);
}
