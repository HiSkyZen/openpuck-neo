// gip_proto.h -- pure MS-GIPUSB framing, handshake, rumble envelope, and input
// report helpers shared between mode_xbox_gip.cpp and host unit tests.
#pragma once
#include <stdint.h>
#include <string.h>

enum GipCmd : uint8_t {
	GIP_CMD_ACK = 0x01,
	GIP_CMD_ANNOUNCE = 0x02,
	GIP_CMD_STATUS = 0x03,
	GIP_CMD_IDENTIFY = 0x04,
	GIP_CMD_POWER = 0x05,
	GIP_CMD_AUTH = 0x06,
	GIP_CMD_GUIDE = 0x07,
	GIP_CMD_RUMBLE = 0x09,
	GIP_CMD_LED = 0x0A,
	GIP_CMD_SERIAL = 0x1E,
	GIP_CMD_INPUT = 0x20
};

enum GipFlags : uint8_t {
	GIP_FLAG_NEEDS_ACK = 0x10,
	GIP_FLAG_SYSTEM = 0x20,
	GIP_FLAG_CHUNK_START = 0x40,
	GIP_FLAG_CHUNK = 0x80
};

enum GipPowerMode : uint8_t {
	GIP_POWER_ON = 0x00,
	GIP_POWER_SLEEP = 0x01,
	GIP_POWER_OFF = 0x04
};

// GIP 0x20 button byte 0 (data[4]) and byte 1 (data[5])
enum GipBtn0 : uint8_t {
	GIP_BTN_SYNC = 0x01,
	GIP_BTN_MENU = 0x04, // Start
	GIP_BTN_VIEW = 0x08, // Back
	GIP_BTN_A = 0x10,
	GIP_BTN_B = 0x20,
	GIP_BTN_X = 0x40,
	GIP_BTN_Y = 0x80
};

enum GipBtn1 : uint8_t {
	GIP_BTN_DUP = 0x01,
	GIP_BTN_DDOWN = 0x02,
	GIP_BTN_DLEFT = 0x04,
	GIP_BTN_DRIGHT = 0x08,
	GIP_BTN_LB = 0x10,
	GIP_BTN_RB = 0x20,
	GIP_BTN_L3 = 0x40,
	GIP_BTN_R3 = 0x80
};

// GIP 0x09 motor enable bits (payload[1])
#define GIP_MOTOR_RM 0x01u
#define GIP_MOTOR_LM 0x02u
#define GIP_MOTOR_RT 0x04u
#define GIP_MOTOR_LT 0x08u

#define GIP_MAX_PACKET 64u
#define GIP_CHUNK_PAYLOAD 58u
#define GIP_ANNOUNCE_MS 500u

static inline uint8_t gipNextSeq(uint8_t &seq)
{
	if (++seq == 0)
		seq = 1;
	return seq;
}

static inline uint8_t gipEncodeVlq(uint8_t *out, uint16_t v)
{
	if (v < 0x80u) {
		out[0] = (uint8_t)v;
		return 1;
	}
	out[0] = (uint8_t)((v & 0x7Fu) | 0x80u);
	out[1] = (uint8_t)((v >> 7) & 0x7Fu);
	return 2;
}

static inline uint8_t gipDecodeVlq(const uint8_t *in, uint8_t maxLen,
				   uint16_t *out)
{
	uint16_t val = 0;
	uint8_t shift = 0;
	for (uint8_t i = 0; i < maxLen && i < 2; i++) {
		val |= (uint16_t)(in[i] & 0x7Fu) << shift;
		if (!(in[i] & 0x80u)) {
			*out = val;
			return (uint8_t)(i + 1);
		}
		shift += 7;
	}
	*out = val;
	return 0;
}

static inline void gipPutLe16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xFFu);
	p[1] = (uint8_t)(v >> 8);
}

static inline uint16_t gipGetLe16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

// Build a GIP 0x04 binary metadata descriptor into out[0..cap-1]. Returns total
// byte length. Lists IController, IGamepad, INavigationController, and
// IConsoleFunctionMap (Share) so Windows xboxgip.sys and Linux xone bind as a
// full Xbox Series X / Elite 2 gamepad.
static inline uint16_t gipBuildMetadataDesc(uint8_t *out, uint16_t cap,
					    bool isElite2)
{
	(void)isElite2;
	static const uint8_t kInCmds[] = { 0x01, 0x02, 0x03, 0x04,
					   0x06, 0x07, 0x1E };
	static const uint8_t kOutCmds[] = { 0x01, 0x04, 0x05, 0x06, 0x0A };
	static const char kPrefType[] = "Windows.Xbox.Input.Gamepad";
	// Little-endian GUIDs per MS-GIPUSB
	static const uint8_t kGuids[4][16] = {
		// Windows.Xbox.Input.IController {9776FF56-9BFD-4581-AD45-B645BBA526D6}
		{ 0x56, 0xFF, 0x76, 0x97, 0xFD, 0x9B, 0x81, 0x45, 0xAD, 0x45,
		  0xB6, 0x45, 0xBB, 0xA5, 0x26, 0xD6 },
		// Microsoft.Xbox.Input.IGamepad {082E402C-07DF-45E1-A5AB-A3127AF197B5}
		{ 0x2C, 0x40, 0x2E, 0x08, 0xDF, 0x07, 0xE1, 0x45, 0xA5, 0xAB,
		  0xA3, 0x12, 0x7A, 0xF1, 0x97, 0xB5 },
		// Windows.Xbox.Input.INavigationController {B8F31FE7-7386-40E9-A9F8-2F21263ACFB7}
		{ 0xE7, 0x1F, 0xF3, 0xB8, 0x86, 0x73, 0xE9, 0x40, 0xA9, 0xF8,
		  0x2F, 0x21, 0x26, 0x3A, 0xCF, 0xB7 },
		// Windows.Xbox.Input.IConsoleFunctionMap {ECDDD2FE-D387-4294-BD96-1A712E3DC77D}
		{ 0xFE, 0xD2, 0xDD, 0xEC, 0x87, 0xD3, 0x94, 0x42, 0xBD, 0x96,
		  0x1A, 0x71, 0x2E, 0x3D, 0xC7, 0x7D },
	};
	const uint16_t prefLen = (uint16_t)(sizeof(kPrefType) - 1);
	// Offsets inside the DeviceMetadata section (starts at byte 16)
	const uint16_t offFw = 16u;
	const uint16_t offIn = (uint16_t)(offFw + 1u + 4u);
	const uint16_t offOut = (uint16_t)(offIn + 1u + sizeof(kInCmds));
	const uint16_t offPref = (uint16_t)(offOut + 1u + sizeof(kOutCmds));
	const uint16_t offGuids = (uint16_t)(offPref + 1u + 2u + prefLen);
	const uint16_t devMetaLen = (uint16_t)(offGuids + 1u + sizeof(kGuids));
	const uint16_t totalLen = (uint16_t)(16u + devMetaLen);
	if (cap < totalLen)
		return 0;

	memset(out, 0, totalLen);
	// Header (16 bytes)
	gipPutLe16(out + 0, 16u);
	gipPutLe16(out + 2, 1u); // version major
	gipPutLe16(out + 4, 0u); // version minor
	gipPutLe16(out + 6, 0u);
	gipPutLe16(out + 8, 0u); // message metadata length
	gipPutLe16(out + 10, devMetaLen);
	gipPutLe16(out + 12, totalLen);
	gipPutLe16(out + 14, 0u);

	// DeviceMetadata offset table (16 bytes at out + 16)
	uint8_t *dm = out + 16;
	gipPutLe16(dm + 0, offFw);
	gipPutLe16(dm + 2, 0u); // audio formats (none)
	gipPutLe16(dm + 4, offIn);
	gipPutLe16(dm + 6, offOut);
	gipPutLe16(dm + 8, offPref);
	gipPutLe16(dm + 10, offGuids);
	gipPutLe16(dm + 12, 0u); // HID descriptor (none)
	gipPutLe16(dm + 14, 0u);

	// Firmware versions: 1 entry (1.0)
	dm[offFw] = 1u;
	gipPutLe16(dm + offFw + 1, 1u);
	gipPutLe16(dm + offFw + 3, 0u);

	// In system commands
	dm[offIn] = (uint8_t)sizeof(kInCmds);
	memcpy(dm + offIn + 1, kInCmds, sizeof(kInCmds));

	// Out system commands
	dm[offOut] = (uint8_t)sizeof(kOutCmds);
	memcpy(dm + offOut + 1, kOutCmds, sizeof(kOutCmds));

	// Preferred types
	dm[offPref] = 1u;
	gipPutLe16(dm + offPref + 1, prefLen);
	memcpy(dm + offPref + 3, kPrefType, prefLen);

	// Supported interface GUIDs
	dm[offGuids] = 4u;
	memcpy(dm + offGuids + 1, kGuids, sizeof(kGuids));

	return totalLen;
}

// Per-motor timed envelope for GIP 0x09 rumble (duration, off-delay, repeat).
struct GipMotorEnv {
	uint8_t target; // configured intensity 0..100
	uint8_t cur; // currently playing 0..100
	uint8_t repeat; // remaining repeat cycles
	uint16_t durMs;
	uint16_t delayMs;
	bool inDelay;
	unsigned long phaseStartMs;
};

struct GipRumbleState {
	// 0 = LM, 1 = RM, 2 = LT, 3 = RT
	GipMotorEnv m[4];
	bool dirty;
};

static inline void gipRumbleReset(GipRumbleState *st)
{
	memset(st, 0, sizeof(*st));
}

// Parse a GIP 0x09 rumble payload (len >= 8) and update masked motors.
static inline void gipRumbleApply(GipRumbleState *st, const uint8_t *pl,
				  uint8_t plen, unsigned long nowMs)
{
	if (plen < 8)
		return;
	const uint8_t mask = pl[1];
	const uint8_t vals[4] = {
		pl[4] > 100u ? (uint8_t)100u : pl[4], // LM
		pl[5] > 100u ? (uint8_t)100u : pl[5], // RM
		pl[2] > 100u ? (uint8_t)100u : pl[2], // LT
		pl[3] > 100u ? (uint8_t)100u : pl[3], // RT
	};
	static const uint8_t kMaskBits[4] = { GIP_MOTOR_LM, GIP_MOTOR_RM,
					      GIP_MOTOR_LT, GIP_MOTOR_RT };
	const uint16_t durMs = (uint16_t)pl[6] * 10u;
	const uint16_t delayMs = (uint16_t)pl[7] * 10u;
	const uint8_t rep = plen >= 9 ? pl[8] : 0;

	for (uint8_t i = 0; i < 4; i++) {
		if (!(mask & kMaskBits[i]))
			continue;
		GipMotorEnv &e = st->m[i];
		e.target = vals[i];
		e.durMs = durMs;
		e.delayMs = delayMs;
		e.repeat = rep;
		e.inDelay = false;
		e.phaseStartMs = nowMs;
		e.cur = (vals[i] && durMs) ? vals[i] : 0;
		st->dirty = true;
	}
}

// Advance rumble envelopes. Returns true when any motor's active output changed.
static inline bool gipRumbleTick(GipRumbleState *st, unsigned long nowMs,
				 uint8_t out[4])
{
	bool changed = st->dirty;
	st->dirty = false;
	for (uint8_t i = 0; i < 4; i++) {
		GipMotorEnv &e = st->m[i];
		if (!e.target) {
			if (e.cur) {
				e.cur = 0;
				changed = true;
			}
			continue;
		}
		unsigned long elapsed = nowMs - e.phaseStartMs;
		if (!e.inDelay) {
			if (e.cur && elapsed >= e.durMs) {
				if (e.repeat > 0) {
					e.repeat--;
					if (e.delayMs > 0) {
						e.inDelay = true;
						e.cur = 0;
						e.phaseStartMs = nowMs;
						changed = true;
					} else {
						e.phaseStartMs = nowMs;
					}
				} else {
					e.target = 0;
					e.cur = 0;
					changed = true;
				}
			}
		} else {
			if (elapsed >= e.delayMs) {
				e.inDelay = false;
				e.cur = e.target;
				e.phaseStartMs = nowMs;
				changed = true;
			}
		}
		out[i] = e.cur;
	}
	return changed;
}

// Pure GIP protocol state machine (announce, chunked identify, power, ack, guide).
struct GipProto {
	uint8_t addr[6];
	uint16_t vid;
	uint16_t pid;
	bool isElite2;

	uint8_t desc[224];
	uint16_t descLen;

	uint8_t seqSys;
	uint8_t seqInput;

	bool announced;
	bool identified;
	bool poweredOn;
	bool guideState;
	unsigned long lastAnnounceMs;

	// Chunked 0x04 Identify TX state
	bool idTxActive;
	bool idTxReady;
	uint16_t idTxOffset;
	uint8_t idTxSeq;

	// Pending 0x01 ACK
	bool ackPending;
	uint8_t ackCmd;
	uint8_t ackFlags;
	uint8_t ackSeq;
	uint16_t ackLen;

	// Pending 0x07 Guide edge
	bool guidePending;

	GipRumbleState rumble;
};

static inline void gipProtoInit(GipProto *g, const uint8_t addr[6],
				uint16_t vid, uint16_t pid, bool isElite2)
{
	memset(g, 0, sizeof(*g));
	memcpy(g->addr, addr, 6);
	g->vid = vid;
	g->pid = pid;
	g->isElite2 = isElite2;
	g->descLen = gipBuildMetadataDesc(g->desc, sizeof(g->desc), isElite2);
}

static inline uint8_t gipBuildAnnounce(GipProto *g, uint8_t out[GIP_MAX_PACKET])
{
	memset(out, 0, 32);
	out[0] = GIP_CMD_ANNOUNCE;
	out[1] = GIP_FLAG_SYSTEM;
	out[2] = gipNextSeq(g->seqSys);
	out[3] = 28u;
	uint8_t *p = out + 4;
	memcpy(p + 0, g->addr, 6);
	p[6] = 0;
	p[7] = 0;
	gipPutLe16(p + 8, g->vid);
	gipPutLe16(p + 10, g->pid);
	// Firmware version 5.17.3202.0 (matches 5.x Series X / Elite 2 reports)
	gipPutLe16(p + 12, 5u);
	gipPutLe16(p + 14, 17u);
	gipPutLe16(p + 16, 3202u);
	gipPutLe16(p + 18, 0u);
	// Hardware version 1.0.0.0
	gipPutLe16(p + 20, 1u);
	gipPutLe16(p + 22, 0u);
	gipPutLe16(p + 24, 0u);
	gipPutLe16(p + 26, 0u);
	return 32u;
}

static inline uint8_t gipBuildAck(const GipProto *g,
				  uint8_t out[GIP_MAX_PACKET])
{
	memset(out, 0, 13);
	out[0] = GIP_CMD_ACK;
	out[1] = GIP_FLAG_SYSTEM;
	out[2] = g->ackSeq;
	out[3] = 9u;
	out[4] = 0x00;
	out[5] = g->ackCmd;
	out[6] = (uint8_t)(g->ackFlags & GIP_FLAG_SYSTEM);
	gipPutLe16(out + 7, g->ackLen);
	gipPutLe16(out + 9, 0u);
	gipPutLe16(out + 11, 0u);
	return 13u;
}

static inline uint8_t gipBuildIdentifyChunk(GipProto *g,
					    uint8_t out[GIP_MAX_PACKET])
{
	if (!g->idTxActive)
		return 0;
	uint8_t pos = 0;
	out[pos++] = GIP_CMD_IDENTIFY;
	const bool first = (g->idTxOffset == 0);
	const uint16_t rem = (g->idTxOffset < g->descLen) ?
				     (uint16_t)(g->descLen - g->idTxOffset) :
				     0u;
	if (rem == 0) {
		// Final empty chunk signals descriptor completion
		out[pos++] = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_CHUNK);
		out[pos++] = g->idTxSeq;
		out[pos++] = 0u;
		pos += gipEncodeVlq(out + pos, g->descLen);
		g->idTxActive = false;
		g->idTxReady = false;
		g->identified = true;
		return pos;
	}
	uint8_t flags = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_CHUNK |
				  GIP_FLAG_NEEDS_ACK);
	if (first)
		flags |= GIP_FLAG_CHUNK_START;
	out[pos++] = flags;
	out[pos++] = g->idTxSeq;
	// Reserve 1 byte for chunk payload len + up to 2 bytes for offset/total VLQ
	uint16_t vlqVal = first ? g->descLen : g->idTxOffset;
	uint8_t vlqLen = vlqVal < 0x80u ? 1u : 2u;
	uint8_t maxData = (uint8_t)(GIP_MAX_PACKET - (3u + 1u + vlqLen));
	uint8_t chunk = rem < maxData ? (uint8_t)rem : maxData;
	out[pos++] = chunk;
	pos += gipEncodeVlq(out + pos, vlqVal);
	memcpy(out + pos, g->desc + g->idTxOffset, chunk);
	pos += chunk;
	g->idTxOffset = (uint16_t)(g->idTxOffset + chunk);
	g->idTxReady = false;
	return pos;
}

static inline uint8_t gipBuildGuide(GipProto *g, uint8_t out[GIP_MAX_PACKET])
{
	out[0] = GIP_CMD_GUIDE;
	out[1] = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK);
	out[2] = gipNextSeq(g->seqSys);
	out[3] = 2u;
	out[4] = g->guideState ? 0x01u : 0x00u;
	out[5] = 0x5Bu;
	g->guidePending = false;
	return 6u;
}

// Handle one host->device GIP packet received on the interrupt OUT endpoint.
static inline void gipProtoOnRx(GipProto *g, const uint8_t *buf, uint16_t len,
				unsigned long nowMs)
{
	if (!buf || len < 4)
		return;
	const uint8_t cmd = buf[0];
	const uint8_t flags = buf[1];
	const uint8_t seq = buf[2];
	uint16_t plen = 0;
	uint8_t hdrLen = gipDecodeVlq(buf + 3, (uint8_t)(len - 3), &plen);
	if (!hdrLen)
		return;
	uint16_t off = (uint16_t)(3u + hdrLen);
	if (flags & GIP_FLAG_CHUNK) {
		uint16_t chunkOff = 0;
		uint8_t cl = gipDecodeVlq(buf + off, (uint8_t)(len - off),
					  &chunkOff);
		if (!cl)
			return;
		off = (uint16_t)(off + cl);
	}
	if (off > len)
		return;
	if (off + plen > len)
		plen = (uint16_t)(len - off);
	const uint8_t *pl = buf + off;

	if (cmd == GIP_CMD_ACK && plen >= 5) {
		const uint8_t ackedCmd = pl[1];
		if (ackedCmd == GIP_CMD_IDENTIFY && g->idTxActive) {
			uint16_t rcvd = gipGetLe16(pl + 3);
			if (rcvd <= g->descLen)
				g->idTxOffset = rcvd;
			g->idTxReady = true;
		}
		return;
	}

	if (cmd == GIP_CMD_IDENTIFY) {
		g->announced = true;
		g->idTxActive = true;
		g->idTxReady = true;
		g->idTxOffset = 0;
		g->idTxSeq = gipNextSeq(g->seqSys);
		return;
	}

	if (cmd == GIP_CMD_POWER && plen >= 1) {
		g->announced = true;
		g->poweredOn = (pl[0] == GIP_POWER_ON);
		if (!g->poweredOn)
			gipRumbleReset(&g->rumble);
	} else if (cmd == GIP_CMD_RUMBLE) {
		gipRumbleApply(&g->rumble, pl, (uint8_t)plen, nowMs);
	}

	if (flags & GIP_FLAG_NEEDS_ACK) {
		g->ackPending = true;
		g->ackCmd = cmd;
		g->ackFlags = flags;
		g->ackSeq = seq;
		g->ackLen = plen;
	}
}

// Pull the next pending control/system packet to transmit (ACK > Identify chunk >
// Guide > periodic Arrival). Returns byte length or 0 if none due.
static inline uint8_t gipProtoNextCtrlTx(GipProto *g,
					 uint8_t out[GIP_MAX_PACKET],
					 unsigned long nowMs)
{
	if (g->ackPending) {
		g->ackPending = false;
		return gipBuildAck(g, out);
	}
	if (g->idTxActive && g->idTxReady)
		return gipBuildIdentifyChunk(g, out);
	if (g->guidePending && g->poweredOn)
		return gipBuildGuide(g, out);
	if (!g->announced &&
	    (!g->lastAnnounceMs ||
	     (unsigned long)(nowMs - g->lastAnnounceMs) >= GIP_ANNOUNCE_MS)) {
		g->lastAnnounceMs = nowMs ? nowMs : 1u;
		return gipBuildAnnounce(g, out);
	}
	return 0;
}

// Build a GIP 0x20 gamepad input report.
// Series X (0B12): 36 bytes (32B payload), Share at data[18] bit 0.
// Elite 2 (0B00, fw 5.x): 50 bytes (46B payload), Share at data[18] bit 0,
// paddles at data[22] (P1=0x01, P2=0x02, P3=0x04, P4=0x08), profile=0 at data[23].
static inline uint8_t
gipBuildInputReport(GipProto *g, uint8_t out[GIP_MAX_PACKET], uint8_t btn0,
		    uint8_t btn1, uint16_t lt10, uint16_t rt10, int16_t lx,
		    int16_t ly, int16_t rx, int16_t ry, bool share,
		    uint8_t paddles)
{
	const uint8_t plen = g->isElite2 ? 46u : 32u;
	const uint8_t total = (uint8_t)(4u + plen);
	memset(out, 0, total);
	out[0] = GIP_CMD_INPUT;
	out[1] = 0x00;
	out[2] = gipNextSeq(g->seqInput);
	out[3] = plen;
	out[4] = btn0;
	out[5] = btn1;
	if (lt10 > 1023u)
		lt10 = 1023u;
	if (rt10 > 1023u)
		rt10 = 1023u;
	gipPutLe16(out + 6, lt10);
	gipPutLe16(out + 8, rt10);
	gipPutLe16(out + 10, (uint16_t)lx);
	gipPutLe16(out + 12, (uint16_t)ly);
	gipPutLe16(out + 14, (uint16_t)rx);
	gipPutLe16(out + 16, (uint16_t)ry);
	out[18] = share ? 0x01u : 0x00u;
	if (g->isElite2) {
		out[22] = (uint8_t)(paddles & 0x0Fu);
		out[23] =
			0x00; // unmapped default profile -> raw paddles exposed
	}
	return total;
}
