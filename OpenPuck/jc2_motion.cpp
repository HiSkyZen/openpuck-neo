// jc2_motion.cpp -- live IMU for the Joy-Con 2 console report, see jc2_motion.h
#include "jc2_motion.h"
#include <math.h>
#include <string.h>

int8_t g_jc2ImuSign[JC2_MOTION_SIDES][3] = { { 1, 1, 1 }, { 1, -1, -1 } };
int8_t g_jc2MousePoseX[JC2_MOTION_SIDES] = { 1, -1 };

// rad/s per SC2 gyro count: 2000 deg/s full scale over int16
#define JC2_GYRO_RAD_PER_COUNT (3.14159265f / 180.0f / 16.384f)
// a frame gap longer than this is a stall, not motion: do not integrate it
#define JC2_MAX_DT_US 20000u
// the captured libjoycon2 mouse-rail sample's accel, Q16.16 at 4096 = 1 g
static const int32_t MOUSE_ACC_Q16[3] = { 0x0FBEB810, (int32_t)0xFE99C88E,
					  (int32_t)0xFF56F89C };
// temperature word of the captured mouse-rail sample
#define JC2_TEMP_WORD 0x0400u

void jc2MotionReset(Jc2Motion *m)
{
	memset(m, 0, sizeof(*m));
	for (int s = 0; s < JC2_MOTION_SIDES; s++)
		m->q[s][0] = 1.0f;
}

void jc2MotionAxes(uint8_t side, const int16_t in[3], int32_t out[3])
{
	const int8_t *sg = g_jc2ImuSign[side & 1u];

	// Switch frame from the SC2 frame, the same rotation report 0x05 uses:
	// X <- +y, Y <- -x, Z <- +z
	out[0] = sg[0] * (int32_t)in[1];
	out[1] = sg[1] * -(int32_t)in[0];
	out[2] = sg[2] * (int32_t)in[2];
}

static void integrate(float q[4], const int32_t g[3], float dt)
{
	float h = 0.5f * dt * JC2_GYRO_RAD_PER_COUNT;
	float hx = g[0] * h, hy = g[1] * h, hz = g[2] * h;
	float n0 = q[0] - q[1] * hx - q[2] * hy - q[3] * hz;
	float n1 = q[1] + q[0] * hx + q[2] * hz - q[3] * hy;
	float n2 = q[2] + q[0] * hy - q[1] * hz + q[3] * hx;
	float n3 = q[3] + q[0] * hz + q[1] * hy - q[2] * hx;
	float n = sqrtf(n0 * n0 + n1 * n1 + n2 * n2 + n3 * n3);

	if (n < 1e-6f) {
		q[0] = 1.0f;
		q[1] = q[2] = q[3] = 0.0f;
		return;
	}
	q[0] = n0 / n;
	q[1] = n1 / n;
	q[2] = n2 / n;
	q[3] = n3 / n;
}

void jc2MotionStep(Jc2Motion *m, const int16_t gyr[3],
		   const bool lock[JC2_MOTION_SIDES], uint32_t nowUs)
{
	if (!m->started) {
		m->started = true;
		m->lastUs = nowUs;
		for (uint8_t s = 0; s < JC2_MOTION_SIDES; s++)
			m->lock[s] = lock[s] ? 1.0f : 0.0f;
		return;
	}
	uint32_t dtUs = nowUs - m->lastUs;
	m->lastUs = nowUs;
	if (dtUs > JC2_MAX_DT_US)
		dtUs = 0;
	float dt = dtUs * 1e-6f;

	// The pose eases in and out instead of stepping: an instant jump in
	// the reported gravity reads to the console as a jolt.
	float step = (float)dtUs / JC2_MOUSE_POSE_BLEND_US;
	for (uint8_t s = 0; s < JC2_MOTION_SIDES; s++) {
		float *l = &m->lock[s];
		if (lock[s])
			*l = *l + step > 1.0f ? 1.0f : *l + step;
		else
			*l = *l - step < 0.0f ? 0.0f : *l - step;

		// A mouse lying on the table does not turn: hold that side's
		// orientation while locked, and continue from it on release so
		// the console sees no rotation spike either way.
		if (lock[s])
			continue;
		int32_t g[3];
		jc2MotionAxes(s, gyr, g);
		integrate(m->q[s], g, dt);
	}
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

void jc2MotionEncode(const Jc2Motion *m, uint8_t side, const int16_t acc[3],
		     uint8_t out[JC2_MOTION_LEN])
{
	uint8_t s = side & 1u;
	const float *q = m->q[s];

	uint8_t pivot = 0;
	for (uint8_t i = 1; i < 4; i++)
		if (fabsf(q[i]) > fabsf(q[pivot]))
			pivot = i;
	out[0] = pivot;
	// The other three components as ratios to the largest, so each fits
	// in [-1, 1]; offset by 2^24 to store them unsigned.
	uint32_t u[3];
	for (uint8_t i = 0; i < 3; i++) {
		float r = q[(pivot + 1u + i) & 3u] / q[pivot];
		int32_t v = (int32_t)lrintf(r * 16777216.0f);
		if (v < -16777216)
			v = -16777216;
		else if (v > 16777215)
			v = 16777215;
		u[i] = (uint32_t)(v + 0x01000000);
	}
	put32(&out[1], u[0] << 1);
	put32(&out[5], (u[1] & 0x03FFFFFFu) | ((u[2] & 1u) << 31));
	uint32_t w2 = u[2] >> 1;
	out[9] = (uint8_t)w2;
	out[10] = (uint8_t)(w2 >> 8);
	out[11] = (uint8_t)(w2 >> 16);

	int32_t a[3];
	jc2MotionAxes(s, acc, a);
	float lock = m->lock[s];
	for (uint8_t i = 0; i < 3; i++) {
		// SC2 16384 = 1 g -> Q16.16 at 4096 = 1 g: x/4 * 65536
		float live = (float)a[i] * 16384.0f;
		float pose = (float)MOUSE_ACC_Q16[i];
		if (i == 0)
			pose *= g_jc2MousePoseX[s];
		float v = live + (pose - live) * lock;
		put32(&out[12 + 4 * i], (uint32_t)(int32_t)lrintf(v));
	}
	out[24] = (uint8_t)(JC2_TEMP_WORD & 0xFFu);
	out[25] = (uint8_t)(JC2_TEMP_WORD >> 8);
}

bool jc2MotionDecode(const uint8_t in[JC2_MOTION_LEN], float q[4],
		     float accG[3])
{
	uint8_t pivot = in[0];
	if (pivot > 3)
		return false;
	uint32_t w0 = get32(&in[1]), w1 = get32(&in[5]);
	uint32_t w2 = (uint32_t)in[9] | ((uint32_t)in[10] << 8) |
		      ((uint32_t)in[11] << 16);
	uint32_t u[3] = { w0 >> 1, w1 & 0x03FFFFFFu, (w2 << 1) | (w1 >> 31) };
	float c[4];
	c[pivot] = 1.0f;
	for (uint8_t i = 0; i < 3; i++)
		c[(pivot + 1u + i) & 3u] =
			((int32_t)u[i] - 0x01000000) / 16777216.0f;
	float n = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
	for (uint8_t i = 0; i < 4; i++)
		q[i] = c[i] / n;
	for (uint8_t i = 0; i < 3; i++)
		accG[i] = (float)(int32_t)get32(&in[12 + 4 * i]) / 65536.0f /
			  4096.0f;
	return true;
}
