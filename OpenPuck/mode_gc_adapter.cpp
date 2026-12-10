// mode_gc_adapter.cpp -- mode 19, the WUP-028 GameCube adapter (gc_adapter_proto.h)
//
// A class driver of its own on IF0 (tried before the core's HID driver,
// usb_app_drivers.cpp): the adapter's HID interface is a vendor byte pipe
// that hosts drive through libusb, so it needs the raw endpoints, its own
// GET_REPORT / SET_REPORT rules and the genuine report descriptor, none of
// which the core's HID class gives.
#include "mode_gc_adapter.h"
#include "gc_adapter_proto.h"
#include "ep0_pack.h"
#include "nintendo_input.h"
#include "bonds.h"
#include "config.h"
#include "haptics.h"
#include "usb_tx.h"
#include "usb_app_drivers.h"
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <string.h>

GcAdapterController g_gcAdapterCtl;

#define GCA_CONN_MS 1200u
// the haptics relay stops a motor 2.5 s after its last refresh
#define GCA_RUMBLE_REFRESH_MS 1000u

struct GcAdapterUsb {
	volatile bool inUse;
	volatile bool outRearm;
	uint8_t itf;
	// usbd task owns the protocol state; the loop reaches it under PRIMASK
	GcAdapterState st;
	// what the loop last published for the four ports
	GcPortData port[GC_ADAPTER_PORTS];
	CFG_TUD_MEM_ALIGN uint8_t
		txBuf[GC_ADAPTER_REPLY_MAX > GC_ADAPTER_IN_SIZE ?
			      GC_ADAPTER_REPLY_MAX :
			      GC_ADAPTER_IN_SIZE];
	CFG_TUD_MEM_ALIGN uint8_t outBuf[64];
	uint8_t ctrlOut[64];
	uint8_t ctrlIn[1];
	uint8_t protocol;
};

static GcAdapterUsb g_gca;
static volatile uint32_t g_gcaGeneration;

static void gcaClear(void)
{
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	g_gcaGeneration++;
	const bool linked[GC_ADAPTER_PORTS] = { g_gca.st.connected[0],
						g_gca.st.connected[1],
						g_gca.st.connected[2],
						g_gca.st.connected[3] };
	uint8_t origin[GC_ADAPTER_PORTS][6];
	memcpy(origin, g_gca.st.origin, sizeof origin);
	GcPortData port[GC_ADAPTER_PORTS];
	memcpy(port, g_gca.port, sizeof port);
	memset(&g_gca, 0, sizeof g_gca);
	gcAdapterReset(&g_gca.st);
	// a bus reset is a port reset for the host, not a controller unplug
	memcpy(g_gca.st.connected, linked, sizeof linked);
	memcpy(g_gca.st.origin, origin, sizeof origin);
	memcpy(g_gca.port, port, sizeof port);
	g_gca.protocol = 1;
	__set_PRIMASK(pm);
}

const uint8_t *gcAdapterFuncDesc(uint16_t *len)
{
	if (len)
		*len = GC_ADAPTER_FUNC_DESC_LEN;
	return GC_ADAPTER_FUNC_DESC;
}

// usbd task: a command from EP 0x02 or a SET_REPORT data stage
static void gcaCommand(const uint8_t *c, uint16_t n)
{
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	gcAdapterCommand(&g_gca.st, c, n);
	__set_PRIMASK(pm);
}

static void gcaRetryOutRearm(void)
{
	if (!g_gca.outRearm || usbd_edpt_busy(0, GC_ADAPTER_EP_OUT) ||
	    !usbd_edpt_claim(0, GC_ADAPTER_EP_OUT))
		return;
	if (usbd_edpt_xfer(0, GC_ADAPTER_EP_OUT, g_gca.outBuf,
			   sizeof g_gca.outBuf))
		g_gca.outRearm = false;
	else
		usbd_edpt_release(0, GC_ADAPTER_EP_OUT);
}

// usbd task (SOF drain): a waiting reply goes first, then input while the
// host has polling on. The IN endpoint is re-armed every time it is free, so
// each host poll finds a report (the real adapter answers every poll).
static void gcaTxDrain(void)
{
	if (!tud_mounted() || !g_gca.inUse)
		return;
	gcaRetryOutRearm();
	if (usbd_edpt_busy(0, GC_ADAPTER_EP_IN))
		return;
	uint8_t n = 0;
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gca.st.replyLen && !g_gca.st.halted) {
		n = g_gca.st.replyLen;
		memcpy(g_gca.txBuf, g_gca.st.reply, n);
		g_gca.st.replyLen = 0;
	} else if (gcAdapterStreaming(&g_gca.st)) {
		gcAdapterBuildInput(&g_gca.st, g_gca.port, g_gca.txBuf);
		n = GC_ADAPTER_IN_SIZE;
	}
	__set_PRIMASK(pm);
	if (!n || !usbd_edpt_claim(0, GC_ADAPTER_EP_IN))
		return;
	if (!usbd_edpt_xfer(0, GC_ADAPTER_EP_IN, g_gca.txBuf, n))
		usbd_edpt_release(0, GC_ADAPTER_EP_IN);
}

static void gcaInit(void)
{
	gcaClear();
}

static bool gcaDeinit(void)
{
	gcaClear();
	return true;
}

static void gcaReset(uint8_t rhport)
{
	(void)rhport;
	gcaClear();
}

static uint16_t gcaOpen(uint8_t rhport, const tusb_desc_interface_t *itf,
			uint16_t maxLen)
{
	// mode 19 only, and only the genuine layout (byte for byte)
	if (g_usbMode != MODE_GC_ADAPTER || !itf || g_gca.inUse ||
	    maxLen < GC_ADAPTER_FUNC_DESC_LEN ||
	    memcmp(itf, GC_ADAPTER_FUNC_DESC, GC_ADAPTER_FUNC_DESC_LEN) != 0)
		return 0;
	const uint8_t *p = (const uint8_t *)itf;
	const tusb_desc_endpoint_t *in = (const tusb_desc_endpoint_t *)(p + 18);
	const tusb_desc_endpoint_t *out =
		(const tusb_desc_endpoint_t *)(p + 25);
	if (!usbd_edpt_open(rhport, in))
		return 0;
	if (!usbd_edpt_open(rhport, out)) {
		usbd_edpt_close(rhport, GC_ADAPTER_EP_IN);
		return 0;
	}
	gcaClear();
	g_gca.itf = itf->bInterfaceNumber;
	g_gca.inUse = true;
	if (!usbd_edpt_xfer(rhport, GC_ADAPTER_EP_OUT, g_gca.outBuf,
			    sizeof g_gca.outBuf))
		g_gca.outRearm = true;
	return GC_ADAPTER_FUNC_DESC_LEN;
}

static bool gcaControl(uint8_t rhport, uint8_t stage,
		       const tusb_control_request_t *req)
{
	if (!req || !g_gca.inUse ||
	    req->bmRequestType_bit.recipient != TUSB_REQ_RCPT_INTERFACE ||
	    tu_u16_low(req->wIndex) != g_gca.itf)
		return false;

	if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
		if (req->bRequest != TUSB_REQ_GET_DESCRIPTOR)
			return false;
		if (stage != CONTROL_STAGE_SETUP)
			return true;
		const uint8_t type = tu_u16_high(req->wValue);
		if (type == HID_DESC_TYPE_REPORT)
			return tud_control_xfer(rhport, req,
						(void *)GC_ADAPTER_REPORT_DESC,
						sizeof GC_ADAPTER_REPORT_DESC);
		if (type == HID_DESC_TYPE_HID)
			return tud_control_xfer(
				rhport, req, (void *)(GC_ADAPTER_FUNC_DESC + 9),
				9);
		return false;
	}
	if (req->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS)
		return false;

	switch (req->bRequest) {
	case HID_REQ_CONTROL_SET_REPORT:
		if (stage == CONTROL_STAGE_SETUP) {
			if (req->wLength > sizeof g_gca.ctrlOut)
				return false;
			return tud_control_xfer(rhport, req, g_gca.ctrlOut,
						req->wLength);
		}
		if (stage == CONTROL_STAGE_DATA) {
			// The report ID is the command byte. A data stage that
			// starts with it is the command as it is; one that does
			// not had it stripped by the host's HID stack, so it is
			// put back.
			const uint8_t id = tu_u16_low(req->wValue);
			uint16_t n = req->wLength;
			if (id && (!n || g_gca.ctrlOut[0] != id)) {
				uint8_t c[sizeof g_gca.ctrlOut + 1];
				c[0] = id;
				memcpy(c + 1, g_gca.ctrlOut, n);
				gcaCommand(c, (uint16_t)(n + 1));
			} else {
				gcaCommand(g_gca.ctrlOut, n);
			}
		}
		return true;
	case HID_REQ_CONTROL_GET_REPORT:
		if (stage != CONTROL_STAGE_SETUP)
			return true;
		// the requested report ID alone
		g_gca.ctrlIn[0] = tu_u16_low(req->wValue);
		return tud_control_xfer(rhport, req, g_gca.ctrlIn, 1);
	case HID_REQ_CONTROL_SET_PROTOCOL:
		if (stage == CONTROL_STAGE_SETUP) {
			g_gca.protocol = (uint8_t)req->wValue;
			return tud_control_status(rhport, req);
		}
		return true;
	case HID_REQ_CONTROL_GET_PROTOCOL:
		if (stage != CONTROL_STAGE_SETUP)
			return true;
		g_gca.ctrlIn[0] = g_gca.protocol;
		return tud_control_xfer(rhport, req, g_gca.ctrlIn, 1);
	case HID_REQ_CONTROL_SET_IDLE:
		if (stage == CONTROL_STAGE_SETUP)
			return tud_control_status(rhport, req);
		return true;
	default:
		return false;
	}
}

static bool gcaXfer(uint8_t rhport, uint8_t ep, xfer_result_t result,
		    uint32_t n)
{
	if (!g_gca.inUse)
		return false;
	if (ep == GC_ADAPTER_EP_IN)
		return true;
	if (ep != GC_ADAPTER_EP_OUT)
		return false;
	if (result == XFER_RESULT_SUCCESS && n)
		gcaCommand(g_gca.outBuf, (uint16_t)n);
	if (!usbd_edpt_xfer(rhport, GC_ADAPTER_EP_OUT, g_gca.outBuf,
			    sizeof g_gca.outBuf))
		g_gca.outRearm = true;
	return true;
}

static const usbd_class_driver_t g_gcaDriver = {
#if CFG_TUSB_DEBUG >= 2
	.name = "GCA",
#endif
	.init = gcaInit,
	.deinit = gcaDeinit,
	.reset = gcaReset,
	.open = gcaOpen,
	.control_xfer_cb = gcaControl,
	.xfer_cb = gcaXfer,
	.sof = nullptr,
};

const usbd_class_driver_t *gcAdapterClassDriver(void)
{
	return &g_gcaDriver;
}

namespace
{
class Adafruit_USBD_GcAdapter : public Adafruit_USBD_Interface {
    public:
	uint16_t getInterfaceDescriptor(uint8_t, uint8_t *buf,
					uint16_t bufsize) override
	{
		if (!buf)
			return GC_ADAPTER_FUNC_DESC_LEN;
		if (bufsize < GC_ADAPTER_FUNC_DESC_LEN)
			return 0;
		// fixed numbers, as on the genuine adapter (interface 0,
		// endpoints 0x81 / 0x02): mode 19 registers nothing else
		if (TinyUSBDevice.allocInterface(1) != 0)
			return 0;
		memcpy(buf, GC_ADAPTER_FUNC_DESC, GC_ADAPTER_FUNC_DESC_LEN);
		return GC_ADAPTER_FUNC_DESC_LEN;
	}
	bool begin()
	{
		return TinyUSBDevice.addInterface(*this);
	}
};
} // namespace

static Adafruit_USBD_GcAdapter g_gcaIf;

void GcAdapterController::usbIdentity()
{
	USBDevice.setID(GC_ADAPTER_VID, GC_ADAPTER_PID);
	USBDevice.setVersion(GC_ADAPTER_BCD_USB);
	USBDevice.setDeviceVersion(GC_ADAPTER_BCD_DEVICE);
	USBDevice.setManufacturerDescriptor(GC_ADAPTER_MANUFACTURER);
	USBDevice.setProductDescriptor(GC_ADAPTER_PRODUCT);
	// every genuine unit carries this serial
	USBDevice.setSerialDescriptor(GC_ADAPTER_SERIAL);
	USBDevice.setConfigurationAttribute(GC_ADAPTER_CFG_ATTR);
	USBDevice.setConfigurationMaxPower(GC_ADAPTER_MAX_POWER_MA);
	// device class 00 (the core's default is the IAD composite EF/02/01)
	// and bMaxPacketSize0 8: the wraps below send EP0 in 8-byte packets
	tusb_desc_device_t *dev =
		(tusb_desc_device_t *)tud_descriptor_device_cb();
	dev->bDeviceClass = 0;
	dev->bDeviceSubClass = 0;
	dev->bDeviceProtocol = 0;
	dev->bMaxPacketSize0 = EP0_PACK_MPS;
}

// ---- EP0 in 8-byte packets (ep0_pack.h) ----
// All three run in the usbd task: TinyUSB starts every EP0 transfer and
// takes every EP0 completion there.
static Ep0Pack s_ep0;

extern "C" bool __real_dcd_edpt_xfer(uint8_t rhport, uint8_t ep, uint8_t *buf,
				     uint16_t len);
extern "C" bool __real_tud_control_xfer(uint8_t rhport,
					const tusb_control_request_t *req,
					void *buf, uint16_t len);

extern "C" bool __wrap_tud_control_xfer(uint8_t rhport,
					const tusb_control_request_t *req,
					void *buf, uint16_t len)
{
	if (g_usbMode == MODE_GC_ADAPTER && req)
		ep0PackBegin(&s_ep0, req->wLength);
	return __real_tud_control_xfer(rhport, req, buf, len);
}

extern "C" bool __wrap_dcd_edpt_xfer(uint8_t rhport, uint8_t ep, uint8_t *buf,
				     uint16_t len)
{
	// a data piece starts with its first packet; status stages and
	// zero-length packets pass as they are
	if (g_usbMode == MODE_GC_ADAPTER && (ep & 0x7Fu) == 0)
		ep0PackXfer(&s_ep0, ep, (ep & 0x80u) != 0, &buf, &len);
	return __real_dcd_edpt_xfer(rhport, ep, buf, len);
}

bool gcAdapterEp0Done(uint8_t rhport, uint8_t ep, uint32_t *length)
{
	if (g_usbMode != MODE_GC_ADAPTER)
		return false;
	uint8_t *buf = nullptr;
	uint16_t len = 0;
	switch (ep0PackDone(&s_ep0, ep, *length, &buf, &len)) {
	case EP0_PACK_ISSUE:
		if (__real_dcd_edpt_xfer(rhport, ep, buf, len))
			return true;
		ep0PackReset(&s_ep0);
		return false; // could not start it: report what moved
	case EP0_PACK_REPORT:
		*length = len;
		return false;
	default:
		return false;
	}
}

void GcAdapterController::begin()
{
	gcaClear();
	usbIdentity();
	g_gcaIf.begin();
	usbTxRegisterDrain(gcaTxDrain);
}

static bool gcaSlotUp(uint8_t s, unsigned long now)
{
	return g_slot[s].used && g_connReplyMs[s] != 0 &&
	       (unsigned long)(now - g_connReplyMs[s]) < GCA_CONN_MS;
}

static GcPortData gcaPortFromSlot(uint8_t s)
{
	const jc2_input_t in = gcInputFromSlot(s);
	GcPortData d;
	memset(&d, 0, sizeof d);
	const uint32_t b = in.buttons;
	if (b & JC2_BTN_A)
		d.b1 |= GC_B1_A;
	if (b & JC2_BTN_B)
		d.b1 |= GC_B1_B;
	if (b & JC2_BTN_X)
		d.b1 |= GC_B1_X;
	if (b & JC2_BTN_Y)
		d.b1 |= GC_B1_Y;
	if (b & JC2_BTN_LEFT)
		d.b1 |= GC_B1_LEFT;
	if (b & JC2_BTN_RIGHT)
		d.b1 |= GC_B1_RIGHT;
	if (b & JC2_BTN_DOWN)
		d.b1 |= GC_B1_DOWN;
	if (b & JC2_BTN_UP)
		d.b1 |= GC_B1_UP;
	if (b & JC2_BTN_PLUS)
		d.b2 |= GC_B2_START;
	if (b & JC2_BTN_ZR)
		d.b2 |= GC_B2_Z;
	if (b & JC2_BTN_R)
		d.b2 |= GC_B2_R;
	if (b & JC2_BTN_L)
		d.b2 |= GC_B2_L;
	d.lx = gcAxis(in.lx);
	d.ly = gcAxis(in.ly);
	d.cx = gcAxis(in.rx);
	d.cy = gcAxis(in.ry);
	d.lt = in.left_trigger;
	d.rt = in.right_trigger;
	return d;
}

void GcAdapterController::task()
{
	static unsigned long s_rumbleMs[GC_ADAPTER_PORTS];
	static bool s_rumbleOn[GC_ADAPTER_PORTS];
	const unsigned long now = millis();

	GcPortData port[GC_ADAPTER_PORTS];
	bool up[GC_ADAPTER_PORTS];
	for (uint8_t p = 0; p < GC_ADAPTER_PORTS; p++) {
		up[p] = p < NSLOT && gcaSlotUp(p, now);
		if (up[p])
			port[p] = gcaPortFromSlot(p);
		else
			memset(&port[p], 0, sizeof port[p]);
	}

	uint8_t motor[GC_ADAPTER_PORTS];
	bool motorNew;
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	for (uint8_t p = 0; p < GC_ADAPTER_PORTS; p++)
		gcAdapterPortLink(&g_gca.st, p, up[p], &port[p]);
	memcpy(g_gca.port, port, sizeof port);
	memcpy(motor, g_gca.st.motor, sizeof motor);
	motorNew = g_gca.st.motorNew;
	g_gca.st.motorNew = false;
	__set_PRIMASK(pm);

	// 0x11: 1 runs a port's motor, 0 / 2 (brake) stops it. A running
	// motor is refreshed so the relay's stuck-rumble stop does not cut it.
	for (uint8_t p = 0; p < GC_ADAPTER_PORTS && p < NSLOT; p++) {
		const bool on = motor[p] == 1 && up[p] && g_rumble;
		const bool refresh = on &&
				     (unsigned long)(now - s_rumbleMs[p]) >=
					     GCA_RUMBLE_REFRESH_MS;
		if (!(motorNew && on != s_rumbleOn[p]) && !refresh)
			continue;
		const uint16_t a = on ? 0xC000u : 0u;
		if (hapticSteamRumble(a, a, p)) {
			s_rumbleOn[p] = on;
			s_rumbleMs[p] = now;
		}
	}
}
