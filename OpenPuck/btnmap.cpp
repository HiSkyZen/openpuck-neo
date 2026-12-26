#include "btnmap.h"
#include "config.h" // ps5AudioStreaming()
#include "settings_journal.h"
#include "storage.h"
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
#include <string.h>
using namespace Adafruit_LittleFS_Namespace;

#define BM_FILE "/btnmap.bin"
#define BM_TMP "/btnmap.tmp"
#define BM_MAGIC 0x42
#define BM_VERSION 7
// [magic][version][types][profiles][sources], then per type [active] and its profiles [target x sources][pad x2],
// then (version 2) the gesture [enabled][prev][next], then (version 3) the active Lizard profile, then (version 4)
// the Joy-Con 2 [active] and profiles in the per-type layout, then (version 5) the gesture's [modifier][pulse],
// then (version 6) the Xbox Series X [active] and profiles in the per-type layout, then (version 7) the GameCube
// [active] and profiles in the per-type layout.
// Older versions read with the defaults for what they lack.
#define BM_HDR 5
#define BM_PROFILE_BYTES (RS_COUNT + 2)
#define BM_LEN_V1 (BM_HDR + ET_COUNT * (1 + BM_PROFILES * BM_PROFILE_BYTES))
#define BM_LEN_V2 (BM_LEN_V1 + 3)
#define BM_LEN_V3 (BM_LEN_V2 + 1)
#define BM_LEN_V4 (BM_LEN_V3 + 1 + BM_PROFILES * BM_PROFILE_BYTES)
#define BM_LEN_V5 (BM_LEN_V4 + 2)
#define BM_LEN_V6 (BM_LEN_V5 + 1 + BM_PROFILES * BM_PROFILE_BYTES)
#define BM_LEN (BM_LEN_V6 + 1 + BM_PROFILES * BM_PROFILE_BYTES)
static_assert(BM_LEN_V6 == 485 && BM_LEN == 564, "btnmap.bin v6 / v7 sizes");
static_assert(BM_LEN <= SJ_CAP_BTNMAP, "btnmap.bin outgrew its journal slot");
static_assert(BM_PROFILES == LZ_PROFILES,
	      "Lizard keeps as many profiles as the emulated types");
// how long a profile change made on the controller waits for the next one before it is written
#define BM_GESTURE_SAVE_MS 3000
// a button that is held 40 ms while the modifier is held switches the profile once
#define BM_GESTURE_HOLD_MS 40

MapProfile g_profile[ET_COUNT][BM_PROFILES];
uint8_t g_profileActive[ET_COUNT];
uint8_t g_lizardActive;
MapProfile g_jc2Profile[BM_PROFILES];
uint8_t g_jc2Active;
MapProfile g_xbsxProfile[BM_PROFILES];
uint8_t g_xbsxActive;
MapProfile g_gcProfile[BM_PROFILES];
uint8_t g_gcActive;

ProfileGesture g_gesture = { 1, RS_LB, RS_RB };
uint32_t g_gestureMask;
// the profile switch's own modifier and confirmation pulse (btnmap.h); a file from before version 5 leaves the
// modifier GESTURE_MOD_FOLLOW, the Mode shortcuts' one it used until then, until the panel sets it
uint8_t g_gestureMod = GESTURE_MOD_FOLLOW, g_gesturePulse = 1;
// parked by the profile switch below (triton.h: shortcutHostButtonsParked masks them from the host)
uint32_t g_paddlePark[NSLOT];

static bool g_bmReady, g_bmDirty, g_bmArmed;
static uint32_t g_bmHoldMs, g_bmArmedAt;

// The Xbox types take a paddle target as an absolute button; the others apply the swap to it.
static bool bmPaddlesFollowSwap(uint8_t et)
{
	return et != ET_XBOX && et != BM_XBSX;
}

MapProfile &btnmapActive(uint8_t et)
{
	return g_profile[et][g_profileActive[et]];
}

// one profile of an emulated type, Joy-Con 2 or Xbox Series X; callers check the range first (bmValid)
static MapProfile &bmProfile(uint8_t et, uint8_t profile)
{
	if (et == BM_JC2)
		return g_jc2Profile[profile];
	if (et == BM_XBSX)
		return g_xbsxProfile[profile];
	if (et == BM_GC)
		return g_gcProfile[profile];
	return g_profile[et][profile];
}

static uint8_t &bmActiveOf(uint8_t et)
{
	if (et == BM_JC2)
		return g_jc2Active;
	if (et == BM_XBSX)
		return g_xbsxActive;
	if (et == BM_GC)
		return g_gcActive;
	return g_profileActive[et];
}

// Joy-Con 2 and GameCube have the Switch's trackpad settings; Xbox Series X has Xbox's
static uint8_t bmPadType(uint8_t et)
{
	if (et == BM_JC2 || et == BM_GC)
		return ET_SWITCH;
	if (et == BM_XBSX)
		return ET_XBOX;
	return et;
}

uint8_t btnmapRunningKind()
{
	if (modeIsSw2(g_usbMode))
		return BM_JC2;
	if (modeIsGc(g_usbMode))
		return BM_GC;
	if (modeIsXboxGip(g_usbMode))
		return BM_XBSX;
	return g_etype;
}

static const uint8_t BM_JC2_PADDLE[4] = { REMAP_CODE_JC2_L_SL,
					  REMAP_CODE_JC2_R_SR,
					  REMAP_CODE_JC2_L_SR,
					  REMAP_CODE_JC2_R_SL };

void btnmapJc2Default(MapProfile *p)
{
	const TypeCfg &d = g_typeDefault[ET_SWITCH];
	remapLegacyMap(&p->map, d.back, d.qamMap, d.abSwap, true);
	for (uint8_t i = 0; i < 4; i++)
		p->map.target[RS_L4 + i] = BM_JC2_PADDLE[i];
	p->map.target[RS_QAM] = REMAP_CODE_JC2_CHAT;
	p->padStick[0] = p->padStick[1] = PS_OFF;
}

void btnmapXbsxDefault(MapProfile *p)
{
	const TypeCfg &d = g_typeDefault[ET_XBOX];
	remapLegacyMap(&p->map, d.back, REMAP_CODE_CAPTURE, d.abSwap, false);
	p->padStick[0] = p->padStick[1] = PS_OFF;
}

// A GameCube profile's targets are the NSO GameCube controller's buttons: A B X Y, digital L / R (5 / 6), Start
// (10), Home (11), the D-pad, Capture (18), the analog L / R pulled full (19 / 20), C / Z / ZL (27..29), the
// trackpad clicks (21 / 22, kept and read as none) and macros. It has no stick clicks (7 / 8), no Minus (9) and
// none of the PlayStation / Joy-Con 2 extras: those read as none in these modes, and the panel would show them as
// an unnamed "Other (n)".
static bool bmGcTargetOk(uint8_t t)
{
	return t <= 6 || (t >= 10 && t <= 15) ||
	       (t >= REMAP_CODE_CAPTURE && t <= 22) ||
	       t == REMAP_CODE_JC2_CHAT ||
	       (t >= REMAP_CODE_GC_Z && t <= REMAP_CODE_GC_MAX) ||
	       t >= REMAP_CODE_MACRO_BASE;
}

// A stored GameCube profile with a target its controller lacks (the first GameCube defaults left L3 / R3 on
// their own codes 7 / 8) has that source unmapped.
static void bmGcSanitize(MapProfile *p)
{
	for (uint8_t i = 0; i < RS_COUNT; i++)
		if (!bmGcTargetOk(p->map.target[i]))
			p->map.target[i] = 0;
}

void btnmapGcDefault(MapProfile *p)
{
	const TypeCfg &d = g_typeDefault[ET_SWITCH];
	remapLegacyMap(&p->map, d.back, d.qamMap, d.abSwap, true);
	for (uint8_t i = 0; i < 4; i++)
		p->map.target[RS_L4 + i] = 0;
	// no stick clicks on a GameCube controller
	p->map.target[RS_L3] = p->map.target[RS_R3] = 0;
	p->map.target[RS_RB] = REMAP_CODE_GC_Z;
	p->map.target[RS_LB] = REMAP_CODE_GC_ZL;
	p->map.target[RS_STEAM] = 11;
	p->map.target[RS_QAM] = REMAP_CODE_JC2_CHAT;
	p->map.target[RS_SELECT] = REMAP_CODE_CAPTURE;
	p->map.target[RS_START] = 10;
	p->map.target[RS_L2] = 19;
	p->map.target[RS_R2] = 20;
	p->padStick[0] = p->padStick[1] = PS_OFF;
}

static void bmGcDefaults()
{
	for (uint8_t i = 0; i < BM_PROFILES; i++)
		btnmapGcDefault(&g_gcProfile[i]);
	g_gcActive = 0;
}

bool btnmapTargetAllowed(uint8_t et, uint8_t target)
{
	if (target >= REMAP_CODE_JC2_L_SL && target <= REMAP_CODE_JC2_MAX)
		return et == BM_JC2 ||
		       (et == BM_GC && target == REMAP_CODE_JC2_CHAT);
	if (target >= REMAP_CODE_GC_Z && target <= REMAP_CODE_GC_MAX)
		return et == BM_GC;
	if (et == BM_GC)
		return bmGcTargetOk(target);
	return true;
}

static void bmXbsxFromXbox()
{
	for (uint8_t i = 0; i < BM_PROFILES; i++) {
		MapProfile &p = g_xbsxProfile[i];
		p = g_profile[ET_XBOX][i];
		if (p.map.target[RS_QAM] == 0)
			p.map.target[RS_QAM] = REMAP_CODE_CAPTURE;
	}
	g_xbsxActive = g_profileActive[ET_XBOX];
}

// Before the Joy-Con 2 profiles, mode 14 ran the Switch profile and played a paddle left on its factory code
// (L4 5, R4 6, L5 7, R5 8) as the rail button, and an unmapped Quick Access as GameChat. Each Switch profile is
// copied with those entries turned into the codes that now say so.
static void bmJc2FromSwitch()
{
	for (uint8_t i = 0; i < BM_PROFILES; i++) {
		MapProfile &p = g_jc2Profile[i];
		p = g_profile[ET_SWITCH][i];
		for (uint8_t k = 0; k < 4; k++)
			if (p.map.target[RS_L4 + k] == 5 + k)
				p.map.target[RS_L4 + k] = BM_JC2_PADDLE[k];
		if (p.map.target[RS_QAM] == 0)
			p.map.target[RS_QAM] = REMAP_CODE_JC2_CHAT;
	}
	g_jc2Active = g_profileActive[ET_SWITCH];
}

// The older settings follow the active profile.
static void bmMirrorLegacy()
{
	for (uint8_t et = 0; et < ET_COUNT; et++) {
		const MapProfile &p = btnmapActive(et);
		remapLegacyView(p.map, bmPaddlesFollowSwap(et), g_type[et].back,
				&g_type[et].qamMap);
		g_type[et].abSwap = remapFacesSwapped(p.map);
		g_padStickCfg[et][0] = p.padStick[0];
		g_padStickCfg[et][1] = p.padStick[1];
	}
	g_createAsTouch = btnmapActive(ET_DS5).map.target[RS_SELECT] ==
			  REMAP_CODE_TOUCHPAD;
}

// Not A/B/X/Y, the D-pad or the pad clicks (mode shortcuts), not Steam (shutdown chord, learn mode) and not a
// paddle (the modifier), and an analog trigger's click is too easy to graze.
static bool bmGestureOk(uint8_t enabled, uint8_t prev, uint8_t next)
{
	const uint8_t ok[] = { RS_LB, RS_RB, RS_L3, RS_R3, RS_SELECT, RS_START };
	bool p = false, n = false;
	for (uint8_t i = 0; i < sizeof ok; i++) {
		p |= prev == ok[i];
		n |= next == ok[i];
	}
	return enabled <= 1 && p && n && prev != next;
}

// what the gesture steps: the running emulated type, BM_LIZARD in Lizard mode, else nothing (ET_NONE)
static uint8_t bmGestureKind()
{
	if (modeIsSw2(g_usbMode))
		return BM_JC2;
	if (modeIsGc(g_usbMode))
		return BM_GC;
	if (modeIsXboxGip(g_usbMode))
		return BM_XBSX;
	if (g_etype < ET_COUNT)
		return g_etype;
	return g_usbMode == MODE_LIZARD ? BM_LIZARD : ET_NONE;
}

void btnmapUpdateGestureMask()
{
	g_gestureMask = g_gesture.enabled && bmGestureKind() != ET_NONE ?
				remapSourceTb(g_gesture.prev) |
					remapSourceTb(g_gesture.next) :
				0;
}

static void bmFromLegacy()
{
	g_gesture = { 1, RS_LB, RS_RB };
	g_gestureMod = GESTURE_MOD_FOLLOW;
	g_gesturePulse = 1;
	g_lizardActive = 0;
	for (uint8_t et = 0; et < ET_COUNT; et++) {
		MapProfile &p = g_profile[et][0];
		remapLegacyMap(&p.map, g_type[et].back, g_type[et].qamMap,
			       g_type[et].abSwap, bmPaddlesFollowSwap(et));
		p.padStick[0] = g_padStickCfg[et][0];
		p.padStick[1] = g_padStickCfg[et][1];
		// the flag that came before the preset: the DualSense Create button was the touchpad click
		if (et == ET_DS5 && g_createAsTouch)
			p.map.target[RS_SELECT] = REMAP_CODE_TOUCHPAD;
		for (uint8_t i = 1; i < BM_PROFILES; i++)
			g_profile[et][i] = p;
		g_profileActive[et] = 0;
	}
	bmJc2FromSwitch();
	bmXbsxFromXbox();
	bmGcDefaults();
}

static void bmSerialize(uint8_t *d)
{
	d[0] = BM_MAGIC;
	d[1] = BM_VERSION;
	d[2] = ET_COUNT;
	d[3] = BM_PROFILES;
	d[4] = RS_COUNT;
	d += BM_HDR;
	for (uint8_t et = 0; et < ET_COUNT; et++) {
		*d++ = g_profileActive[et];
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			memcpy(d, g_profile[et][i].map.target, RS_COUNT);
			d += RS_COUNT;
			*d++ = g_profile[et][i].padStick[0];
			*d++ = g_profile[et][i].padStick[1];
		}
	}
	*d++ = g_gesture.enabled;
	*d++ = g_gesture.prev;
	*d++ = g_gesture.next;
	*d++ = g_lizardActive;
	*d++ = g_jc2Active;
	for (uint8_t i = 0; i < BM_PROFILES; i++) {
		memcpy(d, g_jc2Profile[i].map.target, RS_COUNT);
		d += RS_COUNT;
		*d++ = g_jc2Profile[i].padStick[0];
		*d++ = g_jc2Profile[i].padStick[1];
	}
	*d++ = g_gestureMod;
	*d++ = g_gesturePulse;
	*d++ = g_xbsxActive;
	for (uint8_t i = 0; i < BM_PROFILES; i++) {
		memcpy(d, g_xbsxProfile[i].map.target, RS_COUNT);
		d += RS_COUNT;
		*d++ = g_xbsxProfile[i].padStick[0];
		*d++ = g_xbsxProfile[i].padStick[1];
	}
	*d++ = g_gcActive;
	for (uint8_t i = 0; i < BM_PROFILES; i++) {
		memcpy(d, g_gcProfile[i].map.target, RS_COUNT);
		d += RS_COUNT;
		*d++ = g_gcProfile[i].padStick[0];
		*d++ = g_gcProfile[i].padStick[1];
	}
}

static bool bmGestureModOk(uint8_t mod, uint8_t pulse)
{
	return (mod <= GESTURE_MOD_QAM || mod == GESTURE_MOD_FOLLOW) &&
	       pulse <= 1;
}

// Takes the file only if every value is in range; anything else is rebuilt from the older settings.
static bool bmParse(const uint8_t *d, size_t n)
{
	const bool v1 = n == BM_LEN_V1 && d[1] == 1,
		   v2 = n == BM_LEN_V2 && d[1] == 2,
		   v3 = n == BM_LEN_V3 && d[1] == 3,
		   v4 = n == BM_LEN_V4 && d[1] == 4,
		   v5 = n == BM_LEN_V5 && d[1] == 5,
		   v6 = n == BM_LEN_V6 && d[1] == 6;
	if (!(v1 || v2 || v3 || v4 || v5 || v6 ||
	      (n == BM_LEN && d[1] == BM_VERSION)) ||
	    d[0] != BM_MAGIC || d[2] != ET_COUNT || d[3] != BM_PROFILES ||
	    d[4] != RS_COUNT)
		return false;
	const uint8_t *p = d + BM_HDR;
	for (uint8_t et = 0; et < ET_COUNT; et++) {
		if (*p++ >= BM_PROFILES)
			return false;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			p += RS_COUNT;
			if (!padStickAllowed(et, p[0]) ||
			    !padStickAllowed(et, p[1]))
				return false;
			p += 2;
		}
	}
	// the Joy-Con 2 block (version 4), checked the same way before anything is taken
	const uint8_t *j = d + BM_LEN_V3;
	const bool jc2 = !v1 && !v2 && !v3;
	if (jc2) {
		if (j[0] >= BM_PROFILES)
			return false;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			const uint8_t *pad =
				j + 1 + i * BM_PROFILE_BYTES + RS_COUNT;
			if (!padStickAllowed(ET_SWITCH, pad[0]) ||
			    !padStickAllowed(ET_SWITCH, pad[1]))
				return false;
		}
	}
	// the Xbox Series X block (version 6), checked before anything is taken
	const uint8_t *xb = d + BM_LEN_V5;
	const bool hasXbsx = v6 || n == BM_LEN;
	if (hasXbsx) {
		if (xb[0] >= BM_PROFILES)
			return false;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			const uint8_t *pad =
				xb + 1 + i * BM_PROFILE_BYTES + RS_COUNT;
			if (!padStickAllowed(ET_XBOX, pad[0]) ||
			    !padStickAllowed(ET_XBOX, pad[1]))
				return false;
		}
	}
	// the GameCube block (version 7), checked before anything is taken
	const uint8_t *gc = d + BM_LEN_V6;
	const bool hasGc = n == BM_LEN;
	if (hasGc) {
		if (gc[0] >= BM_PROFILES)
			return false;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			const uint8_t *pad =
				gc + 1 + i * BM_PROFILE_BYTES + RS_COUNT;
			if (!padStickAllowed(ET_SWITCH, pad[0]) ||
			    !padStickAllowed(ET_SWITCH, pad[1]))
				return false;
		}
	}
	p = d + BM_HDR;
	for (uint8_t et = 0; et < ET_COUNT; et++) {
		g_profileActive[et] = *p++;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			memcpy(g_profile[et][i].map.target, p, RS_COUNT);
			p += RS_COUNT;
			g_profile[et][i].padStick[0] = *p++;
			g_profile[et][i].padStick[1] = *p++;
		}
	}
	// a gesture setting that is out of range is not worth losing the profiles over
	if (!v1 && bmGestureOk(p[0], p[1], p[2]))
		g_gesture = { p[0], p[1], p[2] };
	else
		g_gesture = { 1, RS_LB, RS_RB };
	g_lizardActive = !v1 && !v2 && p[3] < BM_PROFILES ? p[3] : 0;
	if (jc2) {
		g_jc2Active = *j++;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			memcpy(g_jc2Profile[i].map.target, j, RS_COUNT);
			j += RS_COUNT;
			g_jc2Profile[i].padStick[0] = *j++;
			g_jc2Profile[i].padStick[1] = *j++;
		}
	} else {
		// rebuilt on every load until the next write stores it, so reading an older file writes nothing
		bmJc2FromSwitch();
	}
	// version 5: the gesture's modifier and pulse; before it, the Mode shortcuts' modifier and always a pulse
	const uint8_t *m = d + BM_LEN_V4;
	if ((v5 || hasXbsx) && bmGestureModOk(m[0], m[1])) {
		g_gestureMod = m[0];
		g_gesturePulse = m[1];
	} else {
		g_gestureMod = GESTURE_MOD_FOLLOW;
		g_gesturePulse = 1;
	}
	if (hasXbsx) {
		g_xbsxActive = *xb++;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			memcpy(g_xbsxProfile[i].map.target, xb, RS_COUNT);
			xb += RS_COUNT;
			g_xbsxProfile[i].padStick[0] = *xb++;
			g_xbsxProfile[i].padStick[1] = *xb++;
		}
	} else {
		bmXbsxFromXbox();
	}
	if (hasGc) {
		g_gcActive = *gc++;
		for (uint8_t i = 0; i < BM_PROFILES; i++) {
			memcpy(g_gcProfile[i].map.target, gc, RS_COUNT);
			gc += RS_COUNT;
			g_gcProfile[i].padStick[0] = *gc++;
			g_gcProfile[i].padStick[1] = *gc++;
			bmGcSanitize(&g_gcProfile[i]);
		}
	} else {
		bmGcDefaults();
	}
	return true;
}

void btnmapFlush()
{
	if (!g_bmDirty)
		return;
	g_bmDirty = false;
	static uint8_t data[BM_LEN];
	bmSerialize(data);
	storageWriteFile(BM_FILE, BM_TMP, data, sizeof data);
}

void btnmapLoad()
{
	bool ok = false;
	if (g_storageState != 0) {
		// one byte over BM_LEN, so a longer file (a newer build's) reads as the wrong length
		static uint8_t data[BM_LEN + 1];
		const int n = storageReadFile(BM_FILE, data, sizeof data);
		ok = (n == BM_LEN || n == BM_LEN_V6 || n == BM_LEN_V5 ||
		      n == BM_LEN_V4 || n == BM_LEN_V3 || n == BM_LEN_V2 ||
		      n == BM_LEN_V1) &&
		     bmParse(data, (size_t)n);
	}
	if (!ok) {
		bmFromLegacy();
		g_bmDirty = true;
	}
	g_bmReady = true;
	bmMirrorLegacy();
	btnmapUpdateGestureMask();
	if (g_bmDirty)
		btnmapFlush();
}

bool btnmapActiveMap(uint8_t et, ButtonMap *m)
{
	if (!g_bmReady || et >= ET_COUNT)
		return false;
	*m = btnmapActive(et).map;
	return true;
}

bool btnmapJc2Active(MapProfile *p)
{
	if (!g_bmReady)
		return false;
	*p = g_jc2Profile[g_jc2Active];
	return true;
}

bool btnmapXbsxActive(MapProfile *p)
{
	if (!g_bmReady)
		return false;
	*p = g_xbsxProfile[g_xbsxActive];
	return true;
}

bool btnmapGcActive(MapProfile *p)
{
	if (!g_bmReady)
		return false;
	*p = g_gcProfile[g_gcActive];
	return true;
}

void btnmapLegacySet(uint8_t et, uint8_t k, uint8_t v)
{
	if (!g_bmReady || et >= ET_COUNT || k > 6)
		return;
	ButtonMap &m = btnmapActive(et).map;
	const bool follow = bmPaddlesFollowSwap(et),
		   swap = remapFacesSwapped(m);
	// a paddle or QAM edit touches only that entry, so entries set some other way are kept
	if (k == 6) {
		// the Create-as-touchpad-click toggle: only the DualSense type had it
		if (et != ET_DS5)
			return;
		m.target[RS_SELECT] = v ? REMAP_CODE_TOUCHPAD : 9;
	} else if (k < 4) {
		m.target[RS_L4 + k] = swap && follow ? remapSwapCode(v) : v;
	} else if (k == 4) {
		m.target[RS_QAM] = swap ? remapSwapCode(v) : v;
	} else {
		uint8_t back[4], qam;
		remapLegacyView(m, follow, back, &qam);
		remapApplyLegacy(&m, back, qam, v != 0, follow);
	}
	bmMirrorLegacy();
	btnmapTouch();
}

static bool bmValid(uint8_t et, uint8_t profile)
{
	return g_bmReady &&
	       (et < ET_COUNT || et == BM_JC2 || et == BM_XBSX ||
		et == BM_GC) &&
	       profile < BM_PROFILES;
}

bool btnmapSetActivePaddle(uint8_t et, uint8_t k, uint8_t code)
{
	if (!bmValid(et, 0) || k > 3)
		return false;
	const uint8_t profile = bmActiveOf(et);
	const bool swap = bmPaddlesFollowSwap(et) &&
			  remapFacesSwapped(bmProfile(et, profile).map);
	return btnmapSetEntry(et, profile, (uint8_t)(RS_L4 + k),
			      swap ? remapSwapCode(code) : code);
}

void btnmapSetPadStick(uint8_t et, uint8_t pad, uint8_t v)
{
	if (!g_bmReady || et >= ET_COUNT || pad > 1 || !padStickAllowed(et, v))
		return;
	btnmapActive(et).padStick[pad] = v;
	bmMirrorLegacy();
	btnmapTouch();
}

// an edit to the active profile also moves the older view of it (Joy-Con 2 has none)
static void bmChanged(uint8_t et, uint8_t profile)
{
	if (et < ET_COUNT && profile == g_profileActive[et])
		bmMirrorLegacy();
	btnmapTouch();
}

bool btnmapSetEntry(uint8_t et, uint8_t profile, uint8_t source, uint8_t target)
{
	// the Joy-Con 2 only buttons (SL/SR, GameChat) are targets of the Joy-Con 2 profiles, and Z / ZL / C of the
	// GameCube profiles, alone
	if (!bmValid(et, profile) || source >= RS_COUNT ||
	    !btnmapTargetAllowed(et, target))
		return false;
	bmProfile(et, profile).map.target[source] = target;
	bmChanged(et, profile);
	return true;
}

bool btnmapToggleNintendo(uint8_t et, uint8_t profile)
{
	if (!bmValid(et, profile))
		return false;
	ButtonMap &m = bmProfile(et, profile).map;
	const bool revert = remapFacesSwapped(m);
	for (uint8_t i = 0; i < 4; i++)
		m.target[RS_A + i] = revert ? (uint8_t)(i + 1) :
					      remapSwapCode((uint8_t)(i + 1));
	bmChanged(et, profile);
	return true;
}

bool btnmapResetProfile(uint8_t et, uint8_t profile)
{
	if (!bmValid(et, profile))
		return false;
	if (et == BM_JC2) {
		btnmapJc2Default(&g_jc2Profile[profile]);
		bmChanged(et, profile);
		return true;
	}
	if (et == BM_XBSX) {
		btnmapXbsxDefault(&g_xbsxProfile[profile]);
		bmChanged(et, profile);
		return true;
	}
	if (et == BM_GC) {
		btnmapGcDefault(&g_gcProfile[profile]);
		bmChanged(et, profile);
		return true;
	}
	MapProfile &p = g_profile[et][profile];
	const TypeCfg &d = g_typeDefault[et];
	remapLegacyMap(&p.map, d.back, d.qamMap, d.abSwap,
		       bmPaddlesFollowSwap(et));
	p.padStick[0] = p.padStick[1] = PS_OFF;
	bmChanged(et, profile);
	return true;
}

bool btnmapCopyProfile(uint8_t et, uint8_t from, uint8_t to)
{
	if (!bmValid(et, from) || !bmValid(et, to))
		return false;
	bmProfile(et, to) = bmProfile(et, from);
	bmChanged(et, to);
	return true;
}

bool btnmapSelect(uint8_t et, uint8_t profile, uint32_t holdMs)
{
	if (!bmValid(et, profile))
		return false;
	bmActiveOf(et) = profile;
	bmMirrorLegacy();
	btnmapTouch(holdMs);
	return true;
}

bool btnmapSetGestureMod(uint8_t mod, uint8_t pulse)
{
	if (!g_bmReady || mod > GESTURE_MOD_QAM || pulse > 1)
		return false;
	g_gestureMod = mod;
	g_gesturePulse = pulse;
	btnmapTouch();
	return true;
}

bool btnmapSetGesture(uint8_t enabled, uint8_t prev, uint8_t next)
{
	if (!g_bmReady || !bmGestureOk(enabled, prev, next))
		return false;
	g_gesture = { enabled, prev, next };
	btnmapUpdateGestureMask();
	btnmapTouch();
	return true;
}

bool btnmapLizardSelect(uint8_t profile, uint32_t holdMs)
{
	if (!g_bmReady || profile >= BM_PROFILES)
		return false;
	g_lizardActive = profile;
	if (g_usbMode == MODE_LIZARD)
		loadLizardProfile(profile, g_lizardMap);
	btnmapTouch(holdMs);
	return true;
}

static LizardMap &bmLizardMap(uint8_t profile, LizardMap &scratch)
{
	return g_usbMode == MODE_LIZARD && profile == g_lizardActive ?
		       g_lizardMap :
		       scratch;
}

bool btnmapLizardReset(uint8_t profile, LizardMap &scratch)
{
	if (!g_bmReady || profile >= BM_PROFILES)
		return false;
	LizardMap &m = bmLizardMap(profile, scratch);
	defaultLizardMap(m);
	saveLizardProfile(profile, m);
	return true;
}

bool btnmapLizardCopy(uint8_t from, uint8_t to, LizardMap &scratch)
{
	if (!g_bmReady || from >= BM_PROFILES || to >= BM_PROFILES)
		return false;
	LizardMap &m = bmLizardMap(to, scratch);
	loadLizardProfile(from, m);
	saveLizardProfile(to, m);
	return true;
}

static uint8_t bmCycle(int8_t dir)
{
	const uint8_t kind = bmGestureKind();
	if (!g_bmReady || kind == ET_NONE)
		return 0;
	if (kind == BM_LIZARD) {
		const uint8_t next =
			(uint8_t)((g_lizardActive + BM_PROFILES + dir) %
				  BM_PROFILES);
		btnmapLizardSelect(next, BM_GESTURE_SAVE_MS);
		// the Lizard profile's gyro mouse settings
		applyActiveType();
		return (uint8_t)(next + 1);
	}
	const uint8_t next =
		(uint8_t)((bmActiveOf(kind) + BM_PROFILES + dir) % BM_PROFILES);
	// a change made on the controller is written once the next one has had time to follow
	btnmapSelect(kind, next, BM_GESTURE_SAVE_MS);
	applyActiveType();
	return (uint8_t)(next + 1);
}

uint8_t btnmapGesture(uint8_t slot, uint32_t buttons, uint32_t now,
		      bool suspended)
{
	static struct {
		int8_t dir;
		bool latched;
		uint32_t since;
	} st[NSLOT];
	if (slot >= NSLOT)
		return 0;
	int8_t dir = 0;
	if (g_bmReady && g_gesture.enabled && bmGestureKind() != ET_NONE &&
	    !suspended && gestureModifierHeld(buttons)) {
		const bool p = buttons & remapSourceTb(g_gesture.prev),
			   n = buttons & remapSourceTb(g_gesture.next);
		if (p != n)
			dir = p ? -1 : 1;
	}
	// released, or a different button: start over, so one hold is one change
	if (dir == 0) {
		st[slot].dir = 0;
		st[slot].latched = false;
		return 0;
	}
	if (dir != st[slot].dir) {
		st[slot].dir = dir;
		st[slot].latched = false;
		st[slot].since = now;
		return 0;
	}
	if (st[slot].latched ||
	    (uint32_t)(now - st[slot].since) < BM_GESTURE_HOLD_MS)
		return 0;
	st[slot].latched = true;
	// Release-first: park every remappable source still held, so a held paddle (or any other
	// remapped button) does not instantly report under the NEW mapping -- it emits nothing until
	// it is let go (shortcutHostButtonsParked clears the park on release).
	uint32_t srcMask = 0;
	for (uint8_t i = 0; i < RS_COUNT; i++)
		srcMask |= remapSourceTb(i);
	g_paddlePark[slot] |= buttons & srcMask;
	return bmCycle(dir);
}

bool btnmapSetProfilePadStick(uint8_t et, uint8_t profile, uint8_t pad,
			      uint8_t v)
{
	if (!bmValid(et, profile) || pad > 1 ||
	    !padStickAllowed(bmPadType(et), v))
		return false;
	bmProfile(et, profile).padStick[pad] = v;
	bmChanged(et, profile);
	return true;
}

size_t btnmapDump(uint8_t et, uint8_t *out)
{
	if (!g_bmReady ||
	    (et > BM_LIZARD && et != BM_JC2 && et != BM_XBSX && et != BM_GC))
		return 0;
	if (et == BM_LIZARD) {
		const uint8_t f[] = { 1,
				      BM_LIZARD,
				      g_lizardActive,
				      BM_PROFILES,
				      0,
				      g_gesture.enabled,
				      g_gesture.prev,
				      g_gesture.next,
				      gestureModEffective(),
				      g_gesturePulse };
		memcpy(out, f, sizeof f);
		return sizeof f;
	}
	out[0] = 1;
	out[1] = et;
	out[2] = bmActiveOf(et);
	out[3] = BM_PROFILES;
	out[4] = RS_COUNT;
	uint8_t *d = out + 5;
	for (uint8_t i = 0; i < BM_PROFILES; i++) {
		const MapProfile &p = bmProfile(et, i);
		memcpy(d, p.map.target, RS_COUNT);
		d += RS_COUNT;
		*d++ = p.padStick[0];
		*d++ = p.padStick[1];
	}
	*d++ = g_gesture.enabled;
	*d++ = g_gesture.prev;
	*d++ = g_gesture.next;
	*d++ = gestureModEffective();
	*d++ = g_gesturePulse;
	return BM_DUMP_LEN;
}

void btnmapPaddleCodes(uint8_t et, uint8_t profile, uint8_t out[4])
{
	if (!bmValid(et, profile) || et >= ET_COUNT) {
		memset(out, 0, 4);
		return;
	}
	uint8_t qam;
	remapLegacyView(g_profile[et][profile].map, bmPaddlesFollowSwap(et),
			out, &qam);
}

bool btnmapSetPaddles(uint8_t et, uint8_t profile, const uint8_t codes[4])
{
	if (!bmValid(et, profile) || et >= ET_COUNT)
		return false;
	for (int i = 0; i < 4; i++)
		if (codes[i] > REMAP_CODE_MAX)
			return false;
	ButtonMap &m = g_profile[et][profile].map;
	const bool follow = bmPaddlesFollowSwap(et),
		   swap = remapFacesSwapped(m);
	// the legacy view applies the swap to a code naming a face button, as the older settings do
	for (int i = 0; i < 4; i++)
		m.target[RS_L4 + i] =
			(swap && follow) ? remapSwapCode(codes[i]) : codes[i];
	bmChanged(et, profile);
	return true;
}

size_t btnmapPaddleDump(uint8_t *out)
{
	if (!g_bmReady)
		return 0;
	out[0] = 1;
	out[1] = BM_PROFILES;
	out[2] = ET_COUNT;
	uint8_t *d = out + 3;
	for (uint8_t et = 0; et < ET_COUNT; et++)
		*d++ = g_profileActive[et];
	for (uint8_t et = 0; et < ET_COUNT; et++)
		for (uint8_t pr = 0; pr < BM_PROFILES; pr++) {
			btnmapPaddleCodes(et, pr, d);
			d += 4;
		}
	return PAD_DUMP_LEN;
}

void btnmapTouch(uint32_t holdMs)
{
	g_bmDirty = true;
	g_bmHoldMs = holdMs;
	g_bmArmed = false;
}

void btnmapTask(uint32_t now)
{
	// a flash write breaks a running DualSense audio stream (see saveCfgSoon); the edit waits for it to stop
	if (!g_bmDirty || ps5AudioStreaming())
		return;
	if (!g_bmArmed) {
		g_bmArmed = true;
		g_bmArmedAt = now;
	}
	if ((uint32_t)(now - g_bmArmedAt) >= g_bmHoldMs)
		btnmapFlush();
}
