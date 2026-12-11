// ns2_proto.h -- the Switch 2 controller protocol the Pro Controller 2 and the
// NSO GameCube controller speak to a Switch 2 (modes 17/18 and 26/27).
//
// Pure (no Arduino / TinyUSB): tests/ns2_proto and tests/ns2_reports compile
// it on the host against the console <-> controller exchange in
// tests/ns2_proto/fixtures (ndeadly capture, facts only).
//
// Sources (docs/verification/NS2_SOURCES.lock.md):
//  - ndeadly/switch2_controller_research a3306b47 (no licence: facts only):
//    the USB command / reply exchange of a Pro Controller 2 (fw 1.1.5) and an
//    NSO GameCube controller with a Switch 2, EP0 identity reads, input and
//    rumble reports
//  - HIDMaestro switch2-pro-composite.json 5cf23115 (MIT): the command rules
//    and the synthetic flash image (no per-unit calibration)
//  - PicoSwitch2 34fc339c (Apache-2.0): GameCube report / rumble layouts,
//    battery replies
//  - libjoycon2 (MIT, vendored): the pairing crypto (0x15), stick packing
//
// A command is [cmd][0x91][transport 0 USB / 1 BLE][sub][0][len][0][0] + len
// data bytes; its reply [cmd][status][transport][sub] then 00 F8 00 00 on USB
// (10 78 00 00 on BLE) and the reply data. Status 01 is ok, 04 unsupported.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "src/libjoycon2/jc2_types.h"

#define NS2_PAD_PRO2 0u
#define NS2_PAD_GC 1u
#define NS2_TRANSPORT_USB 0u
#define NS2_TRANSPORT_BLE 1u

#ifndef NS2_VID
#define NS2_VID 0x057Eu
#endif
#define NS2_PID_PRO2 0x2069u
#define NS2_PID_GC 0x2073u

#define NS2_STATUS_OK 0x01u
#define NS2_STATUS_UNSUPPORTED 0x04u

// the largest reply: 8-byte header + 8 + an 80-byte flash read
#define NS2_REPLY_MAX 96u
// input report body (the report ID is sent apart)
#define NS2_REPORT_LEN 63u
#define NS2_MOTION_LEN 30u

#define NS2_FEATURE_MOTION 0x04u
#define NS2_FEATURE_0x20 0x20u

struct Ns2Dev {
	uint8_t pad; // NS2_PAD_*
	uint8_t transport; // NS2_TRANSPORT_*
	char serial[16]; // ASCII, NUL padded (identity block, flash 0x13002)
	uint8_t addr[6]; // the controller's Bluetooth address (0x15/01, EP0 info)
	uint8_t body[3]; // Pro Controller 2 colours (identity block)
	// host
	bool reportsOn; // 03/0D or 03/03: input starts
	uint8_t selectedReport; // 03/0A: 0x05, or 0x09 (Pro2) / 0x0A (GC)
	uint8_t featureMask; // 0C/02
	uint8_t featureEnabled; // 0C/04 / 0C/05
	uint8_t playerLeds; // 09/07
	bool ledsNew;
	bool hasHost;
	uint8_t hostAddr[6];
	bool hasLtk;
	uint8_t ltk[16];
	bool bondNew; // 15/03 finished a pairing
	uint32_t cmdCount;
};

#ifdef __cplusplus
extern "C" {
#endif

// A fresh device: no host state, report 0x09 / 0x0A selected, reports off.
// serial / addr are this unit's (not any reference unit's).
void ns2Init(struct Ns2Dev *d, uint8_t pad, uint8_t transport,
	     const char serial[16], const uint8_t addr[6]);
// The host session ends (bus reset / disconnect): input stops, features and
// the selected report go back to their defaults; the bond stays.
void ns2SessionReset(struct Ns2Dev *d);

// One command; returns the reply length (0 = no reply, a malformed command).
uint16_t ns2HandleCmd(struct Ns2Dev *d, const uint8_t *cmd, uint16_t len,
		      uint8_t reply[NS2_REPLY_MAX]);

// Flash image the 0x02 reads serve (unprogrammed bytes read FF)
void ns2ReadFlash(const struct Ns2Dev *d, uint32_t addr, uint16_t len,
		  uint8_t *out);

// EP0 vendor reads the console makes before the bulk channel (USB only):
// bRequest 0x03 (64-byte identity = flash 0x13000) and 0x02 (16-byte info)
void ns2Ep0Identity(const struct Ns2Dev *d, uint8_t out[64]);
void ns2Ep0Info(const struct Ns2Dev *d, uint8_t out[16]);

// Whether input reports go out now, and which
static inline bool ns2Streaming(const struct Ns2Dev *d)
{
	return d->reportsOn;
}
static inline uint8_t ns2ReportId(const struct Ns2Dev *d)
{
	return d->selectedReport;
}
static inline bool ns2MotionOn(const struct Ns2Dev *d)
{
	return (d->featureEnabled & NS2_FEATURE_MOTION) != 0;
}

// Report 0x09 (Pro Controller 2) / 0x0A (GameCube) body: counter, power,
// three button bytes, sticks, 0x30 (0x38 with feature 0x20), the GameCube's
// analog triggers, the motion length and block (motion30 may be NULL: none).
void ns2BuildPadReport(const struct Ns2Dev *d, uint8_t counter,
		       const jc2_input_t *in, const uint8_t *motion30,
		       uint8_t out[NS2_REPORT_LEN]);
// Report 0x05 (the common layout, both pads)
void ns2BuildCommonReport(const struct Ns2Dev *d, uint32_t counter,
			  const jc2_input_t *in, uint8_t out[NS2_REPORT_LEN]);
// The three button bytes of 0x09 / 0x0A (host tests)
void ns2PadButtons(uint8_t pad, uint32_t jc2Buttons, uint8_t out[3]);

// GameCube analog triggers. A host reads each one against the zero point in
// flash 0x13140 (L, R) and full at 232: value = (raw - zero) / (232 - zero),
// clamped to 0..1 (SDL SDL_hidapi_switch2.c MapTriggerAxis, Linux
// hid-switch2 switch2_report_trigger). The zero points are the captured
// controller's (02/04 reply for 0x13140: 24 25), and a trigger's 0..255
// pull is sent as zero..232, so the host reads it back linearly 0..1.
#define NS2_GC_TRIG_ZERO_L 0x24u
#define NS2_GC_TRIG_ZERO_R 0x25u
#define NS2_GC_TRIG_FULL 232u
static inline uint8_t ns2GcTriggerRaw(uint8_t v, uint8_t zero)
{
	return (uint8_t)(zero + ((uint32_t)v * (NS2_GC_TRIG_FULL - zero) +
				 127u) / 255u);
}

// Rumble output reports. GameCube 0x03: [0x50|seq][stop 2][run 1] -> motor
// on (1) / off (0), -1 when the write is not a rumble command. Pro
// Controller 2 0x02: two 16-byte HD Rumble 2 blocks (left, right actuator);
// returns them, false when too short.
int ns2GcRumble(const uint8_t *data, uint16_t len);
bool ns2Pro2RumbleBlocks(const uint8_t *data, uint16_t len,
			 const uint8_t **left, const uint8_t **right);

#ifdef __cplusplus
}
#endif
