"""GameCube adapter EP0 at 8 bytes: OpenPuck/ep0_pack.h.

The genuine adapter (mode 19) declares bMaxPacketSize0 = 8; the core's TinyUSB
runs EP0 at 64. mode_gc_adapter.cpp wraps dcd_edpt_xfer / tud_control_xfer /
usbd_control_xfer_cb and runs every EP0 data piece through ep0_pack.h.

This drives the real ep0_pack.h between a model of usbd_control.c (pieces of
up to 64 bytes, the data stage ends on a piece under 64 or at wLength, a
zero-length packet after a full 64-byte piece short of wLength) and a USB 2.0
host with bMaxPacketSize0 = 8, for every data length 0..300 against several
wLength values, IN and OUT:
  - every packet on the wire is at most 8 bytes;
  - the host gets exactly the data (IN) / the device gets exactly what the
    host sent (OUT);
  - the device goes to the status stage exactly when the host does: after a
    short packet or at wLength, with a zero-length packet when the data ends
    on a full 8-byte packet short of wLength;
  - usbd_control.c sees one completion per piece, with the piece's length.
It also checks the firmware wiring (the wraps, the Makefile flags, the
descriptor's bMaxPacketSize0).

  python3 tests/ep0_pack/run.py
"""

import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "ep0_pack.h"

static Ep0Pack s_pack;

// ---- the dcd: one transfer in flight on EP0 ----
struct Pending { bool on; uint8_t ep; uint8_t *buf; uint16_t len; };
static Pending s_dcd;
static std::vector<uint8_t> s_wirePackets; // sizes of all data packets
static void realDcd(uint8_t ep, uint8_t *buf, uint16_t len)
{
	assert(!s_dcd.on);
	s_dcd = Pending{ true, ep, buf, len };
}
static void wrapDcd(uint8_t ep, uint8_t *buf, uint16_t len)
{
	ep0PackXfer(&s_pack, ep, (ep & 0x80) != 0, &buf, &len);
	realDcd(ep, buf, len);
}

// ---- usbd_control.c ----
struct Ctrl { bool in; uint8_t *buf; uint16_t dataLen, xferred, wLength; bool statusIssued; int pieces; };
static Ctrl s_c;
static uint8_t s_epbuf[64];
static std::vector<uint16_t> s_pieceLens;

static void statusStage()
{
	s_c.statusIssued = true;
	wrapDcd(s_c.in ? 0x00 : 0x80, nullptr, 0);
}
static void dataStageXact()
{
	uint16_t x = (uint16_t)(s_c.dataLen - s_c.xferred);
	if (x > 64) x = 64;
	if (s_c.in && x) memcpy(s_epbuf, s_c.buf, x);
	wrapDcd(s_c.in ? 0x80 : 0x00, x ? s_epbuf : nullptr, x);
}
static void tudControlXfer(bool in, uint16_t wLength, uint8_t *buf, uint16_t len)
{
	ep0PackBegin(&s_pack, wLength); // the wrap
	s_c = Ctrl{ in, buf, (uint16_t)(len < wLength ? len : wLength), 0, wLength, false, 0 };
	if (wLength) dataStageXact(); else statusStage();
}
static void realCb(uint8_t ep, uint32_t n)
{
	const bool in = (ep & 0x80) != 0;
	if (in != s_c.in) { assert(n == 0); return; } // status done
	s_pieceLens.push_back((uint16_t)n);
	if (!s_c.in) memcpy(s_c.buf, s_epbuf, n);
	s_c.xferred += (uint16_t)n;
	s_c.buf += n;
	if (s_c.wLength == s_c.xferred || n < 64) statusStage();
	else dataStageXact();
}
static void wrapCb(uint8_t ep, uint32_t n)
{
	uint8_t *buf = nullptr;
	uint16_t len = 0;
	switch (ep0PackDone(&s_pack, ep, n, &buf, &len)) {
	case EP0_PACK_ISSUE: realDcd(ep, buf, len); return;
	case EP0_PACK_REPORT: realCb(ep, len); return;
	default: realCb(ep, n); return;
	}
}

// IN: the host reads packets until a short one or wLength
static void runIn(uint16_t dataLen, uint16_t wLength)
{
	std::vector<uint8_t> src(dataLen + 1u);
	for (size_t i = 0; i < dataLen; i++) src[i] = (uint8_t)(i * 7 + 3);
	memset(&s_dcd, 0, sizeof s_dcd);
	s_pieceLens.clear();
	tudControlXfer(true, wLength, src.data(), dataLen);
	std::vector<uint8_t> got;
	bool hostDone = wLength == 0;
	int guard = 0;
	while (!hostDone) {
		assert(++guard < 1000);
		// the host wants data: the device must have an IN packet ready
		if (!(s_dcd.on && s_dcd.ep == 0x80)) {
			printf("IN %u/%u: host waits for data, device %s\n", dataLen, wLength,
			       s_dcd.on ? "in status" : "idle");
			assert(0);
		}
		Pending p = s_dcd;
		s_dcd.on = false;
		assert(p.len <= EP0_PACK_MPS);
		if (p.len) got.insert(got.end(), p.buf, p.buf + p.len);
		if (p.len < EP0_PACK_MPS || got.size() >= wLength) hostDone = true;
		wrapCb(0x80, p.len);
	}
	// the host sends its status (OUT ZLP): the device must be waiting for it
	if (!(s_dcd.on && s_dcd.ep == 0x00 && s_dcd.len == 0 && s_c.statusIssued)) {
		printf("IN %u/%u: device not in status when the host is\n", dataLen, wLength);
		assert(0);
	}
	const size_t want = dataLen < wLength ? dataLen : wLength;
	assert(got.size() == want && (!want || memcmp(got.data(), src.data(), want) == 0));
	// usbd_control.c saw one completion per piece of up to 64
	size_t sum = 0;
	for (uint16_t l : s_pieceLens) { assert(l <= 64); sum += l; }
	assert(sum == want);
	s_dcd.on = false;
	wrapCb(0x00, 0);
}

// OUT: the host sends wLength bytes in packets of 8; the device takes dataLen
static void runOut(uint16_t wLength)
{
	std::vector<uint8_t> src(wLength + 1u), dst(wLength + 64, 0xEE);
	for (size_t i = 0; i < wLength; i++) src[i] = (uint8_t)(i * 5 + 1);
	memset(&s_dcd, 0, sizeof s_dcd);
	s_pieceLens.clear();
	tudControlXfer(false, wLength, dst.data(), wLength);
	size_t sent = 0;
	int guard = 0;
	while (sent < wLength) {
		assert(++guard < 1000);
		assert(s_dcd.on && s_dcd.ep == 0x00 && s_dcd.len > 0);
		Pending p = s_dcd;
		s_dcd.on = false;
		size_t k = wLength - sent;
		if (k > EP0_PACK_MPS) k = EP0_PACK_MPS;
		assert(k <= p.len);
		memcpy(p.buf, src.data() + sent, k);
		sent += k;
		wrapCb(0x00, (uint32_t)k);
	}
	assert(s_dcd.on && s_dcd.ep == 0x80 && s_dcd.len == 0 && s_c.statusIssued);
	assert(memcmp(dst.data(), src.data(), wLength) == 0);
	s_dcd.on = false;
	wrapCb(0x80, 0);
}

int main()
{
	const uint16_t wls[] = { 0, 1, 7, 8, 9, 16, 18, 63, 64, 65, 128, 255, 256, 300 };
	int n = 0;
	for (uint16_t w : wls)
		for (uint16_t d = 0; d <= 300; d++) {
			runIn(d, w);
			n++;
		}
	for (uint16_t w = 1; w <= 300; w++) runOut(w);
	// the descriptors mode 19 serves: device 18, config 41, report 214,
	// strings 4 / 18 / 16 ("WUP-028": ends on a full packet) / 22
	const uint16_t real[] = { 18, 41, 214, 4, 18, 16, 22, 9 };
	for (uint16_t d : real) { runIn(d, 255); runIn(d, 64); runIn(d, d); }
	// a stage left mid-way (a new SETUP) does not leak into the next
	memset(&s_dcd, 0, sizeof s_dcd);
	std::vector<uint8_t> big(40, 1);
	tudControlXfer(true, 255, big.data(), 40);
	s_dcd.on = false; // the host abandoned it
	runIn(16, 255);
	printf("ep0_pack: %d IN and 300 OUT stages ok\n", n);
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    src = Path(td) / 't.cpp'
    exe = Path(td) / 't'
    src.write_text(test, encoding='utf-8')
    subprocess.run(['g++', '-std=c++14', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(R / 'OpenPuck'), str(src), '-o', str(exe)],
                   check=True)
    subprocess.run([str(exe)], check=True)

# the firmware wiring
mk = (R / 'Makefile').read_text(encoding='utf-8')
for sym in ('dcd_edpt_xfer', 'tud_control_xfer', 'usbd_control_xfer_cb'):
    assert '-Wl,--wrap=' + sym in mk, sym + ' not wrapped in Makefile'
gca = (R / 'OpenPuck/mode_gc_adapter.cpp').read_text(encoding='utf-8')
for s in ('__wrap_dcd_edpt_xfer', '__real_dcd_edpt_xfer', '__wrap_tud_control_xfer',
          '__real_tud_control_xfer', 'dev->bMaxPacketSize0 = EP0_PACK_MPS;',
          'g_usbMode == MODE_GC_ADAPTER && (ep & 0x7Fu) == 0'):
    assert s in gca, s
xu = (R / 'OpenPuck/xinput_usb.cpp').read_text(encoding='utf-8')
assert 'gcAdapterEp0Done(rhport, ep, &length)' in xu
assert xu.index('gcAdapterEp0Done') < xu.index('__real_usbd_control_xfer_cb(rhport')
print('ep0_pack: firmware wiring ok')
