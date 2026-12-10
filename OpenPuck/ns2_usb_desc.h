// ns2_usb_desc.h -- USB descriptors of the Switch 2 USB console modes:
// 18 = Pro Controller 2 (057E:2069), 26 = NSO GameCube controller (057E:2073).
//
// Pure: tests/ns2_usb validates them on the host with usb_desc_check.h, and
// usbDescGuardBeforeAttach compares what the core assembled with them byte
// for byte before the host sees the device.
//
// Ground truth: the descriptors and strings of the owner's genuine pads read
// from the hub (2026-12-10, tests/ns2_usb/fixtures/genuine_usb_2026-12-10.json),
// the same bytes as ndeadly's descriptors.md and HIDMaestro's captures:
//  - device: USB 2.00, class EF/02/01, bMaxPacketSize0 64, strings 1 / 2 / 3
//    ("Nintendo", the product, serial "00"), LANGIDs 0x0409 0x0402 0x0801
//  - NSO GameCube controller: bcdDevice 1.01, one 80-byte configuration
//    (iConfiguration 4 "Config_0", self powered, 500 mA) of two IAD functions:
//      IF0 HID (bcdHID 1.11, 97-byte report descriptor, iInterface 5
//          "If_Hid"), interrupt IN 0x81 / OUT 0x01, 64 bytes, 4 ms
//      IF1 vendor FF/00/00 (iInterface 6 = the product name), bulk OUT 0x02
//          / IN 0x82, 64 bytes: the command channel (ns2_proto.h)
//  - Pro Controller 2 on firmware 2.x (headset audio): bcdDevice 2.01, the
//    same two functions plus a third IAD of USB Audio 1.0 (268 bytes, five
//    interfaces): IF2 Audio Control (headphone out and mic in, each with
//    mute / volume), IF3 / IF4 Audio Streaming alt 0 (no endpoint) and alt 1
//    (48 kHz stereo 16-bit, isochronous 192 bytes, 1 ms). The genuine
//    endpoints are 0x03 OUT / 0x83 IN; the nRF52840's only isochronous
//    endpoint is EP8, so these two bytes read 0x08 / 0x88 here (the one
//    difference from the genuine pad).
//  - Pro Controller 2 with USB audio off (J2_PRO2_AUDIO = 0, the panel's
//    Pro Controller 2 card): the factory-firmware pad, bcdDevice 1.01 and the
//    GameCube controller's two-interface configuration, so Windows gets no
//    audio device to route sound to.
//
// Windows: MS OS 1.0 string 0xEE with vendor code 0x01 (both pads) binds
// WinUSB to IF1 (the Extended Compat ID) and registers Nintendo's device
// interface GUID for it (Extended Properties, as HIDMaestro and two device
// emulators serve: no capture holds a pad's own copy), so SDL / Steam can
// open the command channel. No BOS.
#pragma once
#include <stdint.h>
#include <string.h>

#ifndef NS2_VID
#define NS2_VID 0x057Eu
#endif

#define NS2_USB_BCD_USB 0x0200u
#define NS2_USB_BCD_DEVICE 0x0101u
#define NS2_USB_BCD_DEVICE_AUDIO 0x0201u
#define NS2_USB_DEV_CLASS 0xEFu
#define NS2_USB_DEV_SUBCLASS 0x02u
#define NS2_USB_DEV_PROTOCOL 0x01u
#define NS2_USB_CFG_ATTR 0xC0u
#define NS2_USB_MAX_POWER_MA 500u
#define NS2_USB_MANUFACTURER "Nintendo"
#define NS2_USB_PRODUCT_PRO2 "Switch 2 Pro Controller"
#define NS2_USB_PRODUCT_GC "Nintendo GameCube Controller"
#define NS2_USB_SERIAL "00"
#define NS2_USB_STR_CONFIG 4u
#define NS2_USB_STR_IF_HID 5u
#define NS2_USB_STR_IF_VENDOR 6u
#define NS2_USB_CONFIG_NAME "Config_0"
#define NS2_USB_IF_HID_NAME "If_Hid"
// string 6 is the product name again; strings past 6 stall
#define NS2_USB_STR_LAST 6u
// string 0: the three LANGIDs both genuine pads list
static const uint16_t NS2_USB_LANGIDS[3] = { 0x0409u, 0x0402u, 0x0801u };

#define NS2_USB_EP_HID_IN 0x81u
#define NS2_USB_EP_HID_OUT 0x01u
#define NS2_USB_EP_BULK_OUT 0x02u
#define NS2_USB_EP_BULK_IN 0x82u
#define NS2_USB_EP_SIZE 64u
#define NS2_USB_NUM_ITF 2u
#define NS2_USB_NUM_ITF_AUDIO 5u

// IAD + IF0 + HID + 2 EP, IAD + IF1 + 2 EP (genuine bytes)
#define NS2_USB_FUNC_DESC_LEN 71u
#define NS2_USB_IF0_OFF 8u
#define NS2_USB_IF0_LEN 32u
#define NS2_USB_IF1_OFF 48u
#define NS2_USB_IF1_LEN 23u
#define NS2_USB_HID_OFF 17u
static const uint8_t NS2_USB_FUNC_DESC[NS2_USB_FUNC_DESC_LEN] = {
	0x08, 0x0B, 0x00, 0x01, 0x03, 0x00, 0x00, 0x00, 0x09, 0x04, 0x00, 0x00,
	0x02, 0x03, 0x00, 0x00, 0x05, 0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22,
	0x61, 0x00, 0x07, 0x05, 0x81, 0x03, 0x40, 0x00, 0x04, 0x07, 0x05, 0x01,
	0x03, 0x40, 0x00, 0x04, 0x08, 0x0B, 0x01, 0x01, 0xFF, 0x00, 0x00, 0x00,
	0x09, 0x04, 0x01, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x06, 0x07, 0x05, 0x02,
	0x02, 0x40, 0x00, 0x00, 0x07, 0x05, 0x82, 0x02, 0x40, 0x00, 0x00,
};
#define NS2_USB_CFG_LEN (9u + NS2_USB_FUNC_DESC_LEN)

// Pro Controller 2 headset audio function (genuine bytes but the two
// isochronous endpoint addresses): IAD (IF2..IF4, class 01/01), IF2 Audio
// Control + its 71 bytes of terminals and feature units, IF3 (headphones,
// OUT) and IF4 (mic, IN) alt 0 / alt 1 + AS_GENERAL, FORMAT_TYPE, endpoint,
// EP_GENERAL
#define NS2_USB_AUDIO_DESC_LEN 188u
#define NS2_USB_AUDIO_AC_OFF 8u // IF2, past the IAD
#define NS2_USB_AUDIO_AC_ALL 180u // IF2..IF4, what the class driver claims
#define NS2_USB_AUDIO_EP_OUT_OFF 124u // IF3 alt 1's endpoint descriptor
#define NS2_USB_AUDIO_EP_IN_OFF 174u // IF4 alt 1's endpoint descriptor
#define NS2_USB_ITF_AC 2u
#define NS2_USB_ITF_AS_OUT 3u
#define NS2_USB_ITF_AS_IN 4u
#define NS2_USB_EP_ISO_OUT 0x08u // genuine 0x03
#define NS2_USB_EP_ISO_IN 0x88u // genuine 0x83
#define NS2_USB_ISO_SIZE 192u // 1 ms of 48 kHz stereo 16-bit
// feature unit 2 = headphones, 5 = mic (their mute / volume controls)
#define NS2_USB_FU_OUT 2u
#define NS2_USB_FU_IN 5u
static const uint8_t NS2_USB_AUDIO_DESC[NS2_USB_AUDIO_DESC_LEN] = {
	0x08, 0x0B, 0x02, 0x03, 0x01, 0x01, 0x00, 0x00, 0x09, 0x04, 0x02, 0x00,
	0x00, 0x01, 0x01, 0x00, 0x00, 0x0A, 0x24, 0x01, 0x00, 0x01, 0x47, 0x00,
	0x02, 0x03, 0x04, 0x0C, 0x24, 0x02, 0x01, 0x01, 0x01, 0x00, 0x02, 0x03,
	0x00, 0x00, 0x00, 0x0A, 0x24, 0x06, 0x02, 0x01, 0x01, 0x03, 0x00, 0x00,
	0x00, 0x09, 0x24, 0x03, 0x03, 0x02, 0x03, 0x00, 0x02, 0x00, 0x0C, 0x24,
	0x02, 0x04, 0x01, 0x02, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x09, 0x24,
	0x06, 0x05, 0x04, 0x01, 0x03, 0x00, 0x00, 0x09, 0x24, 0x03, 0x06, 0x01,
	0x01, 0x00, 0x05, 0x00, 0x09, 0x04, 0x03, 0x00, 0x00, 0x01, 0x02, 0x00,
	0x00, 0x09, 0x04, 0x03, 0x01, 0x01, 0x01, 0x02, 0x00, 0x00, 0x07, 0x24,
	0x01, 0x01, 0x00, 0x01, 0x00, 0x0B, 0x24, 0x02, 0x01, 0x02, 0x02, 0x10,
	0x01, 0x80, 0xBB, 0x00, 0x07, 0x05, 0x08, 0x0D, 0xC0, 0x00, 0x01, 0x07,
	0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x09, 0x04, 0x04, 0x00, 0x00, 0x01,
	0x02, 0x00, 0x00, 0x09, 0x04, 0x04, 0x01, 0x01, 0x01, 0x02, 0x00, 0x00,
	0x07, 0x24, 0x01, 0x06, 0x00, 0x01, 0x00, 0x0B, 0x24, 0x02, 0x01, 0x02,
	0x02, 0x10, 0x01, 0x80, 0xBB, 0x00, 0x07, 0x05, 0x88, 0x0D, 0xC0, 0x00,
	0x01, 0x07, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00,
};
#define NS2_USB_CFG_LEN_AUDIO \
	(9u + NS2_USB_FUNC_DESC_LEN + NS2_USB_AUDIO_DESC_LEN)
static_assert(NS2_USB_CFG_LEN_AUDIO == 268u, "the genuine 268-byte layout");

// Pro Controller 2 HID report descriptor (97 B, genuine): input 0x05 and
// 0x09 (63 B), output 0x02 (63 B)
static const uint8_t NS2_REPORT_DESC_PRO2[97] = {
	0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x05, 0x05, 0xFF, 0x09,
	0x01, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, 0x3F, 0x75, 0x08, 0x81,
	0x02, 0x85, 0x09, 0x09, 0x01, 0x95, 0x02, 0x81, 0x02, 0x05, 0x09,
	0x19, 0x01, 0x29, 0x15, 0x25, 0x01, 0x95, 0x15, 0x75, 0x01, 0x81,
	0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x03, 0x05, 0x01, 0x09, 0x01,
	0xA1, 0x00, 0x09, 0x30, 0x09, 0x31, 0x09, 0x33, 0x09, 0x35, 0x26,
	0xFF, 0x0F, 0x95, 0x04, 0x75, 0x0C, 0x81, 0x02, 0xC0, 0x05, 0xFF,
	0x09, 0x02, 0x26, 0xFF, 0x00, 0x95, 0x34, 0x75, 0x08, 0x81, 0x02,
	0x85, 0x02, 0x09, 0x01, 0x95, 0x3F, 0x91, 0x02, 0xC0,
};
// NSO GameCube controller (97 B, genuine): the same with input 0x0A for
// 0x09 and output 0x03 for 0x02
static const uint8_t NS2_REPORT_DESC_GC[97] = {
	0x05, 0x01, 0x09, 0x05, 0xA1, 0x01, 0x85, 0x05, 0x05, 0xFF, 0x09,
	0x01, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, 0x3F, 0x75, 0x08, 0x81,
	0x02, 0x85, 0x0A, 0x09, 0x01, 0x95, 0x02, 0x81, 0x02, 0x05, 0x09,
	0x19, 0x01, 0x29, 0x15, 0x25, 0x01, 0x95, 0x15, 0x75, 0x01, 0x81,
	0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x03, 0x05, 0x01, 0x09, 0x01,
	0xA1, 0x00, 0x09, 0x30, 0x09, 0x31, 0x09, 0x33, 0x09, 0x35, 0x26,
	0xFF, 0x0F, 0x95, 0x04, 0x75, 0x0C, 0x81, 0x02, 0xC0, 0x05, 0xFF,
	0x09, 0x02, 0x26, 0xFF, 0x00, 0x95, 0x34, 0x75, 0x08, 0x81, 0x02,
	0x85, 0x03, 0x09, 0x01, 0x95, 0x3F, 0x91, 0x02, 0xC0,
};

// MS OS 1.0
#define NS2_MSOS1_VENDOR 0x01u
static const uint8_t NS2_MS_OS_10_COMPAT[40] = {
	0x28, 0x00, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00, 0x01, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 'W',  'I',
	'N',  'U',  'S',  'B',	0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
// DeviceInterfaceGUID {6F13725E-EF0E-4FD3-AE5F-B2DE989EC825}
static const uint8_t NS2_MS_OS_10_PROPS[142] = {
	0x8E, 0x00, 0x00, 0x00, 0x00, 0x01, 0x05, 0x00, 0x01, 0x00, 0x84, 0x00,
	0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x28, 0x00, 'D',  0,    'e',  0,
	'v',  0,    'i',  0,	'c',  0,    'e',  0,	'I',  0,    'n',  0,
	't',  0,    'e',  0,	'r',  0,    'f',  0,	'a',  0,    'c',  0,
	'e',  0,    'G',  0,	'U',  0,    'I',  0,	'D',  0,    0,	  0,
	0x4E, 0x00, 0x00, 0x00, '{',  0,    '6',  0,	'F',  0,    '1',  0,
	'3',  0,    '7',  0,	'2',  0,    '5',  0,	'E',  0,    '-',  0,
	'E',  0,    'F',  0,	'0',  0,    'E',  0,	'-',  0,    '4',  0,
	'F',  0,    'D',  0,	'3',  0,    '-',  0,	'A',  0,    'E',  0,
	'5',  0,    'F',  0,	'-',  0,    'B',  0,	'2',  0,    'D',  0,
	'E',  0,    '9',  0,	'8',  0,    '9',  0,	'E',  0,    'C',  0,
	'8',  0,    '2',  0,	'5',  0,    '}',  0,	0,    0,
};

static inline uint16_t ns2UsbPid(bool gc)
{
	return gc ? 0x2073u : 0x2069u;
}
// the Pro Controller 2 serves its headset audio interfaces (cfg J2_PRO2_AUDIO)
static inline bool ns2UsbAudio(bool gc, bool audioOn)
{
	return !gc && audioOn;
}
static inline uint16_t ns2UsbBcdDevice(bool gc, bool audioOn)
{
	return ns2UsbAudio(gc, audioOn) ? NS2_USB_BCD_DEVICE_AUDIO :
					  NS2_USB_BCD_DEVICE;
}
static inline uint16_t ns2UsbCfgLen(bool gc, bool audioOn)
{
	return ns2UsbAudio(gc, audioOn) ? NS2_USB_CFG_LEN_AUDIO :
					  NS2_USB_CFG_LEN;
}
static inline uint8_t ns2UsbNumItf(bool gc, bool audioOn)
{
	return ns2UsbAudio(gc, audioOn) ? NS2_USB_NUM_ITF_AUDIO :
					  NS2_USB_NUM_ITF;
}
// What modes 18 / 26 must present (usbDescGuardBeforeAttach, tests/ns2_usb):
// the genuine device descriptor fields and configuration, byte for byte past
// the 9-byte header, for the pad and the audio setting. 0 = it matches.
static inline int ns2UsbCheckLayout(const uint8_t *dev, const uint8_t *cfg,
				    bool gc, bool audioOn)
{
	const bool audio = ns2UsbAudio(gc, audioOn);
	const uint16_t total = (uint16_t)(cfg[2] | cfg[3] << 8);
	if (dev[0] != 18 || dev[1] != 1 ||
	    (dev[2] | dev[3] << 8) != NS2_USB_BCD_USB ||
	    dev[4] != NS2_USB_DEV_CLASS || dev[5] != NS2_USB_DEV_SUBCLASS ||
	    dev[6] != NS2_USB_DEV_PROTOCOL || dev[7] != 64 ||
	    (dev[8] | dev[9] << 8) != NS2_VID ||
	    (dev[10] | dev[11] << 8) != ns2UsbPid(gc) ||
	    (dev[12] | dev[13] << 8) != ns2UsbBcdDevice(gc, audioOn) ||
	    dev[14] != 1 || dev[15] != 2 || dev[16] != 3 || dev[17] != 1)
		return 1;
	if (cfg[0] != 9 || cfg[1] != 2 || total != ns2UsbCfgLen(gc, audioOn) ||
	    cfg[4] != ns2UsbNumItf(gc, audioOn) || cfg[5] != 1 ||
	    cfg[6] != NS2_USB_STR_CONFIG || cfg[7] != NS2_USB_CFG_ATTR ||
	    cfg[8] != NS2_USB_MAX_POWER_MA / 2)
		return 2;
	if (memcmp(cfg + 9, NS2_USB_FUNC_DESC, NS2_USB_FUNC_DESC_LEN) != 0)
		return 3;
	if (audio && memcmp(cfg + 9 + NS2_USB_FUNC_DESC_LEN,
			    NS2_USB_AUDIO_DESC, NS2_USB_AUDIO_DESC_LEN) != 0)
		return 4;
	return 0;
}

static inline const uint8_t *ns2UsbReportDesc(bool gc)
{
	return gc ? NS2_REPORT_DESC_GC : NS2_REPORT_DESC_PRO2;
}
