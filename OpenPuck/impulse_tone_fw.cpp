#include "impulse_tone_fw.h"
#include "btnmap.h"
#include "config.h"
#include "profset_fw.h"
#include "settings_journal.h"
#include "storage.h"
#include <Arduino.h>
#include <string.h>

#define IMT_PATH "/imptone.bin"
#define IMT_TMP "/imptone.tmp"
static_assert(IMT_PROFILES == PS_PROFILES, "one record per mapping profile");
static_assert(IMT_FILE_BYTES <= SJ_CAP_IMPTONE,
	      "imptone.bin outgrew its journal slot");

static ImpToneCfg s_rec[IMT_PROFILES];
static bool s_savePending;
static uint32_t s_saveRequestedMs;

static void imtSaveSoon()
{
	s_savePending = true;
	s_saveRequestedMs = millis();
}

static void imtSave()
{
	uint8_t b[IMT_FILE_BYTES];
	s_savePending = false;
	impToneSerialize(s_rec, b);
	storageWriteFile(IMT_PATH, IMT_TMP, b, sizeof b);
}

void impToneInit()
{
	uint8_t b[IMT_FILE_BYTES];
	const int got = storageReadFile(IMT_PATH, b, sizeof b);
	if (got > 0 && impToneLoad(s_rec, b, (size_t)got))
		return;
	for (uint8_t p = 0; p < IMT_PROFILES; p++) {
		impToneDefaults(&s_rec[p]);
		s_rec[p].level = impToneLevelFromGain(
			g_profset[PS_XBSX][p].v[PSF_IMP_GAIN]);
	}
	// now, so a later change of the impulse strength, which is the grips' alone from here on, is not taken again
	imtSave();
}

const ImpToneCfg &impToneLive()
{
	return s_rec[g_xbsxActive < IMT_PROFILES ? g_xbsxActive : 0];
}

bool impToneSet(uint8_t profile, const uint8_t rec[IMT_LEN])
{
	ImpToneCfg c;
	memcpy(&c, rec, IMT_LEN);
	if (profile >= IMT_PROFILES || !impToneValid(c))
		return false;
	s_rec[profile] = c;
	imtSaveSoon();
	return true;
}

void impToneReset(uint8_t profile)
{
	if (profile >= IMT_PROFILES)
		return;
	impToneDefaults(&s_rec[profile]);
	imtSaveSoon();
}

void impToneCopy(uint8_t from, uint8_t to)
{
	if (from >= IMT_PROFILES || to >= IMT_PROFILES)
		return;
	s_rec[to] = s_rec[from];
	imtSaveSoon();
}

void impToneDump(uint8_t out[IMT_DUMP_LEN])
{
	out[0] = 1;
	out[1] = IMT_PROFILES;
	out[2] = IMT_LEN;
	out[3] = g_xbsxActive;
	memcpy(out + 4, s_rec, sizeof s_rec);
}

void impToneSaveTask(bool flush)
{
	if (s_savePending &&
	    (flush ||
	     (!ps5AudioStreaming() &&
	      (uint32_t)(millis() - s_saveRequestedMs) >= CFG_SAVE_QUIET_MS)))
		imtSave();
}
