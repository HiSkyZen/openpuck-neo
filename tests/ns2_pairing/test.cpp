// See run.py.
#include <cstdio>
#include "puck.h"

static const uint8_t HOME[6] = { 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6 };
static const uint8_t WORK[6] = { 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6 };
static const char *const FILE_OF[3] = { "/jc2_bonds.bin", "/ns2p_bond.bin",
					"/ns2g_bond.bin" };

static void testKind(uint8_t kind)
{
	const uint8_t R = JC2_SIDE_RIGHT;
	files.clear();
	copies.clear();
	journalTakes = true;
	writes = 0;
	boot(kind);
	run(3000);
	// nothing paired: nothing written, whatever happens on the air
	assert(writes == 0 && files.empty());
	Link L;
	Adv a = advOf(R);
	Known first = pair(L, a, HOME, 0x10);
	assert(!memcmp(first.mac, a.mac, 6));
	// saved with the link up and no input stream yet, then the plug is pulled
	run(700);
	assert(jc2_ll_is_connected(R) && writes >= 1);
	boot(kind);
	expectReconnect(first, R, HOME);
	boot(kind);
	expectReconnect(first, R, HOME);

	// a link without a pairing (a phone, another console) leaves the bond alone
	const int w0 = writes;
	connectConsole(L, R, first.mac, WORK);
	run(1000);
	assert(!memcmp(dev.proto.bond.host_addr, HOME, 6) && writes == w0);
	boot(kind);
	expectReconnect(first, R, HOME);

	// pairing anew: another address, and until a console takes it the old pairing is the stored one
	jc2_start_pairing(&dev, true, now);
	a = advOf(R);
	assert(memcmp(a.mac, first.mac, 6));
	const uint8_t none[6] = {};
	assert(!memcmp(a.d + 17, none, 6));
	jc2_status_t st;
	jc2_get_status(&dev, &st);
	assert(st.pairing && st.pairing_kept && st.pairing_left_s > 100);
	run(5000);
	assert(writes == w0);
	boot(kind);
	expectReconnect(first, R, HOME);
	// cancelled, or nobody came
	jc2_start_pairing(&dev, true, now);
	jc2_start_pairing(&dev, true, now);
	assert(jc2_cancel_pairing(&dev, now) && !jc2_cancel_pairing(&dev, now));
	expectReconnect(first, R, HOME);
	jc2_start_pairing(&dev, true, now);
	run(JC2_PAIR_KEEP_MS + 100);
	expectReconnect(first, R, HOME);
	jc2_get_status(&dev, &st);
	assert(!st.pairing && !st.pairing_kept);
	assert(writes == w0);
	// done: the console is given the address that is on the air, and that one stays
	jc2_start_pairing(&dev, true, now);
	a = advOf(R);
	Known second = pair(L, a, WORK, 0x40);
	assert(!memcmp(second.mac, a.mac, 6) && memcmp(second.mac, first.mac, 6));
	assert(!jc2_cancel_pairing(&dev, now));
	run(700);
	boot(kind);
	expectReconnect(second, R, WORK);

	// the file lost, or damaged: the kept copy, which is then written back
	const Bytes good = files[FILE_OF[kind]];
	assert(good.size() == 52);
	files.erase(FILE_OF[kind]);
	boot(kind);
	expectReconnect(second, R, WORK);
	assert(files[FILE_OF[kind]] == good);
	for (size_t i = 0; i < good.size(); i++) {
		files[FILE_OF[kind]][i] ^= 0x40;
		boot(kind);
		expectReconnect(second, R, WORK);
		assert(files[FILE_OF[kind]] == good);
	}
	// an older build's file
	files[FILE_OF[kind]].resize(48);
	copies.clear();
	boot(kind);
	expectReconnect(second, R, WORK);
	assert(copies[FILE_OF[kind]].size() == 48);

	// no journal while the console is connected: the save waits for the link to go, or for the reset
	journalTakes = false;
	jc2_start_pairing(&dev, true, now);
	const int w1 = writes;
	Known third = pair(L, advOf(R), HOME, 0x70);
	run(2000);
	assert(writes == w1 && dev.bond_dirty);
	journalTakes = true;
	jc2_save_now(&dev);
	assert(writes == w1 + 1 && !dev.bond_dirty);
	boot(kind);
	expectReconnect(third, R, HOME);

	// deleted: gone after a reboot too, and never back to an address a console knows
	jc2_forget(&dev, now);
	run(100);
	a = advOf(R);
	boot(kind);
	Adv b = advOf(R);
	assert(!memcmp(a.mac, b.mac, 6) && !memcmp(b.d + 17, none, 6));
	assert(memcmp(b.mac, third.mac, 6));
	jc2_bond_t bond;
	assert(ns2BondLoad(kind, &bond) && !ns2BondPaired(&bond));
}

// The Joy-Con pair is two devices to the console: both keys, one file.
static void testBothSides()
{
	files.clear();
	copies.clear();
	boot(NS2_BOND_JOYCON);
	Link L, M;
	Known l = pair(L, advOf(JC2_SIDE_LEFT), HOME, 0x20);
	run(700);
	boot(NS2_BOND_JOYCON);
	expectReconnect(l, JC2_SIDE_LEFT, HOME);
	Known r = pair(M, advOf(JC2_SIDE_RIGHT), HOME, 0x60);
	run(700);
	boot(NS2_BOND_JOYCON);
	expectReconnect(l, JC2_SIDE_LEFT, HOME);
	expectReconnect(r, JC2_SIDE_RIGHT, HOME);
}

static void testSeparate()
{
	files.clear();
	copies.clear();
	Known k[3];
	for (uint8_t i = 0; i < 3; i++) {
		boot(i);
		Link L;
		k[i] = pair(L, advOf(JC2_SIDE_RIGHT), i == 1 ? WORK : HOME,
			    (uint8_t)(0x30 + i * 0x20));
		run(700);
	}
	assert(files.size() == 3);
	for (uint8_t i = 0; i < 3; i++) {
		boot(i);
		expectReconnect(k[i], JC2_SIDE_RIGHT, i == 1 ? WORK : HOME);
		for (uint8_t j = 0; j < i; j++)
			assert(memcmp(k[i].mac, k[j].mac, 6));
	}
}

int main()
{
	for (uint8_t k = 0; k < NS2_BOND_KINDS; k++)
		testKind(k);
	testBothSides();
	testSeparate();
	puts("ns2_pairing: saved, reused, replaced and recovered for all three controllers");
	return 0;
}
