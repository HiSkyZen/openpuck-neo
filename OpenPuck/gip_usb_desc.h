#pragma once
// gip_usb_desc.h -- USB descriptor pieces of the Xbox GIP modes (20/21/24/25),
// shared by mode_xbox_gip.cpp and tests/usb_desc so the host test validates
// the bytes the firmware serves.
//
// Every GIP mode enumerates as what MS-GIPUSB 2.2.1 describes: bcdUSB 2.00,
// device class FF/47/D0, IF0 the GIP data interface. dc1-controller then
// binds the whole device on usbhub3's PDO, the same stack a genuine
// controller gets. The composite modes add the WebUSB vendor interface after
// IF0; Windows gives it no driver (one device, one function driver), other
// hosts (Android / Linux / macOS Chrome) can open it.
//
// Never a 00/00/00 composite with XGIP10 on a function: usbccgp would split
// IF0 off and dc1-controller would start on its child PDO, which bugchecks
// Windows (usb_desc_check.h, UDC_XGIP_COMPOSITE).
#include <stdint.h>

#define GIP_USB_BCD 0x0200u
#define GIP_DEV_CLASS 0xFFu
#define GIP_DEV_SUBCLASS 0x47u
#define GIP_DEV_PROTOCOL 0xD0u
#define GIP_EP_SIZE 64u
#define GIP_EP_INTERVAL 4u
#define GIP_ITF_DESC_LEN 23u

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

// GIP data interface (MS-GIPUSB 2.2.2): FF/47/D0, interrupt IN then OUT,
// 64 B, 4 ms.
static inline void gipBuildInterfaceDesc(uint8_t out[GIP_ITF_DESC_LEN],
					 uint8_t itfnum, uint8_t epIn,
					 uint8_t epOut)
{
	// clang-format off
	static const uint8_t tmpl[GIP_ITF_DESC_LEN] = {
		9, 4, 0, 0, 2, 0xFF, 0x47, 0xD0, 0, // interface
		7, 5, 0, 3, GIP_EP_SIZE, 0, GIP_EP_INTERVAL, // interrupt IN
		7, 5, 0, 3, GIP_EP_SIZE, 0, GIP_EP_INTERVAL // interrupt OUT
	};
	// clang-format on
	for (unsigned i = 0; i < GIP_ITF_DESC_LEN; i++)
		out[i] = tmpl[i];
	out[2] = itfnum;
	out[11] = epIn;
	out[18] = epOut;
}

// USB IDs the GIP modes enumerate with. Composite and clean share the
// Microsoft IDs: dc1-controller matches them at device level, which keeps
// usbccgp out. The per-mode serial suffix keeps the two apart in Windows.
static inline uint16_t gipUsbPid(bool elite2)
{
	return elite2 ? 0x0B00u : 0x0B12u;
}

static inline uint16_t gipUsbBcdDevice(bool elite2)
{
	return elite2 ? 0x0511u : 0x0509u;
}
