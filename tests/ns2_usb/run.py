"""USB descriptors of the Switch 2 USB modes 18 (Pro Controller 2) and 26
(NSO GameCube controller): OpenPuck/ns2_usb_desc.h.

Compiles the real ns2_usb_desc.h and usb_desc_check.h on the host and checks:
  - the device descriptor as the Adafruit core builds it after
    Ns2UsbController::usbIdentity() equals the genuine Pro Controller 2's
    (HIDMaestro switch2-pro-composite, fixtures/), with the PID of each pad;
  - the configuration as the core assembles it (9-byte header + the function
    block) equals the genuine 80-byte one except the three string indexes
    OpenPuck leaves at 0 (iConfiguration 4, iInterface 5 / 6);
  - both pass the validator the firmware runs before attach
    (wTotalLength, interface numbering, endpoint counts / sizes / intervals,
    nRF52840 endpoint numbers, no endpoint used twice), with the endpoint
    sets 0x81 / 0x01 / 0x02 / 0x82;
  - the HID descriptor's report length is the report descriptor's;
  - the Pro Controller 2 report descriptor is the genuine one; the GameCube
    one differs only in the two report IDs, and those IDs are the ones the
    console capture shows the GameCube pad using (input 0x0A, rumble 0x03);
  - MS OS 1.0: the 0xEE string the firmware serves (xinput_strings.cpp) has
    vendor code 0x01, Extended Compat ID (WINUSB on IF1) and Extended
    Properties equal the genuine ones and pass the validator;
  - the 268-byte later-firmware layout (UAC on IF2..4) is not what we serve.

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

ms = FIX['microsoftOs']
test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "usb_desc_check.h"
#include "ns2_usb_desc.h"
''' + carr('G_DEV', FIX['deviceDescriptor']) + carr('G_CFG', FIX['configurationDescriptor']) \
    + carr('G_REPORT', FIX['reportDescriptor']) + carr('G_MS_STR', ms['string']) \
    + carr('G_MS_COMPAT', ms['extendedCompatId']) + carr('G_MS_PROPS', ms['extendedProperties']) + r'''
typedef std::vector<uint8_t> Bytes;

static Bytes coreDevice(bool gc)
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
	d[12] = NS2_USB_BCD_DEVICE & 0xFF;
	d[13] = NS2_USB_BCD_DEVICE >> 8;
	return d;
}

static Bytes coreConfig()
{
	// the core's header (allocInterface(2), attributes / power from
	// usbIdentity) + the function block
	Bytes c = { 9, 2, 0, 0, NS2_USB_NUM_ITF, 1, 0, NS2_USB_CFG_ATTR,
		    (uint8_t)(NS2_USB_MAX_POWER_MA / 2) };
	c.insert(c.end(), NS2_USB_FUNC_DESC,
		 NS2_USB_FUNC_DESC + NS2_USB_FUNC_DESC_LEN);
	c[2] = (uint8_t)c.size();
	c[3] = (uint8_t)(c.size() >> 8);
	return c;
}

int main()
{
	// device
	Bytes pro = coreDevice(false), gc = coreDevice(true);
	assert(pro.size() == sizeof G_DEV && memcmp(pro.data(), G_DEV, 18) == 0);
	Bytes g = Bytes(G_DEV, G_DEV + 18);
	g[10] = 0x73; // 057E:2073, the NSO GameCube controller
	assert(memcmp(gc.data(), g.data(), 18) == 0);
	assert(udcCheckDevice(pro.data(), 18) == UDC_OK);

	// configuration
	Bytes c = coreConfig();
	assert(c.size() == sizeof G_CFG && c.size() == NS2_USB_CFG_LEN &&
	       NS2_USB_CFG_LEN == 80);
	Bytes ge(G_CFG, G_CFG + sizeof G_CFG);
	const size_t masked[3] = { 6, 9 + NS2_USB_IF0_OFF + 8,
				   9 + NS2_USB_IF1_OFF + 8 };
	const uint8_t genuine[3] = { 4, 5, 6 };
	for (int i = 0; i < 3; i++) {
		assert(ge[masked[i]] == genuine[i]);
		assert(c[masked[i]] == 0);
		ge[masked[i]] = 0;
	}
	for (size_t i = 0; i < c.size(); i++)
		if (c[i] != ge[i]) {
			printf("config byte %zu: %02x != genuine %02x\n", i,
			       c[i], ge[i]);
			return 1;
		}
	assert(G_CFG[7] == NS2_USB_CFG_ATTR && G_CFG[8] == 250);

	// the validator, nRF52840 endpoint rules on
	for (int pad = 0; pad < 2; pad++) {
		Bytes d = coreDevice(pad == 1);
		UdcInfo info;
		memset(&info, 0, sizeof info);
		assert(udcCheckConfig(d.data(), c.data(), (uint16_t)c.size(),
				      &info) == UDC_OK);
		assert(info.numIf == 2 && info.composite);
		assert(info.if0Class == 3);
		assert(info.epUsedIn == ((1u << 1) | (1u << 2)));
		assert(info.epUsedOut == ((1u << 1) | (1u << 2)));
	}
	// and the genuine one as well
	{
		UdcInfo info;
		assert(udcCheckConfig(G_DEV, G_CFG, sizeof G_CFG, &info) ==
		       UDC_OK);
	}
	// one endpoint used twice is caught
	{
		Bytes bad = c;
		bad[9 + NS2_USB_IF1_OFF + 9 + 2] = 0x01; // bulk OUT 0x02 -> 0x01
		UdcInfo info;
		assert(udcCheckConfig(pro.data(), bad.data(),
				      (uint16_t)bad.size(), &info) ==
		       UDC_EP_DUP);
		bad = c;
		bad[2] = 79; // wTotalLength
		assert(udcCheckConfig(pro.data(), bad.data(),
				      (uint16_t)bad.size(), &info) != UDC_OK);
		bad = c;
		bad[4] = 3; // bNumInterfaces
		assert(udcCheckConfig(pro.data(), bad.data(),
				      (uint16_t)bad.size(), &info) ==
		       UDC_NUM_IF);
	}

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
assert 'memcmp(cfg + 9, NS2_USB_FUNC_DESC, NS2_USB_FUNC_DESC_LEN)' in guard
assert 'memcmp(cfg + 9, GC_ADAPTER_FUNC_DESC' in guard
assert '!modeIsNs2Usb(g_usbMode) &&' in guard, 'guard must trip modes 18/26 to Steam'
drv = (R / 'OpenPuck/mode_ns2_usb.cpp').read_text(encoding='utf-8')
assert 'NS2_MS_OS_10_COMPAT' in drv and 'NS2_MS_OS_10_PROPS' in drv
assert 'if (!modeIsNs2Usb(g_usbMode) || !itf)' in drv
print('ns2_usb: firmware wiring ok')
