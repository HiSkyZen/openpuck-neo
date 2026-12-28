// mode_ns2_usb.h -- the Switch 2 USB console modes: 18 Pro Controller 2
// (057E:2069) and 26 NSO GameCube controller (057E:2073). One controller
// (the first slot linked). Clean: the genuine two interfaces alone, no wake
// mouse, no WebUSB; back4 + A back to Steam.
#pragma once

#include "controllers.h"

#ifndef OPK_HOST_TEST
#include <Adafruit_TinyUSB.h>
#endif

class Ns2UsbController : public IController {
    public:
	void begin() override;
	void task() override;
	bool pollRadioCoex() override; // the console wake
	void usbIdentity() override;
};

extern Ns2UsbController g_ns2UsbCtl;

// bmAttributes / bMaxPower of the genuine Nintendo USB devices (modes 18,
// 19, 26), applied by setup() after its generic default
void nintendoUsbConfigAttributes(uint8_t mode);

#ifndef OPK_HOST_TEST
// The vendor requests a Switch 2 / Windows make on EP0 in modes 18 / 26
// (identity reads, MS OS 1.0); false = not ours (webusb_config.cpp's router)
bool ns2UsbVendorControlXfer(uint8_t rhport, uint8_t stage,
			     const tusb_control_request_t *request);
#endif
