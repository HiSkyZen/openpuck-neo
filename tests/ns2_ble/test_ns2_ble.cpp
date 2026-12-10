// Host test of the Bluetooth modes 17 (Pro Controller 2) and 27 (NSO GameCube
// controller): libjoycon2 with the jc2_profile local patch and ns2_ble.cpp,
// driven end to end through libjoycon2's loopback link layer as a virtual
// Switch 2 (advertising, CONNECT_IND, ATT over L2CAP, notifications), and the
// Joy-Con 2 pair (mode 14) as a regression.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "ns2_ble.h"
#include "src/libjoycon2/jc2_crypto.h"
#include "src/libjoycon2/jc2_ll_loopback.h"
#include "src/libjoycon2/jc2_profile.h"
#include "src/libjoycon2/joycon2.h"
#include "gc_fixture.h"

typedef std::vector<uint8_t> Bytes;

static Ns2BleState g_ns2;
static jc2_device_t g_dev;
static jc2_bond_t g_saved;
static int g_saves;
static Bytes g_rumble;

static uint16_t cb_cmd(uint8_t side, const uint8_t *cmd, uint16_t len,
		       uint8_t *resp, jc2_ext_effects_t *eff, jc2_bond_t *bond,
		       void *)
{
	return ns2BleCommand(&g_ns2, side, cmd, len, resp, eff, bond);
}
static uint16_t cb_input(uint8_t, uint16_t handle, const jc2_input_t *in,
			 uint8_t *out, uint16_t max, void *)
{
	return ns2BleInput(&g_ns2, handle, in, out, max, jc2_ll_now_us());
}
static bool cb_load(jc2_bond_t *, void *)
{
	return false;
}
static bool cb_save(const jc2_bond_t *b, void *)
{
	g_saved = *b;
	g_saves++;
	return true;
}
static void cb_rumble(uint8_t, const uint8_t *d, uint16_t n, void *)
{
	g_rumble.assign(d, d + n);
}

static Bytes uuidLe(const char *s)
{
	Bytes b;
	for (const char *p = s; *p; p++) {
		if (*p == '-')
			continue;
		char h[3] = { p[0], p[1], 0 };
		b.push_back((uint8_t)strtol(h, nullptr, 16));
		p++;
	}
	return Bytes(b.rbegin(), b.rend());
}

static Bytes hexBytes(const char *s)
{
	Bytes b;
	for (; s[0] && s[1]; s += 2) {
		char h[3] = { s[0], s[1], 0 };
		b.push_back((uint8_t)strtol(h, nullptr, 16));
	}
	return b;
}

struct Link {
	jc2_lb_central_t c;
	std::vector<Bytes> notes; // ATT notifications: [hdl lo][hdl hi][value]
	Bytes partial;
	uint16_t want = 0;
};

// one connection event; collects ATT PDUs from the peripheral
static bool step(Link &L, uint8_t llid, const uint8_t *p, uint8_t n,
		 Bytes *att)
{
	uint8_t tl = 0, tx[260], tlen = 0;
	assert(jc2_lb_exchange(&L.c, llid, p, n, &tl, tx, &tlen, nullptr));
	if (tl == 2 && tlen >= 4) {
		L.want = (uint16_t)(tx[0] | (tx[1] << 8));
		L.partial.assign(tx + 4, tx + tlen);
	} else if (tl == 1 && tlen && L.want) {
		L.partial.insert(L.partial.end(), tx, tx + tlen);
	} else {
		return false;
	}
	if (L.partial.size() < L.want)
		return false;
	L.want = 0;
	Bytes a = L.partial;
	if (a[0] == 0x1B) { // notification
		L.notes.push_back(Bytes(a.begin() + 1, a.end()));
		return false;
	}
	if (att)
		*att = a;
	return true;
}

static Bytes att(Link &L, const Bytes &req, bool expectRsp = true)
{
	Bytes l2 = { (uint8_t)req.size(), (uint8_t)(req.size() >> 8), 0x04,
		     0x00 };
	l2.insert(l2.end(), req.begin(), req.end());
	Bytes rsp;
	if (step(L, 2, l2.data(), (uint8_t)l2.size(), &rsp))
		return rsp;
	for (int i = 0; i < 40; i++)
		if (step(L, 1, nullptr, 0, &rsp))
			return rsp;
	assert(!expectRsp);
	return Bytes();
}

static void pump(Link &L, int n)
{
	for (int i = 0; i < n; i++)
		step(L, 1, nullptr, 0, nullptr);
}

static Bytes lastNote(Link &L, uint16_t hdl)
{
	for (auto it = L.notes.rbegin(); it != L.notes.rend(); ++it)
		if ((*it)[0] == (uint8_t)hdl && (*it)[1] == (uint8_t)(hdl >> 8))
			return Bytes(it->begin() + 2, it->end());
	return Bytes();
}

// characteristic declarations of the main service: handle -> value UUID
static std::vector<std::pair<uint16_t, Bytes> > discover(Link &L)
{
	std::vector<std::pair<uint16_t, Bytes> > out;
	uint16_t start = 0x0008;
	while (start <= 0x002A) {
		Bytes r = att(L, { 0x08, (uint8_t)start, (uint8_t)(start >> 8),
				   0x2A, 0x00, 0x03, 0x28 });
		if (r[0] != 0x09)
			break;
		const uint8_t el = r[1];
		uint16_t last = start;
		for (size_t o = 2; o + el <= r.size(); o += el) {
			const uint16_t h = (uint16_t)(r[o] | (r[o + 1] << 8));
			const uint16_t vh =
				(uint16_t)(r[o + 3] | (r[o + 4] << 8));
			if (el == 21)
				out.push_back(std::make_pair(
					vh, Bytes(r.begin() + o + 5,
						  r.begin() + o + 21)));
			last = h;
		}
		start = (uint16_t)(last + 1);
	}
	return out;
}

static Bytes cmd(uint8_t c, uint8_t sub, const Bytes &payload)
{
	Bytes b = { c, 0x91, 0x01, sub, 0x00, (uint8_t)payload.size(), 0, 0 };
	b.insert(b.end(), payload.begin(), payload.end());
	return b;
}

static Bytes send(Link &L, const Bytes &c)
{
	L.notes.clear();
	Bytes w = { 0x52, 0x14, 0x00 };
	w.insert(w.end(), c.begin(), c.end());
	att(L, w, false);
	pump(L, 6);
	return lastNote(L, 0x001A);
}

// A plain Read of each handle answers as the genuine pad did (fixture): CCCDs
// and the GAP name / appearance, their declarations included; Read Not
// Permitted for the rest. Then every handle 0x0001..0x0030 has the type the
// genuine pad shows (values and descriptors by their own UUID; the probe
// labels a declaration with its characteristic's / service's). exact false
// skips the GAP values and the per-pad UUIDs at 0x000D/0x0011/0x0015/0x001D.
static void checkGatt(Link &L, const GcAttr *attrs, bool exact)
{
	for (int i = 0; i < 48; i++) {
		const GcAttr &g = attrs[i];
		Bytes r = att(L, { 0x0A, (uint8_t)g.h, (uint8_t)(g.h >> 8) });
		if (g.len < 0) {
			assert(r == Bytes({ 0x01, 0x0A, (uint8_t)g.h,
					    (uint8_t)(g.h >> 8), 0x02 }));
			continue;
		}
		assert(r.size() >= 1 && r[0] == 0x0B);
		Bytes v(r.begin() + 1, r.end());
		if ((exact || g.h < 0x002C || g.h > 0x002F) &&
		    v != hexBytes(g.hex)) {
			fprintf(stderr, "handle 0x%04x: got", g.h);
			for (uint8_t b : v)
				fprintf(stderr, " %02x", b);
			fprintf(stderr, ", genuine %s\n", g.hex);
			assert(false);
		}
	}
	std::vector<Bytes> type(0x31);
	uint16_t s = 1;
	while (s <= 0x30) {
		Bytes fi = att(L,
			       { 0x04, (uint8_t)s, (uint8_t)(s >> 8), 0x30, 0x00 });
		if (fi[0] != 0x05)
			break;
		const size_t step = fi[1] == 1 ? 4 : 18;
		uint16_t last = s;
		for (size_t i = 2; i + step <= fi.size(); i += step) {
			last = (uint16_t)(fi[i] | fi[i + 1] << 8);
			type[last] = Bytes(fi.begin() + i + 2, fi.begin() + i + step);
		}
		s = (uint16_t)(last + 1);
	}
	for (int i = 0; i < 48; i++) {
		const GcAttr &g = attrs[i];
		const Bytes &t = type[g.h];
		assert(!t.empty());
		if (t == Bytes({ 0x00, 0x28 }) || t == Bytes({ 0x03, 0x28 }))
			continue;
		Bytes want = g.label[0] == '0' && g.label[1] == 'x' ?
				     Bytes({ (uint8_t)strtol(g.label + 4, nullptr, 16),
					     (uint8_t)strtol(
						     std::string(g.label + 2, 2).c_str(),
						     nullptr, 16) }) :
				     uuidLe(g.label);
		if (exact || (g.h != 0x000D && g.h != 0x000E && g.h != 0x0011 &&
			      g.h != 0x0012 && g.h != 0x0015 && g.h != 0x0016 &&
			      g.h != 0x001D && g.h != 0x001E))
			assert(t == want);
	}
}

static void start(uint8_t profile, Link &L, uint8_t mac[6], uint8_t adv[31],
		  uint8_t mode = JC2_MODE_PAIR_LR)
{
	jc2_lb_reset();
	memset(&g_ns2, 0, sizeof g_ns2);
	g_saves = 0;
	g_rumble.clear();
	jc2_config_t cfg;
	jc2_config_default(&cfg);
	cfg.profile = profile;
	if (!profile)
		cfg.mode = (jc2_mode_t)mode;
	if (profile) {
		cfg.ext.handle_cmd = cb_cmd;
		cfg.ext.build_input = cb_input;
	}
	cfg.cbs.load_bond = cb_load;
	cfg.cbs.save_bond = cb_save;
	cfg.cbs.on_rumble = cb_rumble;
	jc2_init(&g_dev, &cfg);
	if (profile) {
		static const char serial[16] = "HEW10000000001";
		assert(g_dev.cfg.mode == JC2_MODE_RIGHT_ONLY);
		ns2Init(&g_ns2.dev,
			profile == JC2_PROFILE_NSO_GC ? NS2_PAD_GC :
							NS2_PAD_PRO2,
			NS2_TRANSPORT_BLE, serial,
			g_dev.proto.mac[JC2_SIDE_RIGHT]);
	}
	jc2_start(&g_dev, 100u);
	jc2_poll(&g_dev, 200u);
	uint8_t side = 9, alen = 0, srsp[31], slen = 0;
	assert(jc2_lb_get_adv(&side, mac, adv, &alen, srsp, &slen));
	assert(alen == 31);
	if (profile)
		assert(side == JC2_SIDE_RIGHT);
	// the genuine Pro Controller 2 / GameCube controller answer a scan
	// request with AdvA alone (owner's pads, 2026-12-10); the Joy-Con pair
	// keeps its name there
	if (profile)
		assert(slen == 0);
	else
		assert(slen > 2 && srsp[1] == 0x09);
	// CONNECT_IND from a console
	uint8_t pay[34] = {};
	const uint8_t console[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
	memcpy(pay, console, 6);
	memcpy(pay + 6, mac, 6);
	pay[12] = 0x71;
	pay[13] = 0x3A;
	pay[14] = 0x9C;
	pay[15] = 0x50; // access address
	pay[16] = 0x55;
	pay[17] = 0x55;
	pay[18] = 0x55;
	pay[19] = 2; // window
	pay[22] = 4; // 5 ms, as the console
	pay[26] = 100; // 1 s supervision
	memset(pay + 28, 0xFF, 4);
	pay[32] = 0x1F;
	pay[33] = 7; // hop
	assert(jc2_lb_connect(&L.c, side, 0x05, pay));
	pump(L, 4);
	Bytes m = att(L, { 0x02, 0xB9, 0x00 }); // MTU 185
	assert(m[0] == 0x03);
}

static void testProfile(uint8_t profile)
{
	const bool gc = profile == JC2_PROFILE_NSO_GC;
	Link L;
	uint8_t mac[6], adv[31];
	start(profile, L, mac, adv);

	// advertising: Flags + Nintendo manufacturer data; the Pro Controller 2
	// one equals the captured standard advertisement byte for byte
	// (ndeadly bluetooth_interface.md)
	const uint8_t pro2Std[26] = { 0x53, 0x05, 0x01, 0x00, 0x03, 0x7e, 0x05,
				      0x69, 0x20, 0x00, 0x01, 0x00, 0x00, 0x00,
				      0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00,
				      0x00, 0x00, 0x00, 0x00, 0x00 };
	uint8_t want[26];
	memcpy(want, pro2Std, 26);
	if (gc)
		want[7] = 0x73;
	assert(adv[0] == 2 && adv[1] == 1 && adv[2] == 6 && adv[3] == 0x1B &&
	       adv[4] == 0xFF);
	assert(memcmp(adv + 5, want, 26) == 0);
	// its own address, not a Joy-Con's
	assert(memcmp(mac, g_dev.proto.mac[0], 6) == 0);

	// GATT: the four per-device characteristics carry the device's UUIDs,
	// the rest the shared ones
	const char *pro2[4] = { "7492866c-ec3e-4619-8258-32755ffcc0f8",
				"cc483f51-9258-427d-a939-630c31f72b05",
				"3dacbc7e-6955-40b5-8eaf-6f9809e8b379",
				"506d9f7d-4278-4e95-a549-326ba77657e0" };
	const char *gcu[4] = { "8261cba1-9435-420c-84d6-f0c75a2c8e4d",
			       "3f8fb670-ab25-45bf-b540-38c72834d064",
			       "af95885e-44b3-4a24-9cf0-483cc129469a",
			       "46f6ad29-cdaf-4569-a2fe-339020b94604" };
	const uint16_t hs[4] = { 0x000E, 0x0012, 0x0016, 0x001E };
	auto chars = discover(L);
	int found = 0;
	for (auto &c : chars) {
		for (int i = 0; i < 4; i++)
			if (c.first == hs[i]) {
				assert(c.second ==
				       uuidLe(gc ? gcu[i] : pro2[i]));
				found++;
			}
		if (c.first == 0x000A)
			assert(c.second ==
			       uuidLe("ab7de9be-89fe-49ad-828f-118f09df7fd2"));
		if (c.first == 0x0014)
			assert(c.second ==
			       uuidLe("649d4ac9-8eb7-4e6c-af44-1ea54fe5f005"));
		if (c.first == 0x001A)
			assert(c.second ==
			       uuidLe("c765a961-d9d8-4d36-a20a-5315b111836a"));
	}
	assert(found == 4);
	// GAP name and appearance: the genuine pads' (2026-12-10)
	Bytes nm = att(L, { 0x0A, 0x2D, 0x00 });
	assert(nm[0] == 0x0B);
	assert(std::string(nm.begin() + 1, nm.end()) ==
	       (gc ? "DeviceName" : "Nintendo Switch 2 Pro Controller"));
	Bytes ap = att(L, { 0x0A, 0x2F, 0x00 });
	assert(ap.size() == 3 && ap[0] == 0x0B);
	assert((ap[1] | ap[2] << 8) == (gc ? 0x0A82 : 0x03C4));
	// 0x0007 GATT cache key, as the console reads it: Read By Type of
	// 00c5af5d-...-bd283, answered with the declaration's handle 0x0006 as
	// every genuine pad does. GameCube: the owner's pad (fixture); Pro
	// Controller 2: the owner's 2.x pad (the same probe, 2026-12-10)
	Bytes rbt = { 0x08, 0x01, 0x00, 0xFF, 0xFF };
	Bytes c3u = uuidLe("00c5af5d-1964-4e30-8f51-1956f96bd283");
	rbt.insert(rbt.end(), c3u.begin(), c3u.end());
	Bytes ck = att(L, rbt);
	assert(ck.size() == 12 && ck[0] == 0x09 && ck[1] == 10);
	assert((ck[2] | ck[3] << 8) == 0x0006);
	if (gc) {
		assert(GC_CK_HANDLE == 0x0006);
		assert(Bytes(ck.begin() + 4, ck.end()) == hexBytes(GC_CK_HEX));
	} else {
		assert(Bytes(ck.begin() + 4, ck.end()) ==
		       hexBytes(PRO2_CK_HEX));
	}
	// no Database Hash (0x2B2A): Attribute Not Found at the start handle
	Bytes dh = att(L, { 0x08, 0x01, 0x00, 0xFF, 0xFF, 0x2A, 0x2B });
	assert(dh == Bytes({ 0x01, 0x08, 0x01, 0x00, 0x0A }));
	// every handle's plain Read and type as the genuine GameCube
	// controller's (fixture); Pro Controller 2: the same layout except its
	// own name / appearance and the per-pad input UUIDs
	checkGatt(L, GC_ATTRS, gc);

	// commands on 0x0014, answers on 0x001A with the Bluetooth header
	Bytes r = att(L, { 0x12, 0x1B, 0x00, 0x01, 0x00 }); // CCCD 0x001B
	assert(r[0] == 0x13);
	Bytes a = send(L, cmd(0x10, 0x01, {}));
	assert(a.size() >= 8 && a[0] == 0x10 && a[1] == 0x01 && a[2] == 0x01 &&
	       a[3] == 0x01 && a[4] == 0x10 && a[5] == 0x78);
	// pairing: 15/01 our address, 15/04 LTK, 15/02 challenge, 15/03 commit
	const Bytes host = { 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6 };
	Bytes p1 = { 0x00, 0x02 };
	p1.insert(p1.end(), host.begin(), host.end());
	p1.insert(p1.end(), host.begin(), host.end());
	p1[0] = 0x00;
	Bytes c1 = cmd(0x15, 0x01, {});
	c1.push_back(0x00);
	c1.push_back(0x02);
	c1.insert(c1.end(), host.begin(), host.end());
	c1.insert(c1.end(), host.begin(), host.end());
	a = send(L, c1);
	assert(a.size() == 17 && a[8] == 0x01 && a[9] == 0x04 && a[10] == 0x01);
	assert(memcmp(a.data() + 11, mac, 6) == 0); // the advertised address
	const uint8_t A1[16] = { 0x35, 0x03, 0xe9, 0x29, 0x82, 0x87,
				 0x71, 0x24, 0xbe, 0xa8, 0x0c, 0x66,
				 0x46, 0x15, 0x83, 0x4b };
	const uint8_t B1[16] = { 0x5c, 0xf6, 0xee, 0x79, 0x2c, 0xdf,
				 0x05, 0xe1, 0xba, 0x2b, 0x63, 0x25,
				 0xc4, 0x1a, 0x5f, 0x10 };
	Bytes c4 = cmd(0x15, 0x04, {});
	c4.push_back(0x00);
	c4.insert(c4.end(), A1, A1 + 16);
	a = send(L, c4);
	assert(a.size() == 25 && memcmp(a.data() + 9, B1, 16) == 0);
	Bytes c3 = cmd(0x15, 0x03, {});
	c3.push_back(0x00);
	a = send(L, c3);
	assert(a.size() == 9 && a[8] == 0x01);
	// the bond libjoycon2 encrypts with and saves (deferred while the
	// link is not yet streaming steadily, as for the Joy-Cons)
	const jc2_bond_t &bd = g_dev.proto.bond;
	assert(g_dev.bond_dirty);
	assert(bd.has_host && memcmp(bd.host_addr, host.data(), 6) == 0);
	assert(bd.has_ltk[0]);
	for (int i = 0; i < 16; i++)
		assert(bd.ltk[0][i] == (uint8_t)(A1[i] ^ B1[i]));

	// native input: CCCD 0x000F -> 0x09 / 0x0A notifications, 63 bytes
	L.notes.clear();
	r = att(L, { 0x12, 0x0F, 0x00, 0x01, 0x00 });
	assert(r[0] == 0x13);
	pump(L, 6);
	Bytes in = lastNote(L, 0x000E);
	assert(in.size() == NS2_REPORT_LEN);
	assert(in[1] == (gc ? 0x1F : 0x23));
	assert(in[5] == 0x00 && in[6] == 0x08 && in[7] == 0x80); // centre

	// rumble on 0x0012: the 0x00-led Bluetooth write reaches the app
	Bytes w = { 0x52, 0x12, 0x00, 0x00 };
	if (gc) {
		w.insert(w.end(), { 0x61, 0x00, 0x01 });
	} else {
		const uint8_t blk[16] = { 0x50, 0x81, 0x01, 0x10, 0x1e };
		w.insert(w.end(), blk, blk + 16);
		w.insert(w.end(), blk, blk + 16);
	}
	att(L, w, false);
	pump(L, 2);
	jc2_poll(&g_dev, 500u);
	assert(g_rumble.size() == w.size() - 3);
	if (gc) {
		assert(ns2BleGcRumble(g_rumble.data(),
				      (uint16_t)g_rumble.size()) == 1);
	} else {
		uint8_t l[16], rr[16];
		assert(ns2BlePro2Rumble(g_rumble.data(),
					(uint16_t)g_rumble.size(), l, rr));
		assert(l[0] == 0x50 && rr[0] == 0x50);
	}
	if (gc) {
		// the Bluetooth writers' form [00][5x][motor][00][00]
		// (BlueRetro, Switch2Kit): 1 runs, 2 stops, 0 is off
		const uint8_t on[5] = { 0x00, 0x51, 0x01, 0x00, 0x00 };
		const uint8_t stop[5] = { 0x00, 0x52, 0x02, 0x00, 0x00 };
		const uint8_t off[5] = { 0x00, 0x53, 0x00, 0x00, 0x00 };
		assert(ns2BleGcRumble(on, 5) == 1);
		assert(ns2BleGcRumble(stop, 5) == 0);
		assert(ns2BleGcRumble(off, 5) == 0);
		// 0x0016: [00][4 rumble bytes][command] -- the command is
		// answered and the rumble prefix reaches the app
		g_rumble.clear();
		L.notes.clear();
		Bytes w16 = { 0x52, 0x16, 0x00, 0x00, 0x54, 0x01, 0x00, 0x00 };
		Bytes c = cmd(0x10, 0x01, {});
		w16.insert(w16.end(), c.begin(), c.end());
		att(L, w16, false);
		pump(L, 6);
		jc2_poll(&g_dev, 600u);
		Bytes a16 = lastNote(L, 0x001A);
		assert(a16.size() >= 8 && a16[0] == 0x10 && a16[1] == 0x01);
		assert(g_rumble.size() == 5 &&
		       ns2BleGcRumble(g_rumble.data(), 5) == 1);
	}
	printf("ns2_ble: %s profile ok\n", gc ? "GameCube" : "Pro Controller 2");
}

static void testJoyconRegression(void)
{
	Link L;
	uint8_t mac[6], adv[31];
	start(JC2_PROFILE_JOYCON, L, mac, adv);
	assert(jc2_profile_get() == JC2_PROFILE_JOYCON);
	// 0x2066 / 0x2067 Joy-Con 2, libjoycon2's own UUIDs
	assert(adv[12] == 0x66 || adv[12] == 0x67);
	assert(adv[13] == 0x20);
	const uint8_t side = adv[12] == 0x66 ? 0 : 1;
	auto chars = discover(L);
	bool saw = false;
	for (auto &c : chars)
		if (c.first == 0x000E) {
			assert(c.second ==
			       uuidLe(side == 0 ?
					      "d5a9e01e-2ffc-4cca-b20c-8b67142bf442" :
					      "cc1bbbb5-7354-4d32-a716-a81cb241a32a"));
			saw = true;
		}
	assert(saw);
	assert(jc2_profile_uuid(0x000E) == nullptr);
	(void)side;
	printf("ns2_ble: Joy-Con 2 pair unchanged\n");
}

// Each Joy-Con 2 side against the owner's genuine pair (fixture): the whole
// attribute table, every plain Read (GAP name "Joy-Con 2 (L)" / "(R)",
// appearance 0x03C4), the cache key by Read By Type at 0x0006 and no 0x2B2A
static void testJoyconGenuine(uint8_t mode)
{
	Link L;
	uint8_t mac[6], adv[31];
	start(JC2_PROFILE_JOYCON, L, mac, adv, mode);
	const bool left = adv[12] == 0x67;
	assert(adv[12] == (mode == JC2_MODE_LEFT_ONLY ? 0x67 : 0x66));
	checkGatt(L, left ? JC_L_ATTRS : JC_R_ATTRS, true);
	Bytes rbt = { 0x08, 0x01, 0x00, 0xFF, 0xFF };
	Bytes c3u = uuidLe("00c5af5d-1964-4e30-8f51-1956f96bd283");
	rbt.insert(rbt.end(), c3u.begin(), c3u.end());
	Bytes ck = att(L, rbt);
	assert(ck.size() == 12 && ck[0] == 0x09 && ck[1] == 10);
	assert((ck[2] | ck[3] << 8) == 0x0006);
	assert(Bytes(ck.begin() + 4, ck.end()) ==
	       hexBytes(left ? JC_L_CK_HEX : JC_R_CK_HEX));
	Bytes dh = att(L, { 0x08, 0x01, 0x00, 0xFF, 0xFF, 0x2A, 0x2B });
	assert(dh == Bytes({ 0x01, 0x08, 0x01, 0x00, 0x0A }));
	printf("ns2_ble: Joy-Con 2 (%c) matches the genuine pad\n",
	       left ? 'L' : 'R');
}

int main()
{
	testProfile(JC2_PROFILE_PRO2);
	testProfile(JC2_PROFILE_NSO_GC);
	testJoyconRegression();
	testJoyconGenuine(JC2_MODE_RIGHT_ONLY);
	testJoyconGenuine(JC2_MODE_LEFT_ONLY);
	// the pure decoders refuse USB-form writes
	const uint8_t usb[4] = { 0x03, 0x61, 0x00, 0x01 };
	assert(ns2BleGcRumble(usb, 4) == -1);
	puts("ns2_ble: OK");
	return 0;
}
