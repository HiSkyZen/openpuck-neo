"""Xbox Series X / Elite Series 2 MS-GIPUSB protocol and extension tests.

Compiles the real gip_proto.h and config.h on the host and verifies:
  - reserved mode IDs 17..19 are rejected while 20..25 are valid;
  - GIP 0x02 Arrival framing (32 B, VID/PID, fw 5.17.3202.0) and 500 ms retry;
  - GIP 0x04 Identify chunked descriptor TX with VLQ lengths/offsets and ACK
    reassembly back into the exact binary metadata descriptor;
  - GIP 0x05 Power Mode gating + 0x01 ACK replies;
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
	assert(g.descLen > 120 && g.descLen < sizeof(g.desc));

	uint8_t pkt[GIP_MAX_PACKET];
	uint8_t n = gipProtoNextCtrlTx(&g, pkt, 100);
	assert(n == 32);
	assert(pkt[0] == GIP_CMD_ANNOUNCE && pkt[1] == GIP_FLAG_SYSTEM && pkt[3] == 28);
	assert(gipGetLe16(pkt + 12) == 0x045Eu);
	assert(gipGetLe16(pkt + 14) == 0x0B00u);
	assert(gipGetLe16(pkt + 16) == 5u && gipGetLe16(pkt + 18) == 17u);
	// Should not re-announce before 500 ms
	assert(gipProtoNextCtrlTx(&g, pkt, 400) == 0);
	assert(gipProtoNextCtrlTx(&g, pkt, 650) == 32);

	// Host requests Identify (0x04)
	const uint8_t reqId[4] = { GIP_CMD_IDENTIFY, GIP_FLAG_SYSTEM, 1, 0 };
	gipProtoOnRx(&g, reqId, sizeof(reqId), 700);
	assert(g.announced && g.idTxActive && g.idTxReady);

	// Reassemble chunked descriptor using host 0x01 ACKs
	uint8_t reasm[256] = {};
	uint16_t totalExpected = 0, received = 0;
	int chunks = 0;
	while (g.idTxActive) {
		n = gipProtoNextCtrlTx(&g, pkt, 710 + chunks);
		assert(n >= 5);
		assert(pkt[0] == GIP_CMD_IDENTIFY);
		assert(pkt[1] & GIP_FLAG_CHUNK);
		uint16_t clen = 0, vlq = 0;
		uint8_t l1 = gipDecodeVlq(pkt + 3, (uint8_t)(n - 3), &clen);
		assert(l1 > 0);
		uint8_t l2 = gipDecodeVlq(pkt + 3 + l1, (uint8_t)(n - 3 - l1), &vlq);
		assert(l2 > 0);
		if (pkt[1] & GIP_FLAG_CHUNK_START) {
			totalExpected = vlq;
			assert(totalExpected == g.descLen);
			memcpy(reasm, pkt + 3 + l1 + l2, clen);
			received = clen;
		} else if (clen > 0) {
			assert(vlq == received);
			memcpy(reasm + vlq, pkt + 3 + l1 + l2, clen);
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
	assert(gipGetLe16(reasm + 0) == 16u);
	assert(gipGetLe16(reasm + 12) == g.descLen);

	// Host sends Power Mode ON (with NEEDS_ACK)
	const uint8_t pwrOn[5] = { GIP_CMD_POWER, GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK, 5, 1, GIP_POWER_ON };
	gipProtoOnRx(&g, pwrOn, sizeof(pwrOn), 800);
	assert(g.poweredOn);
	n = gipProtoNextCtrlTx(&g, pkt, 801);
	assert(n == 13 && pkt[0] == GIP_CMD_ACK && pkt[2] == 5 && pkt[5] == GIP_CMD_POWER);

	// Guide button press edge
	g.guideState = true;
	g.guidePending = true;
	n = gipProtoNextCtrlTx(&g, pkt, 802);
	assert(n == 6 && pkt[0] == GIP_CMD_GUIDE && pkt[4] == 1 && pkt[5] == 0x5B);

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

	// Input report 0x20: Elite 2 (50 B) with Share + P1..P4
	n = gipBuildInputReport(&g, pkt, GIP_BTN_A | GIP_BTN_MENU, GIP_BTN_LB, 1023, 512, -1000, 2000, 3000, -4000, true, 0x05);
	assert(n == 50 && pkt[0] == GIP_CMD_INPUT && pkt[3] == 46);
	assert(pkt[4] == (GIP_BTN_A | GIP_BTN_MENU) && pkt[5] == GIP_BTN_LB);
	assert(gipGetLe16(pkt + 6) == 1023 && gipGetLe16(pkt + 8) == 512);
	assert(pkt[18] == 0x01); // Share
	assert(pkt[22] == 0x05); // P1 (0x01) | P3 (0x04)
	assert(pkt[23] == 0x00); // profile 0 = unmapped

	// Series X (36 B) with Share
	GipProto gsx;
	gipProtoInit(&gsx, addr, 0x045Eu, 0x0B12u, false);
	n = gipBuildInputReport(&gsx, pkt, GIP_BTN_B, 0, 2000, 0, 0, 0, 0, 0, true, 0x0F);
	assert(n == 36 && pkt[3] == 32 && gipGetLe16(pkt + 6) == 1023 && pkt[18] == 0x01 && pkt[22] == 0x00);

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
