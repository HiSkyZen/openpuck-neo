// OpenPuck.ino -- Steam Controller 2 ("Triton") puck reimplementation for an nRF52840.
//
// This firmware impersonates the Valve puck over USB, maintains puck-style bond slots, speaks the
// reverse-engineered RF protocol to the controller, and re-enumerates into Steam, Xbox, Switch, PS5, or DS4
// personalities. Build with `make build` (bakes in the required CFG_TUD_HID=4 + CFG_TUD_TASK_QUEUE_SZ=64).
//
// This file is just the entry point: setup() builds the USB presentation for the persisted mode and arms the
// hardware watchdog; loop() pumps each subsystem. Everything substantive lives in the modules below -- see
// ARCHITECTURE.md for the full map. The short version:
//   config / identity / bonds  -- persisted settings, device serial, the four controller bond slots
//   radio / rf_link / rf_diag   -- bare-metal nRF52 RADIO, the operational puck protocol, and RE tooling
//   triton / gamepad_util       -- the decoded controller input (g_in) + shared host-report build helpers
//   controllers + mode_*        -- one IController per USB personality (puck/lizard, xbox, switch, ps5, ds4)
//   haptics / webusb_config / serial_console -- haptic relay, the browser config channel, the CDC debug CLI
//
// Protocol reference: docs/PROTOCOL.md.  Bond record = [8 uuid][16 serial].
#include <Adafruit_TinyUSB.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
using namespace Adafruit_LittleFS_Namespace;

#include "config.h"
#include "storage.h"
#include "settings_journal.h"
#include "board_config.h"

// OPK_GIT_HASH: tags the one-time factory-reset build
#include "build_info.h"
#include "identity.h"
#include "bonds.h"
#include "radio.h"
#include "controllers.h"
#include "haptics.h"
#include "rf_link.h"
#include "puck_hid.h" // puckCmdLogDrain()
#include "rf_diag.h"
#include "webusb_config.h"
#include "lizard_map.h"
#include "btnmap.h"
#include "paddle_learn.h"
#include "binds_fw.h"
#include "profset_fw.h"
#include "kbm_fw.h"
#include "mode_wake.h" // wakeAutoRearmTask(), wakeHandoffActive()
#include "serial_console.h"
#include "wake_hid.h"
#include "status_led.h"
#include "pwr_switch.h"
#include "usb_mount.h"
#include "identity.h"
#include "fault_diag.h"
#include "fw_update.h"
#include "usb_tx.h"
#include "usb_safety.h"
#include "mode_ns2_usb.h" // nintendoUsbConfigAttributes
#include <stdio.h>

#if CFG_TUD_HID < 4
#error "CFG_TUD_HID must be >= 4 (up to 4 HID interfaces per mode). Build with `make build` (bakes it in), or pass -DCFG_TUD_HID=4 in build.extra_flags."
#endif

// The TinyUSB device-stack event queue (_usbd_q) defaults to 16 entries. tud_task() runs in the dedicated
// high-priority "usbd" FreeRTOS task, but this firmware emits HID reports from the LOW-priority loop() task
// (every mode: 0x45 forwards, per-slot 0x79/0x7B/0x43 status, streamed gamepad reports). A cross-task
// sendReport whose EasyDMA is momentarily busy takes TinyUSB's usbd_defer_func() path, which does a BLOCKING
// osal_queue_send (xQueueSendToBack WAIT_FOREVER) onto _usbd_q. Under a comms burst (haptics/trackpad floods,
// the connect-time re-init storm, 4 slots at once) the 16-deep queue saturates; the loop task then blocks
// posting to it and stops feeding the ~8 s watchdog -> the MCU resets and the controller "disconnects". A
// deeper queue absorbs realistic bursts so the loop never blocks. Must be set on the build command (it is a
// TinyUSB-internal #ifndef default, so a sketch header cannot reach usbd.c) -- enforce it here so a build that
// omits the flag fails loudly instead of shipping the deadlock.
#if !defined(CFG_TUD_TASK_QUEUE_SZ) || CFG_TUD_TASK_QUEUE_SZ < 32
#error "CFG_TUD_TASK_QUEUE_SZ must be >= 32: the default 16-deep usbd event queue deadlocks the loop task under comms load -> watchdog reset. Build with `make build` (bakes in 64), or pass -DCFG_TUD_TASK_QUEUE_SZ=64 in build.extra_flags."
#endif

// puck composite (4 HID + WebUSB) exceeds the default 256 B config buffer
static uint8_t g_usbCfgDesc[512];

// Per-mode USB serial suffix (modes 1..MODE_MAX). 17..19 are the Pro Controller 2 (BLE, USB) and the GC
// adapter, 20..25 the Xbox Series X / Elite 2 / DualSense Edge variants, 26 / 27 the NSO GameCube controller.
// 'C' is reserved for the CDC mode, see puck_hid.cpp.
static const char MODE_SUFFIX[] = { 'X', 'N', 'L', 'P', 'S', 'G', 'Q', 'D', '3',
				    'O', 'J', 'I', 'A', '2', '6', 'W', 'U', 'Y',
				    'Z', 'V', 'E', 'F', 'H', 'K', 'M', 'T', 'B' };
static_assert(sizeof(MODE_SUFFIX) == MODE_MAX,
	      "MODE_SUFFIX must cover modes 1..MODE_MAX");
// Fixed-interface flags captured at boot so usbReenumerate (dynamic mount, no reboot) replays them.
static bool s_dynWantWebusb = false, s_dynWantWakeMouse = false;

// Dynamic re-enumeration (NO MCU reboot): tear down + rebuild the config descriptor presenting `k` connected-
// controller slots, replaying the fixed interfaces in locked HID-instance order (wake mouse = instance 0,
// before the slot pool; WebUSB is vendor-class so order-free), then re-attach. RF/firmware state survives.
// g_usbToBond must already be built for k connected controllers. Called at boot and by usb_mount's watcher.
void usbReenumerate(uint8_t k)
{
	uartPrintf("[UART] usbReenumerate(k=%u, mode=%u)\r\n", k, g_usbMode);
	USBDevice.detach();
	delay(100);
	USBDevice.clearConfiguration();
	USBDevice.setConfigurationBuffer(g_usbCfgDesc, sizeof g_usbCfgDesc);
	g_active->usbIdentity(); // clearConfiguration reset VID/PID/strings -- restore them
	// kbm_fw: the keyboard interface follows the detected host; begin gives the pool objects their pad role
	// back, end adds the keyboard right after the k mounted pads. The serial carries that ('k') too, so the
	// host invalidates its cached config descriptor on the change.
	const bool kbd = kbmFwEnumBegin(k);
	snprintf(g_usbSerial, sizeof g_usbSerial, "%s%c%u%s", g_unit,
		 MODE_SUFFIX[(g_usbMode >= 1 && g_usbMode <= MODE_MAX) ?
				     g_usbMode - 1 :
				     0],
		 (unsigned)k, kbd ? "k" : "");
	USBDevice.setSerialDescriptor(g_usbSerial);
	if (s_dynWantWakeMouse)
		wakeHidAddInterface(); // HID instance 0
	g_active->mountSlots(
		k); // mode's fixed HIDs (if any) + k slot interfaces
	kbmFwEnumEnd(k);
	if (s_dynWantWebusb)
		USBDevice.addInterface(usb_web);
#ifdef OPK_PS5_CDC
	// Debug builds only: the CDC console after the pad's own interfaces, for the `# stat` line in PS modes.
	if (modeIsPS(g_usbMode))
		USBDevice.addInterface(Serial);
#endif
	// Config descriptor: clean-PS modes report what a genuine pad reports -- self-powered (it has a
	// battery), 500 mA, and NO remote-wakeup (they have no wake mouse to wake a host with anyway). Values
	// from a real DS4 / ViGEmBus's emulated one: bmAttributes 0xC0, bMaxPower 0xFA. Everything else keeps
	// required(0x80) | remote_wakeup(0x20) and the core's default power, because the wake mouse needs it.
	if (modeIsCleanPS(g_usbMode)) {
		USBDevice.setConfigurationAttribute(0xC0);
		USBDevice.setConfigurationMaxPower(500);
	} else {
		USBDevice.setConfigurationAttribute(0x80 | 0x20);
	}
	usbDescGuardBeforeAttach();
	USBDevice.attach();
}

// Persist a new USB personality and reboot into it. The clean DETACH before the reset is the point: a bare
// NVIC_SystemReset drops the D+ pullup only for the ~ms the reset takes -- too briefly for some hosts to
// register a real unplug -- so when switching between DIFFERENT personalities (e.g. Steam <-> Xbox, which are
// distinct VID/PID + class drivers), the OUTGOING device can linger as a ghost until a physical replug, and
// any input held at the instant of the switch stays stuck on it. Detaching first makes the reboot behave like
// that replug: the host tears the old device down (releasing all its input) before the new one enumerates.
// Used by every user-facing mode change (back-4 chord, WebUSB panel, CDC console).
void modeSwitchReboot(uint8_t mode)
{
	uartPrintf("[UART] modeSwitchReboot to mode %u\r\n", mode);
	// switchable, not just valid: an allocated-but-unported mode would refuse the switch
	// and keep the current mode (audit #2, finding 5); every allocated mode is ported now
	if (modeSwitchable(mode))
		saveMode(
			mode); // 0xFF / invalid => keep the current mode (bond-import reboot)
	// a profile switch waits a few seconds before it is written, and a setting changed while DualSense audio
	// streams waits for the stream to stop; the reboot must not drop either
	btnmapFlush();
	cfgSaveFlush();
	if (USBDevice.mounted())
		USBDevice.detach();

	// USB hub disconnect debounce is 100ms. Waiting 120ms ensures the host
	// xHCI controller tears down the previous device before the new one attaches.
	delay(120);
	faultDiagArmIntentionalReset();
	NVIC_SystemReset();
}

void setup()
{
	// full-board wipe (debug-only "erase everything"): if the panel armed one, this never returns -- it erases
	// the app + config/bond + bootloader-settings flash from RAM and resets into the app-less UF2 bootloader.
	// Checked before the staged-update apply (both use the meta page; only one can be armed at a time).
	// Both are Adafruit-bootloader-specific (UF2 recovery drive + Adafruit-format settings page), so on
	// boards without one they're compiled out -- the panel ops that arm them are rejected there too.
#if OPK_HAS_ADAFRUIT_DFU
	fwupWipeIfArmed();
	// staged firmware update (WebUSB "flash on reboot"): if the panel committed one, this never returns --
	// it copies staged->app from RAM and resets into the new firmware. MUST run before anything else touches
	// hardware; the board looks dead for the ~5 s the copy takes.
	fwupApplyIfArmed();
#endif
	genSerial();
	ledInit();
	uartDebugInit();
	// Drop the USB D+ line immediately on boot so the host doesn't attempt to
	// enumerate the Adafruit core's default USB descriptor while we load flash config.
	USBDevice.detach();
#if OPK_PWR_SWITCH
	pwrSwitchInit();
#endif

	// seed defaults so unbonded slots don't share the discovery address
	for (int s = 0; s < NSLOT; s++)
		rfGenSessionAddr(s);
	storageBegin();
	sjBegin(); // settings journal: replayed before loadCfg / profsetInit read cfg.bin / profset.bin
#if OPK_FACTORY_RESET
	// Recovery build (-DOPK_FACTORY_RESET=1): wipe ALL persistent storage ONCE on the first boot after flashing,
	// then persist normally (tracked by a git-hash tag so it does NOT wipe every boot). See config.h / config.cpp.
	// The learned RF channel journal is not in the filesystem, so the wipe above leaves it. A recovery image
	// clears it too; the erase runs from the RF task once no controller is live.
	if (factoryResetOnce(OPK_GIT_HASH))
		(void)rfRecoveryRequestJournalClear();
#endif
	loadCfg();
	// may move this boot to MODE_STEAM (usb_safety.h); before every mode-dependent init below
	bootGuardBegin();
	// /binds.bin (or all-passthrough defaults) + /host.bin; both need cfg.bin loaded first
	bindsFwInit();
	// per-profile settings (built from the settings above on the first boot with them), then the live ones
	profsetInit();
	applyActiveType();
	kbmFwInit();
	rfApplyStartupLastGoodChannel();
	loadBonds();
	// Lizard (desktop) keyboard/mouse binding table. Custom remapping applies ONLY in pure
	// MODE_LIZARD: there we install the user's saved/editable map. In every other mode the
	// seamless lizard (Steam mode with Steam closed) uses the built-in DEFAULT map, so edits
	// made for pure lizard never change Steam-mode desktop behavior. (Without either call
	// g_lizardMap.count stays 0 and lizard produces no keyboard/mouse output at all.)
	// Lizard profiles 2 and 3 start as copies of profile 1; g_lizardMap is only scratch until the line below.
	seedLizardProfiles(g_lizardMap);
	if (g_usbMode == MODE_LIZARD)
		loadLizardProfile(g_lizardActive, g_lizardMap);
	else
		defaultLizardMap();
	// regenerate per-slot session addresses from each bond UUID (deterministic, stable across reboots)
	for (int s = 0; s < NSLOT; s++)
		if (g_slot[s].used)
			rfGenSessionAddr(s);

	bootGuardCommit();

	// decide USB presentation BEFORE registering interfaces
	g_xbox = !modeIsPuck(g_usbMode);
	g_active = controllerFor(g_usbMode);

	// ---- USB descriptor rebuild ----
	// Puck mode drops the CDC serial console (clearConfiguration) to free a USB endpoint for the wake-mouse
	// interface that wakes a sleeping Windows host. The one-shot debug arm (g_debugCdcThisBoot, set via WebUSB
	// panel / CDC 'D', auto-reverting after one boot) instead KEEPS the boot CDC composite and skips the wake
	// mouse (no endpoint room for both). Clean modes always rebuild bare.
	const bool puckMode = g_active->isPuck();
	// Mode 14 exposes no USB gamepad HID interfaces, so keeping the boot CDC
	// composite fits alongside WebUSB without stealing endpoints (upstream #343).
	// The other Switch 2 BLE modes (Pro Controller 2, NSO GameCube) are the same shape.
	const bool keepCdc = (puckMode && g_debugCdcThisBoot) ||
			     modeIsNs2Ble(g_usbMode);
	// The "game" PlayStation modes enumerate as a CLEAN single HID gamepad so games that classify off the raw HID
	// device (Fortnite/UE GameInput, Windows.Gaming.Input) recognise them as PlayStation. A real Sony pad is just
	// the gamepad HID (+ a USB-audio interface); our extra wake-mouse HID and WebUSB vendor interface make those
	// classifiers refuse the PS glyph path even with the correct VID/PID (SDL/Steam tolerate the extras). So
	// clean-PS modes skip BOTH the wake mouse and WebUSB -- no config panel / host-wake; chord back to Steam
	// (back-paddle 4 + A) to reach the panel. Normal MODE_PS5 / MODE_HIDGYRO keep wake + panel.
	const bool psClean = modeIsCleanPS(g_usbMode);
	// Xbox 360 console mode presents a genuine pad to the console: no wake mouse, no WebUSB panel (same gating
	// as the clean-PS modes -- the console would reject the extra interfaces).
	const bool xboxClean = g_usbMode == MODE_XBOX360;
	// Xbox GIP modes are the genuine pad's descriptors and nothing else
	// (gip_usb_desc.h): no wake mouse, no WebUSB. dc1-controller binds the
	// whole FF/47/D0 device, so no other driver would load for an extra
	// interface anyway.
	const bool gip = modeIsXboxGip(g_usbMode);
	// MODE_WAKE: one boot-protocol keyboard and nothing else (the S5 embedded controller watching the port runs a
	// minimal USB stack written against real keyboards). Keeps remote wakeup in bmAttributes like a real keyboard.
	const bool wakeKbd = modeIsWake(g_usbMode);
	// The Nintendo USB console modes (Pro Controller 2, NSO GameCube, GC adapter) are the genuine device's
	// interfaces and nothing else: no wake mouse, no WebUSB (config.h modeHasWebUsb).
	const bool nintendoClean =
		modeIsNs2Usb(g_usbMode) || g_usbMode == MODE_GC_ADAPTER;
	const bool dynamic = g_active->dynamicMount();

	if (dynamic) {
		// Dynamic mount: present only ACTIVELY-CONNECTED controllers; usbReenumerate re-attaches (no reboot)
		// as the set changes. Emulated modes are never puck; clean-PS drops WebUSB; all PS modes drop the wake mouse.
		s_dynWantWakeMouse = !psClean && !modeIsPS(g_usbMode);
		s_dynWantWebusb = modeHasWebUsb(
			g_usbMode); // == !psClean for every dynamic mode
		USBDevice.detach();
		delay(30);
		USBDevice.clearConfiguration();
		USBDevice.setConfigurationBuffer(g_usbCfgDesc,
						 sizeof g_usbCfgDesc);
		// Lock TinyUSB HID instance indices ONCE, canonical order: wake mouse (HID 0) then the mode's pool.
		if (s_dynWantWakeMouse)
			wakeHidBegin();
		g_active->beginPool();
		if (s_dynWantWebusb)
			usb_web.begin();
		if (psClean) {
			usbMountEnable(false, 1);
			g_usbMountCount = 1;
			g_usbToBond[0] = 0;
			g_bondToUsb[0] = 0;
			usbReenumerate(1);
		} else {
			// If controllers are already bonded, poll RF briefly before attaching USB so an
			// active controller mounts on the very first USB attachment (avoiding a 0->1 double mount).
			if (bondedSlotCount() > 0) {
				unsigned long settleStart = millis();
				while ((uint32_t)(millis() - settleStart) <
				       300u) {
					rfLinkTask();
					if (anySlotLinkUp())
						break;
					delay(2);
				}
			}
			usbMountEnable(true, g_active->maxSlots());
			usbMountRebuildMap();
			usbReenumerate(g_usbMountCount);
		}
	} else {
		USBDevice.detach();
		delay(100);
		if (keepCdc) {
			USBDevice.setConfigurationBuffer(g_usbCfgDesc,
							 sizeof g_usbCfgDesc);
		} else {
			USBDevice.clearConfiguration();

			// headroom over the default 256 B cap
			USBDevice.setConfigurationBuffer(g_usbCfgDesc,
							 sizeof g_usbCfgDesc);
		}

		// Distinct USB serial PER MODE (must be set AFTER clearConfiguration, which nulls it). Hosts cache USB
		// identity by VID:PID:serial; reusing one serial under a changing VID:PID can make a host refuse the new
		// identity. Steam keeps the exact unit serial (its pairing identity); the others get a 1-char suffix.
		if (puckMode) {
			USBDevice.setSerialDescriptor(g_unit);
		} else {
			// Bond count in serial so Windows invalidates its cached config descriptor if the count changes.
			snprintf(g_usbSerial, sizeof g_usbSerial, "%s%c%d",
				 g_unit, MODE_SUFFIX[g_usbMode - 1],
				 bondedSlotCount() > 0 ? bondedSlotCount() : 1);
			USBDevice.setSerialDescriptor(g_usbSerial);
		}

		// SDL3's Proteus/Triton HIDAPI driver only binds slot HIDs on USB interfaces 2..5. Register WebUSB (IF 0)
		// and the wake mouse (IF 1) before the four puck slots so hid[0..3] land on IF 2..5 like the real puck.
		if (puckMode)
			usb_web.begin();
		if (puckMode && !keepCdc)
			wakeHidBegin();

		g_active->begin();

		// Boot-mouse wake interface for clean (non-puck) modes, and for puck on the one-shot debug boot (CDC on,
		// no endpoint room for wake mouse on a normal puck boot -- wake is registered above instead). Skipped for PS
		// modes so the device stays a genuine PlayStation controller without an unexpected mouse interface.
		if (!puckMode && !keepCdc && !psClean && !modeIsPS(g_usbMode) &&
		    !xboxClean && !gip && !wakeKbd && !nintendoClean)
			wakeHidBegin();

		// WebUSB config panel -- every mode modeHasWebUsb() names (config.h, the list the lockout guard and the panel
		// share). Puck: registered above (IF 0) before wake + slots; other modes after the controller.
		if (!puckMode && modeHasWebUsb(g_usbMode))
			usb_web.begin();
		// bmAttributes: required(0x80) | remote_wakeup(0x20). Remote Wakeup lets us signal wake-from-sleep.
		// The PS3/Sixaxis (the only clean-PS mode on this static path) advertises 0x80 only -- match it so a
		// strict console doesn't see a capability the genuine pad never claims.
		USBDevice.setConfigurationAttribute(psClean ? 0x80 :
							      (0x80 | 0x20));
		// the genuine Nintendo devices' own bmAttributes / bMaxPower (ns2_usb.h, gc_adapter_proto.h)
		if (nintendoClean)
			nintendoUsbConfigAttributes(g_usbMode);

		// re-attach with the final descriptor (host re-reads it fresh -> deterministic enumeration)
		usbDescGuardBeforeAttach();
		USBDevice.attach();
	}
	Serial.begin(115200);
	// Post-wake-fire boot: the machine is in POST and will not mount us for seconds; waiting here only extends
	// the RF outage for the controller that triggered the wake (it gives up and powers off). Open the connect
	// cooldown so the first beacons go out on the first loop() pass. Auto-rearm boots take the same path: the
	// host is proven down, and a rearm-on-connect boot has a controller mid-search (mode_wake.h).
	if (wakeHandoffActive() || g_wakeRearmBoot)
		rfConnectOpenNow();
	else
		for (int i = 0; i < 300 && !USBDevice.mounted(); i++)
			delay(10); // wait up to 3s for USB mount, but NEVER hang
	if (USBDevice.suspended()) {
		USBDevice.remoteWakeup();
		// wake mode keeps the LED for hotkey presses (its diagnostic)
		if (!modeIsWake(g_usbMode))
			ledWakePulse();
	} // wake host if bus was sleeping when we (re-)attached
	// Route all device->host HID sends through the usbd task (SOF drain) so loop() never calls tud_* directly
	// -> the cross-task blocking-defer that deadlocked the loop under comms load can no longer happen.
	usbTxBegin();
	webusbInit(); // also drain the WebUSB status blob from the usbd task (its flush() can block loop() too)
	hapticInit();
	static const char *MODE_NAME[] = { "STEAM(puck)",
					   "XBOX(xinput+mouse)",
					   "SWITCH(horipad)",
					   "LIZARD(puck kb/mouse)",
					   "SWITCH(pro+gyro)",
					   "PS5(dualsense)",
					   "HIDGYRO(ds4+motion)",
					   "PS5(dualsense,game/clean)",
					   "DS4(ds4,game/clean)",
					   "PS3(dualshock3/sixaxis)",
					   "XBOX-OG(controller s)",
					   "DINPUT(joystick+motion)",
					   "SINPUT(sdl-native)",
					   "PS5(auth)",
					   "SWITCH2(joycon2+mouse)",
					   "XBOX360(console)",
					   "WAKE(kbd)",
					   "SWITCH2(pro2,ble)",
					   "SWITCH2(pro2,usb)",
					   "GC-ADAPTER(wup-028)",
					   "XBOX-SX(gip)",
					   "XBOX-ELITE2(gip)",
					   "PS5-EDGE(dualsense-edge)",
					   "PS5-EDGE(clean)",
					   "XBOX-SX(gip,clean)",
					   "XBOX-ELITE2(gip,clean)",
					   "SWITCH2(nso-gc,usb)",
					   "SWITCH2(nso-gc,ble)" };
	static_assert(sizeof(MODE_NAME) / sizeof(MODE_NAME[0]) == MODE_MAX + 1,
		      "MODE_NAME must cover modes 0..MODE_MAX");
	Serial.printf("# copycat up: unit=%s board=%s, mode=%s\n", g_unit,
		      g_board,
		      MODE_NAME[g_usbMode <= MODE_MAX ? g_usbMode : 0]);
	uartPrintf(
		"[UART] OpenPuck startup: unit=%s board=%s mode=%s (g_usbMode=%u)\r\n",
		g_unit, g_board,
		MODE_NAME[g_usbMode <= MODE_MAX ? g_usbMode : 0], g_usbMode);
	// Classify why we (re)booted: distinguishes a watchdog hang from a HardFault from an intentional reboot
	// (issue #72 -- those are conflated in the field). Surfaced on the WebUSB panel too.
	faultDiagBoot();
	// Clock fingerprint: which crystals/oscillators this (possibly clone) board actually came up on. Surfaced
	// on the panel so flaky clones can be told apart from the known-good board.
	clockDiagBoot();
	if (puckMode)
		Serial.printf(
			"# puck USB: %s\n",
			keepCdc ?
				"DEBUG boot (CDC console on, wake mouse off; reverts next boot)" :
				"normal (CDC off, wake mouse on)");
	Serial.printf(
		"# session ch%u (discovery on ibex/ch2); per-slot session addrs:\n",
		g_sessCh);
	for (int s = 0; s < NSLOT; s++) {
		if (g_slot[s].used) {
			Serial.printf(
				"#   slot %d: %02X%02X%02X%02X/%02X (uuid %02X%02X%02X%02X %02X%02X%02X%02X)\n",
				s, g_sessBase[s][0], g_sessBase[s][1],
				g_sessBase[s][2], g_sessBase[s][3],
				g_sessPrefix[s], g_slot[s].rec[0],
				g_slot[s].rec[1], g_slot[s].rec[2],
				g_slot[s].rec[3], g_slot[s].rec[4],
				g_slot[s].rec[5], g_slot[s].rec[6],
				g_slot[s].rec[7]);
		}
	}
	// Hardware watchdog: if loop() ever stops feeding it (wedged radio busy-wait, HardFault spin, blocked CDC
	// write) the WDT resets the nRF52 after ~8s, re-enumerating USB + re-initialising RF, so a hang no longer
	// needs a physical replug. RUN keeps it counting in sleep; PAUSE freezes it under a debugger.
	NRF_WDT->CONFIG = (WDT_CONFIG_HALT_Pause << WDT_CONFIG_HALT_Pos) |
			  (WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos);
	NRF_WDT->CRV = 8UL * 32768UL - 1; // timeout in 32.768 kHz ticks (~8 s)
	NRF_WDT->RREN = WDT_RREN_RR0_Msk; // arm reload register 0
	NRF_WDT->TASKS_START = 1;
	// Capture the stuck PC on the WDT's pre-reset interrupt (software stand-in for SWD on the clone hangs).
	faultDiagArmHangCapture();
	// Flash black box: at ~6s of loop stall (2s before the WDT reset) dump both tasks' stacked PCs + vitals
	// to a reserved flash page -- the post-mortem channel that survives even the boards that wipe .noinit.
	faultDiagBlackBoxArm();
}

// loop-timing diagnostics: poll rate is capped by loop ITERATION time (pacing wants 4000us but the poll only
// fires as often as the loop comes around). Per-section us accumulates and each second the avg loop period +
// slowest section are published for the WebUSB panel.

// avg loop iteration time last second (1e6/iterations)
uint16_t g_loopPeriodUs = 0;

// index of the slowest section: 0=webusb 1=ctrl.task 2=serial 3=rfdiag 4=rflink 5=haptic 6=led
uint8_t g_loopWorst = 0;
uint16_t g_loopWorstUs = 0; // that section's avg us per iteration
void loop()
{
	// feed the watchdog; if we ever stop, the ~8s WDT auto-resets us
	NRF_WDT->RR[0] = WDT_RR_RR_Reload;
	faultDiagBeat(); // loop heartbeat -- the SOF blob reports ms-since-beat so a wedge is visible live
	faultDiagStackTick(); // per-task stack headroom (self-gated ~1Hz) -- usbd-overflow hypothesis check
	faultDiagFlightTick(); // flight recorder: refresh vitals + heartbeat crumb + live CDC vitals line
	hapticStabTask(); // stability-test keepalive buzz (no-op unless armed via WebUSB)
	// cross-check HFCLK(micros) vs LFCLK(millis) once a second -- cheap, both builds (clone clock diagnostic)
	clockDiagTick();
	// opt-in auto re-arm of the smart-power-on wake mode (no-op unless built with WAKE_AUTO_REARM)
	wakeAutoRearmTask();
	// GIP modes: clears the boot guard once the host's GIP driver runs, falls back to Steam if it never does
	bootGuardTask();
	if (g_dirty) {
		g_dirty = false;
		// A bond flash write erases+programs a page with interrupts effectively stalled for ms -- a known
		// watchdog-hang class on slow-flash clones, so leave a crumb bracketing it in the recorder.
		faultDiagTrace(FR_SAVE, 0);
		faultDiagSetStage(9);
		saveBonds();
	}
#if OPK_DIAG_LOOP_TIMING
	// Diagnostic build: time each loop section so the panel can show the slowest one + the loop period.
	static uint32_t acc[7] = { 0 };
	static uint32_t loops = 0;
	static unsigned long secMs = 0;
	uint32_t t;
	t = micros();
	faultDiagSetStage(0);
	webusbPoll();
	acc[0] += (uint32_t)(micros() - t);
	t = micros();
	faultDiagSetStage(1);
	if (g_active)
		g_active->task();
	acc[1] += (uint32_t)(micros() - t);
	t = micros();
	faultDiagSetStage(2);
	serialConsolePoll();
	acc[2] += (uint32_t)(micros() - t);
	t = micros();
	if (g_active && g_active->pollRadioCoex()) {
		// coex step ran inside the gate; keep the rflink bucket honest
		acc[4] += (uint32_t)(micros() - t);
		rfFlashKeepaliveArm(
			false); // the mode owns the radio: no ESB poll during saves
	} else {
		rfFlashKeepaliveArm(true);
		faultDiagSetStage(3);
		rfDiagTask();
		acc[3] += (uint32_t)(micros() - t);
		t = micros();
		faultDiagSetStage(4);
		rfLinkTask();
		acc[4] += (uint32_t)(micros() - t);
	}
	t = micros();
	faultDiagSetStage(5);
	hapticTask();
	shortcutModeTask();
	acc[5] += (uint32_t)(micros() - t);
	t = micros();
	faultDiagSetStage(6);
	ledTask();
	acc[6] += (uint32_t)(micros() - t);
#if OPK_PWR_SWITCH
	pwrSwitchTask();
#endif
	faultDiagSetStage(7);
	usbMountTask(); // dynamic mount/unmount of connected controllers (no-op unless enabled)
	// flash writers from here on (btnmap, host.bin, cfg / binds / profset): their time shows as "save"
	faultDiagSetStage(9);
	btnmapTask(
		millis()); // button profile edits made on the RF path or over USB are written here
	paddleLearnTask(
		millis()); // the on-controller paddle-assign mode's timeout
	// keyboard interface follows the detected host; KEY / MOUSE binds are reported here
	kbmFwTask();
	// deferred settings save (saveCfgSoon): without this call no panel setting ever reaches flash
	cfgSaveTask();
	// settings journal: saves journal only while a controller is linked; spare-page erase / idle write-back
	sjTask(millis(), anySlotLinkUp());
	faultDiagSetStage(8);
	usbTxPump(); // drain queued device->host reports HERE, in loop -- never off-loop (jitters the RF poll)
	puckCmdLogDrain(); // print captured USB feature commands (OPK_DIAG_FC builds)
	loops++;
	if (millis() - secMs >= 1000) {
		g_loopPeriodUs = loops ? (uint16_t)(1000000UL / loops) : 0;
		uint8_t wi = 0;
		uint32_t wv = 0;
		for (int i = 0; i < 7; i++) {
			if (acc[i] > wv) {
				wv = acc[i];
				wi = i;
			}
			acc[i] = 0;
		}
		g_loopWorst = wi;
		g_loopWorstUs = loops ? (uint16_t)(wv / loops) : 0;
		loops = 0;
		secMs = millis();
	}
#else
	// faultDiagSetStage breadcrumb (GPREGRET2) before each stage: if loop() wedges, the watchdog reset's next
	// boot reports which stage was stuck. Cheap (one register write each).
	faultDiagSetStage(0);
	webusbPoll();
	faultDiagSetStage(1);
	if (g_active)
		g_active->task();
	faultDiagSetStage(2);
	serialConsolePoll();
	// A mode that owns NRF_RADIO itself (mode 14's BLE) steps its coexistence
	// scheduler in the gate; the shared ESB tasks must stand down meanwhile.
	const bool esbOwnsRadio = !(g_active && g_active->pollRadioCoex());
	// a save in this iteration may poll the controller between its flash page writes (flash_yield.cpp) only
	// when the shared ESB link owns the radio
	rfFlashKeepaliveArm(esbOwnsRadio);
	if (esbOwnsRadio) {
		faultDiagSetStage(3);
		rfDiagTask();
		faultDiagSetStage(4);
		rfLinkTask();
	}
	faultDiagSetStage(5);
	hapticTask();
	shortcutModeTask();
	faultDiagSetStage(6);
	ledTask();
#if OPK_PWR_SWITCH
	pwrSwitchTask();
#endif
	faultDiagSetStage(7);
	usbMountTask(); // dynamic mount/unmount of connected controllers (no-op unless enabled)
	// flash writers from here on (btnmap, host.bin, cfg / binds / profset): their time shows as "save"
	faultDiagSetStage(9);
	btnmapTask(
		millis()); // button profile edits made on the RF path or over USB are written here
	paddleLearnTask(
		millis()); // the on-controller paddle-assign mode's timeout
	// keyboard interface follows the detected host; KEY / MOUSE binds are reported here
	kbmFwTask();
	// deferred settings save (saveCfgSoon): without this call no panel setting ever reaches flash
	cfgSaveTask();
	// settings journal: saves journal only while a controller is linked; spare-page erase / idle write-back
	sjTask(millis(), anySlotLinkUp());
	faultDiagSetStage(8);
	usbTxPump(); // drain queued device->host reports HERE, in loop -- never off-loop (jitters the RF poll)
	puckCmdLogDrain(); // print captured USB feature commands (OPK_DIAG_FC builds)
#endif
}
