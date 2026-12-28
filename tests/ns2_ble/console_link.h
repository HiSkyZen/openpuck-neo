// A Switch 2 over libjoycon2's loopback link layer: connects, speaks ATT, sends commands. Shared by tests/ns2_ble and
// tests/ns2_pairing.
#pragma once
#include <assert.h>
#include <string.h>
#include <utility>
#include <vector>
#include "src/libjoycon2/jc2_ll_loopback.h"

typedef std::vector<uint8_t> Bytes;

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

static const uint8_t CONSOLE_ADDR[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };

static bool tryConnect(Link &L, uint8_t side, const uint8_t mac[6],
		       const uint8_t peer[6] = CONSOLE_ADDR)
{
	uint8_t pay[34] = {};
	memcpy(pay, peer, 6);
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
	L = Link();
	return jc2_lb_connect(&L.c, side, 0x05, pay);
}

static void connectConsole(Link &L, uint8_t side, const uint8_t mac[6],
			   const uint8_t peer[6] = CONSOLE_ADDR)
{
	assert(tryConnect(L, side, mac, peer));
	pump(L, 4);
}
