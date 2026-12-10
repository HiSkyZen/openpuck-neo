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

// EP0 at 8 bytes (ep0_pack.h): usbd_control_xfer_cb's wrap (xinput_usb.cpp)
// asks this first. true = an inner packet's completion, kept from TinyUSB;
// otherwise *length is the piece's whole length.
bool gcAdapterEp0Done(uint8_t rhport, uint8_t ep, uint32_t *length);
