#include "gyro_gate.h"
#include "config.h"
#include "triton.h"
#include <Arduino.h>

// true if gyro may reach the host for this button word under the active grip-sense setting
// (g_gyroGate, config.h GYRO_*). TB_LGRIP/TB_RGRIP are the capacitive grip-touch bits (triton.h).
static bool gyroGateOpen(uint32_t b)
{
	const bool l = (b & TB_LGRIP) != 0, r = (b & TB_RGRIP) != 0;
	switch (g_gyroGate) {
	case GYRO_GRIP_EITHER:
		return l || r;
	case GYRO_GRIP_BOTH:
		return l && r;
	case GYRO_GRIP_LEFT:
		return l;
	case GYRO_GRIP_RIGHT:
		return r;
	default:
		return true;
	}
}

// true if any button group selected in g_gyroDampBtns is pressed on this input. The triggers count as
// pulled past GYRO_DAMP_TRIG_MIN or fully clicked (TB_L2/R2 -- the mode's digital trigger view).
static bool gyroDampPressed(const PuckInput &in)
{
	const uint32_t b = in.buttons;
	const uint8_t g = g_gyroDampBtns;
	if ((g & GYRO_DAMP_TRIGGERS) &&
	    (in.lt > GYRO_DAMP_TRIG_MIN || in.rt > GYRO_DAMP_TRIG_MIN ||
	     (b & (TB_L2 | TB_R2))))
		return true;
	if ((g & GYRO_DAMP_BUMPERS) && (b & (TB_LB | TB_RB)))
		return true;
	if ((g & GYRO_DAMP_FACE) && (b & (TB_A | TB_B | TB_X | TB_Y)))
		return true;
	if ((g & GYRO_DAMP_BACK) && (b & (TB_L4 | TB_L5 | TB_R4 | TB_R5)))
		return true;
	if ((g & GYRO_DAMP_STICKS) && (b & (TB_L3 | TB_R3)))
		return true;
	if ((g & GYRO_DAMP_DPAD) && (b & (TB_DUP | TB_DDN | TB_DLF | TB_DRT)))
		return true;
	if ((g & GYRO_DAMP_PADS) && (b & (TB_LPADC | TB_RPADC)))
		return true;
	return false;
}

// Per-slot time of the last dampening press and whether one has happened, for the release hold.
// Updated only when a mode reads that slot's rates; a press while nobody reads produces no output
// anyway, and the hold window is time-based, so a stale timestamp simply reads as "no damp".
static uint32_t g_gyroDampLastMs[NSLOT];
static bool g_gyroDampSeen[NSLOT];

static int16_t dampScale(int16_t v)
{
	return (int16_t)((int32_t)v * g_gyroDampPct / 100);
}

GyroRates gyroSlotRates(int slot)
{
	GyroRates r = { 0, 0, 0 };
	if (slot < 0 || slot >= NSLOT)
		return r;
	const PuckInput &in = g_in[slot];

	// The grip gate applies to the emulated types only: Steam/Lizard/SInput/DInput are ET_NONE and keep
	// their raw gyro (Lizard gates its gyro mouse per binding, lizard_map.h LZ_GYRO_*). It closes on the
	// CURRENT button word, so a short frame that holds the last IMU cannot leak a stale non-zero rate
	// after the grip is released. Only the rates are zeroed; the accelerometer passes (read from g_in
	// directly), so the host keeps its gravity vector.
	if (g_etype != ET_NONE && !gyroGateOpen(in.buttons))
		return r;

	r.gx = in.gx;
	r.gy = in.gy;
	r.gz = in.gz;

	// Dampening: scale the rates while a selected button is down and for g_gyroDampHold x 10 ms after
	// it's released (a trigger's release kicks the aim too). It belongs to the emulated types and the
	// Lizard gyro mouse. The other ET_NONE modes (DirectInput, SInput) report the gyro as measured: they
	// have no profile of their own, and the shared settings they would otherwise borrow are another
	// mode's (profset_fw.cpp psSharedKind falls back to the Xbox kind).
	if (g_etype == ET_NONE && g_usbMode != MODE_LIZARD)
		return r;
	if (!g_gyroDampBtns)
		return r;
	const uint32_t nowMs = millis();
	bool damp = false;
	if (gyroDampPressed(in)) {
		g_gyroDampLastMs[slot] = nowMs;
		g_gyroDampSeen[slot] = true;
		damp = true;
	} else if (g_gyroDampSeen[slot] &&
		   (uint32_t)(nowMs - g_gyroDampLastMs[slot]) <
			   (uint32_t)g_gyroDampHold * 10u) {
		damp = true;
	}
	if (damp) {
		r.gx = dampScale(r.gx);
		r.gy = dampScale(r.gy);
		r.gz = dampScale(r.gz);
	}
	return r;
}
