// binds.h -- bind any controller source (button / paddle / QAM / pad click / trigger click, the RemapSource
// set of remap.h), or two of them pressed together, to a keyboard key, a mouse button / wheel notch, a button
// combo, or a macro (a staged multi-step TB_* sequence). Each type has a short list of these binds (rules), so
// the panel lists only the binds that exist, not every button. This is the Koutasora action model ported onto the consolidated mapping stack:
// it is a PARALLEL source of actions next to btnmap/remap, not another profile engine. Button-code targets
// (Koutasora's BA_BUTTON) are NOT repeated here -- remap.h's per-source ButtonMap already owns those; a
// source bound here with BA_NONE simply passes through to remapButtons() as before.
//
// Pure logic: no Arduino, no hardware, time comes in as an argument, so tests/binds builds it with a host g++.
// bindsApply() runs ONCE per decoded input report in rf_link.cpp, before any emulation mode sees the buttons:
//   BA_COMBO / BA_MACRO: the source bit is cleared and the TB_* bits of the combo / current macro step are
//           ORed in, so every mode (push or stream) just sees ordinary buttons (then remapButtons applies).
//   BA_KEY / BA_MOUSE: the source bit is cleared and the action is reported through BindsKbm instead; the
//           caller sends it to the USB keyboard / wake mouse (only on a PC host, see kbm_fw.h) -- elsewhere
//           it does nothing.
// Macros are a shared pool of BINDS_MACROS; a macro fires on the source's press and plays to the end once;
// releasing does not abort it and a press while it is running is ignored. A macro is referenced by the
// remap.h target-code encoding: arg = REMAP_CODE_MACRO_BASE + slot (128+), the reserved macro space of
// remap.h, so a remap target of 128+n and a binds macro action name the same slot.
// While all four back paddles are held (CHORD_BACK4, the modifier chord) the word passes through untouched,
// so chord / gesture detection downstream keeps seeing the raw state.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "config.h" // ET_COUNT, modeValid
#include "remap.h" // RS_COUNT, REMAP_CODE_MACRO_BASE, remapSourceTb
#include "triton.h" // TB_*, CHORD_BACK4
#include "pressure.h" // PRESS_MODES (the blob tail carries the pressure setting)

#define BINDS_MACROS 8
#define BINDS_STEPS 16

// BindAction.type. 0 = BA_NONE: the source is not bound here and remapButtons() handles it (the default).
// 1..4 keep Koutasora's v2 numeric values; Koutasora's BA_BUTTON 0 is folded into remap's target codes.
#define BA_NONE 0
// mask = TB_* bits pressed together; paddle bits (CHORD_BACK4) are refused everywhere
#define BA_COMBO 1
// arg = REMAP_CODE_MACRO_BASE + macro slot (128..128+BINDS_MACROS-1)
#define BA_MACRO 2
// arg = HID keyboard usage BINDS_KEY_MIN..BINDS_KEY_MAX, mask = modifier byte (KM_*); held while the source is held
#define BA_KEY 3
// arg = BMO_* code. Buttons are held with the source; wheel codes are notches (see below)
#define BA_MOUSE 4

// usage 0..3 are the HID rollover / error codes, 0xE0..0xE7 are the modifier keys themselves
#define BINDS_KEY_MIN 0x04
#define BINDS_KEY_MAX 0xE7
// KEY mask = the HID keyboard modifier byte
#define KM_LCTRL 0x01u
#define KM_LSHIFT 0x02u
#define KM_LALT 0x04u
#define KM_LGUI 0x08u
#define KM_RCTRL 0x10u
#define KM_RSHIFT 0x20u
#define KM_RALT 0x40u
#define KM_RGUI 0x80u

// BA_MOUSE arg. 1..5 = HID mouse buttons 1..5 (held with the source). 6 / 7 = one wheel notch up / down per
// press. 8 / 9 = same, but repeated every BINDS_WHEEL_REPEAT_MS while the source stays held.
#define BMO_LEFT 1
#define BMO_RIGHT 2
#define BMO_MIDDLE 3
#define BMO_BACK 4
#define BMO_FORWARD 5
#define BMO_WHEEL_UP 6
#define BMO_WHEEL_DOWN 7
#define BMO_WHEEL_UP_REP 8
#define BMO_WHEEL_DOWN_REP 9
#define BMO_MAX 9
#define BINDS_WHEEL_REPEAT_MS 100u
#define BINDS_KEYS_MAX 6 // boot-keyboard report: 6 simultaneous keys

// MacroDef.flags: 0 = play once. BM_REPEAT is reserved for a future "repeat while held" mode, NOT implemented
// (the loader rejects non-zero flags).
#define BM_REPEAT 0x01u

// Chord value "None": the combination does nothing. 0xFE -- outside the mode range, and distinct from 0xFF,
// which means "no value" in cfg.bin (short file) and in rf_link's chord debounce. Kept out of config.h (the
// mode/PS enums there are frozen); config.cpp, rf_link.cpp and webusb_config.cpp gate on bindsChordValid().
#define CHORD_NONE 0xFE
static inline bool bindsChordValid(uint8_t m)
{
	return modeValid(m) || m == CHORD_NONE;
}

struct BindAction {
	uint8_t type; // BA_*
	uint8_t arg;
	uint32_t mask;
};

struct MacroStep {
	uint32_t mask; // TB_* bits held during this step (0 = pause)
	uint16_t ms; // step duration
};

struct MacroDef {
	uint8_t flags;
	uint8_t count; // 0 = macro not defined
	MacroStep step[BINDS_STEPS];
};

// The binds tables: one per emulated type, one for the Switch 2 modes (Joy-Con 2, Pro Controller 2: 14, 17, 18),
// one for Xbox Series X / Elite 2 GIP modes (modes 20, 21, 24, 25) and one for the GameCube modes (19, 26, 27).
#define BINDS_JC2 ET_COUNT
#define BINDS_XBSX (ET_COUNT + 1)
#define BINDS_GC (ET_COUNT + 2)
#define BINDS_TYPES (ET_COUNT + 3)
#define BINDS_RULES 16
// BindRule.src[1] of a one-button bind
#define BINDS_SRC_NONE 0xFF

// One bind: src[0] alone, or src[0] and src[1] held together, does act. A rule with act.type BA_NONE is unused
// (its sources read BINDS_SRC_NONE). A one-button bind takes its button for itself (the button no longer
// passes through); a two-button bind takes both only while both are held, and then a one-button bind on either
// does not fire. Each button alone passes through until the second arrives.
struct BindRule {
	uint8_t src[2];
	BindAction act;
};

struct BindsCfg {
	// No profile dimension: the profile model stays with btnmap (3 profiles per type, switched by the
	// modifier+prev/next gesture); binds are per type and ride along with the active profile of that type.
	BindRule rule[BINDS_TYPES][BINDS_RULES];
	MacroDef macro[BINDS_MACROS];
	// Analog pressure for the PS3 / Original Xbox modes (pressure.h), kept in this file so cfg.bin stays
	// byte-compatible with every earlier build.
	uint8_t pressure[PRESS_MODES][3];
};

extern BindsCfg g_binds;

// What bindsApply asks the USB keyboard / mouse to do for one slot, right now.
struct BindsKbm {
	uint8_t mods; // keyboard modifier byte
	uint8_t keys[BINDS_KEYS_MAX]; // pressed usages, 0 = free
	// mouse buttons, bit n = button n+1 (L R M Back Forward)
	uint8_t buttons;
	// notches to emit with THIS call (+ up); 0 on every other call
	int8_t wheel;
};

// Everything BA_NONE, no macros, pressure off.
void bindsInitDefaults(BindsCfg &c);

// Apply the binds of one slot to the raw buttons. etype = ET_* of the active mode, or BINDS_JC2 in mode 14
// (ET_NONE: unchanged).
// Call on every report (also repeats): macro playback follows nowMs, not button edges. All four paddles held
// (CHORD_BACK4) returns raw untouched. kbm (optional) is filled with the KEY / MOUSE state of the slot; it is
// all zero for ET_NONE and during the chord.
uint32_t bindsApply(uint8_t slot, uint32_t rawButtons, uint8_t etype,
		    uint32_t nowMs, BindsKbm *kbm = nullptr);
// Forget running macros / edge state (tests, and after a staged blob is applied).
void bindsResetRuntime();

// Set rule idx of table t; false (unchanged) when out of range. src1 = BINDS_SRC_NONE for one button; a
// two-button bind names two different sources. type BA_NONE clears the rule (the sources are ignored). A
// BA_MACRO arg is the 128+ slot code, a BA_COMBO / macro-step mask may not contain CHORD_BACK4 (paddle bits
// feed the mode chord).
bool bindsSetRule(BindsCfg &c, uint8_t t, uint8_t idx, uint8_t src0,
		  uint8_t src1, uint8_t type, uint8_t arg, uint32_t mask);
// The one-button bind of `source`: sets the rule that has it, or the first free one (BA_NONE removes it).
// False when out of range or the table is full.
bool bindsSetAction(BindsCfg &c, uint8_t t, uint8_t source, uint8_t type,
		    uint8_t arg, uint32_t mask);
// The rule of table t bound to src0 (+ src1), or nullptr.
const BindRule *bindsFind(const BindsCfg &c, uint8_t t, uint8_t src0,
			  uint8_t src1 = BINDS_SRC_NONE);
// Replace macro `idx` with n steps (n = 0 clears it); false when out of range.
bool bindsSetMacro(BindsCfg &c, uint8_t idx, const MacroStep *steps, uint8_t n);

// ---- blob: [0]=magic [1]=version [2..3]=payload length LE, payload, u16 checksum LE (sum of payload bytes) ----
// payload: rule[BINDS_TYPES][BINDS_RULES] as {src0, src1, type, arg, mask u32 LE}, macro[] as {flags, count,
//          16 x {mask u32 LE, ms u16 LE}}, then pressure[PRESS_MODES][3].
// Version 4 is this layout. Version 3 (one action per type per source, act[ET_COUNT][RS_COUNT] as {type, arg,
// mask u32 LE}, the same tail) still loads: each bound source becomes a one-button bind of its type, and the
// Joy-Con 2 table starts empty. Koutasora's v1/v2 blobs are REJECTED: this firmware never shipped them.
#define BINDS_MAGIC 0xB1
#define BINDS_VERSION 6
#define BINDS_VERSION_V5 5
#define BINDS_VERSION_V4 4
#define BINDS_VERSION_V3 3
#define BINDS_ACTION_BYTES 6
#define BINDS_RULE_BYTES (2 + BINDS_ACTION_BYTES)
#define BINDS_STEP_BYTES 6
#define BINDS_TAIL_BYTES \
	(BINDS_MACROS * (2 + BINDS_STEPS * BINDS_STEP_BYTES) + PRESS_MODES * 3)
#define BINDS_PAYLOAD_BYTES \
	(BINDS_TYPES * BINDS_RULES * BINDS_RULE_BYTES + BINDS_TAIL_BYTES)
#define BINDS_PAYLOAD_BYTES_V5 \
	((ET_COUNT + 2) * BINDS_RULES * BINDS_RULE_BYTES + BINDS_TAIL_BYTES)
#define BINDS_PAYLOAD_BYTES_V4 \
	((ET_COUNT + 1) * BINDS_RULES * BINDS_RULE_BYTES + BINDS_TAIL_BYTES)
#define BINDS_PAYLOAD_BYTES_V3 \
	(ET_COUNT * RS_COUNT * BINDS_ACTION_BYTES + BINDS_TAIL_BYTES)
#define BINDS_BLOB_BYTES_V3 (4 + BINDS_PAYLOAD_BYTES_V3 + 2)
#define BINDS_BLOB_BYTES_V4 (4 + BINDS_PAYLOAD_BYTES_V4 + 2)
#define BINDS_BLOB_BYTES_V5 (4 + BINDS_PAYLOAD_BYTES_V5 + 2)
#define BINDS_BLOB_BYTES (4 + BINDS_PAYLOAD_BYTES + 2)
static_assert(BINDS_BLOB_BYTES == 1692, "binds blob size (7 tables)");

// Returns BINDS_BLOB_BYTES, or 0 when cap is too small.
size_t bindsSerialize(const BindsCfg &c, uint8_t *buf, size_t cap);
// Validates fully (header, length, checksum, every field range); on failure returns false and leaves c untouched.
// Takes a version 3 blob too (see above).
bool bindsDeserialize(BindsCfg &c, const uint8_t *buf, size_t len);
// bindsDeserialize, but a bad blob yields the defaults. Returns true when the blob was valid.
bool bindsLoad(BindsCfg &c, const uint8_t *buf, size_t len);

// ---- WebUSB chunk transfer (ops 0x3B/0x3D) ----
#define BINDS_CHUNK 96
#define BINDS_CHUNKS ((BINDS_BLOB_BYTES + BINDS_CHUNK - 1) / BINDS_CHUNK)
// Copies chunk idx of the serialized blob into out (scratch = a BINDS_BLOB_BYTES workspace, so no big stack
// buffer on the usbd task), returns its length (0 = idx out of range).
uint8_t bindsReadChunk(const BindsCfg &c, uint8_t idx, uint8_t *scratch,
		       uint8_t *out);

// Staging buffer for the 0x3D/0x3E flow: chunks arrive one op at a time, idx 0 restarts.
struct BindsStage {
	uint8_t buf[BINDS_BLOB_BYTES];
	uint16_t staged; // bytes staged so far
};
// False on bad idx/length/order (idx 0 restarts staging).
bool bindsStageChunk(BindsStage &st, uint8_t idx, const uint8_t *data,
		     uint8_t len);
// Validate + copy the staged blob into c. False when incomplete or invalid (c untouched, stage cleared).
bool bindsStageCommit(BindsStage &st, BindsCfg &c);

// ---- live-state frame body (0xB9, 25 bytes) ----
// o[0..3] raw buttons LE, o[4..7] buttons after binds LE, o[8] lt, o[9] rt, o[10..17] sticks s16 LE x4,
// o[18] active mapping profile, o[19] slot, o[20] etype, o[21] linked, o[22] battery %, o[23] battery state,
// o[24] host byte (kbm_fw.h).
void bindsLiveBody(uint8_t *o, uint32_t raw, uint32_t out, uint8_t lt,
		   uint8_t rt, const int16_t sticks[4], uint8_t profile,
		   uint8_t slot, uint8_t etype, uint8_t linked, uint8_t batt,
		   uint8_t battState, uint8_t hostByte);
