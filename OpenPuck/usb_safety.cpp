#include "usb_safety.h"
#include "usb_desc_check.h"
#include "config.h"
#include "fault_diag.h"
#include "gip_usb_desc.h"
#include "mode_xbox_gip.h"
#include "gc_adapter_proto.h"
#include "ns2_usb_desc.h"
#include "usb_mount.h"
#include "webusb_config.h"
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <string.h>

// The core's WebUSB MS OS 2.0 set (Adafruit_USBD_WebUSB.cpp, external linkage)
extern uint8_t desc_ms_os_20[];

// GPREGRET2 marker fault_diag.cpp stamps from the HardFault handler
#define BG_G2_FAULT 0xFAu

static bool s_tripped;
static bool s_commitPending;
static bool s_healthy;
static bool s_wasMounted;
static uint8_t s_mounts;
static unsigned long s_startSeenMs;
static uint8_t s_descResult;

bool bootGuardTripped(void)
{
	return s_tripped;
}

uint8_t usbDescGuardResult(void)
{
	return s_descResult;
}

static bool bgFaultReset(void)
{
	const uint32_t rr = NRF_POWER->RESETREAS;
	if (rr & (POWER_RESETREAS_DOG_Msk | POWER_RESETREAS_LOCKUP_Msk))
		return true;
	return (rr & POWER_RESETREAS_SREQ_Msk) &&
	       (NRF_POWER->GPREGRET2 & 0xFFu) == BG_G2_FAULT;
}

// Runs right after loadCfg(), before any mode-dependent init, so a fallback
// boots MODE_STEAM all the way. Only decides; bootGuardCommit() writes.
void bootGuardBegin(void)
{
	const uint8_t before = g_bootGuard;
	if (g_usbMode == MODE_STEAM || modeIsWake(g_usbMode)) {
		g_bootGuard = 0;
	} else if (modeIsXboxGip(g_usbMode)) {
		g_bootGuard++;
	} else {
		g_bootGuard = bgFaultReset() ? (uint8_t)(g_bootGuard + 1) : 0;
	}
	if (g_bootGuard >= BG_MAX_BOOTS) {
		uartPrintf("[UART] boot guard: %u unconfirmed boots in mode %u "
			   "-> MODE_STEAM\r\n",
			   g_bootGuard, g_usbMode);
		g_usbMode = MODE_STEAM;
		g_bootGuard = 0;
		s_tripped = true;
	}
	s_commitPending = g_bootGuard != before || s_tripped;
}

// After profsetInit(): saveCfg() captures the per-profile settings, which
// must be loaded first.
void bootGuardCommit(void)
{
	if (!s_commitPending)
		return;
	s_commitPending = false;
	saveCfg();
}

void bootGuardTask(void)
{
	if (!modeIsXboxGip(g_usbMode) || s_healthy)
		return;
	const unsigned long now = millis();
	const bool mounted = tud_mounted() && !tud_suspended();
	if (mounted && !s_wasMounted)
		s_mounts++;
	s_wasMounted = mounted;

	bool ok = usb_web.connected();
	if (!ok && mounted && xboxGipHostStarted()) {
		if (!s_startSeenMs)
			s_startSeenMs = now ? now : 1u;
		ok = now - s_startSeenMs >= BG_HEALTHY_MS;
	} else if (!xboxGipHostStarted()) {
		s_startSeenMs = 0;
	}
	if (ok) {
		s_healthy = true;
		if (g_bootGuard) {
			g_bootGuard = 0;
			saveCfgSoon();
		}
		return;
	}
	if (s_mounts >= BG_MAX_MOUNTS) {
		uartPrintf(
			"[UART] boot guard: %u enumerations without GIP Start "
			"-> MODE_STEAM\r\n",
			s_mounts);
		g_bootGuard = 0;
		modeSwitchReboot(MODE_STEAM);
	}
}

static int udcReadMsos1String(uint8_t *vendor)
{
	const uint16_t *s16 = tud_descriptor_string_cb(0xEE, 0x0409);
	uint8_t s8[18];
	if (!s16)
		return UDC_MSOS1;
	for (int i = 0; i < 9; i++) {
		s8[2 * i] = (uint8_t)s16[i];
		s8[2 * i + 1] = (uint8_t)(s16[i] >> 8);
	}
	return udcCheckMsos1String(s8, sizeof s8, vendor);
}

// Modes 18 / 19 / 26 present the genuine Nintendo device byte for byte
// (ns2_usb_desc.h, gc_adapter_proto.h); the console and Windows bind fixed
// interface and endpoint numbers, so any other layout is refused.
static int udcCheckNintendo(const uint8_t *dev, const uint8_t *cfg,
			    const UdcInfo *info)
{
	const uint16_t vid = udcLe16(dev + 8), pid = udcLe16(dev + 10);
	const uint16_t total = udcLe16(cfg + 2);
	if (g_usbMode == MODE_GC_ADAPTER) {
		if (vid != GC_ADAPTER_VID || pid != GC_ADAPTER_PID ||
		    udcLe16(dev + 2) != GC_ADAPTER_BCD_USB || dev[4] != 0 ||
		    total != 9u + GC_ADAPTER_FUNC_DESC_LEN || cfg[4] != 1 ||
		    cfg[7] != GC_ADAPTER_CFG_ATTR ||
		    memcmp(cfg + 9, GC_ADAPTER_FUNC_DESC,
			   GC_ADAPTER_FUNC_DESC_LEN) != 0)
			return UDC_NINTENDO_LAYOUT;
		return UDC_OK;
	}
	const bool gc = g_usbMode == MODE_NSO_GC_USB;
	if (vid != NS2_VID || pid != ns2UsbPid(gc) ||
	    udcLe16(dev + 2) != NS2_USB_BCD_USB ||
	    info->devClass != NS2_USB_DEV_CLASS ||
	    info->devSub != NS2_USB_DEV_SUBCLASS ||
	    info->devProto != NS2_USB_DEV_PROTOCOL ||
	    total != NS2_USB_CFG_LEN || cfg[4] != NS2_USB_NUM_ITF ||
	    cfg[7] != NS2_USB_CFG_ATTR ||
	    memcmp(cfg + 9, NS2_USB_FUNC_DESC, NS2_USB_FUNC_DESC_LEN) != 0)
		return UDC_NINTENDO_LAYOUT;
	uint8_t vendor = 0;
	int r = udcReadMsos1String(&vendor);
	if (r)
		return r;
	if (vendor != NS2_MSOS1_VENDOR)
		return UDC_MSOS1;
	return udcCheckMsos1Compat(NS2_MS_OS_10_COMPAT,
				   sizeof NS2_MS_OS_10_COMPAT, info);
}

static int udcCheckLive(void)
{
	const uint8_t *dev = tud_descriptor_device_cb();
	int r = udcCheckDevice(dev, 18);
	if (r)
		return r;
	const uint8_t *cfg = tud_descriptor_configuration_cb(0);
	UdcInfo info;
	r = udcCheckConfig(dev, cfg, cfg ? udcLe16(cfg + 2) : 0, &info);
	if (r)
		return r;
	const uint16_t bcd = udcLe16(dev + 2);
	const uint8_t *bos = bcd >= 0x0201u ? tud_descriptor_bos_cb() : nullptr;
	uint16_t msLen = 0;
	uint8_t msVendor = 0;
	r = udcCheckBos(dev, bos, bos ? udcLe16(bos + 2) : 0, &msLen,
			&msVendor);
	if (r)
		return r;
	// The only MS OS 2.0 set a non-GIP mode serves is the core's WebUSB one
	if (msLen) {
		r = udcCheckMsos2(desc_ms_os_20, udcLe16(desc_ms_os_20 + 8),
				  msLen, &info);
		if (r)
			return r;
	}
	if (modeIsXboxGip(g_usbMode)) {
		if (bos)
			return UDC_BOS_BCD;
		r = udcCheckGipDataInterface(cfg, udcLe16(cfg + 2));
		if (r)
			return r;
		uint8_t vendor = 0;
		r = udcReadMsos1String(&vendor);
		if (r)
			return r;
		uint16_t clen = 0;
		const uint8_t *compat = xboxGipMsos1Compat(&clen);
		r = udcCheckMsos1Compat(compat, clen, &info);
		if (r)
			return r;
		if (info.devClass != 0xFF || info.devSub != 0x47 ||
		    info.devProto != 0xD0 || bcd != 0x0200u)
			return UDC_GIP_LAYOUT;

		// byte for byte the genuine layout (gip_usb_desc.h): an extra
		// interface would put endpoints dc1-controller never opens
		// next to the fixed-number ones
		const bool single = modeIsXboxGipSingle(g_usbMode);
		const uint16_t flen = gipFuncDescLen(single);
		if (udcLe16(cfg + 2) != 9u + flen ||
		    cfg[4] != gipNumItf(single) ||
		    memcmp(cfg + 9, GIP_FUNC_DESC, flen) != 0)
			return UDC_GIP_LAYOUT;
	}
	if (modeIsNs2Usb(g_usbMode) || g_usbMode == MODE_GC_ADAPTER) {
		if (bos)
			return UDC_BOS_BCD;
		r = udcCheckNintendo(dev, cfg, &info);
		if (r)
			return r;
	}
	return UDC_OK;
}

void usbDescGuardBeforeAttach(void)
{
	const int r = udcCheckLive();
	s_descResult = (uint8_t)r;
	if (r == UDC_OK)
		return;
	uartPrintf("[UART] USB descriptor check failed in mode %u: %s\r\n",
		   g_usbMode, udcErrName(r));
	Serial.printf("# USB descriptor check failed (mode %u): %s\n",
		      g_usbMode, udcErrName(r));
	if (g_usbMode == MODE_STEAM)
		return;
	// GIP and the Nintendo console modes have no WebUSB: a bad layout
	// there would leave only the back4 + A chord, so they go back to Steam
	if (!modeIsXboxGip(g_usbMode) && !modeIsNs2Usb(g_usbMode) &&
	    g_usbMode != MODE_GC_ADAPTER && r != UDC_XGIP_COMPOSITE)
		return;
	// Not attached yet: the host never sees this personality
	s_tripped = true;
	g_bootGuard = 0;
	g_usbMode = MODE_STEAM;
	saveCfg();
	faultDiagArmIntentionalReset();
	NVIC_SystemReset();
}
