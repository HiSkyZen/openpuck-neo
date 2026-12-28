#include "profset_fw.h"
#include "binds.h"
#include "binds_fw.h"
#include "btnmap.h"
#include "config.h"
#include "gc_octagon_fw.h"
#include "haptics.h"
#include "impulse_tone_fw.h"
#include "pressure.h"
#include "settings_journal.h"
#include "storage.h"
#include <Arduino.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <string.h>
using namespace Adafruit_LittleFS_Namespace;

#define PROFSET_PATH "/profset.bin"
#define PROFSET_TMP "/profset.tmp"

ProfSetRec g_profset[PS_KINDS][PS_PROFILES];
static_assert(PS_RUMBLE2_MIN * 2 == RUMBLE_SCALE_MIN &&
		      PS_RUMBLE2_MAX * 2 == RUMBLE_SCALE_MAX,
	      "PSF_RUMBLE2 holds the grip strength in halves");

static bool s_ready;
// the profile whose record each kind's own settings hold, and the record the single settings hold (0xFF = none
// yet, so the next sync loads it)
static uint8_t s_kindLoaded[PS_KINDS];
static uint8_t s_sharedKind = 0xFF, s_sharedProf = 0xFF;
static bool s_savePending;
static uint32_t s_saveRequestedMs;
static uint8_t s_io[PROFSET_FILE_BYTES];
static_assert(PROFSET_FILE_BYTES <= SJ_CAP_PROFSET,
	      "profset.bin outgrew its journal slot");

static uint8_t psActive(uint8_t kind)
{
	if (kind < ET_COUNT)
		return g_profileActive[kind];
	if (kind == PS_LIZARD)
		return g_lizardActive;
	if (kind == PS_XBSX)
		return g_xbsxActive;
	if (kind == PS_GC)
		return g_gcActive;
	return g_jc2Active;
}

static uint8_t psSharedKind()
{
	// Steam mode's desktop fallback (Steam closed) is Lizard's trackpad mouse, so it takes the Lizard profile
	if (g_usbMode == MODE_LIZARD || g_usbMode == MODE_STEAM)
		return PS_LIZARD;
	if (modeIsSw2(g_usbMode))
		return PS_JC2;
	if (modeIsGc(g_usbMode))
		return PS_GC;
	if (modeIsXboxGip(g_usbMode))
		return PS_XBSX;
	return g_etype < ET_COUNT ? g_etype : ET_XBOX;
}

// the per-kind feedback settings (PSF_PAD_HAP on), both ways: load = record -> settings
static void psFeedback(uint8_t kind, ProfSetRec &r, bool load)
{
#define PS_X(setting, field)                             \
	do {                                             \
		if (load)                                \
			(setting) = r.v[field];          \
		else                                     \
			r.v[field] = (uint8_t)(setting); \
	} while (0)
	if (kind < ET_COUNT) {
		TypeCfg &t = g_type[kind];
		PS_X(t.padHaptics, PSF_PAD_HAP);
		PS_X(t.ledBright, PSF_LED);
		PS_X(t.rumble, PSF_RUMBLE);
		if (load)
			g_typeRumbleScale[kind] =
				(uint16_t)(r.v[PSF_RUMBLE2] * 2u);
		else
			r.v[PSF_RUMBLE2] =
				(uint8_t)(g_typeRumbleScale[kind] / 2);
		for (uint8_t h = 0; h < HAP_COUNT; h++)
			if (kTypeHaptic[h].types & (1u << kind))
				PS_X(g_typeHaptic[h][kind], PSF_HAP + h);
	}
	if (kind == ET_DS5) {
		PS_X(g_audioHaptics, PSF_AUD_HAP);
		PS_X(g_audioHapticGain, PSF_AUD_GAIN);
		if (load)
			g_audioSpeaker = (uint16_t)(r.v[PSF_SPK2] * 2u);
		else
			r.v[PSF_SPK2] = (uint8_t)(g_audioSpeaker / 2);
		PS_X(g_audioSpeakerOut, PSF_SPK_OUT);
	}
	if (kind == ET_SWITCH) {
		PS_X(g_swGyroLegacy, PSF_SW_GYRO);
		if (load)
			g_hdPadScale = (uint16_t)(r.v[PSF_HD_PAD2] * 2u);
		else
			r.v[PSF_HD_PAD2] = (uint8_t)(g_hdPadScale / 2);
	}
	if (kind == PS_JC2) {
		PS_X(g_jc2Set[J2_PAD_HAPTICS], PSF_PAD_HAP);
		PS_X(g_jc2Set[J2_LED], PSF_LED);
		PS_X(g_jc2Set[J2_RUMBLE], PSF_RUMBLE);
		PS_X(g_jc2Set[J2_RUMBLE_SCALE2], PSF_RUMBLE2);
		for (uint8_t h = 0; h < HAP_COUNT; h++)
			if (kTypeHaptic[h].types & (1u << ET_SWITCH))
				PS_X(g_jc2Set[J2_HAP + h], PSF_HAP + h);
		PS_X(g_jc2Set[J2_HD_PAD2], PSF_HD_PAD2);
	}
	if (kind == PS_LIZARD) {
		PS_X(g_lizardHaptic[LZH_MODE], PSF_PAD_HAP);
		PS_X(g_lizardHaptic[LZH_CLICK], PSF_HAP + HAP_CLICK);
		PS_X(g_lizardHaptic[LZH_TICK], PSF_HAP + HAP_TICK);
		PS_X(g_lizardHaptic[LZH_TICKGAIN], PSF_HAP + HAP_TICKGAIN);
	}
#undef PS_X
}

// a kind's own copies: the gyro gate, the digital trigger, the pressure mode it drives and the feedback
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
	ProfSetRec fb = r;
	psFeedback(kind, fb, true);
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
	psFeedback(kind, r, false);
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

// the single settings: triggers, dampening, deadzones, the gyro mouse when the kind is Lizard, and the trackpad
// mouse (one for Xbox 360 and Lizard mode) when it is either
static void psLoadShared(uint8_t kind, const ProfSetRec &r)
{
	if (kind == ET_XBOX || kind == PS_LIZARD) {
		g_mDiv = r.v[PSF_M_DIV];
		g_mFric = r.v[PSF_M_FRIC];
	}
	if (kind == ET_XBOX)
		g_padScroll = r.v[PSF_X_SCROLL];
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
	if (kind == ET_XBOX || kind == PS_LIZARD) {
		r.v[PSF_M_DIV] = (uint8_t)(g_mDiv > 255 ? 255 : g_mDiv);
		r.v[PSF_M_FRIC] = (uint8_t)g_mFric;
	}
	if (kind == ET_XBOX)
		r.v[PSF_X_SCROLL] = g_padScroll;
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
	uint8_t fields = 0;
	// the journal's copy when it holds one (settings_journal.h), else LittleFS
	int got = storageReadFile(PROFSET_PATH, s_io, sizeof s_io);
	if (got > 0 && profsetLoad(g_profset, s_io, (size_t)got, &fields) &&
	    fields < PSF_COUNT) {
		// a file from before the feedback block: every profile takes the feedback in force now, as each kind
		// had one copy of it for all its profiles; fields >= PSF_EXT_NATIVE keep their fresh defaults.
		const uint8_t fbEnd = PSF_EXT_NATIVE;
		if (fields < fbEnd) {
			for (uint8_t k = 0; k < PS_KINDS; k++) {
				if (k == PS_XBSX || k == PS_GC)
					continue;
				for (uint8_t p = 0; p < PS_PROFILES; p++) {
					ProfSetRec &r = g_profset[k][p],
						   now = r;
					psStoreShared(k, now);
					psStoreKind(k, now);
					for (uint8_t i = fields < PSF_FEEDBACK ?
								 PSF_FEEDBACK :
								 fields;
					     i < fbEnd; i++)
						r.v[i] = now.v[i];
					profsetSanitize(k, &r);
				}
			}
		}
		psSave();
	} else if (got <= 0 || !fields) {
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

void profsetApplyLive()
{
	if (!s_ready)
		return;
	if (modeIsXboxGip(g_usbMode) && g_xbsxActive < PS_PROFILES) {
		const ProfSetRec &r = g_profset[PS_XBSX][g_xbsxActive];
		g_padHaptics = r.v[PSF_PAD_HAP];
		g_ledBright = r.v[PSF_LED];
		g_rumble = r.v[PSF_RUMBLE];
		g_rumbleScale = (uint16_t)r.v[PSF_RUMBLE2] * 2u;
		g_padClick = r.v[PSF_HAP + HAP_CLICK];
		g_padTick = r.v[PSF_HAP + HAP_TICK];
		g_padTickGain = r.v[PSF_HAP + HAP_TICKGAIN];
		g_trigHaptics = r.v[PSF_HAP + HAP_TRIG];
		g_impulseGain = r.v[PSF_IMP_GAIN];
		g_dpadClick = r.v[PSF_HAP + HAP_DPAD];
		g_gyroGate = r.v[PSF_GATE];
		g_extNative = r.v[PSF_EXT_NATIVE];
		for (uint8_t i = 0; i < 4; i++)
			g_extBack[i] = r.v[PSF_EXT_BACK_L4 + i];
		g_extPad[0] = r.v[PSF_EXT_PAD_L];
		g_extPad[1] = r.v[PSF_EXT_PAD_R];
	} else if (modeIsGc(g_usbMode) && g_gcActive < PS_PROFILES) {
		// the GameCube modes run their own feedback record, as the Xbox Series X modes do
		const ProfSetRec &r = g_profset[PS_GC][g_gcActive];
		g_padHaptics = r.v[PSF_PAD_HAP];
		g_ledBright = r.v[PSF_LED];
		g_rumble = r.v[PSF_RUMBLE];
		g_rumbleScale = (uint16_t)r.v[PSF_RUMBLE2] * 2u;
		g_hapticLimitKnee = r.v[PSF_HAP + HAP_KNEE];
		g_hapticLift = r.v[PSF_HAP + HAP_LIFT];
		g_padClick = r.v[PSF_HAP + HAP_CLICK];
		g_padTick = r.v[PSF_HAP + HAP_TICK];
		g_padTickGain = r.v[PSF_HAP + HAP_TICKGAIN];
		g_dpadClick = r.v[PSF_HAP + HAP_DPAD];
		g_gyroGate = r.v[PSF_GATE];
		gcOctConfigure(&r.v[PSF_GO_M], &r.v[PSF_GO_C]);
	} else if (g_etype == ET_DS5 && g_profileActive[ET_DS5] < PS_PROFILES) {
		const ProfSetRec &r =
			g_profset[ET_DS5][g_profileActive[ET_DS5]];
		g_extNative = r.v[PSF_EXT_NATIVE];
		for (uint8_t i = 0; i < 4; i++)
			g_extBack[i] = r.v[PSF_EXT_BACK_L4 + i];
		g_extPad[0] = r.v[PSF_EXT_PAD_L];
		g_extPad[1] = r.v[PSF_EXT_PAD_R];
	}
}

uint8_t profsetGcTrigClick()
{
	if (!s_ready || g_gcActive >= PS_PROFILES)
		return 1;
	return g_profset[PS_GC][g_gcActive].v[PSF_DT_CLICK] ? 1 : 0;
}

bool profsetDigTrig(uint8_t out[3])
{
	if (!s_ready)
		return false;
	const uint8_t k = psSharedKind();
	if (k == PS_LIZARD || k == PS_JC2 || k == PS_GC || k == ET_SWITCH ||
	    g_etype >= ET_COUNT)
		return false;
	const uint8_t a = psActive(k);
	if (a >= PS_PROFILES)
		return false;
	const ProfSetRec &r = g_profset[k][a];
	out[0] = r.v[PSF_DT_ON];
	out[1] = r.v[PSF_DT_CLICK];
	out[2] = r.v[PSF_DT_PCT];
	return true;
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
	if (kind == PS_XBSX)
		impToneReset(profile);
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
	if (kind == PS_XBSX)
		impToneCopy(from, to);
	psChanged(kind, to);
	return true;
}

size_t profsetDumpKind(uint8_t kind, uint8_t *out)
{
	if (!s_ready || kind >= PS_KINDS)
		return 0;
	return profsetDump(kind, psActive(kind), g_profset, out);
}
