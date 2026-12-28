// See run.py.
#include <cstdio>
#include "config.h"
#include "bonds.h"
#include "ns2_panel.h"
#include "ns2_wake.h"
#include "puck.h"

uint8_t g_usbMode;
uint32_t g_paddlePark[NSLOT];
volatile uint8_t g_battery[NSLOT], g_batteryState[NSLOT];
bool anySlotLinkUp()
{
	return true;
}
static bool handoff;
bool rfChannelHandoffHostGrace(int)
{
	return handoff;
}

uint32_t millis()
{
	return now;
}

static const uint8_t HOST[6] = { 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6 };
static const uint8_t R = JC2_SIDE_RIGHT;

// One iteration of loop() in the running mode; true = Bluetooth has the radio.
static bool loopOnce(uint32_t ms = 5)
{
	now += ms;
	if (modeIsNs2Ble(g_usbMode)) {
		jc2_poll(&dev, now);
		ns2WakeBleTask(now);
		return true;
	}
	return ns2WakeUsbTask(now);
}

static void savePairing(uint8_t kind, Known *k)
{
	boot(kind);
	Link L;
	if (kind == NS2_BOND_JOYCON) {
		pair(L, advOf(JC2_SIDE_LEFT), HOST, 0x90);
		run(700);
		// half a pair: the side still to be paired calls nobody
		boot(kind);
		jc2_request_wake(&dev, true, now);
		assert(advOf(JC2_SIDE_LEFT).d[16] == 0x81);
		assert(advOf(R).d[16] == 0x00);
	}
	*k = pair(L, advOf(R), HOST, (uint8_t)(0x10 + kind * 0x20));
	run(700);
	assert(files.count(kind == 0 ? "/jc2_bonds.bin" :
			   kind == 1 ? "/ns2p_bond.bin" :
				       "/ns2g_bond.bin"));
}

static void usbMode(uint8_t mode)
{
	jc2_lb_reset();
	memset(&dev, 0, sizeof dev);
	ns2BondForgetCache();
	g_usbMode = mode;
	memset(g_paddlePark, 0, sizeof g_paddlePark);
	now = 100000;
}

static bool hold(uint8_t slot, uint32_t b, uint32_t ms)
{
	int fired = 0;
	for (uint32_t t = 0; t <= ms; t += 5) {
		fired += ns2WakeInput(slot, b, now);
		loopOnce();
	}
	assert(fired <= 1);
	return fired == 1;
}

static bool wakeByte(uint8_t *mac = nullptr)
{
	Adv a;
	if (!adv(a))
		return false;
	assert(!memcmp(a.d + 17, HOST, 6)); // the console it is for
	if (mac)
		memcpy(mac, a.mac, 6);
	return a.d[16] == 0x81;
}

// The console connects with its stored key and asks for input, as after a sleep.
static void answer(Link &L)
{
	Adv a;
	assert(adv(a));
	connectConsole(L, a.side, a.mac, HOST);
	att(L, { 0x12, 0x1B, 0x00, 0x01, 0x00 });
	send(L, cmd(0x03, 0x0D, { 0x01, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }));
	att(L, { 0x12, 0x0F, 0x00, 0x01, 0x00 });
	pump(L, 4);
}

// Connection events until the pending LL_TERMINATE_IND ended the link.
static void hangUp(Link &L)
{
	for (int i = 0; i < 40 && jc2_ll_is_connected(R); i++) {
		uint8_t llid, tx[260], n = 0;
		jc2_lb_exchange(&L.c, 1, nullptr, 0, &llid, tx, &n, nullptr);
	}
	assert(!jc2_ll_is_connected(R));
}

static void chord()
{
	usbMode(MODE_SW_PRO);
	const uint32_t c = NS2_WAKE_CHORD;
	assert(c == (TB_L4 | TB_R4 | TB_L5 | TB_R5 | TB_QAM));
	// any four of the five do nothing
	for (int i = 0; i < 32; i++)
		if (c >> i & 1) {
			assert(!hold(0, c & ~(1u << i), 2000));
			assert(!g_paddlePark[0] && !ns2WakeHolds(0));
		}
	ns2WakeInput(0, 0, now);
	assert(!hold(0, c, 495) && ns2WakeState() == NS2_WAKE_IDLE);
	assert(ns2WakeHolds(0) && !ns2WakeHolds(1) && g_paddlePark[0] == c);
	ns2WakeInput(0, 0, now);
	assert(!ns2WakeHolds(0));
	assert(!hold(0, c, 495)); // timed anew
	ns2WakeInput(0, 0, now);
	assert(hold(1, c | TB_A, 520) && ns2WakeState() == NS2_WAKE_CALLING);
	// once per hold, also after the excursion ended
	while (loopOnce(50))
		assert(!ns2WakeInput(1, c, now));
	assert(!hold(1, c, 3000) && ns2WakeState() == NS2_WAKE_IDLE);
	ns2WakeInput(1, 0, now);
	assert(hold(1, c, 600));
	while (loopOnce(50))
		;
	assert(!ns2WakeInput(NSLOT, c, now) && !ns2WakeInput(0xFF, c, now));
	for (auto &p : g_paddlePark)
		p = 0;
	ns2WakeInput(1, 0, now);
}

static void nothingToDo()
{
	const uint32_t c = NS2_WAKE_CHORD;
	usbMode(MODE_SW_PRO);
	g_ns2Wake = 0;
	assert(!ns2WakeAvailable() && !ns2WakeRequest() && !hold(0, c, 900));
	assert(!g_paddlePark[0] && !ns2WakeHolds(0)); // ordinary buttons then
	g_ns2Wake = 1;
	ns2WakeInput(0, 0, now);
	for (int m = 0; m <= MODE_MAX; m++) {
		usbMode((uint8_t)m);
		const bool can = m == 4 || m == 18 || m == 26;
		assert(ns2WakeAvailable() == can);
	}
	const auto keep = files, keepC = copies;
	files.clear();
	copies.clear();
	usbMode(MODE_SW_PRO);
	assert(!ns2WakeAvailable() && !hold(0, c, 900) && !g_paddlePark[0]);
	ns2WakeInput(0, 0, now);
	files = keep;
	copies = keepC;
}

static void usbWake(uint8_t mode, uint8_t kind, const Known &k)
{
	usbMode(mode);
	handoff = true;
	assert(ns2WakeRequest());
	for (int i = 0; i < 50; i++)
		assert(!loopOnce());
	handoff = false; // an RF channel move ends first
	assert(loopOnce());
	uint8_t mac[6];
	assert(wakeByte(mac) && !memcmp(mac, k.mac, 6));
	assert(g_ns2Dev.kind == kind);
	for (int i = 0; i < 200; i++)
		assert(loopOnce());
	Link L;
	answer(L);
	const uint32_t t0 = now;
	int home = 0, b = 0, other = 0;
	uint32_t last = 0;
	bool owned = true;
	while (owned && now - t0 < 20000) {
		owned = loopOnce(10);
		if (ns2WakeState() != NS2_WAKE_UNLOCKING) {
			if (ns2WakeState() == NS2_WAKE_LEAVING) {
				hangUp(L); // LL_TERMINATE_IND goes out
			}
			continue;
		}
		const uint32_t btn = dev.input.buttons;
		if (btn != last) {
			home += btn == JC2_BTN_HOME;
			b += btn == JC2_BTN_B;
			other += btn && btn != JC2_BTN_HOME && btn != JC2_BTN_B;
			last = btn;
		}
	}
	assert(!owned && ns2WakeState() == NS2_WAKE_IDLE);
	assert(home == 1 && b == 4 && !other);
	assert(now - t0 < 6000);
	assert(!jc2_ll_is_connected(R) && !jc2_ll_is_advertising());
	// the pairing is as it was
	jc2_bond_t bond;
	ns2BondForgetCache();
	assert(ns2BondLoad(kind, &bond) && !memcmp(bond.ltk[R], k.ltk, 16));

	// nobody answers: 15 s, then the radio is back
	assert(ns2WakeRequest());
	const uint32_t t1 = now;
	while (loopOnce(10))
		;
	assert(now - t1 >= NS2_WAKE_GIVEUP_MS && now - t1 < 15200);
	assert(!jc2_ll_is_advertising());
	// the console drops the link in the middle
	assert(ns2WakeRequest() && loopOnce());
	answer(L);
	for (int i = 0; i < 20; i++)
		assert(loopOnce());
	assert(ns2WakeState() == NS2_WAKE_UNLOCKING);
	jc2_ll_disconnect(R, 0x08);
	hangUp(L);
	for (int i = 0; i < 3; i++)
		loopOnce();
	assert(ns2WakeState() == NS2_WAKE_IDLE && !loopOnce());
}

static void bleWake(uint8_t mode, uint8_t kind)
{
	g_usbMode = mode;
	boot(kind);
	assert(ns2WakeAvailable());
	loopOnce();
	assert(!wakeByte()); // the ordinary reconnect advertisement
	assert(hold(0, NS2_WAKE_CHORD, 520) && ns2WakeState() == NS2_WAKE_CALLING);
	assert(wakeByte());
	for (int i = 0; i < 100; i++) {
		loopOnce(100);
		assert(wakeByte()); // both Joy-Con turns
	}
	for (int i = 0; i < 60; i++)
		loopOnce(100);
	assert(ns2WakeState() == NS2_WAKE_IDLE && !wakeByte());
	assert(jc2_ll_is_advertising()); // still waiting for the console
	ns2WakeInput(0, 0, now);
	assert(hold(0, NS2_WAKE_CHORD, 520));
	Link L;
	answer(L);
	loopOnce();
	assert(ns2WakeState() == NS2_WAKE_IDLE && !dev.wake_pending);
	// connected: the five are ordinary buttons again
	ns2WakeInput(0, 0, now);
	g_paddlePark[0] = 0;
	assert(!ns2WakeAvailable() && !hold(0, NS2_WAKE_CHORD, 900));
	assert(!g_paddlePark[0]);
	ns2WakeInput(0, 0, now);
	// deleted pairing: nothing to wake
	boot(kind);
	jc2_forget(&dev, now);
	assert(!ns2WakeAvailable() && !ns2WakeRequest());
}

static uint8_t fr[NS2P_EXPORT_LEN];
static const uint8_t *op(uint8_t action, uint8_t kind = 0)
{
	memset(fr, 0xEE, sizeof fr);
	const uint8_t n = ns2PanelOp(action, kind, fr);
	assert(n == fr[1] + 2 && fr[0] == (action == NS2P_EXPORT && kind < 3 ? 0xC1 : 0xC0));
	return fr + 2;
}

static void panel(const Known *k)
{
	// any mode: what is saved, nothing live, and the live actions do nothing
	usbMode(MODE_STEAM);
	const uint8_t *p = op(NS2P_READ);
	assert(p[0] == 1 && p[1] == NS2_BOND_KINDS && p[2] == 0x08);
	assert(p[14] == 7 && p[18] == 5 && p[22] == 5); // both Joy-Con keys
	assert(p[15] == HOST[1] && p[16] == HOST[0]);
	const auto before = files;
	for (uint8_t a : { NS2P_PAIR, NS2P_CANCEL, NS2P_GRIP, NS2P_WAKE, (Ns2PanelAction)99 })
		for (uint8_t kind = 0; kind < 5; kind++)
			assert(op(a, kind)[2] == 0x08 && files == before);
	for (uint8_t kind = 3; kind < 6; kind++) {
		op(NS2P_DELETE, kind);
		op(NS2P_EXPORT, kind);
	}
	assert(files == before);

	// a backup, deleting in another mode, and the backup back
	uint8_t rec[3][NS2P_IMPORT_LEN];
	for (uint8_t i = 0; i < 3; i++) {
		p = op(NS2P_EXPORT, i);
		assert(p[0] == i && p[1] == 1);
		rec[i][0] = i;
		memcpy(rec[i] + 1, p + 2, NS2P_IMPORT_LEN - 1);
	}
	for (uint8_t i = 0; i < 3; i++) {
		p = op(NS2P_DELETE, i);
		assert(p[14 + 4 * i] == 0);
		assert(op(NS2P_EXPORT, i)[1] == 0);
	}
	boot(NS2_BOND_PRO2);
	assert(memcmp(advOf(R).mac, k[1].mac, 6)); // never the old address
	usbMode(MODE_STEAM);
	assert(!ns2WakeAvailable());
	uint8_t bad[NS2P_IMPORT_LEN];
	for (int i = 0; i < 11; i++) { // another kind, another puck, no record
		memcpy(bad, rec[1], sizeof bad);
		bad[i] ^= 1;
		ns2PanelImport(bad, fr);
		assert(op(NS2P_READ)[18] == 0 && op(NS2P_READ)[14] == 0);
	}
	for (uint8_t i = 0; i < 3; i++) {
		const uint8_t n = ns2PanelImport(rec[i], fr);
		assert(n == NS2P_STATUS_LEN && fr[2 + 14 + 4 * i] == (i ? 5 : 7));
	}
	for (uint8_t i = 0; i < 3; i++) {
		boot(i);
		const Adv a = advOf(R);
		assert(!memcmp(a.mac, k[i].mac, 6) && !memcmp(a.d + 17, HOST, 6));
	}

	// the running Bluetooth mode
	g_usbMode = 17;
	boot(NS2_BOND_PRO2);
	p = op(NS2P_READ);
	assert(p[1] == NS2_BOND_PRO2 && p[2] == (0x01 | 0x08 | 0x10 | 0x40));
	assert(op(NS2P_PAIR, NS2_BOND_GC)[2] == (0x01 | 0x08 | 0x10 | 0x40));
	p = op(NS2P_PAIR, NS2_BOND_PRO2);
	assert(p[2] == (0x01 | 0x02 | 0x08 | 0x20 | 0x40) && p[18] == 5);
	assert((p[4] | p[5] << 8) == 120 || (p[4] | p[5] << 8) == 119);
	p = op(NS2P_CANCEL, NS2_BOND_PRO2);
	assert(p[2] == (0x01 | 0x08 | 0x10 | 0x40) && p[4] == 0);
	assert(op(NS2P_WAKE)[2] & 0x10);
	loopOnce();
	assert(op(NS2P_READ)[3] == NS2_WAKE_CALLING);
	Link L;
	answer(L);
	loopOnce();
	p = op(NS2P_READ);
	assert(p[3] == NS2_WAKE_IDLE && p[6] == 5 && p[7] == 4 && !(p[2] & 0x10));
	op(NS2P_GRIP, NS2_BOND_PRO2);
	assert(op(NS2P_DELETE, NS2_BOND_PRO2)[18] == 0);
	hangUp(L);
	boot(NS2_BOND_PRO2);
	assert(memcmp(advOf(R).mac, k[1].mac, 6) && op(NS2P_READ)[2] & 0x02);
}

int main()
{
	assert(g_ns2Wake == 1);
	Known k[3];
	savePairing(NS2_BOND_JOYCON, &k[0]);
	usbWake(MODE_SW_PRO, NS2_BOND_JOYCON, k[0]);
	usbWake(MODE_SW_PRO2_USB, NS2_BOND_JOYCON, k[0]);
	usbWake(MODE_NSO_GC_USB, NS2_BOND_JOYCON, k[0]);
	savePairing(NS2_BOND_PRO2, &k[1]);
	savePairing(NS2_BOND_GC, &k[2]);
	chord();
	nothingToDo();
	usbWake(MODE_SW_PRO, NS2_BOND_JOYCON, k[0]);
	usbWake(MODE_SW_PRO2_USB, NS2_BOND_PRO2, k[1]);
	usbWake(MODE_NSO_GC_USB, NS2_BOND_GC, k[2]);
	bleWake(14, NS2_BOND_JOYCON);
	bleWake(17, NS2_BOND_PRO2);
	bleWake(27, NS2_BOND_GC);
	panel(k);
	puts("ns2_wake: chord, Bluetooth and USB modes ok");
	return 0;
}
