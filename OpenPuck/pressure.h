// pressure.h -- analog trigger -> pressure of one button, for the PS3 (DS3) and Original Xbox modes.
//
// Both report an analog pressure byte per face button, and some games use it (MGS2: a light press on Square
// aims, a full press fires). A trigger chosen here drives that byte of a chosen button instead of acting as
// L2/R2. Pure logic, no Arduino, so tests/pressure builds it on the host; the two modes only call it.
#pragma once
#include <stdint.h>

#define PRESS_PS3 0
#define PRESS_XOG 1
#define PRESS_MODES 2

// Source trigger.
#define PRESS_SRC_LT 0
#define PRESS_SRC_RT 1
// The trackpads, each cut into four by an X: the left pad's top / right / bottom / left quarter is D-pad
// Up / Right / Down / Left and the right pad's is the face button in that place (Triangle / Circle / Cross /
// Square, Y / B / A / X), each pressed as hard as the pad is pressed (the target is not used). The pads do
// nothing else in the mode then (no D-pad, stick or click of their own); the triggers stay L2/R2.
#define PRESS_SRC_PADS 2
// The controller's pad pressure (u16, SDL's full scale 32768) at which a press reads full. It is taken
// again from where the pad's click goes in, so a pad pressed to its click reads full whatever its scale.
#define PRESS_PAD_FULL 32768u
// a click under this pressure is not taken as the pad's full scale (noise, or a click from the edge)
#define PRESS_PAD_FULL_MIN 1024u

// PS3 targets (output buttons, after the A/B swap: Square is Square on the host).
#define PRESS_PS3_SQUARE 0
#define PRESS_PS3_TRIANGLE 1
#define PRESS_PS3_CIRCLE 2
#define PRESS_PS3_CROSS 3
#define PRESS_PS3_L1 4
#define PRESS_PS3_R1 5
#define PRESS_PS3_UP 6
#define PRESS_PS3_RIGHT 7
#define PRESS_PS3_DOWN 8
#define PRESS_PS3_LEFT 9
#define PRESS_PS3_COUNT 10

// Original Xbox targets, in the order of the report fields passed to pressureXogApply.
#define PRESS_XOG_A 0
#define PRESS_XOG_B 1
#define PRESS_XOG_X 2
#define PRESS_XOG_Y 3
#define PRESS_XOG_WHITE 4
#define PRESS_XOG_BLACK 5
#define PRESS_XOG_COUNT 6

// The PS3 digital bit of the target comes on from this pressure. Low, so that a light press already holds
// the button (a game reading only the bit sees it), but above the noise of the trigger at rest.
#define PRESS_DIGITAL_MIN 10

struct PressureCfg {
	uint8_t on; // 0/1
	uint8_t src; // PRESS_SRC_*
	uint8_t target; // PRESS_PS3_* / PRESS_XOG_*
};
extern PressureCfg g_pressCfg[PRESS_MODES];

// in-range check for one field: k 0 = on, 1 = src, 2 = target
bool pressureFieldValid(uint8_t mode, uint8_t k, uint8_t v);
// Loads a stored triple. 0xFF (a cfg.bin that predates the setting) or any out-of-range value gives the
// default: off.
void pressureCfgLoad(PressureCfg *c, uint8_t mode, const uint8_t raw[3]);

// Takes the source trigger out of the L2/R2 path: returns its analog value (0 if the setting is off), zeroes
// that trigger in *lt / *rt and drops its click bit from *buttons (TB_*, before any back-paddle remap, so a
// paddle remapped to L2/R2 still works). Setting off: returns 0 and changes nothing.
uint8_t pressureTake(const PressureCfg *c, uint32_t *buttons, uint8_t *lt,
		     uint8_t *rt);

// DS3 input payload (48 B, ds3Build): raises the target's pressure byte to at least pv and sets its digital bit
// from PRESS_DIGITAL_MIN. A physical press (0xFF) stays 0xFF. Setting off: no change.
void pressurePs3Apply(const PressureCfg *c, uint8_t pv, uint8_t out[48]);

// Original Xbox: f = {a, b, x, y, white, black} pressure bytes of the report.
void pressureXogApply(const PressureCfg *c, uint8_t pv, uint8_t *const f[6]);

// PRESS_SRC_PADS: the pressure of each quarter, [0] the left pad (D-pad), [1] the right pad (face buttons),
// each { top, right, bottom, left }.
struct PadPress {
	uint8_t v[2][4];
};
// A pad's pressure as 0..255: a click is full, and sets the full scale for that pad from then on.
uint8_t pressurePadLevel(uint8_t pad, uint16_t p, bool click);
// back to PRESS_PAD_FULL (tests)
void pressurePadReset();
// Setting on with PRESS_SRC_PADS: fills *pp from the pads (x, y as in the report, y up; p the pad pressure)
// and takes the pads' touch and click bits out of *buttons, so nothing else uses them. Returns false (and
// changes nothing, *pp all zero) otherwise.
bool pressurePadsTake(const PressureCfg *c, uint32_t *buttons, int16_t lpx,
		      int16_t lpy, uint16_t lpp, int16_t rpx, int16_t rpy,
		      uint16_t rpp, PadPress *pp);
// DS3 payload: raises each quarter's pressure byte (D-pad, Triangle / Circle / Cross / Square) and sets its
// digital bit from PRESS_DIGITAL_MIN.
void pressurePadsPs3Apply(const PadPress *pp, uint8_t out[48]);
// Original Xbox: raises the face bytes f = {a, b, x, y} and returns the D-pad as bits (1 up, 2 right, 4 down,
// 8 left) from PRESS_DIGITAL_MIN; its D-pad has no pressure.
uint8_t pressurePadsXogApply(const PadPress *pp, uint8_t *const f[4]);
