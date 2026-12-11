// mode_gc_adapter.h -- mode 19, Wii U / Switch GameCube Controller Adapter
// (WUP-028, 057E:0337). Slots 0..3 are ports 1..4. Clean: the genuine HID
// interface alone, no wake mouse, no WebUSB; back4 + A back to Steam.
#pragma once

#include "controllers.h"

class GcAdapterController : public IController {
    public:
	void begin() override;
	void task() override;
	void usbIdentity() override;
};

extern GcAdapterController g_gcAdapterCtl;

// mode 19's IF0 descriptor block as served (guard + host test)
const uint8_t *gcAdapterFuncDesc(uint16_t *len);
