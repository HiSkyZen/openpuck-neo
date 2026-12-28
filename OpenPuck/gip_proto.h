// gip_proto.h -- pure MS-GIPUSB framing, handshake, rumble envelope, and input
// report helpers shared between mode_xbox_gip.cpp and host unit tests.
#pragma once
#include "elite2_profile.h"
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
	GIP_CMD_UNMAPPED = 0x0C,
	// Host clock probe (Windows sends it every ~5 s, system flag, no ACK):
	// payload 00 + 4-byte host time. The device answers 00 + that time +
	// its receive and send times, both on a microsecond clock (genuine
	// Elite 2 captures: device - host deltas track at 1 us / us).
	GIP_CMD_TIME_SYNC = 0x0D,
	// Elite 2 live LED colour preview: 0E 00 seq 05 mode 00 R G B
	GIP_CMD_ELITE_LED = 0x0E,
	GIP_CMD_SERIAL = 0x1E,
	GIP_CMD_INPUT = 0x20,
	GIP_CMD_VENDOR = 0x4D
};

enum GipFlags : uint8_t {
	GIP_FLAG_NEEDS_ACK = 0x10,
	GIP_FLAG_SYSTEM = 0x20,
	GIP_FLAG_CHUNK_START = 0x40,
	GIP_FLAG_CHUNK = 0x80
};

// GIP 0x05 Set Device State payloads (MS-GIPUSB 3.1.5.5.5)
enum GipPowerMode : uint8_t {
	GIP_POWER_ON = 0x00, // Start
	GIP_POWER_SLEEP = 0x01, // Stop
	GIP_POWER_FULL = 0x03, // wireless idle-timer reset; USB ignores it
	GIP_POWER_OFF = 0x04,
	// Quiesce: focus change / Guide opened -> clear all motor state. Elite
	// hosts also send it after a profile commit to reload the profile.
	GIP_POWER_QUIESCE = 0x05,
	GIP_POWER_RESET = 0x07
};

// GIP 0x1E Extended Command sub-commands and status codes (3.1.5.5.10)
#define GIP_EXT_GET_CAPS 0x00u
#define GIP_EXT_GET_TELEMETRY 0x01u
#define GIP_EXT_GET_SERIAL 0x04u
#define GIP_EXT_OK 0x00u
#define GIP_EXT_NOT_SUPPORTED 0x01u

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
// Elite 2 fw 5.17+ 0x20 payload (genuine captures; SDL hidapi_xboxone reads
// paddles at [14], profile at [20]); the last 8 bytes are two device-clock
// stamps (us).
#define GIP_ELITE_INPUT_LEN 47u
// Elite 2 firmware advertised in Hello and metadata: 5.23.6.0
#define GIP_ELITE_FW_MINOR 23u
#define GIP_ELITE_FW_BUILD 6u
#define GIP_ELITE_PADDLES_AT 14u
#define GIP_ELITE_PROFILE_AT 20u
#define GIP_ELITE_STAMP_AT 39u
// Series X|S fw 5.5+ 0x20 payload (genuine 5.9 captures; SDL reads Share at
// payload[18] for a 44-byte report), the same two clock stamps at its end.
#define GIP_SERIES_INPUT_LEN 44u
#define GIP_SERIES_SHARE_AT 18u
#define GIP_SERIES_STAMP_AT 36u
// 0x1E Get Capabilities bitmap of a genuine Series X|S (subs 0, 1, 2, 4, 8,
// 9, 10). Windows asks only for 0, 1 and 4; the rest answer NOT_SUPPORTED.
#define GIP_SERIES_EXT_CAPS0 0x17u
#define GIP_SERIES_EXT_CAPS1 0x07u
#define GIP_ANNOUNCE_MS 500u
// Longest fragmented host message accepted (a 0x06 certificate exchange
// message; a 0x4D write is at most 3 + 56 bytes)
#define GIP_RX_ASM_MAX 320u

// ---- 0x06 Security ----
// Layout from medusalix/xone auth/auth.c and the genuine Series X|S <->
// Windows capture. A handshake payload starts context (00), options, error,
// command, length (BE16); options 0x40 = from host, 0xC0 = from client,
// 0x01 = acknowledge, 0x02 = request. Context 01 is control: 01 00 =
// complete (the host's "auth done", 06 20 xx 02 01 00), 01 01 = reset.
// The host sends Hello (v1 0x01 / v2 0x21), then requests the client hello,
// certificate and public key (v1 RSA, v2 ECDH P-256), exchanges finished
// transcripts (HMAC-SHA256 PRF) and sends complete. The certificate and the
// signatures need the genuine controller's security chip: the puck cannot
// produce them, so on its own it acknowledges the Hello and declines the
// first request with an error, which ends the handshake at once instead of
// leaving the host to time out.
// MS-GIPUSB (rev. 2024-09-16) 5.1 and note <1>: Windows 10 21H2 / 11 no
// longer require USB devices to authenticate; a device opts out of the USB
// security exchange with this interface GUID in its metadata, and the host
// then succeeds the exchange by default.
#define GIP_AUTH_CTX_HANDSHAKE 0x00u
#define GIP_AUTH_CTX_CONTROL 0x01u
#define GIP_AUTH_OPT_ACK 0x01u
#define GIP_AUTH_OPT_REQUEST 0x02u
#define GIP_AUTH_OPT_FROM_CLIENT 0xC0u
#define GIP_AUTH_CTRL_COMPLETE 0x00u
#define GIP_AUTH_CTRL_RESET 0x01u
// "declined": no capture shows a device-side refusal; any non-zero error
// byte makes xone stop (auth.c: hdr->error -> -EPROTO)
#define GIP_AUTH_ERR_DECLINED 0x01u
enum GipAuthState : uint8_t {
	GIP_AUTH_IDLE = 0,
	GIP_AUTH_HELLO, // Hello acknowledged
	GIP_AUTH_RELAYED, // handed to the relay hook
	GIP_AUTH_DECLINED,
	GIP_AUTH_DONE // the host sent complete
};
// {7A34CE77-7DE2-45C6-8CA4-0042C08BD94A}, little-endian as in metadata
static const uint8_t GIP_AUTH_OPT_OUT_GUID[16] = { 0x77, 0xCE, 0x34, 0x7A,
						   0xE2, 0x7D, 0xC6, 0x45,
						   0x8C, 0xA4, 0x00, 0x42,
						   0xC0, 0x8B, 0xD9, 0x4A };
// Status cadence after Start: every second for 10 s, then every 20 s
#define GIP_STATUS_FAST_MS 1000u
#define GIP_STATUS_FAST_WINDOW_MS 10000u
#define GIP_STATUS_MS 20000u
// A metadata fragment waits this long for the host's ACK before it is resent
// from the last acknowledged offset. The host gives up on a reliable message
// after 1 s, so after GIP_ID_MAX_RETRIES the device goes back to Hello.
#define GIP_ID_ACK_TIMEOUT_MS 500u
#define GIP_ID_MAX_RETRIES 4u
// Off/Reset: the powering-off status must reach the host before teardown
#define GIP_RESET_DELAY_MS 500u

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
	// MS-GIPUSB allows up to 4 length bytes. A value past 64 KiB can never
	// describe a real message, so it is rejected rather than truncated.
	uint32_t val = 0;
	uint8_t shift = 0;
	for (uint8_t i = 0; i < maxLen && i < 4; i++) {
		val |= (uint32_t)(in[i] & 0x7Fu) << shift;
		if (!(in[i] & 0x80u)) {
			if (val > 0xFFFFu)
				break;
			*out = (uint16_t)val;
			return (uint8_t)(i + 1);
		}
		shift += 7;
	}
	*out = (uint16_t)(val & 0xFFFFu);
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

// The 0x04 metadata a genuine Series X|S (1914, fw 5.9.2709) sends Windows,
// reassembled from a USB capture of the user's controller: 0x20 input up to
// 44 B, 0x09 rumble 60 B, nine device -> host and eight host -> device
// system commands, six interface GUIDs (the four below plus two Microsoft
// has not named publicly).
static const uint8_t GIP_SERIES_META[236] = {
	0x10, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0xEC, 0x00, 0xAD, 0x00, 0x16, 0x00, 0x1B, 0x00, 0x1C, 0x00,
	0x26, 0x00, 0x2F, 0x00, 0x4C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x01, 0x05, 0x00, 0x09, 0x00, 0x00, 0x09, 0x01, 0x02, 0x03,
	0x04, 0x06, 0x07, 0x0C, 0x0D, 0x1E, 0x08, 0x01, 0x04, 0x05, 0x06, 0x0A,
	0x0C, 0x0D, 0x1E, 0x01, 0x1A, 0x00, 0x57, 0x69, 0x6E, 0x64, 0x6F, 0x77,
	0x73, 0x2E, 0x58, 0x62, 0x6F, 0x78, 0x2E, 0x49, 0x6E, 0x70, 0x75, 0x74,
	0x2E, 0x47, 0x61, 0x6D, 0x65, 0x70, 0x61, 0x64, 0x06, 0x56, 0xFF, 0x76,
	0x97, 0xFD, 0x9B, 0x81, 0x45, 0xAD, 0x45, 0xB6, 0x45, 0xBB, 0xA5, 0x26,
	0xD6, 0x2C, 0x40, 0x2E, 0x08, 0xDF, 0x07, 0xE1, 0x45, 0xA5, 0xAB, 0xA3,
	0x12, 0x7A, 0xF1, 0x97, 0xB5, 0xE7, 0x1F, 0xF3, 0xB8, 0x86, 0x73, 0xE9,
	0x40, 0xA9, 0xF8, 0x2F, 0x21, 0x26, 0x3A, 0xCF, 0xB7, 0xFE, 0xD2, 0xDD,
	0xEC, 0x87, 0xD3, 0x94, 0x42, 0xBD, 0x96, 0x1A, 0x71, 0x2E, 0x3D, 0xC7,
	0x7D, 0x6B, 0xE5, 0xF2, 0x87, 0xBB, 0xC3, 0xB1, 0x49, 0x82, 0x65, 0xFF,
	0xFF, 0xF3, 0x77, 0x99, 0xEE, 0x1E, 0x9B, 0xAD, 0x34, 0xAD, 0x36, 0xB5,
	0x4F, 0x8A, 0xC7, 0x17, 0x23, 0x4C, 0x9F, 0x54, 0x6F, 0x02, 0x17, 0x00,
	0x20, 0x2C, 0x00, 0x01, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x17, 0x00, 0x09,
	0x3C, 0x00, 0x01, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

// The 0x04 metadata of a genuine Elite Series 2 on firmware 5.23.6.0, byte
// for byte: the 468-byte block the firmware hands its Identify sender
// (update image offset 0xD4744, VA 0x1007D644; 5.22.16.0 differs only in
// the firmware minor). Two classes (Windows.Xbox.Input.Gamepad and
// Microsoft.Xbox.Input.ProgrammableGamepad), twelve interface GUIDs (the
// USB security opt-out {7A34CE77-...} among them), ten device -> host and
// nine host -> device system commands, six client messages: 0x20 input 47,
// 0x0C unmapped input 17, 0x09 rumble 60, 0x4D profile 64 (flags 0x1A),
// 0x1E 64 (flags 0x22), 0x0E LED 9. Offsets pass 255, so every length and
// offset that walks it is 16-bit.
#define GIP_ELITE_META_LEN 468u
static const uint8_t GIP_ELITE_META[GIP_ELITE_META_LEN] = {
	0x10, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0xD4, 0x01, 0x39, 0x01, 0x16, 0x00, 0x1B, 0x00, 0x1C, 0x00,
	0x27, 0x00, 0x31, 0x00, 0x78, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x01, 0x05, 0x00, 0x17, 0x00, 0x00, 0x0A, 0x01, 0x02, 0x03,
	0x04, 0x06, 0x07, 0x0C, 0x0D, 0x1C, 0x1E, 0x09, 0x01, 0x04, 0x05, 0x06,
	0x0A, 0x0C, 0x0D, 0x1C, 0x1E, 0x02, 0x1A, 0x00, 0x57, 0x69, 0x6E, 0x64,
	0x6F, 0x77, 0x73, 0x2E, 0x58, 0x62, 0x6F, 0x78, 0x2E, 0x49, 0x6E, 0x70,
	0x75, 0x74, 0x2E, 0x47, 0x61, 0x6D, 0x65, 0x70, 0x61, 0x64, 0x28, 0x00,
	0x4D, 0x69, 0x63, 0x72, 0x6F, 0x73, 0x6F, 0x66, 0x74, 0x2E, 0x58, 0x62,
	0x6F, 0x78, 0x2E, 0x49, 0x6E, 0x70, 0x75, 0x74, 0x2E, 0x50, 0x72, 0x6F,
	0x67, 0x72, 0x61, 0x6D, 0x6D, 0x61, 0x62, 0x6C, 0x65, 0x47, 0x61, 0x6D,
	0x65, 0x70, 0x61, 0x64, 0x0C, 0x56, 0xFF, 0x76, 0x97, 0xFD, 0x9B, 0x81,
	0x45, 0xAD, 0x45, 0xB6, 0x45, 0xBB, 0xA5, 0x26, 0xD6, 0x2C, 0x40, 0x2E,
	0x08, 0xDF, 0x07, 0xE1, 0x45, 0xA5, 0xAB, 0xA3, 0x12, 0x7A, 0xF1, 0x97,
	0xB5, 0xE7, 0x1F, 0xF3, 0xB8, 0x86, 0x73, 0xE9, 0x40, 0xA9, 0xF8, 0x2F,
	0x21, 0x26, 0x3A, 0xCF, 0xB7, 0xFE, 0xD2, 0xDD, 0xEC, 0x87, 0xD3, 0x94,
	0x42, 0xBD, 0x96, 0x1A, 0x71, 0x2E, 0x3D, 0xC7, 0x7D, 0x66, 0xDC, 0x58,
	0xF7, 0x2C, 0x02, 0xB8, 0x48, 0xA4, 0xF6, 0x45, 0x7B, 0xA8, 0x0E, 0x2A,
	0x5B, 0xF7, 0x9F, 0xD1, 0x37, 0xC6, 0xB5, 0xD1, 0x49, 0xA7, 0x5E, 0x03,
	0xB2, 0x4B, 0xEF, 0x8C, 0x89, 0x4D, 0x03, 0xC1, 0x31, 0xB7, 0xB5, 0x51,
	0x45, 0x98, 0x13, 0x87, 0x69, 0xD4, 0xA0, 0xE4, 0xF9, 0x6B, 0xE5, 0xF2,
	0x87, 0xBB, 0xC3, 0xB1, 0x49, 0x82, 0x65, 0xFF, 0xFF, 0xF3, 0x77, 0x99,
	0xEE, 0x1E, 0x9B, 0xAD, 0x34, 0xAD, 0x36, 0xB5, 0x4F, 0x8A, 0xC7, 0x17,
	0x23, 0x4C, 0x9F, 0x54, 0x6F, 0x94, 0xB6, 0xE0, 0x88, 0xD9, 0x6B, 0x16,
	0x44, 0xA5, 0x60, 0xE7, 0xFA, 0xFD, 0xFA, 0x52, 0x8F, 0x77, 0xCE, 0x34,
	0x7A, 0xE2, 0x7D, 0xC6, 0x45, 0x8C, 0xA4, 0x00, 0x42, 0xC0, 0x8B, 0xD9,
	0x4A, 0xC0, 0xC8, 0x96, 0xEA, 0x16, 0xB2, 0x8B, 0x44, 0xBE, 0x80, 0x7E,
	0x5D, 0xEB, 0x06, 0x98, 0xE2, 0x06, 0x17, 0x00, 0x20, 0x2F, 0x00, 0x01,
	0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x17, 0x00, 0x0C, 0x11, 0x00, 0x01, 0x00,
	0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x17, 0x00, 0x09, 0x3C, 0x00, 0x01, 0x00, 0x08,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x17, 0x00, 0x4D, 0x40, 0x00, 0x01, 0x00, 0x1A, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x17, 0x00, 0x1E, 0x40, 0x00, 0x01, 0x00, 0x22, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x17, 0x00, 0x0E, 0x09, 0x00, 0x01, 0x00, 0x08, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

// Room for the longest metadata plus the opt-out GUID
#define GIP_META_CAP 512u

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

// Silence every motor and make the next tick report the change, so the
// haptics layer is told to stop (a plain reset leaves nothing to report).
static inline void gipRumbleStopAll(GipRumbleState *st)
{
	gipRumbleReset(st);
	st->dirty = true;
}

// Parse a GIP 0x09 rumble payload (len >= 8) and update masked motors.
static inline void gipRumbleApply(GipRumbleState *st, const uint8_t *pl,
				  uint8_t plen, unsigned long nowMs)
{
	// pl[0] is the motor sub-command; 0x00 (Direct Motor) is the only one
	if (plen < 8 || pl[0] != 0x00u)
		return;
	// Duration 0 cancels all motors, whatever the bitmap says
	if (pl[6] == 0) {
		gipRumbleStopAll(st);
		return;
	}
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
		e.cur = vals[i];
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
			out[i] = 0;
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

	uint8_t desc[GIP_META_CAP];
	uint16_t descLen;
	// The USB serial's 14 digits (gipSerialDigits): 0x1E Get Serial
	// returns the same ones, as a genuine controller does. All zero ->
	// a hex form of the device ID.
	char serial[14];

	// Sequence pools (MS-GIPUSB 2.2.10.3): system messages share one; the
	// Guide button, Extended Commands and input reports count separately.
	uint8_t seqSys;
	uint8_t seqInput;
	uint8_t seqGuide;
	uint8_t seqExt;

	bool announced;
	bool identified;
	bool poweredOn;
	bool guideState;
	bool eliteUnmapped;
	bool firstInputSent;
	// The next input report goes out even if it equals the last one: set on
	// every Start, whose first report must carry the current state, and
	// when the input is released. Only the caller that sends the
	// controller's state clears it; a neutral report does not.
	bool inputResend;
	unsigned long lastAnnounceMs;
	unsigned long lastStatusMs;
	unsigned long startMs;
	// Series X|S: the first status after Start carries 00 in byte 1, every
	// later one 01 (genuine capture)
	bool statusSent;

	// Chunked device -> host TX (0x04 metadata, or a long 0x06 reply from
	// the relay hook): the message, its command and sequence
	const uint8_t *txBuf;
	uint16_t txLen;
	uint8_t txCmd;
	bool idTxActive;
	bool idTxReady;
	uint16_t idTxOffset;
	uint16_t idTxAcked;
	uint8_t idTxSeq;
	uint8_t idTxRetries;
	unsigned long idTxWaitMs;

	// Pending 0x01 ACK
	bool ackPending;
	uint8_t ackCmd;
	uint8_t ackFlags;
	uint8_t ackSeq;
	uint16_t ackLen;
	// bytes still missing of the chunked message the ACK is for
	uint16_t ackRemain;

	// Host -> device fragmented message being put back together. Every
	// command goes through it (0x06 certificates, a 0x4D page split by the
	// host): a handler sees a message once, whole, never a fragment.
	bool rxAsmActive;
	bool rxAsmDone;
	uint8_t rxAsmCmd;
	uint8_t rxAsmFlags;
	uint8_t rxAsmSeq;
	uint16_t rxAsmTotal;
	uint16_t rxAsmHave;
	uint8_t rxAsm[GIP_RX_ASM_MAX];
	// fragments dropped: wrong message, gap, past the total, too long
	uint16_t rxAsmDrops;

	// 0x06: one pending single-packet reply
	bool authOptOut;
	uint8_t authState;
	bool authReplyPending;
	uint8_t authSeq;
	uint8_t authReplyLen;
	uint8_t authReply[GIP_MAX_PACKET - 4u];
	// Passthrough hook (a future relay to a genuine controller's security
	// chip): gets every complete host 0x06 message; answers with
	// gipAuthReply / gipAuthSendLong. Null: the puck declines by itself.
	void (*authRelay)(struct GipProto *g, uint8_t seq, const uint8_t *msg,
			  uint16_t len);
	uint16_t authDeclines;

	// Pending 0x03 Status / 0x1E Extended reply / 0x4D Vendor reply /
	// 0x07 Guide / initial neutral 0x20 report
	bool statusPending;
	bool extPending;
	uint8_t extSub;
	uint8_t extStatus;
	uint8_t extSeq;
	// 0x4D reply, built when the request arrives: whole packet
	bool vendorPending;
	uint8_t vendorLen;
	uint8_t vendorBuf[GIP_MAX_PACKET];
	bool guidePending;

	// Elite 2 profile store as last committed (the mode owns it and runs
	// the active profile from it; null on Series X|S)
	Elite2Store *e2;
	// Pages and name written since the last commit. Reads see them; the
	// running profile and flash do not until a 0x4D sub 0x03 commits, and
	// a restart drops them, so an aborted save changes nothing.
	Elite2Store e2Stage;
	bool e2StageValid;
	// pages written since the last 0x4D sub 0x03: the next one commits
	bool e2Dirty;
	// a commit asked for: the mode persists e2 and clears this
	bool e2PersistReq;
	// a page write was answered: a genuine Elite 2 follows each reply
	// with a 0x0C report (the mode sends it when 0x0C is enabled)
	bool e2UnmappedKick;
	// 0x0E live LED preview (the app's colour picker), kept apart from
	// the colour the profile stores (map bytes 44..48): a commit or a
	// restart ends it, so a cancelled edit falls back to the stored one.
	// The RGB comes already scaled by the brightness slider; byte 1 is
	// 0xFF for the default colour, as in the stored page.
	bool e2LedPreview;
	uint8_t e2LedMode;
	uint8_t e2LedFlag;
	uint8_t e2LedRgb[3];

	// 0x0D reply: host time echoed, receive time
	bool syncPending;
	uint8_t syncEcho[4];
	uint32_t syncRxUs;
	// the device's microsecond clock, set by the caller before each
	// gipProtoOnRx / gipProtoNextCtrlTx / input build
	uint32_t nowUs;
	// Elite 0x20: when the reported state last changed
	uint32_t inputChangeUs;
	bool neutralInputPending;
	// Elite 2: a neutral 0x0C too, once the host has enabled it
	bool neutralUnmappedPending;

	// Off (0x04) / Reset (0x07): a powering-off status goes out first; Reset
	// then returns to the Hello stage once GIP_RESET_DELAY_MS has passed.
	bool offStatusPending;
	bool resetPending;
	unsigned long resetAtMs;

	// Last 0x0A Guide-LED command (pattern, intensity). Recorded only: the
	// puck's own LED reports link state and is not given to the host.
	uint8_t ledPattern;
	uint8_t ledIntensity;

	// Diagnostics: packets the decoder rejected, Extended Commands answered
	// NOT_SUPPORTED, and metadata fragments resent after an ACK timeout.
	uint16_t rxBad;
	uint16_t rxUnhandled;
	uint16_t extUnsupported;
	uint16_t idTxResends;

	GipRumbleState rumble;
};

// True if the metadata's interface list already names this GUID
static inline bool gipMetaHasGuid(const uint8_t *d, uint16_t len,
				  const uint8_t guid[16])
{
	if (len < 16u + 22u)
		return false;
	const uint8_t *dm = d + 16;
	const uint16_t offIfaces = gipGetLe16(dm + 12);
	if (16u + (uint32_t)offIfaces >= len)
		return false;
	const uint16_t n = dm[offIfaces];
	if (16u + offIfaces + 1u + (uint32_t)n * 16u > len)
		return false;
	for (uint16_t i = 0; i < n; i++)
		if (!memcmp(dm + offIfaces + 1u + i * 16u, guid, 16))
			return true;
	return false;
}

// Put the security opt-out GUID at the end of the metadata's interface
// list (after the last GUID, before the message descriptors). False if it
// does not fit or the list is not directly followed by the messages.
static inline bool gipMetaAddOptOut(uint8_t *d, uint16_t *len, uint16_t cap)
{
	uint8_t *dm = d + 16;
	const uint16_t offMsgs = gipGetLe16(dm + 0);
	const uint16_t offIfaces = gipGetLe16(dm + 12);
	const uint16_t n = dm[offIfaces];
	const uint32_t at = 16u + offIfaces + 1u + n * 16u;
	if ((uint32_t)*len + 16u > cap || n >= 0xFFu || at != 16u + offMsgs)
		return false;
	memmove(d + at + 16, d + at, *len - at);
	memcpy(d + at, GIP_AUTH_OPT_OUT_GUID, 16);
	dm[offIfaces] = (uint8_t)(n + 1u);
	gipPutLe16(dm + 0, (uint16_t)(offMsgs + 16u));
	*len = (uint16_t)(*len + 16u);
	gipPutLe16(d + 14, *len);
	return true;
}

// Windows treats a 045E device whose Hello device ID lacks the bits
// 0x80ED7E (ID read little-endian: byte 0 & 0x7E, byte 1 & 0xED, byte 2 &
// 0x80) as one with a corrupt EEPROM: xboxgip!gipCheckFirmwareUpdateNeeded
// sets the firmware-corrupt flag behind IsFirmwareCorrupted and
// Windows.Gaming.Input!FwUpdateGetCorruptedReason returns EEPROMCorrupt, so
// the Accessories app shows "update required" whatever the firmware version.
// Genuine IDs start 7E ED 8x; keep that prefix and the unit's other bits.
#define GIP_MS_ID_MASK 0x80ED7Eu

static inline void gipApplyMsIdPattern(uint8_t addr[6])
{
	addr[0] = 0x7Eu;
	addr[1] = 0xEDu;
	addr[2] = (uint8_t)(addr[2] | 0x80u);
}

static inline bool gipIdLooksGenuine(const uint8_t addr[6])
{
	const uint32_t lo = (uint32_t)addr[0] | ((uint32_t)addr[1] << 8) |
			    ((uint32_t)addr[2] << 16);
	return (lo & GIP_MS_ID_MASK) == GIP_MS_ID_MASK;
}

// The Hello device ID, derived from the unit serial, with the genuine prefix above in every GIP mode. Without it
// the Accessories app reports "update required" for the Series X as well as the Elite 2 (the hashed, locally
// administered ID was tried again for the Series X in 060ee69 and brought the warning back). Steam may then list
// the Series X modes as an Xbox One controller; that is the accepted cost.
static inline void gipDeriveId(const char *unit, uint8_t addr[6])
{
	uint32_t h1 = 0x811C9DC5u, h2 = 0x045E0B12u;
	for (const char *p = unit; *p; p++) {
		h1 = (h1 ^ (uint8_t)*p) * 16777619u;
		h2 = (h2 * 33u) ^ (uint8_t)*p;
	}
	addr[2] = (uint8_t)(h1 ^ (h1 >> 16));
	addr[3] = (uint8_t)(h1 >> 24);
	addr[4] = (uint8_t)(h2 & 0xFFu);
	addr[5] = (uint8_t)((h2 >> 8) & 0xFFu);
	gipApplyMsIdPattern(addr);
}

static inline void gipProtoInit(GipProto *g, const uint8_t addr[6],
				uint16_t vid, uint16_t pid, bool isElite2)
{
	memset(g, 0, sizeof(*g));
	memcpy(g->addr, addr, 6);
	g->vid = vid;
	g->pid = pid;
	g->isElite2 = isElite2;
	if (isElite2) {
		memcpy(g->desc, GIP_ELITE_META, GIP_ELITE_META_LEN);
		g->descLen = GIP_ELITE_META_LEN;
	} else {
		memcpy(g->desc, GIP_SERIES_META, sizeof(GIP_SERIES_META));
		g->descLen = (uint16_t)sizeof(GIP_SERIES_META);
	}
}

// Opt out of the USB security exchange. The Elite 2 metadata carries the
// opt-out GUID already (authOptOut is then true without a change); the
// Series X|S metadata gets it appended. Off by default.
static inline void gipProtoSetAuthOptOut(GipProto *g, bool on)
{
	if (!on || g->authOptOut)
		return;
	if (gipMetaHasGuid(g->desc, g->descLen, GIP_AUTH_OPT_OUT_GUID))
		g->authOptOut = true;
	else
		g->authOptOut =
			gipMetaAddOptOut(g->desc, &g->descLen, sizeof(g->desc));
}

// Back to the Arrival state (Hello every 500 ms) with every session flag
// cleared. Identity, metadata and diagnostics counters survive.
static inline void gipProtoRestart(GipProto *g)
{
	g->announced = false;
	g->identified = false;
	g->poweredOn = false;
	// a Guide button still held is a new press to the restarted host
	g->guideState = false;
	g->eliteUnmapped = false;
	g->firstInputSent = false;
	g->inputResend = false;
	g->lastAnnounceMs = 0;
	g->lastStatusMs = 0;
	g->startMs = 0;
	g->statusSent = false;
	g->idTxActive = false;
	g->idTxReady = false;
	g->ackPending = false;
	g->authState = GIP_AUTH_IDLE;
	g->rxAsmActive = false;
	g->rxAsmDone = false;
	g->rxAsmTotal = 0;
	g->rxAsmHave = 0;
	g->authReplyPending = false;
	g->statusPending = false;
	g->extPending = false;
	g->vendorPending = false;
	g->syncPending = false;
	g->guidePending = false;
	g->neutralInputPending = false;
	g->neutralUnmappedPending = false;
	g->offStatusPending = false;
	g->resetPending = false;
	g->e2StageValid = false;
	g->e2Dirty = false;
	g->e2UnmappedKick = false;
	g->e2LedPreview = false;
	gipRumbleStopAll(&g->rumble);
}

static inline uint8_t gipBuildAnnounce(GipProto *g, uint8_t out[GIP_MAX_PACKET])
{
	memset(out, 0, 32);
	out[0] = GIP_CMD_ANNOUNCE;
	out[1] = GIP_FLAG_SYSTEM;
	out[2] = gipNextSeq(g->seqSys);
	out[3] = 28u;
	uint8_t *p = out + 4;
	// Device ID: 6 bytes + 00 00, the layout genuine Microsoft controllers
	// use (a MAC-style ID; see MS-GIPUSB Table 1), with the 7E ED 8x prefix
	// in every GIP mode (gipDeriveId). The spec's random 0000FFFB form is for
	// third-party IDs; a stable ID keeps Windows from creating a new device
	// instance on every boot.
	memcpy(p + 0, g->addr, 6);
	p[6] = 0;
	p[7] = 0;
	gipPutLe16(p + 8, g->vid);
	gipPutLe16(p + 10, g->pid);
	// Firmware: the genuine Series X|S sends 5.9.2709.0 (capture); the
	// Elite 2 the latest public release, 5.23.6.0: the Accessories app
	// marks an older one "update required". Its 0x20 / 0x4D formats are
	// the 5.17 ones (SDL: the 5.17+ layout holds through 5.21; nothing
	// public shows a later change).
	gipPutLe16(p + 12, 5u);
	gipPutLe16(p + 14, g->isElite2 ? GIP_ELITE_FW_MINOR : 9u);
	gipPutLe16(p + 16, g->isElite2 ? GIP_ELITE_FW_BUILD : 2709u);
	gipPutLe16(p + 18, 0u);
	// Hardware, RF, security and GIP protocol versions, each one byte major
	// then one byte minor. RF/security/GIP MUST be 1.0; the genuine Series
	// X|S reports hardware 8.4. The Elite 2's is not captured (1.0).
	if (g->isElite2) {
		gipPutLe16(p + 20, 1u);
	} else {
		p[20] = 0x08u;
		p[21] = 0x04u;
	}
	gipPutLe16(p + 22, 1u);
	gipPutLe16(p + 24, 1u);
	gipPutLe16(p + 26, 1u);
	return 32u;
}

static inline uint8_t gipBuildStatus(GipProto *g, uint8_t out[GIP_MAX_PACKET],
				     bool poweringOff)
{
	out[0] = GIP_CMD_STATUS;
	out[1] = GIP_FLAG_SYSTEM;
	out[2] = gipNextSeq(g->seqSys);
	out[3] = 4u;
	// Wired, no battery: Full Power / not charging / battery absent /
	// critically low = 0x80. Powering off clears the power level; zero is
	// the one valid status for a battery-less USB device shutting down.
	// Genuine on USB: Elite 2 (built-in rechargeable) 8B 01 00 00; Series
	// X|S 83 00 00 00 once, then 83 01 00 00.
	if (poweringOff) {
		out[4] = 0x00u;
		out[5] = 0x00u;
	} else if (g->isElite2) {
		out[4] = 0x8Bu;
		out[5] = 0x01u;
	} else {
		out[4] = 0x83u;
		out[5] = g->statusSent ? 0x01u : 0x00u;
		g->statusSent = true;
	}
	out[6] = 0x00u;
	out[7] = 0x00u;
	return 8u;
}

// GIP 0x1E Extended Command response. Every response carries the
// sub-command and a status byte; the payload follows only on OK. A genuine
// Series X|S answers with the request's sequence number and asks for an ACK
// (1e 30 <host seq> ...).
static inline uint8_t gipBuildExtReply(GipProto *g, uint8_t out[GIP_MAX_PACKET])
{
	static const char kHex[17] = "0123456789ABCDEF";
	out[0] = GIP_CMD_SERIAL;
	out[1] = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK);
	out[2] = g->extSeq ? g->extSeq : gipNextSeq(g->seqExt);
	out[4] = g->extSub;
	out[5] = g->extStatus;
	uint8_t plen = 2u;
	if (g->extStatus == GIP_EXT_OK && g->extSub == GIP_EXT_GET_CAPS) {
		// 32-byte bitmap, bit n = sub-command n
		memset(out + 6, 0, 32);
		if (g->isElite2) {
			out[6] = (uint8_t)((1u << GIP_EXT_GET_CAPS) |
					   (1u << GIP_EXT_GET_TELEMETRY) |
					   (1u << GIP_EXT_GET_SERIAL));
		} else {
			out[6] = GIP_SERIES_EXT_CAPS0;
			out[7] = GIP_SERIES_EXT_CAPS1;
		}
		plen = 34u;
	} else if (g->extStatus == GIP_EXT_OK &&
		   g->extSub == GIP_EXT_GET_SERIAL) {
		// 12..32 bytes: the 14 digits of the USB serial
		if (g->serial[0]) {
			memcpy(out + 6, g->serial, 14);
		} else {
			for (uint8_t i = 0; i < 6; i++) {
				out[6 + i * 2] = (uint8_t)kHex[g->addr[i] >> 4];
				out[7 + i * 2] =
					(uint8_t)kHex[g->addr[i] & 0x0Fu];
			}
			out[18] = '0';
			out[19] = '0';
		}
		plen = 16u;
	}
	// GIP_EXT_GET_TELEMETRY answers OK with zero records (payload 2 bytes)
	out[3] = plen;
	g->extPending = false;
	return (uint8_t)(4u + plen);
}

static inline uint8_t gipBuildVendorReply(GipProto *g,
					  uint8_t out[GIP_MAX_PACKET])
{
	memcpy(out, g->vendorBuf, g->vendorLen);
	g->vendorPending = false;
	return g->vendorLen;
}

// Stage a 0x4D reply: 4D flags seq len, then sub, status and data. A reply
// that fills a whole 64-byte packet asks for an ACK, as the genuine Elite 2
// does for its mapping-page reads (the curves pages, 51 bytes, do not).
static inline void gipStageVendorReply(GipProto *g, uint8_t seq, uint8_t sub,
				       uint8_t status, const uint8_t *data,
				       uint8_t n)
{
	if (n > GIP_MAX_PACKET - 6u)
		n = GIP_MAX_PACKET - 6u;
	uint8_t *o = g->vendorBuf;
	const uint8_t total = (uint8_t)(6u + n);
	o[0] = GIP_CMD_VENDOR;
	o[1] = total == GIP_MAX_PACKET ? (uint8_t)GIP_FLAG_NEEDS_ACK : 0x00u;
	o[2] = seq ? seq : gipNextSeq(g->seqSys);
	o[3] = (uint8_t)(2u + n);
	o[4] = sub;
	o[5] = status;
	if (n)
		memcpy(o + 6, data, n);
	g->vendorLen = total;
	g->vendorPending = true;
}

// The profile data reads and writes see: staged edits over the committed
// store
static inline Elite2Store *gipE2View(GipProto *g)
{
	return g->e2StageValid ? &g->e2Stage : g->e2;
}

static inline Elite2Store *gipE2Stage(GipProto *g)
{
	if (!g->e2StageValid) {
		g->e2Stage = *g->e2;
		g->e2StageValid = true;
	}
	return &g->e2Stage;
}

// Primary (unshifted) page pair of the running profile, 0 for none
static inline uint8_t gipE2ActivePage(const GipProto *g)
{
	const uint8_t a = g->e2 ? g->e2->active : 0u;
	return a ? (uint8_t)(E2_PAGE_FIRST + 2u * (a - 1u)) : 0u;
}

// Elite 2 0x4D sub-commands from the Accessories app (elite2_profile.h).
// Replies as captured: 07 -> 07 <arg>, 03 -> 03 00, 02 page size -> 02 00
// page size <data>, 01 page size <data> -> 01 00 page, 04 <name> -> 04 00,
// 05 -> 05 00 <name>. With a profile running (captured with profile 3), 03
// answers 03 80 <its first page> and a write to that profile's unshifted
// pages 01 80 <page>; its shift pages and other profiles still get 00.
// Status 01 marks a page, length or format the controller does not take
// (inferred: no capture shows a refusal). Nothing is changed by a refused
// request.
static inline void gipEliteVendor(GipProto *g, uint8_t seq, const uint8_t *pl,
				  uint16_t plen)
{
	uint8_t tmp[E2_MAP_LEN + 2u];
	const uint8_t sub = pl[0];
	const uint8_t live = gipE2ActivePage(g);
	switch (sub) {
	case 0x07:
		g->eliteUnmapped = true;
		tmp[0] = plen >= 2 ? pl[1] : 0x00u;
		gipStageVendorReply(g, seq, sub, tmp[0], nullptr, 0);
		break;
	case 0x03:
		// unlock before the writes and commit after them are the same
		// command: whichever follows a write commits
		if (g->e2Dirty && g->e2 && g->e2StageValid) {
			*g->e2 = g->e2Stage;
			g->e2StageValid = false;
			g->e2Dirty = false;
			g->e2PersistReq = true;
			g->e2LedPreview = false;
		}
		if (live)
			gipStageVendorReply(g, seq, sub, 0x80u, &live, 1);
		else
			gipStageVendorReply(g, seq, sub, 0x00u, nullptr, 0);
		break;
	case 0x02: {
		const uint8_t page = plen >= 2 ? pl[1] : 0;
		const uint8_t size = plen >= 3 ? pl[2] : 0;
		tmp[0] = page;
		tmp[1] = size;
		if (g->e2 && e2ReadPage(gipE2View(g), page, size, tmp + 2))
			gipStageVendorReply(g, seq, sub, 0x00u, tmp,
					    (uint8_t)(2u + size));
		else
			gipStageVendorReply(g, seq, sub, 0x01u, tmp, 2);
		break;
	}
	case 0x01: {
		const uint8_t page = plen >= 2 ? pl[1] : 0;
		const uint8_t size = plen >= 3 ? pl[2] : 0;
		const uint16_t avail = plen > 3 ? (uint16_t)(plen - 3u) : 0;
		bool ok = g->e2 && e2PageWritable(page, size, pl + 3, avail);
		if (ok)
			ok = e2WritePage(gipE2Stage(g), page, size, pl + 3,
					 avail);
		if (ok) {
			g->e2Dirty = true;
			g->e2UnmappedKick = true;
		}
		const uint8_t st = !ok				    ? 0x01u :
				   (live && (page & 0xFEu) == live) ? 0x80u :
								      0x00u;
		gipStageVendorReply(g, seq, sub, st, &page, 1);
		break;
	}
	case 0x04: {
		const bool ok = g->e2 && plen >= 1u + E2_NAME_LEN;
		if (ok) {
			memcpy(gipE2Stage(g)->name, pl + 1, E2_NAME_LEN);
			g->e2Dirty = true;
		}
		gipStageVendorReply(g, seq, sub, ok ? 0x00u : 0x01u, nullptr,
				    0);
		break;
	}
	case 0x05:
		if (g->e2)
			gipStageVendorReply(g, seq, sub, 0x00u,
					    gipE2View(g)->name, E2_NAME_LEN);
		else
			gipStageVendorReply(g, seq, sub, 0x01u, nullptr, 0);
		break;
	default:
		// unknown sub-commands get only the ACK they ask for
		break;
	}
}

// 0x0E 00 <default flag> R G B (captured: 0e 00 07 05 00 00 ff 6d 20)
static inline void gipEliteLedPreview(GipProto *g, const uint8_t *pl)
{
	g->e2LedPreview = true;
	g->e2LedMode = pl[0];
	g->e2LedFlag = pl[1];
	memcpy(g->e2LedRgb, pl + 2, 3);
}

static inline uint8_t gipBuildTimeSync(GipProto *g, uint8_t out[GIP_MAX_PACKET])
{
	out[0] = GIP_CMD_TIME_SYNC;
	out[1] = GIP_FLAG_SYSTEM;
	out[2] = gipNextSeq(g->seqSys);
	out[3] = 13u;
	out[4] = 0x00u;
	memcpy(out + 5, g->syncEcho, 4);
	const uint32_t rx = g->syncRxUs, tx = g->nowUs;
	for (uint8_t i = 0; i < 4; i++) {
		out[9 + i] = (uint8_t)(rx >> (8u * i));
		out[13 + i] = (uint8_t)(tx >> (8u * i));
	}
	g->syncPending = false;
	return 17u;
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
	gipPutLe16(out + 11, g->ackRemain);
	return 13u;
}

static inline uint8_t gipBuildIdentifyChunk(GipProto *g,
					    uint8_t out[GIP_MAX_PACKET],
					    unsigned long nowMs)
{
	if (!g->idTxActive)
		return 0;
	out[0] = GIP_CMD_IDENTIFY;
	const bool first = (g->idTxOffset == 0);
	const uint16_t total = g->txLen;
	out[0] = g->txCmd;
	const uint16_t rem = (g->idTxOffset < total) ?
				     (uint16_t)(total - g->idTxOffset) :
				     0u;
	if (rem == 0) {
		// Metadata Complete: zero payload, TLO = total length, padded to
		// an even 6-byte header (MS-GIPUSB Table 38).
		out[1] = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_CHUNK);
		out[2] = g->idTxSeq;
		if (total < 0x80u) {
			out[3] = 0x80u;
			out[4] = 0x00u;
			out[5] = (uint8_t)total;
		} else {
			out[3] = 0x00u;
			out[4] = (uint8_t)((total & 0x7Fu) | 0x80u);
			out[5] = (uint8_t)(total >> 7);
		}
		g->idTxActive = false;
		g->idTxReady = false;
		if (g->txCmd == GIP_CMD_IDENTIFY)
			g->identified = true;
		return 6u;
	}
	const uint8_t chunk = rem < GIP_CHUNK_PAYLOAD ? (uint8_t)rem :
							GIP_CHUNK_PAYLOAD;
	// A genuine Series X|S asks for an ACK on the first and the last
	// fragment only (f0, a0 ..., b0); the middle ones follow back to back.
	const bool waitAck = first || chunk == rem;
	uint8_t flags = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_CHUNK);
	if (waitAck)
		flags |= GIP_FLAG_NEEDS_ACK;
	if (first)
		flags |= GIP_FLAG_CHUNK_START;
	out[1] = flags;
	out[2] = g->idTxSeq;
	const uint16_t vlqVal = first ? total : g->idTxOffset;
	// GIP chunk headers must be even-aligned (6 bytes): zero-extend length
	// when TLO/offset fits in one byte so payload always starts at out[6].
	if (vlqVal < 0x80u) {
		out[3] = (uint8_t)(chunk | 0x80u);
		out[4] = 0x00u;
		out[5] = (uint8_t)vlqVal;
	} else {
		out[3] = chunk;
		out[4] = (uint8_t)((vlqVal & 0x7Fu) | 0x80u);
		out[5] = (uint8_t)(vlqVal >> 7);
	}
	memcpy(out + 6, g->txBuf + g->idTxOffset, chunk);
	g->idTxOffset = (uint16_t)(g->idTxOffset + chunk);
	if (waitAck) {
		g->idTxReady = false;
		g->idTxWaitMs = nowMs ? nowMs : 1u;
	}
	return (uint8_t)(6u + chunk);
}

static inline uint8_t gipBuildGuide(GipProto *g, uint8_t out[GIP_MAX_PACKET])
{
	out[0] = GIP_CMD_GUIDE;
	out[1] = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK);
	out[2] = gipNextSeq(g->seqGuide);
	out[3] = 2u;
	out[4] = g->guideState ? 0x01u : 0x00u;
	// VK_LWIN: the Xbox button is reported as a virtual key
	out[5] = 0x5Bu;
	g->guidePending = false;
	return 6u;
}

static inline void gipPutLe32(uint8_t *p, uint32_t v)
{
	for (uint8_t i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> (8u * i));
}

// Payload offset of the two 0x20 clock stamps: when the state last changed,
// then now. Inferred from captures: the gap is a few hundred us right after
// a change and grows while the state holds.
static inline uint8_t gipInputStampAt(const GipProto *g)
{
	return g->isElite2 ? GIP_ELITE_STAMP_AT : GIP_SERIES_STAMP_AT;
}

static inline void gipStampInput(const GipProto *g, uint8_t out[GIP_MAX_PACKET])
{
	gipPutLe32(out + 4 + gipInputStampAt(g), g->inputChangeUs);
	gipPutLe32(out + 8 + gipInputStampAt(g), g->nowUs);
}

static inline uint8_t gipEliteProfile(const GipProto *g)
{
	return g->e2 ? g->e2->active : 0u;
}

// Build a GIP 0x20 gamepad input report.
// Series X (0B12, fw 5.9): 48 bytes (44B payload), Share at payload[18],
// clock stamps at payload[36..43].
// Elite 2 (0B00, fw 5.17): 51 bytes (47B payload), paddles at payload[14]
// (P1=0x01, P2=0x02, P3=0x04, P4=0x08), profile at payload[20], clock
// stamps at payload[39..46].
static inline uint8_t
gipBuildInputReport(GipProto *g, uint8_t out[GIP_MAX_PACKET], uint8_t btn0,
		    uint8_t btn1, uint16_t lt10, uint16_t rt10, int16_t lx,
		    int16_t ly, int16_t rx, int16_t ry, bool share,
		    uint8_t paddles)
{
	const uint8_t plen = g->isElite2 ? GIP_ELITE_INPUT_LEN :
					   GIP_SERIES_INPUT_LEN;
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
	if (!g->isElite2) {
		out[4 + GIP_SERIES_SHARE_AT] = share ? 0x01u : 0x00u;
	} else {
		out[4 + GIP_ELITE_PADDLES_AT] = (uint8_t)(paddles & 0x0Fu);
		out[4 + GIP_ELITE_PROFILE_AT] = gipEliteProfile(g);
	}
	gipStampInput(g, out);
	g->firstInputSent = true;
	return total;
}

// Build an Elite Series 2 0x0C unmapped state report (21 bytes = 4B hdr + 17B
// payload) used by SDL3 / xbelite2 once host enables 0x4D sub 0x07.
static inline uint8_t
gipBuildUnmappedReport(GipProto *g, uint8_t out[GIP_MAX_PACKET], uint8_t btn0,
		       uint8_t btn1, uint16_t lt10, uint16_t rt10, int16_t lx,
		       int16_t ly, int16_t rx, int16_t ry, uint8_t paddles)
{
	memset(out, 0, 21u);
	out[0] = GIP_CMD_UNMAPPED;
	out[1] = 0x00;
	out[2] = gipNextSeq(g->seqInput);
	out[3] = 17u;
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
	out[18] = (uint8_t)(paddles & 0x0Fu);
	out[19] = gipEliteProfile(g);
	// trigger mode: a genuine 5.17 Elite 2 always sends 0x0A here
	out[20] = 0x0Au;
	return 21u;
}

static inline void gipProtoStart(GipProto *g, unsigned long nowMs)
{
	g->resetPending = false;
	g->offStatusPending = false;
	g->inputResend = true;
	if (!g->poweredOn) {
		g->poweredOn = true;
		g->statusPending = true;
		g->startMs = nowMs ? nowMs : 1u;
		// paddles still held are reported again in 0x0C as well
		g->e2UnmappedKick = true;
		if (!g->firstInputSent)
			g->neutralInputPending = true;
	}
}

// The controller behind the pad is gone: let go of everything it held
static inline void gipProtoReleaseInput(GipProto *g)
{
	g->neutralInputPending = true;
	g->inputResend = true;
	g->guidePending |= g->guideState;
	g->guideState = false;
	if (g->isElite2 && g->eliteUnmapped) {
		g->neutralUnmappedPending = true;
		g->e2UnmappedKick = true;
	}
}

// Whether the controller's own state may be reported now. A neutral report
// still to go out would undo it.
static inline bool gipProtoInputOpen(const GipProto *g)
{
	return g->poweredOn && !g->neutralInputPending &&
	       !g->neutralUnmappedPending;
}

static inline void gipProtoSetState(GipProto *g, const uint8_t *pl,
				    uint16_t plen, unsigned long nowMs)
{
	if (plen >= 2 && pl[0] == 0x0Fu) {
		// 0x0F xx is an Elite/One S transport switch, not a state:
		// 0F 06 (BT -> USB) keeps us running, 0F 00 (USB -> BT) is the
		// host letting go and is ignored. Any other state keeps its
		// meaning whatever follows the first byte.
		if (pl[1] != 0x00u)
			gipProtoStart(g, nowMs);
		return;
	}
	switch (pl[0]) {
	case GIP_POWER_ON:
		gipProtoStart(g, nowMs);
		break;
	case GIP_POWER_SLEEP:
		g->poweredOn = false;
		gipRumbleStopAll(&g->rumble);
		break;
	case GIP_POWER_OFF:
	case GIP_POWER_RESET:
		// Off then Reset (or the reverse) keeps the first teardown
		if (g->offStatusPending || g->resetPending)
			break;
		g->poweredOn = false;
		gipRumbleStopAll(&g->rumble);
		g->offStatusPending = true;
		if (pl[0] == GIP_POWER_RESET) {
			g->resetPending = true;
			g->resetAtMs = nowMs + GIP_RESET_DELAY_MS;
		}
		break;
	case GIP_POWER_QUIESCE:
		gipRumbleStopAll(&g->rumble);
		break;
	default:
		// 0x03 Full Power (wireless idle timer) and reserved values
		break;
	}
}

// One single-packet 0x06 reply: 06 30 <host seq> len payload, ACK asked,
// as the genuine controller sends them.
static inline void gipAuthReply(GipProto *g, uint8_t seq, const uint8_t *pl,
				uint8_t n)
{
	if (n > sizeof(g->authReply))
		n = sizeof(g->authReply);
	memcpy(g->authReply, pl, n);
	g->authReplyLen = n;
	g->authSeq = seq;
	g->authReplyPending = true;
}

// A 0x06 reply longer than one packet (a relayed certificate), chunked
// like the metadata: f0, a0 ..., b0, then a0 complete. buf must stay valid
// until it has gone out.
static inline bool gipAuthSendLong(GipProto *g, uint8_t seq, const uint8_t *buf,
				   uint16_t len)
{
	if (g->idTxActive)
		return false;
	g->txBuf = buf;
	g->txLen = len;
	g->txCmd = GIP_CMD_AUTH;
	g->idTxSeq = seq;
	g->idTxActive = true;
	g->idTxReady = true;
	g->idTxOffset = 0;
	g->idTxAcked = 0;
	g->idTxRetries = 0;
	return true;
}

static inline uint8_t gipBuildAuthReply(GipProto *g,
					uint8_t out[GIP_MAX_PACKET])
{
	out[0] = GIP_CMD_AUTH;
	out[1] = (uint8_t)(GIP_FLAG_SYSTEM | GIP_FLAG_NEEDS_ACK);
	out[2] = g->authSeq;
	out[3] = g->authReplyLen;
	memcpy(out + 4, g->authReply, g->authReplyLen);
	g->authReplyPending = false;
	return (uint8_t)(4u + g->authReplyLen);
}

// A complete host 0x06 message
static inline void gipAuthOnMessage(GipProto *g, uint8_t seq, const uint8_t *m,
				    uint16_t n, unsigned long nowMs)
{
	if (n < 2)
		return;
	// Consoles run the handshake before input flows, and xpad's init
	// sends the complete (06 20 00 02 01 00) unprompted: any 0x06 is
	// taken as Start (the host's own Start may follow or not)
	gipProtoStart(g, nowMs);
	if (m[0] == GIP_AUTH_CTX_CONTROL) {
		if (m[1] == GIP_AUTH_CTRL_COMPLETE)
			g->authState = GIP_AUTH_DONE;
		else if (m[1] == GIP_AUTH_CTRL_RESET)
			g->authState = GIP_AUTH_IDLE;
		return;
	}
	if (m[0] != GIP_AUTH_CTX_HANDSHAKE || n < 6)
		return;
	if (g->authRelay) {
		g->authState = GIP_AUTH_RELAYED;
		g->authRelay(g, seq, m, n);
		return;
	}
	const uint8_t opt = m[1], cmd = m[3];
	uint8_t r[6] = { GIP_AUTH_CTX_HANDSHAKE, 0, 0x00, 0x00, 0x00, 0x00 };
	if ((opt & GIP_AUTH_OPT_ACK) && (cmd == 0x01u || cmd == 0x21u) &&
	    g->authState != GIP_AUTH_DECLINED) {
		// genuine: 00 c1 00 01 00 00 (acknowledged, command 01 = ok)
		r[1] = (uint8_t)(GIP_AUTH_OPT_FROM_CLIENT | GIP_AUTH_OPT_ACK);
		r[3] = 0x01u;
		g->authState = GIP_AUTH_HELLO;
	} else {
		// a request (client hello / certificate / key / finished) or
		// host data past Hello: the answer needs the security chip
		r[1] = (uint8_t)(GIP_AUTH_OPT_FROM_CLIENT |
				 ((opt & GIP_AUTH_OPT_REQUEST) ?
					  GIP_AUTH_OPT_REQUEST :
					  GIP_AUTH_OPT_ACK));
		r[2] = GIP_AUTH_ERR_DECLINED;
		r[3] = cmd;
		if (g->authState != GIP_AUTH_DECLINED)
			g->authDeclines++;
		g->authState = GIP_AUTH_DECLINED;
	}
	gipAuthReply(g, seq, r, sizeof r);
}

// Put one host fragment in place. Returns the whole message once its last
// byte has arrived (exactly once per message), else null. The first
// fragment's offset field is the total length (MS-GIPUSB 2.2.10.4).
// Fragments of another message, beyond the bytes held so far (a gap the
// host resends from the ACKed count) or past the total are dropped; a
// repeat of bytes already held is harmless.
static inline const uint8_t *gipRxAssemble(GipProto *g, uint8_t cmd,
					   uint8_t flags, uint8_t seq,
					   uint16_t off, const uint8_t *pl,
					   uint16_t plen)
{
	const uint8_t sys = (uint8_t)(flags & GIP_FLAG_SYSTEM);
	const bool same = g->rxAsmActive && g->rxAsmCmd == cmd &&
			  g->rxAsmSeq == seq &&
			  (g->rxAsmFlags & GIP_FLAG_SYSTEM) == sys;
	if (flags & GIP_FLAG_CHUNK_START) {
		// a resent first fragment of a message already handed over
		// must not run it twice
		if (same && g->rxAsmDone)
			return nullptr;
		if (!off || off > GIP_RX_ASM_MAX) {
			g->rxAsmActive = false;
			g->rxAsmDrops++;
			return nullptr;
		}
		g->rxAsmActive = true;
		g->rxAsmDone = false;
		g->rxAsmCmd = cmd;
		g->rxAsmFlags = flags;
		g->rxAsmSeq = seq;
		g->rxAsmTotal = off;
		g->rxAsmHave = 0;
		off = 0;
	} else if (!same || g->rxAsmDone) {
		if (!same)
			g->rxAsmDrops++;
		return nullptr;
	}
	const uint32_t end = (uint32_t)off + plen;
	if (off > g->rxAsmHave || end > g->rxAsmTotal) {
		g->rxAsmDrops++;
		return nullptr;
	}
	memcpy(g->rxAsm + off, pl, plen);
	if (end > g->rxAsmHave)
		g->rxAsmHave = (uint16_t)end;
	if (g->rxAsmHave != g->rxAsmTotal)
		return nullptr;
	g->rxAsmDone = true;
	return g->rxAsm;
}

// A complete host message (one packet, or reassembled fragments)
static inline void gipProtoDispatch(GipProto *g, uint8_t cmd, uint8_t flags,
				    uint8_t seq, const uint8_t *pl,
				    uint16_t plen, unsigned long nowMs)
{
	const bool sys = (flags & GIP_FLAG_SYSTEM) != 0;
	if (sys && cmd == GIP_CMD_POWER && plen >= 1) {
		g->announced = true;
		gipProtoSetState(g, pl, plen, nowMs);
	} else if (sys && cmd == GIP_CMD_AUTH) {
		g->announced = true;
		gipAuthOnMessage(g, seq, pl, plen, nowMs);
	} else if (sys && cmd == GIP_CMD_LED) {
		g->announced = true;
		if (plen >= 3 && pl[0] == 0x00u) {
			g->ledPattern = pl[1];
			g->ledIntensity = pl[2];
		}
	} else if (sys && cmd == GIP_CMD_SERIAL && plen >= 1) {
		g->announced = true;
		g->extPending = true;
		g->extSub = pl[0];
		g->extSeq = seq;
		if (pl[0] == GIP_EXT_GET_CAPS ||
		    pl[0] == GIP_EXT_GET_TELEMETRY ||
		    pl[0] == GIP_EXT_GET_SERIAL) {
			g->extStatus = GIP_EXT_OK;
		} else {
			// e.g. 0x0F/0x10 stick calibration (genuine 5.19+ only):
			// the spec requires an explicit NOT_SUPPORTED
			g->extStatus = GIP_EXT_NOT_SUPPORTED;
			g->extUnsupported++;
		}
	} else if (!sys && cmd == GIP_CMD_RUMBLE) {
		g->announced = true;
		gipRumbleApply(&g->rumble, pl,
			       (uint8_t)(plen > 0xFFu ? 0xFFu : plen), nowMs);
	} else if (sys && cmd == GIP_CMD_TIME_SYNC && plen >= 5) {
		g->announced = true;
		memcpy(g->syncEcho, pl + 1, 4);
		g->syncRxUs = g->nowUs;
		g->syncPending = true;
	} else if (!sys && cmd == GIP_CMD_ELITE_LED && g->isElite2 &&
		   plen >= 5) {
		gipEliteLedPreview(g, pl);
	} else if (!sys && cmd == GIP_CMD_VENDOR && g->isElite2 && plen >= 1) {
		g->announced = true;
		gipEliteVendor(g, seq, pl, plen);
	} else {
		// Anything else, e.g. a system 0x0C (Xbox firmware update) or
		// 0x1C, is never answered or acted on; it still gets the ACK it
		// asks for.
		g->rxUnhandled++;
	}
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
	if (!hdrLen) {
		g->rxBad++;
		return;
	}
	uint16_t off = (uint16_t)(3u + hdrLen);
	uint16_t chunkOff = 0;
	if (flags & GIP_FLAG_CHUNK) {
		uint8_t cl = gipDecodeVlq(buf + off, (uint8_t)(len - off),
					  &chunkOff);
		if (!cl) {
			g->rxBad++;
			return;
		}
		off = (uint16_t)(off + cl);
	}
	if (off > len) {
		g->rxBad++;
		return;
	}
	if (off + plen > len)
		plen = (uint16_t)(len - off);
	const uint8_t *pl = buf + off;

	if ((flags & GIP_FLAG_SYSTEM) && cmd == GIP_CMD_ACK && plen >= 5) {
		const uint8_t ackedCmd = pl[1];
		if (ackedCmd == g->txCmd && g->idTxActive) {
			// The host reports the contiguous bytes it holds; the next
			// fragment resumes from there (a gap is resent).
			uint16_t rcvd = gipGetLe16(pl + 3);
			if (rcvd > 0 && rcvd <= g->txLen) {
				g->idTxOffset = rcvd;
				g->idTxAcked = rcvd;
			}
			g->idTxRetries = 0;
			g->idTxReady = true;
		}
		return;
	}

	if ((flags & GIP_FLAG_SYSTEM) && cmd == GIP_CMD_IDENTIFY) {
		// A repeated request restarts the transfer: the device must answer
		// at least the most recent one.
		g->announced = true;
		g->txBuf = g->desc;
		g->txLen = g->descLen;
		g->txCmd = GIP_CMD_IDENTIFY;
		g->idTxActive = true;
		g->idTxReady = true;
		g->idTxOffset = 0;
		g->idTxAcked = 0;
		g->idTxRetries = 0;
		// A genuine Series X|S numbers the reply from its own system
		// pool (host 04 20 01 -> device 04 f0 03 ...), not the request's
		(void)seq;
		g->idTxSeq = gipNextSeq(g->seqSys);
		return;
	}

	bool ackFragment = false;
	if (!(flags & GIP_FLAG_CHUNK)) {
		gipProtoDispatch(g, cmd, flags, seq, pl, plen, nowMs);
	} else if (plen) {
		ackFragment = true;
		const uint8_t *msg =
			gipRxAssemble(g, cmd, flags, seq, chunkOff, pl, plen);
		if (msg)
			gipProtoDispatch(g, cmd, g->rxAsmFlags, seq, msg,
					 g->rxAsmTotal, nowMs);
	}
	// the zero-length "data complete" fragment needs nothing but its ACK

	if (flags & GIP_FLAG_NEEDS_ACK) {
		g->ackPending = true;
		g->ackCmd = cmd;
		g->ackFlags = flags;
		g->ackSeq = seq;
		// a fragment is acknowledged with what has arrived so far and
		// what is still missing (genuine: 01 20 07 09 00 06 20 3a 00
		// 00 00 18 00 for 58 of 82 bytes)
		const bool ours = ackFragment && g->rxAsmActive &&
				  g->rxAsmCmd == cmd && g->rxAsmSeq == seq;
		g->ackLen = ackFragment ? (ours ? g->rxAsmHave : 0u) : plen;
		g->ackRemain = ours ? (uint16_t)(g->rxAsmTotal - g->rxAsmHave) :
				      0u;
	}
}

// True while a reply to an earlier host packet is still waiting to go out;
// draining more host packets then would overwrite it.
static inline bool gipProtoReplyPending(const GipProto *g)
{
	return g->ackPending || g->extPending || g->vendorPending ||
	       g->syncPending || g->authReplyPending;
}

static inline unsigned long gipStatusInterval(const GipProto *g,
					      unsigned long nowMs)
{
	return (unsigned long)(nowMs - g->startMs) < GIP_STATUS_FAST_WINDOW_MS ?
		       GIP_STATUS_FAST_MS :
		       GIP_STATUS_MS;
}

// Pull the next pending control/system packet to transmit.
// Priority: ACK > powering-off Status > Identify chunk > Extended reply >
// Vendor reply > Status > Guide > initial neutral Input > periodic Status /
// Hello.
static inline uint8_t gipProtoNextCtrlTx(GipProto *g,
					 uint8_t out[GIP_MAX_PACKET],
					 unsigned long nowMs)
{
	if (g->ackPending) {
		g->ackPending = false;
		return gipBuildAck(g, out);
	}
	if (g->offStatusPending) {
		g->offStatusPending = false;
		return gipBuildStatus(g, out, true);
	}
	if (g->resetPending) {
		// Nothing else may go out between the powering-off status and
		// the restart.
		if ((long)(nowMs - g->resetAtMs) < 0)
			return 0;
		gipProtoRestart(g);
	}
	if (g->idTxActive) {
		if (!g->idTxReady && g->idTxWaitMs &&
		    (unsigned long)(nowMs - g->idTxWaitMs) >=
			    GIP_ID_ACK_TIMEOUT_MS) {
			if (++g->idTxRetries > GIP_ID_MAX_RETRIES) {
				// The host stopped acknowledging: back to Hello
				// until it asks for metadata again (a long 0x06
				// reply is just dropped).
				g->idTxActive = false;
				if (g->txCmd == GIP_CMD_IDENTIFY) {
					g->announced = false;
					g->lastAnnounceMs = 0;
				}
			} else {
				g->idTxOffset = g->idTxAcked;
				g->idTxResends++;
				g->idTxReady = true;
			}
		}
		if (g->idTxActive && g->idTxReady)
			return gipBuildIdentifyChunk(g, out, nowMs);
	}
	if (g->extPending)
		return gipBuildExtReply(g, out);
	if (g->vendorPending)
		return gipBuildVendorReply(g, out);
	if (g->authReplyPending)
		return gipBuildAuthReply(g, out);
	if (g->syncPending)
		return gipBuildTimeSync(g, out);
	if (g->statusPending) {
		g->statusPending = false;
		g->lastStatusMs = nowMs ? nowMs : 1u;
		return gipBuildStatus(g, out, false);
	}
	if (g->guidePending && g->poweredOn)
		return gipBuildGuide(g, out);
	if (g->neutralInputPending && g->poweredOn) {
		g->neutralInputPending = false;
		return gipBuildInputReport(g, out, 0, 0, 0, 0, 0, 0, 0, 0,
					   false, 0);
	}
	if (g->neutralUnmappedPending && g->poweredOn) {
		g->neutralUnmappedPending = false;
		return gipBuildUnmappedReport(g, out, 0, 0, 0, 0, 0, 0, 0, 0,
					      0);
	}
	if (g->poweredOn &&
	    (!g->lastStatusMs || (unsigned long)(nowMs - g->lastStatusMs) >=
					 gipStatusInterval(g, nowMs))) {
		g->lastStatusMs = nowMs ? nowMs : 1u;
		return gipBuildStatus(g, out, false);
	}
	if (!g->announced &&
	    (!g->lastAnnounceMs ||
	     (unsigned long)(nowMs - g->lastAnnounceMs) >= GIP_ANNOUNCE_MS)) {
		g->lastAnnounceMs = nowMs ? nowMs : 1u;
		return gipBuildAnnounce(g, out);
	}
	return 0;
}
