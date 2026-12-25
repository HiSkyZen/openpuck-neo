// sc2_frame.cpp -- see sc2_frame.h
// Runs inside the BLE modes' radio gap and the 250 Hz poll: -O2 like rf_link.cpp.
#pragma GCC optimize("O2")

#include "sc2_frame.h"

// buttons, triggers, sticks and pads end at byte 27
#define SC2_INPUT_MIN 28u
#define SC2_INPUT_IMU 46u
#define SC2_INPUT_QUAT 54u

Sc2FrameWalk::Sc2FrameWalk(uint8_t *frame, size_t cap)
	: m_frame(frame)
	, m_idx(3)
	, m_end(cap ? frame[0] + 2 : 0)
{
	if (m_end > (int)cap)
		m_end = (int)cap;
}

static Sc2RecordKind recordKind(uint8_t tag, const uint8_t *body, uint8_t len)
{
	if (tag == 2)
		return SC2_REC_RESULT;
	if (tag == 4)
		return SC2_REC_RESPONSE;
	if (tag != 6)
		return SC2_REC_OTHER;
	switch (body[0]) {
	case SC2_REP_STATE:
	case SC2_REP_STATE_QUAT:
		return len >= SC2_INPUT_MIN ? SC2_REC_INPUT : SC2_REC_REPORT;
	case OPK_TRITON_REPORT_STATE_TIMESTAMP:
		return len == SC2_INPUT_IMU ? SC2_REC_INPUT : SC2_REC_REPORT;
	case SC2_REP_BATTERY:
	case SC2_REP_EVENT:
		return len >= 2 ? SC2_REC_STATUS : SC2_REC_REPORT;
	default:
		return SC2_REC_REPORT;
	}
}

bool Sc2FrameWalk::next(Sc2Record *out)
{
	if (m_idx + 1 >= m_end)
		return false;
	const uint8_t len = m_frame[m_idx];
	uint8_t *const body = &m_frame[m_idx + 2];
	if (!len || m_idx + 2 + len > m_end) {
		m_idx = m_end;
		return false;
	}
	out->kind = recordKind(m_frame[m_idx + 1], body, len);
	out->len = len;
	out->body = body;
	m_idx += len + 2;
	return true;
}

void sc2DecodeInput(uint8_t slot, const uint8_t *rep, uint8_t len,
		    PuckInput *in)
{
	if (len < SC2_INPUT_MIN)
		return;
	const bool ts47 = rep[0] == OPK_TRITON_REPORT_STATE_TIMESTAMP;
	in->lt = trigU8(u16off(rep, 4));
	in->rt = trigU8(u16off(rep, 6));
	in->lx = (int16_t)s16off(rep, 8);
	in->ly = (int16_t)s16off(rep, 10);
	in->rx = (int16_t)s16off(rep, 12);
	in->ry = (int16_t)s16off(rep, 14);
	// 0x47 has a trackpad timestamp in front of the pads; each pad's pressure follows its Y
	const int pad = ts47 ? 18 : 16;
	in->lpx = (int16_t)s16off(rep, pad);
	in->lpy = (int16_t)s16off(rep, pad + 2);
	in->lpp = (uint16_t)u16off(rep, pad + 4);
	in->rpx = (int16_t)s16off(rep, pad + 6);
	in->rpy = (int16_t)s16off(rep, pad + 8);
	// the right pad's pressure is bytes 28..29 (0x42 / 0x45) or 30..31 (0x47)
	in->rpp = len >= pad + 14 ? (uint16_t)u16off(rep, pad + 10) : 0;

	if (len < SC2_INPUT_IMU)
		return;
	if (ts47) {
		// a wrapping 16-bit clock in 32 us units
		in->imuTimestampUs = tritonTimestamp47Us(
			slot, (uint16_t)(rep[32] | (rep[33] << 8)));
	} else {
		tritonTimestamp47Reset(slot);
		in->imuTimestampUs =
			(uint32_t)rep[30] | ((uint32_t)rep[31] << 8) |
			((uint32_t)rep[32] << 16) | ((uint32_t)rep[33] << 24);
	}
	imuFrom45(rep, &in->ax, &in->ay, &in->az, &in->gx, &in->gy, &in->gz);

	// w, x, y, z as s16 Q15. Older controller firmware sends identity, and it freezes with the IMU stream off.
	if (rep[0] == SC2_REP_STATE_QUAT && len >= SC2_INPUT_QUAT) {
		in->qw = (int16_t)s16off(rep, 44);
		in->qx = (int16_t)s16off(rep, 46);
		in->qy = (int16_t)s16off(rep, 48);
		in->qz = (int16_t)s16off(rep, 50);
	}
}
