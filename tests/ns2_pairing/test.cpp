// See run.py.
#include <cstdio>
#include <map>
#include <string>
#include "console_link.h"
#include "ns2_ble_dev.h"
#include "settings_journal.h"
#include "src/libjoycon2/jc2_profile.h"
#include "storage.h"

// ---- storage: the files, and the journal's kept copies ----
static std::map<std::string, Bytes> files, copies;
static bool journalTakes = true;
static int writes;

int storageReadFile(const char *path, uint8_t *buf, size_t max)
{
	if (!files.count(path))
		return -1;
	const Bytes &f = files[path];
	const size_t n = f.size() < max ? f.size() : max;
	memcpy(buf, f.data(), n);
	return (int)n;
}
void sjKeepBackup(const char *path, const uint8_t *d, size_t n)
{
	copies[path] = Bytes(d, d + n);
}
int sjReadBackup(const char *path, uint8_t *buf, size_t max)
{
	if (!copies.count(path) || copies[path].size() > max)
		return -1;
	memcpy(buf, copies[path].data(), copies[path].size());
	return (int)copies[path].size();
}
bool storageWriteFile(const char *path, const char *, const uint8_t *d, size_t n)
{
	// a page erase with the console connected would drop it
	assert(!ns2BleLinkUp() || journalTakes);
	files[path] = Bytes(d, d + n);
	writes++;
	sjKeepBackup(path, d, n);
	return true;
}
bool sjTakesSaves()
{
	return journalTakes;
}

// ---- the puck ----
static jc2_device_t dev;
static Ns2BleDev ctx;
static uint32_t now;

static void boot(uint8_t kind)
{
	jc2_lb_reset();
	ns2BondForgetCache();
	jc2_config_t cfg;
	ns2BleDevConfig(&ctx, kind, &cfg);
	ns2BleDevInit(&ctx, &cfg, &dev);
	now = 1500;
	jc2_start(&dev, now);
	jc2_poll(&dev, now);
}
static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 10)
		jc2_poll(&dev, now += 10);
}

struct Adv {
	uint8_t side = 0, mac[6] = {}, d[31] = {};
};
static bool adv(Adv &a)
{
	uint8_t n = 0, srsp[31], sn = 0;
	return jc2_lb_get_adv(&a.side, a.mac, a.d, &n, srsp, &sn) && n == 31;
}
// the advertisement of one side (the Joy-Con pair takes turns)
static Adv advOf(uint8_t side)
{
	Adv a;
	for (int i = 0; i < 40; i++) {
		if (adv(a) && a.side == side)
			return a;
		run(100);
	}
	assert(!"side not advertised");
	return a;
}

static const uint8_t PAIR_B1[16] = { 0x5c, 0xf6, 0xee, 0x79, 0x2c, 0xdf,
				     0x05, 0xe1, 0xba, 0x2b, 0x63, 0x25,
				     0xc4, 0x1a, 0x5f, 0x10 };

// What the console keeps of a controller.
struct Known {
	uint8_t mac[6], ltk[16];
};

static Known pair(Link &L, const Adv &a, const uint8_t console[6], uint8_t seed)
{
	Known k;
	connectConsole(L, a.side, a.mac, console);
	att(L, { 0x12, 0x1B, 0x00, 0x01, 0x00 });
	Bytes c = cmd(0x15, 0x01, {});
	c.insert(c.end(), { 0x00, 0x02 });
	c.insert(c.end(), console, console + 6);
	c.insert(c.end(), console, console + 6);
	Bytes r = send(L, c);
	assert(r.size() == 17);
	memcpy(k.mac, r.data() + 11, 6);
	c = cmd(0x15, 0x04, {});
	c.push_back(0x00);
	for (int i = 0; i < 16; i++) {
		c.push_back((uint8_t)(seed + i));
		k.ltk[i] = (uint8_t)((seed + i) ^ PAIR_B1[i]);
	}
	assert(send(L, c).size() == 25);
	c = cmd(0x15, 0x03, {});
	c.push_back(0x00);
	assert(send(L, c).size() == 9);
	return k;
}

// The puck asks for exactly this console, from the address the console knows, and has its key.
static void expectReconnect(const Known &k, uint8_t side,
			    const uint8_t console[6])
{
	const Adv a = advOf(side);
	assert(!memcmp(a.mac, k.mac, 6));
	assert(!memcmp(a.d + 17, console, 6) && a.d[16] == 0x00);
	assert(dev.proto.bond.has_ltk[side] &&
	       !memcmp(dev.proto.bond.ltk[side], k.ltk, 16));
}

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
