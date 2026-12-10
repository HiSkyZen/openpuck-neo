"""USB descriptors of the Switch 2 USB modes 18 (Pro Controller 2) and 26
(NSO GameCube controller): OpenPuck/ns2_usb_desc.h.

Compiles the real ns2_usb_desc.h and usb_desc_check.h on the host and checks
every variant the firmware can present (Pro Controller 2 with USB audio on /
off, NSO GameCube controller):
  - the device descriptor and configuration as the Adafruit core builds them
    after usbIdentity / getInterfaceDescriptor / nintendoUsbConfigAttributes
    equal the owner's genuine pads read from the hub
    (fixtures/genuine_usb_2026-12-10.json): the GameCube controller byte for
    byte; the Pro Controller 2 with audio (268 bytes, bcdDevice 2.01) byte for
    byte but its two isochronous endpoint addresses (0x03 / 0x83 -> EP8, the
    nRF52840's only isochronous endpoint); with audio off the factory pad
    HIDMaestro recorded (80 bytes, bcdDevice 1.01, fixtures/);
  - each passes the validator the firmware runs before attach (wTotalLength,
    interface numbering, endpoint counts / sizes / intervals, nRF52840
    endpoint numbers, no endpoint used twice) and the firmware's byte-for-byte
    guard ns2UsbCheckLayout, which refuses the other variant and any changed
    byte;
  - the strings (LANGIDs, "Config_0", "If_Hid", product, serial "00") are the
    genuine pads' and the firmware serves them;
  - the HID descriptor's report length is the report descriptor's;
  - the Pro Controller 2 report descriptor is the genuine one; the GameCube
    one differs only in the two report IDs, and those IDs are the ones the
    console capture shows the GameCube pad using (input 0x0A, rumble 0x03);
  - MS OS 1.0: the 0xEE string the firmware serves (xinput_strings.cpp) has
    vendor code 0x01, Extended Compat ID (WINUSB on IF1) and Extended
    Properties equal the genuine ones and pass the validator.

  python3 tests/ns2_usb/run.py
"""

import json
import re
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
FIX = json.loads((R / 'tests/ns2_usb/fixtures/hidmaestro_switch2_pro.json')
                 .read_text(encoding='utf-8'))
# the owner's genuine pads read from the hub (2026-12-10)
U = json.loads((R / 'tests/ns2_usb/fixtures/genuine_usb_2026-12-10.json')
               .read_text(encoding='utf-8'))


def carr(name, hexs):
    b = bytes.fromhex(hexs)
    return 'static const uint8_t %s[%d] = {%s};\n' % (
        name, len(b), ','.join('0x%02x' % x for x in b))


def first_lines(p, n):
    return [l.strip() for l in (R / p).read_text().splitlines() if l.strip()][:n]


# report IDs the console capture shows (ndeadly, facts only)
in_gc = {l[:2] for l in first_lines('tests/ns2_proto/fixtures/usb_in_gc.txt', 200)}
in_pro = {l[:2] for l in first_lines('tests/ns2_proto/fixtures/usb_in_pro2.txt', 200)}
out_gc = {l[:2] for l in first_lines('tests/ns2_proto/fixtures/usb_out_gc.txt', 200)} - {'00'}
out_pro = {l[:2] for l in first_lines('tests/ns2_proto/fixtures/usb_out_pro2.txt', 200)} - {'00'}
assert in_gc == {'0a'}, in_gc
assert in_pro == {'09'}, in_pro
assert out_gc == {'03'}, out_gc
assert out_pro == {'02'}, out_pro

# the 0xEE string the firmware serves in modes 18 / 26
xs = (R / 'OpenPuck/xinput_strings.cpp').read_text(encoding='utf-8')
m = re.search(r'modeIsNs2Usb\(g_usbMode\) && index == 0xEE\).*?\{(.*?)\};', xs, re.S)
assert m, 'xinput_strings.cpp: no Switch 2 MS OS 1.0 string'
vals = re.findall(r"'(.)'|(0x[0-9A-Fa-f]+)", m.group(1).split('=', 1)[1])
s16 = []
for ch, hx in vals:
    s16.append(ord(ch) if ch else int(hx, 16))
assert '| 18u)' in m.group(1) and len(s16) == 8, s16  # header, then 8 code units
fw_str = bytes([18, 3]) + b''.join(bytes([v & 0xFF, v >> 8]) for v in s16)
assert fw_str.hex() == FIX['microsoftOs']['string'], (fw_str.hex(), FIX['microsoftOs']['string'])

# both pads: the same strings but the product, no strings past 6, the same
# 0xEE; the header serves exactly these
hdr = (R / 'OpenPuck/ns2_usb_desc.h').read_text(encoding='utf-8')
def hdef(n):
    return re.search(r'#define %s "([^"]*)"' % n, hdr).group(1)
assert U['pro2']['string0'] == U['gc']['string0']
for pad, prod in (('pro2', 'NS2_USB_PRODUCT_PRO2'), ('gc', 'NS2_USB_PRODUCT_GC')):
    st = U[pad]['strings']
    assert st['1'] == hdef('NS2_USB_MANUFACTURER'), st
    assert st['2'] == st['6'] == hdef(prod), st
    assert st['3'] == hdef('NS2_USB_SERIAL'), st
    assert st['4'] == hdef('NS2_USB_CONFIG_NAME'), st
    assert st['5'] == hdef('NS2_USB_IF_HID_NAME'), st
    assert st['7'] is None and st['8'] is None
    assert U[pad]['msOsString'] == FIX['microsoftOs']['string']
# the firmware serves them (xinput_strings.cpp) and the serial (usbIdentity)
assert 'NS2_USB_CONFIG_NAME' in xs and 'NS2_USB_IF_HID_NAME' in xs
assert 'NS2_USB_LANGIDS' in xs

ms = FIX['microsoftOs']
test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "usb_desc_check.h"
#include "ns2_usb_desc.h"
''' + carr('G_DEV', FIX['deviceDescriptor']) + carr('G_CFG', FIX['configurationDescriptor']) \
    + carr('G_REPORT', FIX['reportDescriptor']) + carr('G_MS_STR', ms['string']) \
    + carr('G_MS_COMPAT', ms['extendedCompatId']) + carr('G_MS_PROPS', ms['extendedProperties']) \
    + carr('U_PRO_DEV', U['pro2']['deviceDescriptor']) + carr('U_PRO_CFG', U['pro2']['configurationDescriptor']) \
    + carr('U_GC_DEV', U['gc']['deviceDescriptor']) + carr('U_GC_CFG', U['gc']['configurationDescriptor']) \
    + carr('U_STR0', U['gc']['string0']) + r'''
typedef std::vector<uint8_t> Bytes;

static Bytes coreDevice(bool gc, bool audioOn)
{
	// Adafruit core device descriptor: strings 1/2/3, one configuration;
	// usbIdentity sets bcdUSB, IDs, bcdDevice and the class triple
	Bytes d = { 18, 1, 0, 0, NS2_USB_DEV_CLASS, NS2_USB_DEV_SUBCLASS,
		    NS2_USB_DEV_PROTOCOL, 64, 0, 0, 0, 0, 0, 0, 1, 2, 3, 1 };
	d[2] = NS2_USB_BCD_USB & 0xFF;
	d[3] = NS2_USB_BCD_USB >> 8;
	d[8] = NS2_VID & 0xFF;
	d[9] = NS2_VID >> 8;
	d[10] = ns2UsbPid(gc) & 0xFF;
	d[11] = ns2UsbPid(gc) >> 8;
	d[12] = ns2UsbBcdDevice(gc, audioOn) & 0xFF;
	d[13] = ns2UsbBcdDevice(gc, audioOn) >> 8;
	return d;
}

static Bytes coreConfig(bool gc, bool audioOn)
{
	// the core's header (allocInterface(2 or 5), attributes / power from
	// usbIdentity, iConfiguration from nintendoUsbConfigAttributes) + the
	// function block getInterfaceDescriptor copies
	Bytes c = { 9, 2, 0, 0, ns2UsbNumItf(gc, audioOn), 1,
		    NS2_USB_STR_CONFIG, NS2_USB_CFG_ATTR,
		    (uint8_t)(NS2_USB_MAX_POWER_MA / 2) };
	c.insert(c.end(), NS2_USB_FUNC_DESC,
		 NS2_USB_FUNC_DESC + NS2_USB_FUNC_DESC_LEN);
	if (ns2UsbAudio(gc, audioOn))
		c.insert(c.end(), NS2_USB_AUDIO_DESC,
			 NS2_USB_AUDIO_DESC + NS2_USB_AUDIO_DESC_LEN);
	c[2] = (uint8_t)c.size();
	c[3] = (uint8_t)(c.size() >> 8);
	return c;
}

static void same(const Bytes &a, const uint8_t *g, size_t n, const char *what)
{
	if (a.size() != n) {
		printf("%s: %zu bytes, genuine %zu\n", what, a.size(), n);
		exit(1);
	}
	for (size_t i = 0; i < n; i++)
		if (a[i] != g[i]) {
			printf("%s byte %zu: %02x != genuine %02x\n", what, i,
			       a[i], g[i]);
			exit(1);
		}
}

static void validate(bool gc, bool audioOn)
{
	Bytes d = coreDevice(gc, audioOn), c = coreConfig(gc, audioOn);
	assert(udcCheckDevice(d.data(), 18) == UDC_OK);
	UdcInfo info;
	memset(&info, 0, sizeof info);
	const int r = udcCheckConfig(d.data(), c.data(), (uint16_t)c.size(),
				     &info);
	if (r != UDC_OK) {
		printf("validator: gc %d audio %d -> %s\n", gc, audioOn,
		       udcErrName(r));
		exit(1);
	}
	const bool audio = ns2UsbAudio(gc, audioOn);
	assert(info.numIf == (audio ? 5 : 2) && info.composite);
	assert(info.if0Class == 3);
	// 0x81 / 0x82 (+ 0x88), 0x01 / 0x02 (+ 0x08; the 8-bit mask keeps
	// EP8 as bit 0, which no endpoint else can use)
	assert(info.epUsedIn == ((1u << 1) | (1u << 2) | (audio ? 1u : 0u)));
	assert(info.epUsedOut == ((1u << 1) | (1u << 2) | (audio ? 1u : 0u)));
	// and the firmware's own byte-for-byte guard
	assert(ns2UsbCheckLayout(d.data(), c.data(), gc, audioOn) == 0);
}

int main()
{
	// every variant the firmware can present: Pro Controller 2 with USB
	// audio on (268 bytes) and off (80), the GameCube controller (80,
	// the setting does not apply)
	for (int gc = 0; gc < 2; gc++)
		for (int a = 0; a < 2; a++)
			validate(gc == 1, a == 1);
	assert(NS2_USB_CFG_LEN == 80 && NS2_USB_CFG_LEN_AUDIO == 268);
	assert(coreConfig(true, true).size() == 80);

	// the owner's genuine pads (2026-12-10): GameCube controller byte for
	// byte; Pro Controller 2 with audio byte for byte but the two
	// isochronous endpoint addresses (0x03 / 0x83 -> EP8)
	same(coreDevice(true, true), U_GC_DEV, sizeof U_GC_DEV, "gc device");
	same(coreConfig(true, false), U_GC_CFG, sizeof U_GC_CFG, "gc config");
	same(coreDevice(false, true), U_PRO_DEV, sizeof U_PRO_DEV,
	     "pro2 device");
	{
		Bytes ge(U_PRO_CFG, U_PRO_CFG + sizeof U_PRO_CFG);
		const size_t ep[2] = { 9 + NS2_USB_FUNC_DESC_LEN +
					       NS2_USB_AUDIO_EP_OUT_OFF + 2,
				       9 + NS2_USB_FUNC_DESC_LEN +
					       NS2_USB_AUDIO_EP_IN_OFF + 2 };
		assert(ge[ep[0]] == 0x03 && ge[ep[1]] == 0x83);
		ge[ep[0]] = NS2_USB_EP_ISO_OUT;
		ge[ep[1]] = NS2_USB_EP_ISO_IN;
		same(coreConfig(false, true), ge.data(), ge.size(),
		     "pro2 config");
		// the genuine layout itself only fails on the nRF52840
		// endpoint-number rule
		UdcInfo info;
		assert(udcCheckConfig(U_PRO_DEV, U_PRO_CFG, sizeof U_PRO_CFG,
				      &info) == UDC_EP_ADDR);
	}
	// with audio off: the factory-firmware pad as HIDMaestro recorded it
	same(coreDevice(false, false), G_DEV, sizeof G_DEV, "pro2 device off");
	same(coreConfig(false, false), G_CFG, sizeof G_CFG, "pro2 config off");
	{
		UdcInfo info;
		assert(udcCheckConfig(G_DEV, G_CFG, sizeof G_CFG, &info) ==
		       UDC_OK);
	}
	// the guard refuses the other variant and any changed byte
	{
		Bytes d = coreDevice(false, true), c = coreConfig(false, true);
		assert(ns2UsbCheckLayout(d.data(), c.data(), false, false) !=
		       0);
		Bytes d0 = coreDevice(false, false),
		      c0 = coreConfig(false, false);
		assert(ns2UsbCheckLayout(d0.data(), c0.data(), false, true) !=
		       0);
		for (size_t i = 0; i < c.size(); i++) {
			Bytes bad = c;
			bad[i] ^= 0x01;
			assert(ns2UsbCheckLayout(d.data(), bad.data(), false,
						 true) != 0);
		}
		for (size_t i = 0; i < d.size(); i++) {
			Bytes bad = d;
			bad[i] ^= 0x01;
			assert(ns2UsbCheckLayout(bad.data(), c.data(), false,
						 true) != 0);
		}
	}
	// one endpoint used twice is caught
	{
		Bytes pro = coreDevice(false, true), c = coreConfig(false, true);
		Bytes bad = c;
		bad[9 + NS2_USB_IF1_OFF + 9 + 2] = 0x01; // bulk OUT 0x02 -> 0x01
		UdcInfo info;
		assert(udcCheckConfig(pro.data(), bad.data(),
				      (uint16_t)bad.size(), &info) ==
		       UDC_EP_DUP);
		bad = c;
		bad[2] = 11; // wTotalLength
		assert(udcCheckConfig(pro.data(), bad.data(),
				      (uint16_t)bad.size(), &info) != UDC_OK);
		bad = c;
		bad[4] = 3; // bNumInterfaces
		assert(udcCheckConfig(pro.data(), bad.data(),
				      (uint16_t)bad.size(), &info) ==
		       UDC_NUM_IF);
		bad = c;
		// IF4's isochronous IN onto the OUT endpoint's address
		bad[9 + NS2_USB_FUNC_DESC_LEN + NS2_USB_AUDIO_EP_IN_OFF + 2] =
			0x08;
		assert(udcCheckConfig(pro.data(), bad.data(),
				      (uint16_t)bad.size(), &info) != UDC_OK);
	}
	// string 0: the genuine LANGIDs
	assert(sizeof U_STR0 == 2 + sizeof NS2_USB_LANGIDS);
	for (int i = 0; i < 3; i++)
		assert((U_STR0[2 + 2 * i] | U_STR0[3 + 2 * i] << 8) ==
		       NS2_USB_LANGIDS[i]);
	Bytes pro = coreDevice(false, true);
	Bytes c = coreConfig(false, false);

	// HID descriptor -> report descriptor length; report descriptors
	const uint8_t *hid = NS2_USB_FUNC_DESC + NS2_USB_HID_OFF;
	assert(hid[0] == 9 && hid[1] == 0x21 && hid[6] == 0x22);
	assert((hid[7] | (hid[8] << 8)) == sizeof NS2_REPORT_DESC_PRO2);
	assert(sizeof G_REPORT == sizeof NS2_REPORT_DESC_PRO2 &&
	       memcmp(G_REPORT, NS2_REPORT_DESC_PRO2, sizeof G_REPORT) == 0);
	assert(sizeof NS2_REPORT_DESC_GC == sizeof NS2_REPORT_DESC_PRO2);
	int diffs = 0;
	for (size_t i = 0; i < sizeof NS2_REPORT_DESC_GC; i++) {
		if (NS2_REPORT_DESC_GC[i] == NS2_REPORT_DESC_PRO2[i])
			continue;
		diffs++;
		assert(NS2_REPORT_DESC_GC[i - 1] == 0x85); // Report ID item
		assert((NS2_REPORT_DESC_PRO2[i] == 0x09 &&
			NS2_REPORT_DESC_GC[i] == 0x0A) ||
		       (NS2_REPORT_DESC_PRO2[i] == 0x02 &&
			NS2_REPORT_DESC_GC[i] == 0x03));
	}
	assert(diffs == 2);
	assert(ns2UsbReportDesc(false) == NS2_REPORT_DESC_PRO2);
	assert(ns2UsbReportDesc(true) == NS2_REPORT_DESC_GC);

	// MS OS 1.0
	uint8_t vendor = 0;
	assert(udcCheckMsos1String(G_MS_STR, sizeof G_MS_STR, &vendor) ==
	       UDC_OK);
	assert(vendor == NS2_MSOS1_VENDOR);
	assert(sizeof G_MS_COMPAT == sizeof NS2_MS_OS_10_COMPAT &&
	       memcmp(G_MS_COMPAT, NS2_MS_OS_10_COMPAT, sizeof G_MS_COMPAT) ==
		       0);
	assert(sizeof G_MS_PROPS == sizeof NS2_MS_OS_10_PROPS &&
	       memcmp(G_MS_PROPS, NS2_MS_OS_10_PROPS, sizeof G_MS_PROPS) ==
		       0);
	{
		UdcInfo info;
		assert(udcCheckConfig(pro.data(), c.data(),
				      (uint16_t)c.size(), &info) == UDC_OK);
		assert(udcCheckMsos1Compat(NS2_MS_OS_10_COMPAT,
					   sizeof NS2_MS_OS_10_COMPAT,
					   &info) == UDC_OK);
		// WINUSB on IF1, the bulk command channel
		assert(NS2_MS_OS_10_COMPAT[16] == 1);
	}
	puts("ns2_usb: descriptors ok");
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    src = Path(td) / 't.cpp'
    exe = Path(td) / 't'
    src.write_text(test, encoding='utf-8')
    subprocess.run(['g++', '-std=c++14', '-Wall', '-Wextra',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(R / 'OpenPuck'), str(src), '-o', str(exe)],
                   check=True)
    subprocess.run([str(exe)], check=True)

# the firmware side: the guard compares modes 18 / 26 with this block, the
# driver opens exactly these interfaces, the vendor router answers MS OS 1.0
guard = (R / 'OpenPuck/usb_safety.cpp').read_text(encoding='utf-8')
assert 'ns2UsbCheckLayout(dev, cfg, gc, g_jc2Set[J2_PRO2_AUDIO] != 0)' in guard
assert 'memcmp(cfg + 9, GC_ADAPTER_FUNC_DESC' in guard
assert '!modeIsNs2Usb(g_usbMode) &&' in guard, 'guard must trip modes 18/26 to Steam'
drv = (R / 'OpenPuck/mode_ns2_usb.cpp').read_text(encoding='utf-8')
assert 'NS2_MS_OS_10_COMPAT' in drv and 'NS2_MS_OS_10_PROPS' in drv
assert 'if (!modeIsNs2Usb(g_usbMode) || !itf)' in drv
assert 'setSerialDescriptor(NS2_USB_SERIAL)' in drv
assert 'ns2UsbBcdDevice(gc, g_ns2Audio)' in drv
assert 'cfg[6] = NS2_USB_STR_CONFIG' in drv
# the headset function is claimed whole (IF2..IF4) and SET_INTERFACE
# accepts only alt 0 / 1
assert 'return NS2_USB_AUDIO_AC_ALL;' in drv and 'if (a > 1)' in drv
# driver order: ns2 claims the audio IAD before the generic UAC1 driver
apps = (R / 'OpenPuck/usb_app_drivers.cpp').read_text(encoding='utf-8')
assert apps.index('ns2') < apps.index('uac1'), 'ns2 must precede uac1'
print('ns2_usb: firmware wiring ok')
