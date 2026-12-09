// usb_app_drivers.h -- internal registry for custom TinyUSB class drivers.
#pragma once

extern "C" {
#include "device/usbd_pvt.h"
}

const usbd_class_driver_t *xinputClassDriver(void);
const usbd_class_driver_t *xbox360ClassDriver(void);
const usbd_class_driver_t *xboxGipClassDriver(void);
const usbd_class_driver_t *xboxOgClassDriver(void);
const usbd_class_driver_t *gcAdapterClassDriver(void);
const usbd_class_driver_t *ns2UsbClassDriver(void);
const usbd_class_driver_t *uac1_get_driver(void);
