// jc2_motion.h -- live IMU for the Joy-Con 2 console report (mode 14).
//
// Report 0x07/0x08 carries a 30-byte motion block. Its first 4 bytes (sample
// index, tick count, type 0x0C) are written by libjoycon2; this module builds
// the remaining 26 bytes from the Steam Controller's IMU: a projective unit
// quaternion of the integrated gyro (pivot index + three Q1.24 ratios),
// Q16.16 body-frame accelerometer axes (4096 = 1 g) and a temperature word.
// The layout matches the Switch 2 Pro Controller's 0x09 motion block
// (crazynoob458/openpuck mode_switch_pro2.cpp, AGPL-3.0 like this project)
// and decodes the captured libjoycon2 blobs to unit quaternions with |a| = 1 g.
// Console acceptance of live values is unverified on hardware.
#pragma once
#include <stdint.h>

#define JC2_MOTION_LEN 26
#define JC2_MOTION_SIDES 2
#define JC2_MOTION_RIGHT 0
#define JC2_MOTION_LEFT 1

// The console turns a Joy-Con 2 into a mouse only when it lies on its side.
// While the pad drives the mouse the right side reports this pose: gravity on
// body +X (the captured libjoycon2 mouse-rail sample) and no rotation.
#define JC2_MOUSE_POSE_BLEND_US 32000u

struct Jc2Motion {
	float q[JC2_MOTION_SIDES][4];
	// 0 = live accelerometer, 1 = mouse pose (right side only)
	float lock;
	uint32_t lastUs;
	bool started;
};

// Per-side sign of the Switch-frame X/Y/Z axes, +1 or -1. Defaults: right
// +X +Y +Z, left +X -Y -Z (the Switch 1 Joy-Con L convention); provisional
// until checked on a console, adjustable with the JC2_IMU console command.
extern int8_t g_jc2ImuSign[JC2_MOTION_SIDES][3];

void jc2MotionReset(Jc2Motion *m);

// SC2 frame in: gyro 16.384 counts per deg/s, accel 16384 = 1 g.
// lock = the right Joy-Con is acting as a mouse this frame.
void jc2MotionStep(Jc2Motion *m, const int16_t gyr[3], bool lock,
		   uint32_t nowUs);

void jc2MotionEncode(const Jc2Motion *m, uint8_t side, const int16_t acc[3],
		     uint8_t out[JC2_MOTION_LEN]);

// SC2 axes -> one side's Switch-frame axes (counts unchanged)
void jc2MotionAxes(uint8_t side, const int16_t in[3], int32_t out[3]);

// Decode a motion block back to a quaternion and accel in g (host tests)
bool jc2MotionDecode(const uint8_t in[JC2_MOTION_LEN], float q[4],
		     float accG[3]);
