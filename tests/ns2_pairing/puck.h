// The puck's side of tests/ns2_pairing and tests/ns2_wake: its pairing files, a boot into a Bluetooth controller,
// what it advertises, and a console that pairs with it (console_link.h).
#pragma once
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
static jc2_device_t &dev = g_ns2Jc2;
static Ns2BleDev &ctx = g_ns2Dev;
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
