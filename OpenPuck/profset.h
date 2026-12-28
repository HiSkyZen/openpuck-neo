// profset.h -- the settings each mapping profile carries besides its button map: triggers, grip gyro gate,
// gyro dampening, stick deadzones, the digital triggers, the Lizard gyro mouse and analog pressure, and
// (fields PSF_PAD_HAP on) the feedback: trackpad haptics, lights, rumble, the per-type haptic settings, the
// DualSense audio haptics and speaker, the Switch Pro gyro mapping, the HD trackpad strength and the trackpad mouse.
//
// One record per profile of every map kind (btnmap.h: the four emulated types, BM_LIZARD, BM_JC2, BM_XBSX,
// BM_GC). Each record
// is PSF_COUNT bytes, one per PSF_* field; a field that does nothing for a kind (pressure outside Xbox and DS4,
// the gyro mouse outside Lizard, the digital trigger in Lizard) keeps its default and is
// refused by profsetFieldValid. This file is the host-testable part: defaults, validation and the file format.
// profset_fw.cpp ties the records to the live settings in config.h.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "config.h" // HAP_COUNT

#define PS_KINDS \
	8 // BM kinds: ET_XBOX..ET_DS5, BM_LIZARD (4), BM_JC2 (5), BM_XBSX (6), BM_GC (7)
#define PS_PROFILES 3 // BM_PROFILES
#define PS_LIZARD 4
#define PS_JC2 5
#define PS_XBSX 6
#define PS_GC 7
// PSF_RUMBLE2's range: RUMBLE_SCALE_MIN..MAX (haptics.h) in halves, checked there by profset_fw.cpp
#define PS_RUMBLE2_MIN 5
#define PS_RUMBLE2_MAX 250

enum {
	PSF_TRIG_IN, // trigger deadzone, %
	PSF_TRIG_OUT, // trigger full-press point, %; always > PSF_TRIG_IN
	PSF_GATE, // grip gyro gate, GYRO_GATE_*
	PSF_DAMP_BTNS, // gyro dampening button groups, 0 = off
	PSF_DAMP_PCT, // gyro strength while dampened, %
	PSF_DAMP_HOLD, // dampening hold after release, x10 ms
	PSF_DZ_L, // left / right stick deadzone, %
	PSF_DZ_R,
	PSF_DZO_L, // left / right outer stick deadzone, %
	PSF_DZO_R,
	PSF_DT_CLICK, // digital trigger: trackpad click (0/1)
	PSF_DT_PCT, // digital trigger: press point, %
	PSF_LZ_FLAGS, // Lizard gyro mouse: LZG_* style + invert bits
	PSF_LZ_DOTS, // dots per 360 / 100
	PSF_LZ_SENS, // sensitivity, tenths
	PSF_LZ_MIX, // vertical mixer, 100 = neutral
	PSF_LZ_DZ, // speed deadzone, tenths of deg/s
	PSF_LZ_PREC, // precision speed, tenths of deg/s
	PSF_PRESS_ON, // analog pressure (pressure.h): on, source, target
	PSF_PRESS_SRC,
	PSF_PRESS_TGT,
	PSF_PAD_HAP, // trackpad haptics, PAD_HAPTICS_* (Lizard: its own, LZH_MODE)
	PSF_LED, // LED brightness, %, 0 = the controller's own
	PSF_RUMBLE, // rumble on (0/1)
	PSF_RUMBLE2, // grip rumble strength, % / 2
	PSF_HAP, // HAP_COUNT entries, config.h HAP_* (Lizard: click, tick and tick gain only)
	PSF_AUD_HAP = PSF_HAP + HAP_COUNT, // DualSense audio haptics on (0/1)
	PSF_AUD_GAIN, // DualSense haptic gain, %, 0 = auto
	PSF_SPK2, // DualSense speaker volume, % / 2
	PSF_SPK_OUT, // DualSense speaker output, SPK_OUT_*
	PSF_SW_GYRO, // Switch Pro gyro mapping, 1 = legacy
	PSF_HD_PAD2, // HD trackpad strength, % / 2 (Switch, Joy-Con 2)
	PSF_M_DIV, // trackpad mouse speed divider (Xbox, Lizard)
	PSF_M_FRIC, // trackpad mouse glide
	// Elite Series 2 (PS_XBSX) / DualSense Edge (ET_DS5) native extension buttons and trackpad mapping
	PSF_EXT_NATIVE, // 0 = standard map, 1 = native back buttons (+ Fn on Edge)
	PSF_EXT_BACK_L4, // 0 = standard map, 1..4 = native button 1..4
	PSF_EXT_BACK_R4,
	PSF_EXT_BACK_L5,
	PSF_EXT_BACK_R5,
	PSF_EXT_PAD_L, // EXT_PAD_* (0..10): trackpad -> native button
	PSF_EXT_PAD_R,
	// the Xbox and PlayStation kinds' digital triggers (0/1): each trigger reads 0 or full, pressed at
	// PSF_DT_PCT, clicking with PSF_DT_CLICK like the Switch ZL/ZR
	PSF_DT_ON,
	// the Xbox Series X / Elite 2 impulse trigger strength on the grips, % / 25 (1..IMP_GAIN_MAX = 25..300 %,
	// 4 = 100 %); the trackpads have their own settings (impulse_tone.h)
	PSF_IMP_GAIN,
	// the GameCube kind's virtual octagonal gate (gc_octagon.h), Main Stick then C-Stick: GCO_FIELDS bytes each,
	// in GcoSettings order (gate, snap, notch / edge / exit haptics, entry and exit angle, snap radius, diagonal
	// corner, edge point, haptic strength and length)
	PSF_GO_M,
	PSF_GO_C = PSF_GO_M + 12,
	// the Xbox kind's trackpad mouse: the left trackpad turns the scroll wheel (0/1), as in Lizard mode
	PSF_X_SCROLL = PSF_GO_C + 12,
	PSF_COUNT
};
#define GCO_FIELDS 12
// offsets inside a stick's block
enum {
	GOF_GATE,
	GOF_SNAP,
	GOF_NHAP,
	GOF_EHAP,
	GOF_XHAP,
	GOF_ENTER,
	GOF_EXIT,
	GOF_RADIUS,
	GOF_DIAG,
	GOF_EDGE,
	GOF_STR,
	GOF_DUR,
	GOF_COUNT
};
static_assert(GOF_COUNT == GCO_FIELDS, "one byte per GcoSettings member");
#define IMP_GAIN_DEFAULT 4
#define IMP_GAIN_MAX 12
// the first field of the feedback block: a file written before it fills these from the settings in force
#define PSF_FEEDBACK PSF_PAD_HAP

struct ProfSetRec {
	uint8_t v[PSF_COUNT];
};

// The factory record of a kind.
void profsetDefaults(uint8_t kind, ProfSetRec *r);
// Whether field id means anything for kind.
bool profsetFieldApplies(uint8_t kind, uint8_t id);
// Whether value v may be written to field id of record r (kind's); the trigger pair stays ordered.
bool profsetFieldValid(uint8_t kind, uint8_t id, uint8_t v,
		       const ProfSetRec &r);
// Put every field a kind does not use, or that holds a value out of range, back to the default.
void profsetSanitize(uint8_t kind, ProfSetRec *r);
// The pressure mode (PRESS_*) a kind's pressure fields drive, 0xFF for none: the PS3 mode is the DS4 type,
// the Original Xbox mode the Xbox type.
uint8_t profsetPressMode(uint8_t kind);

// /profset.bin: [magic 0x50][version 1][kinds][fields], kinds x PS_PROFILES records of `fields` bytes, then a
// u16 LE sum of every byte before it. A later build that appends fields writes a larger `fields`; one reading a
// file with fewer fields fills the rest from the defaults, so the layout only ever grows.
#define PROFSET_MAGIC 0x50
#define PROFSET_VERSION 1
#define PROFSET_FILE_BYTES (4 + PS_KINDS * PS_PROFILES * PSF_COUNT + 2)
static_assert(PROFSET_FILE_BYTES == 1806,
	      "profset.bin size (8 kinds x 3 x 75)");
size_t profsetSerialize(const ProfSetRec (*recs)[PS_PROFILES], uint8_t *buf,
			size_t cap);
// Fill recs from a file image. False (recs untouched) for a bad header, length or sum; a field holding a value
// that fails profsetFieldValid loads as the default.
// fields, when given, gets the file's fields per record.
bool profsetLoad(ProfSetRec (*recs)[PS_PROFILES], const uint8_t *buf,
		 size_t len, uint8_t *fields = nullptr);

// The 0xBE frame body for one kind: [ver=1][kind][PS_PROFILES][PSF_COUNT][active], then the records.
#define PROFSET_DUMP_LEN (5 + PS_PROFILES * PSF_COUNT)
size_t profsetDump(uint8_t kind, uint8_t active,
		   const ProfSetRec (*recs)[PS_PROFILES], uint8_t *out);
