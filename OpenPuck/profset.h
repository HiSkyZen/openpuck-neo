// profset.h -- the settings each mapping profile carries besides its button map: triggers, grip gyro gate,
// gyro dampening, stick deadzones, the digital trigger click, the Lizard gyro mouse and analog pressure.
//
// One record per profile of every map kind (btnmap.h: the four emulated types, BM_LIZARD, BM_JC2). Each record
// is PSF_COUNT bytes, one per PSF_* field; a field that does nothing for a kind (pressure outside Xbox and DS4,
// the gyro mouse outside Lizard, the digital trigger outside Switch and Joy-Con 2) keeps its default and is
// refused by profsetFieldValid. This file is the host-testable part: defaults, validation and the file format.
// profset_fw.cpp ties the records to the live settings in config.h.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define PS_KINDS 6 // BM kinds: ET_XBOX..ET_DS5, BM_LIZARD (4), BM_JC2 (5)
#define PS_PROFILES 3 // BM_PROFILES
#define PS_LIZARD 4
#define PS_JC2 5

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
	PSF_COUNT
};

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
size_t profsetSerialize(const ProfSetRec (*recs)[PS_PROFILES], uint8_t *buf,
			size_t cap);
// Fill recs from a file image. False (recs untouched) for a bad header, length or sum; a field holding a value
// that fails profsetFieldValid loads as the default.
bool profsetLoad(ProfSetRec (*recs)[PS_PROFILES], const uint8_t *buf,
		 size_t len);

// The 0xBE frame body for one kind: [ver=1][kind][PS_PROFILES][PSF_COUNT][active], then the records.
#define PROFSET_DUMP_LEN (5 + PS_PROFILES * PSF_COUNT)
size_t profsetDump(uint8_t kind, uint8_t active,
		   const ProfSetRec (*recs)[PS_PROFILES], uint8_t *out);
