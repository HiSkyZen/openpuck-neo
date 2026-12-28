// ns2_wake.cpp -- see ns2_wake.h
#include "ns2_wake.h"
#include "bonds.h"
#include "btnmap.h"
#include "config.h"
#include "haptics.h"
#include "jc2_esb_coex.h"
#include "ns2_ble_dev.h"
#include "rf_link.h"
#include "src/libjoycon2/jc2_ll.h"
#include <string.h>

#if !defined(OPK_HOST_TEST)
#include <nrf.h>
#endif

uint8_t g_ns2Wake = 1;

// HOME, the wait until the lock screen takes input, then B until it is gone (it wants one button three times)
#define HOME_MS 240u
#define LOCK_MS 3030u
#define PRESS_MS 120u
#define PAUSE_MS 150u
#define PRESSES 4u
#define SETTLE_MS 450u
static_assert(LOCK_MS + PRESSES * (PRESS_MS + PAUSE_MS) + SETTLE_MS ==
		      NS2_WAKE_UNLOCK_MS,
	      "the unlock sequence and its length");

static Ns2WakeState s_state;
static bool s_want;
static uint32_t s_sinceMs;
static uint8_t s_slot;

uint32_t ns2WakeUnlockButtons(uint32_t t)
{
	if (t < HOME_MS)
		return JC2_BTN_HOME;
	if (t < LOCK_MS)
		return 0;
	t -= LOCK_MS;
	if (t >= PRESSES * (PRESS_MS + PAUSE_MS))
		return 0;
	return t % (PRESS_MS + PAUSE_MS) < PRESS_MS ? JC2_BTN_B : 0;
}

// The saved pairing a USB mode wakes with: its own controller's first, the Joy-Con 2 (R) as the proven one next.
static uint8_t pickKind()
{
	static const uint8_t ORDER[3][NS2_BOND_KINDS] = {
		{ NS2_BOND_JOYCON, NS2_BOND_PRO2, NS2_BOND_GC },
		{ NS2_BOND_PRO2, NS2_BOND_JOYCON, NS2_BOND_GC },
		{ NS2_BOND_GC, NS2_BOND_JOYCON, NS2_BOND_PRO2 },
	};
	const uint8_t *o;
	switch (g_usbMode) {
	case MODE_SW_PRO:
		o = ORDER[0];
		break;
	case MODE_SW_PRO2_USB:
		o = ORDER[1];
		break;
	case MODE_NSO_GC_USB:
		o = ORDER[2];
		break;
	default:
		return NS2_BOND_KINDS;
	}
	for (uint8_t i = 0; i < NS2_BOND_KINDS; i++) {
		jc2_bond_t b;
		if (ns2BondLoad(o[i], &b) && b.has_host &&
		    b.has_ltk[JC2_SIDE_RIGHT])
			return o[i];
	}
	return NS2_BOND_KINDS;
}

bool ns2WakeAvailable()
{
	if (!g_ns2Wake)
		return false;
	if (modeIsNs2Ble(g_usbMode))
		return jc2_is_started(&g_ns2Jc2) && !ns2BleLinkUp() &&
		       ns2BondPaired(&g_ns2Jc2.proto.bond);
	return pickKind() < NS2_BOND_KINDS;
}

Ns2WakeState ns2WakeState()
{
	return s_state;
}

bool ns2WakeRequest()
{
	if (!ns2WakeAvailable())
		return false;
	if (s_state == NS2_WAKE_IDLE)
		s_want = true;
	return true;
}

static bool s_holds[NSLOT];

bool ns2WakeHolds(uint8_t slot)
{
	return slot < NSLOT && s_holds[slot];
}

bool ns2WakeInput(uint8_t slot, uint32_t buttons, uint32_t now)
{
	static uint32_t since[NSLOT];
	static bool held[NSLOT], fired[NSLOT];
	if (slot >= NSLOT)
		return false;
	if ((buttons & NS2_WAKE_CHORD) != NS2_WAKE_CHORD) {
		held[slot] = fired[slot] = s_holds[slot] = false;
		return false;
	}
	if (!held[slot]) {
		held[slot] = true;
		since[slot] = now;
		s_holds[slot] = ns2WakeAvailable();
	}
	if (!s_holds[slot])
		return false;
	g_paddlePark[slot] |= NS2_WAKE_CHORD;
	if (fired[slot] || (uint32_t)(now - since[slot]) < NS2_WAKE_HOLD_MS)
		return false;
	fired[slot] = true;
	if (s_state != NS2_WAKE_IDLE || !ns2WakeRequest())
		return false;
	s_slot = slot;
	return true;
}

void ns2WakeBleTask(uint32_t now)
{
	if (!jc2_is_started(&g_ns2Jc2))
		return;
	if (s_want) {
		s_want = false;
		jc2_request_wake(&g_ns2Jc2, true, now);
		s_sinceMs = now;
		s_state = NS2_WAKE_CALLING;
	}
	// the byte may not stay: the console would wake again each time it goes to sleep
	if (s_state == NS2_WAKE_CALLING &&
	    (ns2BleLinkUp() ||
	     (uint32_t)(now - s_sinceMs) >= NS2_WAKE_GIVEUP_MS)) {
		jc2_request_wake(&g_ns2Jc2, false, now);
		s_state = NS2_WAKE_IDLE;
	}
}

static void leave(uint32_t now)
{
	jc2_halt(&g_ns2Jc2);
	s_sinceMs = now;
	s_state = NS2_WAKE_LEAVING;
}

static void begin(uint32_t now)
{
	const uint8_t kind = pickKind();
	if (kind >= NS2_BOND_KINDS || !g_ns2Wake)
		return;
	const bool linked = anySlotLinkUp();
	jc2_config_t cfg;
	ns2BleDevConfig(&g_ns2Dev, kind, &cfg);
	cfg.mode = JC2_MODE_RIGHT_ONLY;
	ns2BleDevInit(&g_ns2Dev, &cfg, &g_ns2Jc2);
	jc2_request_wake(&g_ns2Jc2, true, now);
	ns2BleDevStart(&g_ns2Jc2, now);
	jc2EsbCoexOnBleStart(linked);
	s_sinceMs = now;
	s_state = NS2_WAKE_CALLING;
}

static void radioBack()
{
	s_state = NS2_WAKE_IDLE;
#if !defined(OPK_HOST_TEST)
	// what the Bluetooth link layer leaves behind and the ESB code does not set itself: with an inter-frame
	// space the receiver would open too late for the controller's reply
	NRF_RADIO->INTENCLR = 0xFFFFFFFFu;
	NRF_RADIO->SHORTS = 0;
	NRF_RADIO->TIFS = 0;
#endif
}

static jc2_input_t unlockInput(uint32_t t)
{
	jc2_input_t in;
	memset(&in, 0, sizeof in);
	in.buttons = ns2WakeUnlockButtons(t);
	in.accel_z = (int16_t)JC2_ACCEL_1G; // lying still
	const uint8_t pct = g_battery[s_slot];
	in.battery_mv = pct ? (uint16_t)(3300u + pct * 9u) : 4000u;
	in.charge_state = g_batteryState[s_slot] == 2u ? 1u : 0u;
	return in;
}

bool ns2WakeUsbTask(uint32_t now)
{
	if (s_state == NS2_WAKE_IDLE) {
		// an RF channel move first: its timing is the shared link task's
		if (!s_want || rfChannelHandoffHostGrace(s_slot))
			return false;
		s_want = false;
		begin(now);
		if (s_state == NS2_WAKE_IDLE)
			return false;
	}
	jc2_poll(&g_ns2Jc2, now);
	jc2_ll_poll();
	jc2_status_t st;
	jc2_get_status(&g_ns2Jc2, &st);
	const bool link = st.connected[JC2_SIDE_RIGHT];
	const uint32_t t = now - s_sinceMs;
	switch (s_state) {
	case NS2_WAKE_CALLING:
		if (link && st.streaming[JC2_SIDE_RIGHT]) {
			s_sinceMs = now;
			s_state = NS2_WAKE_UNLOCKING;
		} else if (t >= NS2_WAKE_GIVEUP_MS) {
			leave(now);
		}
		break;
	case NS2_WAKE_UNLOCKING: {
		const jc2_input_t in = unlockInput(t);
		jc2_set_input(&g_ns2Jc2, &in);
		if (!link || t >= NS2_WAKE_UNLOCK_MS)
			leave(now);
		break;
	}
	default:
		// a console that no longer listens ends with the link's supervision timeout; the radio has one owner
		if (!link) {
			radioBack();
			return false;
		}
	}
	jc2EsbCoexStep(st.game_ready, nullptr);
	return true;
}
