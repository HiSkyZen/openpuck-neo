#include "webusb_config.h"
#include "board_config.h"
#include "config.h"
#include "btnmap.h"
#include "binds_fw.h" // binds ops 0x3B..0x3F, frames 0xB2/0xB3/0xB8/0xB9 (v31)
#include "host_detect.h" // hostEvent: what the host asks of us tells PC from console
#include "kbm_fw.h" // modeHasKbm, kbmFwSetHostSetting
#include "pressure.h" // fields 164..169 (analog pressure, stored in binds.bin)
#include "radio.h"
#include "storage.h"
#include "settings_journal.h"
#include "bonds.h"
#include "rf_link.h"
#include "hitch_policy.h" // hitchQualitySnapshot / hitchStatsReset (op 0x43/0x44, v31)
#include "link_stats.h" // LS_FRAME_LEN, linkStatsMoveMarker (blob p[258])
#include "xinput_auth.h" // xinputAuthControl: the 360 handshake's vendor requests (mode 15)
#include "mode_xbox_gip.h" // xboxGipVendorControlXfer: GIP MS OS 1.0/2.0 descriptors
#include "mode_ns2_usb.h" // ns2UsbVendorControlXfer: Switch 2 EP0 identity + MS OS 1.0
#include "haptics.h"
#include "puck_hid.h"
#include "triton.h" // g_in raw IMU (diagnostic readout)
#include "lizard_map.h"
#include "build_info.h"
#include "fault_diag.h"
#include "fw_update.h"
#include "status_led.h"
#include "usb_tx.h"
#include "usb_mount.h" // modeSwitchReboot()
#include "profset_fw.h"
#include <Arduino.h>
#include <string.h>

Adafruit_USBD_WebUSB usb_web;

// Vendor-type control requests and the vendor interface's class requests both land on one global TinyUSB
// callback, which the Adafruit core defines for WebUSB. Linker wrapping (-Wl,--wrap, set in the Makefile)
// gives MODE_XBOX_OG first refusal on the XID requests without copying that router; whatever it declines, and
// every other mode, must still reach __real_ -- that answers WebUSB's 0x22, whose connected flag gates
// the panel sends.
bool xboxOgVendorControlXfer(uint8_t rhport, uint8_t stage,
			     const tusb_control_request_t *request);
extern "C" bool
__real_tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage,
				  const tusb_control_request_t *request);
extern "C" bool
__wrap_tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage,
				  const tusb_control_request_t *request)
{
	if (g_usbMode == MODE_XBOX_OG &&
	    xboxOgVendorControlXfer(rhport, stage, request))
		return true;
	// The 360 console handshake (mode 15) rides the same vendor-control surface: its XID
	// requests must not fall through to the WebUSB router (the class driver's control
	// path is the fallback; the core sends every vendor request here first).
	if (g_usbMode == MODE_XBOX360 &&
	    xinputAuthControl(rhport, stage, request))
		return true;
	if (modeIsXboxGip(g_usbMode) &&
	    xboxGipVendorControlXfer(rhport, stage, request))
		return true;
	// Switch 2 identity reads + MS OS 1.0 (modes 18 / 26)
	if (modeIsNs2Usb(g_usbMode) &&
	    ns2UsbVendorControlXfer(rhport, stage, request))
		return true;
	// What the host asks of us tells PC from console (host_detect.h): Windows fetches the MS OS 2.0
	// descriptor (vendor request 2 on wIndex 7), a browser the WebUSB landing page / connects the panel
	// (vendor request 1, or the class 0x22 connect). The console modes above already returned; every mode
	// that reaches here may record the event -- kbm_fw gates the keyboard on modeHasKbm() anyway.
	if (stage == CONTROL_STAGE_SETUP) {
		if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR) {
			if (request->bRequest == 2 && request->wIndex == 7)
				hostEvent(HE_MSOS2, millis());
			else if (request->bRequest == 1)
				hostEvent(HE_WEBUSB, millis());
		} else if (request->bmRequestType_bit.type ==
				   TUSB_REQ_TYPE_CLASS &&
			   request->bRequest == 0x22 && request->wValue) {
			hostEvent(HE_WEBUSB, millis());
		}
	}
	return __real_tud_vendor_control_xfer_cb(rhport, stage, request);
}

// Panel-blob send is deferred to the usbd task: webusbPoll() (loop) just sets this, and webusbSofDrain()
// (registered with usb_tx, runs from tud_sof_cb on the usbd task) does the actual write+flush. usb_web.flush()
// goes through the same blocking osd_queue_send path as HID sends, so doing it from loop() could stall the
// loop and trip the watchdog under load -- with the panel open during heavy use that was a live risk.
static volatile bool g_blobRequest = false;
// Bond export ("clone" backup): a 0x09 panel command asks for a one-shot dump of all four bond slots so the
// browser can save them to a file and restore them onto a second puck. Like the status blob, the actual send
// is deferred to the usbd task (webusbSofDrain) so usb_web.write()/flush() never block loop().
static volatile bool g_bondExportRequest = false;
// Switch Pro profiles / HD rumble / shortcut settings (op 0x27 -> one 0xAE frame). Kept out of the status blob,
// which is already at its 255-byte frame limit. Deferred to the usbd task like the blob.
static volatile bool g_swFrameRequest = false;
// Motion sample for the panel's 3D view (op 0x2A <slot> -> one 0xAF frame). The panel asks ~25 times a second, so
// it is deferred to the usbd task like the blob; 0xFF = nothing pending.
static volatile uint8_t g_motionSlot = 0xFF;
#if OPK_DIAG_PCM
// Grip PCM stream counters (op 0x35 -> one 0xB1 frame), a debug read for tools/switch_hd_test.py --diag
static volatile bool g_pcmDiagRequest = false;
#endif
// Type whose mapping profiles the next 0xB0 frame carries (v30); 0xFF = nothing pending.
static volatile uint8_t g_mapDumpType = 0xFF;
// Kind whose per-profile settings the next 0xBE frame carries (ops 0x48 / 0x49); 0xFF = nothing pending.
static volatile uint8_t g_profsetDumpKind = 0xFF;
// JC2 status detail request (op 0x41 -> one 0xBA frame, v31), deferred to the usbd task like the blob.
static volatile bool g_jc2StatusRequest = false;
// Hitch/connection-quality detail request (op 0x43 -> one 0xBB frame, v31), same deferral.
static volatile bool g_hitchQRequest = false;
// Advanced-settings readback request (op 0x45 -> one 0xBC frame), same deferral.
static volatile bool g_advRequest = false;
// Joy-Con 2 settings readback request (ops 0x46 / 0x47 -> one 0xBD frame), same deferral.
static volatile bool g_jc2SetRequest = false;
// Paddle-profile dump request (ops 0x37..0x39 -> one 0xB6 frame, v31), same deferral.
static volatile bool g_paddleDumpRequest = false;
// Binds frames (ops 0x3B..0x3F, v31), deferred to the usbd task like the blob so usb_web.write()/flush() never
// block loop(). 0xFF = nothing pending.
static volatile uint8_t g_bindsChunkPend =
	0xFF; // chunk idx to answer with a 0xB2 frame
static volatile uint8_t g_bindsLivePend =
	0xFF; // slot for the 0xB9 live state; 0xFE = diagnostics -> 0xB8
static volatile bool g_bindsAckPend = false; // a 0xB3 ack for 0x3D/0x3E/0x3F
static volatile uint8_t g_bindsAckOp, g_bindsAckOk, g_bindsAckLast;

// Post a 0xB3 ack ([0xB3][3][op][ok][profile]) for the next SOF drain. Loop context.
static void bindsPostAck(uint8_t op, bool ok)
{
	g_bindsAckOp = op;
	g_bindsAckOk = ok ? 1 : 0;
	g_bindsAckLast = bindsFwProfileByte();
	g_bindsAckPend = true;
}
// JC2 (Joy-Con 2, mode 14) contract hooks, implemented in mode_joycon2_ble.cpp. No weak fallbacks:
// if that file ever drops out of the build, the link must fail, not silently answer nothing
// while the caps still advertise the interface (audit #2, finding 11).
extern void jc2UsbPairingTrigger(uint8_t cmd);
extern bool jc2UsbStatusFrame(uint8_t out[9]);
extern uint8_t jc2UsbStatusNibble(void);

// Capability bitmaps for the v31 blob tail. Each bit advertises one consolidated mode ID (13..16) so the
// panel exposes only modes this build actually implements; a wave that lands a mode flips its bit here.
// Bits 0..3 of WB_CAP stay reserved 0.
static uint8_t webusbCapBits(void)
{
	uint8_t cap = 0;
	cap |= (uint8_t)(1u << 4); // mode 13 exists
	cap |= (uint8_t)(1u << 5); // mode 14 exists
	cap |= (uint8_t)(1u << 6); // mode 15 exists
	cap |= (uint8_t)(1u << 7); // mode 16 (wake) exists
	return cap;
}
// WB_CAP2 (blob p[253]): bit0 = the Joy-Con 2 USB interface speaks ops 0x40/0x41 -- only in mode 14,
// because the pairing trigger starts Bluetooth and the ops are refused elsewhere (audit #2, finding 1);
// bit1 = advanced settings: fields 170..188 and op 0x45 (frame 0xBC) -- grip gyro gate, gyro dampening, Lizard
// gyro mouse, hitch moves on/off, keyboard host setting, wake-mode hotkey (185/186, frame bytes 16/17), stick
// deadzones (187/188, frame bytes 18/19);
// bit3 = the hitch / quality readout speaks ops 0x43/0x44 (frame 0xBB);
// bit4 = Joy-Con 2 mode's own settings, ops 0x46/0x47 (frame 0xBD);
// bit5 = the analog pressure source may be the trackpads (fields 165 / 168 value 2, pressure.h PRESS_SRC_PADS);
// bit6 = per-profile settings and binds: ops 0x48 / 0x49 (frame 0xBE) and 0x4A (profile_fw.h, binds_fw.h);
// bit7 = the profile switch has its own modifier and pulse: op 0x4B, frame 0xB0's gesture bytes 4/5.
// The highest opcode the command parser accepts (see webusbTask's resync filter).
#define WB_OP_LAST 0x4B

static uint8_t webusbCap2Bits(void)
{
	// hitch quality, Joy-Con 2 mapping profiles (type BM_JC2 in ops 0x2C..0x33), advanced settings
	uint8_t cap2 = (uint8_t)((1u << 7) | (1u << 6) | (1u << 5) | (1u << 4) |
				 (1u << 3) | (1u << 2) | (1u << 1));
	if (modeIsNs2Ble(g_usbMode))
		cap2 |= (uint8_t)(1u << 0); // JC2, in the only mode it works
	return cap2;
}

// WB_CAP4 (blob p[257], JS p[255]; the byte was reserved and 0): bit 0 = modes 17..19, 26, 27 (Nintendo
// Switch 2 Pro Controller, GameCube Adapter, NSO GameCube controller); bit 1 = map kind BM_GC / PS_GC (7) in
// the profile ops and frames 0xB0 / 0xBE; bit 2 = the Nintendo entries of the Joy-Con 2 settings (fields
// 192..195: GameCube end click, Pro Controller 2 GL / GR native and their sources; 196, the Pro Controller 2's
// USB audio interfaces, is the 22nd entry of frame 0xBD, so a panel finds it by the count) in ops 0x46 / 0x47;
// bit 3 = the GameCube kind's virtual octagonal gate (profset.h PSF_GO_M / PSF_GO_C, 74-field records; 75 with
// PSF_X_SCROLL, the Xbox left-trackpad scroll, which the panel finds by the field count); bit 4 = the GameCube
// kind takes PSF_DT_CLICK (the L / R end click pulses its trackpad).
static uint8_t webusbCap4Bits(void)
{
	return 0x1Fu;
}

// WB_CAP3 (blob p[260], JS p[258]): bits 0..5 = modes 20..25 (Xbox Series X /
// Elite 2 GIP + DualSense Edge + clean GIP variants); bit 6 = BM_XBSX / PS_XBSX
// / PSF_EXT_* profile tabs; bit 7 = modes 24 / 25 are the single-HID GIP
// device, trackpad value PS_TOUCH_FULL, and the digital triggers of the Xbox and
// PlayStation kinds (PSF_DT_ON).
static uint8_t webusbCap3Bits(void)
{
	return 0xFFu;
}
// Firmware-update ack ([0xAB][5][status][nextOff u32 LE]). Like the blob it is written from the usbd task
// (webusbSofDrain), but unlike the blob it is NEVER dropped -- the panel's transfer flow-control is strict
// ping-pong on these acks, so an unsent ack just stays pending until the FIFO has room (the panel is
// actively draining the IN pipe during an update, so that is at most a few SOFs).
static volatile bool g_fwupAckPend = false;
static volatile uint8_t g_fwupAckStatus = 0;
static volatile uint32_t g_fwupAckOff = 0;
static void fwupAckPost(uint8_t status)
{
	g_fwupAckStatus = status;
	g_fwupAckOff = fwupNextOff();
	g_fwupAckPend = true;
}

static bool boardCommand(uint8_t op)
{
#if !OPK_HAS_ADAFRUIT_DFU
	// The factory Open DFU bootloader uses a different settings page.
	// 0x25 (full board wipe) is rejected for the same reason AND because its recovery story doesn't exist
	// here: it erases the app expecting the resident UF2 bootloader to come up as a drag-and-drop drive,
	// and its bootloader-settings page (0xFF000) lands inside this board's factory bootloader region.
	if (op == 0x0B || op == 0x0C || op == 0x25) {
		g_blobRequest = true;
		return true;
	}
	if (op >= 0x20 && op <= 0x24) {
		fwupAckPost(FWUP_ERR_STATE);
		return true;
	}
#endif
	return false;
}

// blob payload = [ver=10][mode][mDiv][mFric][qamMap(active)][abSwap(active)][back0..3(active)][connSlot(0xFF=none)][linkUp]
//                [f1ps_lo][f1ps_hi][pollU100][newps_lo][newps_hi][e7b][relayOp][relaySub][fwdNewOnly]
//                [qos][persistMode][chordBtn B][chordBtn X][chordBtn Y][pollsps_lo][pollsps_hi]
//                [loopPeriod_lo][loopPeriod_hi][loopWorstIdx][loopWorstUs_lo][loopWorstUs_hi]
//                [pollPeriod_lo][pollPeriod_hi][logEnabled][battery%][rssi|dBm|]
//                [gitDirty][buildId 12B ASCII, NUL-padded][rsvd x3: ex rumbleScale/swProRate/swGyroScale10][raw accel ax ay az 3x s16 LE]
//                [bondedCount][slot0_up][slot0_batt][slot0_rssi]...[slot3_up][slot3_batt][slot3_rssi]
//                [v10/v17: per-type cfg, 4x9B: ET_XBOX/SWITCH/DS4/DS5 each {back0..3, qam, abSwap, padHaptics, ledBright, rumble}]
//                [v11: resetReason(RR_* code)][resetReas raw u32 LE][rxWin/10 us][hapticBlockOn][hapticBlock s]
// p[6]/p[7]/p[8..11] mirror the ACTIVE type (legacy display). v11 extends to 113 bytes (115 total incl header);
// browser reads with transferIn(128) to span the two USB-FS packets.
//                [diag: crc/s][noRx/s][rfStallRecover count]
//                [v12: relayps(lo,hi)][clkLfSrc][clkHfSrc][usPerMs(lo,hi)][hangStage][curStage][stallMs/40][ringFault(lo,hi)][hangPC u32][hangLR u32][usbdStackFree(lo,hi)][loopStackFree(lo,hi)]
//                [v13: per-slot link stats, 4x9B from p[145]: {pollsps u16, f1ps u16, newps u16, crc/s u8,
//                 noRx/s u8, relay/s u8} -- each controller's own rates (the v4 aggregates are their sums)]
//                [v14/v17: p[181] g_isMachineInternal (Steam Machine receiver emulation: 0=off, 0xEE=on)]
//                [v18: p[182..185] chordDpad left/up/right/down (back4+D-pad mode assignments)]
//                [v19: p[186] swGyroLegacy (Switch Pro gyro mapping: 0 = corrected, 1 = legacy/pre-#189)]
//                [v20: p[187..194] per-type trackpad->stick map, 4x2B {left pad, right pad} (PS_OFF/LEFT/RIGHT)]
//                [v21: p[53] rumble strength as PERCENT/2 (field 22, revived); p[195] rumble style
//                 (field 39, RUMBLE_STYLE_* in haptics.h)]
//                [v22: p[196] 0x52 RF recovery transport capability marker]
//                [local: p[197] audioHapticGain (field 30, 0-100% of the style's strongest from v30; 0 = auto); p[198] audioHaptics (field 31);
//                 p[199..204] LED config (fields 32,33,90,91,93,94); p[205] audioHapticStyle (field 88,
//                 AUDIO_STYLE_* in config.h)]
//                [v24: p[206] trigger deadzone % (field 102); p[207] trigger full-press % (field 103)]
//                [v25: p[208..211] zero (unused); p[212..215] per-type grip strength pct/2 (fields 108..111);
//                 p[53] / p[195] report the active type's strength and the automatic rumble style]
//                [v26: p[208] controller speaker volume pct/2 (field 114); v27: p[209] grip soft-limit knee %
//                 (field 115); v29: p[210] Create as touchpad click (field 116); v30: p[211] active mapping
//                 profile per type, 2 bits each; v30: p[216 + 4 * setting + type] per-type haptic settings
//                 (HAP_* in config.h: grip limiter knee, haptic style, trackpad click strength, movement-tick
//                 spacing and strength), WebUSB field 120 + 4 * setting + type; p[205] / p[209] stay the DualSense's style and
//                 the active type's knee for older panels; p[248 + type] Quick Access + Select target per type, WebUSB
//                 field 152 + type]
#define WB_PAYLEN 260
// The blob send is drop-on-full (never blocks loop), so the vendor TX FIFO MUST be able to hold a whole blob
// -- otherwise tud_vendor_write_available() never reaches the frame size and EVERY frame is dropped (blank
// panel / stale mappings). The Makefile sets -DCFG_TUD_VENDOR_TX_BUFSIZE=512; guard it here so a build without
// that flag (or a future blob that outgrows the FIFO) fails loudly instead of shipping a dead panel.
static_assert(ET_COUNT <= 4,
	      "the active mapping profiles share one blob byte, two bits each");
static_assert(CFG_TUD_VENDOR_TX_BUFSIZE >= 2 + WB_PAYLEN,
	      "CFG_TUD_VENDOR_TX_BUFSIZE too small to hold a WebUSB blob in one "
	      "write -- build via `make build` (sets 512), or raise the flag.");
static void webusbSendBlob()
{
	if (!usb_web.connected())
		return;
	// "connected" = the most recent poll cycle's slot had a fresh F-reply (matches what the firmware
	// presents to Steam on 0x79). The blob is sent on the panel's poll, so the slot + up flag change
	// every ~250ms in normal use.
	int cs = (g_curSlot >= 0 && g_curSlot < NSLOT) ? g_curSlot : 0;

	// RF_LINK_UP_MS absorbs flash pause during saveCfg without false disconnect
	bool up = (g_curSlot >= 0 &&
		   (millis() - g_connReplyMs[cs]) < RF_LINK_UP_MS);
	// STATIC, not stack: this runs on the usbd task, whose 800B stack (hardcoded USBD_STACK_SZ in the
	// Adafruit core, not growable from the sketch) is the prime overflow suspect behind the issue-72
	// watchdog hangs (hang boots report usbd stack free = 0). A 178B frame on that stack was the single
	// biggest consumer. Single-writer (SOF drain only), so a static buffer is race-free.
	static uint8_t p[2 + WB_PAYLEN];
	p[0] = 0xA5;
	// The frame's length byte is 8-bit and the v31 blob payload (WB_PAYLEN = 260) no longer fits it.
	// Keep reporting the v30 payload length instead: p[0..251] are unchanged, so a panel that trusts
	// this byte gets exactly the v30 blob. Panels that understand v31 take the true length from the
	// version byte (p[2] = 31 -> 260 payload bytes); see docs/PROTOCOL.md section 10.2.
	p[1] = WB_PAYLEN <= 250 ? (uint8_t)WB_PAYLEN : 250;

	// clang-format off
	// protocol version
	// (31 = +capability tail p[252..259]: p[252] WB_CAP mode-exists bits 4..7 (modes 13..16), p[253] WB_CAP2
	// (bit0 Joy-Con 2 USB interface, bit1 advanced settings, bit3 hitch/quality readout), p[254..255] reserved wake hotkeys, p[256] reserved
	// JC2 status nibble, p[257] reserved mode LED, p[258] reserved hitch channel-move marker, p[259] reserved; parser
	// accepts ops 0x37..0x45 -- 0x37..0x39 paddle profiles (0xB6 frame), 0x3B..0x3F binds
	// (frames 0xB2/0xB3/0xB8/0xB9), 0x40 JC2 pairing command, 0x41 JC2 status request (0xBA
	// frame), 0x43/0x44 hitch quality (0xBB frame), the rest reserved no-ops; 0x45 advanced settings (0xBC frame);
	// p[0..251] unchanged, append-only. See docs/PROTOCOL.md section 10.2);
	// (30 = +mapping profiles: ops 0x2C..0x34 and the 0xB0 frame (see docs/PROTOCOL.md), Lizard profiles included;
	// the older paddle / QAM / swap fields and lizard ops keep working and now edit the active profile;
	// +per-type haptic settings: grip limiter, haptic style, trackpad click strength, movement-tick spacing and strength
	// +soft boost of the grip wave stream (fields 120..143, blob p[216..239]);
	// +DualSense haptic gain (field 30, blob p[197]) runs 0-100% of each style's strongest, was 10-500%;
	// 29 = +Create-as-touchpad-click toggle (field 116, blob p[210]); +selectable RF channel set: op 0x2B
	// [mask: 5 bytes LE], 0xAD frame v2 (every even channel 4..80, rows paged by field 97's value, enabled +
	// default masks appended; the panel keys off the 0xAD version, not this one);
	// 28 = lizard-map ops 0x11..0x1A edit the SAVED map in every mode (a separate copy outside MODE_LIZARD,
	// whose live map is the built-in defaults), +op 0x29 turn on controller IMU, +op 0x2A live motion sample
	// (0xAF frame: accel, gyro, report-0x42 orientation quaternion); payload unchanged;
	// 27 = +grip soft-limit knee (field 115, blob p[209], percent 50..100, 100 = off);
	// 26 = +DualSense controller speaker volume (field 114, blob p[208], percent/2, 0 = off);
	// 25 = +per-type grip strength (fields 108..111, blob p[212..215]); rumble style automatic;
	// 24 = +trigger deadzone / full-press point (fields 102/103, blob p[206..207]);
	// 23 = +0xAE Switch Pro profiles / HD rumble / shortcut frame (op 0x27), fields 190..252, op 0x28 save;
	// 22 = +DualSense audio haptics style (field 88, blob p[198]);
	// 21 = +rumble style (field 39, blob p[195]) and the REVIVED rumble-strength field 22 at blob p[53], 
	// now carrying percent/2; 
	// 22 = +RF recovery capability marker at blob p[196];
	// 20 = +per-type trackpad->stick mapping (fields 80..87, blob p[187..194]); 
	// 19 = +Switch Pro legacy-gyro select (field 38, blob p[186]); the Switch report-rate and
	// gyro-scale settings (fields 23/24, blob p[54..55]) are GONE -- those bytes read 0; 
	// 18 = +configurable back4+D-pad chords (fields 34..37, blob p[182..185]); 
	// 17 = per-type rumble field (TypeCfg k=8), per-type stride 8->9; 16 = +configurable
	// lizard-map ops 0x11..0x15 / 0xAA frame, payload unchanged -- the panel MUST see >=16 before it dares
	// send 0x11, or a blocking readLizard() would hang forever against a firmware that silently drops the
	// unknown op; 15 = +staged firmware-update ops 0x20..0x24; 14 = +landAll87 toggle; 13 = +per-slot link
	// stats; 12 = +relay rate + clock fingerprint; 11 = +reset cause; 10 = +ledBright per type; 9 = +per-type
	// cfg; 8 = +per-slot link status; 7 = +raw accel; 
	// 6 = +swPro120/gyroScale)
	// clang-format on
	p[2] = 31;
	p[3] = g_usbMode;
	p[4] = (uint8_t)g_mDiv;
	p[5] = (uint8_t)g_mFric;
	p[6] = g_qamMap;
	p[7] = g_abSwap;
	p[8] = g_back[0];
	p[9] = g_back[1];
	p[10] = g_back[2];
	p[11] = g_back[3];
	p[12] = (g_curSlot >= 0) ? (uint8_t)g_curSlot : 0xFF;
	p[13] = up ? 1 : 0;
	p[14] = (uint8_t)g_f1ps;
	p[15] = (uint8_t)(g_f1ps >> 8);
	p[16] = (uint8_t)(g_pollUs / 100);
	p[17] = (uint8_t)g_newps;
	p[18] = (uint8_t)(g_newps >> 8);
	p[19] = g_e7b;
	p[20] = g_relayOp;
	p[21] = g_relaySub;
	p[22] = g_fwdNewOnly;
	p[23] = g_qos;
	p[24] = g_persistMode ? 1 : 0;
	p[25] = g_chordBtn[0];
	p[26] = g_chordBtn[1];
	p[27] = g_chordBtn[2];
	p[28] = (uint8_t)g_pollsps;

	// poll TX rate (vs delivered/new -> starvation vs reply-loss)
	p[29] = (uint8_t)(g_pollsps >> 8);
	p[30] = (uint8_t)g_loopPeriodUs;
	p[31] = (uint8_t)(g_loopPeriodUs >> 8); // avg loop iteration time
	p[32] = g_loopWorst;
	p[33] = (uint8_t)g_loopWorstUs;
	p[34] = (uint8_t)(g_loopWorstUs >> 8);
	p[35] = (uint8_t)g_pollPeriodUs;
	p[36] = (uint8_t)(g_pollPeriodUs >>
			  8); // measured poll period (intended 4000)
	p[37] = OPK_DIAG_CAPTURE; // capture build? panel shows/hides its capture view
	p[38] = g_battery
		[g_curSlot >= 0 && g_curSlot < NSLOT ?
			 g_curSlot :
			 0]; // controller battery % (report 0x43); 0=unknown
	p[39] = g_linkRssi[g_curSlot >= 0 && g_curSlot < NSLOT ?
				   g_curSlot :
				   0]; // RAW signal strength |dBm| (0=no sample)
	// Release builds are tagged and easier to trace by semver; local/dev builds
	// still expose git hash when no version tag is available.
	p[40] = OPK_GIT_DIRTY ? 1 : 0;
	memset(&p[41], 0, 12); // 12B ASCII build ID, NUL-padded
	{
		const char *buildId = OPK_BUILD_VERSION;
		if (buildId[0] == '\0')
			buildId = OPK_GIT_HASH;
		for (uint8_t i = 0; i < 12 && buildId[i]; i++)
			p[41 + i] = (uint8_t)buildId[i];
	}
	// p[53]: rumble strength as PERCENT/2 (v5 field, removed in v19, revived in v21 -- halved so the full
	// RUMBLE_SCALE_MAX range fits a byte). p[54]/p[55] were the Switch Pro report rate + gyro scale (v6),
	// still removed, so they read 0 and the panel ignores them.
	p[53] = (uint8_t)(g_rumbleScale / 2);
	p[54] = 0;
	p[55] = 0;
	{
		// Read the ACTIVE slot's accel, not a hardcoded g_in[0]: a controller bonded to a non-zero
		// slot leaves g_in[0] zeroed, which made this readout (and lizard) look dead.
		int16_t a[3] = { g_in[cs].ax, g_in[cs].ay, g_in[cs].az };
		memcpy(&p[56], a, 6);
	} // raw accelerometer for scale diagnostics (protocol v7)

	// per-slot link status for all bond slots (protocol v8)
	p[62] = (uint8_t)bondedSlotCount();
	{
		unsigned long nowMs = millis();
		for (int s = 0; s < NSLOT; s++) {
			bool sup = g_slot[s].used && g_connReplyMs[s] != 0 &&
				   (nowMs - g_connReplyMs[s]) < RF_LINK_UP_MS;
			p[63 + s * 3] = sup ? 1 : 0;
			p[64 + s * 3] = g_battery[s];
			p[65 + s * 3] = g_linkRssi[s];
		}
	}
	// per-emulated-type button config (v10/v17): 4 types x 9 bytes from p[75]
	for (int et = 0; et < ET_COUNT; et++) {
		uint8_t *q = &p[75 + et * 9];
		q[0] = g_type[et].back[0];
		q[1] = g_type[et].back[1];
		q[2] = g_type[et].back[2];
		q[3] = g_type[et].back[3];
		q[4] = g_type[et].qamMap;
		q[5] = g_type[et].abSwap;
		q[6] = g_type[et].padHaptics;
		q[7] = g_type[et].ledBright;
		q[8] = g_type[et].rumble;
	}
	// last-boot reset cause (protocol v11): why we (re)booted -- watchdog hang vs HardFault vs intentional
	// reboot vs power-on (issue #72). p[111] = RR_* code; p[112..115] = raw RESETREAS for the curious.
	p[111] = faultDiagReason();
	uint32_t rr = faultDiagResetReas();
	p[112] = (uint8_t)rr;
	p[113] = (uint8_t)(rr >> 8);
	p[114] = (uint8_t)(rr >> 16);
	p[115] = (uint8_t)(rr >> 24);
	// Connection tunables (protocol v11): poll RX window in 10us units, post-connect haptic block enable,
	// and block duration in seconds.
	p[116] = (uint8_t)(g_rxWin / 10);
	p[117] = g_hapticBlockOn;
	p[118] = (uint8_t)(g_hapticBlockMs / 1000);
	// RF wedge diagnostics (always populated, even when the link reads down): CRC-fail/s and no-reply/s,
	// capped at 255. With Polls/s this distinguishes poll-loop-stopped vs RX-dead vs corrupt-replies.
	p[119] = (uint8_t)(g_crcps > 255 ? 255 : g_crcps);
	p[120] = (uint8_t)(g_norxps > 255 ? 255 : g_norxps);
	p[121] = (uint8_t)(g_rfStallRecover > 255 ? 255 : g_rfStallRecover);
	// v12: relay-frame TX rate (separated from true poll cycles -- Polls/s now reads ~250, Relay/s exposes the
	// host output-report flood that steals reply windows), and the clock fingerprint for clone-board triage.
	p[122] = (uint8_t)g_relayps;
	p[123] = (uint8_t)(g_relayps >> 8);
	p[124] = clockLfSrc();
	p[125] = clockHfSrc();
	uint16_t upm = clockUsPerMs();
	p[126] = (uint8_t)upm;
	p[127] = (uint8_t)(upm >> 8);
	// last hang's loop stage (0xFF = last boot wasn't a watchdog/lockup hang, or GPREGRET2 didn't survive)
	p[128] = faultDiagHangStage();
	// LIVE hang localization: current loop stage + how long loop() has been stuck (40ms units, capped). When
	// loop() wedges these keep updating because the blob is sent from the SOF interrupt, not loop().
	// the stage this iteration spent its time in, not the current one: the blob is built in usbtx, so the current
	// stage here is always usbtx (a settings save showed as "LOOP STALL @ usbtx")
	p[129] = faultDiagSlowStage();
	uint32_t sms = faultDiagStallMs();
	p[130] = (uint8_t)(sms / 40 > 255 ? 255 : sms / 40);
	// relay-ring fault count: non-zero = we caught+recovered a desynced/corrupt ring that would otherwise be an
	// invisible IRQ-off watchdog hang. A climbing count points at the haptic relay path / memory corruption.
	p[131] = (uint8_t)g_ringFault;
	p[132] = (uint8_t)(g_ringFault >> 8);
	// PC/LR of the stuck code captured by the WDT pre-reset ISR on the last watchdog hang (0 = none captured =
	// the hang hard-masked interrupts). Map with addr2line on the .elf to name the function.
	uint32_t hpc = faultDiagHangPC(), hlr = faultDiagHangLR();
	p[133] = (uint8_t)hpc;
	p[134] = (uint8_t)(hpc >> 8);
	p[135] = (uint8_t)(hpc >> 16);
	p[136] = (uint8_t)(hpc >> 24);
	p[137] = (uint8_t)hlr;
	p[138] = (uint8_t)(hlr >> 8);
	p[139] = (uint8_t)(hlr >> 16);
	p[140] = (uint8_t)(hlr >> 24);
	// least-ever free stack (words) on the usbd task (800B total) and loop task -- usbd trending to 0 confirms
	// the overflow. words, not bytes.
	uint16_t usbdFree = faultDiagUsbdStackFree(),
		 loopFree = faultDiagLoopStackFree();
	p[141] = (uint8_t)usbdFree;
	p[142] = (uint8_t)(usbdFree >> 8);
	p[143] = (uint8_t)loopFree;
	p[144] = (uint8_t)(loopFree >> 8);
	// v13: per-slot link stats -- each controller's own poll/reply/error rates, so the panel's per-slot tabs
	// no longer conflate every controller into the aggregate numbers above.
	for (int s = 0; s < NSLOT; s++) {
		uint8_t *q = &p[145 + s * 9];
		q[0] = (uint8_t)g_slotPollsps[s];
		q[1] = (uint8_t)(g_slotPollsps[s] >> 8);
		q[2] = (uint8_t)g_slotF1ps[s];
		q[3] = (uint8_t)(g_slotF1ps[s] >> 8);
		q[4] = (uint8_t)g_slotNewps[s];
		q[5] = (uint8_t)(g_slotNewps[s] >> 8);
		q[6] = g_slotCrcps[s];
		q[7] = g_slotNoRxps[s];
		q[8] = g_slotRelayps[s];
	}
	// v14/v17: verbatim-0x87-relay field, later repurposed for the Steam Machine toggle.
	// Keep the current upstream meaning here; RF capability is append-only at p[196].
	p[181] = (uint8_t)(g_isMachineInternal ? 0xEE : 0);
	// v18: back4+D-pad mode assignments (panel renders these as selects next to the B/X/Y ones)
	p[182] = g_chordDpad[CHD_LEFT];
	p[183] = g_chordDpad[CHD_UP];
	p[184] = g_chordDpad[CHD_RIGHT];
	p[185] = g_chordDpad[CHD_DOWN];
	// v19: Switch Pro gyro mapping (0 = corrected/default, 1 = legacy pre-#189 raw axes)
	p[186] = g_swGyroLegacy;
	// v20: per-type trackpad->stick mapping, {left pad, right pad} per emulated type
	for (int et = 0; et < ET_COUNT; et++) {
		p[187 + et * 2] = g_padStickCfg[et][0];
		p[188 + et * 2] = g_padStickCfg[et][1];
	}
	// v21: host-rumble style (RUMBLE_STYLE_* -- see haptics.h)
	p[195] = g_rumbleStyle;
	// v22: append-only RF recovery transport capability. p[181] remains the
	// upstream Steam Machine toggle; older RF builds used that byte for 0x52.
	p[196] = 0x52;
	// Local extensions: DualSense haptic gain (0-100% of the style's strongest; 0 = auto) and enable toggle
	p[197] = (uint8_t)g_audioHapticGain;
	p[198] = g_audioHaptics;
	// Status LED configuration
	p[199] = g_ledMode;
	p[200] = g_ledPinA;
	p[201] = g_ledPinB;
	p[202] = g_ledActiveLevel;
	p[203] = g_ledModeB;
	p[204] = g_ledActiveLevelB;
	p[205] = g_audioHapticStyle;
	p[206] = g_trigInner;
	p[207] = g_trigOuter;
	// p[208]: controller speaker volume (v26). p[209]: grip soft-limit knee (v27). p[210]: the active DualSense
	// profile has Create as the touchpad click (v29). p[211]: the active mapping profile of each type, two bits each (Xbox in the low bits), so the panel
	// notices a profile switched on the controller (v30)
	p[208] = (uint8_t)(g_audioSpeaker / 2);
	p[209] = g_hapticLimitKnee;
	p[210] = g_createAsTouch;
	p[211] = (uint8_t)(g_profileActive[0] | g_profileActive[1] << 2 |
			   g_profileActive[2] << 4 | g_profileActive[3] << 6);
	// v31 tail (append-only: p[0..251] keep their v30 meaning). Caps are live-computed so a later wave
	// flips one line in webusbCapBits()/webusbCap2Bits(); the reserved bytes stay 0 until their owner lands.
	p[252] = webusbCapBits();
	p[253] = webusbCap2Bits();
	// p[254] (JS p[252]): bit 7 = this firmware enforces the mode lockout guard itself (config.h persistLocksOut), so
	// the panel only reads it back; bits 0..1 = g_persistGuard, why it last turned "remember last mode" off. Was the
	// reserved wake hotkey modifier, which moved to frame 0xBC; 0 on older firmware.
	p[254] = (uint8_t)(0x80u | (g_persistGuard & 3u));
	p[255] = 0; // reserved: wake hotkey HID usage (field 162)
	p[256] =
		jc2UsbStatusNibble(); // JC2 status: bit0 connL, bit1 connR, bit2 pairing, bit3 secured
	p[257] = webusbCap4Bits(); // WB_CAP4 (was the reserved mode LED field)
	// channel moves since reset; the panel re-requests 0x43 on change
	p[258] = linkStatsMoveMarker();
	// DualSense speaker output + 1 (field 189); 0 on firmware without it
	p[259] = (uint8_t)(1u + g_audioSpeakerOut);
	// WB_CAP3: modes 20..25 + BM_XBSX/ext profiles
	p[260] = webusbCap3Bits();
	// p[261] (JS p[259]): bit 7 = valid, bits 0..3 = the bond slots in use, so the panel never has to guess the
	// paired slots from battery / RSSI leftovers (a moved or deleted pairing left them on its old slot)
	{
		uint8_t m = 0x80u;
		for (int s = 0; s < NSLOT; s++)
			if (g_slot[s].used)
				m |= (uint8_t)(1u << s);
		p[261] = m;
	}
	for (uint8_t et = 0; et < ET_COUNT; et++) {
		p[212 + et] = (uint8_t)(g_typeRumbleScale[et] / 2);
		for (uint8_t k = 0; k < HAP_COUNT; k++)
			p[216 + 4 * k + et] = g_typeHaptic[k][et];
		p[248 + et] = g_typeQamSelect[et];
	}
	// CRITICAL: usb_web.write() SPINS (`while (remain && _connected) yield();`) until the IN FIFO drains or the
	// panel disconnects. If the panel holds the WebUSB interface open but stops reading its IN endpoint -- a
	// backgrounded tab, or the host briefly not servicing transferIn under load -- the FIFO never empties and
	// that spin hangs loop() until the ~8s watchdog resets us (RESETREAS=watchdog/hang). This is the ONE
	// cross-task tud_ call the marshalling refactor left able to block loop() (HID goes through the drop-oldest
	// ring; this didn't). So DROP the blob whenever the FIFO can't take it whole -- a status panel missing an
	// occasional frame is invisible, and loop() can never stall here again. (Matches the closing-the-panel
	// "fix": that just flips _connected=false to break the same spin.)
	if (tud_vendor_write_available() >= sizeof p) {
		usb_web.write(p, sizeof p);
		usb_web.flush();
	}
}

// Switch Pro / HD rumble / shortcut settings frame (protocol v23, op 0x27):
//   [0xAE][len][ver=1][digital trigger click + 1][its point %][35 zero bytes, ex Switch Pro profiles][swDpadHaptics][storageState][hdPadScale/2]
//   [4 zero bytes, ex rumble presets + slot][swQamSelect][shortcutFlags][active Lizard profile (v30)]
//   [Lizard trackpad haptics, LZH_COUNT bytes (v30)][3 zero bytes, ex strength steps + slots]   (len = 55)
#define WB_SW_PAYLEN 55
static void webusbSendSwitchFrame()
{
	static uint8_t p[2 + WB_SW_PAYLEN];
	p[0] = 0xAE;
	p[1] = WB_SW_PAYLEN;
	p[2] = 1;
	// the Switch type's digital triggers: click + 1 (0 = firmware without them), percent
	p[3] = (uint8_t)(1u + g_swDigTrig[0]);
	p[4] = g_swDigTrig[1];
	memset(p + 5, 0, 35);
	p[40] = g_typeHaptic[HAP_DPAD][ET_SWITCH];
	p[41] = g_storageState;
	p[42] = (uint8_t)(g_hdPadScale / 2);
	memset(p + 43, 0, 4); // ex rumble presets + slot
	p[47] = g_typeQamSelect[ET_SWITCH];
	p[48] = g_shortcutFlags;
	// the status blob has no room left: this frame is read on every poll too, so a profile switched on the
	// controller in Lizard mode shows without asking
	p[49] = g_lizardActive;
	memcpy(p + 50, g_lizardHaptic, LZH_COUNT);
	memset(p + 50 + LZH_COUNT, 0,
	       7 - LZH_COUNT); // ex strength steps + slots
	// drop-on-full, same anti-hang rule as the status blob
	if (tud_vendor_write_available() >= sizeof p) {
		usb_web.write(p, sizeof p);
		usb_web.flush();
	}
}

// Bond export frame (panel "Export config to file"). One self-describing frame carrying all four bond slots so
// the browser can clone a puck onto another without re-pairing:
//   [0xA7][len][ver=1][usedMask][slot0 rec 24]...[slot3 rec 24]   (len = 2 + NSLOT*24 = 98)
// usedMask bit s = slot s bonded. The session RF address is NOT exported: each puck re-derives it from the bond
// UUID + its own FICR DEVICEID at boot, and the bonded controller relearns it from the E1 host beacon on every
// reconnect (rf_link.cpp) -- so the 24-byte record is the whole portable identity. 98+2 < transferIn(128) and
// < CFG_TUD_VENDOR_TX_BUFSIZE (256), so it sends whole in one drop-on-full write like the status blob.
#define WB_BOND_PAYLEN (2 + NSLOT * 24)
static bool webusbSendBondExport()
{
	if (!usb_web.connected())
		return true; // nobody to send it to: forget the request
	// static for the same reason as the status blob: keep the 100B frame off the 800B usbd-task stack.
	static uint8_t p[2 + WB_BOND_PAYLEN];
	p[0] = 0xA7;
	p[1] = WB_BOND_PAYLEN;
	p[2] = 1; // format version
	uint8_t mask = 0;
	for (int s = 0; s < NSLOT; s++) {
		if (g_slot[s].used)
			mask |= (uint8_t)(1u << s);
		memcpy(&p[4 + s * 24], g_slot[s].rec, 24);
	}
	p[3] = mask;
	// Same anti-hang rule as the status blob: never spin on a full FIFO. Unlike the blob, though, this frame is
	// asked for once, so the caller keeps the request pending and tries again next SOF instead of dropping it.
	if (tud_vendor_write_available() < sizeof p)
		return false;
	usb_web.write(p, sizeof p);
	usb_web.flush();
	return true;
}

// Stream the saved (pre-reset) flight-recorder trail to the panel as 0xA8 frames. Always compiled -- the
// recorder is not behind a diagnostic flag (field hangs happen on release builds too). Frame layout mirrors the 0xA6
// capture drain so the same drop-on-full discipline applies (a write only issues when the FIFO can take the
// whole frame -> usb_web.write() never spins -> loop() never stalls here):
//   header: [0xA8][29][T=2][count u16][total u16][loopPerSec u16][stallMs][curStage][usbdStk u16][loopStk u16]
//                        [heapUsed u32][pollsps u16][relayps u16][crc u8][norx u8][heal u16][ringF u16]
//   entry:  [0xA8][9][T=1][dtMs u32][evt][stage][arg u16]     (dtMs = ms before the last recorded crumb)
//   end:    [0xA8][1][T=0]
// The panel sends 0x10 with buf[1]=1 to (re)start (emits the header + rewinds the cursor), then 0x10 buf[1]=0
// repeatedly; each call streams a budgeted chunk and the final call appends the end frame.
#define WB_FLIGHT_HDR 29
// RAII boost: these drains run from loop() and push many usb_web.write()s per call -- each enters TinyUSB's
// dcd DMA claim window (the issue-72 livelock; see usb_tx.cpp), so the whole burst runs boosted.
struct TxBoostScope {
	TxBoostScope()
	{
		usbTxBoost();
	}
	~TxBoostScope()
	{
		usbTxUnboost();
	}
};
static void webusbDrainFlight(bool restart)
{
	if (!usb_web.connected())
		return;
	TxBoostScope boost;
	if (restart) {
		faultDiagFlightDrainReset();
		if (tud_vendor_write_available() >= 2 + WB_FLIGHT_HDR) {
			struct FaultFlightVitals v;
			bool have = faultDiagFlightVitals(&v);
			if (!have)
				memset(&v, 0, sizeof v);
			uint16_t cnt = faultDiagFlightCount();
			uint16_t tot = faultDiagFlightTotal();
			uint8_t f[2 + WB_FLIGHT_HDR];
			f[0] = 0xA8;
			f[1] = WB_FLIGHT_HDR;
			f[2] = 2; // header type
			f[3] = (uint8_t)cnt;
			f[4] = (uint8_t)(cnt >> 8);
			f[5] = (uint8_t)tot;
			f[6] = (uint8_t)(tot >> 8);
			f[7] = (uint8_t)v.loopPerSec;
			f[8] = (uint8_t)(v.loopPerSec >> 8);
			f[9] = v.stallMs;
			f[10] = v.curStage;
			f[11] = (uint8_t)v.usbdStkFree;
			f[12] = (uint8_t)(v.usbdStkFree >> 8);
			f[13] = (uint8_t)v.loopStkFree;
			f[14] = (uint8_t)(v.loopStkFree >> 8);
			f[15] = (uint8_t)v.heapUsed;
			f[16] = (uint8_t)(v.heapUsed >> 8);
			f[17] = (uint8_t)(v.heapUsed >> 16);
			f[18] = (uint8_t)(v.heapUsed >> 24);
			f[19] = (uint8_t)v.pollsps;
			f[20] = (uint8_t)(v.pollsps >> 8);
			f[21] = (uint8_t)v.relayps;
			f[22] = (uint8_t)(v.relayps >> 8);
			f[23] = (uint8_t)(v.crcps > 255 ? 255 : v.crcps);
			f[24] = (uint8_t)(v.norxps > 255 ? 255 : v.norxps);
			f[25] = (uint8_t)v.rfHeal;
			f[26] = (uint8_t)(v.rfHeal >> 8);
			f[27] = (uint8_t)v.ringFault;
			f[28] = (uint8_t)(v.ringFault >> 8);
			f[29] = (uint8_t)0; // reserved / pad to header len
			f[30] = (uint8_t)0;
			usb_web.write(f, sizeof f);
			usb_web.flush();
		}
	}
	uint32_t dt = 0;
	uint8_t evt = 0, stage = 0;
	uint16_t arg = 0;
	uint16_t budget = 64;
	bool done = false;
	while (budget--) {
		if (tud_vendor_write_available() < 2 + 9)
			break; // FIFO full -> resume on the panel's next 0x10 poll
		if (!faultDiagFlightPull(&dt, &evt, &stage, &arg)) {
			done = true;
			break;
		}
		uint8_t f[2 + 9];
		f[0] = 0xA8;
		f[1] = 9;
		f[2] = 1; // entry type
		f[3] = (uint8_t)dt;
		f[4] = (uint8_t)(dt >> 8);
		f[5] = (uint8_t)(dt >> 16);
		f[6] = (uint8_t)(dt >> 24);
		f[7] = evt;
		f[8] = stage;
		f[9] = (uint8_t)arg;
		f[10] = (uint8_t)(arg >> 8);
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
	if (done && tud_vendor_write_available() >= 3) {
		uint8_t e[3] = { 0xA8, 1, 0 };
		usb_web.write(e, 3);
		usb_web.flush();
	}
}

// Runs on the usbd task (registered via usbTxRegisterDrain -> tud_sof_cb). Sends the blob if loop() asked for
// one. Keeps every usb_web write/flush off the loop task so it can't block on the device event queue.
static volatile bool g_rfStatusRequest = false;
// Row page the next 0xAD frame carries, chosen by field 97's value
static volatile uint8_t g_rfStatusPage = 0;

// 0xAD v2: every candidate channel no longer fits one frame (the length is
// one byte, and the drop-on-full send needs the whole frame to fit the
// 256-byte vendor FIFO), so rows travel in pages:
//   [ver=2][flags][cur][target][startup][channelCount][journalWrites]
//   [ambientGen u16][journalSeq u32][rowStart][rowCount][rowCount x 9-byte rows]
//   [the v1 trailers, unchanged][enabled mask: 5 bytes LE][default mask: 5 bytes LE]
#define RF_STATUS_PAGE_ROWS 13u
#define RF_STATUS_TRAILER_BYTES (4u + 7u + 1u + 5u + 3u + 8u + 1u)

static bool webusbSendRfStatus()
{
	if (!usb_web.connected())
		return false;
	static RfRecoveryStatus status;
	rfRecoveryStatusSnapshot(&status);
	// Trailers after the rows, as in v1: 4 bytes legacy handoff telemetry +
	// 7 bytes journal-builder status + 1 byte ambient-survey progress + 5 bytes
	// automatic-handoff admission/retry diagnostics + 3 bytes ambient-survey
	// retry/failure diagnostics + 8 bytes full-width handoff elapsed time + 1
	// byte journal-clear pending.
	static uint8_t f[2 + 15 + RF_STATUS_PAGE_ROWS * 9 +
			 RF_STATUS_TRAILER_BYTES + 5 + 5];
	uint16_t rowStart = (uint16_t)(g_rfStatusPage * RF_STATUS_PAGE_ROWS);
	if (rowStart >= status.channelCount)
		rowStart = 0;
	uint8_t rowCount = (uint8_t)(status.channelCount - rowStart);
	if (rowCount > RF_STATUS_PAGE_ROWS)
		rowCount = RF_STATUS_PAGE_ROWS;
	const uint8_t len =
		(uint8_t)(15u + rowCount * 9u + RF_STATUS_TRAILER_BYTES + 10u);
	uint8_t *q = f + 2;
	f[0] = 0xAD;
	f[1] = len;
	*q++ = status.version;
	*q++ = status.flags;
	*q++ = status.currentChannel;
	*q++ = status.targetChannel;
	*q++ = status.startupChannel;
	*q++ = status.channelCount;
	*q++ = status.journalWrites;
	*q++ = (uint8_t)status.ambientGeneration;
	*q++ = (uint8_t)(status.ambientGeneration >> 8);
	*q++ = (uint8_t)status.journalSequence;
	*q++ = (uint8_t)(status.journalSequence >> 8);
	*q++ = (uint8_t)(status.journalSequence >> 16);
	*q++ = (uint8_t)(status.journalSequence >> 24);
	*q++ = (uint8_t)rowStart;
	*q++ = rowCount;
	for (uint16_t i = rowStart; i < rowStart + rowCount; i++) {
		const RfChannelStatusEntry &entry = status.channel[i];
		*q++ = entry.channel;
		*q++ = entry.ambientRssi;
		*q++ = entry.designation;
		*q++ = entry.worstPct;
		*q++ = entry.meanPct;
		*q++ = entry.confidence;
		*q++ = entry.trials;
		*q++ = entry.penalty;
		*q++ = entry.recentOrder;
	}
	*q++ = status.handoffPhase;
	const uint16_t legacyHandoffElapsedMs =
		status.handoffElapsedMs > 0xFFFFu ?
			0xFFFFu :
			(uint16_t)status.handoffElapsedMs;
	*q++ = (uint8_t)legacyHandoffElapsedMs;
	*q++ = (uint8_t)(legacyHandoffElapsedMs >> 8);
	*q++ = status.handoffOldChannel;
	*q++ = status.journalBuilderPhase;
	*q++ = status.journalBuilderIndex;
	*q++ = status.journalBuilderChannel;
	*q++ = status.journalBuilderProgress;
	*q++ = status.journalBuilderParticipantMask;
	*q++ = status.journalBuilderBestChannel;
	*q++ = status.journalBuilderFailure;
	*q++ = status.ambientSurveyChannel;
	*q++ = status.handoffWaitReason;
	*q++ = (uint8_t)status.handoffNeutralMs;
	*q++ = (uint8_t)(status.handoffNeutralMs >> 8);
	*q++ = status.recoveryCooldownSeconds;
	*q++ = status.recoveryFailedTarget;
	*q++ = status.ambientSurveyRetry;
	*q++ = status.ambientSurveyFailure;
	*q++ = status.ambientSurveyFailureChannel;
	for (uint8_t shift = 0; shift < 64u; shift += 8u)
		*q++ = (uint8_t)(status.handoffElapsedMs >> shift);
	*q++ = status.journalClearPending;
	for (uint8_t shift = 0; shift < 40u; shift += 8u)
		*q++ = (uint8_t)(status.channelMask >> shift);
	for (uint8_t shift = 0; shift < 40u; shift += 8u)
		*q++ = (uint8_t)(RF_CHANNEL_MASK_DEFAULT >> shift);
	const uint16_t frameLen = (uint16_t)(2u + len);
	if (tud_vendor_write_available() < frameLen)
		return false;
	usb_web.write(f, frameLen);
	usb_web.flush();
	return true;
}

// 0x2A <slot>: one controller's live motion sample, polled at ~25 Hz by the panel's 3D view (status v28) and
// written from the usbd task (webusbSofDrain) like the blob:
//   [0xAF][23][ver=1][slot][linkUp][ax ay az gx gy gz: s16 LE][qw qx qy qz: s16 LE Q15]
// The quaternion is all zero until the controller sends report 0x42 (0x45 carries none).
static void webusbSendMotion(uint8_t slot)
{
	const PuckInput &in = g_in[slot];
	const int16_t v[10] = { in.ax, in.ay, in.az, in.gx, in.gy,
				in.gz, in.qw, in.qx, in.qy, in.qz };
	static uint8_t f[2 + 23];
	f[0] = 0xAF;
	f[1] = 23;
	f[2] = 1;
	f[3] = slot;
	f[4] = (g_connReplyMs[slot] != 0 &&
		(millis() - g_connReplyMs[slot]) < RF_LINK_UP_MS);
	for (int i = 0; i < 10; i++) {
		f[5 + i * 2] = (uint8_t)v[i];
		f[6 + i * 2] = (uint8_t)((uint16_t)v[i] >> 8);
	}
	// drop-on-full, same anti-hang rule as the status blob (the panel just asks again)
	if (tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}

#if OPK_DIAG_PCM
// 0x35: grip PCM stream counters since boot (g_pcmDiag), written from the usbd task like the blob:
//   [0xB1][172][ver=1][made sent acked requeued lost evicted: u32 LE][0x44 events 0..15: u16 LE]
//   [polls/s: u16 LE][relays/s: u16 LE][Switch HD wave rate, kHz][reply delay buckets 0..15: u16 LE]
//   [corrupt replies: u16 LE][outcome[attempt 0..2][reply 0..4]: u16 LE, see PcmDiag]
//   [audio packets u32][audio alt u8][DualSense stream slots u8][left haptic level u16]
//   [queue delay buckets 0..7: u16][made-gap buckets 0..7: u16][ran dry: end, mid-stream, at start: u16]
static void webusbSendPcmDiag()
{
	static uint8_t f[2 + 204];
	uint8_t *p = f + 3;
	auto put = [&](uint32_t v, uint8_t n) {
		for (uint8_t i = 0; i < n; i++)
			*p++ = (uint8_t)(v >> (8 * i));
	};
	f[0] = 0xB1;
	f[1] = 204;
	f[2] = 1;
	// a snapshot, static like the frame: a stack copy put ~250 B on the usbd task's stack on every SOF
	static PcmDiag d;
	d = g_pcmDiag;
	const uint32_t c[6] = { d.made,	    d.sent, d.acked,
				d.requeued, d.lost, d.evicted };
	for (uint8_t i = 0; i < 6; i++)
		put(c[i], 4);
	for (uint8_t i = 0; i < 16; i++)
		put(d.events[i], 2);
	put(g_pollsps, 2);
	put(g_relayps, 2);
#ifdef OPK_HD_PCM_8K
	put(8, 1);
#else
	put(4, 1);
#endif
	for (uint8_t i = 0; i < 16; i++)
		put(d.replyUs[i], 2);
	put(d.crcBad, 2);
	for (uint8_t a = 0; a < 3; a++)
		for (uint8_t o = 0; o < 5; o++)
			put(d.outcome[a][o], 2);
	put(d.audioPkts, 4);
	put(d.audioAlt, 1);
	put(d.waveMask, 1);
	put(d.audioEnvL, 2);
	for (uint8_t i = 0; i < 8; i++)
		put(d.queueDelay[i], 2);
	for (uint8_t i = 0; i < 8; i++)
		put(d.madeGap[i], 2);
	put(d.dryEnd, 2);
	put(d.dryMid, 2);
	put(d.dryStart, 2);
	put((uint32_t)d.lateMin, 4);
	put((uint32_t)d.lateMax, 4);
	put((uint32_t)d.lateLast, 4);
	put((uint32_t)d.lateAtDry, 4);
	put(d.otherRelays, 4);
	put(d.flushSkip, 4);
	put(g_connPoll, 2);
	put(d.isoRecover, 2);
	put(d.audioLvlHap, 2);
	put(d.audioLvlSpk, 2);
	if (tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}
#endif

// All of a type's mapping profiles (see btnmapDump). False when the frame did not fit the TX FIFO (an unsolicited
// status blob can be in it), so the caller keeps the request and tries again on the next SOF: the panel waits
// for this frame to answer every profile op, and a dropped one leaves its page showing the old mapping.
static bool webusbSendMapDump(uint8_t et)
{
	if (!usb_web.connected())
		return true;
	static uint8_t f[2 + BM_DUMP_LEN];
	f[0] = 0xB0;
	f[1] = (uint8_t)btnmapDump(et, f + 2);
	if (!f[1])
		return true;
	if (tud_vendor_write_available() < 2u + f[1])
		return false;
	usb_web.write(f, (uint16_t)(2 + f[1]));
	usb_web.flush();
	return true;
}

// One kind's per-profile settings (profset.h), answering ops 0x48 / 0x49:
//   [0xBE][PROFSET_DUMP_LEN][ver=1][kind][PS_PROFILES][PSF_COUNT][active][records]
// False when the TX FIFO cannot take it yet, so the caller keeps the request (like the 0xB0 frame).
static bool webusbSendProfsetDump(uint8_t kind)
{
	if (!usb_web.connected())
		return true;
	static uint8_t f[2 + PROFSET_DUMP_LEN];
	f[0] = 0xBE;
	f[1] = (uint8_t)profsetDumpKind(kind, f + 2);
	if (!f[1])
		return true;
	if (tud_vendor_write_available() < 2u + f[1])
		return false;
	usb_web.write(f, (uint16_t)(2 + f[1]));
	usb_web.flush();
	return true;
}

// 0x37..0x39 (v31): the paddle profiles of every type (answers each of them), built from btnmap:
//   [0xB6][len][ver=1][BM_PROFILES][ET_COUNT][active x ET_COUNT][codes: et-major, profile, L4 R4 L5 R5]
// len = PAD_DUMP_LEN, so the frame is 2 + 55 = 57 B and fits the 512 B TX FIFO in one drop-on-full
// write like every other frame. False when the FIFO cannot take it yet, so the caller keeps the
// request and retries on the next SOF (a dropped frame would leave the panel showing the old
// profiles).
static bool webusbSendPaddleDump(void)
{
	if (!usb_web.connected())
		return true;
	static uint8_t f[2 + PAD_DUMP_LEN];
	f[0] = 0xB6;
	f[1] = (uint8_t)btnmapPaddleDump(f + 2);
	if (!f[1])
		return true;
	if (tud_vendor_write_available() < 2u + f[1])
		return false;
	usb_web.write(f, (uint16_t)(2 + f[1]));
	usb_web.flush();
	return true;
}

// 0x41: Joy-Con 2 status detail (v31), written from the usbd task (webusbSofDrain) like the blob:
//   [0xBA][9][the 9 bytes jc2UsbStatusFrame fills]
// jc2UsbStatusFrame() is weak until the mode-14 port lands; the fallback returns false and no frame
// is sent (the panel only sends 0x41 when WB_CAP2 bit0 advertises JC2). Drop-on-full like the blob.
static void webusbSendJc2Status(void)
{
	static uint8_t f[2 + 9];
	if (!jc2UsbStatusFrame(f + 2))
		return;
	f[0] = 0xBA;
	f[1] = 9;
	if (tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}

// 0x43: hitch/connection-quality detail (v31), written from the usbd task like the blob:
//   [0xBB][len][the hitchQualitySnapshot body (linkStatsBuildFrame: policy state, per-slot stutter/
//   freeze/delivery numbers and the channel-move log)]
// The panel re-requests whenever the blob's p[258] move marker changes. Drop-on-full like the blob.
static void webusbSendHitchQuality(void)
{
	static uint8_t f[2 + LS_FRAME_LEN];
	size_t n = hitchQualitySnapshot(f + 2, sizeof f - 2);
	if (!n)
		return;
	f[0] = 0xBB;
	f[1] = (uint8_t)n;
	if (tud_vendor_write_available() >= 2u + n) {
		usb_web.write(f, (uint16_t)(2u + n));
		usb_web.flush();
	}
}

// 0x45: advanced-settings readback, written from the usbd task like the blob (drop-on-full):
//   [0xBC][16][ver=1][gyro gate x4 (per type, GYRO_*)][damp groups][damp %][damp hold]
//   [lizard gyro flags][dots][sens][mix][dz][prec][hitch moves 0/1][host setting HOSTSET_*]
//   [wake modifier][wake key]
// Every value is the one the matching 0x02 field (170..188) writes. The two wake bytes were appended with ver
// still 1: a panel that reads 16 bytes ignores them, a newer one finds them when the length is 18. The two
// stick deadzone bytes (fields 187/188) followed the same way, length 20, and the outer deadzones (fields
// 232/233), length 22.
#define ADV_FRAME_LEN 22
static void webusbSendAdvanced(void)
{
	static uint8_t f[2 + ADV_FRAME_LEN];
	uint8_t *p = f + 2;
	p[0] = 1;
	for (int et = 0; et < ET_COUNT; et++)
		p[1 + et] = g_gyroGateCfg[et];
	p[5] = g_gyroDampBtns;
	p[6] = g_gyroDampPct;
	p[7] = g_gyroDampHold;
	p[8] = g_lzGyroFlags;
	p[9] = g_lzGyroDots;
	p[10] = g_lzGyroSens;
	p[11] = g_lzGyroMix;
	p[12] = g_lzGyroDz;
	p[13] = g_lzGyroPrec;
	p[14] = g_hitchEnable;
	p[15] = (uint8_t)((kbmFwHostByte() >> 2) & 0x03u);
	p[16] = g_wakeMod;
	p[17] = g_wakeKey;
	p[18] = g_stickDz[0];
	p[19] = g_stickDz[1];
	p[20] = g_stickDzOuter[0];
	p[21] = g_stickDzOuter[1];
	f[0] = 0xBC;
	f[1] = ADV_FRAME_LEN;
	if (tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}

// 0xBD: Joy-Con 2 mode's own settings, written from the usbd task like the blob (drop-on-full):
//   [0xBD][2 + J2_COUNT][1 (version)][J2_COUNT][g_jc2Set in J2_* order]
static void webusbSendJc2Settings(void)
{
	static uint8_t f[4 + J2_COUNT];
	f[0] = 0xBD;
	f[1] = 2 + J2_COUNT;
	f[2] = 1;
	f[3] = J2_COUNT;
	memcpy(f + 4, g_jc2Set, J2_COUNT);
	if (tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}

// ---- binds frames (v31, written from the usbd task in webusbSofDrain, drop-on-full like the blob) ----
//   0xB2 <2+n> <idx> <total> <n data>   binds blob chunk (answers op 0x3B)
//   0xB3 3 <op> <ok 1/0> <profile>     ack for ops 0x3D / 0x3E / 0x3F
//   0xB9 25 <bindsLiveBody>            live state (answers op 0x3C [slot|0xFF])
//   0xB8 <len> <body>                  diagnostics (answers op 0x3C 0xFE)
static void webusbSendBindsChunk(uint8_t idx)
{
	static uint8_t f[4 + BINDS_CHUNK];
	uint8_t n = bindsFwReadChunk(idx, f + 4);
	if (!n || !usb_web.connected() || tud_vendor_write_available() < 4u + n)
		return;
	f[0] = 0xB2;
	f[1] = (uint8_t)(2 + n);
	f[2] = idx;
	f[3] = BINDS_CHUNKS;
	usb_web.write(f, (uint16_t)(4 + n));
	usb_web.flush();
}

static void webusbSendBindsAck(void)
{
	uint8_t f[5] = { 0xB3, 3, g_bindsAckOp, g_bindsAckOk, g_bindsAckLast };
	if (usb_web.connected() && tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}

static void webusbSendBindsLive(uint8_t slot)
{
	static uint8_t f[2 + 25];
	if (!bindsFwLiveFrame(slot, f))
		return;
	if (usb_web.connected() && tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}

static void webusbSendBindsDiag(void)
{
	static uint8_t f[64];
	size_t n = bindsFwDiagFrame(f, sizeof f);
	if (!n || !usb_web.connected() || tud_vendor_write_available() < n)
		return;
	usb_web.write(f, (uint16_t)n);
	usb_web.flush();
}

// Before a firmware update (DFU entry, or the reboot that applies a WebUSB-staged image): pending saves written,
// the settings journal written back to LittleFS and its pages left erased (settings_journal.h). The journal window
// is outside every update path anyway; this leaves the update starting from LittleFS alone, so even firmware
// without the journal (a downgrade) finds every setting.
static void settingsPrepareUpdate()
{
	btnmapFlush();
	cfgSaveFlush();
	(void)sjPrepareUpdate();
}

static void webusbSofDrain(void)
{
	// If loop() has stopped beating, it's wedged -- keep pushing the blob (which carries the live stuck stage)
	// so the panel shows WHERE it hung during the ~8s before the watchdog fires. This runs on the SOF IRQ, so
	// it works even though loop() is dead. drop-on-full in webusbSendBlob keeps it from ever blocking.
	if (faultDiagStallMs() > 300)
		g_blobRequest = true;
	// firmware-update ack first: the panel is blocked on it (ping-pong), and it must never be dropped --
	// retry every SOF until the FIFO has room.
	if (g_fwupAckPend && tud_vendor_write_available() >= 7) {
		uint8_t f[7] = { 0xAB,
				 5,
				 g_fwupAckStatus,
				 (uint8_t)(g_fwupAckOff),
				 (uint8_t)(g_fwupAckOff >> 8),
				 (uint8_t)(g_fwupAckOff >> 16),
				 (uint8_t)(g_fwupAckOff >> 24) };
		usb_web.write(f, sizeof f);
		usb_web.flush();
		g_fwupAckPend = false;
	}
	if (g_blobRequest) {
		g_blobRequest = false;
		webusbSendBlob();
	}
	if (g_bondExportRequest && webusbSendBondExport())
		g_bondExportRequest = false;
	if (g_swFrameRequest) {
		g_swFrameRequest = false;
		webusbSendSwitchFrame();
	}
	if (g_motionSlot != 0xFF) {
		webusbSendMotion(g_motionSlot);
		g_motionSlot = 0xFF;
	}
#if OPK_DIAG_PCM
	if (g_pcmDiagRequest) {
		g_pcmDiagRequest = false;
		webusbSendPcmDiag();
	}
#endif
	if (g_mapDumpType != 0xFF) {
		const uint8_t et = g_mapDumpType;
		if (webusbSendMapDump(et) && g_mapDumpType == et)
			g_mapDumpType = 0xFF;
	}
	if (g_profsetDumpKind != 0xFF) {
		const uint8_t k = g_profsetDumpKind;
		if (webusbSendProfsetDump(k) && g_profsetDumpKind == k)
			g_profsetDumpKind = 0xFF;
	}
	if (g_jc2StatusRequest) {
		g_jc2StatusRequest = false;
		webusbSendJc2Status();
	}
	if (g_hitchQRequest) {
		g_hitchQRequest = false;
		webusbSendHitchQuality();
	}
	if (g_advRequest) {
		g_advRequest = false;
		webusbSendAdvanced();
	}
	if (g_jc2SetRequest) {
		g_jc2SetRequest = false;
		webusbSendJc2Settings();
	}
	if (g_paddleDumpRequest && webusbSendPaddleDump())
		g_paddleDumpRequest = false;
	if (g_bindsChunkPend != 0xFF) {
		const uint8_t idx = g_bindsChunkPend;
		g_bindsChunkPend = 0xFF;
		webusbSendBindsChunk(idx);
	}
	if (g_bindsLivePend != 0xFF) {
		const uint8_t slot = g_bindsLivePend;
		g_bindsLivePend = 0xFF;
		if (slot == 0xFE)
			webusbSendBindsDiag();
		else
			webusbSendBindsLive(slot);
	}
	if (g_bindsAckPend) {
		g_bindsAckPend = false;
		webusbSendBindsAck();
	}
	if (g_rfStatusRequest && webusbSendRfStatus())
		g_rfStatusRequest = false;
}
// ---- live wedge reporter (0xA9) --------------------------------------------------------------------------
// THE one channel that survives a loop() wedge on boards that wipe .noinit/GPREGRET across the watchdog reset
// (Teyleten): tud_sof_cb runs on the usbd task, which is HIGHER priority than the loop() task, so the USB
// stack keeps dispatching it even while loop() is wedged (spinning or blocked) -- as long as interrupts aren't
// hard-masked (PRIMASK). When loop() has been stuck a while, emit a tiny frame carrying the stuck loop stage so
// the panel can log WHERE it hung, live, during the ~8s before the watchdog fires. Zero traffic when healthy
// (returns immediately unless stalled); rate-limited; drop-on-full so it never spins the usbd task.
//   frame: [0xA9][3][stuck stage][stallMs lo][stallMs hi]
extern "C" void tud_sof_cb(uint32_t frame_count)
{
	(void)frame_count;
	uint32_t stall = faultDiagStallMs();
	if (stall <
	    1000) // loop() healthy -> nothing to report (the common case: near-zero overhead)
		return;
	static uint32_t lastMs = 0;
	uint32_t now = millis();
	if ((uint32_t)(now - lastMs) < 200) // ~5 Hz cap
		return;
	lastMs = now;
	if (!usb_web.connected())
		return;
	uint8_t f[2 + 3];
	f[0] = 0xA9;
	f[1] = 3;
	f[2] = faultDiagCurStage();
	uint16_t s = (stall > 0xFFFFu) ? 0xFFFFu : (uint16_t)stall;
	f[3] = (uint8_t)s;
	f[4] = (uint8_t)(s >> 8);
	if (tud_vendor_write_available() >= sizeof f) {
		usb_web.write(f, sizeof f);
		usb_web.flush();
	}
}

// Register the SOF drain. Call once from setup() (harmless even if WebUSB isn't enumerated -- webusbSendBlob
// no-ops while disconnected, and g_blobRequest is only ever set by panel traffic, which needs a connection).
void webusbInit(void)
{
	usbTxRegisterDrain(webusbSofDrain);
	// Enable SOF-callback dispatch so tud_sof_cb() above fires -- our only live view into a loop() wedge on
	// boards whose bootloader wipes retained RAM. Cheap: the callback no-ops unless loop() is already stalled.
	tud_sof_cb_enable(true);
}

// Send the whole lizard binding table as one 0xAA frame so the panel can edit it:
//   [0xAA][count][ per binding (16B): outType, outData[0..6], trigMask LE(4), holdMask LE(4) ]
// Total = 2 + count*16 (max 2 + 32*16 = 514). The panel reads byte[1]=count and accumulates
// transferIn packets until it has the full frame.
static uint64_t webusbLizardMaskFromLegacy(uint32_t m)
{
	uint64_t out = (uint64_t)(m & 0x0FFFFFFFu);
	if (m & 0x10000000u)
		out |= LZ_BTN_LSTICK_RT;
	if (m & 0x20000000u)
		out |= LZ_BTN_LSTICK_LF;
	if (m & 0x40000000u)
		out |= LZ_BTN_LSTICK_DN;
	if (m & 0x80000000u)
		out |= LZ_BTN_LSTICK_UP;
	return out;
}

static uint32_t webusbLizardMaskToLegacy(uint64_t m)
{
	uint32_t out = (uint32_t)(m & 0x0FFFFFFFu);
	if (m & LZ_BTN_LSTICK_RT)
		out |= 0x10000000u;
	if (m & LZ_BTN_LSTICK_LF)
		out |= 0x20000000u;
	if (m & LZ_BTN_LSTICK_DN)
		out |= 0x40000000u;
	if (m & LZ_BTN_LSTICK_UP)
		out |= 0x80000000u;
	return out;
}

// The lizard map the panel edits (status v28): the Lizard profile chosen with op 0x34 (v30), else the active
// one, which is what a panel without profiles edits. When that is the profile Lizard mode is running, it is the
// live g_lizardMap. Otherwise (another profile, or another mode, where g_lizardMap keeps the built-in defaults
// for Steam-mode seamless lizard) the editor works on a copy of the SAVED map, read from flash when the profile
// it holds changes; saving it never touches the live map. The profile ops use the copy as scratch and drop it.
static LizardMap s_lizardEdit;
static uint8_t s_lizardEditFor = 0xFF;
static uint8_t s_lizardEditProfile = 0xFF;
static uint8_t webusbLizardProfile()
{
	return s_lizardEditProfile < LZ_PROFILES ? s_lizardEditProfile :
						   g_lizardActive;
}
static LizardMap &webusbLizardMap()
{
	const uint8_t p = webusbLizardProfile();
	if (g_usbMode == MODE_LIZARD && p == g_lizardActive)
		return g_lizardMap;
	if (s_lizardEditFor != p) {
		loadLizardProfile(p, s_lizardEdit);
		s_lizardEditFor = p;
	}
	return s_lizardEdit;
}

static void webusbSendLizard()
{
	if (!usb_web.connected())
		return;
	const LizardMap &m = webusbLizardMap();
	uint8_t count = m.count;
	if (count > LZ_MAX_BINDINGS)
		count = LZ_MAX_BINDINGS;
	// static (not stack): 514 B is large for the USB task stack, and webusbPoll is single-threaded.
	static uint8_t f[2 + LZ_MAX_BINDINGS * 16];
	// 0xAA, NOT 0xA7/0xA8: main claimed 0xA7 (bond export) and 0xA8 (flight recorder), plus 0xA9 (wedge
	// reporter) and 0xAB (fwup ack) -- 0xAA is the free device->host marker for the lizard map.
	f[0] = 0xAA;
	f[1] = count;
	for (uint8_t i = 0; i < count; i++) {
		const LizardBinding &b = m.bindings[i];
		uint8_t *q = &f[2 + i * 16];
		q[0] = b.outType;
		for (int k = 0; k < 7; k++)
			q[1 + k] = b.outData[k];
		uint32_t trig = webusbLizardMaskToLegacy(b.trigMask);
		uint32_t hold = webusbLizardMaskToLegacy(b.holdMask);
		q[8] = (uint8_t)trig;
		q[9] = (uint8_t)(trig >> 8);
		q[10] = (uint8_t)(trig >> 16);
		q[11] = (uint8_t)(trig >> 24);
		q[12] = (uint8_t)hold;
		q[13] = (uint8_t)(hold >> 8);
		q[14] = (uint8_t)(hold >> 16);
		q[15] = (uint8_t)(hold >> 24);
	}
	usb_web.write(f, (uint16_t)(2 + count * 16));
	usb_web.flush();
}

static void webusbSendLizardV2()
{
	if (!usb_web.connected())
		return;
	const LizardMap &m = webusbLizardMap();
	uint8_t count = m.count;
	if (count > LZ_MAX_BINDINGS)
		count = LZ_MAX_BINDINGS;
	static uint8_t f[2 + LZ_MAX_BINDINGS * 24];
	f[0] = 0xAA;
	f[1] = count;
	for (uint8_t i = 0; i < count; i++) {
		const LizardBinding &b = m.bindings[i];
		uint8_t *q = &f[2 + i * 24];
		q[0] = b.outType;
		for (int k = 0; k < 7; k++)
			q[1 + k] = b.outData[k];
		for (int k = 0; k < 8; k++) {
			q[8 + k] = (uint8_t)(b.trigMask >> (k * 8));
			q[16 + k] = (uint8_t)(b.holdMask >> (k * 8));
		}
	}
	usb_web.write(f, (uint16_t)(2 + count * 24));
	usb_web.flush();
}
#if OPK_DIAG_CAPTURE
// Stream the capture ring (haptics / relayed host commands) to the panel as 0xA6 frames. Frame formats:
//   entry: [0xA6][L][T=1][age u32 LE][slot][rid][n][bytes n]   (L = 8 + n)
//   end:   [0xA6][1][T=0]
static void webusbCapFrame(uint32_t ms, uint8_t slot, uint8_t rid, uint8_t nb,
			   const uint8_t *b)
{
	if (nb > 16)
		nb = 16;
	uint8_t f[2 + 9 + 16];
	uint8_t L = (uint8_t)(8 + nb);
	f[0] = 0xA6;
	f[1] = L;
	f[2] = 1;
	f[3] = (uint8_t)ms;
	f[4] = (uint8_t)(ms >> 8);
	f[5] = (uint8_t)(ms >> 16);
	f[6] = (uint8_t)(ms >> 24); // absolute log time
	f[7] = slot;
	f[8] = rid;
	f[9] = nb;
	memcpy(f + 10, b, nb);
	usb_web.write(f, (uint16_t)(2 + L));
	usb_web.flush();
}
static void webusbCapEnd()
{
	uint8_t e[3] = { 0xA6, 1, 0 };
	usb_web.write(e, 3);
	usb_web.flush();
}
// 0x06: drain entries since the last drain (or since the 0x05 start/rewind). The panel polls this on a
// timer and accumulates, so a dump-from-boot of the whole ring streams over many polls without blocking the
// loop. A per-call budget bounds how long one poll spends here.
static void webusbDrainCapture()
{
	if (!usb_web.connected())
		return;
	TxBoostScope
		boost; // capture streams at flood rate through the same dcd DMA window
	uint32_t ms = 0;
	uint8_t slot = 0, rid = 0, nb = 0, b[16];
	uint16_t budget = 128;
	// Same anti-hang rule as the blob: webusbCapFrame's usb_web.write() spins until the FIFO drains, so stop
	// pulling the moment the FIFO can't hold a max-size frame (2+9+16=27 B) -- the panel resumes the drain on
	// its next 0x06 poll. Never let a backed-up panel hang loop() here.
	while (budget-- && tud_vendor_write_available() >= 27 &&
	       hapLogPull(&ms, &slot, &rid, &nb, b))
		webusbCapFrame(ms, slot, rid, nb, b);
	if (tud_vendor_write_available() >= 3)
		webusbCapEnd();
}
#endif // OPK_DIAG_CAPTURE
void webusbPoll()
{
	// 160 B holds the largest command: a firmware-update data chunk 0x21 = [op][off u32][len][<=128 data]
	// = 134 B (spans USB-FS packets; the byte-wise accumulation below reassembles it). Next-largest are the
	// 0x0D bond-slot write (27 B) and the 0x12 lizard set-binding (18 B); everything else is <= 9 B.
	static uint8_t buf[160];
	static uint8_t n = 0;
	while (usb_web.available()) {
		int c = usb_web.read();
		if (c < 0)
			break;
		if (n < sizeof buf)
			buf[n++] = (uint8_t)c;
		// process complete commands from the front of buf
		for (;;) {
			if (n == 0)
				break;
			uint8_t op = buf[0];
			// 0x16 = test rumble (v21), 0x17..0x1A = lizard v2 (v21), 0x27 = Switch Pro/shortcut frame
			// request (v23), 0x28 = save shortcut settings (v23), 0x29 = IMU on (v28), 0x2A = motion sample
			// (v28), 0x2B = RF channel set (v29), 0x2C..0x34 = mapping profiles (v30), 0x35 = PCM counters,
			// 0x36 = HD pan test, 0x37..0x44 = the v31 consolidated range (0x37..0x39 paddle
			// profiles, 0x3B..0x3F binds, 0x40/0x41 JC2, 0x43/0x44 hitch quality implemented,
			// the rest reserved no-ops, see docs/PROTOCOL.md section 10.2), 0x45 = advanced
			// settings readback (frame 0xBC), 0x46/0x47 Joy-Con 2 settings, 0x48..0x4A per-profile settings and
			// binds, 0x4B the profile-switch modifier. WB_OP_LAST must cover every opcode: one past it is dropped
			// as garbage and its ARGUMENT bytes then parse as commands (a kind byte of 3 became op 0x03, a mode
			// switch; tests/webusb_ops checks this).
			// resync: drop one byte
			if ((op < 0x01 || op > 0x1A) &&
			    (op < 0x20 || op > WB_OP_LAST)) {
				memmove(buf, buf + 1, --n);
				continue;
			}
			// 0x21 (fwup data) carries its own length at [5]; sanity-gate it BEFORE trusting it as a
			// command length so a corrupt byte can only cost a one-byte resync, never a stuck parser.
			if (op == 0x21 && n >= 6) {
				uint8_t dl = buf[5];
				if (dl == 0 || dl > 128 || (dl & 3)) {
					memmove(buf, buf + 1, --n);
					continue;
				}
			}
			// 0x3D (binds chunk stage) carries its length at [2]; same one-byte-resync gate as 0x21.
			if (op == 0x3D && n >= 3) {
				uint8_t dl = buf[2];
				if (dl == 0 || dl > BINDS_CHUNK) {
					memmove(buf, buf + 1, --n);
					continue;
				}
			}
			// Command length (fixed per opcode). 0x0D = write-one-bond-slot (27 B); 0x12 = set-one-lizard-
			// binding (18 B); 0x05/0x0E/0x0F/0x10/0x13 carry one value byte; 0x02 a field+value; 0x0A a
			// 3-byte magic. Firmware update: 0x20 begin [size u32][crc32 u32], 0x21 data (6 B header +
			// payload), 0x22/0x23/0x24 bare. 0x2B = RF channel set [mask: 5 bytes LE]. 0x40 (v31) carries
			// one command byte. (0x11/0x14/0x15 are bare lizard opcodes -> default 1, as are the bare
			// v31 ops 0x37/0x3A/0x3E/0x41/0x43/0x44.) Every v31 op takes its DOCUMENTED length
			// (PROTOCOL 10.2) so argument bytes are always consumed with their op, never parsed
			// as live commands (audit #2, finding 2): 0x38 paddle replace 7 B, 0x39 paddle
			// activate 3 B, 0x3B/0x3C/0x3F binds 2 B, 0x3D var (3 + [2]), 0x42 wake 3 B.
			// 0x38/0x39 (paddle profiles) and 0x3B..0x3F (binds) are implemented; the rest stay
			// no-ops until their port lands.
			uint8_t need =
				(op == 0x0D) ? 27 :
				(op == 0x12) ? 18 :
				(op == 0x18) ? 26 :
				(op == 0x02) ? 3 :
				(op == 0x03 || op == 0x05 || op == 0x0E ||
				 op == 0x0F || op == 0x10 || op == 0x13 ||
				 op == 0x2A || op == 0x3B || op == 0x3C ||
				 op == 0x3F || op == 0x40 || op == 0x48 ||
				 op == 0x4A) ?
					       2 :
				(op == 0x0A)		   ? 4 :
				(op == 0x25)		   ? 5 :
				(op == 0x20)		   ? 9 :
				(op == 0x2B)		   ? 6 :
				(op == 0x2C || op == 0x34) ? 2 :
				(op == 0x2D || op == 0x31 || op == 0x33 ||
				 op == 0x49) ?
							     5 :
				(op == 0x2E || op == 0x2F || op == 0x30) ? 3 :
				(op == 0x4B)				 ? 4 :
				(op == 0x32)				 ? 4 :
				(op == 0x39 || op == 0x42 || op == 0x46) ? 3 :
				(op == 0x38)				 ? 7 :
				(op == 0x21) ? (uint8_t)(6 + (n >= 6 ? buf[5] :
								       0)) :
				(op == 0x3D) ? (uint8_t)(3 + (n >= 3 ? buf[2] :
								       0)) :
					       1;
			if (n < need)
				break; // wait for more bytes
			if (boardCommand(op)) {
				memmove(buf, buf + need, n - need);
				n -= need;
				continue;
			}
			if (op == 0x01) {
				g_blobRequest =
					true; // sent from the usbd task (webusbSofDrain)
			}
			// 0x09: export all bond slots (clone backup). One 0xA7 frame, sent from the usbd task.
			else if (op == 0x09) {
				g_bondExportRequest = true;
			}
			// 0x27: Switch Pro profiles / HD rumble / shortcut settings (one 0xAE frame, v23)
			else if (op == 0x27) {
				g_swFrameRequest = true;
			}
			// 0x0F: stability test on/off. Puck->controller haptics do NOT reset the controller's own
			// user-input idle auto-off (we already poll it every 4ms without keeping it awake), so instead
			// signal host-awake: enable the E7 announce (0xE7 00 00 = host-awake vs 00 01 = suspended, per
			// the RE) so the controller is told the host is active and (hopefully) doesn't power-save. The
			// 10s buzz stays -- it also exercises the haptic-relay path that correlates with the hang.
			else if (op == 0x0F) {
				g_stabTest = (buf[1] != 0);
				g_e7b = 0; // byte2=0 => host-awake
				g_e7announce = g_stabTest;
			}
			// 0x10: stream the saved flight-recorder trail (0xA8 frames). buf[1]=1 restarts (header + rewind),
			// buf[1]=0 continues the drain. Drained straight from loop context like the 0x06 capture drain --
			// webusbDrainFlight is drop-on-full so it never blocks. Always available (the recorder has no flag).
			else if (op == 0x10) {
				webusbDrainFlight(buf[1] != 0);
			}
#if OPK_DIAG_CAPTURE

			// rewind drain: buf[1]=1 from boot (whole ring), 0 from now
			else if (op == 0x05) {
				hapLogResetDrain(buf[1] != 0);
			} else if (op == 0x06) {
				webusbDrainCapture();
			} // drain entries since the rewind (panel polls this)
#endif

			// clear a stuck/latched haptic buzz on the controller
			else if (op == 0x07) {
				hapticReinit();
			}

			else if (op == 0x28) {
				saveCfgSoon();
				g_blobRequest = true;
			} else if (op == 0x16) {
				hapticTestRumble();
			} else if (op == 0x29) {
				hapticImuOn();
			} else if (op == 0x2A) {
				g_motionSlot = buf[1] < NSLOT ? buf[1] : 0;
#if OPK_DIAG_PCM
			} else if (op == 0x35) {
				g_pcmDiagRequest = true;
#endif
			} else if (op == 0x36) {
				hapticTestHdPan();
			}

			// 0x40 <cmd> (v31): Joy-Con 2 pairing command -- 1 = start pairing, 2 = grip pulse.
			// Only mode 14: the trigger starts the SoftDevice, parks the watchdog at priority 2
			// and can clear Joy-Con 2 bonds -- in any other mode the 2.4 GHz link task would keep
			// driving the radio alongside Bluetooth (audit #2, finding 1). Ack with a status blob
			// so a read-after-write host keeps the OUT pipe flowing.
			else if (op == 0x40) {
				if (modeIsNs2Ble(g_usbMode))
					jc2UsbPairingTrigger(buf[1]);
				g_blobRequest = true;
				// 0x41 (v31): JC2 status detail request -- one 0xBA frame, sent from the
				// usbd task. Same mode gate: the frame only exists in mode 14.
			} else if (op == 0x41) {
				if (modeIsNs2Ble(g_usbMode))
					g_jc2StatusRequest = true;
				// 0x43 (v31): hitch/connection-quality detail request -- one 0xBB frame from the
				// usbd task. The panel polls it after every blob whose p[258] move marker changed.
			} else if (op == 0x43) {
				g_hitchQRequest = true;
				// 0x44 (v31): reset the quality counters and the move log (the panel's Reset
				// button); ack with a status blob so a read-after-write host keeps flowing.
			} else if (op == 0x44) {
				hitchStatsReset();
				g_blobRequest = true;
				// 0x45: advanced-settings readback -- one 0xBC frame from the usbd task.
			} else if (op == 0x45) {
				g_advRequest = true;
				// 0x46 [field][value]: set one of Joy-Con 2 mode's own settings, named by the Switch
				// type's field for it (config.h g_jc2SetField); 0x47: read them. Both answer one 0xBD
				// frame, so a refused value reads back unchanged.
			} else if (op == 0x46 || op == 0x47) {
				if (op == 0x46 && jc2SetField(buf[1], buf[2]))
					saveCfgSoon();
				g_jc2SetRequest = true;
				// 0x48 <kind>: one kind's per-profile settings -> one 0xBE frame. 0x49 <kind> <profile>
				// <field> <value>: set one (PSF_*); answered with the same frame, so a refused value reads
				// back unchanged. 0x4A <profile|0xFF>: the binds profile ops 0x3B / 0x3D / 0x3E address
				// from now on (0xFF = the live view, as before) -> 0xB3 ack.
			} else if (op == 0x48 || op == 0x49) {
				// the records take the settings in force here, on the loop task: the frame is built on
				// the usbd task, whose 800 B stack has no room for the capture
				if (op == 0x49)
					profsetSetField(buf[1], buf[2], buf[3],
							buf[4]);
				else
					profsetCapture();
				g_profsetDumpKind = buf[1];
			} else if (op == 0x4A) {
				bindsPostAck(op, bindsFwSelectXfer(buf[1]));
			}
			// 0x37..0x39 (v31): caden's paddle-profile ops on the consolidated profiles
			// (btnmap.bin). 0x37: dump. 0x38 [et][prof][L4][R4][L5][R5]: replace the
			// profile's four paddle codes (legacy view codes, 0..REMAP_CODE_MAX).
			// 0x39 [et][prof]: make it active. Every op is answered with a fresh 0xB6
			// frame from the usbd task, so a refused one reads as unchanged. 0x3A stays
			// reserved: the link-quality snapshot it would carry already lives at
			// 0x43/0x44 (frame 0xBB).
			else if (op == 0x37 || op == 0x38 || op == 0x39) {
				if (op == 0x38)
					btnmapSetPaddles(buf[1], buf[2],
							 buf + 3);
				else if (op == 0x39 &&
					 btnmapSelect(buf[1], buf[2]) &&
					 buf[1] == g_etype)
					applyActiveType();
				if (op == 0x37 || buf[1] < ET_COUNT)
					g_paddleDumpRequest = true;
			}

			// ---- binds (binds.h / binds_fw.h, v31) ----
			// 0x3B <idx>: read blob chunk idx -> one 0xB2 frame (sent from the usbd task). 0x3C
			// <slot|0xFF>: live state -> one 0xB9 frame (0xFE -> the 0xB8 diagnostics frame instead).
			// 0x3D <idx> <len> <data>: stage one blob chunk (idx 0 restarts staging). 0x3E: validate +
			// apply + persist the staged blob. 0x3F <profile>: activate the mapping profile of the
			// running type (+ confirm buzz). 0x3D/0x3E/0x3F are acked with a 0xB3 frame.
			else if (op == 0x3B) {
				g_bindsChunkPend = buf[1];
			} else if (op == 0x3C) {
				g_bindsLivePend = buf[1];
			} else if (op == 0x3D) {
				bindsPostAck(op,
					     bindsFwStageChunk(buf[1], buf + 3,
							       buf[2]));
			} else if (op == 0x3E) {
				const bool ok = bindsFwStageCommit();
				bindsPostAck(op, ok);
				if (ok)
					g_blobRequest = true;
			} else if (op == 0x3F) {
				const bool ok = bindsFwActivateProfile(buf[1]);
				bindsPostAck(op, ok);
				g_blobRequest = true;
			}

			// Enabled RF recovery channels (bit i = channel 4 + 2 * i). The 0xAD reply carries the
			// mask actually in force, so a refused write (empty, out of range, Builder running)
			// shows as unchanged.
			else if (op == 0x2B) {
				uint64_t mask = 0;
				for (uint8_t i = 0; i < 5u; i++)
					mask |= (uint64_t)buf[1 + i]
						<< (8u * i);
				if (mask != g_rfChannelMask &&
				    rfRecoverySetChannelMask(mask))
					saveCfgSoon();
				g_rfStatusPage = 0;
				g_rfStatusRequest = true;
			}

			// Mapping profiles (v30), all addressed by <type> then <profile> (0..2). 0x2C <type>: dump;
			// 0x2D <type> <profile> <source> <target>: set one entry; 0x2E <type> <profile>: the Nintendo
			// layout; 0x2F: reset to the type's defaults; 0x30: make it the active one; 0x31 <type> <profile>
			// <pad> <value>: trackpad -> stick; 0x32 <type> <from> <to>: copy; 0x33 <type> <enabled> <prev>
			// <next>: the profile-switch gesture, which is puck-wide (type only addresses the reply). Type
			// BM_LIZARD (4) is the Lizard profiles: dump, reset, select and copy only, their bindings go through
			// the lizard ops, and 0x34 <profile> chooses the profile those edit. Every op is answered with the
			// type's 0xB0 frame, so a refused one reads as unchanged.
			else if (op >= 0x2C && op <= 0x34) {
				const uint8_t et = op == 0x34 ? BM_LIZARD :
								buf[1];
				const bool lz = et == BM_LIZARD;
				bool ok = false;
				switch (op) {
				case 0x2C:
					ok = et <= BM_GC;
					break;
				case 0x2D:
					ok = btnmapSetEntry(et, buf[2], buf[3],
							    buf[4]);
					break;
				case 0x2E:
					ok = btnmapToggleNintendo(et, buf[2]);
					break;
				case 0x2F:
					ok = lz ? btnmapLizardReset(
							  buf[2],
							  s_lizardEdit) :
						  btnmapResetProfile(et,
								     buf[2]);
					// the profile's other settings and binds go with its map
					if (ok) {
						profsetReset(et, buf[2]);
						bindsFwResetRules(et, buf[2]);
					}
					break;
				case 0x30:
					ok = lz ? btnmapLizardSelect(buf[2]) :
						  btnmapSelect(et, buf[2]);
					break;
				case 0x31:
					ok = btnmapSetProfilePadStick(
						et, buf[2], buf[3], buf[4]);
					break;
				case 0x32:
					ok = lz ? btnmapLizardCopy(
							  buf[2], buf[3],
							  s_lizardEdit) :
						  btnmapCopyProfile(et, buf[2],
								    buf[3]);
					if (ok) {
						profsetCopy(et, buf[2], buf[3]);
						bindsFwCopyRules(et, buf[2],
								 buf[3]);
					}
					break;
				case 0x33:
					ok = btnmapSetGesture(buf[2], buf[3],
							      buf[4]);
					break;
				default:
					ok = buf[1] < LZ_PROFILES;
					if (ok)
						s_lizardEditProfile = buf[1];
					break;
				}
				// a Lizard reset or copy may have used the editor's copy as scratch
				if (ok && lz)
					s_lizardEditFor = 0xFF;
				// a profile's settings follow it in every kind (Lizard's gyro mouse too), not only the running one
				if (ok)
					applyActiveType();
				if (et <= BM_GC)
					g_mapDumpType = et;
			}
			// 0x4B <type> <modifier> <pulse>: the profile switch's modifier (0 = the four back buttons, 1 =
			// QAM) and confirmation pulse (0 / 1), puck-wide like 0x33; answered with the type's 0xB0 frame
			else if (op == 0x4B) {
				btnmapSetGestureMod(buf[2], buf[3]);
				if (buf[1] <= BM_GC)
					g_mapDumpType = buf[1];
			}

			// trigger controller power-off (same path Steam 0x9F / host-suspend use)
			else if (op == 0x08) {
				hapticSendShutdown();
			}

			// factory wipe: erase cfg.bin + bonds.bin, reboot to clean defaults.
			// Guarded by a 3-byte magic ("ERS") so a stray/corrupt byte can never trigger it.
			// Irreversible -- the controller must be re-paired afterwards.
			else if (op == 0x0A) {
				if (buf[1] == 0x45 && buf[2] == 0x52 &&
				    buf[3] == 0x53) {
					usb_web.flush();
					factoryErase();
					delay(40);
					faultDiagArmIntentionalReset();
					NVIC_SystemReset();
				}

				// reboot into serial DFU (adafruit-nrfutil)
			} else if (op == 0x0B) {
				settingsPrepareUpdate();
				usb_web.flush();
				delay(40);
				faultDiagArmIntentionalReset();
				enterSerialDfu();

				// reboot into UF2 bootloader (USB mass storage)
			} else if (op == 0x0C) {
				settingsPrepareUpdate();
				usb_web.flush();
				delay(40);
				faultDiagArmIntentionalReset();
				enterUf2Dfu();

				// 0x25: FULL BOARD WIPE (debug panel only). Erase the app + config/bond + bootloader-settings
				// flash and reboot app-less, so the board mounts as the UF2 drive on EVERY boot until it is
				// flashed again -- no trace of the firmware left. Distinct from 0x0A (factory reset, which
				// reformats settings but keeps the firmware). Guarded by the 4-byte magic "WIPE" so no stray
				// byte can ever trigger it. Irreversible without re-flashing.
			} else if (op == 0x25) {
				if (buf[1] == 0x57 && buf[2] == 0x49 &&
				    buf[3] == 0x50 && buf[4] == 0x45) {
					usb_web.flush();
					fwupArmFullWipe();
					delay(40);
					faultDiagArmIntentionalReset();
					NVIC_SystemReset();
				}

				// 0x0D: write ONE bond slot into RAM -- the "clone onto this puck" side of Export/Import.
				// [0x0D][slot][used][24 rec]. used=0 (or an empty record) clears the slot. The panel sends
				// one of these per slot, then a 0x0E to persist + reboot. Kept to a single small command
				// (<=27 B) so it never spans a USB packet, and acked with a status blob so the panel's
				// read-after-write keeps the OUT pipe flowing (same shape as the proven 0x02 setters).
			} else if (op == 0x0D) {
				uint8_t slot = buf[1], used = buf[2];
				if (slot < NSLOT) {
					if (used && !recEmpty(buf + 3)) {
						bool wasUsed =
							g_slot[slot].used;
						memcpy(g_slot[slot].rec,
						       buf + 3, 24);
						g_slot[slot].used = true;
						// see puck_hid 0xA2: never hand a stale queue to a new bond
						if (!wasUsed)
							relayClearSlot(slot);
					} else {
						memset(g_slot[slot].rec, 0, 24);
						g_slot[slot].used = false;
						// an emptied slot keeps no battery or signal reading of the controller
						// that left it
						g_battery[slot] = 0;
						g_linkRssi[slot] = 0;
					}
				}
				g_blobRequest = true; // ack

				// 0x0E: commit an import -- persist the bond slots written by 0x0D, optionally apply a USB
				// mode ([0x0E][mode]; 0xFF = leave unchanged), then reboot so the RF session addresses
				// regenerate from the new bond UUIDs.
			} else if (op == 0x0E) {
				uint8_t mode = buf[1];
				saveBonds();
				usb_web.flush();
				// clean detach + reboot into `mode` (0xFF = keep current); regenerates RF
				// session addrs from the imported bonds and releases any held input.
				modeSwitchReboot(mode);

				// ---- lizard (desktop) binding map editor ----
				// Renumbered to 0x11..0x15 on the merge with main: main already owns 0x0D (bond-slot
				// write), 0x0E (import commit), 0x0F (stability test) and 0x10 (flight-recorder drain),
				// which the pre-merge branch had collided with. The panel JS uses the same 0x11..0x15.
				// 0x11: dump the current map as a 0xAA frame.
			} else if (op == 0x11) {
				// Compatibility dump for panels using the compact map encoding.
				webusbSendLizard();
				// 0x13 [count]: BEGIN a map edit -- set the binding count (clamped). The
				// panel then sends one 0x12 per binding (0..count-1) and a 0x14 to persist.
			} else if (op == 0x13) {
				webusbLizardMap().count =
					(buf[1] <= LZ_MAX_BINDINGS) ?
						buf[1] :
						LZ_MAX_BINDINGS;
				// 0x12 [idx][outType][od0..6][trig LE4][hold LE4]: set one binding.
			} else if (op == 0x12) {
				// Compatibility 16-byte binding. Translate virtual L-stick bits.
				uint8_t idx = buf[1];
				if (idx < LZ_MAX_BINDINGS) {
					LizardBinding &b =
						webusbLizardMap().bindings[idx];
					b.outType = buf[2];
					for (int k = 0; k < 7; k++)
						b.outData[k] = buf[3 + k];
					uint32_t trig =
						(uint32_t)buf[10] |
						((uint32_t)buf[11] << 8) |
						((uint32_t)buf[12] << 16) |
						((uint32_t)buf[13] << 24);
					uint32_t hold =
						(uint32_t)buf[14] |
						((uint32_t)buf[15] << 8) |
						((uint32_t)buf[16] << 16) |
						((uint32_t)buf[17] << 24);
					b.trigMask = webusbLizardMaskFromLegacy(
						trig);
					b.holdMask = webusbLizardMaskFromLegacy(
						hold);
				}
				// 0x14: COMMIT the edited map to flash and echo it back.
			} else if (op == 0x14) {
				saveLizardProfile(webusbLizardProfile(),
						  webusbLizardMap());
				webusbSendLizard();
				// 0x15: reset the map to the built-in defaults, persist, echo back.
			} else if (op == 0x15) {
				defaultLizardMap(webusbLizardMap());
				saveLizardProfile(webusbLizardProfile(),
						  webusbLizardMap());
				webusbSendLizard();
			} else if (op == 0x17) {
				// Native lizard-map dump: 24-byte records with uint64 masks.
				webusbSendLizardV2();
			} else if (op == 0x18) {
				// [idx][outType][od0..6][trig LE8][hold LE8]
				uint8_t idx = buf[1];
				if (idx < LZ_MAX_BINDINGS) {
					LizardBinding &b =
						webusbLizardMap().bindings[idx];
					b.outType = buf[2];
					for (int k = 0; k < 7; k++)
						b.outData[k] = buf[3 + k];
					b.trigMask = 0;
					b.holdMask = 0;
					for (int k = 0; k < 8; k++) {
						b.trigMask |=
							(uint64_t)buf[10 + k]
							<< (k * 8);
						b.holdMask |=
							(uint64_t)buf[18 + k]
							<< (k * 8);
					}
				}
			} else if (op == 0x19) {
				saveLizardProfile(webusbLizardProfile(),
						  webusbLizardMap());
				webusbSendLizardV2();
			} else if (op == 0x1A) {
				defaultLizardMap(webusbLizardMap());
				saveLizardProfile(webusbLizardProfile(),
						  webusbLizardMap());
				webusbSendLizardV2();

				// 0x20..0x24: staged firmware update (see fw_update.h). Each op is acked with an 0xAB
				// frame from the usbd task; the panel ping-pongs on those acks, so at most one command
				// is ever in flight (also what bounds the flash-stall per loop() pass to one page erase).
				// Mode 14 refuses to BEGIN a staging: with the SoftDevice up, the NVMC page erases
				// race the priority-0 radio ISRs (the WDT/NVMC interlock is a documented TODO of the
				// mode-14 port); without a begin, 0x21/0x22/0x24 have no staged image to touch. The
				// panel already steers updates to Steam mode (audit #2, finding 15); this is the
				// firmware-side backstop.
			} else if (op == 0x20) {
				// every Bluetooth mode (Joy-Con 2, Pro Controller 2 and NSO GameCube over BLE) runs the
				// SoftDevice
				if (modeIsNs2Ble(g_usbMode)) {
					fwupAckPost(FWUP_ERR_STATE);
				} else {
					uint32_t sz = (uint32_t)buf[1] |
						      ((uint32_t)buf[2] << 8) |
						      ((uint32_t)buf[3] << 16) |
						      ((uint32_t)buf[4] << 24);
					uint32_t crc =
						(uint32_t)buf[5] |
						((uint32_t)buf[6] << 8) |
						((uint32_t)buf[7] << 16) |
						((uint32_t)buf[8] << 24);
					fwupAckPost(fwupBegin(sz, crc));
				}
			} else if (op == 0x21) {
				uint32_t off = (uint32_t)buf[1] |
					       ((uint32_t)buf[2] << 8) |
					       ((uint32_t)buf[3] << 16) |
					       ((uint32_t)buf[4] << 24);
				fwupAckPost(fwupChunk(off, buf + 6, buf[5]));
			} else if (op == 0x22) {
				fwupAckPost(fwupEnd());

				// 0x23: plain clean reboot. After a committed 0x22 the boot path applies the staged
				// image; unarmed it is just a normal restart.
			} else if (op == 0x23) {
				// after a committed 0x22 this boots into the new image
				settingsPrepareUpdate();
				usb_web.flush();
				delay(40);
				faultDiagArmIntentionalReset();
				NVIC_SystemReset();

			} else if (op == 0x24) {
				fwupAbort();
				fwupAckPost(FWUP_OK);

			} else if (op == 0x02) {
				uint8_t f = buf[1], v = buf[2];

				// every settable field persists (poll rate is no longer settable)
				bool persist = true;
				// RF controls (97..101, 113) use the dedicated 0xAD reply only. Scheduling
				// the generic 0xA5 blob as well lets the SOF drain expose either frame
				// first and phase-shifts the browser's shared bulk-IN stream.
				const bool rfStatusOnly =
					(f >= 97u && f <= 101u) || f == 113u;
				// 97's value picks the 0xAD row page (1 = first page; older firmware
				// ignores it and sends a v1 frame with every row). The other RF
				// controls answer with the first page.
				if (rfStatusOnly)
					g_rfStatusPage =
						f == 97u && v ?
							(uint8_t)(v - 1u) :
							0u;
				// per-type cfg writes (protocol v10/v17): field = 40 + et*9 + k, k: 0..3 back, 4 qam, 5 abSwap,
				// 6 padHaptics, 7 ledBright, 8 rumble. Edits g_type[et]; refresh the live mirrors if it's the active type.
				if (f >= 40 && f < 40 + ET_COUNT * 9) {
					uint8_t et = (uint8_t)((f - 40) / 9),
						k = (uint8_t)((f - 40) % 9);
					if (et < ET_COUNT) {
						if (k <= 5)
							btnmapLegacySet(et, k,
									v);
						else if (k == 6)
							g_type[et].padHaptics =
								v <= PAD_HAPTICS_CLICK ?
									v :
									PAD_HAPTICS_ON;
						else if (k == 7)
							g_type[et].ledBright =
								v > 100 ? 100 :
									  v;
						else if (k == 8)
							g_type[et].rumble =
								v ? 1 : 0;
						if (et == g_etype)
							applyActiveType();
					}
					saveCfgSoon();
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				// per-type haptic settings (protocol v30): field 120 + 4 * setting + type, see config.h
				if (f >= 120 && f < 120 + 4 * HAP_COUNT) {
					typeHapticSet((uint8_t)((f - 120) / 4),
						      (uint8_t)((f - 120) % 4),
						      v);
					saveCfgSoon();
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				// Quick Access + Select target per type: field 152 + type
				if (f >= 152 && f < 152 + ET_COUNT) {
					typeQamSelectSet((uint8_t)(f - 152), v);
					saveCfgSoon();
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				// 190 / 191: the Switch type's digital trigger click (0/1) and point (5..95 %),
				// config.h g_swDigTrig
				if (f == 190 || f == 191) {
					if (f == 190 ?
						    v <= 1 :
						    v >= DTRIG_PCT_MIN &&
							    v <= DTRIG_PCT_MAX) {
						g_swDigTrig[f - 190] = v;
						applyActiveType();
						saveCfgSoon();
					}
					g_swFrameRequest = true;
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				// fields 192..229 were the Switch Pro profiles (removed): ignored, but still answered
				// so an older panel waiting on the status reply doesn't stall
				if (f >= 190 && f < 230) {
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				// Lizard trackpad haptics (protocol v30): field 156 + LZH_*, see config.h
				if (f >= 156 && f < 156 + LZH_COUNT) {
					lizardHapticSet((uint8_t)(f - 156), v);
					saveCfgSoon();
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				// fields 164..169 (v31): analog pressure (pressure.h), field = 164 + mode*3 + k,
				// mode 0 = PS3, 1 = Original Xbox; k 0 on, 1 src (LT/RT), 2 target. Persisted in
				// /binds.bin (bindsFwSave), NOT in cfg.bin.
				if (f >= 164 && f < 164 + PRESS_MODES * 3) {
					const uint8_t m = (uint8_t)((f - 164) /
								    3),
						      k = (uint8_t)((f - 164) %
								    3);
					if (pressureFieldValid(m, k, v)) {
						uint8_t *dst[3] = {
							&g_pressCfg[m].on,
							&g_pressCfg[m].src,
							&g_pressCfg[m].target
						};
						*dst[k] = v;
						// the binds blob (op 0x3B) is the panel's readback of these values: keep its
						// copy current now, not only when the deferred save runs
						g_binds.pressure[m][k] = v;
						// deferred like saveCfgSoon: a slider drag is one flash write, not one per step
						bindsFwSaveSoon();
					}
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				// fields 170..188: advanced settings, and 232/233 (WB_CAP2 bit1; read back with op 0x45 ->
				// 0xBC). An out-of-range value is refused (the setting keeps its value) but still answered.
				if ((f >= 170 && f <= 188) || f == 232 ||
				    f == 233) {
					bool ok = true, cfg = true;
					if (f <=
					    173) { // grip gyro gate, field 170 + type
						const uint8_t et =
							(uint8_t)(f - 170);
						ok = v <= GYRO_GATE_MAX;
						if (ok) {
							g_gyroGateCfg[et] = v;
							applyActiveType();
						}
					} else if (f ==
						   174) { // gyro dampening button groups, 0 = off
						ok = (v & ~GYRO_DAMP_ALL) == 0;
						if (ok)
							g_gyroDampBtns = v;
					} else if (f ==
						   175) { // gyro strength while dampened, %
						ok = v <= 100;
						if (ok)
							g_gyroDampPct = v;
					} else if (f ==
						   176) { // dampening hold after release, x10 ms
						ok = v <= GYRO_DAMP_HOLD_MAX;
						if (ok)
							g_gyroDampHold = v;
					} else if (f ==
						   177) { // Lizard gyro style + invert bits
						ok = (v & ~LZG_FLAGS_ALL) ==
							     0 &&
						     (v & LZG_STYLE_MASK) <=
							     LZG_STYLE_PLAYER;
						if (ok)
							g_lzGyroFlags = v;
					} else if (f ==
						   178) { // dots per 360 / 100
						ok = v >= 4 && v <= 200;
						if (ok)
							g_lzGyroDots = v;
					} else if (f ==
						   179) { // sensitivity, tenths
						ok = v >= 1 && v <= 100;
						if (ok)
							g_lzGyroSens = v;
					} else if (f ==
						   180) { // vertical mixer, 100 = neutral
						ok = v <= 200;
						if (ok)
							g_lzGyroMix = v;
					} else if (f ==
						   181) { // speed deadzone, tenths of deg/s
						ok = v <= 50;
						if (ok)
							g_lzGyroDz = v;
					} else if (f ==
						   182) { // precision speed, tenths of deg/s
						ok = v <= 100;
						if (ok)
							g_lzGyroPrec = v;
					} else if (f ==
						   183) { // hitch-aware channel moves (config.h g_hitchEnable)
						ok = v <= 1;
						if (ok)
							g_hitchEnable = v;
					} else if (f ==
						   185) { // wake hotkey modifier bitmask; 0 = bare key, 0xFF = cfg's unset fill
						ok = v != 0xFF;
						if (ok)
							g_wakeMod = v;
					} else if (f ==
						   186) { // wake hotkey HID key usage (config.h wakeKeyValid)
						ok = wakeKeyValid(v);
						if (ok)
							g_wakeKey = v;
					} else if (f >=
						   232) { // left / right outer stick deadzone, %
						ok = v <= STICK_DZ_OUTER_MAX;
						if (ok)
							g_stickDzOuter[f - 232] =
								v;
					} else if (f >=
						   187) { // left / right stick deadzone, %
						ok = v <= STICK_DZ_MAX;
						if (ok)
							g_stickDz[f - 187] = v;
					} else { // 184: keyboard host setting, saved by kbm_fw in its own file
						cfg = false;
						ok = kbmFwSetHostSetting(v);
					}
					if (ok && cfg)
						saveCfgSoon();
					// answered with the status blob like every field; the panel re-reads the values
					// with op 0x45 afterwards (not queued here: two frames in one read could let a
					// payload byte pass for the 0xA5 marker the panel scans for)
					g_blobRequest = true;
					memmove(buf, buf + need, n - need);
					n -= need;
					continue;
				}
				switch (f) {
				// the Switch-only D-pad click feedback of older panels, now the Switch's per-type entry
				case 230:
					typeHapticSet(HAP_DPAD, ET_SWITCH,
						      v ? 1 : 0);
					break;
				case 1:
					g_mDiv = v < 4 ? 4 : v;
					break;
				case 2:
					g_mFric = v > 99 ? 99 : v;
					break;
				// case 3 (padSmooth) removed -- Steam-mode pad coords are forwarded raw; Steam does its own smoothing.
				// Legacy single-value fields (4 abSwap, 5-8 back, 21 qam) edit the ACTIVE emulated type.
				case 4:
					if (g_etype < ET_COUNT) {
						btnmapLegacySet(g_etype, 5, v);
						applyActiveType();
					}
					break;
				case 5:
				case 6:
				case 7:
				case 8:
					if (g_etype < ET_COUNT) {
						btnmapLegacySet(
							g_etype,
							(uint8_t)(f - 5), v);
						applyActiveType();
					}
					break;
				// case 9 (pollU100) removed -- poll rate is fixed at POLL_US_DEFAULT and no longer configurable.

				// E7 protocol-version B-byte (experimental v1 fast)
				case 10:
					g_e7b = v ? 1 : 0;
					break;

				// haptic-relay opcode
				case 11:
					g_relayOp = v;
					break;

				// haptic-relay sub-type
				case 12:
					g_relaySub = v;
					break;
				case 13:
					g_testHaptic = v ? v : 40;
					break; // inject v test haptics (0->40)

				// Steam: forward only fresh reports (dedupe)
				case 14:
					g_fwdNewOnly = v ? 1 : 0;
					break;
				case 15:
					g_qos = v ? 1 : 0;
					g_hopIdx = 0;
					g_qosBad = 0;
					g_qosCheckMs = millis();
					break; // QoS adaptive channel hopping

				// persist last mode across reboots (else always boot Steam)
				case 16:
					g_persistMode = v ? true : false;
					// the user's own choice clears the old reason; the lockout guard may still refuse it
					g_persistGuard = PERSIST_GUARD_NONE;
					persistModeGuard(persistedModeNow(),
							 PERSIST_GUARD_SAVE);
					break;

				// back4+B/X/Y mode assignments (CHORD_NONE = "none" is valid too, binds.h)
				case 17:
				case 18:
				case 19:
					if (bindsChordValid(v))
						g_chordBtn[f - 17] = v;
					break;

				// back4+D-pad mode assignments (left/up/right/down), protocol v18
				case 34:
				case 35:
				case 36:
				case 37:
					if (bindsChordValid(v))
						g_chordDpad[f - 34] = v;
					break;

				// reboot once WITH the CDC serial console (puck mode), then auto-revert
				case 20:
					armDebugCdcNextBoot();
					usb_web.flush();
					delay(40);
					faultDiagArmIntentionalReset();
					NVIC_SystemReset();
					break;

				// QAM physical button remap code (0=default/unmapped) -- active emulated type
				case 21:
					if (g_etype < ET_COUNT) {
						btnmapLegacySet(g_etype, 4, v);
						applyActiveType();
					}
					break;

				// 80..87: per-type trackpad->stick mapping, field = 80 + et*2 + pad
				// (pad 0 = left, 1 = right; value PS_OFF..PS_DISABLED, see config.h).
				// Must stay clear of the per-type cfg range 40..40+ET_COUNT*9-1
				// (40..75), which is claimed before this switch runs.
				case 80:
				case 81:
				case 82:
				case 83:
				case 84:
				case 85:
				case 86:
				case 87: {
					uint8_t et = (uint8_t)((f - 80) / 2),
						pad = (uint8_t)((f - 80) % 2);
					if (et < ET_COUNT &&
					    padStickAllowed(et, v)) {
						btnmapSetPadStick(et, pad, v);
						if (et == g_etype)
							applyActiveType();
					}
					break;
				}

				// Host-rumble strength, as PERCENT/2 so the full range fits the
				// one value byte. Revived in protocol v21; clamped to
				// RUMBLE_SCALE_MIN..RUMBLE_SCALE_MAX.
				case 22: {
					uint16_t pct = (uint16_t)v * 2;
					if (pct < RUMBLE_SCALE_MIN)
						pct = RUMBLE_SCALE_MIN;
					else if (pct > RUMBLE_SCALE_MAX)
						pct = RUMBLE_SCALE_MAX;
					g_rumbleScale = pct;
					rumbleStoreActive();
					break;
				}

				// Per-type grip strength (108 + et, percent/2). Protocol v25; 22 still edits the active
				// type. 104..107 (per-type rumble style) are ignored: the style follows the mode.
				case 104:
				case 105:
				case 106:
				case 107:
					break;
				case 108:
				case 109:
				case 110:
				case 111: {
					uint16_t pct = (uint16_t)v * 2;
					g_typeRumbleScale[f - 108] =
						pct < RUMBLE_SCALE_MIN ?
							RUMBLE_SCALE_MIN :
						pct > RUMBLE_SCALE_MAX ?
							RUMBLE_SCALE_MAX :
							pct;
					applyActiveType();
					break;
				}

				// Host-rumble style (RUMBLE_STYLE_*). Protocol v21.
				case 231:
					g_hdPadScale =
						v > 250 ? 500 : (uint16_t)v * 2;
					break;
				case 240: // bits 1/2 were the removed profiles / D-pad haptic behaviors
					if (v <= 127) {
						g_shortcutFlags = v & ~6u;
						if (g_shortcutFlags &
						    SHORTCUT_NO_TOUCHPAD)
							g_touchpadDisabled =
								false;
						g_persistGuard =
							PERSIST_GUARD_NONE;
						persistModeGuard(
							persistedModeNow(),
							PERSIST_GUARD_SAVE);
					}
					break;
				// 241..252 were the removed D-pad haptic shortcut presets / steps / slots: ignored
				case 241:
				case 242:
				case 243:
				case 244:
				case 245:
				case 246:
				case 247:
				case 248:
				case 249:
				case 250:
				case 251:
				case 252:
					break;
				// the Switch-only target of older panels, now the Switch's per-type entry (field 153)
				case 239:
					typeQamSelectSet(ET_SWITCH, v);
					break;
				case 39: // rumble style: no longer a setting (it follows the mode)
					break;

				// Switch Pro gyro mapping: 0 = corrected (default), 1 = legacy
				// (pre-#189 raw axes, no sensitivity trim). Protocol v19.
				case 38:
					g_swGyroLegacy = v ? 1 : 0;
					swProSaveCfg();
					// the active Switch profile keeps it (profset_fw.h), as a saveCfgSoon would
					profsetCapture();
					persist = false;
					break;

				// DualSense audio-driven haptics toggle (0 = off, 1 = on)
				case 31:
					g_audioHaptics = v ? 1 : 0;
					break;

				// DualSense audio-driven haptics style (AUDIO_STYLE_*). Protocol v22. Past
				// the per-type cfg range (40..75) and the pad->stick fields (80..87). Since the style
				// became per type this edits the DualSense's (see 124..127).
				case 88:
					typeHapticSet(HAP_STYLE, ET_DS5,
						      v > AUDIO_STYLE_WAVE ?
							      AUDIO_STYLE_WAVE :
							      v);
					break;

				// DualSense controller speaker volume, percent/2 (0 = off, up to 200%). Protocol v26.
				case 114:
					g_audioSpeaker = v > 100 ? 200 : v * 2;
					break;

				// DualSense controller speaker output (SPK_OUT_*: 0 off, 1 trackpads, 2 grips, 3 both). Blob
				// p[259] reads it back as 1 + the value (0 = firmware without the setting). Out of range: kept.
				case 189:
					if (v <= SPK_OUT_BOTH)
						g_audioSpeakerOut = v;
					break;

				// Grip PCM soft-limit knee, percent of full scale (50..100, 100 = off). Protocol v27. It was
				// one setting for both types; an older panel still writes it that way, so it sets both.
				case 115:
					typeHapticSet(HAP_KNEE, ET_SWITCH, v);
					typeHapticSet(HAP_KNEE, ET_DS5, v);
					break;

				// Create button acts as the DualSense touchpad click (protocol v29): now the Create entry of
				// the active DualSense profile.
				case 116:
					btnmapLegacySet(ET_DS5, 6, v ? 1 : 0);
					if (g_etype == ET_DS5)
						applyActiveType();
					break;

				// Trigger deadzone / full-press point, percent (protocol v24). The pair stays ordered:
				// an edit that would cross the other value is refused.
				case 102:
					if (v < g_trigOuter)
						g_trigInner = v;
					break;
				case 103:
					if (v > g_trigInner && v <= 100)
						g_trigOuter = v;
					break;

				// DualSense haptic gain: 1-100% of the style's strongest, 0 = Auto
				case 30:
					g_audioHapticGain = v > 100 ? 100 : v;
					break;
					// (fields 23/24, Switch Pro report rate + gyro scale, removed -- rate is
					//  fixed at full and the gyro mapping is now field 38)
					// (field 25, poll RX window, removed -- g_rxWin is now FIXED/not configurable)
					// (fields 27/28, post-connect haptic block, removed -- permanently disabled)

				// Used to be g_landAll87, now g_isMachineInternal. Persisted to blob p[181].
				case 29:
					g_isMachineInternal = v ? 0xEE : 0;
					break;

				// LED behavior mode (0=status, 1=heartbeat, 2=wake only, 3=off, 4=on)
				case 32:
					if (v <= LED_MODE_MAX)
						g_ledMode = v;
					break;

				// LED primary pin (Pin A: 0..47, 0xFF=none)
				case 33:
					ledApplyPins(v, g_ledPinB,
						     g_ledActiveLevel,
						     g_ledActiveLevelB);
					break;

				// LED secondary pin (Pin B: 0..47, 0xFF=none)
				case 90:
					ledApplyPins(g_ledPinA, v,
						     g_ledActiveLevel,
						     g_ledActiveLevelB);
					break;

				// LED primary polarity (1=active high, 0=active low)
				case 91:
					ledApplyPins(g_ledPinA, g_ledPinB,
						     v ? 1 : 0,
						     g_ledActiveLevelB);
					break;

				// LED test pulse (temporary flash, no persistence)
				case 92:
					ledTriggerTest(v ? 2000u : 0u);
					persist = false;
					break;

				// LED secondary behavior mode (0=status, 1=heartbeat, 2=wake only, 3=off, 4=on)
				case 93:
					if (v <= LED_MODE_MAX)
						g_ledModeB = v;
					break;

				// LED secondary polarity (1=active high, 0=active low)
				case 94:
					ledApplyPins(g_ledPinA, g_ledPinB,
						     g_ledActiveLevel,
						     v ? 1 : 0);
					break;

				// RF recovery controls reuse the field setter without its generic
				// persistence path. Field 100 persists only the selected startup channel.
				case 97:
					g_rfStatusRequest = true;
					persist = false;
					break;
				case 98:
					(void)rfRecoveryRequestAmbientSurvey();
					g_rfStatusRequest = true;
					persist = false;
					break;
				case 99:
					(void)rfRecoveryRequestHop(v);
					g_rfStatusRequest = true;
					persist = false;
					break;
				// 113: clear the RF journal (applied once no controller is live)
				case 113:
					(void)rfRecoveryRequestJournalClear();
					g_rfStatusRequest = true;
					persist = false;
					break;
				case 101:
					if (v)
						(void)rfRecoveryRequestJournalBuilder();
					else
						rfRecoveryCancelJournalBuilder();
					g_rfStatusRequest = true;
					persist = false;
					break;
				case 100:
					(void)saveRfStartupLastGoodChannel(v);
					g_rfStatusRequest = true;
					persist = false;
					break;
				}
				if (persist)
					saveCfgSoon();
				if (!rfStatusOnly)
					g_blobRequest = true;
			} else if (op == 0x03) {
				uint8_t m = buf[1];
				if (modeSwitchable(m) &&
				    !USBDevice.suspended()) {
					// best-effort status to the panel before the reboot; the SOF drain
					// sends it during the flush below (no blocking flush on loop()).
					g_blobRequest = true;
					usb_web.flush();
					// clean detach + reboot (releases held input on the outgoing device)
					modeSwitchReboot(m);
				}
			}
			memmove(buf, buf + need, n - need);
			n -= need;
		}
	}
}
