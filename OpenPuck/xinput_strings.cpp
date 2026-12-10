#include "config.h"
#include "ns2_usb_desc.h"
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
	// ... and the genuine pads' other strings: three LANGIDs, 4
	// "Config_0", 5 "If_Hid", 6 the product name; past 6 they stall
	if (modeIsNs2Usb(g_usbMode) && index != 0xEE &&
	    (index == 0 || index >= NS2_USB_STR_CONFIG)) {
		static uint16_t s_ns2[1 + 32];
		const char *str = nullptr;
		if (index == 0) {
			s_ns2[0] = (uint16_t)((TUSB_DESC_STRING << 8) |
					      (2u + sizeof NS2_USB_LANGIDS));
			memcpy(s_ns2 + 1, NS2_USB_LANGIDS,
			       sizeof NS2_USB_LANGIDS);
			return s_ns2;
		}
		if (index == NS2_USB_STR_CONFIG)
			str = NS2_USB_CONFIG_NAME;
		else if (index == NS2_USB_STR_IF_HID)
			str = NS2_USB_IF_HID_NAME;
		else if (index == NS2_USB_STR_IF_VENDOR)
			str = g_usbMode == MODE_NSO_GC_USB ?
				      NS2_USB_PRODUCT_GC :
				      NS2_USB_PRODUCT_PRO2;
		if (!str)
			return nullptr;
		size_t n = strlen(str);
		for (size_t i = 0; i < n; i++)
			s_ns2[1 + i] = (uint8_t)str[i];
		s_ns2[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2u + 2u * n));
		return s_ns2;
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