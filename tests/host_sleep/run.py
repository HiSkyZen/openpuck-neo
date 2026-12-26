"""What a suspended or dead USB bus does to the controllers, per mode.

On a USB host it means the host went to sleep: the controllers are powered off after SUSPEND_OFF_MS and the puck plays
nothing. In the Bluetooth modes (14, 17, 27) the host is the console, so neither may happen. The power-off block, the
trackpad tone and the shortcut pulse are the shipped code, sliced out of haptics.cpp.

  python3 tests/host_sleep/run.py
"""
import re
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
fw = R / "OpenPuck"
s = (fw / "haptics.cpp").read_text(encoding="utf-8")
cut = lambda a, b: s[s.index(a):s.index(b, s.index(a))]
power = cut("\tstatic bool wasSusp = true;", "\t// Per-slot stuck-rumble watchdog")
tone = cut("bool hapticLowPriTone(", "// Integer square root")
pulse = cut("struct ShortcutFeedback {", "static void hapticShortcutFeedbackTask()")
helper = fw / "host_sleep.h"

src = r'''
#include <cassert>
#include <cstdio>
#include "config.h"
#include "haptics.h"
#include "triton.h"
#include <Adafruit_TinyUSB.h>
''' + ('#include "host_sleep.h"\n' if helper.exists() else "") + r'''
FakeUsb USBDevice;
struct { uint32_t USBREGSTATUS; } power_, *NRF_POWER = &power_;
#define POWER_USBREGSTATUS_VBUSDETECT_Msk 1u
static uint32_t now = 1000;
uint32_t millis() { return now; }
#ifndef WAKE_AUTO_REARM
#define WAKE_AUTO_REARM 0
#endif
enum { FR_SUSP, FR_RESUME };
#ifndef RELAY_QLEN
#define RELAY_QLEN 32
#endif
#ifndef HAPTIC_LOWPRI_MAX_QUEUED
#define HAPTIC_LOWPRI_MAX_QUEUED 2
#endif
void faultDiagTrace(uint8_t, uint8_t) {}
static bool handoffBoot, handoffExpired;
#define g_wakeHandoffBoot handoffBoot
bool wakeFireInFlight() { return false; }
bool wakeHandoffActive() { return false; }
bool wakeRearmWaitActive() { return false; }
bool wakeHandoffExpired() { return handoffExpired; }

uint8_t g_usbMode, g_suspendOff = 1, g_shortcutFlags = SHORTCUT_ENABLED | SHORTCUT_FEEDBACK;
bool g_hapticRelay = true;
Slot g_slot[NSLOT];
unsigned long g_connReplyMs[NSLOT];
static uint8_t g_rqHead[NSLOT], g_rqTail[NSLOT];
bool haptic82Blocked(int) { return false; }
bool hapticLinkUp(int) { return true; }
static int offs, tones;
void hapticSendShutdown(uint8_t slot)
{
	assert(slot == 0xFF);
	offs++;
}
bool relayEnqueue(uint8_t, const uint8_t *, uint8_t, bool, uint8_t, bool)
{
	tones++;
	return true;
}
void hapticCancelPendingOn(int) {}
static void hdPadOff(uint8_t, uint8_t) {}
static struct {
	struct {
		bool on;
	} tone[4];
} g_hdRumble[NSLOT];
''' + tone + pulse + r'''
// the block keeps its edge state in function statics, so every case below runs in a process of its own
static void task()
{
''' + power + r'''
}
static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 5, now += 5) {
		g_connReplyMs[0] = now;
		task();
	}
}

int main(int argc, char **argv)
{
	assert(argc == 3);
	g_usbMode = (uint8_t)atoi(argv[1]);
	const int path = atoi(argv[2]);
	const bool ble = g_usbMode == 14 || g_usbMode == 17 || g_usbMode == 27;
	power_.USBREGSTATUS = 1;
	g_slot[0].used = true;
	USBDevice.up = path != 2;
	run(100);
	assert(offs == 0);
	if (path == 0) { // the PC goes to sleep, twice
		USBDevice.sleep = true;
		run(SUSPEND_OFF_MS - 50);
		assert(offs == 0);
		run(60000);
		assert(offs == (ble ? 0 : 1));
		assert(hapticLowPriTone(0, HSIDE_LPAD, 0, 160, 10) == ble && tones == (ble ? 1 : 0));
		hapticShortcutFeedback(0, 1, false);
		assert(hapticShortcutFeedbackActive(0) == ble);
		USBDevice.sleep = false;
		run(100);
		assert(hapticLowPriTone(0, HSIDE_LPAD, 0, 160, 10));
		USBDevice.sleep = true;
		run(60000);
		assert(offs == (ble ? 0 : 2));
		// the setting still turns it off on a USB host
		USBDevice.sleep = false;
		run(100);
		g_suspendOff = 0;
		USBDevice.sleep = true;
		run(60000);
		assert(offs == (ble ? 0 : 2));
	} else if (path == 1) { // after a wake: the bus was up and died
		handoffBoot = true;
		USBDevice.up = false;
		run(SUSPEND_OFF_LOST_MS - 50);
		assert(offs == 0);
		run(60000);
		assert(offs == (ble ? 0 : 1));
	} else { // after a wake: the PC never enumerated the puck
		handoffExpired = true;
		run(60000);
		assert(offs == (ble ? 0 : 1));
	}
}
'''
with tempfile.TemporaryDirectory() as td:
    t = Path(td)
    (t / "Arduino.h").write_text("#pragma once\n#include <stdint.h>\n#include <stdlib.h>\n"
                                 "#include <string.h>\nuint32_t millis();\n")
    (t / "Adafruit_TinyUSB.h").write_text(
        "#pragma once\n#include <Arduino.h>\n"
        "struct FakeUsb { bool sleep = false, up = true; bool suspended() { return sleep; }\n"
        " bool mounted() { return up; } };\nextern FakeUsb USBDevice;\nclass Adafruit_USBD_HID;\n")
    (t / "t.cpp").write_text(src)
    subprocess.run(["g++", "-std=c++14", "-Wall", "-Wextra", "-Werror", "-Wno-unused",
                    "-Wno-unknown-pragmas", "-O1", "-g", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", f"-I{t}", f"-I{fw}", str(t / "t.cpp"),
                    "-o", str(t / "t")], check=True)
    for path in range(3):
        for mode in range(28):
            subprocess.run([str(t / "t"), str(mode), str(path)], check=True)

# Every power-off of the haptic task goes through the one decision above.
task = re.sub(r"//[^\n]*", "", s[s.index("void hapticTask()"):])
assert task.count("hapticSendShutdown(") == 3 and task.count("if (powerOff)") == 3
print("host_sleep: OK")
