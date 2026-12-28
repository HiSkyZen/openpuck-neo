// ns2_wake.h -- wake a sleeping Switch 2 from the controller: the four back buttons + QAM held half a second.
//
// A sleeping Switch 2 answers only a Bluetooth controller it has paired with, advertising the wake byte and the
// console's address. In the Bluetooth modes (14, 17, 27) the puck already advertises, so the shortcut arms the wake
// byte there. In the USB Switch modes (4, 18, 26) the puck lends the radio to Bluetooth for a few seconds: it
// advertises as the controller of a saved pairing, lets the console connect, presses HOME and then B to leave the
// lock screen, and hangs up; the Steam Controller keeps its link through it (jc2_esb_coex.h).
//
// The sequence follows upstream OpenPuck's console wake (MIT), whose evidence is a Joy-Con 2 pairing. That a Pro
// Controller 2 or GameCube pairing wakes the console the same way is not proven on hardware.
#pragma once
#include <stdint.h>
#include "triton.h"

#define NS2_WAKE_CHORD (CHORD_BACK4 | (uint32_t)TB_QAM)
#define NS2_WAKE_HOLD_MS 500u
// no answer from the console by then: it is off or out of range
#define NS2_WAKE_GIVEUP_MS 15000u

enum Ns2WakeState : uint8_t {
	NS2_WAKE_IDLE = 0,
	NS2_WAKE_CALLING, // the wake byte is on the air
	NS2_WAKE_UNLOCKING, // USB modes: connected, HOME and B
	NS2_WAKE_LEAVING, // USB modes: hanging up
};

// The setting (cfg.bin, field 236): on by default.
extern uint8_t g_ns2Wake;

// The running mode can wake the console now: enabled, a pairing saved, no console connected over Bluetooth.
bool ns2WakeAvailable();
Ns2WakeState ns2WakeState();
// Ask for a wake (the shortcut, the panel). False = not available.
bool ns2WakeRequest();

// Every controller report, after the binds. True on the report that starts a wake. While the shortcut is held and
// a wake is available its five buttons are parked (g_paddlePark): the host does not see them until let go.
bool ns2WakeInput(uint8_t slot, uint32_t buttons, uint32_t now);
// The shortcut is held and is the wake's: no other gesture reads these buttons.
bool ns2WakeHolds(uint8_t slot);

// loop(), Bluetooth modes: takes the wake byte off again.
void ns2WakeBleTask(uint32_t now);
// loop(), USB Switch modes' pollRadioCoex(): true while Bluetooth has the radio.
bool ns2WakeUsbTask(uint32_t now);

// The buttons pressed t ms after the console started reading input.
uint32_t ns2WakeUnlockButtons(uint32_t t);
#define NS2_WAKE_UNLOCK_MS 4560u
