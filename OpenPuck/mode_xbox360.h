// mode_xbox360.h -- Xbox 360 CONSOLE mode (MODE_XBOX360 15): static wired 360 pad personality (VID/PID 045E:028E,
// FF/FF/FF device class, 4 vendor interfaces incl. the XSM3 security interface) with retail console authentication
// in software (libxsm3). One selected RF bond supplies input. Distinct from mode 1 (mode_xinput.h), the PC XInput
// pad + right-pad mouse.
#pragma once
#include "controllers.h"
#include <stdint.h>

class Xbox360Controller : public IController {
    public:
	void begin() override;
	void onReport45(int slot, const uint8_t *rep, bool fresh,
			uint8_t bodyTlen) override;
	void task() override;
	bool dynamicMount() const override
	{
		return false;
	}
	void usbIdentity() override;
};
extern Xbox360Controller g_xbox360Ctl;
