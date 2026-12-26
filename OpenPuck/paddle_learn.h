// paddle_learn.h -- the on-controller paddle-assign mode (caden PR #333's unique remainder, ported
// onto the btnmap profiles): hold the shortcut modifier + the Start-side button to enter, then tap a
// back paddle and the button it should act as. The binding lands in the ACTIVE btnmap profile of the
// running map kind (btnmapRunningKind), so it persists in /btnmap.bin like any panel edit.
//
// While a controller is in assign mode nothing it presses reaches the host, except the shortcut to
// Steam mode, which closes assign mode and goes through. One controller learns at
// a time; the mode also closes by itself after PL_LEARN_TIMEOUT_MS without input.
#pragma once
#include <stdint.h>

// Once per decoded input report of a slot, after g_in[slot] is filled (rf_link: and the host-button
// mask is written into rep; the Bluetooth modes build nothing from the report and pass no rep): runs the assign-mode state machine on the raw buttons and, while this
// slot is learning, zeroes g_in[slot] and the report's button/trigger bytes so no press leaks out.
void paddleLearnOnInput(uint8_t slot, uint32_t raw, uint8_t *rep);
// loop context: the assign-mode timeout. Call next to btnmapTask().
void paddleLearnTask(uint32_t now);
