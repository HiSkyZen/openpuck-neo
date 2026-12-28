// ns2_ble_dev.h -- libjoycon2 set up as one of the three Bluetooth controllers (ns2_bonds.h kinds): identity, saved
// pairing, and for the Pro Controller 2 / GameCube controller the ns2_ble glue. Used by the Bluetooth modes
// (mode_joycon2_ble.cpp) and by the console wake of the USB Switch modes (ns2_wake.cpp).
#pragma once
#include "ns2_ble.h"
#include "ns2_bonds.h"
#include "src/libjoycon2/joycon2.h"

// The user_ctx of the device's callbacks; must outlive it.
struct Ns2BleDev {
	uint8_t kind;
	Ns2BleState ns2;
};

// Fill cfg for kind, with d as its context. The caller may add its own callbacks before ns2BleDevInit.
void ns2BleDevConfig(Ns2BleDev *d, uint8_t kind, jc2_config_t *cfg);
// jc2_init plus the parts that need the address it derived.
void ns2BleDevInit(Ns2BleDev *d, const jc2_config_t *cfg, jc2_device_t *dev);
// jc2_start, with the interrupt priorities the link layer needs.
void ns2BleDevStart(jc2_device_t *dev, uint32_t now);
// The one device there is: a Bluetooth mode's, or a USB mode's console wake.
extern Ns2BleDev g_ns2Dev;
extern jc2_device_t g_ns2Jc2;
// A console is connected over Bluetooth.
bool ns2BleLinkUp();
