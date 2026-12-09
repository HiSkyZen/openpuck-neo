#include "usb_app_drivers.h"

extern "C" const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *count)
{
	static const usbd_class_driver_t drivers[] = {
		// Console-mode vendor driver first: mode 1's XInput driver claims any FF/5D/01 interface, so the
		// Xbox 360 console driver (which mode-guards on MODE_XBOX360) must get the first refusal.
		*xbox360ClassDriver(),
		*xinputClassDriver(),
		*xboxGipClassDriver(),
		*xboxOgClassDriver(),
		// Nintendo modes 18 / 19 / 26 (mode-guarded in open)
		*gcAdapterClassDriver(),
		*ns2UsbClassDriver(),
		*uac1_get_driver(),
	};

	*count = sizeof(drivers) / sizeof(drivers[0]);
	return drivers;
}
