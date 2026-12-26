// sc2_input.h -- what the puck does with a decoded controller report, on every radio path.
//
// rf_link.cpp and jc2_esb_coex.cpp (Bluetooth modes 14 / 17 / 27) both feed g_in through here, so binds, the
// trigger range, the power-off chord, the mode shortcuts, the profile gesture and the touchpad toggle are the same
// in every mode. Loop context only.
#pragma once
#include <stdint.h>
#include "triton.h"

// Is this report new, or the same one answered again by a repeated poll? Remembers it either way.
bool sc2ReportFresh(uint8_t slot, const uint8_t *rep);

// One SC2_REC_INPUT record (sc2_frame.h) into g_in[slot]: binds, Steam + Y power-off, trigger range, sticks, pads,
// motion. Safe inside the coex radio gap: nothing here waits or writes flash.
void sc2InputReport(uint8_t slot, const uint8_t *rep, uint8_t len);

// One SC2_REC_STATUS record: battery and PCM stream events.
void sc2StatusReport(uint8_t slot, const uint8_t *rep, uint8_t len);

// Once per F1 reply, after its reports: Quick Access + Select pulse, touchpad toggle, mode shortcuts, profile
// gesture. A profile change rebuilds the live settings, so the coex path calls this after it gave the radio back.
void sc2InputActions(uint8_t slot);

// The buttons ask for Steam mode: the shortcut modifier + A, or in the Bluetooth modes all four back buttons + A
// whatever the shortcut settings are.
bool sc2SteamChord(uint32_t buttons);

// The slot's link dropped: neutral input, and the next report counts as new.
void sc2InputDrop(uint8_t slot);
