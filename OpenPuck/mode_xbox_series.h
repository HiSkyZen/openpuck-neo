// mode_xbox_series.h -- wired Xbox Series X|S controller (045E:0B12) over GIP
// (MS-GIPUSB), for PCs. One selected RF bond supplies input. See
// docs/XBOX_SERIES.md.
#pragma once
#include "controllers.h"
#include <Adafruit_TinyUSB.h>

class XboxSeriesController : public IController {
    public:
	void begin() override;
	void usbIdentity() override;
	void onReport45(int slot, const uint8_t *rep, bool fresh,
			uint8_t bodyTlen) override;
	void task() override;
};

extern XboxSeriesController g_xboxSeriesCtl;

// MS OS 1.0 Extended Compat ID request (vendor code 0x90)
bool xboxSeriesVendorControlXfer(uint8_t rhport, uint8_t stage,
				 const tusb_control_request_t *request);

// Boot guard (gip_guard.h): call right after loadCfg(). May move this boot to
// MODE_STEAM.
void xboxSeriesBootGuard();

// Last check before USBDevice.attach(): any descriptor set but the genuine
// one is never shown to a host. Saves MODE_STEAM and reboots on a mismatch.
void xboxSeriesCheckBeforeAttach();
