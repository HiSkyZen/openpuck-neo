"""Xbox Series X / Elite Series 2 MS-GIPUSB protocol and extension tests.

Compiles the real gip_proto.h and config.h on the host and verifies:
  - reserved mode IDs 17..19 are rejected while 20..25 are valid;
  - GIP 0x02 Arrival framing (32 B, VID/PID, Elite fw 5.23.6.0) and 500 ms
    retry;
  - GIP 0x04 Identify chunked descriptor TX with VLQ lengths/offsets and ACK
    reassembly back into the exact binary metadata descriptor, ACKs asked on
    the first and last fragment only;
  - Series X|S replayed against a genuine 1914 (fw 5.9.2709) <-> Windows USB
    capture: Hello, the 236-byte metadata fragment by fragment, Status 83 00
    then 83 01, 0x0D, 0x1E capabilities and serial byte for byte;
  - GIP 0x05 Set Device State: Start/Stop gating, Quiesce stops motors, Off
    and Reset send a powering-off status and Reset returns to Hello;
  - GIP 0x01 ACK replies, metadata resend from the last ACKed offset and the
    fall back to Hello when the host stops acknowledging;
  - GIP 0x1E Extended Commands: Get Capabilities / Telemetry / Serial and
    NOT_SUPPORTED for anything else (MS-GIPUSB 3.1.5.5.10);
  - status cadence (1 s for the first 10 s after Start, then 20 s);
  - GIP 0x07 Guide button framing;
  - GIP 0x09 4-motor rumble mask isolation, duration expiry, delay + repeat;
  - GIP 0x20 input report layout for Series X fw 5.9 (48 B: Share at
    payload[18], clock stamps) and Elite 2 fw
    5.17 (51 B: P1..P4 at payload[14], profile at [20], clock stamps);
  - Elite 2 profile protocol (0x4D sub 01/02/03/04/05/07) replayed against a
    genuine Elite 2 <-> Windows Accessories app capture (xbelite2 dumps,
    "unmapped paddle"): every device packet matches byte for byte, the commit
    after the writes requests a save, the read-back returns what was written;
  - GIP 0x0D clock probe reply and 0x0E LED preview, Elite 2 status 8B 01;
  - 0x06 Security: the MS-GIPUSB opt-out GUID added to the metadata, the
    genuine Host Hello acknowledged byte for byte, requests declined, chunked
    host messages reassembled with the genuine ACKs, the relay hook (single
    and chunked replies);
  - Elite 2 active profile applied on the puck: button / paddle codes, an
    unmapped paddle, trigger range, stick inversion and curves;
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

// Genuine Elite 2 (fw 5.17) <-> Windows Xbox Accessories app, interrupt
// endpoint traffic from lemonxah/xbelite2 dumps/"unmapped paddle.pcapng":
// O = host -> device, I = device -> host. Input reports, rumble keepalives,
// status and 0x0D clock probes are left out (their content is time-based).
static const char *const E2_CAPTURE[] = {
	"O 0520350105",
	"O 4d102f020700",
	"I 01202f09004d00020000000000",
	"I 4d002f020700",
	"O 4d1030020700",
	"I 01203009004d00020000000000",
	"I 4d0030020700",
	"O 4d10310103",
	"I 01203109004d00010000000000",
	"I 4d0031020300",
	"O 4d10320103",
	"I 01203209004d00010000000000",
	"I 4d0032020300",
	"O 4d10333b01203811000606070405060408090a0b0c0d0e0f000000000000000000000064646464ff00ff000000ff00ff0000006400f5e20330300000000000",
	"I 01203309004d003b0000000000",
	"I 4d003303010020",
	"O 4d10343b01263811000704060405060708090a0b0c0d0e0f000000000000000000000064646464ff00ff000000ff00ff0000006400f5e20330300000000000",
	"I 01203409004d003b0000000000",
	"I 4d003403010026",
	"O 4d10352e01212b112b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf000000000000000000000000000000000000",
	"I 01203509004d002e0000000000",
	"I 4d003503010021",
	"O 4d10362e01272b112b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf000000000000000000000000000000000000",
	"I 01203609004d002e0000000000",
	"I 4d003603010027",
	"O 4d1037020700",
	"I 01203709004d00020000000000",
	"I 4d0037020700",
	"O 4d10380103",
	"I 01203809004d00010000000000",
	"I 4d0038020300",
	"O 4d103903022038",
	"I 01203909004d00030000000000",
	"I 4d10393c0200203811000606070405060408090a0b0c0d0e0f000000000000000000000064646464ff00ff000000ff00ff0000006400f5e20330300000000000",
	"O 01203909004d003c0000000000",
	"O 4d103a03022638",
	"I 01203a09004d00030000000000",
	"I 4d103a3c0200263811000704060405060708090a0b0c0d0e0f000000000000000000000064646464ff00ff000000ff00ff0000006400f5e20330300000000000",
	"O 01203a09004d003c0000000000",
	"O 4d103b0302212b",
	"I 01203b09004d00030000000000",
	"I 4d003b2f0200212b112b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf000000000000000000000000000000000000",
	"O 4d103c0302272b",
	"I 01203c09004d00030000000000",
	"I 4d003c2f0200272b112b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf2b2b7f7fbfbf000000000000000000000000000000000000",
	"O 05203c0105",
};

static int unhex(const char *h, uint8_t *out)
{
	int n = 0;
	for (; h[0] && h[1]; h += 2) {
		unsigned v;
		sscanf(h, "%2x", &v);
		out[n++] = (uint8_t)v;
	}
	return n;
}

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
	assert(modeIsXboxGip(MODE_XBOX_SX) && !modeIsXboxElite2(MODE_XBOX_SX));
	assert(modeIsXboxGip(MODE_XBOX_ELITE2) && modeIsXboxElite2(MODE_XBOX_ELITE2));
	assert(modeIsXboxGip(MODE_XBOX_SX_CLEAN) && !modeIsXboxElite2(MODE_XBOX_SX_CLEAN));
	assert(modeIsXboxGip(MODE_XBOX_ELITE2_CLEAN) && modeIsXboxElite2(MODE_XBOX_ELITE2_CLEAN));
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
	assert(gipGetLe16(pkt + 16) == 5u && gipGetLe16(pkt + 18) == 23u && gipGetLe16(pkt + 20) == 6u);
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
	// the reply takes the next device system sequence (two Hellos: 1, 2)
	const uint8_t idSeq = 3;

	// Reassemble chunked descriptor using host 0x01 ACKs; verify 6-byte even headers
	uint8_t reasm[256] = {};
	uint16_t totalExpected = 0, received = 0;
	int chunks = 0;
	while (g.idTxActive) {
		n = gipProtoNextCtrlTx(&g, pkt, 710 + chunks);
		assert(n >= 6);
		assert(pkt[0] == GIP_CMD_IDENTIFY && pkt[2] == idSeq);
		assert(pkt[1] & GIP_FLAG_CHUNK);
		uint16_t clen = 0, vlq = 0;
		uint8_t l1 = gipDecodeVlq(pkt + 3, (uint8_t)(n - 3), &clen);
		assert(l1 > 0);
		uint8_t l2 = gipDecodeVlq(pkt + 3 + l1, (uint8_t)(n - 3 - l1), &vlq);
		assert(l2 > 0);
		uint8_t hdrLen = (uint8_t)(3u + l1 + l2);
		assert(hdrLen == 6u); // even-aligned 6-byte chunk header
		assert(hdrLen + clen == n);
		// ACK asked on the first and the last data fragment only
		if (clen > 0) {
			const bool edge = (pkt[1] & GIP_FLAG_CHUNK_START) ||
					  (uint16_t)(vlq + clen) == g.descLen;
			assert(!!(pkt[1] & GIP_FLAG_NEEDS_ACK) == edge);
		}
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
		assert(gipGetLe16(dm + offFw + 1) == 5u && gipGetLe16(dm + offFw + 3) == 23u);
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
		assert(gipGetLe16(m0 + 3) == (elite2 ? 47u : 32u));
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
	// genuine Elite 2 on USB: 03 20 seq 04 8B 01 00 00
	assert(n == 8 && pkt[0] == GIP_CMD_STATUS && pkt[4] == 0x8Bu && pkt[5] == 0x01u);
	n = gipProtoNextCtrlTx(&g, pkt, 803);
	assert(n == 51 && pkt[0] == GIP_CMD_INPUT);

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
	assert(n == 20 && pkt[0] == GIP_CMD_SERIAL && pkt[1] == (GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK));
	assert(pkt[2] == 10 && pkt[3] == 16 && pkt[4] == 0x04 && pkt[5] == GIP_EXT_OK);
	assert(pkt[6] == '0' && pkt[7] == '2' && pkt[16] == '5' && pkt[17] == '5');

	// Get Capabilities (0x00) -> 32-byte bitmap: caps, telemetry, serial
	const uint8_t reqCaps[5] = { GIP_CMD_SERIAL, GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK, 11, 1, 0x00 };
	gipProtoOnRx(&g, reqCaps, sizeof(reqCaps), 816);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 13 && pkt[0] == GIP_CMD_ACK && pkt[5] == GIP_CMD_SERIAL);
	n = gipProtoNextCtrlTx(&g, pkt, 816);
	assert(n == 38 && pkt[2] == 11 && pkt[3] == 34 && pkt[4] == 0x00 && pkt[5] == GIP_EXT_OK);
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

	// Input report 0x20: Elite 2 fw 5.17 (51 B) with P1..P4 (no Share on 0B00)
	g.nowUs = 0x0C7FF08Au;
	g.inputChangeUs = 0x0C7F16F4u;
	n = gipBuildInputReport(&g, pkt, GIP_BTN_A | GIP_BTN_MENU, GIP_BTN_LB, 1023, 512, -1000, 2000, 3000, -4000, true, 0x05);
	assert(n == 51 && pkt[0] == GIP_CMD_INPUT && pkt[3] == 47);
	assert(pkt[4] == (GIP_BTN_A | GIP_BTN_MENU) && pkt[5] == GIP_BTN_LB);
	assert(gipGetLe16(pkt + 6) == 1023 && gipGetLe16(pkt + 8) == 512);
	assert(pkt[4 + 14] == 0x05); // P1 (0x01) | P3 (0x04); no Share on 0B00
	assert(pkt[4 + 20] == 0x00); // profile 0 = unmapped
	for (int i = 15; i < 39; i++)
		assert(i == 20 || pkt[4 + i] == 0);
	// stamps as in the genuine report 20 00 0a 2f ... f4167f0c 8af07f0c
	static const uint8_t stamps[8] = { 0xF4, 0x16, 0x7F, 0x0C, 0x8A, 0xF0, 0x7F, 0x0C };
	assert(memcmp(pkt + 4 + 39, stamps, 8) == 0);

	// Series X fw 5.9 (48 B): Share at payload[18], stamps at [36..43]
	GipProto gsx;
	gipProtoInit(&gsx, addr, 0x045Eu, 0x0B12u, false);
	assert(gsx.descLen == 236);
	gsx.nowUs = 0x02BCC868u;
	gsx.inputChangeUs = 0x02BCC5A9u;
	n = gipBuildInputReport(&gsx, pkt, GIP_BTN_B, 0, 2000, 0, 0, 0, 0, 0, true, 0x0F);
	assert(n == 48 && pkt[3] == 44 && gipGetLe16(pkt + 6) == 1023);
	assert(pkt[4 + 18] == 0x01);
	for (int i = 12; i < 36; i++)
		assert(i == 18 || pkt[4 + i] == 0); // no paddles on 0B12
	// genuine tail ... a9c5bc02 68c8bc02
	static const uint8_t sxStamps[8] = { 0xA9, 0xC5, 0xBC, 0x02, 0x68, 0xC8, 0xBC, 0x02 };
	assert(memcmp(pkt + 4 + 36, sxStamps, 8) == 0);

	// Series X|S handshake replayed against the genuine controller
	{
		static const uint8_t sxAddr[6] = { 0x7E, 0xED, 0x89, 0x4F, 0xED, 0x8E };
		GipProto gr;
		gipProtoInit(&gr, sxAddr, 0x045Eu, 0x0B12u, false);
		memcpy(gr.serial, "09700246142302", 14);
		uint8_t b[64], w[64];
		auto rx = [&](const char *hex, unsigned long t) {
			const int len = unhex(hex, b);
			gipProtoOnRx(&gr, b, (uint16_t)len, t);
		};
		auto tx = [&](const char *hex, unsigned long t) {
			const int len = unhex(hex, w);
			const uint8_t got = gipProtoNextCtrlTx(&gr, b, t);
			if (got != len || memcmp(b, w, len) != 0) {
				printf("series mismatch, want %s got", hex);
				for (int i = 0; i < got; i++)
					printf(" %02x", b[i]);
				printf("\n");
				assert(0);
			}
		};
		// first Hello not captured (seq 01)
		assert(gipProtoNextCtrlTx(&gr, b, 100) == 32);
		tx("0220021c7eed894fed8e00005e04120b05000900950a00000804010001000100", 600);
		rx("04200100", 620);
		tx("04f0033aec011000010000000000000000000000ec00ad0016001b001c0026002f004c000000000000000000010500090000090102030406070c0d1e08010405", 630);
		rx("012003090004203a000000b200", 640);
		tx("04a003ba003a060a0c0d1e011a0057696e646f77732e58626f782e496e7075742e47616d657061640656ff7697fd9b8145ad45b645bba526d62c402e08df07e1", 650);
		tx("04a003ba007445a5aba3127af197b5e71ff3b88673e940a9f82f21263acfb7fed2ddec87d39442bd961a712e3dc77d6be5f287bbc3b1498265fffff37799ee1e", 660);
		tx("04a0033aae019bad34ad36b54f8ac717234c9f546f021700202c000100100000000000000000000000000000001700093c000100080000000000000000000000", 670);
		tx("04b00304e80100000000", 680);
		assert(gipProtoNextCtrlTx(&gr, b, 690) == 0); // waits for the ACK
		rx("01200309000420ec0000000000", 700);
		tx("04a00300ec01", 710);
		assert(gr.identified);
		rx("0520020f060000000000005553000000000000", 720);
		rx("0520030100", 730);
		rx("0a200403000114", 740);
		tx("0320040483000000", 750);
		// ours: the neutral report the first Start always sends
		assert(gipProtoNextCtrlTx(&gr, b, 760) == 48 && b[0] == GIP_CMD_INPUT);
		gr.nowUs = 0x001F0A25u;
		rx("0d20050500db131d4c", 770);
		gr.nowUs = 0x001F0A62u;
		tx("0d20050d00db131d4c250a1f00620a1f00", 780);
		rx("1e30060100", 790);
		tx("01200609001e20010000000000", 800);
		tx("1e30062200001707000000000000000000000000000000000000000000000000000000000000", 810);
		rx("01200609001e20220000000000", 820);
		rx("1e30080104", 830);
		tx("01200809001e20010000000000", 840);
		tx("1e30081004003039373030323436313432333032", 850);
		// later statuses carry 01 (sequence numbers differ: the genuine one
		// spent some on the security handshake)
		n = gipProtoNextCtrlTx(&gr, b, 1750);
		assert(n == 8 && b[0] == GIP_CMD_STATUS && b[4] == 0x83 && b[5] == 0x01);
		// the metadata as sent is the genuine one: 0x20 up to 44 B
		const uint8_t *dm = gr.desc + 16;
		const uint8_t *m0 = dm + gipGetLe16(dm + 0) + 1;
		assert(m0[2] == GIP_CMD_INPUT && gipGetLe16(m0 + 3) == GIP_SERIES_INPUT_LEN);
	}

	// 0x06 Security: opt-out GUID, decline, chunk ACKs, relay hook
	{
		GipProto ga;
		gipProtoInit(&ga, addr, 0x045Eu, 0x0B12u, false);
		assert(!ga.authOptOut && ga.descLen == 236);
		gipProtoSetAuthOptOut(&ga, true);
		assert(ga.authOptOut && ga.descLen == 252 && gipGetLe16(ga.desc + 14) == 252);
		gipProtoSetAuthOptOut(&ga, true); // once only
		assert(ga.descLen == 252);
		{
			const uint8_t *dm = ga.desc + 16;
			const uint16_t offIf = gipGetLe16(dm + 12), offMsgs = gipGetLe16(dm + 0);
			assert(dm[offIf] == 7 && offMsgs == 0xBD);
			assert(memcmp(dm + offIf + 1 + 6 * 16, GIP_AUTH_OPT_OUT_GUID, 16) == 0);
			// the genuine bytes before and after the new GUID are untouched
			assert(memcmp(ga.desc + 16 + 0x4D, GIP_SERIES_META + 16 + 0x4D, 96) == 0);
			assert(memcmp(ga.desc + 16 + offMsgs, GIP_SERIES_META + 16 + 0xAD, 236 - 16 - 0xAD) == 0);
			const uint8_t *m0 = dm + offMsgs + 1;
			assert(m0[2] == GIP_CMD_INPUT && gipGetLe16(m0 + 3) == 44);
		}
		GipProto gea;
		gipProtoInit(&gea, addr, 0x045Eu, 0x0B00u, true);
		gipProtoSetAuthOptOut(&gea, true);
		assert(gea.authOptOut && gea.descLen == 207 + 16);
		{
			const uint8_t *dm = gea.desc + 16;
			assert(dm[gipGetLe16(dm + 12)] == 4);
			assert(dm[gipGetLe16(dm + 0)] == 3); // still three messages
		}

		uint8_t b[64], w[64];
		auto rx = [&](GipProto *gp, const char *hex) {
			const int len = unhex(hex, b);
			gipProtoOnRx(gp, b, (uint16_t)len, 3000);
		};
		auto tx = [&](GipProto *gp, const char *hex) {
			const int len = unhex(hex, w);
			const uint8_t got = gipProtoNextCtrlTx(gp, b, 3000);
			if (got != len || memcmp(b, w, len) != 0) {
				printf("auth mismatch, want %s got", hex);
				for (int i = 0; i < got; i++)
					printf(" %02x", b[i]);
				printf("\n");
				assert(0);
			}
		};
		// genuine Windows Host Hello (v1): ACK + 00 c1 00 01 00 00, as the
		// genuine controller answers
		GipProto gd;
		gipProtoInit(&gd, addr, 0x045Eu, 0x0B12u, false);
		gd.announced = gd.identified = true;
		rx(&gd, "0630013a00410001002c01010028aebcb5f1daa80a8a3d51887f8e9b51896de60b295dd9c46b789a650bc10a974c00000000457bafe90000000000000000");
		assert(gd.authState == GIP_AUTH_HELLO && gd.poweredOn);
		tx(&gd, "012001090006203a0000000000");
		tx(&gd, "0630010600c100010000");
		// the client hello request: declined at once (error 01)
		rx(&gd, "0630020e0042000200540000000000000000");
		tx(&gd, "012002090006200e0000000000");
		tx(&gd, "0630020600c201020000");
		assert(gd.authState == GIP_AUTH_DECLINED && gd.authDeclines == 1);
		// a chunked host message (v2 host public key, 82 B): the ACKs
		// match the genuine controller's byte for byte
		rx(&gd, "06f007ba005200410025004425020040bd61e9822eb4c4239eb6744d78951b6e3efaf0afee9e5d31083a0a7eb9c23d2824623e1f91c5b3a99be9b78670fb9ece");
		tx(&gd, "012007090006203a0000001800");
		assert(!gd.authReplyPending);
		rx(&gd, "06b00798003a2c81459f78fc53910804240c7a9bbb330000000000000000");
		tx(&gd, "01200709000620520000000000");
		assert(gd.authReplyPending && gd.authRxHave == 82);
		rx(&gd, "06a007800052"); // data complete: nothing more
		tx(&gd, "0630070600c101250000");
		assert(gipProtoNextCtrlTx(&gd, b, 3000) == 0 || b[0] != GIP_CMD_AUTH);
		// the host's complete
		rx(&gd, "06200a020100");
		assert(gd.authState == GIP_AUTH_DONE && !gd.authReplyPending);

		// relay hook: gets the reassembled message, answers like the chip
		static uint16_t relayLen;
		static uint8_t relayCmd;
		static uint8_t longMsg[100];
		GipProto gh;
		gipProtoInit(&gh, addr, 0x045Eu, 0x0B12u, false);
		gh.announced = gh.identified = true;
		gh.authRelay = [](GipProto *gp, uint8_t seq, const uint8_t *m, uint16_t n) {
			relayLen = n;
			relayCmd = m[3];
			if (m[3] == 0x25) {
				static const uint8_t ok[6] = { 0x00, 0xC1, 0x00, 0x01, 0x00, 0x00 };
				gipAuthReply(gp, seq, ok, 6);
			} else {
				for (int i = 0; i < 100; i++)
					longMsg[i] = (uint8_t)i;
				assert(gipAuthSendLong(gp, seq, longMsg, 100));
			}
		};
		rx(&gh, "06f007ba005200410025004425020040bd61e9822eb4c4239eb6744d78951b6e3efaf0afee9e5d31083a0a7eb9c23d2824623e1f91c5b3a99be9b78670fb9ece");
		gipProtoNextCtrlTx(&gh, b, 3000);
		rx(&gh, "06b00798003a2c81459f78fc53910804240c7a9bbb330000000000000000");
		assert(relayLen == 82 && relayCmd == 0x25 && gh.authState == GIP_AUTH_RELAYED);
		gipProtoNextCtrlTx(&gh, b, 3000);
		tx(&gh, "0630070600c100010000");
		rx(&gh, "0630020e0042002300040300000000000000"); // a request
		assert(relayCmd == 0x23);
		gipProtoNextCtrlTx(&gh, b, 3000); // its ACK
		uint8_t n0 = gipProtoNextCtrlTx(&gh, b, 3000);
		assert(n0 == 64 && b[0] == GIP_CMD_AUTH && b[1] == 0xF0 && b[2] == 0x02 && b[5] == 100);
		// waits for the ACK (status / neutral input may go out)
		while (gipProtoNextCtrlTx(&gh, b, 3010))
			assert(b[0] != GIP_CMD_AUTH);
		const uint8_t ackA[13] = { GIP_CMD_ACK, GIP_FLAG_SYSTEM, 2, 9, 0, GIP_CMD_AUTH, GIP_FLAG_SYSTEM, 58, 0, 0, 0, 42, 0 };
		gipProtoOnRx(&gh, ackA, 13, 3020);
		n0 = gipProtoNextCtrlTx(&gh, b, 3030);
		assert(n0 == 6 + 42 && b[1] == 0xB0 && b[5] == 58 && b[6] == 58 && b[47] == 99);
		const uint8_t ackB[13] = { GIP_CMD_ACK, GIP_FLAG_SYSTEM, 2, 9, 0, GIP_CMD_AUTH, GIP_FLAG_SYSTEM, 100, 0, 0, 0, 0, 0 };
		gipProtoOnRx(&gh, ackB, 13, 3040);
		tx(&gh, "06a002800064");
	}

	// Elite 2 profile protocol replayed against the genuine capture
	{
		static Elite2Store st;
		e2Defaults(&st);
		GipProto ge;
		gipProtoInit(&ge, addr, 0x045Eu, 0x0B00u, true);
		ge.e2 = &st;
		ge.announced = true;
		bool sawCommit = false;
		int checked = 0;
		uint8_t buf[64], want[64];
		for (const char *line : E2_CAPTURE) {
			const int len = unhex(line + 2, buf);
			if (line[0] == 'O') {
				gipProtoOnRx(&ge, buf, (uint16_t)len, 2000);
				if (ge.e2PersistReq) {
					sawCommit = true;
					ge.e2PersistReq = false;
				}
				continue;
			}
			memcpy(want, buf, len);
			const uint8_t got = gipProtoNextCtrlTx(&ge, buf, 2000);
			if (got != len || memcmp(buf, want, len) != 0) {
				printf("capture mismatch at \"%s\": got", line);
				for (int i = 0; i < got; i++)
					printf(" %02x", buf[i]);
				printf("\n");
				assert(0);
			}
			checked++;
		}
		assert(checked == 28);
		assert(sawCommit && !ge.e2Dirty);
		// the paddles the app wrote: P1 unmapped on page 0x20 and 0x26
		assert(st.map[0][1] == 0x00 && st.map[0][2] == 0x06 && st.map[3][2] == 0x07);
		// a page that does not exist, a wrong size
		const uint8_t badRead[7] = { 0x4D, 0x10, 0x40, 0x03, 0x02, 0x2C, 0x38 };
		gipProtoOnRx(&ge, badRead, 7, 2100);
		assert(gipProtoNextCtrlTx(&ge, buf, 2100) == 13);
		n = gipProtoNextCtrlTx(&ge, buf, 2100);
		assert(n == 8 && buf[3] == 4 && buf[4] == 0x02 && buf[5] == 0x01 && buf[6] == 0x2C);
		const uint8_t badSize[7] = { 0x4D, 0x10, 0x41, 0x03, 0x02, 0x21, 0x38 };
		gipProtoOnRx(&ge, badSize, 7, 2100);
		gipProtoNextCtrlTx(&ge, buf, 2100);
		n = gipProtoNextCtrlTx(&ge, buf, 2100);
		assert(n == 8 && buf[5] == 0x01);
		// name write then read: 4D 00 seq 22 05 00 <32 B>
		uint8_t nameW[37] = { 0x4D, 0x10, 0x42, 0x21, 0x04 };
		nameW[5] = 'P';
		nameW[7] = 'k';
		gipProtoOnRx(&ge, nameW, 37, 2200);
		gipProtoNextCtrlTx(&ge, buf, 2200);
		n = gipProtoNextCtrlTx(&ge, buf, 2200);
		assert(n == 6 && buf[3] == 2 && buf[4] == 0x04 && buf[5] == 0x00);
		const uint8_t nameR[5] = { 0x4D, 0x10, 0x43, 0x01, 0x05 };
		gipProtoOnRx(&ge, nameR, 5, 2200);
		gipProtoNextCtrlTx(&ge, buf, 2200);
		n = gipProtoNextCtrlTx(&ge, buf, 2200);
		assert(n == 38 && buf[1] == 0x00 && buf[2] == 0x43 && buf[3] == 0x22 && buf[4] == 0x05 && buf[5] == 0x00);
		assert(buf[6] == 'P' && buf[8] == 'k' && buf[37] == 0);
		// name written: the next 03 commits it
		const uint8_t commit[5] = { 0x4D, 0x10, 0x44, 0x01, 0x03 };
		gipProtoOnRx(&ge, commit, 5, 2300);
		assert(ge.e2PersistReq);
		// profile byte follows the store
		st.active = 2;
		n = gipBuildUnmappedReport(&ge, buf, 0, 0, 0, 0, 0, 0, 0, 0, 0);
		assert(buf[19] == 2);
		n = gipBuildInputReport(&ge, buf, 0, 0, 0, 0, 0, 0, 0, 0, false, 0);
		assert(buf[4 + 20] == 2);

		// 0x0E LED preview: recorded, no reply
		gipProtoNextCtrlTx(&ge, buf, 2300);
		gipProtoNextCtrlTx(&ge, buf, 2300);
		const uint8_t led[9] = { 0x0E, 0x00, 0x07, 0x05, 0x00, 0x00, 0xFF, 0x6D, 0x20 };
		gipProtoOnRx(&ge, led, 9, 2400);
		assert(ge.e2LedMode == 0 && ge.e2LedRgb[0] == 0xFF && ge.e2LedRgb[2] == 0x20);
		assert(!gipProtoReplyPending(&ge));

		// 0x0D clock probe: 0d 20 36 05 00 7c023cbd -> 0d 20 <seq> 0d 00
		// 7c023cbd <rx us> <tx us> (genuine reply 0d20680d007c023cbd2c1e230b4b1e230b)
		const uint8_t probe[9] = { 0x0D, 0x20, 0x36, 0x05, 0x00, 0x7C, 0x02, 0x3C, 0xBD };
		ge.nowUs = 0x0B231E2Cu;
		gipProtoOnRx(&ge, probe, 9, 2500);
		ge.nowUs = 0x0B231E4Bu;
		n = gipProtoNextCtrlTx(&ge, buf, 2500);
		static const uint8_t reply[13] = { 0x00, 0x7C, 0x02, 0x3C, 0xBD, 0x2C, 0x1E, 0x23, 0x0B, 0x4B, 0x1E, 0x23, 0x0B };
		assert(n == 17 && buf[0] == 0x0D && buf[1] == 0x20 && buf[3] == 0x0D);
		assert(memcmp(buf + 4, reply, 13) == 0);
	}

	// Status cadence: 1 s for the first 10 s after Start, then 20 s
	{
		GipProto gs;
		gipProtoInit(&gs, addr, 0x045Eu, 0x0B12u, false);
		const uint8_t start[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM, 1, 1, GIP_POWER_ON };
		gipProtoOnRx(&gs, start, sizeof(start), 5000);
		n = gipProtoNextCtrlTx(&gs, pkt, 5000);
		assert(n == 8 && pkt[0] == GIP_CMD_STATUS && pkt[4] == 0x83 && pkt[5] == 0x00);
		n = gipProtoNextCtrlTx(&gs, pkt, 5000);
		assert(n == 48 && pkt[0] == GIP_CMD_INPUT); // first report after Start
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
		// middle fragments (58, 116, 174) go back to back, then the
		// last one (232, 4 B) waits for its ACK
		n = gipProtoNextCtrlTx(&gm, pkt, 1002);
		assert(n == 64 && pkt[5] == 58 && !(pkt[1] & GIP_FLAG_NEEDS_ACK));
		assert(gipProtoNextCtrlTx(&gm, pkt, 1002) == 64);
		assert(gipProtoNextCtrlTx(&gm, pkt, 1002) == 64);
		n = gipProtoNextCtrlTx(&gm, pkt, 1002);
		assert(n == 10 && (pkt[1] & GIP_FLAG_NEEDS_ACK));
		// no ACK: nothing until the timeout, then resent from the last
		// ACKed offset
		assert(gipProtoNextCtrlTx(&gm, pkt, 1400) == 0);
		n = gipProtoNextCtrlTx(&gm, pkt, 1502);
		assert(n == 64 && !(pkt[1] & GIP_FLAG_CHUNK_START) && pkt[5] == 58);
		assert(gm.idTxResends == 1);
		while (gipProtoNextCtrlTx(&gm, pkt, 1502) == 64)
			;
		for (unsigned long t = 2100; gm.idTxActive && t < 20000; t += 100)
			gipProtoNextCtrlTx(&gm, pkt, t);
		assert(gm.idTxResends == GIP_ID_MAX_RETRIES);
		assert(!gm.idTxActive && !gm.announced);
		n = gipProtoNextCtrlTx(&gm, pkt, 9000);
		assert(n == 32 && pkt[0] == GIP_CMD_ANNOUNCE);
	}

	// Elite 2 active profile applied on the puck (e2Apply)
	{
		static Elite2Store st;
		e2Defaults(&st);
		E2Pad in = { (uint8_t)(GIP_BTN_A | GIP_BTN_MENU), GIP_BTN_LB, 0x01, 686, 1023, 1000, 1000, -16384, 16384 };
		E2Pad p = in;
		e2Apply(&st, 0, &p); // profile 0: no mapping
		assert(memcmp(&p, &in, sizeof p) == 0);
		p = in;
		e2Apply(&st, 1, &p); // restored defaults: P1 sends B
		assert(p.btn0 == (GIP_BTN_A | GIP_BTN_B | GIP_BTN_MENU) && p.btn1 == GIP_BTN_LB);
		assert(p.paddles == 0 && p.lt == 686 && p.rt == 1023);
		assert(p.lx == 1000 && p.ly == 1000 && p.rx == -16384 && p.ry == 16384);
		// profile 2: P1 unmapped (stays a paddle), A -> B, B disabled,
		// LB -> RB, triggers 67 % (0xAB), right stick Y inverted, left
		// stick X on a curve through (127, 64)
		uint8_t *m = st.map[1], *cv = st.curve[1];
		m[1] = 0x00;
		m[5] = 0x05;
		m[6] = 0x00;
		m[13] = 0x0D;
		m[32] = m[38] = 0xAB;
		cv[27] = 0x02;
		const uint8_t curve[6] = { 43, 0, 127, 64, 191, 128 };
		memcpy(cv + 1, curve, 6);
		p = in;
		p.btn0 |= GIP_BTN_B;
		e2Apply(&st, 2, &p);
		assert(p.btn0 == (GIP_BTN_B | GIP_BTN_MENU) && p.btn1 == GIP_BTN_RB);
		assert(p.paddles == 0x01);
		assert(p.lt == 1022 && p.rt == 1023);
		assert(p.ry == -16384 && p.rx == -16384 && p.ly == 1000);
		p = in;
		p.lx = 16384;
		e2Apply(&st, 2, &p);
		assert(p.lx == 8256);
		p.lx = 0;
		e2Apply(&st, 2, &p);
		assert(p.lx == 0);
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
