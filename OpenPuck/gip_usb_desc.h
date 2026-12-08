#pragma once
// gip_usb_desc.h -- USB descriptors of the Xbox GIP modes (20/21/24/25),
// shared by mode_xbox_gip.cpp and tests/usb_desc so the host test validates
// the bytes the firmware serves.
//
// Every GIP mode enumerates as the genuine wired controller does (USBView /
// hub-IOCTL dump of a Series X|S Model 1914, 045E:0B12 bcdDevice 0x0509, which
// matches the public 0x0503 dump byte for byte): bcdUSB 2.00, device class
// FF/47/D0, three FF/47/D0 interfaces with two alternate settings each,
//   IF0 GIP data:  interrupt OUT 0x02 + IN 0x82, 64 B (alt 1: IN bInterval 2)
//   IF1 audio:     alt 1 isochronous OUT 228 B + IN 64 B (headset jack audio,
//                  GIP 0x08 / 0x60 framing, selected only while a headset
//                  client is announced)
//   IF2:           alt 1 bulk OUT 0x04 + IN 0x84, 64 B
// MS OS 1.0 string 0xEE "MSFT100" vendor 0x90, no BOS. dc1-controller binds the
// whole device on usbhub3's PDO, the stack a genuine controller gets.
//
// The one difference: the nRF52840 has isochronous only on EP8, so IF1 uses
// 0x08 / 0x88 where the genuine pad uses 0x03 / 0x83. Hosts take endpoint
// addresses from the descriptors (xone: usb_endpoint_is_isoc_in/out).
//
// Never a 00/00/00 composite with XGIP10 on a function: usbccgp would split
// IF0 off and dc1-controller would start on its child PDO, which bugchecks
// Windows (usb_desc_check.h, UDC_XGIP_COMPOSITE).
#include <stdint.h>

#define GIP_USB_BCD 0x0200u
#define GIP_DEV_CLASS 0xFFu
#define GIP_DEV_SUBCLASS 0x47u
#define GIP_DEV_PROTOCOL 0xD0u
#define GIP_NUM_ITF 3u

#define GIP_EP_DATA_OUT 0x02u
#define GIP_EP_DATA_IN 0x82u
#define GIP_EP_AUDIO_OUT 0x08u
#define GIP_EP_AUDIO_IN 0x88u
#define GIP_EP_BULK_OUT 0x04u
#define GIP_EP_BULK_IN 0x84u
#define GIP_AUDIO_OUT_SIZE 228u
#define GIP_AUDIO_IN_SIZE 64u

// MS OS 1.0 string 0xEE vendor code (MS-GIPUSB 2.2.3)
#define GIP_MSOS1_VENDOR 0x90u

// MS OS 1.0 Extended Compatible ID descriptor (40 B): XGIP10 on IF0.
static const uint8_t GIP_MS_OS_10_COMPAT[40] = {
	0x28, 0x00, 0x00, 0x00, // dwLength = 40
	0x00, 0x01, // bcdVersion = 1.00
	0x04, 0x00, // wIndex = Extended Compat ID
	0x01, // bCount = 1 function
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // reserved
	0x00, // bFirstInterfaceNumber = 0
	0x01, // reserved
	'X',  'G',  'I',  'P',	'1',  '0',  0x00, 0x00, // compatibleID
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // subCompatibleID
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00 // reserved
};

// Everything after the 9-byte configuration header (wTotalLength 119).
#define GIP_FUNC_DESC_LEN 110u

// clang-format off
static const uint8_t GIP_FUNC_DESC[GIP_FUNC_DESC_LEN] = {
	9, 4, 0, 0, 2, 0xFF, 0x47, 0xD0, 0,
	7, 5, GIP_EP_DATA_OUT, 3, 64, 0, 4,
	7, 5, GIP_EP_DATA_IN, 3, 64, 0, 4,
	9, 4, 0, 1, 2, 0xFF, 0x47, 0xD0, 0,
	7, 5, GIP_EP_DATA_OUT, 3, 64, 0, 4,
	7, 5, GIP_EP_DATA_IN, 3, 64, 0, 2,
	9, 4, 1, 0, 0, 0xFF, 0x47, 0xD0, 0,
	9, 4, 1, 1, 2, 0xFF, 0x47, 0xD0, 0,
	7, 5, GIP_EP_AUDIO_OUT, 1, GIP_AUDIO_OUT_SIZE, 0, 1,
	7, 5, GIP_EP_AUDIO_IN, 1, GIP_AUDIO_IN_SIZE, 0, 1,
	9, 4, 2, 0, 0, 0xFF, 0x47, 0xD0, 0,
	9, 4, 2, 1, 2, 0xFF, 0x47, 0xD0, 0,
	7, 5, GIP_EP_BULK_OUT, 2, 64, 0, 0,
	7, 5, GIP_EP_BULK_IN, 2, 64, 0, 0,
};
// clang-format on

// Modes 24 / 25 serve IF0 alone (both alternates, the first 46 bytes of
// GIP_FUNC_DESC): one interface, no audio or bulk endpoints, for hosts that
// take a multi-interface device for a composite one. Still FF/47/D0 on the
// device, so usbccgp never loads either way.
#define GIP_SINGLE_FUNC_DESC_LEN 46u
static_assert(GIP_SINGLE_FUNC_DESC_LEN == 2u * (9u + 7u + 7u),
	      "IF0 alt 0 + alt 1");

static inline uint8_t gipNumItf(bool single)
{
	return single ? 1u : GIP_NUM_ITF;
}

static inline uint16_t gipFuncDescLen(bool single)
{
	return single ? GIP_SINGLE_FUNC_DESC_LEN : GIP_FUNC_DESC_LEN;
}

// USB IDs and version of the genuine pads. bcdDevice is major << 8 | minor
// of the firmware: 0x0509 on the 5.9 Series X|S the reference dump came
// from (SDL: 0x0505 on 5.5). The Elite 2 advertises 5.23 (0x0517), its
// latest public firmware (5.23.6.0, 2025); its BCD reading (0x0523) is
// not ruled out by any dump.
static inline uint16_t gipUsbPid(bool elite2)
{
	return elite2 ? 0x0B00u : 0x0B12u;
}

static inline uint16_t gipUsbBcdDevice(bool elite2)
{
	return elite2 ? 0x0517u : 0x0509u;
}

// Genuine iSerialNumber: 14 decimal digits written as their ASCII hex, 28
// characters ("09700246142302" -> "3039373030323436313432333032"). Ours: 13
// digits from the unit name, then the mode-specific last digit (hosts cache
// identity by VID:PID:serial, so each mode keeps its own).
static inline void gipSerialDigits(char dig[14], const char *unit, uint8_t mode)
{
	uint64_t h = 0xCBF29CE484222325ull;
	for (const char *p = unit; p && *p; p++)
		h = (h ^ (uint8_t)*p) * 0x100000001B3ull;
	uint64_t v = h % 10000000000000ull;
	for (int i = 12; i >= 0; i--) {
		dig[i] = (char)('0' + v % 10u);
		v /= 10u;
	}
	dig[13] = (char)('0' + mode % 10u);
}

static inline void gipBuildSerial(char out[29], const char *unit, uint8_t mode)
{
	char dig[14];
	gipSerialDigits(dig, unit, mode);
	static const char hx[] = "0123456789ABCDEF";
	for (int i = 0; i < 14; i++) {
		out[2 * i] = hx[(uint8_t)dig[i] >> 4];
		out[2 * i + 1] = hx[(uint8_t)dig[i] & 0x0Fu];
	}
	out[28] = 0;
}
