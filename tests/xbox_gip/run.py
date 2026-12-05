"""Xbox Series X / Elite Series 2 MS-GIPUSB protocol and extension tests.

Compiles the real gip_proto.h and config.h on the host and verifies:
  - reserved mode IDs 17..19 are rejected while 20..25 are valid;
  - GIP 0x02 Arrival framing (32 B, VID/PID, fw 5.17.3202.0) and 500 ms retry;
  - GIP 0x04 Identify chunked descriptor TX with VLQ lengths/offsets and ACK
    reassembly back into the exact binary metadata descriptor;
  - GIP 0x05 Set Device State: Start/Stop gating, Quiesce stops motors, Off
    and Reset send a powering-off status and Reset returns to Hello;
  - GIP 0x01 ACK replies, metadata resend from the last ACKed offset and the
    fall back to Hello when the host stops acknowledging;
  - GIP 0x1E Extended Commands: Get Capabilities / Telemetry / Serial and
    NOT_SUPPORTED for anything else (MS-GIPUSB 3.1.5.5.10);
  - status cadence (1 s for the first 10 s after Start, then 20 s);
  - GIP 0x07 Guide button framing;
  - GIP 0x09 4-motor rumble mask isolation, duration expiry, delay + repeat;
  - GIP 0x20 input report layout for Series X (36 B, Share) and Elite 2 (50 B,
    Share + P1..P4 paddles + unmapped profile 0);
  - Elite Series 2 extEvalButtons() native toggle, back button remapping, and
    trackpad click/touch/split modes with consumeBtn + suppressPad.

  python3 tests/xbox_gip/run.py
"""

from pathlib import Path
import subprocess
import tempfile

r = Path(__file__).resolve().parents[2]

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "config.h"
#include "triton.h"
#include "gip_proto.h"

int main()
{
	// Mode ID allocation: 17..19 reserved, 20..25 valid
	assert(!modeValid(17) && modeReserved(17));
	assert(!modeValid(18) && modeReserved(18));
	assert(!modeValid(19) && modeReserved(19));
	for (uint8_t m = 20; m <= 25; m++) {
		assert(modeValid(m));
		assert(modeSwitchable(m));
	}
	assert(!modeValid(26));
	assert(modeIsXboxGip(MODE_XBOX_SX) && !modeIsXboxElite2(MODE_XBOX_SX) && !modeIsCleanXboxGip(MODE_XBOX_SX));
	assert(modeIsXboxGip(MODE_XBOX_ELITE2) && modeIsXboxElite2(MODE_XBOX_ELITE2) && !modeIsCleanXboxGip(MODE_XBOX_ELITE2));
	assert(modeIsXboxGip(MODE_XBOX_SX_CLEAN) && modeIsCleanXboxGip(MODE_XBOX_SX_CLEAN));
	assert(modeIsXboxGip(MODE_XBOX_ELITE2_CLEAN) && modeIsXboxElite2(MODE_XBOX_ELITE2_CLEAN) && modeIsCleanXboxGip(MODE_XBOX_ELITE2_CLEAN));
	assert(etypeForMode(MODE_XBOX_SX) == ET_XBOX);
	assert(etypeForMode(MODE_XBOX_ELITE2_CLEAN) == ET_XBOX);

	// GIP Arrival + Chunked 0x04 Identify + ACK reassembly
	const uint8_t addr[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	GipProto g;
	gipProtoInit(&g, addr, 0x045Eu, 0x0B00u, true);
	assert(g.descLen == 207 && g.descLen < sizeof(g.desc));

	uint8_t pkt[GIP_MAX_PACKET];
	uint8_t n = gipProtoNextCtrlTx(&g, pkt, 100);
	assert(n == 32);
	assert(pkt[0] == GIP_CMD_ANNOUNCE && pkt[1] == GIP_FLAG_SYSTEM && pkt[3] == 28);
	assert(gipGetLe16(pkt + 12) == 0x045Eu);
	assert(gipGetLe16(pkt + 14) == 0x0B00u);
	assert(gipGetLe16(pkt + 16) == 5u && gipGetLe16(pkt + 18) == 17u);
	// HW, RF, Security, and GIP protocol versions must all be 1
	assert(gipGetLe16(pkt + 24) == 1u && gipGetLe16(pkt + 26) == 1u);
	assert(gipGetLe16(pkt + 28) == 1u && gipGetLe16(pkt + 30) == 1u);
	// Should not re-announce before 500 ms
	assert(gipProtoNextCtrlTx(&g, pkt, 400) == 0);
	assert(gipProtoNextCtrlTx(&g, pkt, 650) == 32);

	// Host requests Identify (0x04) with seq=7 -> response must echo seq=7
	const uint8_t reqId[4] = { GIP_CMD_IDENTIFY, GIP_FLAG_SYSTEM, 7, 0 };
	gipProtoOnRx(&g, reqId, sizeof(reqId), 700);
	assert(g.announced && g.idTxActive && g.idTxReady);

	// Reassemble chunked descriptor using host 0x01 ACKs; verify 6-byte even headers
	uint8_t reasm[256] = {};
	uint16_t totalExpected = 0, received = 0;
	int chunks = 0;
	while (g.idTxActive) {
		n = gipProtoNextCtrlTx(&g, pkt, 710 + chunks);
		assert(n >= 6);
		assert(pkt[0] == GIP_CMD_IDENTIFY && pkt[2] == 7);
		assert(pkt[1] & GIP_FLAG_CHUNK);
		uint16_t clen = 0, vlq = 0;
		uint8_t l1 = gipDecodeVlq(pkt + 3, (uint8_t)(n - 3), &clen);
		assert(l1 > 0);
		uint8_t l2 = gipDecodeVlq(pkt + 3 + l1, (uint8_t)(n - 3 - l1), &vlq);
		assert(l2 > 0);
		uint8_t hdrLen = (uint8_t)(3u + l1 + l2);
		assert(hdrLen == 6u); // even-aligned 6-byte chunk header
		assert(hdrLen + clen == n);
		if (pkt[1] & GIP_FLAG_CHUNK_START) {
			totalExpected = vlq;
			assert(totalExpected == g.descLen);
			memcpy(reasm, pkt + hdrLen, clen);
			received = clen;
		} else if (clen > 0) {
			assert(vlq == received);
			memcpy(reasm + vlq, pkt + hdrLen, clen);
			received = (uint16_t)(received + clen);
		} else {
			// Final 0-byte terminator chunk
			assert(vlq == totalExpected);
			assert(!(pkt[1] & GIP_FLAG_NEEDS_ACK));
		}
		if (pkt[1] & GIP_FLAG_NEEDS_ACK) {
			uint8_t ack[13] = { GIP_CMD_ACK, GIP_FLAG_SYSTEM, pkt[2], 9,
					    0, GIP_CMD_IDENTIFY, GIP_FLAG_SYSTEM };
			gipPutLe16(ack + 7, received);
			gipPutLe16(ack + 11, (uint16_t)(totalExpected - received));
			gipProtoOnRx(&g, ack, sizeof(ack), 715 + chunks);
		}
		chunks++;
		assert(chunks < 16);
	}
	assert(g.identified);
	assert(received == g.descLen);
	assert(memcmp(reasm, g.desc, g.descLen) == 0);

	// Verify metadata descriptor using xone_protocol.c's exact offset table
	auto checkDesc = [](const uint8_t *d, uint16_t len, bool elite2) {
		assert(gipGetLe16(d + 0) == 16u);
		assert(gipGetLe16(d + 2) == 1u);
		assert(gipGetLe16(d + 14) == len);
		const uint8_t *dm = d + 16;
		uint16_t offMsgs = gipGetLe16(dm + 0);
		uint16_t offFw = gipGetLe16(dm + 2);
		uint16_t offAudio = gipGetLe16(dm + 4);
		uint16_t offCapOut = gipGetLe16(dm + 6);
		uint16_t offCapIn = gipGetLe16(dm + 8);
		uint16_t offClasses = gipGetLe16(dm + 10);
		uint16_t offIfaces = gipGetLe16(dm + 12);
		assert(gipGetLe16(dm + 14) == 0u);
		assert(offFw == 22u && dm[offFw] == 1u);
		assert(dm[offAudio] == 0u);
		assert(dm[offCapOut] == 7u && dm[offCapIn] == 6u);
		assert(dm[offClasses] == 1u);
		uint16_t clen = gipGetLe16(dm + offClasses + 1);
		assert(clen == 26u);
		assert(memcmp(dm + offClasses + 3, "Windows.Xbox.Input.Gamepad", 26) == 0);
		assert(dm[offIfaces] == (elite2 ? 3u : 4u));
		assert(dm[offMsgs] == (elite2 ? 3u : 2u));
		// First client message descriptor: 0x20 input
		const uint8_t *m0 = dm + offMsgs + 1;
		assert(gipGetLe16(m0 + 0) == 23u && m0[2] == GIP_CMD_INPUT);
		assert(gipGetLe16(m0 + 3) == (elite2 ? 46u : 32u));
		assert(gipGetLe16(m0 + 7) == 0x0010u);
	};
	checkDesc(reasm, g.descLen, true);

	// Host sends Power Mode ON (with NEEDS_ACK) -> ACK, Status(0x03), neutral Input(0x20)
	const uint8_t pwrOn[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK, 5, 1, GIP_POWER_ON };
	gipProtoOnRx(&g, pwrOn, sizeof(pwrOn), 800);
	assert(g.poweredOn);
	n = gipProtoNextCtrlTx(&g, pkt, 801);
	assert(n == 13 && pkt[0] == GIP_CMD_ACK && pkt[2] == 5 && pkt[5] == GIP_CMD_POWER);
	n = gipProtoNextCtrlTx(&g, pkt, 802);
	assert(n == 8 && pkt[0] == GIP_CMD_STATUS && pkt[4] == 0x80u);
	n = gipProtoNextCtrlTx(&g, pkt, 803);
	assert(n == 50 && pkt[0] == GIP_CMD_INPUT);

	// Power Mode reload (0x05) and BT->USB (0x0F 0x06) must NOT disable poweredOn!
	const uint8_t pwrReload[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 6, 1, 0x05 };
	gipProtoOnRx(&g, pwrReload, sizeof(pwrReload), 810);
	assert(g.poweredOn);
	const uint8_t pwrBtUsb[6] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 7, 2, 0x0F, 0x06 };
	gipProtoOnRx(&g, pwrBtUsb, sizeof(pwrBtUsb), 811);
	assert(g.poweredOn);

	// Explicit SLEEP (0x01) pauses, then 0x06 Auth re-enables poweredOn
	const uint8_t pwrSleep[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 8, 1, GIP_POWER_SLEEP };
	gipProtoOnRx(&g, pwrSleep, sizeof(pwrSleep), 812);
	assert(!g.poweredOn);
	const uint8_t authOk[6] = { GIP_CMD_AUTH, GIP_FLAG_SYSTEM, 9, 2, 0x01, 0x00 };
	gipProtoOnRx(&g, authOk, sizeof(authOk), 813);
	assert(g.poweredOn);
	n = gipProtoNextCtrlTx(&g, pkt, 814);
	assert(n == 8 && pkt[0] == GIP_CMD_STATUS);

	// Serial number request (0x1E 0x04) -> sub, OK, 14 ASCII characters;
	// Extended Command replies count in their own sequence pool
	const uint8_t reqSer[5] = { GIP_CMD_SERIAL, GIP_FLAG_SYSTEM, 10, 1, 0x04 };
	gipProtoOnRx(&g, reqSer, sizeof(reqSer), 815);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 20 && pkt[0] == GIP_CMD_SERIAL && pkt[1] == GIP_FLAG_SYSTEM);
	assert(pkt[2] == 1 && pkt[3] == 16 && pkt[4] == 0x04 && pkt[5] == GIP_EXT_OK);
	assert(pkt[6] == '0' && pkt[7] == '2' && pkt[16] == '5' && pkt[17] == '5');

	// Get Capabilities (0x00) -> 32-byte bitmap: caps, telemetry, serial
	const uint8_t reqCaps[5] = { GIP_CMD_SERIAL, GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK, 11, 1, 0x00 };
	gipProtoOnRx(&g, reqCaps, sizeof(reqCaps), 816);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 13 && pkt[0] == GIP_CMD_ACK && pkt[5] == GIP_CMD_SERIAL);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 38 && pkt[2] == 2 && pkt[3] == 34 && pkt[4] == 0x00 && pkt[5] == GIP_EXT_OK);
	assert(pkt[6] == 0x13 && pkt[7] == 0 && pkt[37] == 0);

	// Telemetry (0x01) -> OK with zero records
	const uint8_t reqTel[5] = { GIP_CMD_SERIAL, GIP_FLAG_SYSTEM, 12, 1, 0x01 };
	gipProtoOnRx(&g, reqTel, sizeof(reqTel), 816);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 6 && pkt[3] == 2 && pkt[4] == 0x01 && pkt[5] == GIP_EXT_OK);

	// Stick calibration read (0x0F, genuine 5.19+ only) -> NOT_SUPPORTED
	const uint8_t reqCal[6] = { GIP_CMD_SERIAL, GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK, 13, 2, 0x0F, 0x03 };
	gipProtoOnRx(&g, reqCal, sizeof(reqCal), 816);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 13 && pkt[0] == GIP_CMD_ACK);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 6 && pkt[3] == 2 && pkt[4] == 0x0F && pkt[5] == GIP_EXT_NOT_SUPPORTED);
	assert(g.extUnsupported == 1);

	// Elite 2 extended mode enable (0x4D sub 0x07) -> ACK + echo + eliteUnmapped=true
	const uint8_t reqExt[6] = { GIP_CMD_VENDOR, GIP_FLAG_NEEDS_ACK, 11, 2, 0x07, 0x00 };
	gipProtoOnRx(&g, reqExt, sizeof(reqExt), 817);
	assert(g.eliteUnmapped);
	n = gipProtoNextCtrlTx(&g, pkt, 818);
	assert(n == 13 && pkt[0] == GIP_CMD_ACK && pkt[5] == GIP_CMD_VENDOR && pkt[6] == 0x00);
	n = gipProtoNextCtrlTx(&g, pkt, 819);
	assert(n == 6 && pkt[0] == GIP_CMD_VENDOR && pkt[2] == 11 && pkt[4] == 0x07 && pkt[5] == 0x00);

	// Elite 2 unlock/commit (0x4D sub 0x03) -> 4D 00 seq 02 03 00
	const uint8_t reqUnlock[5] = { GIP_CMD_VENDOR, GIP_FLAG_NEEDS_ACK, 12, 1, 0x03 };
	gipProtoOnRx(&g, reqUnlock, sizeof(reqUnlock), 819);
	n = gipProtoNextCtrlTx(&g, pkt, 819);
	assert(n == 13 && pkt[0] == GIP_CMD_ACK);
	n = gipProtoNextCtrlTx(&g, pkt, 819);
	assert(n == 6 && pkt[0] == GIP_CMD_VENDOR && pkt[2] == 12 && pkt[3] == 2 && pkt[4] == 0x03 && pkt[5] == 0x00);

	// Unmapped 0x0C report (21 B) for Elite 2 paddles, trigger mode 0x0A
	n = gipBuildUnmappedReport(&g, pkt, GIP_BTN_A, 0, 500, 0, 0, 0, 0, 0, 0x09);
	assert(n == 21 && pkt[0] == GIP_CMD_UNMAPPED && pkt[3] == 17 && pkt[18] == 0x09 && pkt[19] == 0x00);
	assert(pkt[20] == 0x0A);

	// Guide button press edge
	g.guideState = true;
	g.guidePending = true;
	n = gipProtoNextCtrlTx(&g, pkt, 820);
	assert(n == 6 && pkt[0] == GIP_CMD_GUIDE && pkt[4] == 1 && pkt[5] == 0x5B);
	assert(pkt[1] == (GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK) && pkt[2] == 1);

	// 4-motor rumble: mask isolation + duration + delay + repeat
	const uint8_t rumMain[13] = { GIP_CMD_RUMBLE, 0, 1, 9, 0, GIP_MOTOR_LM | GIP_MOTOR_RM, 0, 0, 80, 40, 20, 0, 0 };
	gipProtoOnRx(&g, rumMain, sizeof(rumMain), 1000);
	uint8_t out[4] = {};
	assert(gipRumbleTick(&g.rumble, 1000, out));
	assert(out[0] == 80 && out[1] == 40 && out[2] == 0 && out[3] == 0);

	// Update ONLY trigger motors (100 ms on, 50 ms delay, 1 repeat) -> main motors stay untouched!
	const uint8_t rumTrig[13] = { GIP_CMD_RUMBLE, 0, 2, 9, 0, GIP_MOTOR_LT | GIP_MOTOR_RT, 65, 90, 0, 0, 10, 5, 1 };
	gipProtoOnRx(&g, rumTrig, sizeof(rumTrig), 1020);
	assert(gipRumbleTick(&g.rumble, 1020, out));
	assert(out[0] == 80 && out[1] == 40 && out[2] == 65 && out[3] == 90);

	// At t=1125 (105 ms after 1020): triggers enter 50 ms delay (0), main still on (200 ms from 1000)
	assert(gipRumbleTick(&g.rumble, 1125, out));
	assert(out[0] == 80 && out[1] == 40 && out[2] == 0 && out[3] == 0);

	// At t=1180 (55 ms after delay start 1125): triggers repeat pulse ON
	assert(gipRumbleTick(&g.rumble, 1180, out));
	assert(out[2] == 65 && out[3] == 90);

	// At t=1205: main motors expire (205 ms >= 200 ms), triggers still on
	assert(gipRumbleTick(&g.rumble, 1205, out));
	assert(out[0] == 0 && out[1] == 0 && out[2] == 65 && out[3] == 90);

	// At t=1290: triggers expire cleanly
	assert(gipRumbleTick(&g.rumble, 1290, out));
	assert(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 0);

	// Continuous rumble (ff 00 eb) then Quiesce: every motor stops, the
	// tick reports it, and the device stays started
	const uint8_t rumOn[13] = { GIP_CMD_RUMBLE, 0, 3, 9, 0, 0x0F, 30, 30, 60, 60, 0xFF, 0, 0xEB };
	gipProtoOnRx(&g, rumOn, sizeof(rumOn), 1300);
	assert(gipRumbleTick(&g.rumble, 1300, out) && out[0] == 60 && out[2] == 30);
	const uint8_t quiesce[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 20, 1, GIP_POWER_QUIESCE };
	gipProtoOnRx(&g, quiesce, sizeof(quiesce), 1310);
	assert(g.poweredOn);
	assert(gipRumbleTick(&g.rumble, 1310, out));
	assert(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 0);

	// Duration 0 cancels all motors even when the bitmap names only one
	gipProtoOnRx(&g, rumOn, sizeof(rumOn), 1320);
	assert(gipRumbleTick(&g.rumble, 1320, out) && out[1] == 60);
	const uint8_t rumCancel[13] = { GIP_CMD_RUMBLE, 0, 4, 9, 0, GIP_MOTOR_RM, 0, 0, 0, 0, 0, 0, 0 };
	gipProtoOnRx(&g, rumCancel, sizeof(rumCancel), 1330);
	assert(gipRumbleTick(&g.rumble, 1330, out));
	assert(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 0);

	// A non-Direct-Motor sub-command is ignored
	const uint8_t rumOther[13] = { GIP_CMD_RUMBLE, 0, 5, 9, 1, 0x0F, 50, 50, 50, 50, 0xFF, 0, 0 };
	gipProtoOnRx(&g, rumOther, sizeof(rumOther), 1340);
	assert(!gipRumbleTick(&g.rumble, 1340, out));

	// Input report 0x20: Elite 2 (50 B) with P1..P4 (no Share on 0B00)
	n = gipBuildInputReport(&g, pkt, GIP_BTN_A | GIP_BTN_MENU, GIP_BTN_LB, 1023, 512, -1000, 2000, 3000, -4000, true, 0x05);
	assert(n == 50 && pkt[0] == GIP_CMD_INPUT && pkt[3] == 46);
	assert(pkt[4] == (GIP_BTN_A | GIP_BTN_MENU) && pkt[5] == GIP_BTN_LB);
	assert(gipGetLe16(pkt + 6) == 1023 && gipGetLe16(pkt + 8) == 512);
	assert(pkt[18] == 0x00); // Elite 2 has no Share button
	assert(pkt[22] == 0x05); // P1 (0x01) | P3 (0x04)
	assert(pkt[23] == 0x00); // profile 0 = unmapped

	// Series X (36 B) with Share + 200-byte descriptor (4 GUIDs, 2 msgs)
	GipProto gsx;
	gipProtoInit(&gsx, addr, 0x045Eu, 0x0B12u, false);
	assert(gsx.descLen == 200);
	checkDesc(gsx.desc, gsx.descLen, false);
	n = gipBuildInputReport(&gsx, pkt, GIP_BTN_B, 0, 2000, 0, 0, 0, 0, 0, true, 0x0F);
	assert(n == 36 && pkt[3] == 32 && gipGetLe16(pkt + 6) == 1023 && pkt[18] == 0x01 && pkt[22] == 0x00);

	// Status cadence: 1 s for the first 10 s after Start, then 20 s
	{
		GipProto gs;
		gipProtoInit(&gs, addr, 0x045Eu, 0x0B12u, false);
		const uint8_t start[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 1, 1, GIP_POWER_ON };
		gipProtoOnRx(&gs, start, sizeof(start), 5000);
		n = gipProtoNextCtrlTx(&gs, pkt, 5000);
		assert(n == 8 && pkt[0] == GIP_CMD_STATUS && pkt[4] == 0x80);
		n = gipProtoNextCtrlTx(&gs, pkt, 5000);
		assert(n == 36 && pkt[0] == GIP_CMD_INPUT); // first report after Start
		assert(gipProtoNextCtrlTx(&gs, pkt, 5500) == 0);
		n = gipProtoNextCtrlTx(&gs, pkt, 6000);
		assert(n == 8 && pkt[0] == GIP_CMD_STATUS);
		n = gipProtoNextCtrlTx(&gs, pkt, 14000);
		assert(n == 8 && pkt[0] == GIP_CMD_STATUS);
		// fast window over: next one 20 s after the last
		assert(gipProtoNextCtrlTx(&gs, pkt, 16000) == 0);
		assert(gipProtoNextCtrlTx(&gs, pkt, 33999) == 0);
		n = gipProtoNextCtrlTx(&gs, pkt, 34000);
		assert(n == 8 && pkt[0] == GIP_CMD_STATUS);

		// Stop pauses input/status; a second Start must resend input
		const uint8_t stop[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 2, 1, GIP_POWER_SLEEP };
		gipProtoOnRx(&gs, stop, sizeof(stop), 36000);
		assert(!gs.poweredOn);
		assert(gipProtoNextCtrlTx(&gs, pkt, 90000) == 0);
		gipProtoOnRx(&gs, start, sizeof(start), 90000);
		assert(gs.poweredOn && gs.inputResend);

		// Full Power (0x03) changes nothing on a wired device
		const uint8_t full[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 3, 1, GIP_POWER_FULL };
		gipProtoOnRx(&gs, full, sizeof(full), 90001);
		assert(gs.poweredOn);

		// Off: powering-off status (0x00), input stops, no Hello
		while (gipProtoNextCtrlTx(&gs, pkt, 90002))
			;
		const uint8_t off[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 4, 1, GIP_POWER_OFF };
		gipProtoOnRx(&gs, off, sizeof(off), 91000);
		assert(!gs.poweredOn);
		n = gipProtoNextCtrlTx(&gs, pkt, 91000);
		assert(n == 8 && pkt[0] == GIP_CMD_STATUS && pkt[4] == 0x00);
		assert(gipProtoNextCtrlTx(&gs, pkt, 99000) == 0);

		// Reset: powering-off status, silence for 500 ms, then Hello again
		gipProtoOnRx(&gs, start, sizeof(start), 100000);
		while (gipProtoNextCtrlTx(&gs, pkt, 100000))
			;
		const uint8_t reset[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK, 5, 1, GIP_POWER_RESET };
		gipProtoOnRx(&gs, reset, sizeof(reset), 101000);
		n = gipProtoNextCtrlTx(&gs, pkt, 101000);
		assert(n == 13 && pkt[0] == GIP_CMD_ACK && pkt[5] == GIP_CMD_POWER);
		n = gipProtoNextCtrlTx(&gs, pkt, 101000);
		assert(n == 8 && pkt[0] == GIP_CMD_STATUS && pkt[4] == 0x00);
		assert(gipProtoNextCtrlTx(&gs, pkt, 101400) == 0);
		n = gipProtoNextCtrlTx(&gs, pkt, 101500);
		assert(n == 32 && pkt[0] == GIP_CMD_ANNOUNCE);
		assert(!gs.poweredOn && !gs.announced && !gs.identified);
	}

	// Metadata: an unacknowledged fragment is resent from the last ACKed
	// offset; after GIP_ID_MAX_RETRIES timeouts the device returns to Hello
	{
		GipProto gm;
		gipProtoInit(&gm, addr, 0x045Eu, 0x0B12u, false);
		const uint8_t req[4] = { GIP_CMD_IDENTIFY, GIP_FLAG_SYSTEM, 9, 0 };
		gipProtoOnRx(&gm, req, sizeof(req), 1000);
		n = gipProtoNextCtrlTx(&gm, pkt, 1000);
		assert(n == 64 && (pkt[1] & GIP_FLAG_CHUNK_START));
		uint8_t ack[13] = { GIP_CMD_ACK, GIP_FLAG_SYSTEM, 9, 9, 0, GIP_CMD_IDENTIFY, GIP_FLAG_SYSTEM };
		gipPutLe16(ack + 7, 58);
		gipProtoOnRx(&gm, ack, sizeof(ack), 1001);
		n = gipProtoNextCtrlTx(&gm, pkt, 1002);
		assert(n == 64 && pkt[5] == 58); // second fragment, offset 58
		// no ACK: nothing until the timeout, then the same fragment again
		assert(gipProtoNextCtrlTx(&gm, pkt, 1400) == 0);
		n = gipProtoNextCtrlTx(&gm, pkt, 1502);
		assert(n == 64 && !(pkt[1] & GIP_FLAG_CHUNK_START) && pkt[5] == 58);
		assert(gm.idTxResends == 1);
		for (int i = 0; i < (int)GIP_ID_MAX_RETRIES; i++)
			gipProtoNextCtrlTx(&gm, pkt, 2100 + 600 * i);
		assert(!gm.idTxActive && !gm.announced);
		n = gipProtoNextCtrlTx(&gm, pkt, 9000);
		assert(n == 32 && pkt[0] == GIP_CMD_ANNOUNCE);
	}

	// VLQ: up to 4 bytes decode; a 5th continuation byte or >64 KiB fails
	{
		uint16_t v = 0;
		const uint8_t v3[3] = { 0x81, 0x80, 0x00 };
		assert(gipDecodeVlq(v3, 3, &v) == 3 && v == 1);
		const uint8_t v2[2] = { 0xC8, 0x01 };
		assert(gipDecodeVlq(v2, 2, &v) == 2 && v == 200);
		const uint8_t vbig[3] = { 0x80, 0x80, 0x04 };
		assert(gipDecodeVlq(vbig, 3, &v) == 0);
		const uint8_t v5[5] = { 0x80, 0x80, 0x80, 0x80, 0x00 };
		assert(gipDecodeVlq(v5, 5, &v) == 0);
	}

	// Elite 2 extEvalButtons() tests
	const uint8_t eliteSplit[4] = { 2, 3, 0, 1 }; // L top=P3(2), L bot=P4(3), R top=P1(0), R bot=P2(1)
	const uint8_t backDef[4] = { 3, 1, 4, 2 }; // L4=P3, R4=P1, L5=P4, R5=P2
	const uint8_t padOff[2] = { EXT_PAD_OFF, EXT_PAD_OFF };
	uint8_t ext = 0, sup = 0;
	uint32_t consume = 0;

	// Native ON: L4 -> P3 (0x04), R5 -> P2 (0x02)
	extEvalButtons(TB_L4 | TB_R5, 0, 0, 1, backDef, padOff, eliteSplit, &ext, &consume, &sup);
	assert(ext == (0x04u | 0x02u));
	assert((consume & (TB_L4 | TB_R4 | TB_L5 | TB_R5)) == (TB_L4 | TB_R4 | TB_L5 | TB_R5));
	assert(sup == 0);

	// Native OFF: back buttons fall through to Button map
	extEvalButtons(TB_L4 | TB_R5, 0, 0, 0, backDef, padOff, eliteSplit, &ext, &consume, &sup);
	assert(ext == 0 && consume == 0 && sup == 0);

	// Trackpad touch top/bottom split on left pad (y > 0 -> P3, y < 0 -> P4) suppresses left pad
	const uint8_t padSplit[2] = { EXT_PAD_SPLIT_TOUCH, EXT_PAD_CLICK_BASE + 0 };
	extEvalButtons(TB_LPADT | TB_RPADC, 12000, 0, 0, backDef, padSplit, eliteSplit, &ext, &consume, &sup);
	assert(ext == (0x04u | 0x01u)); // L top=P3, R click=P1
	assert((consume & TB_RPADC) == TB_RPADC);
	assert(sup == 0x01u);

	extEvalButtons(TB_LPADT, -12000, 0, 0, backDef, padSplit, eliteSplit, &ext, &consume, &sup);
	assert(ext == 0x08u); // L bot=P4

	puts("xbox_gip: all tests passed");
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    src = Path(td) / 'test.cpp'
    exe = Path(td) / 'test'
    src.write_text(test, encoding='utf-8')
    subprocess.run(
        ['g++', '-std=c++14', '-Wall', '-Wextra', '-I', str(r / 'OpenPuck'),
         str(src), '-o', str(exe)],
        check=True,
    )
    subprocess.run([str(exe)], check=True)
