"""Gyro gate + dampening (gyro_gate.cpp, silevence port): the rates a mode should report are zeroed
while the grip condition is not met, scaled down while selected button groups are held and for a hold
after release, and the shared g_in is never modified. Compiles the real gyro_gate.cpp with a stand-in
clock against the real config.h / triton.h."""
from pathlib import Path
import subprocess, tempfile

r = Path(__file__).resolve().parents[2]
gate = (r / 'OpenPuck/gyro_gate.cpp').read_text()

# just enough of Arduino.h for gyro_gate.cpp: the clock the hold-after-release reads
arduino = r'''#pragma once
#include <stdint.h>
extern uint32_t s_now;
static unsigned long millis() { return s_now; }
'''

test = r'''
#include <cassert>
#include <stdint.h>
#include "config.h"
#include "triton.h"
#include "gyro_gate.h"

uint32_t s_now = 0;
PuckInput g_in[NSLOT];
uint8_t g_etype = ET_NONE;
uint8_t g_usbMode = MODE_DINPUT;
uint8_t g_gyroGateCfg[ET_COUNT] = {};
uint8_t g_gyroGate = GYRO_ALWAYS;
uint8_t g_gyroDampBtns = 0;
uint8_t g_gyroDampPct = GYRO_DAMP_PCT_DEFAULT;
uint8_t g_gyroDampHold = GYRO_DAMP_HOLD_DEFAULT;

// Fresh gyro rates for slot 0 under whatever buttons / triggers the caller left in g_in.
static GyroRates spin()
{
	g_in[0].gx = 5000;
	g_in[0].gy = -7000;
	g_in[0].gz = 9000;
	return gyroSlotRates(0);
}
static GyroRates spin(uint32_t buttons)
{
	g_in[0].lt = g_in[0].rt = 0;
	g_in[0].buttons = buttons;
	return spin();
}

int main()
{
	// emulated type: the default gate is always open, dampening off -> raw rates
	g_etype = ET_DS5;
	GyroRates gr = spin(0);
	assert(gr.gx == 5000 && gr.gy == -7000 && gr.gz == 9000);

	// grip gate: each condition against the grip-touch bits, and no leaks once the grip is off
	g_gyroGate = GYRO_GRIP_BOTH;
	gr = spin(0);
	assert(gr.gx == 0 && gr.gy == 0 && gr.gz == 0);
	gr = spin(TB_LGRIP);
	assert(gr.gx == 0 && gr.gy == 0 && gr.gz == 0);
	gr = spin(TB_RGRIP);
	assert(gr.gx == 0 && gr.gy == 0 && gr.gz == 0);
	gr = spin(TB_LGRIP | TB_RGRIP);
	assert(gr.gx == 5000 && gr.gz == 9000);
	g_gyroGate = GYRO_GRIP_EITHER;
	gr = spin(TB_LGRIP);
	assert(gr.gx == 5000);
	g_gyroGate = GYRO_GRIP_LEFT;
	gr = spin(TB_RGRIP);
	assert(gr.gz == 0);
	gr = spin(TB_LGRIP);
	assert(gr.gz == 9000);
	g_gyroGate = GYRO_GRIP_RIGHT;
	gr = spin(TB_LGRIP);
	assert(gr.gz == 0);
	gr = spin(TB_RGRIP);
	assert(gr.gz == 9000);
	// the physical word is never masked: the gate only shapes the reported rates
	assert(g_in[0].buttons == TB_RGRIP);

	// ET_NONE (Steam / Lizard / SInput / DInput): no grip gate, the raw gyro passes
	g_gyroGate = GYRO_GRIP_BOTH;
	g_etype = ET_NONE;
	gr = spin(0);
	assert(gr.gx == 5000 && gr.gy == -7000 && gr.gz == 9000);
	g_etype = ET_DS5;

	// dampening: each button group selected alone is enough, and an unselected one stays inert.
	// hold 0 while detecting groups so a previous group's release-hold can't bleed into the next one.
	g_gyroGate = GYRO_ALWAYS;
	g_gyroDampHold = 0;
	g_gyroDampBtns = GYRO_DAMP_BUMPERS;
	gr = spin(TB_LB);
	assert(gr.gx == 1250 && gr.gy == -1750 && gr.gz == 2250); // 25% default
	gr = spin(TB_RB);
	assert(gr.gx == 1250);
	gr = spin(TB_A); // face is not selected
	assert(gr.gx == 5000);
	g_gyroDampBtns = GYRO_DAMP_FACE;
	gr = spin(TB_A | TB_B | TB_X | TB_Y);
	assert(gr.gx == 1250);
	g_gyroDampBtns = GYRO_DAMP_BACK;
	gr = spin(TB_L4 | TB_L5 | TB_R4 | TB_R5);
	assert(gr.gx == 1250);
	g_gyroDampBtns = GYRO_DAMP_STICKS;
	gr = spin(TB_L3 | TB_R3);
	assert(gr.gx == 1250);
	g_gyroDampBtns = GYRO_DAMP_DPAD;
	gr = spin(TB_DUP | TB_DDN | TB_DLF | TB_DRT);
	assert(gr.gx == 1250);
	g_gyroDampBtns = GYRO_DAMP_PADS;
	gr = spin(TB_LPADC | TB_RPADC);
	assert(gr.gx == 1250);

	// triggers: an analog pull past the threshold counts, a small one doesn't; so does a full click
	g_gyroDampBtns = GYRO_DAMP_TRIGGERS;
	g_in[0].buttons = 0;
	g_in[0].lt = GYRO_DAMP_TRIG_MIN;
	gr = spin();
	assert(gr.gx == 5000); // exactly at the threshold is not past it
	g_in[0].lt = GYRO_DAMP_TRIG_MIN + 1;
	gr = spin();
	assert(gr.gx == 1250);
	g_in[0].lt = 0;
	g_in[0].rt = 255;
	gr = spin();
	assert(gr.gx == 1250);
	gr = spin(TB_L2 | TB_R2);
	assert(gr.gx == 1250);

	// strength 0 freezes the gyro entirely; 100% is no dampening at all
	g_gyroDampBtns = GYRO_DAMP_FACE;
	g_gyroDampPct = 0;
	gr = spin(TB_A);
	assert(gr.gx == 0 && gr.gy == 0 && gr.gz == 0);
	g_gyroDampPct = 100;
	gr = spin(TB_A);
	assert(gr.gx == 5000);
	g_gyroDampPct = GYRO_DAMP_PCT_DEFAULT;

	// hold after release: while the button is down every read refreshes the window, then dampening
	// persists g_gyroDampHold x 10 ms past the last press, then ends
	g_gyroDampHold = GYRO_DAMP_HOLD_DEFAULT;
	s_now = 1000;
	gr = spin(TB_A); // presses at t=1000
	assert(gr.gx == 1250);
	s_now = 1005;
	gr = spin(TB_A); // still held: the window keeps refreshing, like the firmware's every-report read
	assert(gr.gx == 1250);
	gr = spin(0); // released at t=1005
	assert(gr.gx == 1250); // 5 ms into the hold window
	s_now = 1104;
	gr = spin(0);
	assert(gr.gx == 1250); // 99 ms in
	s_now = 1106;
	gr = spin(0);
	assert(gr.gx == 5000); // hold (100 ms) expired
	// hold 0 means no window at all: dampening ends the instant the button is up
	g_gyroDampHold = 0;
	s_now = 2000;
	gr = spin(TB_A);
	assert(gr.gx == 1250);
	s_now = 2001;
	gr = spin(0);
	assert(gr.gx == 5000);
	g_gyroDampHold = GYRO_DAMP_HOLD_DEFAULT;
	// a closed grip gate wins: no rates at all, even mid-damp
	g_gyroGate = GYRO_GRIP_BOTH;
	gr = spin(TB_A | TB_LGRIP); // both grips needed
	assert(gr.gx == 0);
	g_gyroGate = GYRO_ALWAYS;

	// purity: the transform never touches the decoded input
	g_gyroDampBtns = GYRO_DAMP_ALL;
	gr = spin(TB_A);
	for (int i = 0; i < 5; i++)
		(void)gyroSlotRates(0);
	assert(g_in[0].gx == 5000 && g_in[0].gy == -7000 && g_in[0].gz == 9000);
	assert(g_in[0].buttons == TB_A);

	// DirectInput / SInput (ET_NONE): the measured rates, never dampened, whatever the shared settings say
	g_gyroDampPct = GYRO_DAMP_PCT_DEFAULT;
	g_gyroDampHold = 0;
	g_etype = ET_NONE;
	g_usbMode = MODE_DINPUT;
	gr = spin(TB_A | TB_LB);
	assert(gr.gx == 5000 && gr.gy == -7000 && gr.gz == 9000);
	g_usbMode = MODE_SINPUT;
	gr = spin(TB_A | TB_LB);
	assert(gr.gx == 5000 && gr.gy == -7000 && gr.gz == 9000);
	// the Lizard gyro mouse keeps its dampening (and still has no grip gate)
	g_usbMode = MODE_LIZARD;
	gr = spin(TB_A);
	assert(gr.gx == 1250 && gr.gy == -1750 && gr.gz == 2250);
	g_etype = ET_DS5;
	g_usbMode = MODE_PS5;
	g_gyroDampBtns = 0;

	// a slot index out of range reads as zeros
	gr = gyroSlotRates(NSLOT);
	assert(gr.gx == 0 && gr.gy == 0 && gr.gz == 0);
	gr = gyroSlotRates(-1);
	assert(gr.gx == 0 && gr.gz == 0);
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    (Path(td) / 'Arduino.h').write_text(arduino)
    p = Path(td) / 'test.cpp'
    p.write_text('#include <stddef.h>\n' + gate + test)
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', '-Wno-unused',
                    '-fsanitize=address,undefined', '-I' + td,
                    '-I' + str(r / 'OpenPuck'), str(p), '-o', td + '/test'], check=True)
    subprocess.run([td + '/test'], check=True, env={'ASAN_OPTIONS': 'detect_leaks=0'})
print('Gyro gate: grip conditions gate the rates, dampening scales them with a hold after release, g_in untouched')
