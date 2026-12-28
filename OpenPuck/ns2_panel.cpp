// ns2_panel.cpp -- see ns2_panel.h
#include "ns2_panel.h"
#include "config.h"
#include "ns2_ble_dev.h"
#include "ns2_wake.h"
#include "src/libjoycon2/jc2_ll.h"
#include <Arduino.h> // millis
#include <string.h>

#define BOND_LEN 48
static_assert(sizeof(jc2_bond_t) == BOND_LEN, "the pairing on the wire");

// The kind whose Bluetooth mode is running, or NS2_BOND_KINDS.
static uint8_t liveKind()
{
	return jc2_is_started(&g_ns2Jc2) ? ns2BondKindForMode(g_usbMode) :
					   (uint8_t)NS2_BOND_KINDS;
}

static uint8_t status(uint8_t *f)
{
	jc2_status_t st;
	jc2_get_status(&g_ns2Jc2, &st);
	const uint8_t live = liveKind();
	memset(f, 0, NS2P_STATUS_LEN);
	f[0] = 0xC0;
	f[1] = NS2P_STATUS_LEN - 2;
	uint8_t *p = f + 2;
	p[0] = 1; // version
	p[1] = live;
	p[2] = (uint8_t)((st.started && st.advertising ? 0x01 : 0) |
			 (live < NS2_BOND_KINDS && st.pairing ? 0x02 : 0) |
			 (st.game_ready ? 0x04 : 0) | (g_ns2Wake ? 0x08 : 0) |
			 (ns2WakeAvailable() ? 0x10 : 0) |
			 (st.pairing_kept ? 0x20 : 0) |
			 (modeIsNs2Ble(g_usbMode) ? 0x40 : 0));
	p[3] = ns2WakeState();
	p[4] = (uint8_t)st.pairing_left_s;
	p[5] = (uint8_t)(st.pairing_left_s >> 8);
	for (uint8_t s = 0; s < JC2_MAX_LINKS; s++) {
		const jc2_link_diag_t &d = st.link[s];
		uint8_t *q = p + 6 + 4 * s;
		q[0] = (uint8_t)((st.connected[s] ? 1 : 0) |
				 (st.secured[s] ? 2 : 0) |
				 (st.streaming[s] ? 4 : 0));
		q[1] = (uint8_t)(st.connected[s] ? d.conn_interval_125 : 0);
		q[2] = d.last_disc_reason;
		q[3] = d.disc_cnt;
	}
	for (uint8_t k = 0; k < NS2_BOND_KINDS; k++) {
		jc2_bond_t b;
		uint8_t *q = p + 14 + 4 * k;
		if (!ns2BondLoad(k, &b))
			continue;
		q[0] = (uint8_t)((b.has_ltk[JC2_SIDE_RIGHT] ? 1 : 0) |
				 (b.has_ltk[JC2_SIDE_LEFT] ? 2 : 0) |
				 (b.has_host ? 4 : 0));
		// enough of the console's address to tell two consoles apart
		q[1] = b.has_host ? b.host_addr[1] : 0;
		q[2] = b.has_host ? b.host_addr[0] : 0;
		q[3] = b.mac_epoch;
	}
	return NS2P_STATUS_LEN;
}

static void forget(uint8_t kind)
{
	if (kind == liveKind()) {
		jc2_forget(&g_ns2Jc2, millis());
		// the links it ended may last a moment longer; the journal takes the save next to them
		jc2_save_now(&g_ns2Jc2);
		return;
	}
	jc2_bond_t b;
	if (!ns2BondLoad(kind, &b) || !ns2BondPaired(&b))
		return;
	// the next address: the console may still know the old one and would not offer to pair it again
	const uint8_t epoch = (uint8_t)(b.mac_epoch + 1u);
	const uint32_t magic = b.magic;
	memset(&b, 0, sizeof b);
	b.magic = magic;
	b.mac_epoch = epoch;
	(void)ns2BondSave(kind, &b);
}

uint8_t ns2PanelOp(uint8_t action, uint8_t kind, uint8_t *out)
{
	const bool live = kind < NS2_BOND_KINDS && kind == liveKind();
	switch (action) {
	case NS2P_PAIR:
		if (live)
			jc2_start_pairing(&g_ns2Jc2, true, millis());
		break;
	case NS2P_CANCEL:
		if (live)
			(void)jc2_cancel_pairing(&g_ns2Jc2, millis());
		break;
	case NS2P_DELETE:
		if (kind < NS2_BOND_KINDS)
			forget(kind);
		break;
	case NS2P_GRIP:
		if (live)
			jc2_pulse_grip_lr(&g_ns2Jc2, millis(), 3000u);
		break;
	case NS2P_WAKE:
		(void)ns2WakeRequest();
		break;
	case NS2P_EXPORT: {
		if (kind >= NS2_BOND_KINDS)
			break;
		memset(out, 0, NS2P_EXPORT_LEN);
		out[0] = 0xC1;
		out[1] = NS2P_EXPORT_LEN - 2;
		out[2] = kind;
		jc2_bond_t b;
		if (ns2BondLoad(kind, &b) && ns2BondPaired(&b)) {
			out[3] = 1;
			ns2BondBaseMac(kind, out + 4);
			memcpy(out + 10, &b, BOND_LEN);
		}
		return NS2P_EXPORT_LEN;
	}
	default:
		break;
	}
	return status(out);
}

uint8_t ns2PanelImport(const uint8_t *in, uint8_t *out)
{
	const uint8_t kind = in[0];
	uint8_t mac[6];
	jc2_bond_t b;
	memcpy(&b, in + 7, BOND_LEN);
	if (kind < NS2_BOND_KINDS) {
		ns2BondBaseMac(kind, mac);
		if (!memcmp(mac, in + 1, 6) && ns2BondValid(&b) &&
		    ns2BondPaired(&b) && ns2BondSave(kind, &b) &&
		    kind == liveKind())
			// what the running device holds must not go over it at the reboot
			g_ns2Jc2.bond_dirty = false;
	}
	return status(out);
}
