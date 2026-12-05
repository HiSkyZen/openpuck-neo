// mode_xbox_gip.cpp -- Xbox Series X (045E:0B12) and Elite Series 2 (045E:0B00)
// MS-GIPUSB personality with composite (GIP + Wake + WebUSB) and clean
// single-interface variants.
#include "mode_xbox_gip.h"
#include "gip_proto.h"
#include "triton.h"
#include "gamepad_util.h"
#include "config.h"
#include "haptics.h"
#include "bonds.h"
#include "identity.h"
#include "host_detect.h"
#include "usb_tx.h"
#include "usb_app_drivers.h"
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <string.h>

XboxGipController g_xboxGipCtl;

#define GIP_CONN_MS 1200u
#define GIP_RX_QLEN 8u

// Composite modes (20/21) must not enumerate as 045E:0B12/0B00:
// dc1-controller.inf names those IDs at device level, so it takes the whole
// device, usbccgp never loads, the wake mouse and WebUSB interfaces get no
// driver and Windows creates no gamepad. Under IDs no INF names, Windows
// loads usbccgp for USB\COMPOSITE and the same INF binds IF0 through its
// MS OS 2.0 compatible ID (USB\MS_COMP_XGIP10). The GIP Hello still carries
// the Microsoft IDs, which is what the Xbox stack and games key off.
#define GIP_COMPOSITE_VID 0x1209u
#define GIP_COMPOSITE_PID_SX 0x4F58u
#define GIP_COMPOSITE_PID_ELITE2 0x4F45u

// MS OS 1.0 Extended Compatible ID descriptor (40 B): binds xboxgip.sys to IF0.
static const uint8_t GIP_MS_OS_10_COMPAT[40] = {
	0x28, 0x00, 0x00, 0x00, // dwLength = 40
	0x00, 0x01, // bcdVersion = 1.00
	0x04, 0x00, // wIndex = Extended Compat ID
	0x01, // bCount = 1 function
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // reserved
	0x00, // bFirstInterfaceNumber = 0
	0x01, // reserved
	'X',  'G',  'I',  'P',	'1',  '0',  0x00, 0x00, // compatibleID
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // subCompatibleID
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00 // reserved
};

// Multi-function MS OS 2.0 descriptor set (206 B) for composite GIP modes:
//   IF0 -> XGIP10 (xboxgip.sys)
//   IF1 -> HID Boot Mouse (hidusb.sys, class-matched automatically)
//   IF2 -> WINUSB + WebUSB DeviceInterfaceGUIDs
static const uint8_t GIP_MS_OS_20_DESC[] = {
	// Set header (10 B)
	0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x06, 0xCE, 0x00,
	// Configuration subset header (8 B, wTotalLength = 196)
	0x08, 0x00, 0x01, 0x00, 0x00, 0x00, 0xC4, 0x00,
	// Function subset 0: GIP on IF0 (8 + 20 = 28 B)
	0x08, 0x00, 0x02, 0x00, 0x00, 0x00, 0x1C, 0x00, 0x14, 0x00, 0x03, 0x00,
	'X', 'G', 'I', 'P', '1', '0', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00,
	// Function subset 1: WebUSB on IF2 (8 + 20 + 132 = 160 B)
	0x08, 0x00, 0x02, 0x00, 0x02, 0x00, 0xA0, 0x00, 0x14, 0x00, 0x03, 0x00,
	'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00,
	// Registry property: DeviceInterfaceGUIDs (132 B)
	0x84, 0x00, 0x04, 0x00, 0x07, 0x00, 0x2A, 0x00, 'D', 0x00, 'e', 0x00,
	'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00, 'I', 0x00, 'n', 0x00, 't',
	0x00, 'e', 0x00, 'r', 0x00, 'f', 0x00, 'a', 0x00, 'c', 0x00, 'e', 0x00,
	'G', 0x00, 'U', 0x00, 'I', 0x00, 'D', 0x00, 's', 0x00, 0x00, 0x00, 0x50,
	0x00, '{', 0x00, '9', 0x00, 'D', 0x00, '3', 0x00, '2', 0x00, 'F', 0x00,
	'8', 0x00, '2', 0x00, 'C', 0x00, '-', 0x00, '1', 0x00, 'F', 0x00, 'B',
	0x00, '2', 0x00, '-', 0x00, '4', 0x00, '4', 0x00, '8', 0x00, '6', 0x00,
	'-', 0x00, '8', 0x00, '5', 0x00, '0', 0x00, '1', 0x00, '-', 0x00, 'B',
	0x00, '6', 0x00, '1', 0x00, '4', 0x00, '5', 0x00, 'B', 0x00, '5', 0x00,
	'B', 0x00, 'A', 0x00, '3', 0x00, '3', 0x00, '6', 0x00, '}', 0x00, 0x00,
	0x00, 0x00, 0x00
};
static_assert(sizeof(GIP_MS_OS_20_DESC) == 206, "MS OS 2.0 descriptor size");

// BOS descriptor (57 B) for composite GIP modes: WebUSB + MS OS 2.0 (206 B).
static const uint8_t GIP_BOS_DESC[] = {
	// BOS header
	0x05, 0x0F, 0x39, 0x00, 0x02,
	// WebUSB platform capability (24 B, vendor code 1)
	0x18, 0x10, 0x05, 0x00, 0x38, 0xB6, 0x08, 0x34, 0xA9, 0x09, 0xA0, 0x47,
	0x8B, 0xFD, 0xA0, 0x76, 0x88, 0x15, 0xB6, 0x65, 0x00, 0x01, 0x01, 0x00,
	// MS OS 2.0 platform capability (28 B, vendor code 2, total length 206)
	0x1C, 0x10, 0x05, 0x00, 0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,
	0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F, 0x00, 0x00, 0x03, 0x06,
	0xCE, 0x00, 0x02, 0x00
};
static_assert(sizeof(GIP_BOS_DESC) == 57, "GIP BOS descriptor size");

extern "C" uint8_t const *__real_tud_descriptor_bos_cb(void);
extern "C" uint8_t const *__wrap_tud_descriptor_bos_cb(void)
{
	if (modeIsXboxGip(g_usbMode) && !modeIsCleanXboxGip(g_usbMode))
		return GIP_BOS_DESC;
	return __real_tud_descriptor_bos_cb();
}

bool xboxGipVendorControlXfer(uint8_t rhport, uint8_t stage,
			      const tusb_control_request_t *request)
{
	if (!request || request->bmRequestType_bit.type != TUSB_REQ_TYPE_VENDOR)
		return false;
	if (stage != CONTROL_STAGE_SETUP)
		return (modeIsCleanXboxGip(g_usbMode) &&
			request->bRequest == 0x90 && request->wIndex == 4) ||
		       (!modeIsCleanXboxGip(g_usbMode) &&
			request->bRequest == 2 && request->wIndex == 7);

	// MS OS 1.0 Extended Compatible ID (clean single-interface GIP)
	if (modeIsCleanXboxGip(g_usbMode) && request->bRequest == 0x90 &&
	    request->wIndex == 4) {
		uint16_t len = request->wLength;
		if (len > sizeof(GIP_MS_OS_10_COMPAT))
			len = sizeof(GIP_MS_OS_10_COMPAT);
		return tud_control_xfer(rhport, request,
					(void *)GIP_MS_OS_10_COMPAT, len);
	}
	// MS OS 2.0 multi-function descriptor (composite GIP + WebUSB)
	if (!modeIsCleanXboxGip(g_usbMode) && request->bRequest == 2 &&
	    request->wIndex == 7) {
		hostEvent(HE_MSOS2, millis());
		uint16_t len = request->wLength;
		if (len > sizeof(GIP_MS_OS_20_DESC))
			len = sizeof(GIP_MS_OS_20_DESC);
		return tud_control_xfer(rhport, request,
					(void *)GIP_MS_OS_20_DESC, len);
	}
	return false;
}

struct GipRxMsg {
	uint8_t len;
	uint8_t data[GIP_MAX_PACKET];
};

struct GipUsbState {
	volatile bool inUse;
	volatile int8_t bond;
	volatile bool outRearm;
	uint8_t rhport;
	uint8_t epIn;
	uint8_t epOut;

	// Staged TX buffers (ctrl has priority over input reports)
	volatile bool ctrlTxPending;
	uint8_t ctrlTxLen;
	uint8_t ctrlTxBuf[GIP_MAX_PACKET];

	volatile bool inTxPending;
	uint8_t inTxLen;
	uint8_t inTxBuf[GIP_MAX_PACKET];

	CFG_TUD_MEM_ALIGN uint8_t dmaIn[GIP_MAX_PACKET];
	CFG_TUD_MEM_ALIGN uint8_t dmaOut[GIP_MAX_PACKET];

	GipRxMsg rxQ[GIP_RX_QLEN];
	volatile uint8_t rxHead;
	volatile uint8_t rxTail;
	// host packets lost to a full queue (the host retries, but a lost
	// Start or metadata request otherwise leaves no trace)
	volatile uint16_t rxDrops;
};

static GipUsbState g_gipUsb;
static GipProto g_gipProto;
static volatile uint32_t g_gipGeneration;
static volatile uint8_t g_gipStopBonds;

static void gipBuildAddress(uint8_t addr[6])
{
	// Derive a deterministic 6-byte device address from g_unit (non-zero)
	uint32_t h1 = 0x811C9DC5u, h2 = 0x045E0B12u;
	for (const char *p = g_unit; *p; p++) {
		h1 = (h1 ^ (uint8_t)*p) * 16777619u;
		h2 = (h2 * 33u) ^ (uint8_t)*p;
	}
	addr[0] = (uint8_t)((h1 & 0xFEu) | 0x02u); // locally administered
	addr[1] = (uint8_t)(h1 >> 8);
	addr[2] = (uint8_t)(h1 >> 16);
	addr[3] = (uint8_t)(h1 >> 24);
	addr[4] = (uint8_t)(h2 & 0xFFu);
	addr[5] = (uint8_t)((h2 >> 8) & 0xFFu);
}

static void gipResetState(void)
{
	const bool elite2 = modeIsXboxElite2(g_usbMode);
	uint8_t addr[6];
	gipBuildAddress(addr);
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gipUsb.inUse && g_gipUsb.bond >= 0)
		g_gipStopBonds |= (uint8_t)(1u << g_gipUsb.bond);
	g_gipGeneration++;
	memset(&g_gipUsb, 0, sizeof(g_gipUsb));
	g_gipUsb.bond = -1;
	gipProtoInit(&g_gipProto, addr, 0x045Eu, elite2 ? 0x0B00u : 0x0B12u,
		     elite2);
	__set_PRIMASK(pm);
}

static void gip_init(void)
{
	gipResetState();
}

static bool gip_deinit(void)
{
	gipResetState();
	return true;
}

static void gip_reset(uint8_t rhport)
{
	(void)rhport;
	gipResetState();
}

static uint16_t gip_open(uint8_t rhport, tusb_desc_interface_t const *itf,
			 uint16_t max_len)
{
	if (!modeIsXboxGip(g_usbMode) || !itf ||
	    max_len < sizeof(tusb_desc_interface_t))
		return 0;
	if (itf->bInterfaceClass != 0xFF || itf->bInterfaceSubClass != 0x47 ||
	    itf->bInterfaceProtocol != 0xD0)
		return 0;

	const uint8_t *p = (const uint8_t *)itf;
	uint16_t pos = itf->bLength;
	const tusb_desc_endpoint_t *epIn = nullptr, *epOut = nullptr;
	for (uint8_t n = 0; n < itf->bNumEndpoints && pos < max_len; n++) {
		if (pos + sizeof(tusb_desc_endpoint_t) > max_len)
			return 0;
		const tusb_desc_endpoint_t *ep =
			(const tusb_desc_endpoint_t *)(p + pos);
		if (ep->bDescriptorType != TUSB_DESC_ENDPOINT)
			return 0;
		if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_IN)
			epIn = ep;
		else
			epOut = ep;
		pos += ep->bLength;
	}
	if (!epIn || !epOut)
		return 0;
	if (!usbd_edpt_open(rhport, epIn))
		return 0;
	if (!usbd_edpt_open(rhport, epOut)) {
		usbd_edpt_close(rhport, epIn->bEndpointAddress);
		return 0;
	}
	g_gipUsb.rhport = rhport;
	g_gipUsb.epIn = epIn->bEndpointAddress;
	g_gipUsb.epOut = epOut->bEndpointAddress;
	g_gipUsb.inUse = true;
	g_gipUsb.outRearm = !usbd_edpt_xfer(rhport, g_gipUsb.epOut,
					    g_gipUsb.dmaOut,
					    sizeof(g_gipUsb.dmaOut));
	return pos;
}

static bool gip_ctrl(uint8_t rhport, uint8_t stage,
		     tusb_control_request_t const *request)
{
	return xboxGipVendorControlXfer(rhport, stage, request);
}

static bool gip_xfer(uint8_t rhport, uint8_t ep, xfer_result_t result,
		     uint32_t length)
{
	if (!g_gipUsb.inUse || rhport != g_gipUsb.rhport)
		return false;
	if (ep == g_gipUsb.epIn)
		return true;
	if (ep != g_gipUsb.epOut)
		return false;
	if (result == XFER_RESULT_SUCCESS && length > 0) {
		uint8_t n = length > GIP_MAX_PACKET ? GIP_MAX_PACKET :
						      (uint8_t)length;
		uint8_t h = g_gipUsb.rxHead;
		uint8_t nx = (uint8_t)((h + 1u) % GIP_RX_QLEN);
		if (nx != g_gipUsb.rxTail) {
			g_gipUsb.rxQ[h].len = n;
			memcpy(g_gipUsb.rxQ[h].data, g_gipUsb.dmaOut, n);
			g_gipUsb.rxHead = nx;
		} else {
			g_gipUsb.rxDrops++;
		}
	}
	g_gipUsb.outRearm = !usbd_edpt_xfer(rhport, ep, g_gipUsb.dmaOut,
					    sizeof(g_gipUsb.dmaOut));
	return true;
}

static const usbd_class_driver_t g_gipDriver = {
#if CFG_TUSB_DEBUG >= 2
	.name = "XBOXGIP",
#endif
	.init = gip_init,
	.deinit = gip_deinit,
	.reset = gip_reset,
	.open = gip_open,
	.control_xfer_cb = gip_ctrl,
	.xfer_cb = gip_xfer,
	.sof = NULL
};

const usbd_class_driver_t *xboxGipClassDriver(void)
{
	return &g_gipDriver;
}

namespace
{
class Adafruit_USBD_XboxGip : public Adafruit_USBD_Interface {
    public:
	uint16_t getInterfaceDescriptor(uint8_t, uint8_t *buf,
					uint16_t bufsize) override
	{
		const uint16_t total = 9u + 7u + 7u;
		if (!buf)
			return total;
		if (bufsize < total)
			return 0;
		uint8_t itfnum = TinyUSBDevice.allocInterface(1);
		uint8_t epIn = TinyUSBDevice.allocEndpoint(TUSB_DIR_IN);
		uint8_t epOut = TinyUSBDevice.allocEndpoint(TUSB_DIR_OUT);
		const uint8_t desc[23] = {
			// Interface descriptor (FF/47/D0 = MS-GIPUSB)
			9, TUSB_DESC_INTERFACE, itfnum, 0, 2, 0xFF, 0x47, 0xD0,
			0,
			// Interrupt IN endpoint first (matches genuine Xbox GIP)
			7, TUSB_DESC_ENDPOINT, epIn, TUSB_XFER_INTERRUPT, 64, 0,
			4,
			// Interrupt OUT endpoint (64 B, 4 ms)
			7, TUSB_DESC_ENDPOINT, epOut, TUSB_XFER_INTERRUPT, 64,
			0, 4
		};
		memcpy(buf, desc, sizeof(desc));
		return sizeof(desc);
	}
	bool begin()
	{
		return TinyUSBDevice.addInterface(*this);
	}
};
} // namespace

static Adafruit_USBD_XboxGip g_xboxGipIf;

static void gipTxDrain(void)
{
	if (!tud_mounted() || !g_gipUsb.inUse)
		return;
	uint32_t gen = g_gipGeneration;
	uint8_t rhport = g_gipUsb.rhport;
	uint8_t epOut = g_gipUsb.epOut;
	uint8_t epIn = g_gipUsb.epIn;

	if (g_gipUsb.outRearm && !usbd_edpt_busy(rhport, epOut) &&
	    usbd_edpt_claim(rhport, epOut)) {
		g_gipUsb.outRearm = false;
		if (!usbd_edpt_xfer(rhport, epOut, g_gipUsb.dmaOut,
				    sizeof(g_gipUsb.dmaOut))) {
			if (gen == g_gipGeneration)
				g_gipUsb.outRearm = true;
			usbd_edpt_release(rhport, epOut);
		}
	}

	if (gen != g_gipGeneration || !g_gipUsb.inUse ||
	    (!g_gipUsb.ctrlTxPending && !g_gipUsb.inTxPending) ||
	    usbd_edpt_busy(rhport, epIn) || !usbd_edpt_claim(rhport, epIn))
		return;

	uint8_t len = 0;
	bool wasCtrl = false;
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (gen != g_gipGeneration) {
		__set_PRIMASK(pm);
		usbd_edpt_release(rhport, epIn);
		return;
	}
	if (g_gipUsb.ctrlTxPending) {
		len = g_gipUsb.ctrlTxLen;
		memcpy(g_gipUsb.dmaIn, g_gipUsb.ctrlTxBuf, len);
		g_gipUsb.ctrlTxPending = false;
		wasCtrl = true;
	} else if (g_gipUsb.inTxPending) {
		len = g_gipUsb.inTxLen;
		memcpy(g_gipUsb.dmaIn, g_gipUsb.inTxBuf, len);
		g_gipUsb.inTxPending = false;
	}
	__set_PRIMASK(pm);

	if (!len || !usbd_edpt_xfer(rhport, epIn, g_gipUsb.dmaIn, len)) {
		if (len) {
			pm = __get_PRIMASK();
			__disable_irq();
			if (gen == g_gipGeneration) {
				if (wasCtrl)
					g_gipUsb.ctrlTxPending = true;
				else
					g_gipUsb.inTxPending = true;
			}
			__set_PRIMASK(pm);
		}
		usbd_edpt_release(rhport, epIn);
	}
}

static bool gipBondAlive(int slot, unsigned long now)
{
	return slot >= 0 && slot < NSLOT && g_slot[slot].used &&
	       g_connReplyMs[slot] && now - g_connReplyMs[slot] <= GIP_CONN_MS;
}

static void gipDisconnect(unsigned long now)
{
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	int slot = g_gipUsb.bond;
	if (slot >= 0 && !gipBondAlive(slot, now)) {
		g_gipStopBonds |= (uint8_t)(1u << slot);
		g_gipUsb.bond = -1;
		g_gipUsb.inTxPending = false;
	}
	__set_PRIMASK(pm);
}

void XboxGipController::usbIdentity()
{
	const bool elite2 = modeIsXboxElite2(g_usbMode);
	const bool clean = modeIsCleanXboxGip(g_usbMode);
	if (clean)
		USBDevice.setID(0x045E, elite2 ? 0x0B00 : 0x0B12);
	else
		USBDevice.setID(GIP_COMPOSITE_VID,
				elite2 ? GIP_COMPOSITE_PID_ELITE2 :
					 GIP_COMPOSITE_PID_SX);
	// Clean GIP stays on USB 2.00 (MS OS 1.0 0xEE -> XGIP10); composite GIP
	// uses USB 2.10 so Windows fetches our multi-function MS OS 2.0 set.
	USBDevice.setVersion(clean ? 0x0200 : 0x0210);
	USBDevice.setDeviceVersion(elite2 ? 0x0511 : 0x0509);
	USBDevice.setManufacturerDescriptor(clean ? "Microsoft" : "OpenPuck");
	if (clean)
		USBDevice.setProductDescriptor(
			elite2 ? "Xbox Elite Wireless Controller Series 2" :
				 "Xbox Wireless Controller");
	else
		USBDevice.setProductDescriptor(
			elite2 ? "OpenPuck Xbox Elite Series 2 (GIP)" :
				 "OpenPuck Xbox Series X|S (GIP)");
	USBDevice.setConfigurationAttribute(0xA0);
	USBDevice.setConfigurationMaxPower(500);
	tusb_desc_device_t *dev =
		(tusb_desc_device_t *)tud_descriptor_device_cb();
	if (clean) {
		dev->bDeviceClass = 0xFF;
		dev->bDeviceSubClass = 0x47;
		dev->bDeviceProtocol = 0xD0;
	} else {
		dev->bDeviceClass = 0x00;
		dev->bDeviceSubClass = 0x00;
		dev->bDeviceProtocol = 0x00;
	}
}

void XboxGipController::begin()
{
	gipResetState();
	usbIdentity();
	g_xboxGipIf.begin();
	usbTxRegisterDrain(gipTxDrain);
}

// Last 0x20 payload staged for the host, so unchanged reports are not
// resent (MS-GIPUSB: input reports go out only when a field changes).
static uint8_t s_lastInput[GIP_MAX_PACKET];
static uint8_t s_lastInputLen;
static uint32_t s_lastInputGen = 0xFFFFFFFFu;
static uint8_t s_lastElitePaddles = 0xFF;

static void gipBuildAndStageInput(uint8_t slot, uint32_t gen)
{
	if (!g_gipProto.poweredOn)
		return;
	if (s_lastInputGen != gen) {
		s_lastInputGen = gen;
		s_lastInputLen = 0;
		s_lastElitePaddles = 0xFF;
	}
	uint32_t raw = padDpadApplyIn(g_in[slot]);
	uint8_t extMask = 0, suppressPad = 0;
	uint32_t consumeBtn = 0;
	if (g_gipProto.isElite2) {
		// Elite 2 split: left top=P3(UL,2), left bot=P4(LL,3),
		// right top=P1(UR,0), right bot=P2(LR,1).
		static const uint8_t kEliteSplit[4] = { 2, 3, 0, 1 };
		uint32_t live = shortcutHostButtonsParked(slot, raw);
		extEvalButtons(live, g_in[slot].lpy, g_in[slot].rpy,
			       g_extNative, g_extBack, g_extPad, kEliteSplit,
			       &extMask, &consumeBtn, &suppressPad);
		consumeBtn &= live;
	}
	bool share = false;
	uint32_t b = remapHostButtons(slot, raw & ~consumeBtn, &share);

	// Guide button uses dedicated GIP 0x07 system packet on edge
	bool guide = (b & TB_STEAM) != 0;
	if (guide != g_gipProto.guideState) {
		g_gipProto.guideState = guide;
		g_gipProto.guidePending = true;
	}

	uint8_t btn0 = 0, btn1 = 0;
	// TB_VIEW = physical Start (Menu); TB_MENU = physical Select (View)
	if (b & TB_VIEW)
		btn0 |= GIP_BTN_MENU;
	if (b & TB_MENU)
		btn0 |= GIP_BTN_VIEW;
	if (b & TB_A)
		btn0 |= GIP_BTN_A;
	if (b & TB_B)
		btn0 |= GIP_BTN_B;
	if (b & TB_X)
		btn0 |= GIP_BTN_X;
	if (b & TB_Y)
		btn0 |= GIP_BTN_Y;
	if (b & TB_DUP)
		btn1 |= GIP_BTN_DUP;
	if (b & TB_DDN)
		btn1 |= GIP_BTN_DDOWN;
	if (b & TB_DLF)
		btn1 |= GIP_BTN_DLEFT;
	if (b & TB_DRT)
		btn1 |= GIP_BTN_DRIGHT;
	if (b & TB_LB)
		btn1 |= GIP_BTN_LB;
	if (b & TB_RB)
		btn1 |= GIP_BTN_RB;
	if (b & TB_L3)
		btn1 |= GIP_BTN_L3;
	if (b & TB_R3)
		btn1 |= GIP_BTN_R3;

	uint16_t lt10 = (uint16_t)trigShape(g_in[slot].lt) * 1023u / 255u;
	uint16_t rt10 = (uint16_t)trigShape(g_in[slot].rt) * 1023u / 255u;
	if (b & TB_L2)
		lt10 = 1023u;
	if (b & TB_R2)
		rt10 = 1023u;

	PuckInput in = g_in[slot];
	if (suppressPad & 1u)
		in.buttons &= ~TB_LPADT;
	if (suppressPad & 2u)
		in.buttons &= ~TB_RPADT;
	int16_t lx, ly, rx, ry;
	inSticks(in, &lx, &ly, &rx, &ry);

	const bool resend = g_gipProto.inputResend;
	uint8_t pkt[GIP_MAX_PACKET];
	uint8_t len = gipBuildInputReport(&g_gipProto, pkt, btn0, btn1, lt10,
					  rt10, lx, ly, rx, ry, share, extMask);
	// Byte 2 is the sequence number, which always differs
	const bool same = !resend && len == s_lastInputLen &&
			  memcmp(pkt, s_lastInput, 2) == 0 &&
			  memcmp(pkt + 3, s_lastInput + 3, len - 3u) == 0;
	if (!same) {
		memcpy(s_lastInput, pkt, len);
		s_lastInputLen = len;
	}

	// When an Elite 2 host enables extended/unmapped state (0x4D sub 0x07),
	// also emit 0x0C on paddle changes so SDL3 / xbelite2 see unmapped state.
	uint8_t unmapPkt[GIP_MAX_PACKET];
	uint8_t unmapLen = 0;
	if (g_gipProto.isElite2 && g_gipProto.eliteUnmapped &&
	    extMask != s_lastElitePaddles && !g_gipUsb.ctrlTxPending) {
		s_lastElitePaddles = extMask;
		unmapLen = gipBuildUnmappedReport(&g_gipProto, unmapPkt, btn0,
						  btn1, lt10, rt10, lx, ly, rx,
						  ry, extMask);
	}

	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gipGeneration == gen && g_gipUsb.bond == slot) {
		if (!same) {
			memcpy(g_gipUsb.inTxBuf, pkt, len);
			g_gipUsb.inTxLen = len;
			g_gipUsb.inTxPending = true;
		}
		if (unmapLen && !g_gipUsb.ctrlTxPending) {
			memcpy(g_gipUsb.ctrlTxBuf, unmapPkt, unmapLen);
			g_gipUsb.ctrlTxLen = unmapLen;
			g_gipUsb.ctrlTxPending = true;
		}
	}
	__set_PRIMASK(pm);
}

void XboxGipController::onReport45(int slot, const uint8_t *rep, bool fresh,
				   uint8_t bodyTlen)
{
	if (slot < 0 || slot >= NSLOT || !rep || bodyTlen < 26 ||
	    (rep[0] != 0x45 && rep[0] != 0x42))
		return;
	unsigned long now = millis();
	gipDisconnect(now);
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gipUsb.inUse && g_gipUsb.bond < 0 && fresh &&
	    gipBondAlive(slot, now) && now - g_connReplyMs[slot] < 300u) {
		g_gipUsb.bond = (int8_t)slot;
	}
	bool selected = g_gipUsb.bond == slot;
	uint32_t gen = g_gipGeneration;
	__set_PRIMASK(pm);
	if (selected)
		gipBuildAndStageInput((uint8_t)slot, gen);
}

void XboxGipController::task()
{
	unsigned long now = millis();
	gipDisconnect(now);

	// Stop rumble on any bond that dropped out
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	uint8_t stops = g_gipStopBonds;
	g_gipStopBonds = 0;
	int slot = g_gipUsb.bond;
	__set_PRIMASK(pm);
	for (uint8_t s = 0; s < NSLOT; s++) {
		if (stops & (1u << s))
			hapticXboxGipRumble(s, 0, 0, 0, 0);
	}

	if (!tud_mounted() || !g_gipUsb.inUse)
		return;

	// Drain host->device GIP packets one-by-one while no pending reply/ACK
	// would be overwritten (back-to-back host commands each get their ACK).
	while (g_gipUsb.rxTail != g_gipUsb.rxHead &&
	       !gipProtoReplyPending(&g_gipProto)) {
		uint8_t t = g_gipUsb.rxTail;
		GipRxMsg msg = g_gipUsb.rxQ[t];
		g_gipUsb.rxTail = (uint8_t)((t + 1u) % GIP_RX_QLEN);
		gipProtoOnRx(&g_gipProto, msg.data, msg.len, now);
	}

	// Stage next pending control packet (ACK / Identify chunk / Guide / Arrival)
	if (!g_gipUsb.ctrlTxPending) {
		uint8_t pkt[GIP_MAX_PACKET];
		uint8_t len = gipProtoNextCtrlTx(&g_gipProto, pkt, now);
		if (len) {
			pm = __get_PRIMASK();
			__disable_irq();
			memcpy(g_gipUsb.ctrlTxBuf, pkt, len);
			g_gipUsb.ctrlTxLen = len;
			g_gipUsb.ctrlTxPending = true;
			__set_PRIMASK(pm);
		}
	}

	// Tick 4-channel rumble envelopes and drive haptics
	uint8_t motors[4] = { 0, 0, 0, 0 };
	if (gipRumbleTick(&g_gipProto.rumble, now, motors)) {
		if (slot >= 0 && gipBondAlive(slot, now))
			hapticXboxGipRumble((uint8_t)slot, motors[0], motors[1],
					    motors[2], motors[3]);
	}
}
