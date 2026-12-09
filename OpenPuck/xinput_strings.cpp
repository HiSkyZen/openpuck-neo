#include "config.h"
#include <Adafruit_TinyUSB.h>

extern "C" const uint16_t *__real_tud_descriptor_string_cb(uint8_t index,
							   uint16_t langid);

extern "C" const uint16_t *__wrap_tud_descriptor_string_cb(uint8_t index,
							   uint16_t langid)
{
	// MS OS 1.0 string descriptor at index 0xEE ("MSFT100" + vendor code
	// 0x90, MS-GIPUSB 2.2.3) for every Xbox GIP mode: all of them are
	// USB 2.00 FF/47/D0 devices (gip_usb_desc.h)
	if (modeIsXboxGip(g_usbMode) && index == 0xEE) {
		static const uint16_t msos10[9] = {
			(uint16_t)((TUSB_DESC_STRING << 8) | 18u),
			'M',
			'S',
			'F',
			'T',
			'1',
			'0',
			'0',
			0x0090
		};
		return msos10;
	}
	// Switch 2 USB modes 18 / 26: MS OS 1.0 with vendor code 0x01
	// (ns2_usb_desc.h), as a genuine pad gives Windows
	if (modeIsNs2Usb(g_usbMode) && index == 0xEE) {
		static const uint16_t msos10ns2[9] = {
			(uint16_t)((TUSB_DESC_STRING << 8) | 18u),
			'M',
			'S',
			'F',
			'T',
			'1',
			'0',
			'0',
			0x0001
		};
		return msos10ns2;
	}
	// Adafruit truncates interface strings at 32 characters. The XSM3
	// descriptor is 88 UTF-16 code units and must survive a multi-packet GET.
	static const char security[] =
		"Xbox Security Method 3, Version 1.00, \xa9 2005 Microsoft "
		"Corporation. All rights reserved.";
	static uint16_t descriptor[sizeof security / sizeof security[0]];
	if (g_usbMode != MODE_XBOX360 || index != 4)
		return __real_tud_descriptor_string_cb(index, langid);
	constexpr size_t count = sizeof security / sizeof security[0] - 1;
	descriptor[0] = (TUSB_DESC_STRING << 8) | sizeof descriptor;
	for (size_t i = 0; i < count; i++)
		descriptor[i + 1] = (uint8_t)security[i];
	return descriptor;
}