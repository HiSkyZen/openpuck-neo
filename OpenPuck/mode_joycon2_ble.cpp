// mode_joycon2_ble.cpp -- Nintendo Switch 2 Joy-Con 2 BLE + Optical Mouse mode.
#include "mode_joycon2_ble.h"
#include "bonds.h"
#include "config.h"
#include "gamepad_util.h"
#include "gyro_gate.h"
#include "haptics.h"
#include "jc2_esb_coex.h"
#include "jc2_motion.h"
#include "jc2_rumble.h"
#include "nintendo_input.h"
#include "ns2_ble.h"
#include "remap.h"
#include "rf_link.h"
#include "src/libjoycon2/jc2_ll.h"
#include "src/libjoycon2/jc2_profile.h"
#include "triton.h"

#include <stdlib.h>
#include <string.h>

#if !defined(OPK_HOST_TEST)
#include <Adafruit_LittleFS.h>
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <InternalFileSystem.h>
#include <nrf.h>
using namespace Adafruit_LittleFS_Namespace;
#endif

JoyCon2BleController g_joycon2Ble;

// SC2 accelerometer is +/-2g (16384 counts = 1g); Joy-Con 2 expects 4096 = 1g.
#define JC2_SW_ACCEL_DIV 4
#define JC2_BOND_FILE "/jc2_bonds.bin"
// Modes 17 / 27 keep their own console bond: a Pro Controller 2 and a
// GameCube controller are other devices to the console than the Joy-Con pair
#define NS2P_BOND_FILE "/ns2p_bond.bin"
#define NS2G_BOND_FILE "/ns2g_bond.bin"

#if !defined(OPK_HOST_TEST)
static jc2_device_t s_jc2;
static bool s_jc2_inited = false;
// one optical-mouse filter per Joy-Con 2 (JC2_SIDE_*): each SC2 trackpad set
// to Mouse drives the Joy-Con on its own side
static Jc2PadMouseState s_pad_mouse[NSLOT][2] = {};
static unsigned long s_last_stream_ms = 0u;
static unsigned long s_lr_hold_start_ms = 0u;
static unsigned long s_pair_chord_start_ms = 0u;
static bool s_pair_chord_fired = false;
static Jc2Motion s_motion;

// Latest HD Rumble 2 bands per Joy-Con (JC2_SIDE_*). The console streams a
// write every connection event while a pulse plays; a side that goes quiet
// longer than JC2_RUMBLE_IDLE_MS without a silent block is treated as stopped.
#define JC2_RUMBLE_IDLE_MS 250u
static Jc2RumbleBands s_rumble[JC2_MAX_LINKS];
static unsigned long s_rumble_ms[JC2_MAX_LINKS];
static bool s_rumble_new = false;
static bool s_rumble_on = false;
static uint16_t s_rumble_last[2];

// Bond persistence. jc2_types.h's callback contract: save_bond runs inside an
// acquired radio coexistence gap (>= 1500 us while a Joy-Con 2 link is up), and
// a full 4 KB LittleFS page erase (~85 ms) must NOT run there -- it would blow
// past the BLE supervision window and drop the link (docs/archive/audit/joycon2-ble.md
// risk 1). So while any link is connected we only stash the bond in RAM and
// report success; the flash write happens in a safe window (no link connected):
// on disconnect (on_jc2_disconnected) or from task()'s 1 ms tick. The bond stays
// durable across reboot because the flush runs as soon as the link drops,
// long before any mode-switch reboot.
static jc2_bond_t s_pending_bond;
static bool s_bond_pending = false;

// ---- modes 17 / 27: the Pro Controller 2 / NSO GameCube profile ----
// libjoycon2 runs the link, ATT and pairing; ns2_proto answers the commands
// and builds the 0x05 / 0x09 / 0x0A reports, as on USB (mode_ns2_usb.cpp).
static uint8_t s_profile = JC2_PROFILE_JOYCON;
static Ns2BleState s_ns2;

static const char *bond_file(void)
{
	if (s_profile == JC2_PROFILE_PRO2)
		return NS2P_BOND_FILE;
	if (s_profile == JC2_PROFILE_NSO_GC)
		return NS2G_BOND_FILE;
	return JC2_BOND_FILE;
}

// link-layer bottom half: pure ns2_ble / ns2_proto, no flash, no blocking
static uint16_t ns2_ble_cmd(uint8_t side, const uint8_t *cmd, uint16_t len,
			    uint8_t *resp, jc2_ext_effects_t *eff,
			    jc2_bond_t *bond, void *ctx)
{
	(void)ctx;
	return ns2BleCommand(&s_ns2, side, cmd, len, resp, eff, bond);
}

static uint16_t ns2_ble_input(uint8_t side, uint16_t handle,
			      const jc2_input_t *in, uint8_t *out,
			      uint16_t max_len, void *ctx)
{
	(void)ctx;
	(void)side;
	return ns2BleInput(&s_ns2, handle, in, out, max_len, jc2_ll_now_us());
}

static bool jc2_any_link_connected(void)
{
	return jc2_ll_is_connected(JC2_SIDE_RIGHT) ||
	       jc2_ll_is_connected(JC2_SIDE_LEFT);
}

static bool write_bond_fs(const jc2_bond_t *bond)
{
	File f(InternalFS);
	InternalFS.remove(bond_file());
	if (!f.open(bond_file(), FILE_O_WRITE))
		return false;
	size_t wr = f.write((const uint8_t *)bond, sizeof(*bond));
	f.close();
	return wr == sizeof(*bond);
}

static void flush_pending_bond(void)
{
	if (!s_bond_pending || jc2_any_link_connected())
		return;
	if (write_bond_fs(&s_pending_bond)) {
		s_bond_pending = false;
		Serial.printf("# JC2 bond flushed to %s\n", bond_file());
	}
}

static bool save_bond_fs(const jc2_bond_t *bond, void *ctx)
{
	(void)ctx;
	if (!bond)
		return false;
	if (jc2_any_link_connected()) {
		// Unsafe window for a page erase: stash in RAM, flush on disconnect.
		s_pending_bond = *bond;
		s_bond_pending = true;
		return true;
	}
	if (write_bond_fs(bond))
		return true;
	s_pending_bond = *bond; // keep for a later retry
	s_bond_pending = true;
	return false;
}

static void on_jc2_rumble(uint8_t side, const uint8_t *data, uint16_t len,
			  void *ctx)
{
	(void)ctx;
	if (s_profile != JC2_PROFILE_JOYCON) {
		// Bluetooth writes carry 0x00 where USB has the report ID
		if (s_profile == JC2_PROFILE_NSO_GC) {
			const int on = ns2BleGcRumble(data, len);
			if (on < 0)
				return;
			// one motor: both sides of the controller
			Jc2RumbleBands b = {};
			b.lowAmp = b.highAmp = on ? 0xC000u : 0u;
			s_rumble[0] = s_rumble[1] = b;
			s_rumble_ms[0] = s_rumble_ms[1] = on ? millis() : 0;
			s_rumble_new = true;
			return;
		}
		uint8_t l[16], r[16];
		Jc2RumbleBands bl, br;
		if (!ns2BlePro2Rumble(data, len, l, r) ||
		    !jc2RumbleDecode(l, 16, &bl) ||
		    !jc2RumbleDecode(r, 16, &br))
			return;
		s_rumble[JC2_SIDE_LEFT] = bl;
		s_rumble[JC2_SIDE_RIGHT] = br;
		s_rumble_ms[0] = s_rumble_ms[1] = millis();
		s_rumble_new = true;
		return;
	}
	Jc2RumbleBands b;
	if (!jc2RumbleDecode(data, len, &b))
		return;
	side &= 1u;
	s_rumble[side] = b;
	s_rumble_ms[side] = millis();
	s_rumble_new = true;
}

// Plays the two Joy-Cons' bands on the controller: left Joy-Con -> left
// grip/pad, right -> right. HD style feeds the HD renderer (which stops by
// itself 600 ms after the last update); the other styles go through the
// 0x80 rumble path, sent only on change.
static void rumble_task(uint8_t slot, unsigned long now)
{
	for (uint8_t s = 0; s < JC2_MAX_LINKS; s++) {
		if (s_rumble_ms[s] &&
		    now - s_rumble_ms[s] > JC2_RUMBLE_IDLE_MS) {
			memset(&s_rumble[s], 0, sizeof(s_rumble[s]));
			s_rumble_ms[s] = 0;
			s_rumble_new = true;
		}
	}
	if (!s_rumble_new)
		return;
	s_rumble_new = false;
	const Jc2RumbleBands &l = s_rumble[JC2_SIDE_LEFT];
	const Jc2RumbleBands &r = s_rumble[JC2_SIDE_RIGHT];
	if (g_rumbleStyle == RUMBLE_STYLE_HD) {
		hapticSwitchPitch(slot, l.lowAmp, l.highAmp, r.lowAmp,
				  r.highAmp, l.lowHz ? l.lowHz : 160,
				  l.highHz ? l.highHz : 320,
				  r.lowHz ? r.lowHz : 160,
				  r.highHz ? r.highHz : 320);
		return;
	}
	uint16_t left = l.lowAmp > l.highAmp ? l.lowAmp : l.highAmp;
	uint16_t right = r.lowAmp > r.highAmp ? r.lowAmp : r.highAmp;
	if (left == s_rumble_last[0] && right == s_rumble_last[1] &&
	    (left || right || !s_rumble_on))
		return;
	if (hapticSteamRumble(left, right, slot)) {
		s_rumble_last[0] = left;
		s_rumble_last[1] = right;
		s_rumble_on = left || right;
	}
}

static void on_jc2_disconnected(uint8_t side, uint8_t reason, void *ctx)
{
	(void)reason;
	(void)ctx;
	// a Joy-Con that drops mid-pulse sends no silent block
	memset(&s_rumble[side & 1u], 0, sizeof(s_rumble[0]));
	s_rumble_new = true;
	// A link just dropped: safe window for the deferred bond flush.
	flush_pending_bond();
}

static bool load_bond_fs(jc2_bond_t *out, void *ctx)
{
	(void)ctx;
	if (!out)
		return false;
	File f(InternalFS);
	if (!f.open(bond_file(), FILE_O_READ))
		return false;
	jc2_bond_t tmp;
	size_t rd = f.read((uint8_t *)&tmp, sizeof(tmp));
	f.close();
	if (rd == sizeof(tmp) && tmp.magic == JC2_BOND_MAGIC) {
		*out = tmp;
		return true;
	}
	return false;
}

static void on_slot_drop(int slot)
{
	if (slot >= 0 && slot < NSLOT) {
		jc2PadMouseReset(&s_pad_mouse[slot][JC2_SIDE_RIGHT]);
		jc2PadMouseReset(&s_pad_mouse[slot][JC2_SIDE_LEFT]);
	}
}

static void ensure_ble_started(unsigned long now_ms)
{
	if (jc2_is_started(&s_jc2))
		return;
	bool was_link_up = anySlotLinkUp();
	if (!s_jc2_inited) {
		jc2_config_t cfg;
		jc2_config_default(&cfg);
		s_profile = g_usbMode == MODE_SW_PRO2_BLE ? JC2_PROFILE_PRO2 :
			    g_usbMode == MODE_NSO_GC_BLE  ? JC2_PROFILE_NSO_GC :
							    JC2_PROFILE_JOYCON;
		if (s_profile != JC2_PROFILE_JOYCON) {
			cfg.profile = s_profile;
			cfg.mode = JC2_MODE_RIGHT_ONLY;
			cfg.ext.handle_cmd = ns2_ble_cmd;
			cfg.ext.build_input = ns2_ble_input;
			// its own Bluetooth address: a console must not take
			// it for the Joy-Con it may also know
			cfg.base_mac[1] ^= (uint8_t)(0x5Au * s_profile);
			cfg.base_mac[2] ^= (uint8_t)(0x27u * s_profile);
		}
		cfg.cbs.load_bond = load_bond_fs;
		cfg.cbs.save_bond = save_bond_fs;
		cfg.cbs.on_disconnected = on_jc2_disconnected;
		// task context (jc2_poll), so it may call into the haptics engine
		cfg.cbs.on_rumble = on_jc2_rumble;
		jc2_init(&s_jc2, &cfg);
		if (s_profile != JC2_PROFILE_JOYCON) {
			// serial in the genuine form, from the chip ID
			char serial[16] = {};
			const uint32_t id0 = NRF_FICR->DEVICEID[0];
			const uint32_t id1 = NRF_FICR->DEVICEID[1];
			memcpy(serial,
			       s_profile == JC2_PROFILE_NSO_GC ? "HHW5" :
								 "HEW1",
			       4);
			uint64_t v = (((uint64_t)id1 << 32) | id0) ^ 0x5A5Au;
			for (int i = 13; i >= 4; i--) {
				serial[i] = (char)('0' + v % 10u);
				v /= 10u;
			}
			memset(&s_ns2, 0, sizeof s_ns2);
			ns2Init(&s_ns2.dev,
				s_profile == JC2_PROFILE_NSO_GC ? NS2_PAD_GC :
								  NS2_PAD_PRO2,
				NS2_TRANSPORT_BLE, serial,
				s_jc2.proto.mac[JC2_SIDE_RIGHT]);
			// a known console: its address and LTK as bonded
			ns2BleRestoreBond(&s_ns2, &s_jc2.proto.bond,
					  JC2_SIDE_RIGHT);
		}
		jc2MotionReset(&s_motion);
		s_jc2_inited = true;
	}
	jc2_start(&s_jc2, (uint32_t)now_ms);
	// Keep OpenPuck fault-diag timers below priority-0 BLE radio IRQs.
	NVIC_SetPriority(WDT_IRQn, 2);
	NVIC_SetPriority(TIMER4_IRQn, 2);
	// TODO(fw-update interlock): fw_update.cpp's NVMC erase/write (fwupBegin /
	// fwupChunk / fwupEnd, ~85 ms CPU halt per page) can run from the WebUSB
	// staging path while these priority-0 radio ISRs are live, and the WDT at
	// priority 2 cannot preempt priority 0. upstream/ble-test 5681908 solves
	// this with bleShutdownForUpdate(); libjoycon2 v0.1.0 exposes no full
	// radio shutdown and the vendor copy must stay unmodified, so no clean
	// interlock exists in this port yet (docs/archive/audit/joycon2-ble.md risk 2).
	// Do NOT fake one here.
	jc2EsbCoexOnBleStart(was_link_up);
}
#endif

// The Joy-Con 2-only targets (remap.h REMAP_CODE_JC2_*), in code order
static const uint32_t JC2_ONLY_BTN[] = { JC2_BTN_L_SL, JC2_BTN_L_SR,
					 JC2_BTN_R_SL, JC2_BTN_R_SR,
					 JC2_BTN_CHAT };

uint32_t ns2HostButtons(uint8_t slot, uint32_t raw)
{
	uint32_t b = shortcutHostButtonsParked(slot, raw);
	if ((raw & CHORD_BACK4) != CHORD_BACK4)
		return b;
	// The four back buttons are the Joy-Con 2 rail buttons by default, and all of them together is a real
	// console input: they stay, unless a profile switch parked them. What is pressed with them never is, also
	// with the mode shortcuts off (back 4 + A still leaves the Bluetooth modes then).
	b |= CHORD_BACK4 & ~g_paddlePark[slot];
	return b & ~(uint32_t)(TB_A | TB_B | TB_X | TB_Y | TB_DUP | TB_DDN |
			       TB_DLF | TB_DRT);
}

jc2_input_t jc2InputFromSlot(uint8_t slot)
{
	return jc2InputFromSlotEx(slot, 0u);
}

jc2_input_t jc2InputFromSlotEx(uint8_t slot, uint32_t strip)
{
	if (slot >= NSLOT)
		slot = 0u;
	const PuckInput &in = g_in[slot];
	jc2_input_t out;
	memset(&out, 0, sizeof(out));

	// strip: sources the caller presses natively (the Pro Controller 2's
	// GL / GR, nintendo_input.cpp) and that the map must not see
	uint32_t raw_b = in.buttons & ~strip;
	// Quick Access + Select is its own button (g_qamSelect), as in the
	// other emulated modes: neither of the two presses its own mapping
	const bool qamSelect = qamSelectShortcut(slot, raw_b);
	raw_b &= ns2HostButtons(slot, in.buttons);
	if (qamSelect)
		raw_b &= ~(uint32_t)TB_QAM;

	// A source set to a Joy-Con 2-only button (a rail button, GameChat)
	// presses it here; remapButtons() reads those codes as none.
	uint32_t b = 0u;
	for (uint8_t s = 0; s < RS_COUNT; s++) {
		const uint8_t t = g_btnMap.target[s];
		if (t >= REMAP_CODE_JC2_L_SL && t <= REMAP_CODE_JC2_MAX &&
		    (raw_b & remapSourceTb(s)))
			b |= JC2_ONLY_BTN[t - REMAP_CODE_JC2_L_SL];
	}

	// The active Joy-Con 2 profile (btnmap.h BM_JC2); the Nintendo layout
	// is part of the map, so the Steam positions below map straight to the
	// Joy-Con 2 buttons.
	bool capture = false;
	uint32_t m = remapButtons(raw_b, &capture);
	if (qamSelect) {
		if (g_qamSelect >= REMAP_CODE_JC2_L_SL &&
		    g_qamSelect <= REMAP_CODE_JC2_MAX) {
			b |= JC2_ONLY_BTN[g_qamSelect - REMAP_CODE_JC2_L_SL];
		} else {
			const RemapTarget t = remapTarget(
				g_qamSelect, remapFacesSwapped(g_btnMap));
			m |= t.tb;
			capture |= t.capture;
		}
	}
	if (m & TB_A)
		b |= JC2_BTN_A;
	if (m & TB_B)
		b |= JC2_BTN_B;
	if (m & TB_X)
		b |= JC2_BTN_X;
	if (m & TB_Y)
		b |= JC2_BTN_Y;
	if (m & TB_LB)
		b |= JC2_BTN_L;
	if (m & TB_RB)
		b |= JC2_BTN_R;
	// the GameCube modes (gcInputFromSlot builds on this) keep their triggers analog with their own end click
	// and its pulse: the Switch ZL / ZR press point would click the trackpad a second time, near the top
	const uint8_t zlr =
		modeIsGc(g_usbMode) ? 0u : digTrigButtons(slot, in.lt, in.rt);
	if ((m & TB_L2) || (zlr & 1u))
		b |= JC2_BTN_ZL;
	if ((m & TB_R2) || (zlr & 2u))
		b |= JC2_BTN_ZR;
	if (m & TB_VIEW)
		b |= JC2_BTN_PLUS;
	if (m & TB_MENU)
		b |= JC2_BTN_MINUS;
	if (m & TB_L3)
		b |= JC2_BTN_L3;
	if (m & TB_R3)
		b |= JC2_BTN_R3;
	if (m & TB_STEAM)
		b |= JC2_BTN_HOME;
	if (m & TB_DUP)
		b |= JC2_BTN_UP;
	if (m & TB_DDN)
		b |= JC2_BTN_DOWN;
	if (m & TB_DLF)
		b |= JC2_BTN_LEFT;
	if (m & TB_DRT)
		b |= JC2_BTN_RIGHT;
	if (capture)
		b |= JC2_BTN_CAPTURE;
	// a pad set to Mouse is that Joy-Con 2's mouse, so its click is the
	// mouse button (R, L); otherwise it is the stick click on that side
	// (nothing while the touchpad toggle has the mouse off)
	const uint32_t mouse_r = g_touchpadDisabled ? 0u : JC2_BTN_R;
	const uint32_t mouse_l = g_touchpadDisabled ? 0u : JC2_BTN_L;
	if (m & TB_RPADC)
		b |= (g_padStick[1] == PS_MOUSE) ? mouse_r : JC2_BTN_R3;
	if (m & TB_LPADC)
		b |= (g_padStick[0] == PS_MOUSE) ? mouse_l : JC2_BTN_L3;
	out.buttons = b;

	int16_t lx = in.lx;
	int16_t ly = in.ly;
	int16_t rx = in.rx;
	int16_t ry = in.ry;
	slotSticks(slot, &lx, &ly, &rx, &ry);
	out.lx = lx;
	out.ly = ly;
	out.rx = rx;
	out.ry = ry;
	out.left_trigger = in.lt;
	out.right_trigger = in.rt;

	// Rotate SC2 IMU into Switch frame (SwitchX <- +gy, SwitchY <- -gx,
	// SwitchZ <- +gz) and divide SC2 +/-2g accel by 4 so 1g == 4096.
	// the grip gyro gate and dampening, as in the other emulated modes
	const GyroRates gr = gyroSlotRates(slot);
	int32_t neg_ax = -(int32_t)in.ax;
	int32_t neg_gx = -(int32_t)gr.gx;
	out.accel_x = (int16_t)(in.ay / JC2_SW_ACCEL_DIV);
	out.accel_y = (int16_t)(neg_ax / JC2_SW_ACCEL_DIV);
	out.accel_z = (int16_t)(in.az / JC2_SW_ACCEL_DIV);

	// the Switch Pro mode's corrected trim; its legacy option was never
	// loaded in this mode (swProLoadCfg runs in Switch Pro mode only)
	int32_t groll = (gr.gy * 4) / 5;
	int32_t gpitch = (neg_gx * 9) / 10;
	int32_t gyaw = (gr.gz * 9) / 10;
	out.gyro_x = (int16_t)groll;
	out.gyro_y = (int16_t)gpitch;
	out.gyro_z = (int16_t)gyaw;

	uint8_t pct = g_battery[slot];
	out.battery_mv = pct ? (uint16_t)(3300u + (uint16_t)pct * 9u) : 4000u;
	out.charge_state = (g_batteryState[slot] == 2u) ? 1u : 0u;
	return out;
}

void jc2TriggerPairing(bool clear_bonds)
{
#if !defined(OPK_HOST_TEST)
	unsigned long now = millis();
	ensure_ble_started(now);
	jc2_start_pairing(&s_jc2, clear_bonds, (uint32_t)now);
#else
	(void)clear_bonds;
#endif
}

void jc2PulseGripLR(uint32_t duration_ms)
{
#if !defined(OPK_HOST_TEST)
	jc2_pulse_grip_lr(&s_jc2, (uint32_t)millis(), duration_ms);
#else
	(void)duration_ms;
#endif
}

// ---- WebUSB v31 interface contract (called from webusb_config.cpp) ----

void jc2UsbPairingTrigger(uint8_t action)
{
#if !defined(OPK_HOST_TEST)
	if (action == 1u)
		jc2TriggerPairing(true); // fresh L+R pairing, bonds cleared
	else if (action == 2u)
		jc2PulseGripLR(3000u); // Switch 2 "Change Grip/Order" pulse
#else
	(void)action;
#endif
}

uint8_t jc2UsbStatusNibble(void)
{
#if !defined(OPK_HOST_TEST)
	if (!jc2_is_started(&s_jc2))
		return 0u;
	jc2_status_t st;
	jc2_get_status(&s_jc2, &st);
	uint8_t n = 0u;
	if (st.connected[JC2_SIDE_LEFT])
		n |= 0x01u;
	if (st.connected[JC2_SIDE_RIGHT])
		n |= 0x02u;
	// pairing = advertising without a bonded-reconnect flag (fresh pairing session)
	if (st.advertising && !st.adv_reconnect[JC2_SIDE_RIGHT] &&
	    !st.adv_reconnect[JC2_SIDE_LEFT])
		n |= 0x04u;
	if (st.secured[JC2_SIDE_RIGHT] || st.secured[JC2_SIDE_LEFT])
		n |= 0x08u;
	return n;
#else
	return 0u;
#endif
}

bool jc2UsbStatusFrame(uint8_t out[9])
{
#if !defined(OPK_HOST_TEST)
	if (!out || !jc2_is_started(&s_jc2))
		return false;
	jc2_status_t st;
	jc2_get_status(&s_jc2, &st);
	out[0] = 1u; // frame version
	out[1] = st.connected[JC2_SIDE_LEFT] ? 1u : 0u;
	out[2] = st.connected[JC2_SIDE_RIGHT] ? 1u : 0u;
	out[3] = st.secured[JC2_SIDE_LEFT] ? 1u : 0u;
	out[4] = st.secured[JC2_SIDE_RIGHT] ? 1u : 0u;
	out[5] = st.has_ltk[JC2_SIDE_LEFT] ? 1u : 0u;
	out[6] = st.has_ltk[JC2_SIDE_RIGHT] ? 1u : 0u;
	// connection interval in 1.25 ms units (Switch 2 asks for ci=4 -> 5.0 ms)
	out[7] = (uint8_t)(st.link[JC2_SIDE_LEFT].conn_interval_125 & 0xFFu);
	out[8] = (uint8_t)(st.link[JC2_SIDE_RIGHT].conn_interval_125 & 0xFFu);
	return true;
#else
	(void)out;
	return false;
#endif
}

#if !defined(OPK_HOST_TEST)
static void print_ble_status(void)
{
	jc2_status_t st;
	jc2_get_status(&s_jc2, &st);

	Serial.printf(
		"# JC2_STATUS ble=%u adv=%u side=%c rec=%u/%u connR=%d connL=%d "
		"in08R=%u in08L=%u sec=%u/%u ltk=%u/%u ep=%u lastCmd=%02X:%02X "
		"cmdCnt=%lu macR=%02X:%02X:%02X:%02X:%02X:%02X "
		"macL=%02X:%02X:%02X:%02X:%02X:%02X\n",
		st.started ? 1u : 0u, st.advertising ? 1u : 0u,
		st.adv_side == JC2_SIDE_RIGHT ? 'R' : 'L',
		st.adv_reconnect[0] ? 1u : 0u, st.adv_reconnect[1] ? 1u : 0u,
		st.connected[0] ? 0 : -1, st.connected[1] ? 1 : -1,
		st.streaming[0] ? 1u : 0u, st.streaming[1] ? 1u : 0u,
		st.secured[0] ? 1u : 0u, st.secured[1] ? 1u : 0u,
		st.has_ltk[0] ? 1u : 0u, st.has_ltk[1] ? 1u : 0u, st.mac_epoch,
		st.last_cmd_id, st.last_sub_id, (unsigned long)st.cmd_count,
		st.mac[0][5], st.mac[0][4], st.mac[0][3], st.mac[0][2],
		st.mac[0][1], st.mac[0][0], st.mac[1][5], st.mac[1][4],
		st.mac[1][3], st.mac[1][2], st.mac[1][1], st.mac[1][0]);

	const jc2_link_diag_t &dr = st.link[0];
	const jc2_link_diag_t &dl = st.link[1];
	Serial.printf(
		"# JC2_LINK R(ci=%u lat=%u sup=%u phy=%u/%u dle=%u mtu=%u "
		"txHz=%u/%u ok=%lu drop=%lu disc=%u:0x%02X) "
		"L(ci=%u lat=%u sup=%u phy=%u/%u dle=%u mtu=%u txHz=%u/%u "
		"ok=%lu drop=%lu disc=%u:0x%02X)\n",
		dr.conn_interval_125, dr.slave_latency, dr.sup_timeout_10ms,
		dr.phy_tx, dr.phy_rx, dr.dle_tx_octets, dr.mtu, dr.tx_hz,
		dr.evt_hz, (unsigned long)dr.hvx_ok, (unsigned long)dr.hvx_drop,
		dr.disc_cnt, dr.last_disc_reason, dl.conn_interval_125,
		dl.slave_latency, dl.sup_timeout_10ms, dl.phy_tx, dl.phy_rx,
		dl.dle_tx_octets, dl.mtu, dl.tx_hz, dl.evt_hz,
		(unsigned long)dl.hvx_ok, (unsigned long)dl.hvx_drop,
		dl.disc_cnt, dl.last_disc_reason);

	jc2EsbCoexPrintStatus();
}
#endif

bool jc2HandleConsoleCmd(const char *line)
{
	if (!line)
		return false;
#if !defined(OPK_HOST_TEST)
	if (!strcmp(line, "JC2_STATUS")) {
		print_ble_status();
		return true;
	}
	// JC2_IMU prints the per-side axis signs; JC2_IMU R +-- (or L) sets
	// them for this session, for checking the IMU directions on a console.
	// An optional fourth sign sets that side's mouse-pose gravity on X.
	if (!strncmp(line, "JC2_IMU", 7)) {
		const char *a = line + 7;
		while (*a == ' ')
			a++;
		if ((a[0] == 'R' || a[0] == 'L') && a[1] == ' ') {
			uint8_t side = a[0] == 'R' ? JC2_MOTION_RIGHT :
						     JC2_MOTION_LEFT;
			uint8_t i = 0;
			for (; i < 3 && a[2 + i]; i++)
				g_jc2ImuSign[side][i] = a[2 + i] == '-' ? -1 :
									  1;
			if (i == 3 && (a[5] == '+' || a[5] == '-'))
				g_jc2MousePoseX[side] = a[5] == '-' ? -1 : 1;
		}
		for (uint8_t s = 0; s < JC2_MOTION_SIDES; s++)
			Serial.printf(
				"# JC2_IMU %c %c%c%c%c (mouse pose %cX)\n",
				s ? 'L' : 'R',
				g_jc2ImuSign[s][0] < 0 ? '-' : '+',
				g_jc2ImuSign[s][1] < 0 ? '-' : '+',
				g_jc2ImuSign[s][2] < 0 ? '-' : '+',
				g_jc2MousePoseX[s] < 0 ? '-' : '+',
				g_jc2MousePoseX[s] < 0 ? '-' : '+');
		return true;
	}
	if (!strcmp(line, "JC2_PAIR")) {
		jc2TriggerPairing(true);
		jc2PulseGripLR(3000u);
		Serial.println("# JC2_PAIR: fresh L+R pairing + L+R pulse");
		return true;
	}
#endif
	return false;
}

bool JoyCon2BleController::pollRadioCoex()
{
#if !defined(OPK_HOST_TEST)
	if (!jc2_is_started(&s_jc2))
		return false;
	jc2_ll_poll();
	jc2EsbCoexStep(jc2_is_ready(&s_jc2), on_slot_drop);
	return true;
#else
	return false;
#endif
}

void JoyCon2BleController::begin()
{
#if !defined(OPK_HOST_TEST)
	USBDevice.setID(0x057E, 0x2066);
	USBDevice.setManufacturerDescriptor("Nintendo Co., Ltd.");
	// modes 17 / 27 keep the mode-14 USB identity (CDC + WebUSB, no
	// gamepad interface): 057E:2069 / 2073 on USB would invite host
	// drivers to claim a Pro Controller 2's command interface
	USBDevice.setProductDescriptor(g_usbMode == MODE_SW_PRO2_BLE ?
					       "OpenPuck Pro Controller 2 BLE" :
				       g_usbMode == MODE_NSO_GC_BLE ?
					       "OpenPuck GameCube BLE" :
					       "OpenPuck Joy-Con 2 BLE");
#endif
}

void JoyCon2BleController::task()
{
#if !defined(OPK_HOST_TEST)
	unsigned long now = millis();
	if (!jc2_is_started(&s_jc2) && now >= 1500u)
		ensure_ble_started(now);
	if (jc2_is_started(&s_jc2))
		jc2_poll(&s_jc2, (uint32_t)now);
	// Safe window (no JC2 link up) for the deferred bond flash write.
	flush_pending_bond();

	if ((unsigned long)(now - s_last_stream_ms) < 1u)
		return;
	s_last_stream_ms = now;

	uint8_t slot =
		(g_curSlot >= 0 && g_curSlot < NSLOT) ? (uint8_t)g_curSlot : 0u;
	const PuckInput &raw_in = g_in[slot];
	jc2_input_t in =
		s_profile == JC2_PROFILE_PRO2	? ns2Pro2InputFromSlot(slot) :
		s_profile == JC2_PROFILE_NSO_GC ? gcInputFromSlot(slot) :
						  jc2InputFromSlot(slot);

	// L+R hold (80 ms) wakes BLE advertising; Steam+View hold (1 s) re-pairs.
	uint32_t lr_chord = TB_LB | TB_RB;
	if (anySlotLinkUp() && (raw_in.buttons & lr_chord) == lr_chord) {
		if (s_lr_hold_start_ms == 0u)
			s_lr_hold_start_ms = now;
		else if ((unsigned long)(now - s_lr_hold_start_ms) >= 80u)
			ensure_ble_started(now);
	} else {
		s_lr_hold_start_ms = 0u;
	}

	uint32_t pair_chord = TB_STEAM | TB_VIEW;
	if ((raw_in.buttons & pair_chord) == pair_chord) {
		if (s_pair_chord_start_ms == 0u)
			s_pair_chord_start_ms = now;
		else if (!s_pair_chord_fired &&
			 (unsigned long)(now - s_pair_chord_start_ms) >=
				 1000u) {
			s_pair_chord_fired = true;
			jc2TriggerPairing(true);
		}
	} else {
		s_pair_chord_start_ms = 0u;
		s_pair_chord_fired = false;
	}

	// Each trackpad set to Mouse drives the optical mouse of the Joy-Con
	// on its own side: right pad -> Joy-Con 2 R, left pad -> Joy-Con 2 L.
	bool r_pad_m = !g_touchpadDisabled && (g_padStick[1] == PS_MOUSE) &&
		       ((raw_in.buttons & (TB_RPADT | TB_RPADC)) != 0u);
	bool l_pad_m = !g_touchpadDisabled && (g_padStick[0] == PS_MOUSE) &&
		       ((raw_in.buttons & (TB_LPADT | TB_LPADC)) != 0u);

	// Suppress minor right-stick thumb brushes while using right pad mouse.
	if (r_pad_m && abs((int)in.rx) < 10000 && abs((int)in.ry) < 10000) {
		in.rx = 0;
		in.ry = 0;
	}

	// Clicks damp the pointer on the side whose buttons they are.
	bool r_click = (raw_in.buttons &
			(TB_RPADC | TB_A | TB_B | TB_RB | TB_R2)) != 0u ||
		       digTrigStep(false, raw_in.rt, g_digTrigPct);
	bool l_click = (raw_in.buttons & (TB_LPADC | TB_LB | TB_L2)) != 0u ||
		       digTrigStep(false, raw_in.lt, g_digTrigPct);

	// Cancel surface linger only on deliberate deflection of that side's
	// stick, so the other stick stays free for movement while aiming.
	bool r_cancel = abs((int)in.rx) > 9000 || abs((int)in.ry) > 9000;
	bool l_cancel = abs((int)in.lx) > 9000 || abs((int)in.ly) > 9000;

	uint32_t pad_seq = jc2EsbCoexPadSampleSeq(slot);
	if (g_padStick[1] == PS_MOUSE)
		in.mouse_on_surface = jc2PadMouseStep(
			&s_pad_mouse[slot][JC2_SIDE_RIGHT], r_pad_m, 1u,
			raw_in.rpx, raw_in.rpy, pad_seq, r_click, r_cancel,
			(uint32_t)now, g_mDiv, g_mFric, &in.mouse_dx,
			&in.mouse_dy);
	else
		jc2PadMouseReset(&s_pad_mouse[slot][JC2_SIDE_RIGHT]);
	if (g_padStick[0] == PS_MOUSE)
		in.mouse_l_on_surface = jc2PadMouseStep(
			&s_pad_mouse[slot][JC2_SIDE_LEFT], l_pad_m, 0u,
			raw_in.lpx, raw_in.lpy, pad_seq, l_click, l_cancel,
			(uint32_t)now, g_mDiv, g_mFric, &in.mouse_l_dx,
			&in.mouse_l_dy);
	else
		jc2PadMouseReset(&s_pad_mouse[slot][JC2_SIDE_LEFT]);

	// Live IMU in the console report. The console accepts mouse input only
	// while a Joy-Con lies on its side, so while a pad drives a side's mouse
	// that side reports the lying-on-its-side pose (jc2_motion.cpp). All-zero accel = the controller is not
	// streaming IMU yet: keep libjoycon2's captured samples.
	// the gated rates: with the grip gate closed the reported orientation
	// holds still, which is what a gated gyro looks like to the console
	const GyroRates gr = gyroSlotRates(slot);
	const int16_t gyr[3] = { gr.gx, gr.gy, gr.gz };
	const int16_t acc[3] = { raw_in.ax, raw_in.ay, raw_in.az };
	bool mouse_lock[JC2_MOTION_SIDES];
	mouse_lock[JC2_MOTION_RIGHT] = in.mouse_on_surface;
	mouse_lock[JC2_MOTION_LEFT] = in.mouse_l_on_surface;
	jc2MotionStep(&s_motion, gyr, mouse_lock, (uint32_t)micros());
	in.motion_live = raw_in.ax || raw_in.ay || raw_in.az;
	if (in.motion_live) {
		jc2MotionEncode(&s_motion, JC2_SIDE_RIGHT, acc,
				in.motion0c[JC2_SIDE_RIGHT]);
		jc2MotionEncode(&s_motion, JC2_SIDE_LEFT, acc,
				in.motion0c[JC2_SIDE_LEFT]);
	}
	rumble_task(slot, now);

	jc2_set_input(&s_jc2, &in);
#endif
}
