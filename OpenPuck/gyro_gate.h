// gyro_gate.h -- the gyro rates a mode should report: grip-gated and dampened.
//
// The controller's raw gyro lands in g_in (rf_link.cpp decode). Two settings reshape it before any
// host-facing report is built from it:
//   - grip-sense activation (g_gyroGate, per emulated type): the rates read as zero while the chosen
//     grip-touch condition is not met, so an untouching hand can't shake the aim;
//   - dampening (g_gyroDamp*, emulated types and the Lizard gyro mouse): the rates scale down while
//     selected button groups are held and for a short hold after release.
// DirectInput and SInput get neither: they report the measured rates.
// The transform is applied AT READ TIME by gyroSlotRates(), not by rewriting g_in: every mode calls it
// with the slot it is about to report, so the shared decode stays untouched and repeated reads cannot
// compound the scaling. Steam mode forwards the raw report verbatim and never calls this.
#pragma once
#include <stdint.h>

struct GyroRates {
	int16_t gx, gy, gz;
};

// The gyro rates to report for the slot's latest decoded input, after the grip gate and dampening.
// Pure: g_in is not modified. An out-of-range slot reads as zeros.
GyroRates gyroSlotRates(int slot);
