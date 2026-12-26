// host_sleep.h -- is the machine being played on asleep?
#pragma once
#include <Adafruit_TinyUSB.h> // USBDevice.suspended()
#include "config.h"

// A suspended USB bus means a sleeping host, except in the Bluetooth modes: their host is the console, and the PC
// or charger on the USB side only powers the puck.
static inline bool hostAsleep()
{
	return USBDevice.suspended() && !modeIsNs2Ble(g_usbMode);
}
