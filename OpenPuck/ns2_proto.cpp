// ns2_proto.cpp -- see ns2_proto.h
#include "ns2_proto.h"
#include "src/libjoycon2/jc2_crypto.h"
#include "src/libjoycon2/jc2_proto.h"
#include <string.h>

// Firmware identity (command 10/01 and the EP0 info block): the versions the
// captured units reported. Pro Controller 2 1.1.5 (controller type 0x02),
// NSO GameCube 1.1.2 (type 0x03), Bluetooth patch 12.
static const uint8_t PRO2_FW[12] = { 0x01, 0x01, 0x05, 0x02, 0x0C, 0x00,
				     0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF };
static const uint8_t GC_FW[12] = { 0x01, 0x01, 0x02, 0x03, 0x0C, 0x00,
				   0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF };

// 11/03, the same 29 bytes in libjoycon2 (Joy-Con 2), HIDMaestro (Pro
// Controller 2) and the captured GameCube controller
static const uint8_t R1103[29] = { 0x01, 0x20, 0x03, 0x00, 0x00, 0x0A,
				   0xE8, 0x1C, 0x3B, 0x79, 0x7D, 0x8B,
				   0x3A, 0x0A, 0xE8, 0x9C, 0x42, 0x58,
				   0xA0, 0x0B, 0x42, 0x0A, 0xE8, 0x9C,
				   0x41, 0x58, 0xA0, 0x0B, 0x41 };

// Pairing public key (libjoycon2 handle_pairing_15, the captured 15/04 reply)
static const uint8_t PAIR_B1[16] = { 0x5C, 0xF6, 0xEE, 0x79, 0x2C, 0xDF,
				     0x05, 0xE1, 0xBA, 0x2B, 0x63, 0x25,
				     0xC4, 0x1A, 0x5F, 0x10 };

// Flash image (HIDMaestro switch2-pro-composite.json memory "flash"): the
// stick calibration is the synthetic full range (centre 0x800, +0x7FF /
// -0x800) the sticks below are packed against, so no unit's own calibration
// is served.
static const uint8_t FLASH_13040[16] = { 0x00, 0x00, 0xC8, 0x41 };
static const uint8_t FLASH_CAL[40] = {
	0x01, 0xAD, 0xD9, 0x9A, 0x55, 0x56, 0x65, 0xA0, 0x00, 0x0A,
	0xA0, 0x00, 0x0A, 0xE2, 0x20, 0x0E, 0xE2, 0x20, 0x0E, 0x9A,
	0xAD, 0xD9, 0x9A, 0xAD, 0xD9, 0x0A, 0xA5, 0x50, 0x0A, 0xA5,
	0x50, 0x2F, 0xF6, 0x62, 0x2F, 0xF6, 0x62, 0x0A, 0xFF, 0xFF,
};
static const uint8_t FLASH_STICK[9] = { 0x00, 0x08, 0x80, 0xFF, 0xF7,
					0x7F, 0x00, 0x08, 0x80 };
static const uint8_t FLASH_13100[24] = { 0, 0, 0, 0, 0,	   0,	 0,    0,
					 0, 0, 0, 0, 0,	   0,	 0,    0,
					 0, 0, 0, 0, 0x0A, 0xE8, 0x1C, 0x41 };

void ns2Init(struct Ns2Dev *d, uint8_t pad, uint8_t transport,
	     const char serial[16], const uint8_t addr[6])
{
	memset(d, 0, sizeof *d);
	d->pad = pad;
	d->transport = transport;
	memcpy(d->serial, serial, 16);
	memcpy(d->addr, addr, 6);
	// Pro Controller 2 body / buttons / highlight / grip (HIDMaestro)
	d->body[0] = d->body[1] = d->body[2] = 0x23;
	ns2SessionReset(d);
}

void ns2SessionReset(struct Ns2Dev *d)
{
	d->reportsOn = false;
	d->selectedReport = d->pad == NS2_PAD_GC ? 0x0A : 0x09;
	d->featureMask = 0;
	d->featureEnabled = 0;
	d->ledsNew = false;
}

void ns2Ep0Identity(const struct Ns2Dev *d, uint8_t out[64])
{
	memset(out, 0xFF, 64);
	out[0] = 0x01;
	out[1] = 0x00;
	memcpy(out + 2, d->serial, 16);
	out[0x12] = (uint8_t)NS2_VID;
	out[0x13] = (uint8_t)(NS2_VID >> 8);
	const uint16_t pid = d->pad == NS2_PAD_GC ? NS2_PID_GC : NS2_PID_PRO2;
	out[0x14] = (uint8_t)pid;
	out[0x15] = (uint8_t)(pid >> 8);
	out[0x16] = 0x01;
	out[0x17] = d->pad == NS2_PAD_GC ? 0x04 : 0x06;
	out[0x18] = 0x01;
	if (d->pad == NS2_PAD_PRO2) {
		// body, buttons, highlight, grip
		memcpy(out + 0x19, d->body, 3);
		static const uint8_t rest[9] = { 0xA0, 0xA0, 0xA0, 0xE6, 0xE6,
						 0xE6, 0x32, 0x32, 0x32 };
		memcpy(out + 0x1C, rest, 9);
	}
}

void ns2Ep0Info(const struct Ns2Dev *d, uint8_t out[16])
{
	const uint8_t *fw = d->pad == NS2_PAD_GC ? GC_FW : PRO2_FW;
	memset(out, 0, 16);
	memcpy(out, fw, 3);
	out[6] = fw[4];
	memcpy(out + 10, d->addr, 6);
}

void ns2ReadFlash(const struct Ns2Dev *d, uint32_t addr, uint16_t len,
		  uint8_t *out)
{
	uint8_t id[64];
	ns2Ep0Identity(d, id);
	for (uint16_t i = 0; i < len; i++) {
		const uint32_t a = addr + i;
		uint8_t v = 0xFF;
		if (a >= 0x13000 && a < 0x13040)
			v = id[a - 0x13000];
		else if (a >= 0x13040 && a < 0x13050)
			v = FLASH_13040[a - 0x13040];
		else if (a >= 0x13080 && a < 0x130A8)
			v = FLASH_CAL[a - 0x13080];
		else if (a >= 0x130A8 && a < 0x130B1)
			v = FLASH_STICK[a - 0x130A8];
		else if (a >= 0x130C0 && a < 0x130E8)
			v = FLASH_CAL[a - 0x130C0];
		else if (a >= 0x130E8 && a < 0x130F1)
			v = FLASH_STICK[a - 0x130E8];
		else if (a >= 0x13100 && a < 0x13118)
			v = FLASH_13100[a - 0x13100];
		// the GameCube triggers' zero points (ns2GcTriggerRaw); unset
		// (FF) they read as zero 255 and every pull inverted
		else if (d->pad == NS2_PAD_GC && a == 0x13140)
			v = NS2_GC_TRIG_ZERO_L;
		else if (d->pad == NS2_PAD_GC && a == 0x13141)
			v = NS2_GC_TRIG_ZERO_R;
		out[i] = v;
	}
}

static uint16_t put(uint8_t *r, const uint8_t *src, uint16_t n)
{
	memcpy(r + 8, src, n);
	return (uint16_t)(8 + n);
}

uint16_t ns2HandleCmd(struct Ns2Dev *d, const uint8_t *c, uint16_t len,
		      uint8_t r[NS2_REPLY_MAX])
{
	if (!d || !c || !r || len < 8 || c[1] != 0x91)
		return 0;
	const uint8_t cmd = c[0], sub = c[3];
	const bool gc = d->pad == NS2_PAD_GC;
	d->cmdCount++;
	memset(r, 0, NS2_REPLY_MAX);
	r[0] = cmd;
	r[1] = NS2_STATUS_OK;
	r[2] = c[2];
	r[3] = sub;
	if (d->transport == NS2_TRANSPORT_BLE) {
		r[4] = 0x10;
		r[5] = 0x78;
	} else {
		r[4] = 0x00;
		r[5] = 0xF8;
	}
	const uint8_t b8 = len > 8 ? c[8] : 0;
	static const uint8_t OK4[4] = { 0x01, 0, 0, 0 };
	static const uint8_t ZERO4[4] = { 0, 0, 0, 0 };

	switch (cmd) {
	case 0x01: // NFC: no NFC here. 01/0C (status) answers as the
		// captured units do; anything else is unsupported.
		if (sub == 0x0C) {
			if (gc) {
				r[1] = 0x00;
				return 8;
			}
			static const uint8_t s[4] = { 0x61, 0x12, 0x50, 0x10 };
			return put(r, s, 4);
		}
		r[1] = NS2_STATUS_UNSUPPORTED;
		return 8;
	case 0x02: // flash
		if ((sub == 0x01 || sub == 0x04) && len >= 16) {
			uint16_t n = sub == 0x01 ? 0x40 : c[8];
			if (n > 80)
				n = 80;
			r[8] = (uint8_t)n;
			memcpy(r + 12, c + 12, 4);
			const uint32_t a = (uint32_t)c[12] |
					   ((uint32_t)c[13] << 8) |
					   ((uint32_t)c[14] << 16) |
					   ((uint32_t)c[15] << 24);
			ns2ReadFlash(d, a, n, r + 16);
			return (uint16_t)(16 + n);
		}
		return 8;
	case 0x03: // USB / report control
		if (sub == 0x0D) {
			d->reportsOn = true;
			return put(r, OK4, 4);
		}
		if (sub == 0x03) {
			if (len >= 9)
				d->reportsOn = b8 != 0;
			return put(r, OK4, 4);
		}
		if (sub == 0x0A) {
			if (len >= 9 &&
			    (b8 == 0x05 || b8 == (gc ? 0x0A : 0x09)))
				d->selectedReport = b8;
			return 8;
		}
		return 8;
	case 0x07:
		if (sub == 0x01) {
			static const uint8_t z[1] = { 0 };
			return put(r, z, 1);
		}
		return 8;
	case 0x09: // player LEDs
		if (sub == 0x07 && len >= 9) {
			d->playerLeds = b8;
			d->ledsNew = true;
		}
		return 8;
	case 0x0A: // rumble setup. The GameCube controller has no HD rumble
		// and refuses 0A/08 as the captured one does.
		if (sub == 0x08 && gc)
			r[1] = NS2_STATUS_UNSUPPORTED;
		return 8;
	case 0x0B: // battery (PicoSwitch2's replies)
		if (sub == 0x03) {
			static const uint8_t v[4] = { 0xA5, 0x0E, 0x00, 0x00 };
			return put(r, v, 4);
		}
		if (sub == 0x04) {
			static const uint8_t v[4] = { 0x34, 0x00, 0x83, 0x00 };
			return put(r, v, 4);
		}
		return 8;
	case 0x0C: // features
		switch (sub) {
		case 0x01: {
			uint8_t v[12] = { 0 };
			if (b8 & 0x01)
				v[4] = 0x07;
			if (b8 & 0x02)
				v[5] = 0x07;
			if (b8 & 0x04)
				v[6] = 0x01;
			if (b8 & 0x80)
				v[7] = 0x01;
			if (b8 & 0x10)
				v[8] = 0x01;
			if (b8 & 0x20)
				v[9] = 0x03;
			return put(r, v, 12);
		}
		case 0x02:
			if (len >= 9)
				d->featureMask = b8;
			return put(r, ZERO4, 4);
		case 0x03:
			d->featureMask = 0;
			d->featureEnabled = 0;
			return put(r, ZERO4, 4);
		case 0x04:
			if (len >= 9)
				d->featureEnabled |=
					(uint8_t)(b8 & d->featureMask);
			return put(r, ZERO4, 4);
		case 0x05:
			if (len >= 9)
				d->featureEnabled &=
					(uint8_t) ~(b8 & d->featureMask);
			return put(r, ZERO4, 4);
		case 0x06: {
			// configure a feature: echoes its id (the captured
			// reply's other bytes are sensor readings, left 0)
			uint8_t v[40] = { 0 };
			v[4] = len > 12 ? c[12] : 0;
			return put(r, v, 40);
		}
		default:
			return put(r, ZERO4, 4);
		}
	case 0x0D: // firmware update: not here
		r[1] = NS2_STATUS_UNSUPPORTED;
		return 8;
	case 0x10:
		if (sub == 0x01)
			return put(r, gc ? GC_FW : PRO2_FW, 12);
		return 8;
	case 0x11:
		if (sub == 0x01) {
			// USB form 03, Bluetooth form 01 (PicoSwitch2,
			// HIDMaestro's Bluetooth-side rule)
			const uint8_t v[4] = {
				(uint8_t)(d->transport == NS2_TRANSPORT_BLE ?
						  0x01 :
						  0x03),
				0, 0, 0
			};
			return put(r, v, 4);
		}
		if (sub == 0x03)
			return put(r, R1103, sizeof R1103);
		return 8;
	case 0x15: // pairing (libjoycon2 handle_pairing_15)
		if (sub == 0x01) {
			if (len >= 16 && c[9] >= 1) {
				memcpy(d->hostAddr, c + 10, 6);
				d->hasHost = true;
			}
			uint8_t v[9] = { 0x01, 0x04, 0x01 };
			memcpy(v + 3, d->addr, 6);
			return put(r, v, 9);
		}
		if (sub == 0x04 && len >= 25) {
			for (int i = 0; i < 16; i++)
				d->ltk[i] = c[9 + i] ^ PAIR_B1[i];
			d->hasLtk = true;
			r[8] = 0x01;
			memcpy(r + 9, PAIR_B1, 16);
			return 25;
		}
		if (sub == 0x02 && len >= 25) {
			uint8_t key[16], pt[16];
			for (int i = 0; i < 16; i++) {
				key[i] = d->ltk[15 - i];
				pt[i] = c[9 + 15 - i];
			}
			r[8] = 0x01;
			jc2_aes128_ecb_be(key, pt, r + 9);
			return 25;
		}
		if (sub == 0x03) {
			d->bondNew = true;
			r[8] = 0x01;
			return 9;
		}
		return 8;
	case 0x16:
		if (sub == 0x01) {
			static const uint8_t z[24] = { 0 };
			return put(r, z, 24);
		}
		return 8;
	case 0x18:
		// 18/07 hands a bonded console's address and LTK to a pad it
		// already knows (libjoycon2 JC2_CMD_HOST_INFO): kept like a
		// pairing, the reply stays the captured status 00
		if (sub == 0x07 && len >= 30) {
			if (!d->hasHost) {
				memcpy(d->hostAddr, c + 8, 6);
				d->hasHost = true;
			}
			if (!d->hasLtk) {
				for (int i = 0; i < 16; i++)
					d->ltk[i] = c[14 + 15 - i];
				d->hasLtk = true;
			}
			d->bondNew = true;
		}
		r[1] = 0x00;
		return 8;
	default:
		return 8;
	}
}

void ns2PadButtons(uint8_t pad, uint32_t b, uint8_t out[3])
{
	uint8_t b0 = 0, b1 = 0, b2 = 0;
	if (b & JC2_BTN_B)
		b0 |= 0x01;
	if (b & JC2_BTN_A)
		b0 |= 0x02;
	if (b & JC2_BTN_Y)
		b0 |= 0x04;
	if (b & JC2_BTN_X)
		b0 |= 0x08;
	if (b & JC2_BTN_R) // GameCube: the R detent
		b0 |= 0x10;
	if (b & JC2_BTN_ZR) // GameCube: Z
		b0 |= 0x20;
	if (b & JC2_BTN_PLUS)
		b0 |= 0x40;
	if (b & JC2_BTN_DOWN)
		b1 |= 0x01;
	if (b & JC2_BTN_RIGHT)
		b1 |= 0x02;
	if (b & JC2_BTN_LEFT)
		b1 |= 0x04;
	if (b & JC2_BTN_UP)
		b1 |= 0x08;
	if (b & JC2_BTN_L) // GameCube: the L detent
		b1 |= 0x10;
	if (b & JC2_BTN_ZL)
		b1 |= 0x20;
	if (b & JC2_BTN_MINUS)
		b1 |= 0x40;
	if (b & JC2_BTN_HOME)
		b2 |= 0x01;
	if (b & JC2_BTN_CAPTURE)
		b2 |= 0x02;
	if (b & JC2_BTN_CHAT) // C
		b2 |= 0x10;
	if (pad == NS2_PAD_PRO2) {
		if (b & JC2_BTN_R3)
			b0 |= 0x80;
		if (b & JC2_BTN_L3)
			b1 |= 0x80;
		if (b & JC2_BTN_GR)
			b2 |= 0x04;
		if (b & JC2_BTN_GL)
			b2 |= 0x08;
	}
	out[0] = b0;
	out[1] = b1;
	out[2] = b2;
}

void ns2BuildPadReport(const struct Ns2Dev *d, uint8_t counter,
		       const jc2_input_t *in, const uint8_t *motion30,
		       uint8_t out[NS2_REPORT_LEN])
{
	memset(out, 0, NS2_REPORT_LEN);
	out[0x00] = counter;
	// power info as the captured units sent it (battery full, on USB)
	out[0x01] = d->pad == NS2_PAD_GC ? 0x1F : 0x23;
	if (!in)
		return;
	ns2PadButtons(d->pad, in->buttons, out + 0x02);
	jc2_pack_stick(out + 0x05, in->lx, in->ly);
	jc2_pack_stick(out + 0x08, in->rx, in->ry);
	out[0x0B] = (d->featureEnabled & NS2_FEATURE_0x20) ? 0x38 : 0x30;
	if (d->pad == NS2_PAD_GC) {
		out[0x0C] =
			ns2GcTriggerRaw(in->left_trigger, NS2_GC_TRIG_ZERO_L);
		out[0x0D] =
			ns2GcTriggerRaw(in->right_trigger, NS2_GC_TRIG_ZERO_R);
	}
	if (motion30 && ns2MotionOn(d)) {
		out[0x0E] = NS2_MOTION_LEN;
		memcpy(out + 0x0F, motion30, NS2_MOTION_LEN);
	}
}

void ns2BuildCommonReport(const struct Ns2Dev *d, uint32_t counter,
			  const jc2_input_t *in, uint8_t out[NS2_REPORT_LEN])
{
	memset(out, 0, NS2_REPORT_LEN);
	out[0] = (uint8_t)counter;
	out[1] = (uint8_t)(counter >> 8);
	out[2] = (uint8_t)(counter >> 16);
	out[3] = (uint8_t)(counter >> 24);
	if (!in)
		return;
	const uint32_t b = in->buttons;
	uint8_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
	if (b & JC2_BTN_Y)
		b0 |= 0x01;
	if (b & JC2_BTN_X)
		b0 |= 0x02;
	if (b & JC2_BTN_B)
		b0 |= 0x04;
	if (b & JC2_BTN_A)
		b0 |= 0x08;
	if (b & JC2_BTN_R)
		b0 |= 0x40;
	if (b & JC2_BTN_ZR)
		b0 |= 0x80;
	if (b & JC2_BTN_MINUS)
		b1 |= 0x01;
	if (b & JC2_BTN_PLUS)
		b1 |= 0x02;
	if (b & JC2_BTN_R3)
		b1 |= 0x04;
	if (b & JC2_BTN_L3)
		b1 |= 0x08;
	if (b & JC2_BTN_HOME)
		b1 |= 0x10;
	if (b & JC2_BTN_CAPTURE)
		b1 |= 0x20;
	if (b & JC2_BTN_CHAT)
		b1 |= 0x40;
	if (b & JC2_BTN_DOWN)
		b2 |= 0x01;
	if (b & JC2_BTN_UP)
		b2 |= 0x02;
	if (b & JC2_BTN_RIGHT)
		b2 |= 0x04;
	if (b & JC2_BTN_LEFT)
		b2 |= 0x08;
	if (b & JC2_BTN_L)
		b2 |= 0x40;
	if (b & JC2_BTN_ZL)
		b2 |= 0x80;
	if (d->pad == NS2_PAD_PRO2) {
		if (b & JC2_BTN_GR)
			b3 |= 0x01;
		if (b & JC2_BTN_GL)
			b3 |= 0x02;
	} else {
		b1 &= (uint8_t)~0x0Cu; // the GameCube controller has no stick clicks
	}
	out[4] = b0;
	out[5] = b1;
	out[6] = b2;
	out[7] = b3;
	jc2_pack_stick(out + 0x0A, in->lx, in->ly);
	jc2_pack_stick(out + 0x0D, in->rx, in->ry);
	const uint16_t mv = in->battery_mv ? in->battery_mv : 4000u;
	out[0x1F] = (uint8_t)mv;
	out[0x20] = (uint8_t)(mv >> 8);
	out[0x21] = 0x20;
	out[0x29] = 0x01;
	if (ns2MotionOn(d)) {
		jc2_write_s16_le(out + 0x30, in->accel_x);
		jc2_write_s16_le(out + 0x32, in->accel_y);
		jc2_write_s16_le(out + 0x34, in->accel_z);
		jc2_write_s16_le(out + 0x36, in->gyro_x);
		jc2_write_s16_le(out + 0x38, in->gyro_y);
		jc2_write_s16_le(out + 0x3A, in->gyro_z);
	}
	if (d->pad == NS2_PAD_GC) {
		out[0x3C] =
			ns2GcTriggerRaw(in->left_trigger, NS2_GC_TRIG_ZERO_L);
		out[0x3D] =
			ns2GcTriggerRaw(in->right_trigger, NS2_GC_TRIG_ZERO_R);
	}
}

int ns2GcRumble(const uint8_t *data, uint16_t len)
{
	// [0x03][0x50 | seq][a][b]: the console's USB captures are 03 5x 02 00
	// (stop) and 03 6x 00 01 (run); Bluetooth writers send the motor state
	// in a ([00 5x 01 00 00], BlueRetro / Switch2Kit). Read either, as
	// PicoSwitch2 does: 2 stops, 1 runs, 0 / 0 is off.
	if (!data || len < 4 || data[0] != 0x03)
		return -1;
	if (data[2] == 2 || data[3] == 2)
		return 0;
	if (data[2] == 1 || data[3] == 1)
		return 1;
	return 0;
}

bool ns2Pro2RumbleBlocks(const uint8_t *data, uint16_t len,
			 const uint8_t **left, const uint8_t **right)
{
	if (!data || len < 33 || data[0] != 0x02)
		return false;
	*left = data + 1;
	*right = data + 17;
	return true;
}
