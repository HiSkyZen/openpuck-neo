// ns2_ble.cpp -- see ns2_ble.h
#include "ns2_ble.h"
#include <string.h>

uint16_t ns2BleCommand(Ns2BleState *s, uint8_t side, const uint8_t *cmd,
		       uint16_t len, uint8_t *resp, jc2_ext_effects_t *eff,
		       jc2_bond_t *bond)
{
	Ns2Dev *d = &s->dev;
	side &= 1u;
	const uint16_t n = ns2HandleCmd(d, cmd, len, resp);
	if (d->hasHost &&
	    (!bond->has_host || memcmp(bond->host_addr, d->hostAddr, 6))) {
		memcpy(bond->host_addr, d->hostAddr, 6);
		bond->has_host = 1u;
	}
	if (d->hasLtk &&
	    (!bond->has_ltk[side] || memcmp(bond->ltk[side], d->ltk, 16))) {
		memcpy(bond->ltk[side], d->ltk, 16);
		bond->has_ltk[side] = 1u;
	}
	if (d->bondNew) {
		d->bondNew = false;
		eff->bond_updated = true;
	}
	if (d->ledsNew) {
		d->ledsNew = false;
		eff->led_updated = true;
		eff->led_mask = d->playerLeds;
	}
	eff->stream_on = ns2Streaming(d);
	return n;
}

uint16_t ns2BleInput(Ns2BleState *s, uint16_t handle, const jc2_input_t *in,
		     uint8_t *out, uint16_t maxLen, uint32_t nowUs)
{
	if (handle == 0x000Au) { // JC2_HDL_INPUT05_VAL
		if (maxLen < JC2_REPORT05_SIZE)
			return 0;
		memset(out, 0, JC2_REPORT05_SIZE);
		ns2BuildCommonReport(&s->dev, ++s->count05, in, out);
		return JC2_REPORT05_SIZE;
	}
	if (handle != 0x000Eu || maxLen < NS2_REPORT_LEN) // INPUT0708_VAL
		return 0;
	uint8_t m[NS2_MOTION_LEN];
	const uint8_t *mp = nullptr;
	if (in && in->motion_live) {
		uint32_t t = s->motionUs ? (nowUs - s->motionUs) / 1250u : 1u;
		if (t < 1u)
			t = 1u;
		if (t > 15u)
			t = 15u;
		s->motionUs = nowUs;
		s->motionIdx = (uint16_t)((s->motionIdx + t) & 0x0FFFu);
		m[0] = (uint8_t)s->motionIdx;
		m[1] = (uint8_t)(((s->motionIdx >> 8) & 0x0Fu) | (t << 4));
		m[2] = 0;
		m[3] = 0x0C;
		memcpy(m + 4, in->motion0c[JC2_SIDE_RIGHT], 26);
		mp = m;
	}
	ns2BuildPadReport(&s->dev, s->count09++, in, mp, out);
	return NS2_REPORT_LEN;
}

void ns2BleSetIdentity(Ns2BleState *s, const uint8_t mac[6],
		       const jc2_bond_t *bond, uint8_t side)
{
	side &= 1u;
	memcpy(s->dev.addr, mac, 6);
	s->dev.bondNew = false;
	s->dev.hasHost = bond->has_host != 0;
	if (s->dev.hasHost)
		memcpy(s->dev.hostAddr, bond->host_addr, 6);
	s->dev.hasLtk = bond->has_ltk[side] != 0;
	if (s->dev.hasLtk)
		memcpy(s->dev.ltk, bond->ltk[side], 16);
}

int ns2BleGcRumble(const uint8_t *data, uint16_t len)
{
	uint8_t d[8];
	if (!data || len < 4 || data[0] != 0x00)
		return -1;
	memcpy(d, data, 4);
	d[0] = 0x03;
	return ns2GcRumble(d, 4);
}

bool ns2BlePro2Rumble(const uint8_t *data, uint16_t len, uint8_t left[16],
		      uint8_t right[16])
{
	if (!data || len < 33 || data[0] != 0x00)
		return false;
	memcpy(left, data + 1, 16);
	memcpy(right, data + 17, 16);
	return true;
}
