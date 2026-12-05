// mode_xbox_gip.h -- Xbox Series X (045E:0B12) and Elite Series 2 (045E:0B00)
// MS-GIPUSB personality (composite + clean single-interface variants).
#pragma once
#include "controllers.h"
#include <Adafruit_TinyUSB.h>

class XboxGipController : public IController {
    public:
	void begin() override;
	void usbIdentity() override;
	void onReport45(int slot, const uint8_t *rep, bool fresh,
			uint8_t bodyTlen) override;
	void task() override;
	uint8_t maxSlots() const override
	{
		return 1;
	}
};

extern XboxGipController g_xboxGipCtl;

bool xboxGipVendorControlXfer(uint8_t rhport, uint8_t stage,
			      const tusb_control_request_t *request);
// The MS OS 1.0 Extended Compat ID descriptor every GIP mode serves
const uint8_t *xboxGipMsos1Compat(uint16_t *len);
// The host's GIP driver sent Set Device State Start: it bound and runs
bool xboxGipHostStarted(void);
