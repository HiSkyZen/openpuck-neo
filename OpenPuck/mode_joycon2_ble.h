// mode_joycon2_ble.h -- Nintendo Switch 2 Joy-Con 2 BLE + Optical Mouse mode.
#pragma once

#include "controllers.h"
#include "jc2_pad_mouse.h"
#include "src/libjoycon2/joycon2.h"

class JoyCon2BleController : public IController {
    public:
	void begin() override;
	void task() override;
	bool pollRadioCoex() override;
};

extern JoyCon2BleController g_joycon2Ble;

// Map OpenPuck's decoded g_in[slot] and active ET_SWITCH config into a
// controller-agnostic libjoycon2 input struct.
jc2_input_t jc2InputFromSlot(uint8_t slot);
// the same with the TB_* bits in strip taken out before the map
jc2_input_t jc2InputFromSlotEx(uint8_t slot, uint32_t strip);

// The buttons a Switch 2 / GameCube report may show: the mode shortcuts, the
// profile gesture and parked sources (triton.h) taken out.
uint32_t ns2HostButtons(uint8_t slot, uint32_t raw);

// Force a fresh Dual Joy-Con 2 (L + R) BLE pairing session or pulse L+R for
// Switch 2 "Change Grip/Order" registration.
void jc2TriggerPairing(bool clear_bonds);
void jc2PulseGripLR(uint32_t duration_ms);
// Save a pairing made in the last moments, before a reset.
void jc2SaveNow();

// Handle Joy-Con 2 serial console commands (JC2_STATUS, JC2_PAIR).
bool jc2HandleConsoleCmd(const char *line);

// ---- WebUSB v31 interface contract ----
// webusb_config.cpp/.h are owned by the v31 agent; these are the device-side
// entry points it calls for mode 14 (v31 op 0x40/0x41 + blob p[256] mirror).
void jc2UsbPairingTrigger(uint8_t action); // 1 = start pairing, 2 = grip pulse
uint8_t
jc2UsbStatusNibble(void); // bit0 connL, bit1 connR, bit2 pairing, bit3 secured
bool jc2UsbStatusFrame(
	uint8_t out[9]); // [ver][connL][connR][secL][secR][ltkL][ltkR][ciL][ciR]
