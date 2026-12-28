// ns2_ble_dev.cpp -- see ns2_ble_dev.h
#include "ns2_ble_dev.h"
#include "settings_journal.h"
#include "src/libjoycon2/jc2_ll.h"
#include "src/libjoycon2/jc2_profile.h"
#include <string.h>

#if !defined(OPK_HOST_TEST)
#include <nrf.h>
#endif

static_assert(NS2_BOND_JOYCON == (int)JC2_PROFILE_JOYCON &&
		      NS2_BOND_PRO2 == (int)JC2_PROFILE_PRO2 &&
		      NS2_BOND_GC == (int)JC2_PROFILE_NSO_GC,
	      "a pairing kind is its libjoycon2 profile");

Ns2BleDev g_ns2Dev;
jc2_device_t g_ns2Jc2;

void ns2BleDevStart(jc2_device_t *dev, uint32_t now)
{
	jc2_start(dev, now);
#if !defined(OPK_HOST_TEST)
	// the fault-diag timers below the priority-0 radio interrupts
	NVIC_SetPriority(WDT_IRQn, 2);
	NVIC_SetPriority(TIMER4_IRQn, 2);
#endif
}

bool ns2BleLinkUp()
{
	return jc2_ll_is_connected(JC2_SIDE_RIGHT) ||
	       jc2_ll_is_connected(JC2_SIDE_LEFT);
}

static bool load_bond(jc2_bond_t *out, void *ctx)
{
	return ns2BondLoad(((Ns2BleDev *)ctx)->kind, out);
}

static bool save_bond(const jc2_bond_t *bond, void *ctx)
{
	// a LittleFS save would drop the link: libjoycon2 asks again until the journal takes it or the link is gone
	if (ns2BleLinkUp() && !sjTakesSaves())
		return false;
	return ns2BondSave(((Ns2BleDev *)ctx)->kind, bond);
}

// link-layer bottom half: pure ns2_ble / ns2_proto, no flash, no blocking
static uint16_t handle_cmd(uint8_t side, const uint8_t *cmd, uint16_t len,
			   uint8_t *resp, jc2_ext_effects_t *eff,
			   jc2_bond_t *bond, void *ctx)
{
	return ns2BleCommand(&((Ns2BleDev *)ctx)->ns2, side, cmd, len, resp,
			     eff, bond);
}

static uint16_t build_input(uint8_t, uint16_t handle, const jc2_input_t *in,
			    uint8_t *out, uint16_t max_len, void *ctx)
{
	return ns2BleInput(&((Ns2BleDev *)ctx)->ns2, handle, in, out, max_len,
			   jc2_ll_now_us());
}

static void on_identity(const uint8_t mac[6], const jc2_bond_t *bond, void *ctx)
{
	ns2BleSetIdentity(&((Ns2BleDev *)ctx)->ns2, mac, bond, JC2_SIDE_RIGHT);
}

void ns2BleDevConfig(Ns2BleDev *d, uint8_t kind, jc2_config_t *cfg)
{
	memset(d, 0, sizeof *d);
	d->kind = kind;
	jc2_config_default(cfg);
	ns2BondBaseMac(kind, cfg->base_mac);
	cfg->profile = kind;
	if (kind != NS2_BOND_JOYCON) {
		cfg->mode = JC2_MODE_RIGHT_ONLY;
		cfg->ext.handle_cmd = handle_cmd;
		cfg->ext.build_input = build_input;
		cfg->ext.on_identity = on_identity;
	}
	cfg->cbs.load_bond = load_bond;
	cfg->cbs.save_bond = save_bond;
	cfg->user_ctx = d;
}

void ns2BleDevInit(Ns2BleDev *d, const jc2_config_t *cfg, jc2_device_t *dev)
{
	jc2_init(dev, cfg);
	if (d->kind == NS2_BOND_JOYCON)
		return;
	// serial in the genuine form, from the chip ID
	char serial[16] = {};
	uint64_t v = 0;
#if !defined(OPK_HOST_TEST)
	v = ((uint64_t)NRF_FICR->DEVICEID[1] << 32) | NRF_FICR->DEVICEID[0];
#endif
	v ^= 0x5A5Au;
	memcpy(serial, d->kind == NS2_BOND_GC ? "HHW5" : "HEW1", 4);
	for (int i = 13; i >= 4; i--) {
		serial[i] = (char)('0' + v % 10u);
		v /= 10u;
	}
	ns2Init(&d->ns2.dev, d->kind == NS2_BOND_GC ? NS2_PAD_GC : NS2_PAD_PRO2,
		NS2_TRANSPORT_BLE, serial, dev->proto.mac[JC2_SIDE_RIGHT]);
	ns2BleSetIdentity(&d->ns2, dev->proto.mac[JC2_SIDE_RIGHT],
			  &dev->proto.bond, JC2_SIDE_RIGHT);
}
