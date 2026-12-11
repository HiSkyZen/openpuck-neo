// gc_octagon.h -- the GameCube modes' virtual octagonal gate, notches and their haptic events (host-testable).
//
// GameCube modes 19 / 26 / 27 only (nintendo_input.cpp gcInputFromSlot). A GameCube stick moves inside an
// octagonal gate with notches at its eight corners; this recreates that in software for the Steam Controller's
// physical sticks and for a trackpad mapped to a stick (PS_LEFT = Main Stick, PS_RIGHT = C-Stick):
//  - Octagonal Gate: the output is held inside an octagon whose corners point at 0, 45, ..., 315 degrees. The
//    radius along any direction comes from the side between the two corners around it (a line, not a per-axis
//    clamp), so a push between two corners is clamped onto that side. Small inputs pass unchanged.
//  - Virtual Notches: near the rim (snap radius) an input within the entry angle of a corner is turned onto
//    that corner; it stays latched until it leaves the exit angle (hysteresis), and between the two angles the
//    pull fades out so leaving a notch has no step.
//  - Haptic events: entering a notch (and, optionally, leaving one), and for a trackpad the first contact with
//    the gate's edge. Each fires once on the transition, never while held, at most once per GCO_COOLDOWN_MS per
//    stick. A physical stick's events go to the trackpad on its side (Main left, C right); a trackpad's go to
//    the trackpad that was touched, whichever stick it drives.
//  - Source: while a trackpad assigned to a stick is touched its whole X / Y vector drives that stick (the
//    other modes blend per axis, padStickBlend); two pads on one stick: the one touched last wins, the left pad
//    on a tie. Lifting the finger hands the stick back to the physical stick at once and clears that pad's state.
//
// Coordinates are normalized: 1.0 = full deflection (int16 32767). Only multiplies, compares and one sqrtf per
// stick per frame; no allocation, no blocking. gc_octagon_fw.cpp feeds it the live input and plays the events.
#pragma once
#include <stdint.h>

// the stick a setting block is for
enum { GCO_MAIN = 0, GCO_C = 1, GCO_STICKS = 2 };
// the source of a stick's output
enum { GCO_SRC_STICK = 0, GCO_SRC_LPAD = 1, GCO_SRC_RPAD = 2 };
// haptic event types
enum { GCO_EV_NOTCH = 0, GCO_EV_EDGE = 1, GCO_EV_EXIT = 2 };
// the trackpad actuator an event plays on (haptics.h HSIDE_LPAD / HSIDE_RPAD)
enum { GCO_SIDE_L = 0, GCO_SIDE_R = 1 };

// repeat limit per stick: a second event inside this window is dropped
#define GCO_COOLDOWN_MS 40u
// the edge contact lets go this far (fraction of the gate radius) inside where it fired
#define GCO_EDGE_HYST 0.06f
// a notch also lets go when the input falls this far below the snap radius
#define GCO_RADIUS_HYST 0.04f
// the widest exit angle: half the 45 degrees between two corners
#define GCO_ANGLE_MAX 22u

// Trackpad -> stick normalization. The pads report s16 around 0 like the sticks, but a round pad only reaches
// full scale on an axis at its rim: full deflection is set at `reach` of the pad's radius on each axis, with the
// centre offset first. The same constants for both pads.
struct GcoPadCal {
	float cx, cy; // centre, in pad units
	float sx, sy; // pad units per 1.0 of stick, per axis
};
extern const GcoPadCal kGcoPadCal;

// One stick's settings (profset.h PSF_GO_*), as stored: percent, degrees and milliseconds.
struct GcoSettings {
	uint8_t gate; // Octagonal Gate on
	uint8_t snap; // Virtual Notches: turn the output onto the corner
	uint8_t notchHap; // Notch Haptics
	uint8_t edgeHap; // Edge Haptics (trackpad only)
	uint8_t exitHap; // a weaker pulse on leaving a notch
	uint8_t enterDeg; // notch entry half-angle, 1..GCO_ANGLE_MAX-1
	uint8_t exitDeg; // notch exit half-angle, > enterDeg, ..GCO_ANGLE_MAX
	uint8_t radiusPct; // snap / notch radius, % of the gate radius
	uint8_t diagPct; // diagonal corner radius, % of the axis corners
	uint8_t edgePct; // edge contact point, % of the gate radius
	uint8_t strength; // haptic strength, % (0x83 gain via gcoGainDb)
	uint8_t durMs; // haptic length, ms
};
#define GCO_DEFAULT_SETTINGS { 1, 1, 1, 1, 0, 4, 7, 90, 100, 100, 35, 18 }

// The ranges each setting takes (the panel's and profset's)
#define GCO_ENTER_MIN 1u
#define GCO_RADIUS_MIN 50u
#define GCO_RADIUS_MAX 100u
#define GCO_DIAG_MIN 70u
#define GCO_DIAG_MAX 100u
#define GCO_EDGE_MIN 80u
#define GCO_EDGE_MAX 100u
#define GCO_STRENGTH_MIN 5u
#define GCO_STRENGTH_MAX 100u
#define GCO_DUR_MIN 5u
#define GCO_DUR_MAX 60u

// The geometry a setting block gives, precomputed once per change.
struct GcoGeom {
	bool gate, snap,
		detect; // detect: notches tracked (snap, notch or exit haptics)
	float diag; // diagonal corner radius
	float nx[8], ny[8],
		c[8]; // octant k's side: points p with nx*x + ny*y <= c are inside
	float enterSin2, exitSin2; // sin^2 of the half-angles
	float exitCos; // cos of the exit angle (the far side of a corner is never "within" it)
	float radius, edge; // fractions of the gate radius
};
void gcoGeomFrom(const GcoSettings &s, GcoGeom *g);

// The direction of corner k (0 = +x, counter-clockwise in 45 degree steps), unit length.
void gcoCorner(uint8_t k, float *ux, float *uy);
// Octant 0..7 of (x, y): k covers [k * 45, (k + 1) * 45) degrees.
uint8_t gcoOctant(float x, float y);
// |p| over the gate radius along p's direction (1 = on the edge); with the gate off, plain |p|.
float gcoRho(const GcoGeom &g, float x, float y);

// What a stick (or a pad) remembers between frames.
struct GcoTrack {
	int8_t notch; // -1 or the corner it is latched to
	bool edge; // past the edge contact point
};
static inline void gcoTrackReset(GcoTrack *t)
{
	t->notch = -1;
	t->edge = false;
}

// One input through the gate: (x, y) in, the output and the transitions out. rawRho is |input| over the gate
// radius before any clamp, which is what the edge contact is judged on (the clamped output never passes 1).
struct GcoMapOut {
	float x, y;
	float rawRho;
	int8_t notch; // the latched corner after this frame, -1 none
	bool notchIn; // entered a notch (a new corner) this frame
	bool notchOut; // left a notch this frame
	bool edgeIn; // reached the edge contact point this frame
};
GcoMapOut gcoMap(const GcoGeom &g, GcoTrack *t, float x, float y);

// ---- the per-slot frame: source choice, the gate on both sticks, and the haptic events ----
struct GcoFrameIn {
	int16_t stick[GCO_STICKS]
		     [2]; // physical sticks after the deadzone: Main (left), C (right)
	int16_t pad[2][2]; // left, right trackpad coordinates
	bool touch[2]; // left, right trackpad touched
	uint8_t padStick
		[2]; // left, right pad's assignment (config.h PS_*: PS_LEFT 1 = Main, PS_RIGHT 2 = C)
};
struct GcoEvent {
	uint8_t type; // GCO_EV_*
	uint8_t side; // GCO_SIDE_*: the actuator
	uint8_t stick; // GCO_MAIN / GCO_C
};
#define GCO_MAX_EVENTS 4
struct GcoFrameOut {
	int16_t stick[GCO_STICKS][2];
	uint8_t src[GCO_STICKS]; // GCO_SRC_*
	uint8_t nEvents;
	GcoEvent ev[GCO_MAX_EVENTS];
};
// One controller slot's memory (one per GameCube Adapter port; nothing shared between slots).
struct GcoSlot {
	GcoTrack stick
		[GCO_STICKS]; // the physical sticks, tracked even while a pad drives the output
	GcoTrack pad[2]; // the trackpads, from touch-down to release
	bool touch[2];
	uint32_t touchSeq
		[2]; // order of the last touch-down, for "the pad touched last wins"
	uint32_t seq;
	uint8_t src[GCO_STICKS];
	uint32_t lastEvMs[GCO_STICKS];
	bool evArmed[GCO_STICKS]; // false until the first event (no cooldown before it)
	uint8_t padStick[2]; // assignment the pad tracks belong to
};
void gcoSlotReset(GcoSlot *s);
void gcoFrame(GcoSlot *s, const GcoFrameIn &in, const GcoGeom geom[GCO_STICKS],
	      const GcoSettings set[GCO_STICKS], uint32_t nowMs,
	      GcoFrameOut *out);

// UI strength (percent) -> the 0x83 tone's gain in dB: a square-root curve from -30 dB (0 %) to +6 dB (100 %),
// so the low end of the slider is not all inaudible. Clamped to that range.
int8_t gcoGainDb(uint8_t pct);
// the tone of each event type: frequency (Hz) and the gain below the notch's (dB)
#define GCO_NOTCH_HZ 250u
#define GCO_EDGE_HZ 125u
#define GCO_EDGE_DB_BELOW 6
#define GCO_EXIT_HZ 250u
#define GCO_EXIT_DB_BELOW 10
