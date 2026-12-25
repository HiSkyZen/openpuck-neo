"""Mode 19, the Wii U / Switch GameCube controller adapter (WUP-028):
OpenPuck/gc_adapter_proto.h against HIDMaestro's gamecube-adapter profile
(fixtures/, MIT), a genuine adapter's descriptors and protocol rules.

  - device descriptor: the genuine one byte for byte, except
    bMaxPacketSize0: HIDMaestro's profile reads 8, a genuine WUP-028 read by
    macOS ioreg reads 64 (node-hid issue #241: "WUP-028", "15/07/2014",
    bcdDevice 256, bMaxPacketSize0 64). Ours is 64, the core's own EP0 (the
    8-byte repacking it replaced enumerated with Code 43 on Windows), and the
    firmware's guard requires exactly this descriptor;
  - configuration (41 B), report descriptor (214 B), strings, attributes and
    power: byte for byte;
  - the validator the firmware runs before attach passes (wTotalLength,
    interface, endpoint addresses / sizes / intervals, no collisions), and
    the core-assembled config (header + function block) is the genuine one;
  - the command rules (protocol.commands): 0x11 motors (shorter than 5 ->
    stall), 0x12 origins (only while polling), 0x13 start, 0x14 stop with
    the polling state, 0x15 halt, 0x16 / 0x17 stall, one pending reply with
    the newest dropped, and the 0x21 input layout (status 0x04 | 0x10).

  - OUT endpoint: every 5-byte command is read on its own, so a motor stop
    right after a motor start is not lost (the periodic rumble on a Switch
    2), and a running motor is sent again before the relay's 2.5 s stop.

  python3 tests/gc_adapter/run.py
"""

import json
import re
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
FIX = json.loads((R / 'tests/gc_adapter/fixtures/hidmaestro_gamecube_adapter.json')
                 .read_text(encoding='utf-8'))


def carr(name, hexs):
    b = bytes.fromhex(hexs)
    return 'static const uint8_t %s[%d] = {%s};\n' % (
        name, len(b), ','.join('0x%02x' % x for x in b))


# the rules this test encodes must still be HIDMaestro's
rules = FIX['protocol']['commands']['rules']
assert [r['match'] for r in rules] == ['11', '11', '12', '13', '14', '15', '16', '17']
assert rules[0].get('minLength') == 5 and rules[1]['set'] == {'stalled': True}
assert rules[3]['set'] == {'polling': True, 'stalled': False}
assert rules[4]['set'] == {'polling': False} and rules[4]['reply'][0]['hex'] == '24'
assert rules[5]['set'] == {'halted': True, 'polling': False}
assert FIX['protocol']['replies'] == {'pending': 1, 'overflow': 'dropNewest'}
assert FIX['protocol']['input']['while'] == ['polling', '!stalled']
assert FIX['attributes'] == 0xE0 and FIX['maxPowerMilliamps'] == 500

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "usb_desc_check.h"
#include "gc_adapter_proto.h"
''' + carr('G_DEV', FIX['deviceDescriptor']) + carr('G_CFG', FIX['configurationDescriptor']) \
    + carr('G_REPORT', FIX['reportDescriptor']) + r'''
typedef std::vector<uint8_t> Bytes;

// The nRF52840 controller driver's OUT rule (dcd_nrf5x.c): a transfer ends on
// a packet shorter than wMaxPacketSize or when its length is reached.
struct OutPipe {
	uint16_t xferLen;
	GcAdapterState *s;
	Bytes buf;
	void packet(const uint8_t *p, uint16_t n)
	{
		const uint16_t mps = GC_ADAPTER_FUNC_DESC[29];
		const uint16_t room = (uint16_t)(xferLen - buf.size());
		const uint16_t k = n < room ? n : room;
		buf.insert(buf.end(), p, p + k);
		if (k == mps && buf.size() < xferLen)
			return;
		if (!buf.empty())
			gcAdapterCommand(s, buf.data(), (uint16_t)buf.size());
		buf.clear();
	}
};

static bool motorAfterStartStop(uint16_t xferLen)
{
	GcAdapterState s;
	gcAdapterReset(&s);
	OutPipe o = { xferLen, &s, Bytes() };
	const uint8_t init[1] = { 0x13 }, on[5] = { 0x11, 1, 0, 0, 0 },
		      off[5] = { 0x11, 0, 0, 0, 0 };
	o.packet(init, 1);
	assert(s.polling);
	o.packet(on, 5);
	for (int i = 0; i < 12; i++) // the stop, repeated
		o.packet(off, 5);
	return s.motor[0] == 1;
}

int main()
{
	// device: the genuine one; bMaxPacketSize0 the ioreg unit's 64, not HIDMaestro's 8
	assert(memcmp(GC_ADAPTER_DEVICE_DESC, G_DEV, 7) == 0 &&
	       memcmp(GC_ADAPTER_DEVICE_DESC + 8, G_DEV + 8, 10) == 0);
	assert(G_DEV[7] == 8 && GC_ADAPTER_DEVICE_DESC[7] == 64);
	assert(udcCheckDevice(GC_ADAPTER_DEVICE_DESC, 18) == UDC_OK);

	// configuration + report descriptor: byte for byte
	assert(sizeof G_CFG == GC_ADAPTER_CFG_LEN &&
	       memcmp(G_CFG, GC_ADAPTER_CONFIG_DESC, sizeof G_CFG) == 0);
	assert(sizeof G_REPORT == sizeof GC_ADAPTER_REPORT_DESC &&
	       memcmp(G_REPORT, GC_ADAPTER_REPORT_DESC, sizeof G_REPORT) == 0);
	// the core's header + the function block = the genuine configuration
	Bytes c = { 9, 2, 0, 0, 1, 1, 0, GC_ADAPTER_CFG_ATTR,
		    (uint8_t)(GC_ADAPTER_MAX_POWER_MA / 2) };
	c.insert(c.end(), GC_ADAPTER_FUNC_DESC,
		 GC_ADAPTER_FUNC_DESC + GC_ADAPTER_FUNC_DESC_LEN);
	c[2] = (uint8_t)c.size();
	assert(c.size() == sizeof G_CFG && memcmp(c.data(), G_CFG, c.size()) == 0);
	UdcInfo info;
	memset(&info, 0, sizeof info);
	assert(udcCheckConfig(GC_ADAPTER_DEVICE_DESC, c.data(),
			      (uint16_t)c.size(), &info) == UDC_OK);
	assert(info.numIf == 1 && !info.composite && info.if0Class == 3);
	assert(info.epUsedIn == (1u << 1) && info.epUsedOut == (1u << 2));
	// HID descriptor length field = the report descriptor
	const uint8_t *hid = GC_ADAPTER_FUNC_DESC + 9;
	assert(hid[1] == 0x21 && (hid[7] | (hid[8] << 8)) == 214);

	// protocol
	GcAdapterState s;
	gcAdapterReset(&s);
	assert(!gcAdapterStreaming(&s)); // nothing before 0x13
	const uint8_t c13[1] = { 0x13 };
	assert(gcAdapterCommand(&s, c13, 1) && gcAdapterStreaming(&s));
	// a short 0x11 stalls, a full one sets the motors
	const uint8_t c11s[3] = { 0x11, 1, 0 };
	assert(gcAdapterCommand(&s, c11s, 3) && s.stalled &&
	       !gcAdapterStreaming(&s));
	assert(gcAdapterCommand(&s, c13, 1) && !s.stalled);
	const uint8_t c11[5] = { 0x11, 1, 0, 2, 0 };
	assert(gcAdapterCommand(&s, c11, 5) && s.motor[0] == 1 &&
	       s.motor[2] == 2);
	// origins snapshot on connect, read by 0x12 while polling
	GcPortData d = { GC_B1_A, 0, 0x81, 0x7F, 0x80, 0x80, 0x10, 0x20 };
	gcAdapterPortLink(&s, 1, true, &d);
	d.lx = 0xFF; // later motion does not move the origin
	gcAdapterPortLink(&s, 1, true, &d);
	const uint8_t c12[1] = { 0x12 };
	assert(gcAdapterCommand(&s, c12, 1));
	assert(s.replyLen == 25 && s.reply[0] == 0x22);
	assert(s.reply[1 + 6] == 0x81 && s.reply[1 + 6 + 5] == 0x20);
	// a second reply while one waits is dropped
	const uint8_t c14[1] = { 0x14 };
	assert(gcAdapterCommand(&s, c14, 1));
	assert(s.reply[0] == 0x22 && !s.polling);
	s.replyLen = 0;
	// 0x12 while not polling: the 0x22 alone
	assert(gcAdapterCommand(&s, c12, 1) && s.replyLen == 1);
	s.replyLen = 0;
	// 0x14 replies 24 + the polling state
	assert(gcAdapterCommand(&s, c13, 1));
	assert(gcAdapterCommand(&s, c14, 1) && s.replyLen == 2 &&
	       s.reply[0] == 0x24 && s.reply[1] == 1 && !s.polling);
	s.replyLen = 0;
	// 0x16 / 0x17 stall, 0x15 halts for good
	assert(gcAdapterCommand(&s, c13, 1));
	const uint8_t c16[1] = { 0x16 }, c17[1] = { 0x17 }, c15[1] = { 0x15 };
	assert(gcAdapterCommand(&s, c16, 1) && s.stalled);
	assert(gcAdapterCommand(&s, c13, 1));
	assert(gcAdapterCommand(&s, c17, 1) && s.stalled);
	assert(gcAdapterCommand(&s, c15, 1) && s.halted && !s.polling);
	assert(!gcAdapterCommand(&s, c13, 1) && !gcAdapterStreaming(&s));
	// unknown commands are not understood
	gcAdapterReset(&s);
	const uint8_t c99[1] = { 0x99 };
	assert(!gcAdapterCommand(&s, c99, 1));

	// 0x21 input
	gcAdapterReset(&s);
	GcPortData ports[4];
	memset(ports, 0, sizeof ports);
	ports[0] = { GC_B1_A | GC_B1_UP, GC_B2_Z, 1, 2, 3, 4, 5, 6 };
	gcAdapterPortLink(&s, 0, true, &ports[0]);
	uint8_t in[GC_ADAPTER_IN_SIZE];
	gcAdapterBuildInput(&s, ports, in);
	assert(in[0] == 0x21);
	assert(in[1] == (GC_PORT_WIRED | GC_PORT_RUMBLE_POWER));
	assert(in[2] == 0x81 && in[3] == 0x02 && in[4] == 1 && in[9] == 6);
	for (int p = 1; p < 4; p++) {
		assert(in[1 + 9 * p] == GC_PORT_RUMBLE_POWER);
		for (int k = 1; k < 9; k++)
			assert(in[1 + 9 * p + k] == 0);
	}
	// sticks: centre 0x80, full scale 0 / 255
	assert(gcAxis(0) == 0x80 && gcAxis(32767) == 255 && gcAxis(-32768) == 0);
	// a start then stops: off at the end, one command per transfer. The
	// model shows the old 64-byte transfer leaving the motor on.
	assert(GC_ADAPTER_FUNC_DESC[27] == GC_ADAPTER_EP_OUT &&
	       GC_ADAPTER_FUNC_DESC[29] == GC_ADAPTER_OUT_SIZE);
	assert(motorAfterStartStop(64));
	assert(!motorAfterStartStop(GC_ADAPTER_OUT_XFER));

	// motor output: changes at once, a running motor again every hold
	// interval, a stopped one never
	GcMotorOut m = { false, 0 };
	assert(gcAdapterMotorAct(&m, false, 999999, 1000) == GC_MOTOR_KEEP);
	assert(gcAdapterMotorAct(&m, true, 5, 1000) == GC_MOTOR_SET);
	m.on = true;
	m.ms = 0xFFFFFF00u; // across the millis() wrap
	assert(gcAdapterMotorAct(&m, true, 0x10, 1000) == GC_MOTOR_KEEP);
	assert(gcAdapterMotorAct(&m, true, 0x10 + 1000, 1000) == GC_MOTOR_HOLD);
	assert(gcAdapterMotorAct(&m, false, 0x10, 1000) == GC_MOTOR_SET);
	puts("gc_adapter: descriptors + protocol ok");
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    src = Path(td) / 't.cpp'
    exe = Path(td) / 't'
    src.write_text(test, encoding='utf-8')
    subprocess.run(['g++', '-std=c++14', '-Wall', '-Wextra',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(R / 'OpenPuck'), str(src), '-o', str(exe)],
                   check=True)
    subprocess.run([str(exe)], check=True)

drv = (R / 'OpenPuck/mode_gc_adapter.cpp').read_text(encoding='utf-8')
assert 'MODE_GC_ADAPTER' in drv and 'GC_ADAPTER_FUNC_DESC' in drv
# every OUT transfer is one packet, and a held motor is really sent again
assert drv.count('GC_ADAPTER_EP_OUT, g_gca.outBuf,') == 3
assert drv.count('GC_ADAPTER_OUT_XFER))') == 3 and 'sizeof g_gca.outBuf' not in drv
hold = drv.index('hapticRumbleResend(p);')
assert hold < drv.index('hapticSteamRumble(a, a, p)')
refresh = int(re.search(r'GCA_RUMBLE_REFRESH_MS (\d+)u', drv).group(1))
hap = (R / 'OpenPuck/haptics.cpp').read_text(encoding='utf-8')
assert refresh < int(re.search(r'g_rumble80Ms\[s\] > (\d+)u', hap).group(1))
print('gc_adapter: firmware wiring ok')
