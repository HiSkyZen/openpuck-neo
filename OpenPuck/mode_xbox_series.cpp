// mode_xbox_series.cpp -- Xbox Series X|S controller (045E:0B12) MS-GIPUSB
// personality, enumerating as the genuine wired pad (gip_usb_desc.h)
#include "mode_xbox_series.h"
#include "gip_guard.h"
#include "gip_proto.h"
#include "gip_usb_desc.h"
#include "triton.h"
#include "gamepad_util.h"
#include "config.h"
#include "haptics.h"
#include "bonds.h"
#include "identity.h"
#include "fault_diag.h"
#include "usb_tx.h"
#include "usb_app_drivers.h"
#include "usb_mount.h"
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <string.h>

XboxSeriesController g_xboxSeriesCtl;

#define GIP_CONN_MS 1200u
#define GIP_RX_QLEN 8u
// haptics.cpp stops a rumble that is not refreshed within 2.5 s; a GIP rumble
// may run longer than that on one host packet
#define GIP_RUMBLE_REFRESH_MS 1000u

// This mode serves no BOS (and so no MS OS 2.0 set): a genuine pad has none.
// The core always defines the callback, for WebUSB.
extern "C" uint8_t const *__real_tud_descriptor_bos_cb(void);
extern "C" uint8_t const *__wrap_tud_descriptor_bos_cb(void)
{
	if (g_usbMode == MODE_XBOX_SERIES)
		return nullptr;
	return __real_tud_descriptor_bos_cb();
}

bool xboxSeriesVendorControlXfer(uint8_t rhport, uint8_t stage,
				 const tusb_control_request_t *request)
{
	if (!request || request->bmRequestType_bit.type != TUSB_REQ_TYPE_VENDOR)
		return false;
	const bool msos1 = request->bRequest == GIP_MSOS1_VENDOR &&
			   request->wIndex == 4;
	if (stage != CONTROL_STAGE_SETUP)
		return msos1;
	if (!msos1)
		return false;
	uint16_t len = request->wLength;
	if (len > sizeof(GIP_MS_OS_10_COMPAT))
		len = sizeof(GIP_MS_OS_10_COMPAT);
	return tud_control_xfer(rhport, request, (void *)GIP_MS_OS_10_COMPAT,
				len);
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
	// bAlternateSetting the host selected on IF0..IF2
	uint8_t alt[GIP_NUM_ITF];
	bool audioOpen;
	bool bulkOpen;

	// Staged TX buffers (ctrl has priority over input reports)
	volatile bool ctrlTxPending;
	uint8_t ctrlTxLen;
	uint8_t ctrlTxBuf[GIP_MAX_PACKET];

	volatile bool inTxPending;
	uint8_t inTxLen;
	uint8_t inTxBuf[GIP_MAX_PACKET];

	CFG_TUD_MEM_ALIGN uint8_t dmaIn[GIP_MAX_PACKET];
	CFG_TUD_MEM_ALIGN uint8_t dmaOut[GIP_MAX_PACKET];
	// IF1 / IF2 OUT data is drained and dropped: the puck has no headset
	// jack, so it never announces the headset client that carries audio
	CFG_TUD_MEM_ALIGN uint8_t sinkAudio[GIP_AUDIO_OUT_SIZE];
	CFG_TUD_MEM_ALIGN uint8_t sinkBulk[64];

	GipRxMsg rxQ[GIP_RX_QLEN];
	volatile uint8_t rxHead;
	volatile uint8_t rxTail;
	// host packets lost to a full queue (the host retries, but a lost
	// Start or metadata request otherwise leaves no trace)
	volatile uint16_t rxDrops;
};

static GipUsbState g_gipUsb;
static GipProto g_gipProto;
static GipGuard g_gipGuard;
static volatile uint32_t g_gipGeneration;
static volatile uint8_t g_gipStopBonds;

static void gipResetState(void)
{
	uint8_t addr[6];
	// a deterministic device ID from g_unit (gip_proto.h)
	gipDeriveId(g_unit, addr);
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gipUsb.inUse && g_gipUsb.bond >= 0)
		g_gipStopBonds |= (uint8_t)(1u << g_gipUsb.bond);
	g_gipGeneration++;
	memset(&g_gipUsb, 0, sizeof(g_gipUsb));
	g_gipUsb.bond = -1;
	gipProtoInit(&g_gipProto, addr, GIP_USB_VID, GIP_USB_PID);
	gipSerialDigits(g_gipProto.serial, g_unit);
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
	if (g_usbMode != MODE_XBOX_SERIES || !itf ||
	    max_len < sizeof(tusb_desc_interface_t))
		return 0;
	if (itf->bInterfaceClass != 0xFF || itf->bInterfaceSubClass != 0x47 ||
	    itf->bInterfaceProtocol != 0xD0 || itf->bAlternateSetting != 0 ||
	    itf->bInterfaceNumber >= GIP_NUM_ITF)
		return 0;

	// TinyUSB calls open() once per interface number, with every alternate
	// setting of it following: consume them all and open each endpoint
	// once (IF0's two alternates share 0x02 / 0x82).
	const uint8_t num = itf->bInterfaceNumber;
	const uint8_t *p = (const uint8_t *)itf;
	uint16_t pos = 0;
	const tusb_desc_endpoint_t *eps[4] = {};
	uint8_t neps = 0;
	while (pos + 2u <= max_len) {
		const uint8_t bl = p[pos], ty = p[pos + 1];
		if (bl < 2 || pos + bl > max_len)
			return 0;
		if (ty == TUSB_DESC_INTERFACE) {
			if (pos && p[pos + 2] != num)
				break;
		} else if (ty == TUSB_DESC_ENDPOINT) {
			const tusb_desc_endpoint_t *ep =
				(const tusb_desc_endpoint_t *)(p + pos);
			bool seen = false;
			for (uint8_t i = 0; i < neps; i++)
				seen |= eps[i]->bEndpointAddress ==
					ep->bEndpointAddress;
			if (!seen) {
				if (neps == 4)
					return 0;
				eps[neps++] = ep;
			}
		} else if (ty == TUSB_DESC_INTERFACE_ASSOCIATION) {
			break;
		}
		pos = (uint16_t)(pos + bl);
	}

	for (uint8_t i = 0; i < neps; i++) {
		if (!usbd_edpt_open(rhport, eps[i])) {
			while (i--)
				usbd_edpt_close(rhport,
						eps[i]->bEndpointAddress);
			return 0;
		}
	}
	g_gipUsb.rhport = rhport;
	g_gipUsb.alt[num] = 0;
	if (num == 0) {
		g_gipUsb.epIn = GIP_EP_DATA_IN;
		g_gipUsb.epOut = GIP_EP_DATA_OUT;
		g_gipUsb.inUse = true;
		g_gipUsb.outRearm = !usbd_edpt_xfer(rhport, g_gipUsb.epOut,
						    g_gipUsb.dmaOut,
						    sizeof(g_gipUsb.dmaOut));
	} else if (num == 1) {
		g_gipUsb.audioOpen = neps != 0;
	} else {
		g_gipUsb.bulkOpen = neps != 0;
	}
	return pos;
}

static void gipArmSinks(uint8_t rhport)
{
	if (g_gipUsb.audioOpen && g_gipUsb.alt[1] == 1 &&
	    !usbd_edpt_busy(rhport, GIP_EP_AUDIO_OUT))
		usbd_edpt_xfer(rhport, GIP_EP_AUDIO_OUT, g_gipUsb.sinkAudio,
			       sizeof(g_gipUsb.sinkAudio));
	if (g_gipUsb.bulkOpen && g_gipUsb.alt[2] == 1 &&
	    !usbd_edpt_busy(rhport, GIP_EP_BULK_OUT))
		usbd_edpt_xfer(rhport, GIP_EP_BULK_OUT, g_gipUsb.sinkBulk,
			       sizeof(g_gipUsb.sinkBulk));
}

// SET_INTERFACE / GET_INTERFACE on IF0..IF2: alternates 0 and 1 are valid on
// every interface, as on the genuine pad
static bool gipAltRequest(uint8_t rhport, uint8_t stage,
			  const tusb_control_request_t *request)
{
	if (request->bmRequestType_bit.type != TUSB_REQ_TYPE_STANDARD ||
	    request->bmRequestType_bit.recipient != TUSB_REQ_RCPT_INTERFACE)
		return false;
	const uint8_t itf = tu_u16_low(request->wIndex);
	if (itf >= GIP_NUM_ITF)
		return false;
	if (request->bRequest == TUSB_REQ_GET_INTERFACE) {
		if (stage == CONTROL_STAGE_SETUP)
			return tud_control_xfer(rhport, request,
						&g_gipUsb.alt[itf], 1);
		return true;
	}
	if (request->bRequest != TUSB_REQ_SET_INTERFACE)
		return false;
	if (stage != CONTROL_STAGE_SETUP)
		return true;
	if (request->wValue > 1)
		return false;
	g_gipUsb.alt[itf] = (uint8_t)request->wValue;
	gipArmSinks(rhport);
	return tud_control_status(rhport, request);
}

static bool gip_ctrl(uint8_t rhport, uint8_t stage,
		     tusb_control_request_t const *request)
{
	if (request && gipAltRequest(rhport, stage, request))
		return true;
	return xboxSeriesVendorControlXfer(rhport, stage, request);
}

static bool gip_xfer(uint8_t rhport, uint8_t ep, xfer_result_t result,
		     uint32_t length)
{
	if (!g_gipUsb.inUse || rhport != g_gipUsb.rhport)
		return false;
	if (ep == GIP_EP_AUDIO_OUT || ep == GIP_EP_BULK_OUT) {
		gipArmSinks(rhport);
		return true;
	}
	if (ep == GIP_EP_AUDIO_IN || ep == GIP_EP_BULK_IN)
		return true;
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

const usbd_class_driver_t *xboxSeriesClassDriver(void)
{
	return &g_gipDriver;
}

namespace
{
class Adafruit_USBD_XboxSeries : public Adafruit_USBD_Interface {
    public:
	uint16_t getInterfaceDescriptor(uint8_t, uint8_t *buf,
					uint16_t bufsize) override
	{
		const uint16_t len = GIP_FUNC_DESC_LEN;
		if (!buf)
			return len;
		if (bufsize < len)
			return 0;
		// Fixed numbers, as on the genuine pad: setup() registers nothing
		// else in this mode, and xboxSeriesCheckBeforeAttach() refuses
		// any other layout before the host sees it.
		if (TinyUSBDevice.allocInterface(GIP_NUM_ITF) != 0)
			return 0;
		memcpy(buf, GIP_FUNC_DESC, len);
		return len;
	}
	bool begin()
	{
		return TinyUSBDevice.addInterface(*this);
	}
};
} // namespace

static Adafruit_USBD_XboxSeries g_xboxSeriesIf;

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

void XboxSeriesController::usbIdentity()
{
	USBDevice.setID(GIP_USB_VID, GIP_USB_PID);
	USBDevice.setVersion(GIP_USB_BCD);
	USBDevice.setDeviceVersion(GIP_USB_BCD_DEVICE);
	USBDevice.setManufacturerDescriptor("Microsoft");
	// the genuine iProduct; Windows names the device from its INF
	USBDevice.setProductDescriptor("Controller");
	// after setup()'s per-mode serial, which this replaces
	static char serial[29];
	gipBuildSerial(serial, g_unit);
	USBDevice.setSerialDescriptor(serial);
	USBDevice.setConfigurationAttribute(0xA0);
	USBDevice.setConfigurationMaxPower(GIP_USB_POWER_MA);
	// Adafruit exposes no class setter; its callback returns the mutable
	// descriptor. Identity is set only while detached.
	tusb_desc_device_t *dev =
		(tusb_desc_device_t *)tud_descriptor_device_cb();
	dev->bDeviceClass = GIP_DEV_CLASS;
	dev->bDeviceSubClass = GIP_DEV_SUBCLASS;
	dev->bDeviceProtocol = GIP_DEV_PROTOCOL;
}

void XboxSeriesController::begin()
{
	gipResetState();
	usbIdentity();
	g_xboxSeriesIf.begin();
	usbTxRegisterDrain(gipTxDrain);
}

void xboxSeriesBootGuard()
{
	uint8_t count = cfgExtRead(CFG_EXT_GIP_BOOTS);
	if (g_usbMode == MODE_XBOX_SERIES && g_persistMode) {
		if (gipGuardBoot(&count)) {
			g_usbMode = MODE_STEAM;
			applyActiveType();
		}
	} else if (count == 0 || count == 0xFF) {
		return;
	} else {
		count = 0;
	}
	cfgExtWrite(CFG_EXT_GIP_BOOTS, count);
	saveCfg();
}

void xboxSeriesCheckBeforeAttach()
{
	if (g_usbMode != MODE_XBOX_SERIES ||
	    gipUsbLayoutOk(tud_descriptor_device_cb(),
			   tud_descriptor_configuration_cb(0),
			   tud_descriptor_bos_cb(),
			   tud_descriptor_string_cb(0xEE, 0x0409)))
		return;
	g_usbMode = MODE_STEAM;
	saveCfg();
	faultDiagArmIntentionalReset();
	NVIC_SystemReset();
}

static void gipGuardTask(unsigned long now)
{
	const bool was = g_gipGuard.healthy;
	switch (gipGuardPoll(&g_gipGuard, tud_mounted() && !tud_suspended(),
			     g_gipProto.poweredOn, now)) {
	case GIP_GUARD_HEALTHY:
		if (!was && g_persistMode) {
			cfgExtWrite(CFG_EXT_GIP_BOOTS, 0);
			saveCfg();
		}
		break;
	case GIP_GUARD_FALLBACK:
		modeSwitchReboot(MODE_STEAM);
		break;
	default:
		break;
	}
}

// Last 0x20 payload staged for the host, so unchanged reports are not
// resent (MS-GIPUSB: input reports go out only when a field changes).
static uint8_t s_lastInput[GIP_MAX_PACKET];
static uint8_t s_lastInputLen;
static uint32_t s_lastInputGen = 0xFFFFFFFFu;

// One GIP input state being put together
struct GipPad {
	uint8_t btn0, btn1;
	bool guide, share, lt, rt;
};

// Configurable button code (panel labels: types.ts, Xbox) -> GIP. Share is
// this controller's own button; 18 is Capture on the other types.
static void gipPress(GipPad *p, uint8_t code)
{
	static const uint8_t b0[4] = { GIP_BTN_A, GIP_BTN_B, GIP_BTN_X,
				       GIP_BTN_Y };
	static const uint8_t b1[4] = { GIP_BTN_LB, GIP_BTN_RB, GIP_BTN_L3,
				       GIP_BTN_R3 };
	if (code >= 1 && code <= 4)
		p->btn0 |= b0[code - 1];
	else if (code >= 5 && code <= 8)
		p->btn1 |= b1[code - 5];
	else if (code == 9)
		p->btn0 |= GIP_BTN_VIEW;
	else if (code == 10)
		p->btn0 |= GIP_BTN_MENU;
	else if (code == 11)
		p->guide = true;
	else if (code >= 12 && code <= 15)
		p->btn1 |= (uint8_t)(GIP_BTN_DUP << (code - 12));
	else if (code == 18)
		p->share = true;
	else if (code == 19)
		p->lt = true;
	else if (code == 20)
		p->rt = true;
}

static void gipBuildAndStageInput(uint8_t slot, uint32_t gen, const uint8_t *r)
{
	if (!g_gipProto.poweredOn)
		return;
	if (s_lastInputGen != gen) {
		s_lastInputGen = gen;
		s_lastInputLen = 0;
	}
	// Steam Controller button -> code; TB_VIEW is the physical Menu / Start
	// side, TB_MENU the View / Back side (triton.h)
	const struct {
		uint32_t tb;
		uint8_t code;
	} map[] = {
		{ TB_A, (uint8_t)(g_abSwap ? 2 : 1) },
		{ TB_B, (uint8_t)(g_abSwap ? 1 : 2) },
		{ TB_X, (uint8_t)(g_abSwap ? 4 : 3) },
		{ TB_Y, (uint8_t)(g_abSwap ? 3 : 4) },
		{ TB_LB, 5 },
		{ TB_RB, 6 },
		{ TB_L3, 7 },
		{ TB_R3, 8 },
		{ TB_MENU, 9 },
		{ TB_VIEW, 10 },
		{ TB_STEAM, 11 },
		{ TB_DUP, 12 },
		{ TB_DDN, 13 },
		{ TB_DLF, 14 },
		{ TB_DRT, 15 },
		{ TB_L2, 19 },
		{ TB_R2, 20 },
		{ TB_L4, g_back[0] },
		{ TB_R4, g_back[1] },
		{ TB_L5, g_back[2] },
		{ TB_R5, g_back[3] },
		{ TB_QAM, g_qamMap },
	};
	const uint32_t b = btnsOf(r);
	GipPad p = {};
	for (const auto &m : map)
		if (b & m.tb)
			gipPress(&p, m.code);

	// Guide button uses dedicated GIP 0x07 system packet on edge
	if (p.guide != g_gipProto.guideState) {
		g_gipProto.guideState = p.guide;
		g_gipProto.guidePending = true;
	}

	const uint16_t lt10 =
		p.lt ? 1023u : (uint16_t)(trigU8(u16off(r, 4)) * 1023u / 255u);
	const uint16_t rt10 =
		p.rt ? 1023u : (uint16_t)(trigU8(u16off(r, 6)) * 1023u / 255u);
	int16_t lx = (int16_t)s16off(r, 8), ly = (int16_t)s16off(r, 10),
		rx = (int16_t)s16off(r, 12), ry = (int16_t)s16off(r, 14);
	padStickBlend(b, (int16_t)s16off(r, 16), (int16_t)s16off(r, 18),
		      (int16_t)s16off(r, 22), (int16_t)s16off(r, 24), &lx, &ly,
		      &rx, &ry);

	const bool resend = g_gipProto.inputResend;
	uint8_t pkt[GIP_MAX_PACKET];
	g_gipProto.nowUs = micros();
	const uint8_t len = gipBuildInputReport(&g_gipProto, pkt, p.btn0,
						p.btn1, lt10, rt10, lx, ly, rx,
						ry, p.share);
	// Byte 2 is the sequence number, which always differs; the clock
	// stamps change every report and are not state
	if (!resend && len == s_lastInputLen &&
	    memcmp(pkt + 3, s_lastInput + 3, 1u + GIP_SERIES_STAMP_AT) == 0)
		return;
	g_gipProto.inputChangeUs = g_gipProto.nowUs;
	gipStampInput(&g_gipProto, pkt);
	memcpy(s_lastInput, pkt, len);
	s_lastInputLen = len;

	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gipGeneration == gen && g_gipUsb.bond == slot) {
		memcpy(g_gipUsb.inTxBuf, pkt, len);
		g_gipUsb.inTxLen = len;
		g_gipUsb.inTxPending = true;
	}
	__set_PRIMASK(pm);
}

void XboxSeriesController::onReport45(int slot, const uint8_t *rep, bool fresh,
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
		gipBuildAndStageInput((uint8_t)slot, gen, rep);
}

void XboxSeriesController::task()
{
	unsigned long now = millis();
	gipDisconnect(now);
	gipGuardTask(now);

	// Stop rumble on any bond that dropped out
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	uint8_t stops = g_gipStopBonds;
	g_gipStopBonds = 0;
	int slot = g_gipUsb.bond;
	__set_PRIMASK(pm);
	for (uint8_t s = 0; s < NSLOT; s++) {
		if (stops & (1u << s))
			hapticSteamRumble(0, 0, s);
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
		g_gipProto.nowUs = micros();
		gipProtoOnRx(&g_gipProto, msg.data, msg.len, now);
	}

	// Stage next pending control packet (ACK / Identify chunk / Guide / Arrival)
	if (!g_gipUsb.ctrlTxPending) {
		uint8_t pkt[GIP_MAX_PACKET];
		g_gipProto.nowUs = micros();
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

	// Advance the four rumble envelopes (LM, RM, LT, RT). The Steam
	// Controller has no trigger motors, so each impulse trigger plays on the
	// grip of its side.
	static unsigned long sentMs;
	uint8_t m[4];
	bool send = gipRumbleTick(&g_gipProto.rumble, now, m);
	const uint8_t left = m[0] > m[2] ? m[0] : m[2];
	const uint8_t right = m[1] > m[3] ? m[1] : m[3];
	send |= (left || right) && now - sentMs >= GIP_RUMBLE_REFRESH_MS;
	if (send && slot >= 0 && gipBondAlive(slot, now)) {
		sentMs = now;
		hapticSteamRumble((uint16_t)(left * 65535u / 100u),
				  (uint16_t)(right * 65535u / 100u),
				  (uint8_t)slot);
	}
}
