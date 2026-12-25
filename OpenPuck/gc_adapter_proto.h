// gc_adapter_proto.h -- Wii U / Switch GameCube Controller Adapter (WUP-028,
// 057E:0337), mode 19: descriptors and the command / report state machine.
//
// Pure (no Arduino / TinyUSB), so tests/gc_adapter compiles it on the host.
//
// Source: HIDMaestro profiles/nintendo/gamecube-adapter.json (MIT, commit
// 5cf231155c50f6d49248d9a23d10c70f7bb30182, docs/verification/NS2_SOURCES.lock.md):
// a real adapter's descriptors byte for byte and the command rules Dolphin,
// SDL and loopj's firmware rely on.
//  - USB 2.00, class 00, bMaxPacketSize0 64, bcdDevice 1.00, strings
//    "Nintendo" / "WUP-028" / "15/07/2014" (every unit carries that serial)
//  - one HID interface (bcdHID 1.10, 214-byte report descriptor), interrupt
//    IN 0x81 of 37 bytes and interrupt OUT 0x02 of 5 bytes, both at 8 ms
//  - bmAttributes 0xE0, bMaxPower 500 mA
//  - nothing is sent until the host writes 0x13; from then on every host poll
//    gets report 0x21 (report ID + 4 ports x 9 bytes)
//  - 0x11 sets each port's motor (shorter than 5 bytes: stalled),
//    0x12 replies 0x22 + each port's origin bytes 3..8 (while polling),
//    0x14 replies 0x24 + the polling flag and stops the reports,
//    0x15 halts the adapter until a port reset, 0x16 / 0x17 stall
//  - one reply may wait; a second is dropped
//  - SET_REPORT(Output) strips a leading report ID equal to wValue's;
//    GET_REPORT answers the requested report ID alone; SET_PROTOCOL acks
// Windows' HID parser rejects this report descriptor (as it does a real
// adapter's), so on Windows the interface has no HID collection: Dolphin /
// Slippi / SDL read it through WinUSB (Zadig), as with the real adapter.
// Before Zadig, Device Manager shows a real adapter with Code 10 ("A top
// level collection was declared without a usage or with more than one
// usage"); a Code 43 is an enumeration failure, which a real one never has.
//
// bMaxPacketSize0: HIDMaestro's profile reads 8, a genuine WUP-028 (strings
// "WUP-028" / "15/07/2014") read by macOS ioreg reads 64 (node-hid issue
// #241). The core runs EP0 at 64 (CFG_TUD_ENDPOINT0_SIZE); the earlier 8 was
// served by repacking every EP0 data stage into 8-byte packets, and that
// build enumerated with Code 43 on Windows. 64 is a genuine unit's value and
// needs nothing under the stack.
#pragma once
#include <stdint.h>
#include <string.h>

#define GC_ADAPTER_VID 0x057Eu
#define GC_ADAPTER_PID 0x0337u
#define GC_ADAPTER_BCD_USB 0x0200u
#define GC_ADAPTER_BCD_DEVICE 0x0100u
#define GC_ADAPTER_CFG_ATTR 0xE0u
#define GC_ADAPTER_MAX_POWER_MA 500u
#define GC_ADAPTER_MANUFACTURER "Nintendo"
#define GC_ADAPTER_PRODUCT "WUP-028"
#define GC_ADAPTER_SERIAL "15/07/2014"

#define GC_ADAPTER_EP_IN 0x81u
#define GC_ADAPTER_EP_OUT 0x02u
#define GC_ADAPTER_IN_SIZE 37u
#define GC_ADAPTER_OUT_SIZE 5u
// OUT transfers are armed for exactly one packet. A 0x11 fills the 5-byte
// packet, so it is not a short packet and does not end a longer transfer: a
// 64-byte one collected 13 of them and only the first was read, which lost
// the motor stop after a motor start.
#define GC_ADAPTER_OUT_XFER GC_ADAPTER_OUT_SIZE
#define GC_ADAPTER_INTERVAL 8u
#define GC_ADAPTER_PORTS 4u
#define GC_ADAPTER_PORT_STRIDE 9u
#define GC_ADAPTER_REPORT_IN 0x21u
// longest reply: 0x22 + 4 ports x 6 origin bytes
#define GC_ADAPTER_REPLY_MAX 25u

// Device descriptor (18 B), genuine (bMaxPacketSize0 64, see above)
static const uint8_t GC_ADAPTER_DEVICE_DESC[18] = {
	0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x7E,
	0x05, 0x37, 0x03, 0x00, 0x01, 0x01, 0x02, 0x03, 0x01,
};

// 214-byte HID report descriptor, genuine: one vendor collection per report
// (out 0x11..0x15, in 0x21..0x25)
static const uint8_t GC_ADAPTER_REPORT_DESC[214] = {
	0x05, 0x05, 0x09, 0x00, 0xA1, 0x01, 0x85, 0x11, 0x19, 0x00, 0x2A, 0xFF,
	0x00, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x05, 0x91, 0x00,
	0xC0, 0xA1, 0x01, 0x85, 0x21, 0x19, 0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00,
	0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x25, 0x81, 0x00, 0xC0, 0xA1, 0x01,
	0x85, 0x12, 0x19, 0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00, 0x26, 0xFF, 0x00,
	0x75, 0x08, 0x95, 0x01, 0x91, 0x00, 0xC0, 0xA1, 0x01, 0x85, 0x22, 0x19,
	0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95,
	0x19, 0x81, 0x00, 0xC0, 0xA1, 0x01, 0x85, 0x13, 0x19, 0x00, 0x2A, 0xFF,
	0x00, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x01, 0x91, 0x00,
	0xC0, 0xA1, 0x01, 0x85, 0x23, 0x19, 0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00,
	0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x02, 0x81, 0x00, 0xC0, 0xA1, 0x01,
	0x85, 0x14, 0x19, 0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00, 0x26, 0xFF, 0x00,
	0x75, 0x08, 0x95, 0x01, 0x91, 0x00, 0xC0, 0xA1, 0x01, 0x85, 0x24, 0x19,
	0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95,
	0x02, 0x81, 0x00, 0xC0, 0xA1, 0x01, 0x85, 0x15, 0x19, 0x00, 0x2A, 0xFF,
	0x00, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x01, 0x91, 0x00,
	0xC0, 0xA1, 0x01, 0x85, 0x25, 0x19, 0x00, 0x2A, 0xFF, 0x00, 0x15, 0x00,
	0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x02, 0x81, 0x00, 0xC0,
};

// Interface + HID + two endpoint descriptors (the part after the 9-byte
// configuration header), genuine. Interface 0, fixed endpoints 0x81 / 0x02:
// mode 19 registers nothing else (OpenPuck.ino nintendoClean) and
// usbDescGuardBeforeAttach refuses any other layout.
#define GC_ADAPTER_FUNC_DESC_LEN (9u + 9u + 7u + 7u)
static const uint8_t GC_ADAPTER_FUNC_DESC[GC_ADAPTER_FUNC_DESC_LEN] = {
	0x09, 0x04, 0x00, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00, // IF0 HID
	0x09, 0x21, 0x10, 0x01, 0x00, 0x01, 0x22, 0xD6, 0x00, // HID 1.10, 214 B
	0x07, 0x05, 0x81, 0x03, 0x25, 0x00, 0x08, // IN 0x81 int 37 B 8 ms
	0x07, 0x05, 0x02, 0x03, 0x05, 0x00, 0x08, // OUT 0x02 int 5 B 8 ms
};
#define GC_ADAPTER_CFG_LEN (9u + GC_ADAPTER_FUNC_DESC_LEN)
// The whole configuration descriptor, genuine (41 B)
static const uint8_t GC_ADAPTER_CONFIG_DESC[GC_ADAPTER_CFG_LEN] = {
	0x09, 0x02, 0x29, 0x00, 0x01, 0x01, 0x00, 0xE0, 0xFA, 0x09, 0x04,
	0x00, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00, 0x09, 0x21, 0x10, 0x01,
	0x00, 0x01, 0x22, 0xD6, 0x00, 0x07, 0x05, 0x81, 0x03, 0x25, 0x00,
	0x08, 0x07, 0x05, 0x02, 0x03, 0x05, 0x00, 0x08,
};

// Port status byte (high nibble: connection, bit 2: rumble power)
#define GC_PORT_EMPTY 0x00u
#define GC_PORT_WIRED 0x10u
#define GC_PORT_WIRELESS 0x22u
#define GC_PORT_RUMBLE_POWER 0x04u
// Button bytes
#define GC_B1_A 0x01u
#define GC_B1_B 0x02u
#define GC_B1_X 0x04u
#define GC_B1_Y 0x08u
#define GC_B1_LEFT 0x10u
#define GC_B1_RIGHT 0x20u
#define GC_B1_DOWN 0x40u
#define GC_B1_UP 0x80u
#define GC_B2_START 0x01u
#define GC_B2_Z 0x02u
#define GC_B2_R 0x04u
#define GC_B2_L 0x08u

// One port's eight data bytes (after the status byte). Sticks are 0..255
// centred at 0x80 with Y growing upward.
struct GcPortData {
	uint8_t b1, b2;
	uint8_t lx, ly, cx, cy;
	uint8_t lt, rt;
};

struct GcAdapterState {
	bool polling;
	bool stalled;
	bool halted;
	// the motor bytes of the last 0x11 (one per port, 0 off / 1 on / 2 brake)
	uint8_t motor[GC_ADAPTER_PORTS];
	// a port's sticks / triggers when it connected (0x12)
	uint8_t origin[GC_ADAPTER_PORTS][6];
	bool connected[GC_ADAPTER_PORTS];
	// the one reply that may wait for the IN endpoint
	uint8_t reply[GC_ADAPTER_REPLY_MAX];
	uint8_t replyLen;
};

static inline void gcAdapterReset(GcAdapterState *s)
{
	memset(s, 0, sizeof *s);
}

static inline void gcAdapterQueueReply(GcAdapterState *s, const uint8_t *r,
				       uint8_t n)
{
	// "A reply that finds another still waiting is dropped"
	if (s->replyLen || !n || n > GC_ADAPTER_REPLY_MAX)
		return;
	memcpy(s->reply, r, n);
	s->replyLen = n;
}

// One command from the OUT endpoint or a SET_REPORT data stage (report ID
// already stripped by the caller when it equalled wValue's). Returns true
// when it was understood.
static inline bool gcAdapterCommand(GcAdapterState *s, const uint8_t *c,
				    uint16_t n)
{
	if (!n || s->halted)
		return false;
	switch (c[0]) {
	case 0x11:
		if (n < 5) {
			s->stalled = true;
			return true;
		}
		memcpy(s->motor, c + 1, GC_ADAPTER_PORTS);
		return true;
	case 0x12: {
		uint8_t r[GC_ADAPTER_REPLY_MAX];
		uint8_t k = 0;
		r[k++] = 0x22;
		if (s->polling)
			for (uint8_t p = 0; p < GC_ADAPTER_PORTS; p++) {
				memcpy(r + k, s->origin[p], 6);
				k += 6;
			}
		gcAdapterQueueReply(s, r, k);
		return true;
	}
	case 0x13:
		s->polling = true;
		s->stalled = false;
		return true;
	case 0x14: {
		const uint8_t r[2] = { 0x24, (uint8_t)(s->polling ? 1 : 0) };
		gcAdapterQueueReply(s, r, 2);
		s->polling = false;
		return true;
	}
	case 0x15:
		s->halted = true;
		s->polling = false;
		return true;
	case 0x16:
	case 0x17:
		s->stalled = true;
		return true;
	default:
		return false;
	}
}

// Whether the IN endpoint carries input reports now
static inline bool gcAdapterStreaming(const GcAdapterState *s)
{
	return s->polling && !s->stalled && !s->halted;
}

// One port's motor as last handed to the haptics relay
struct GcMotorOut {
	bool on;
	uint32_t ms;
};
enum GcMotorAct {
	GC_MOTOR_KEEP, // nothing to send
	GC_MOTOR_SET, // the state changed
	GC_MOTOR_HOLD, // still running: send it again
};
// What to send for a port that should (not) run now. A motor runs until the
// host stops it, but the relay stops one 2.5 s after its last frame, so a
// running one is sent again every holdMs.
static inline GcMotorAct gcAdapterMotorAct(const GcMotorOut *m, bool want,
					   uint32_t now, uint32_t holdMs)
{
	if (want != m->on)
		return GC_MOTOR_SET;
	return want && (uint32_t)(now - m->ms) >= holdMs ? GC_MOTOR_HOLD :
							   GC_MOTOR_KEEP;
}

// Marks a port connected / disconnected; a connect snapshots its origin
static inline void gcAdapterPortLink(GcAdapterState *s, uint8_t port, bool up,
				     const GcPortData *d)
{
	if (port >= GC_ADAPTER_PORTS)
		return;
	if (up && !s->connected[port] && d) {
		const uint8_t o[6] = {
			d->lx, d->ly, d->cx, d->cy, d->lt, d->rt
		};
		memcpy(s->origin[port], o, 6);
	}
	if (!up)
		memset(s->origin[port], 0, 6);
	s->connected[port] = up;
}

// Report 0x21 (37 B): report ID, then per port status + 8 data bytes. An
// empty port carries its status alone (rumble power set, as on an adapter
// with its second plug in) and zero data.
static inline void gcAdapterBuildInput(const GcAdapterState *s,
				       const GcPortData port[GC_ADAPTER_PORTS],
				       uint8_t out[GC_ADAPTER_IN_SIZE])
{
	memset(out, 0, GC_ADAPTER_IN_SIZE);
	out[0] = GC_ADAPTER_REPORT_IN;
	for (uint8_t p = 0; p < GC_ADAPTER_PORTS; p++) {
		uint8_t *q = out + 1 + p * GC_ADAPTER_PORT_STRIDE;
		q[0] = GC_PORT_RUMBLE_POWER;
		if (!s->connected[p])
			continue;
		q[0] |= GC_PORT_WIRED;
		const GcPortData &d = port[p];
		const uint8_t v[8] = { d.b1, d.b2, d.lx, d.ly,
				       d.cx, d.cy, d.lt, d.rt };
		memcpy(q + 1, v, 8);
	}
}

// int16 stick axis (centre 0, up positive) -> GameCube byte (centre 0x80)
static inline uint8_t gcAxis(int16_t v)
{
	int32_t o = 128 + ((int32_t)v + (v < 0 ? -128 : 128)) / 256;
	if (v == 0)
		o = 128;
	return (uint8_t)(o < 0 ? 0 : (o > 255 ? 255 : o));
}
