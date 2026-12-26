// WebUSB op 0x02 <field> <value>: every settable byte field. Apart from webusb_config.cpp so the host tests can
// link it (tests/webusb_fields_stubs.cpp); the dispatcher sends whatever the return value asks for.
#include "webusb_fields.h"
#include "binds.h"
#include "binds_fw.h" // bindsFwSaveSoon
#include "btnmap.h"
#include "config.h"
#include "haptics.h"
#include "kbm_fw.h"
#include "pressure.h" // fields 164..169
#include "profset_fw.h"
#include "puck_hid.h" // g_fwdNewOnly
#include "radio.h" // saveRfStartupLastGoodChannel
#include "rf_link.h"
#include "status_led.h"
#include <Arduino.h> // millis

uint8_t webusbSetField(uint8_t f, uint8_t v, uint8_t *rfPage)
{
	// every settable field persists (poll rate is no longer settable)
	bool persist = true;
	// RF controls (97..101, 113) use the dedicated 0xAD reply only. Scheduling
	// the generic 0xA5 blob as well lets the SOF drain expose either frame
	// first and phase-shifts the browser's shared bulk-IN stream.
	const bool rfStatusOnly = (f >= 97u && f <= 101u) || f == 113u;
	// 97's value picks the 0xAD row page (1 = first page; older firmware
	// ignores it and sends a v1 frame with every row). The other RF
	// controls answer with the first page.
	if (rfStatusOnly)
		*rfPage = f == 97u && v ? (uint8_t)(v - 1u) : 0u;
	// per-type cfg writes (protocol v10/v17): field = 40 + et*9 + k, k: 0..3 back, 4 qam, 5 abSwap,
	// 6 padHaptics, 7 ledBright, 8 rumble. Edits g_type[et]; refresh the live mirrors if it's the active type.
	if (f >= 40 && f < 40 + ET_COUNT * 9) {
		uint8_t et = (uint8_t)((f - 40) / 9),
			k = (uint8_t)((f - 40) % 9);
		if (et < ET_COUNT) {
			if (k <= 5)
				btnmapLegacySet(et, k, v);
			else if (k == 6)
				g_type[et].padHaptics = v <= PAD_HAPTICS_CLICK ?
								v :
								PAD_HAPTICS_ON;
			else if (k == 7)
				g_type[et].ledBright = v > 100 ? 100 : v;
			else if (k == 8)
				g_type[et].rumble = v ? 1 : 0;
			if (et == g_etype)
				applyActiveType();
		}
		saveCfgSoon();
		return WB_REPLY_BLOB;
	}
	// per-type haptic settings (protocol v30): field 120 + 4 * setting + type, see config.h
	if (f >= 120 && f < 120 + 4 * HAP_COUNT) {
		typeHapticSet((uint8_t)((f - 120) / 4),
			      (uint8_t)((f - 120) % 4), v);
		saveCfgSoon();
		return WB_REPLY_BLOB;
	}
	// Quick Access + Select target per type: field 152 + type
	if (f >= 152 && f < 152 + ET_COUNT) {
		typeQamSelectSet((uint8_t)(f - 152), v);
		saveCfgSoon();
		return WB_REPLY_BLOB;
	}
	// 190 / 191: the Switch type's digital trigger click (0/1) and point (5..95 %),
	// config.h g_swDigTrig
	if (f == 190 || f == 191) {
		if (f == 190 ? v <= 1 :
			       v >= DTRIG_PCT_MIN && v <= DTRIG_PCT_MAX) {
			g_swDigTrig[f - 190] = v;
			applyActiveType();
			saveCfgSoon();
		}
		return WB_REPLY_BLOB | WB_REPLY_SW;
	}
	// fields 192..229 were the Switch Pro profiles (removed): ignored, but still answered
	// so an older panel waiting on the status reply doesn't stall
	if (f >= 190 && f < 230) {
		return WB_REPLY_BLOB;
	}
	// Lizard trackpad haptics (protocol v30): field 156 + LZH_*, see config.h
	if (f >= 156 && f < 156 + LZH_COUNT) {
		lizardHapticSet((uint8_t)(f - 156), v);
		saveCfgSoon();
		return WB_REPLY_BLOB;
	}
	// fields 164..169 (v31): analog pressure (pressure.h), field = 164 + mode*3 + k,
	// mode 0 = PS3, 1 = Original Xbox; k 0 on, 1 src (LT/RT), 2 target. Persisted in
	// /binds.bin (bindsFwSave), NOT in cfg.bin.
	if (f >= 164 && f < 164 + PRESS_MODES * 3) {
		const uint8_t m = (uint8_t)((f - 164) / 3),
			      k = (uint8_t)((f - 164) % 3);
		if (pressureFieldValid(m, k, v)) {
			uint8_t *dst[3] = { &g_pressCfg[m].on,
					    &g_pressCfg[m].src,
					    &g_pressCfg[m].target };
			*dst[k] = v;
			// the binds blob (op 0x3B) is the panel's readback of these values: keep its
			// copy current now, not only when the deferred save runs
			g_binds.pressure[m][k] = v;
			// deferred like saveCfgSoon: a slider drag is one flash write, not one per step
			bindsFwSaveSoon();
		}
		return WB_REPLY_BLOB;
	}
	// fields 170..188: advanced settings, and 232/233 (WB_CAP2 bit1; read back with op 0x45 ->
	// 0xBC). An out-of-range value is refused (the setting keeps its value) but still answered.
	if ((f >= 170 && f <= 188) || f == 232 || f == 233) {
		bool ok = true, cfg = true;
		if (f <= 173) { // grip gyro gate, field 170 + type
			const uint8_t et = (uint8_t)(f - 170);
			ok = v <= GYRO_GATE_MAX;
			if (ok) {
				g_gyroGateCfg[et] = v;
				applyActiveType();
			}
		} else if (f == 174) { // gyro dampening button groups, 0 = off
			ok = (v & ~GYRO_DAMP_ALL) == 0;
			if (ok)
				g_gyroDampBtns = v;
		} else if (f == 175) { // gyro strength while dampened, %
			ok = v <= 100;
			if (ok)
				g_gyroDampPct = v;
		} else if (f == 176) { // dampening hold after release, x10 ms
			ok = v <= GYRO_DAMP_HOLD_MAX;
			if (ok)
				g_gyroDampHold = v;
		} else if (f == 177) { // Lizard gyro style + invert bits
			ok = (v & ~LZG_FLAGS_ALL) == 0 &&
			     (v & LZG_STYLE_MASK) <= LZG_STYLE_PLAYER;
			if (ok)
				g_lzGyroFlags = v;
		} else if (f == 178) { // dots per 360 / 100
			ok = v >= 4 && v <= 200;
			if (ok)
				g_lzGyroDots = v;
		} else if (f == 179) { // sensitivity, tenths
			ok = v >= 1 && v <= 100;
			if (ok)
				g_lzGyroSens = v;
		} else if (f == 180) { // vertical mixer, 100 = neutral
			ok = v <= 200;
			if (ok)
				g_lzGyroMix = v;
		} else if (f == 181) { // speed deadzone, tenths of deg/s
			ok = v <= 50;
			if (ok)
				g_lzGyroDz = v;
		} else if (f == 182) { // precision speed, tenths of deg/s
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
		} else if (f >= 232) { // left / right outer stick deadzone, %
			ok = v <= STICK_DZ_OUTER_MAX;
			if (ok)
				g_stickDzOuter[f - 232] = v;
		} else if (f >= 187) { // left / right stick deadzone, %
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
		return WB_REPLY_BLOB;
	}
	switch (f) {
	// DirectInput trackpad axes: 234 = center when the finger lifts, 235 = center on a click (0/1).
	// Blob p[255] reads both back.
	case 234:
	case 235: {
		const uint8_t bit = f == 234 ? DI_PAD_CENTER_LIFT :
					       DI_PAD_CENTER_CLICK;
		if (v <= 1)
			g_diPadFlags = (uint8_t)((g_diPadFlags & ~bit) |
						 (v ? bit : 0));
		break;
	}
	// the Switch-only D-pad click feedback of older panels, now the Switch's per-type entry
	case 230:
		typeHapticSet(HAP_DPAD, ET_SWITCH, v ? 1 : 0);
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
			btnmapLegacySet(g_etype, (uint8_t)(f - 5), v);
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
		persistModeGuard(persistedModeNow(), PERSIST_GUARD_SAVE);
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
		if (et < ET_COUNT && padStickAllowed(et, v)) {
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
			pct < RUMBLE_SCALE_MIN ? RUMBLE_SCALE_MIN :
			pct > RUMBLE_SCALE_MAX ? RUMBLE_SCALE_MAX :
						 pct;
		applyActiveType();
		break;
	}

	// Host-rumble style (RUMBLE_STYLE_*). Protocol v21.
	case 231:
		g_hdPadScale = v > 250 ? 500 : (uint16_t)v * 2;
		break;
	case 240: // bits 1/2 were the removed profiles / D-pad haptic behaviors
		if (v <= 127) {
			g_shortcutFlags = v & ~6u;
			if (g_shortcutFlags & SHORTCUT_NO_TOUCHPAD)
				g_touchpadDisabled = false;
			g_persistGuard = PERSIST_GUARD_NONE;
			persistModeGuard(persistedModeNow(),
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
			      v > AUDIO_STYLE_WAVE ? AUDIO_STYLE_WAVE : v);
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
		ledApplyPins(v, g_ledPinB, g_ledActiveLevel, g_ledActiveLevelB);
		break;

	// LED secondary pin (Pin B: 0..47, 0xFF=none)
	case 90:
		ledApplyPins(g_ledPinA, v, g_ledActiveLevel, g_ledActiveLevelB);
		break;

	// LED primary polarity (1=active high, 0=active low)
	case 91:
		ledApplyPins(g_ledPinA, g_ledPinB, v ? 1 : 0,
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
		ledApplyPins(g_ledPinA, g_ledPinB, g_ledActiveLevel, v ? 1 : 0);
		break;

	// RF recovery controls reuse the field setter without its generic
	// persistence path. Field 100 persists only the selected startup channel.
	case 97:
		persist = false;
		break;
	case 98:
		(void)rfRecoveryRequestAmbientSurvey();
		persist = false;
		break;
	case 99:
		(void)rfRecoveryRequestHop(v);
		persist = false;
		break;
	// 113: clear the RF journal (applied once no controller is live)
	case 113:
		(void)rfRecoveryRequestJournalClear();
		persist = false;
		break;
	case 101:
		if (v)
			(void)rfRecoveryRequestJournalBuilder();
		else
			rfRecoveryCancelJournalBuilder();
		persist = false;
		break;
	case 100:
		(void)saveRfStartupLastGoodChannel(v);
		persist = false;
		break;
	}
	if (persist)
		saveCfgSoon();
	return rfStatusOnly ? WB_REPLY_RF : WB_REPLY_BLOB;
}
