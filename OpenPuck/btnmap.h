// btnmap.h -- the stored button-mapping profiles, one set per emulated type.
//
// A profile is a ButtonMap plus the trackpad -> stick setting. Each type keeps BM_PROFILES of them and one is
// active; the active one is what g_btnMap and g_padStick hold. They live in /btnmap.bin. The older per-type
// settings (paddles, QAM, swap in g_type[], pad -> stick in g_padStickCfg[]) are kept as a view of the active
// profile, so cfg.bin, the status blob and older panels and backups carry on working.
//
// Storage is written from loop context only: the RF path and USB handlers call btnmapTouch(), and the loop
// writes the file (btnmapTask), or saveCfg() does.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "remap.h"
#include "config.h"
#include "lizard_map.h"

#define BM_PROFILES 3

struct MapProfile {
	ButtonMap map;
	uint8_t padStick[2]; // PS_*: left pad, right pad
};
extern MapProfile g_profile[ET_COUNT][BM_PROFILES];
extern uint8_t g_profileActive[ET_COUNT];

// Lizard mode has BM_PROFILES binding maps of its own (lizard_map.h keeps them, one file each); only which one
// is active is stored here. In the WebUSB profile ops and the 0xB0 frame it is type BM_LIZARD.
#define BM_LIZARD ET_COUNT
extern uint8_t g_lizardActive;

// Joy-Con 2 (mode 14) has its own BM_PROFILES button maps, apart from the Switch type's: it has buttons a Switch
// Pro Controller lacks (each Joy-Con's SL / SR, GameChat), and its trackpads can be the Joy-Con 2 mice. Every other
// setting of mode 14 (haptics, gyro, rumble) stays the Switch type's. In the WebUSB profile ops and the 0xB0 frame
// it is type BM_JC2; its profile ops are the same as an emulated type's. A file from before them gets them copied
// from the Switch profiles, with the paddles and Quick Access that played the rail buttons and GameChat set to
// those codes, so mode 14 behaves as it did.
#define BM_JC2 (ET_COUNT + 1)
extern MapProfile g_jc2Profile[BM_PROFILES];
extern uint8_t g_jc2Active;
// Xbox Series X / Elite Series 2 (modes 20, 21, 24, 25) keep their own BM_PROFILES button maps so Share (code 18,
// default on QAM) and trackpad choices stay separate from Xbox 360 / Original Xbox.
#define BM_XBSX (ET_COUNT + 2)
extern MapProfile g_xbsxProfile[BM_PROFILES];
extern uint8_t g_xbsxActive;
// The GameCube modes (19 GameCube Adapter, 26 / 27 NSO GameCube controller) keep their own BM_PROFILES button
// maps: Z and ZL (REMAP_CODE_GC_*) and C (REMAP_CODE_JC2_CHAT) are targets only they have. Every other setting
// of those modes is the Switch type's, or their own profset record (profset.h PS_GC). A file from before them
// gets the factory GameCube profile in every slot.
#define BM_GC (ET_COUNT + 3)
extern MapProfile g_gcProfile[BM_PROFILES];
extern uint8_t g_gcActive;
// The map kind the running mode reads: BM_JC2 in the Switch 2 modes (Joy-Con 2, Pro Controller 2), BM_GC in the
// GameCube modes, BM_XBSX in Xbox GIP modes, else the emulated type.
uint8_t btnmapRunningKind();
// The factory Joy-Con 2 profile: the Switch type's factory map, with L4 / R4 / L5 / R5 as the left SL, right SR,
// left SR, right SL, and Quick Access as GameChat.
void btnmapJc2Default(MapProfile *p);
// The factory GameCube profile: RB Z, LB ZL, Steam Home, Quick Access C, Select Capture, Start Start, the
// trigger clicks L / R (with the analog triggers), the rest as the Switch type's factory map.
void btnmapGcDefault(MapProfile *p);
// The factory Xbox Series X profile: the Xbox factory map with Quick Access mapped to Share (REMAP_CODE_CAPTURE).
void btnmapXbsxDefault(MapProfile *p);
// In Lizard mode selecting also loads the profile into the live g_lizardMap. Reset and copy write the profile's
// file, through the live map when the profile is the one Lizard mode is running, else through scratch.
bool btnmapLizardSelect(uint8_t profile, uint32_t holdMs = 0);
bool btnmapLizardReset(uint8_t profile, LizardMap &scratch);
bool btnmapLizardCopy(uint8_t from, uint8_t to, LizardMap &scratch);

// Read /btnmap.bin; when it is missing or not ours, build the profiles from the older settings (every profile
// of a type starts as a copy of them) and write the file. Call after the settings are loaded.
void btnmapLoad();
// The active profile's map for a type; false until btnmapLoad() has run.
bool btnmapActiveMap(uint8_t et, ButtonMap *m);
// The active Joy-Con 2 profile (map and trackpads); false until btnmapLoad() has run.
bool btnmapJc2Active(MapProfile *p);
// The active Xbox Series X / Elite 2 profile (map and trackpads); false until btnmapLoad() has run.
bool btnmapXbsxActive(MapProfile *p);
// The active GameCube profile; false until btnmapLoad() has run.
bool btnmapGcActive(MapProfile *p);
// Whether a target code is offered in a map kind: the Joy-Con 2 codes in BM_JC2, Z / ZL / C in BM_GC.
bool btnmapTargetAllowed(uint8_t et, uint8_t target);
MapProfile &btnmapActive(uint8_t et);

// Edits through the older per-type settings, applied to the active profile: k 0-3 paddle (L4, R4, L5, R5),
// 4 QAM, 5 swap, 6 Create as the touchpad click (DualSense only). Changing the swap also re-reads the paddle /
// QAM codes through it, as the old setting did.
// The caller refreshes the live map (applyActiveType) when et is the running type.
void btnmapLegacySet(uint8_t et, uint8_t k, uint8_t v);
// One paddle (k 0-3: L4, R4, L5, R5) of the active profile of any map kind, BM_JC2 / BM_XBSX / BM_GC included. code
// names the button as the user presses it, so the swap applies to it as in btnmapLegacySet. False, changing
// nothing, for a kind without profiles or a code the kind does not offer. The caller refreshes the live map.
bool btnmapSetActivePaddle(uint8_t et, uint8_t k, uint8_t code);
void btnmapSetPadStick(uint8_t et, uint8_t pad, uint8_t v);

// Editing any profile of a type, for the WebUSB profile ops. Each returns false, changing nothing, for an
// argument out of range. The caller refreshes the live map (applyActiveType) when et is the running type and the
// profile is its active one (or select was called).
bool btnmapSetEntry(uint8_t et, uint8_t profile, uint8_t source,
		    uint8_t target);
// The Nintendo layout: overwrites the four face-button entries only, so a face button set some other way is lost
// but nothing else is touched. When they are already exchanged (remapFacesSwapped) it puts them back as
// themselves, so the same op applies the layout and reverts it.
bool btnmapToggleNintendo(uint8_t et, uint8_t profile);
bool btnmapResetProfile(uint8_t et, uint8_t profile);
bool btnmapCopyProfile(uint8_t et, uint8_t from, uint8_t to);
bool btnmapSelect(uint8_t et, uint8_t profile, uint32_t holdMs = 0);
bool btnmapSetProfilePadStick(uint8_t et, uint8_t profile, uint8_t pad,
			      uint8_t v);

// The profile switch: with the modifier held, the previous / next button steps the running type's active profile
// (in Lizard mode, the Lizard profile) and the gesture answers with the new profile number (1-3) for the caller
// to buzz. Puck-wide, not per profile, and independent of the Mode shortcuts switch. prev / next are RemapSource
// values and must differ. Its modifier (g_gestureMod, triton.h) and whether it buzzes (g_gesturePulse) are its own:
// op 0x4B, firmware with WB_CAP2 bit 7.
struct ProfileGesture {
	uint8_t enabled, prev, next;
};
extern ProfileGesture g_gesture;
bool btnmapSetGesture(uint8_t enabled, uint8_t prev, uint8_t next);
extern uint8_t g_gesturePulse;
// mod GESTURE_MOD_BACK4 or GESTURE_MOD_QAM, pulse 0 / 1
bool btnmapSetGestureMod(uint8_t mod, uint8_t pulse);
// Call with every fresh report of a slot. Returns the profile number when it switched on this call, else 0.
uint8_t btnmapGesture(uint8_t slot, uint32_t buttons, uint32_t now,
		      bool suspended);
// Refresh g_gestureMask (triton.h); applyActiveType() calls it, as the running type decides whether it applies.
void btnmapUpdateGestureMask();

// A type's profiles as the payload of the 0xB0 frame: [1][type][active][profiles][sources], then per profile
// the targets and the two pad settings, then the gesture [enabled][prev][next][modifier][pulse] (modifier as
// gestureModEffective). Returns its length (BM_DUMP_LEN), 0 for a bad type. BM_LIZARD reports 0 sources, so it is
// the header and the gesture only.
#define BM_DUMP_LEN (5 + BM_PROFILES * (RS_COUNT + 2) + 5)
size_t btnmapDump(uint8_t et, uint8_t *out);

// The paddle-only view of the profiles, as the payload of the 0xB6 frame (WebUSB ops 0x37..0x39):
// [1][BM_PROFILES][ET_COUNT][active x ET_COUNT], then per type, per profile the four paddle codes
// (L4, R4, L5, R5) in the legacy view -- the same user-facing codes g_type[].back / field 40+et*9+k
// carry, so a swapped layout does not change what the panel shows. Returns PAD_DUMP_LEN, 0 before
// btnmapLoad().
#define PAD_DUMP_LEN (3u + ET_COUNT + ET_COUNT * BM_PROFILES * 4u)
size_t btnmapPaddleDump(uint8_t *out);
// One profile's four paddle codes in the legacy view (zeros for a bad type/profile).
void btnmapPaddleCodes(uint8_t et, uint8_t profile, uint8_t out[4]);
// Replace one profile's four paddle codes, given in the legacy view (0..REMAP_CODE_MAX; the swap, if
// the profile has one, is applied to codes naming a face button, as the older settings do). Edits the
// active profile's view too when it is the active one. False, changing nothing, when out of range.
bool btnmapSetPaddles(uint8_t et, uint8_t profile, const uint8_t codes[4]);

// Mark the file out of date. It is written holdMs after the last change, so a burst of edits is one write.
void btnmapTouch(uint32_t holdMs = 0);
void btnmapTask(uint32_t now);
void btnmapFlush();
