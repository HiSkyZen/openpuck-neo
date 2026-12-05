"""USB descriptor validation for the Xbox GIP modes (20/21/24/25) and the
validator the firmware runs before every attach (usb_desc_check.h).

Compiles the real usb_desc_check.h and gip_usb_desc.h on the host and checks:
  - the descriptors every GIP mode serves (device, configuration as the core
    assembles it, MS OS 1.0 string + Extended Compat ID, no BOS) pass and
    match MS-GIPUSB 2.2.1-2.2.3: bcdUSB 2.00, FF/47/D0, EP0 64, IF0 the GIP
    data interface (interrupt IN + OUT, 64 B, 4 ms), XGIP10 on IF0;
  - the 2026-12-05 composite build that bugchecked Windows (1209:4F58,
    class 00, 3 interfaces, XGIP10 in an MS OS 2.0 function subset) is
    rejected with UDC_XGIP_COMPOSITE, and so is XGIP10 in an MS OS 1.0
    compat descriptor of any usbccgp composite;
  - the core's WebUSB BOS + MS OS 2.0 (WINUSB) set passes on a puck-style
    composite, so non-GIP modes are not flagged;
  - a genuine-controller layout (IF0 GIP, IF1 audio alts with isochronous
    endpoints, IF2 alts) parses when the nRF52840 endpoint rule is off;
  - malformed descriptors are each caught (wTotalLength, bNumInterfaces,
    interface order, endpoint count / address / duplicate / size / interval,
    BOS on USB 2.00, MS OS 2.0 lengths).

  python3 tests/usb_desc/run.py
"""

from pathlib import Path
import subprocess
import tempfile

r = Path(__file__).resolve().parents[2]

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "usb_desc_check.h"
#include "gip_usb_desc.h"

typedef std::vector<uint8_t> Bytes;

static void put16(Bytes &b, size_t at, uint16_t v)
{
	b[at] = (uint8_t)v;
	b[at + 1] = (uint8_t)(v >> 8);
}

// Adafruit core default device descriptor after XboxGipController::usbIdentity()
static Bytes gipDevice(bool elite2)
{
	Bytes d = { 18, 1, 0, 0, GIP_DEV_CLASS, GIP_DEV_SUBCLASS,
		    GIP_DEV_PROTOCOL, 64, 0, 0, 0, 0, 0, 0, 1, 2, 3, 1 };
	put16(d, 2, GIP_USB_BCD);
	put16(d, 8, 0x045E);
	put16(d, 10, gipUsbPid(elite2));
	put16(d, 12, gipUsbBcdDevice(elite2));
	return d;
}

static void finishCfg(Bytes &c, uint8_t numIf)
{
	put16(c, 2, (uint16_t)c.size());
	c[4] = numIf;
}

// Configuration as the core assembles it: header, GIP (IN allocated first ->
// 0x81, OUT -> 0x01), then for the composite modes the WebUSB vendor
// interface (TUD_VENDOR_DESCRIPTOR, next endpoints 0x02 / 0x82).
static Bytes gipConfig(bool composite)
{
	Bytes c = { 9, 2, 0, 0, 0, 1, 0, 0xA0, 250 };
	uint8_t itf[GIP_ITF_DESC_LEN];
	gipBuildInterfaceDesc(itf, 0, 0x81, 0x01);
	c.insert(c.end(), itf, itf + GIP_ITF_DESC_LEN);
	if (composite) {
		const uint8_t web[] = { 9, 4, 1, 0, 2, 0xFF, 0, 0, 4,
					7, 5, 0x02, 2, 64, 0, 0,
					7, 5, 0x82, 2, 64, 0, 0 };
		c.insert(c.end(), web, web + sizeof web);
	}
	finishCfg(c, composite ? 2 : 1);
	return c;
}

static const uint8_t MSOS1_STRING[18] = { 18, 3, 'M', 0, 'S', 0, 'F', 0, 'T', 0,
					  '1', 0, '0', 0, '0', 0, 0x90, 0 };

// The MS OS 2.0 set and BOS of the build that bugchecked Windows (a0d9872)
static const uint8_t BAD_MSOS2[] = {
	0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x06, 0xCE, 0x00,
	0x08, 0x00, 0x01, 0x00, 0x00, 0x00, 0xC4, 0x00,
	0x08, 0x00, 0x02, 0x00, 0x00, 0x00, 0x1C, 0x00, 0x14, 0x00, 0x03, 0x00,
	'X', 'G', 'I', 'P', '1', '0', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00,
	0x08, 0x00, 0x02, 0x00, 0x02, 0x00, 0xA0, 0x00, 0x14, 0x00, 0x03, 0x00,
	'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00,
	0x84, 0x00, 0x04, 0x00, 0x07, 0x00, 0x2A, 0x00, 'D', 0x00, 'e', 0x00,
	'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00, 'I', 0x00, 'n', 0x00, 't',
	0x00, 'e', 0x00, 'r', 0x00, 'f', 0x00, 'a', 0x00, 'c', 0x00, 'e', 0x00,
	'G', 0x00, 'U', 0x00, 'I', 0x00, 'D', 0x00, 's', 0x00, 0x00, 0x00, 0x50,
	0x00, '{', 0x00, '9', 0x00, 'D', 0x00, '3', 0x00, '2', 0x00, 'F', 0x00,
	'8', 0x00, '2', 0x00, 'C', 0x00, '-', 0x00, '1', 0x00, 'F', 0x00, 'B',
	0x00, '2', 0x00, '-', 0x00, '4', 0x00, '4', 0x00, '8', 0x00, '6', 0x00,
	'-', 0x00, '8', 0x00, '5', 0x00, '0', 0x00, '1', 0x00, '-', 0x00, 'B',
	0x00, '6', 0x00, '1', 0x00, '4', 0x00, '5', 0x00, 'B', 0x00, '5', 0x00,
	'B', 0x00, 'A', 0x00, '3', 0x00, '3', 0x00, '6', 0x00, '}', 0x00, 0x00,
	0x00, 0x00, 0x00
};
static const uint8_t BAD_BOS[] = {
	0x05, 0x0F, 0x39, 0x00, 0x02,
	0x18, 0x10, 0x05, 0x00, 0x38, 0xB6, 0x08, 0x34, 0xA9, 0x09, 0xA0, 0x47,
	0x8B, 0xFD, 0xA0, 0x76, 0x88, 0x15, 0xB6, 0x65, 0x00, 0x01, 0x01, 0x00,
	0x1C, 0x10, 0x05, 0x00, 0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,
	0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F, 0x00, 0x00, 0x03, 0x06,
	0xCE, 0x00, 0x02, 0x00
};

// Adafruit_USBD_WebUSB.cpp: BOS (WebUSB vendor 1, MS OS 2.0 vendor 2, 0xB2 B)
// and its MS OS 2.0 set with WINUSB + DeviceInterfaceGUIDs on interface n.
static Bytes adafruitBos()
{
	Bytes b(BAD_BOS, BAD_BOS + sizeof BAD_BOS);
	b[53] = 0xB2;
	b[54] = 0x00;
	return b;
}

static Bytes adafruitMsos2(uint8_t itf)
{
	Bytes s(BAD_MSOS2, BAD_MSOS2 + 10 + 8);
	put16(s, 8, 0xB2);
	put16(s, 16, 0xB2 - 0x0A);
	// function subset: WINUSB + registry property (0xB2 - 0x0A - 0x08 = 0xA0)
	s.insert(s.end(), BAD_MSOS2 + 46, BAD_MSOS2 + sizeof BAD_MSOS2);
	s[18 + 4] = itf;
	assert(s.size() == 0xB2);
	return s;
}

// Puck-style composite: WebUSB IF0, boot mouse IF1, two HID slots
static Bytes puckConfig()
{
	Bytes c = { 9, 2, 0, 0, 0, 1, 0, 0xA0, 250 };
	const uint8_t web[] = { 9, 4, 0, 0, 2, 0xFF, 0, 0, 4,
				7, 5, 0x01, 2, 64, 0, 0,
				7, 5, 0x81, 2, 64, 0, 0 };
	c.insert(c.end(), web, web + sizeof web);
	for (uint8_t i = 1; i <= 3; i++) {
		const uint8_t hid[] = { 9, 4, i, 0, 1, 3, 0, 0, 0,
					9, 0x21, 0x11, 0x01, 0, 1, 0x22, 50, 0,
					7, 5, (uint8_t)(0x81 + i), 3, 64, 0, 1 };
		c.insert(c.end(), hid, hid + sizeof hid);
	}
	finishCfg(c, 4);
	return c;
}

static int check(const Bytes &dev, const Bytes &cfg, UdcInfo *info = nullptr)
{
	int r = udcCheckDevice(dev.data(), (uint16_t)dev.size());
	if (r)
		return r;
	return udcCheckConfig(dev.data(), cfg.data(), (uint16_t)cfg.size(), info);
}

int main()
{
	// --- every GIP mode: what the firmware serves -----------------------
	for (int m = 0; m < 4; m++) {
		const bool elite2 = m & 1, composite = (m & 2) != 0;
		Bytes dev = gipDevice(elite2), cfg = gipConfig(composite);
		UdcInfo info;
		assert(check(dev, cfg, &info) == UDC_OK);
		assert(!info.composite);
		assert(info.numIf == (composite ? 2 : 1));
		assert(udcCheckGipDataInterface(cfg.data(), (uint16_t)cfg.size()) == UDC_OK);
		assert(udcCheckBos(dev.data(), nullptr, 0, nullptr, nullptr) == UDC_OK);
		uint8_t vendor = 0;
		assert(udcCheckMsos1String(MSOS1_STRING, 18, &vendor) == UDC_OK);
		assert(vendor == GIP_MSOS1_VENDOR);
		assert(udcCheckMsos1Compat(GIP_MS_OS_10_COMPAT, sizeof GIP_MS_OS_10_COMPAT, &info) == UDC_OK);
		// a BOS would be served under bcdUSB 2.00
		Bytes bos = adafruitBos();
		assert(udcCheckBos(dev.data(), bos.data(), (uint16_t)bos.size(), nullptr, nullptr) == UDC_BOS_BCD);
		// MS-GIPUSB 2.2.1: bcdUSB 2.00, FF/47/D0, EP0 64, one configuration
		assert(dev[2] == 0x00 && dev[3] == 0x02 && dev[4] == 0xFF && dev[5] == 0x47 && dev[6] == 0xD0);
		assert(dev[7] == 64 && dev[17] == 1);
		// configuration: remote wakeup + bus powered 500 mA
		assert(cfg[7] == 0xA0 && cfg[8] == 250);
	}
	// a GIP device whose IF0 is not the data interface
	{
		Bytes dev = gipDevice(false), cfg = gipConfig(true);
		cfg[9 + 5] = 0x03;
		assert(check(dev, cfg) == UDC_GIP_LAYOUT);
		Bytes c2 = gipConfig(false);
		c2[9 + 9 + 6] = 8; // IN bInterval 8 > 4
		assert(check(dev, c2) == UDC_OK);
		assert(udcCheckGipDataInterface(c2.data(), (uint16_t)c2.size()) == UDC_GIP_LAYOUT);
	}

	// --- the build that bugchecked Windows ------------------------------
	{
		Bytes dev = { 18, 1, 0x10, 0x02, 0, 0, 0, 64, 0x09, 0x12, 0x58, 0x4F, 0x09, 0x05, 1, 2, 3, 1 };
		Bytes cfg = { 9, 2, 0, 0, 0, 1, 0, 0xA0, 250 };
		uint8_t itf[GIP_ITF_DESC_LEN];
		gipBuildInterfaceDesc(itf, 0, 0x81, 0x01);
		cfg.insert(cfg.end(), itf, itf + GIP_ITF_DESC_LEN);
		const uint8_t mouse[] = { 9, 4, 1, 0, 1, 3, 1, 2, 0,
					  9, 0x21, 0x11, 0x01, 0, 1, 0x22, 52, 0,
					  7, 5, 0x82, 3, 4, 0, 10 };
		cfg.insert(cfg.end(), mouse, mouse + sizeof mouse);
		const uint8_t web[] = { 9, 4, 2, 0, 2, 0xFF, 0, 0, 4,
					7, 5, 0x03, 2, 64, 0, 0,
					7, 5, 0x83, 2, 64, 0, 0 };
		cfg.insert(cfg.end(), web, web + sizeof web);
		finishCfg(cfg, 3);
		UdcInfo info;
		// structurally fine: the device descriptors were never malformed
		assert(check(dev, cfg, &info) == UDC_OK);
		assert(info.composite && info.numIf == 3);
		uint16_t msLen = 0;
		uint8_t msVendor = 0;
		assert(udcCheckBos(dev.data(), BAD_BOS, sizeof BAD_BOS, &msLen, &msVendor) == UDC_OK);
		assert(msLen == 206 && msVendor == 2);
		// ...but XGIP10 on a usbccgp function is what crashed Windows
		assert(udcCheckMsos2(BAD_MSOS2, sizeof BAD_MSOS2, msLen, &info) == UDC_XGIP_COMPOSITE);
		assert(udcCheckMsos1Compat(GIP_MS_OS_10_COMPAT, sizeof GIP_MS_OS_10_COMPAT, &info) == UDC_XGIP_COMPOSITE);
		// the same set is fine for a device usbccgp leaves whole
		UdcInfo whole = info;
		whole.composite = false;
		assert(udcCheckMsos2(BAD_MSOS2, sizeof BAD_MSOS2, msLen, &whole) == UDC_OK);
		// IAD triple EF/02/01 is composite too
		assert(udcWindowsComposite(0xEF, 0x02, 0x01, 2));
		assert(!udcWindowsComposite(0xFF, 0x47, 0xD0, 3));
		assert(!udcWindowsComposite(0x00, 0x00, 0x00, 1));
	}

	// --- non-GIP modes: the core's WebUSB descriptors pass ----------------
	{
		Bytes dev = { 18, 1, 0x10, 0x02, 0, 0, 0, 64, 0xDE, 0x28, 0x04, 0x13, 0x00, 0x01, 1, 2, 3, 1 };
		Bytes cfg = puckConfig();
		UdcInfo info;
		assert(check(dev, cfg, &info) == UDC_OK);
		assert(info.composite);
		Bytes bos = adafruitBos();
		uint16_t msLen = 0;
		uint8_t v = 0;
		assert(udcCheckBos(dev.data(), bos.data(), (uint16_t)bos.size(), &msLen, &v) == UDC_OK);
		assert(msLen == 0xB2 && v == 2);
		Bytes ms = adafruitMsos2(0);
		assert(udcCheckMsos2(ms.data(), (uint16_t)ms.size(), msLen, &info) == UDC_OK);
		// function subset naming an interface that is not there
		Bytes ms2 = adafruitMsos2(4);
		assert(udcCheckMsos2(ms2.data(), (uint16_t)ms2.size(), msLen, &info) == UDC_MSOS2);
		// BOS advertising another length than the set has
		assert(udcCheckMsos2(ms.data(), (uint16_t)ms.size(), 0xB0, &info) == UDC_MSOS2);
		// truncated set
		assert(udcCheckMsos2(ms.data(), (uint16_t)ms.size() - 2, 0, &info) == UDC_MSOS2);
		// BOS missing on USB 2.10
		assert(udcCheckBos(dev.data(), nullptr, 0, nullptr, nullptr) == UDC_BOS_BCD);
		// wrong capability count
		bos[4] = 3;
		assert(udcCheckBos(dev.data(), bos.data(), (uint16_t)bos.size(), nullptr, nullptr) == UDC_BOS);
	}

	// --- genuine-controller layout (MS-GIPUSB 2.2.2 / 2.2.4) --------------
	{
		Bytes dev = gipDevice(false);
		Bytes cfg = { 9, 2, 0, 0, 0, 1, 0, 0xA0, 250 };
		uint8_t itf[GIP_ITF_DESC_LEN];
		gipBuildInterfaceDesc(itf, 0, 0x82, 0x02);
		cfg.insert(cfg.end(), itf, itf + GIP_ITF_DESC_LEN);
		const uint8_t rest[] = {
			9, 4, 1, 0, 0, 0xFF, 0x47, 0xD0, 0,
			9, 4, 1, 1, 2, 0xFF, 0x47, 0xD0, 0,
			7, 5, 0x03, 1, 0xE4, 0, 1,
			7, 5, 0x83, 1, 0x40, 0, 1,
			9, 4, 2, 0, 0, 0xFF, 0x47, 0xD0, 0,
			9, 4, 2, 1, 2, 0xFF, 0x47, 0xD0, 0,
			7, 5, 0x04, 2, 64, 0, 0,
			7, 5, 0x84, 2, 64, 0, 0,
		};
		cfg.insert(cfg.end(), rest, rest + sizeof rest);
		finishCfg(cfg, 3);
		UdcInfo info;
		assert(udcCheckConfig(dev.data(), cfg.data(), (uint16_t)cfg.size(), &info, false) == UDC_OK);
		assert(!info.composite && info.numIf == 3);
		assert(udcCheckGipDataInterface(cfg.data(), (uint16_t)cfg.size()) == UDC_OK);
		// isochronous on EP3: the nRF52840 only has EP8 for that
		assert(udcCheckConfig(dev.data(), cfg.data(), (uint16_t)cfg.size(), &info) == UDC_EP_ADDR);
	}

	// --- malformed descriptors -------------------------------------------
	{
		const Bytes dev = gipDevice(false);
		Bytes c;
		c = gipConfig(true); put16(c, 2, (uint16_t)(c.size() - 1));
		assert(check(dev, c) == UDC_CFG_TOTAL || check(dev, c) == UDC_DESC_LEN);
		c = gipConfig(true); c.push_back(0);
		assert(check(dev, c) == UDC_OK); // bytes past wTotalLength are not sent
		c = gipConfig(true); put16(c, 2, (uint16_t)(c.size() + 1));
		assert(check(dev, c) == UDC_CFG_TOTAL);
		c = gipConfig(true); c[4] = 3;
		assert(check(dev, c) == UDC_NUM_IF);
		c = gipConfig(true); c[9 + 23 + 2] = 2; // IF1 numbered 2
		assert(check(dev, c) == UDC_IF_ORDER);
		c = gipConfig(true); c[9 + 4] = 3; // GIP claims 3 endpoints
		assert(check(dev, c) == UDC_NUM_EP);
		c = gipConfig(true); c[9 + 23 + 9 + 2] = 0x01; // WebUSB OUT = GIP OUT
		assert(check(dev, c) == UDC_EP_DUP);
		c = gipConfig(true); c[9 + 23 + 9 + 2] = 0x09;
		assert(check(dev, c) == UDC_EP_ADDR);
		c = gipConfig(true); c[9 + 23 + 9 + 2] = 0x00;
		assert(check(dev, c) == UDC_EP_ADDR);
		c = gipConfig(true); c[9 + 9 + 4] = 65;
		assert(check(dev, c) == UDC_EP_SIZE);
		c = gipConfig(true); c[9 + 9 + 6] = 0;
		assert(check(dev, c) == UDC_EP_INTERVAL);
		c = gipConfig(true); c[9 + 9 + 3] = 1; // isochronous on EP1
		assert(check(dev, c) == UDC_EP_ADDR);
		c = gipConfig(true); c[7] = 0x20;
		assert(check(dev, c) == UDC_POWER);
		c = gipConfig(true); c[9 + 9] = 1; // endpoint bLength 1
		assert(check(dev, c) == UDC_DESC_LEN);
		Bytes d2 = dev; d2[7] = 63;
		assert(udcCheckDevice(d2.data(), 18) == UDC_DEV_EP0);
		d2 = dev; d2[17] = 2;
		assert(udcCheckDevice(d2.data(), 18) == UDC_DEV_NCFG);
		uint8_t s[18];
		memcpy(s, MSOS1_STRING, 18); s[2] = 'N';
		assert(udcCheckMsos1String(s, 18, nullptr) == UDC_MSOS1);
		uint8_t m1[40];
		memcpy(m1, GIP_MS_OS_10_COMPAT, 40); m1[16] = 1;
		UdcInfo one; memset(&one, 0, sizeof one); one.numIf = 1;
		assert(udcCheckMsos1Compat(m1, 40, &one) == UDC_MSOS1);
		memcpy(m1, GIP_MS_OS_10_COMPAT, 40); m1[0] = 41;
		assert(udcCheckMsos1Compat(m1, 40, &one) == UDC_MSOS1);
	}

	puts("usb_desc: all tests passed");
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    src = Path(td) / 'test.cpp'
    exe = Path(td) / 'test'
    src.write_text(test, encoding='utf-8')
    subprocess.run(
        ['g++', '-std=c++14', '-Wall', '-Wextra', '-fsanitize=address,undefined',
         '-fno-sanitize-recover=all', '-I', str(r / 'OpenPuck'),
         str(src), '-o', str(exe)],
        check=True,
    )
    subprocess.run([str(exe)], check=True)
