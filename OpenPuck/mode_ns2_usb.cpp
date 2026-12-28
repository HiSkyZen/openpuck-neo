// mode_ns2_usb.cpp -- modes 18 / 26, the Switch 2 Pro Controller 2 and NSO
// GameCube controller on USB (ns2_usb_desc.h, ns2_proto.h).
//
// One class driver of its own for both interfaces (tried before the core's
// HID and vendor drivers, usb_app_drivers.cpp): IF0 is a HID interface whose
// reports the console reads raw, IF1 the bulk command channel. The console
// reads the EP0 identity blocks, then drives the bulk channel; input goes out
// only after 03/0D (ns2Streaming), as on the genuine pads.
//
// The Pro Controller 2 with USB audio on (J2_PRO2_AUDIO) also carries the
// genuine pad's headset function, IF2..IF4 (ns2_usb_desc.h), which this
// driver claims as a whole. Nothing plays: alt 1 of IF3 opens the
// isochronous OUT endpoint and drops what the host sends, alt 1 of IF4 sends
// silence, and the mute / volume controls hold what the host set.
#include "mode_ns2_usb.h"
#include "ns2_wake.h"
#include "ns2_proto.h"
#include "ns2_usb_desc.h"
#include "nintendo_input.h"
#include "bonds.h"
#include "config.h"
#include "gyro_gate.h"
#include "haptics.h"
#include "identity.h"
#include "jc2_motion.h"
#include "jc2_rumble.h"
#include "triton.h"
#include "usb_tx.h"
#include "usb_app_drivers.h"
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <nrf.h>
#include <string.h>

Ns2UsbController g_ns2UsbCtl;

#define NS2U_CONN_MS 1200u
#define NS2U_REPLY_Q 4u
// GameCube rumble is a motor on / off; refresh a running one well inside the
// relay's 2.5 s stuck-rumble stop
#define NS2U_RUMBLE_REFRESH_MS 1000u
// HD Rumble 2 blocks keep coming while a pulse plays (as on Bluetooth)
#define NS2U_HD_IDLE_MS 250u

struct Ns2Reply {
	uint8_t len;
	uint8_t data[NS2_REPLY_MAX];
};

struct Ns2UsbState {
	volatile bool hidOpen;
	volatile bool bulkOpen;
	volatile bool hidOutRearm;
	volatile bool bulkOutRearm;
	uint8_t itfHid, itfBulk;
	// the protocol state: usbd task writes (commands), the loop reads
	Ns2Dev dev;
	// replies waiting for EP 0x82 (usbd task only)
	Ns2Reply q[NS2U_REPLY_Q];
	uint8_t qHead, qCount;
	// the loop's latest input (published under PRIMASK)
	jc2_input_t in;
	uint8_t motion[NS2_MOTION_LEN];
	bool motionValid;
	uint8_t counter;
	uint32_t counter05;
	// rumble mailbox (usbd task -> loop)
	uint8_t rumble[64];
	uint8_t rumbleLen;
	bool rumbleNew;
	CFG_TUD_MEM_ALIGN uint8_t hidIn[64];
	CFG_TUD_MEM_ALIGN uint8_t hidOut[64];
	CFG_TUD_MEM_ALIGN uint8_t bulkIn[NS2_REPLY_MAX];
	CFG_TUD_MEM_ALIGN uint8_t bulkOut[64];
	uint8_t ctrl[64];
	// headset audio (Pro Controller 2, audio on): claimed, alternate
	// settings of IF3 (out) / IF4 (in), feature unit mute / volume
	volatile bool audioOpen;
	volatile uint8_t altOut, altIn;
	uint8_t mute[2];
	int16_t vol[2];
};
// isochronous buffers apart from g_ns2u (cleared on bus reset while a DMA
// transfer may still be running into them)
CFG_TUD_MEM_SECTION static uint32_t s_isoOut32[NS2_USB_ISO_SIZE / 4];
CFG_TUD_MEM_SECTION static uint32_t s_isoIn32[NS2_USB_ISO_SIZE / 4];

static Ns2UsbState g_ns2u;
static uint8_t g_ns2Pad = NS2_PAD_PRO2;
// fixed at begin(): the Pro Controller 2 serves the headset interfaces
static bool g_ns2Audio;
static char g_ns2Serial[16];
static uint8_t g_ns2Addr[6];

static inline bool ns2IsGc(void)
{
	return g_ns2Pad == NS2_PAD_GC;
}

static void ns2uClear(void)
{
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	Ns2Dev dev = g_ns2u.dev;
	memset(&g_ns2u, 0, sizeof g_ns2u);
	// the bond and identity survive a bus reset; the session does not
	g_ns2u.dev = dev;
	ns2SessionReset(&g_ns2u.dev);
	__set_PRIMASK(pm);
}

// ---- usbd task ----

// Command replies start here, on the usbd task, and never wait for loop(): a
// host gives each bulk read 100 ms and pairs replies with its requests by
// order alone (SDL, Steam). loop() can be busy longer than that (the rest of
// setup() after the attach, a flash save), and each reply sent late then
// answers the next request: Steam read the serial block as the C-stick's
// calibration and saw its centre at half scale. usbd is the only task that
// touches the queue and EP 0x82.
static void ns2uReplySend(void)
{
	if (!g_ns2u.bulkOpen || !g_ns2u.qCount ||
	    !usbd_edpt_claim(0, NS2_USB_EP_BULK_IN))
		return;
	const Ns2Reply &r = g_ns2u.q[g_ns2u.qHead];
	const uint8_t n = r.len;
	memcpy(g_ns2u.bulkIn, r.data, n);
	g_ns2u.qHead = (uint8_t)((g_ns2u.qHead + 1) % NS2U_REPLY_Q);
	g_ns2u.qCount--;
	if (!usbd_edpt_xfer(0, NS2_USB_EP_BULK_IN, g_ns2u.bulkIn, n))
		usbd_edpt_release(0, NS2_USB_EP_BULK_IN);
}

static void ns2uCommand(const uint8_t *c, uint16_t n)
{
	Ns2Reply r;
	r.len = (uint8_t)ns2HandleCmd(&g_ns2u.dev, c, n, r.data);
	if (!r.len)
		return;
	if (g_ns2u.qCount < NS2U_REPLY_Q) {
		g_ns2u.q[(g_ns2u.qHead + g_ns2u.qCount) % NS2U_REPLY_Q] = r;
		g_ns2u.qCount++;
	}
	ns2uReplySend();
}

static void ns2uRumble(const uint8_t *d, uint16_t n)
{
	if (!n || n > sizeof g_ns2u.rumble)
		return;
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	memcpy(g_ns2u.rumble, d, n);
	g_ns2u.rumbleLen = (uint8_t)n;
	g_ns2u.rumbleNew = true;
	__set_PRIMASK(pm);
}

static void ns2uRearm(uint8_t ep, uint8_t *buf, uint16_t n,
		      volatile bool *pending)
{
	if (!*pending || usbd_edpt_busy(0, ep) || !usbd_edpt_claim(0, ep))
		return;
	if (usbd_edpt_xfer(0, ep, buf, n))
		*pending = false;
	else
		usbd_edpt_release(0, ep);
}

static void ns2uTxDrain(void)
{
	if (!tud_mounted())
		return;
	if (g_ns2u.hidOpen)
		ns2uRearm(NS2_USB_EP_HID_OUT, g_ns2u.hidOut,
			  sizeof g_ns2u.hidOut, &g_ns2u.hidOutRearm);
	if (g_ns2u.bulkOpen)
		ns2uRearm(NS2_USB_EP_BULK_OUT, g_ns2u.bulkOut,
			  sizeof g_ns2u.bulkOut, &g_ns2u.bulkOutRearm);
	// input: one report per host poll of EP 0x81 (4 ms), only once the
	// console started reports (03/0D)
	if (!g_ns2u.hidOpen || !ns2Streaming(&g_ns2u.dev) ||
	    usbd_edpt_busy(0, NS2_USB_EP_HID_IN) ||
	    !usbd_edpt_claim(0, NS2_USB_EP_HID_IN))
		return;
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	const uint8_t id = ns2ReportId(&g_ns2u.dev);
	g_ns2u.hidIn[0] = id;
	if (id == 0x05)
		ns2BuildCommonReport(&g_ns2u.dev, g_ns2u.counter05++,
				     &g_ns2u.in, g_ns2u.hidIn + 1);
	else
		ns2BuildPadReport(&g_ns2u.dev, g_ns2u.counter++, &g_ns2u.in,
				  g_ns2u.motionValid ? g_ns2u.motion : nullptr,
				  g_ns2u.hidIn + 1);
	__set_PRIMASK(pm);
	if (!usbd_edpt_xfer(0, NS2_USB_EP_HID_IN, g_ns2u.hidIn, 64))
		usbd_edpt_release(0, NS2_USB_EP_HID_IN);
}

static void ns2uInit(void)
{
	ns2uClear();
}

static bool ns2uDeinit(void)
{
	ns2uClear();
	return true;
}

static void ns2uReset(uint8_t rhport)
{
	(void)rhport;
	ns2uClear();
}

static bool ns2uOpenEp(uint8_t rhport, const uint8_t *ep)
{
	return usbd_edpt_open(rhport, (const tusb_desc_endpoint_t *)ep);
}

static uint16_t ns2uOpen(uint8_t rhport, const tusb_desc_interface_t *itf,
			 uint16_t maxLen)
{
	if (!modeIsNs2Usb(g_usbMode) || !itf)
		return 0;
	const uint8_t *p = (const uint8_t *)itf;
	if (!g_ns2u.hidOpen && maxLen >= NS2_USB_IF0_LEN &&
	    memcmp(p, NS2_USB_FUNC_DESC + NS2_USB_IF0_OFF, NS2_USB_IF0_LEN) ==
		    0) {
		if (!ns2uOpenEp(rhport, p + 18))
			return 0;
		if (!ns2uOpenEp(rhport, p + 25)) {
			usbd_edpt_close(rhport, NS2_USB_EP_HID_IN);
			return 0;
		}
		g_ns2u.itfHid = itf->bInterfaceNumber;
		g_ns2u.hidOpen = true;
		if (!usbd_edpt_xfer(rhport, NS2_USB_EP_HID_OUT, g_ns2u.hidOut,
				    sizeof g_ns2u.hidOut))
			g_ns2u.hidOutRearm = true;
		return NS2_USB_IF0_LEN;
	}
	if (g_ns2Audio && !g_ns2u.audioOpen && maxLen >= NS2_USB_AUDIO_AC_ALL &&
	    memcmp(p, NS2_USB_AUDIO_DESC + NS2_USB_AUDIO_AC_OFF,
		   NS2_USB_AUDIO_AC_ALL) == 0) {
		// the IAD binds IF2..IF4 to this driver: claim all three
		if (!ns2uOpenEp(rhport,
				NS2_USB_AUDIO_DESC + NS2_USB_AUDIO_EP_OUT_OFF))
			return 0;
		if (!ns2uOpenEp(rhport,
				NS2_USB_AUDIO_DESC + NS2_USB_AUDIO_EP_IN_OFF)) {
			usbd_edpt_close(rhport, NS2_USB_EP_ISO_OUT);
			return 0;
		}
		g_ns2u.audioOpen = true;
		return NS2_USB_AUDIO_AC_ALL;
	}
	if (!g_ns2u.bulkOpen && maxLen >= NS2_USB_IF1_LEN &&
	    memcmp(p, NS2_USB_FUNC_DESC + NS2_USB_IF1_OFF, NS2_USB_IF1_LEN) ==
		    0) {
		if (!ns2uOpenEp(rhport, p + 9))
			return 0;
		if (!ns2uOpenEp(rhport, p + 16)) {
			usbd_edpt_close(rhport, NS2_USB_EP_BULK_OUT);
			return 0;
		}
		g_ns2u.itfBulk = itf->bInterfaceNumber;
		g_ns2u.bulkOpen = true;
		if (!usbd_edpt_xfer(rhport, NS2_USB_EP_BULK_OUT, g_ns2u.bulkOut,
				    sizeof g_ns2u.bulkOut))
			g_ns2u.bulkOutRearm = true;
		return NS2_USB_IF1_LEN;
	}
	return 0;
}

// IF2..IF4: SET / GET_INTERFACE on the streaming interfaces, the feature
// units' mute and volume. The genuine pad's volume ranges are not captured:
// these are the DualSense's (mode_ps5_audio.cpp), speaker -100..0 dB in 1 dB
// steps, mic 0..+48 dB.
static bool ns2uAudioControl(uint8_t rhport, uint8_t stage,
			     const tusb_control_request_t *req)
{
	const uint8_t itf = tu_u16_low(req->wIndex);
	if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
		if (itf != NS2_USB_ITF_AS_OUT && itf != NS2_USB_ITF_AS_IN)
			return false;
		volatile uint8_t *alt = itf == NS2_USB_ITF_AS_OUT ?
						&g_ns2u.altOut :
						&g_ns2u.altIn;
		if (req->bRequest == TUSB_REQ_GET_INTERFACE) {
			if (stage != CONTROL_STAGE_SETUP)
				return true;
			static uint8_t s_alt;
			s_alt = *alt;
			return tud_control_xfer(rhport, req, &s_alt, 1);
		}
		if (req->bRequest != TUSB_REQ_SET_INTERFACE)
			return false;
		const uint8_t a = tu_u16_low(req->wValue);
		if (a > 1)
			return false; // no such alternate setting: stall
		if (stage != CONTROL_STAGE_SETUP)
			return true;
		*alt = a;
		if (a == 1) {
			const uint8_t ep = itf == NS2_USB_ITF_AS_OUT ?
						   NS2_USB_EP_ISO_OUT :
						   NS2_USB_EP_ISO_IN;
			uint8_t *buf = itf == NS2_USB_ITF_AS_OUT ?
					       (uint8_t *)s_isoOut32 :
					       (uint8_t *)s_isoIn32;
			if (itf == NS2_USB_ITF_AS_IN)
				memset(s_isoIn32, 0, sizeof s_isoIn32);
			if (!usbd_edpt_busy(rhport, ep))
				usbd_edpt_xfer(rhport, ep, buf,
					       NS2_USB_ISO_SIZE);
		}
		return tud_control_status(rhport, req);
	}
	if (req->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS ||
	    itf != NS2_USB_ITF_AC)
		return false;
	const uint8_t unit = tu_u16_high(req->wIndex);
	if (unit != NS2_USB_FU_OUT && unit != NS2_USB_FU_IN)
		return false;
	const uint8_t u = unit == NS2_USB_FU_IN ? 1 : 0;
	const uint8_t cs = tu_u16_high(req->wValue);
	static const int16_t s_range[2][3] = {
		{ -100 * 256, 0, 256 }, // headphones: min, max, res
		{ 0, 48 * 256, 121 }, // mic
	};
	if (stage != CONTROL_STAGE_SETUP)
		return true;
	if (cs == 0x01) // mute: SET_CUR / GET_CUR
		return (req->bRequest == 0x01 || req->bRequest == 0x81) &&
		       tud_control_xfer(rhport, req, &g_ns2u.mute[u], 1);
	if (cs != 0x02)
		return false;
	switch (req->bRequest) {
	case 0x01: // SET_CUR
	case 0x81: // GET_CUR
		return tud_control_xfer(rhport, req, &g_ns2u.vol[u], 2);
	case 0x82: // GET_MIN
	case 0x83: // GET_MAX
	case 0x84: // GET_RES
		return tud_control_xfer(
			rhport, req, (void *)&s_range[u][req->bRequest - 0x82],
			2);
	default:
		return false;
	}
}

static bool ns2uControl(uint8_t rhport, uint8_t stage,
			const tusb_control_request_t *req)
{
	if (req && g_ns2u.audioOpen &&
	    req->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE &&
	    tu_u16_low(req->wIndex) >= NS2_USB_ITF_AC &&
	    tu_u16_low(req->wIndex) <= NS2_USB_ITF_AS_IN)
		return ns2uAudioControl(rhport, stage, req);
	if (!req ||
	    req->bmRequestType_bit.recipient != TUSB_REQ_RCPT_INTERFACE ||
	    !g_ns2u.hidOpen || tu_u16_low(req->wIndex) != g_ns2u.itfHid)
		return false;
	if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
		if (req->bRequest != TUSB_REQ_GET_DESCRIPTOR)
			return false;
		if (stage != CONTROL_STAGE_SETUP)
			return true;
		const uint8_t type = tu_u16_high(req->wValue);
		if (type == HID_DESC_TYPE_REPORT)
			return tud_control_xfer(
				rhport, req,
				(void *)ns2UsbReportDesc(ns2IsGc()), 97);
		if (type == HID_DESC_TYPE_HID)
			return tud_control_xfer(
				rhport, req,
				(void *)(NS2_USB_FUNC_DESC + NS2_USB_HID_OFF),
				9);
		return false;
	}
	if (req->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS)
		return false;
	switch (req->bRequest) {
	case HID_REQ_CONTROL_SET_REPORT:
		if (stage == CONTROL_STAGE_SETUP) {
			if (req->wLength > sizeof g_ns2u.ctrl)
				return false;
			return tud_control_xfer(rhport, req, g_ns2u.ctrl,
						req->wLength);
		}
		if (stage == CONTROL_STAGE_DATA) {
			// an output report by control: same as on EP 0x01,
			// report ID first
			uint8_t r[sizeof g_ns2u.ctrl + 1];
			uint16_t n = req->wLength;
			const uint8_t id = tu_u16_low(req->wValue);
			if (id && (!n || g_ns2u.ctrl[0] != id)) {
				r[0] = id;
				memcpy(r + 1, g_ns2u.ctrl, n);
				n++;
			} else {
				memcpy(r, g_ns2u.ctrl, n);
			}
			ns2uRumble(r, n);
		}
		return true;
	case HID_REQ_CONTROL_GET_REPORT:
		if (stage != CONTROL_STAGE_SETUP)
			return true;
		memset(g_ns2u.ctrl, 0, sizeof g_ns2u.ctrl);
		g_ns2u.ctrl[0] = tu_u16_low(req->wValue);
		return tud_control_xfer(rhport, req, g_ns2u.ctrl,
					req->wLength < 64 ? req->wLength : 64);
	case HID_REQ_CONTROL_SET_IDLE:
	case HID_REQ_CONTROL_SET_PROTOCOL:
		if (stage == CONTROL_STAGE_SETUP)
			return tud_control_status(rhport, req);
		return true;
	default:
		return false;
	}
}

static bool ns2uXfer(uint8_t rhport, uint8_t ep, xfer_result_t result,
		     uint32_t n)
{
	if (ep == NS2_USB_EP_HID_IN || ep == NS2_USB_EP_BULK_IN) {
		if (ep == NS2_USB_EP_BULK_IN)
			ns2uReplySend(); // the next one waiting, if any
		return g_ns2u.hidOpen || g_ns2u.bulkOpen;
	}
	// headset audio: drop what plays, send silence, while alt 1 holds
	if (ep == NS2_USB_EP_ISO_OUT && g_ns2u.audioOpen) {
		if (g_ns2u.altOut == 1)
			usbd_edpt_xfer(rhport, ep, (uint8_t *)s_isoOut32,
				       NS2_USB_ISO_SIZE);
		return true;
	}
	if (ep == NS2_USB_EP_ISO_IN && g_ns2u.audioOpen) {
		if (g_ns2u.altIn == 1)
			usbd_edpt_xfer(rhport, ep, (uint8_t *)s_isoIn32,
				       NS2_USB_ISO_SIZE);
		return true;
	}
	if (ep == NS2_USB_EP_HID_OUT && g_ns2u.hidOpen) {
		if (result == XFER_RESULT_SUCCESS)
			ns2uRumble(g_ns2u.hidOut, (uint16_t)n);
		if (!usbd_edpt_xfer(rhport, ep, g_ns2u.hidOut,
				    sizeof g_ns2u.hidOut))
			g_ns2u.hidOutRearm = true;
		return true;
	}
	if (ep == NS2_USB_EP_BULK_OUT && g_ns2u.bulkOpen) {
		if (result == XFER_RESULT_SUCCESS && n)
			ns2uCommand(g_ns2u.bulkOut, (uint16_t)n);
		if (!usbd_edpt_xfer(rhport, ep, g_ns2u.bulkOut,
				    sizeof g_ns2u.bulkOut))
			g_ns2u.bulkOutRearm = true;
		return true;
	}
	return false;
}

static const usbd_class_driver_t g_ns2uDriver = {
#if CFG_TUSB_DEBUG >= 2
	.name = "NS2",
#endif
	.init = ns2uInit,
	.deinit = ns2uDeinit,
	.reset = ns2uReset,
	.open = ns2uOpen,
	.control_xfer_cb = ns2uControl,
	.xfer_cb = ns2uXfer,
	.sof = nullptr,
};

const usbd_class_driver_t *ns2UsbClassDriver(void)
{
	return &g_ns2uDriver;
}

// EP0 vendor requests (every recipient reaches tud_vendor_control_xfer_cb):
// the console's identity reads (C0 03 / C0 02, 40 04 before the bulk channel)
// and Windows' MS OS 1.0 descriptors (C0 01 wIndex 4, C1 01 wIndex 5)
bool ns2UsbVendorControlXfer(uint8_t rhport, uint8_t stage,
			     const tusb_control_request_t *req)
{
	static uint8_t s_buf[64];
	if (!modeIsNs2Usb(g_usbMode) || !req ||
	    req->bmRequestType_bit.type != TUSB_REQ_TYPE_VENDOR)
		return false;
	const bool in = req->bmRequestType_bit.direction == TUSB_DIR_IN;
	const void *data = nullptr;
	uint16_t len = 0;
	if (in && req->bRequest == NS2_MSOS1_VENDOR && req->wIndex == 4) {
		data = NS2_MS_OS_10_COMPAT;
		len = sizeof NS2_MS_OS_10_COMPAT;
	} else if (in && req->bRequest == NS2_MSOS1_VENDOR &&
		   req->wIndex == 5) {
		data = NS2_MS_OS_10_PROPS;
		len = sizeof NS2_MS_OS_10_PROPS;
	} else if (in && req->bRequest == 0x03) {
		ns2Ep0Identity(&g_ns2u.dev, s_buf);
		data = s_buf;
		len = 64;
	} else if (in && req->bRequest == 0x02) {
		ns2Ep0Info(&g_ns2u.dev, s_buf);
		data = s_buf;
		len = 16;
	} else if (!in && req->bRequest == 0x04 && req->wLength == 0) {
		if (stage == CONTROL_STAGE_SETUP)
			return tud_control_status(rhport, req);
		return true;
	} else {
		return false;
	}
	if (stage != CONTROL_STAGE_SETUP)
		return true;
	if (len > req->wLength)
		len = req->wLength;
	return tud_control_xfer(rhport, req, (void *)data, len);
}

namespace
{
class Adafruit_USBD_Ns2 : public Adafruit_USBD_Interface {
    public:
	uint16_t getInterfaceDescriptor(uint8_t, uint8_t *buf,
					uint16_t bufsize) override
	{
		const uint16_t len = NS2_USB_FUNC_DESC_LEN +
				     (g_ns2Audio ? NS2_USB_AUDIO_DESC_LEN : 0u);
		if (!buf)
			return len;
		if (bufsize < len)
			return 0;
		// fixed numbers, as on the genuine pad: modes 18 / 26
		// register nothing else, and usbDescGuardBeforeAttach
		// refuses any other layout
		if (TinyUSBDevice.allocInterface(g_ns2Audio ?
							 NS2_USB_NUM_ITF_AUDIO :
							 NS2_USB_NUM_ITF) != 0)
			return 0;
		memcpy(buf, NS2_USB_FUNC_DESC, NS2_USB_FUNC_DESC_LEN);
		if (g_ns2Audio)
			memcpy(buf + NS2_USB_FUNC_DESC_LEN, NS2_USB_AUDIO_DESC,
			       NS2_USB_AUDIO_DESC_LEN);
		return len;
	}
	bool begin()
	{
		return TinyUSBDevice.addInterface(*this);
	}
};
} // namespace

static Adafruit_USBD_Ns2 g_ns2If;

// This unit's identity: a serial in the genuine form ("HEW1" / "HHW5" + ten
// digits) and a static random Bluetooth address, both from the chip's
// device ID, so every puck has its own and none is a reference unit's.
static void ns2MakeIdentity(void)
{
	const uint32_t id0 = NRF_FICR->DEVICEID[0], id1 = NRF_FICR->DEVICEID[1];
	memset(g_ns2Serial, 0, sizeof g_ns2Serial);
	memcpy(g_ns2Serial, ns2IsGc() ? "HHW5" : "HEW1", 4);
	uint64_t v = ((uint64_t)id1 << 32) | id0;
	for (int i = 13; i >= 4; i--) {
		g_ns2Serial[i] = (char)('0' + v % 10u);
		v /= 10u;
	}
	g_ns2Addr[0] = (uint8_t)id0;
	g_ns2Addr[1] = (uint8_t)(id0 >> 8);
	g_ns2Addr[2] = (uint8_t)(id0 >> 16);
	g_ns2Addr[3] = (uint8_t)(id0 >> 24);
	g_ns2Addr[4] = (uint8_t)id1 ^ (ns2IsGc() ? 0x5A : 0xA5);
	g_ns2Addr[5] = (uint8_t)((id1 >> 8) | 0xC0); // static random
}

void Ns2UsbController::usbIdentity()
{
	const bool gc = g_usbMode == MODE_NSO_GC_USB;
	USBDevice.setID(NS2_VID, ns2UsbPid(gc));
	USBDevice.setVersion(NS2_USB_BCD_USB);
	USBDevice.setDeviceVersion(ns2UsbBcdDevice(gc, g_ns2Audio));
	USBDevice.setManufacturerDescriptor(NS2_USB_MANUFACTURER);
	USBDevice.setProductDescriptor(gc ? NS2_USB_PRODUCT_GC :
					    NS2_USB_PRODUCT_PRO2);
	USBDevice.setSerialDescriptor(NS2_USB_SERIAL);
	USBDevice.setConfigurationAttribute(NS2_USB_CFG_ATTR);
	USBDevice.setConfigurationMaxPower(NS2_USB_MAX_POWER_MA);
	tusb_desc_device_t *dev =
		(tusb_desc_device_t *)tud_descriptor_device_cb();
	dev->bDeviceClass = NS2_USB_DEV_CLASS;
	dev->bDeviceSubClass = NS2_USB_DEV_SUBCLASS;
	dev->bDeviceProtocol = NS2_USB_DEV_PROTOCOL;
}

void nintendoUsbConfigAttributes(uint8_t mode)
{
	if (modeIsNs2Usb(mode)) {
		USBDevice.setConfigurationAttribute(NS2_USB_CFG_ATTR);
		USBDevice.setConfigurationMaxPower(NS2_USB_MAX_POWER_MA);
		// iConfiguration 4 ("Config_0"): the core writes 0 there
		uint8_t *cfg = (uint8_t *)tud_descriptor_configuration_cb(0);
		if (cfg)
			cfg[6] = NS2_USB_STR_CONFIG;
	} else if (mode == MODE_GC_ADAPTER) {
		// gc_adapter_proto.h: 0xE0 (remote wakeup), 500 mA
		USBDevice.setConfigurationAttribute(0xE0);
		USBDevice.setConfigurationMaxPower(500);
	}
}

void Ns2UsbController::begin()
{
	g_ns2Pad = g_usbMode == MODE_NSO_GC_USB ? NS2_PAD_GC : NS2_PAD_PRO2;
	g_ns2Audio = ns2UsbAudio(ns2IsGc(), g_jc2Set[J2_PRO2_AUDIO] != 0);
	ns2MakeIdentity();
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	ns2Init(&g_ns2u.dev, g_ns2Pad, NS2_TRANSPORT_USB, g_ns2Serial,
		g_ns2Addr);
	__set_PRIMASK(pm);
	ns2uClear();
	usbIdentity();
	g_ns2If.begin();
	usbTxRegisterDrain(ns2uTxDrain);
}

// ---- loop ----

static int8_t s_bond = -1;
static Jc2Motion s_motion;
static uint32_t s_motionUs;
static uint16_t s_motionIdx;

static bool ns2uSlotUp(int s, unsigned long now)
{
	return s >= 0 && s < NSLOT && g_slot[s].used && g_connReplyMs[s] != 0 &&
	       (unsigned long)(now - g_connReplyMs[s]) < NS2U_CONN_MS;
}

static void ns2uUpdateBond(unsigned long now)
{
	if (ns2uSlotUp(s_bond, now))
		return;
	s_bond = -1;
	for (int s = 0; s < NSLOT; s++)
		if (ns2uSlotUp(s, now)) {
			s_bond = (int8_t)s;
			jc2MotionReset(&s_motion);
			s_motionUs = 0;
			break;
		}
}

// the 30-byte motion block of 0x09 / 0x0A: 12-bit sample index, the ticks
// (1.25 ms) since the last sample, type 0x0C, then the Joy-Con 2 / Pro
// Controller 2 orientation + accel block (jc2_motion.h)
static bool ns2uMotion(uint8_t slot, uint8_t out[NS2_MOTION_LEN])
{
	const PuckInput &in = g_in[slot];
	if (!in.ax && !in.ay && !in.az)
		return false;
	const uint32_t now = (uint32_t)micros();
	const GyroRates gr = gyroSlotRates(slot);
	const int16_t gyr[3] = { gr.gx, gr.gy, gr.gz };
	const int16_t acc[3] = { in.ax, in.ay, in.az };
	const bool lock[JC2_MOTION_SIDES] = { false, false };
	jc2MotionStep(&s_motion, gyr, lock, now);
	uint32_t ticks = s_motionUs ? (now - s_motionUs) / 1250u : 1u;
	if (ticks < 1u)
		ticks = 1u;
	if (ticks > 6u)
		ticks = 6u;
	s_motionUs = now;
	s_motionIdx = (uint16_t)((s_motionIdx + ticks) & 0x0FFFu);
	out[0] = (uint8_t)s_motionIdx;
	out[1] = (uint8_t)(((s_motionIdx >> 8) & 0x0Fu) |
			   ((ticks & 0x0Fu) << 4));
	out[2] = (uint8_t)(ticks >> 4);
	out[3] = 0x0C;
	jc2MotionEncode(&s_motion, JC2_MOTION_RIGHT, acc, out + 4);
	return true;
}

static void ns2uRumbleTask(unsigned long now)
{
	static bool s_on;
	static unsigned long s_onMs, s_hdMs;
	static Jc2RumbleBands s_hd[2];
	uint8_t d[64];
	uint8_t n = 0;
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_ns2u.rumbleNew) {
		n = g_ns2u.rumbleLen;
		memcpy(d, g_ns2u.rumble, n);
		g_ns2u.rumbleNew = false;
	}
	__set_PRIMASK(pm);
	if (s_bond < 0 || !g_rumble)
		return;
	const uint8_t slot = (uint8_t)s_bond;

	if (ns2IsGc()) {
		const int r = n ? ns2GcRumble(d, n) : -1;
		const bool on = r < 0 ? s_on : r == 1;
		if (on == s_on &&
		    !(on && now - s_onMs >= NS2U_RUMBLE_REFRESH_MS))
			return;
		if (on && s_on)
			hapticRumbleResend(slot);
		const uint16_t a = on ? 0xC000u : 0u;
		if (hapticSteamRumble(a, a, slot)) {
			s_on = on;
			s_onMs = now;
		}
		return;
	}

	const uint8_t *l, *r;
	bool fresh = false;
	if (n && ns2Pro2RumbleBlocks(d, n, &l, &r)) {
		Jc2RumbleBands bl, br;
		if (jc2RumbleDecode(l, 16, &bl) &&
		    jc2RumbleDecode(r, 16, &br)) {
			s_hd[0] = bl;
			s_hd[1] = br;
			s_hdMs = now;
			fresh = true;
		}
	} else if (s_hdMs && now - s_hdMs > NS2U_HD_IDLE_MS) {
		memset(s_hd, 0, sizeof s_hd);
		s_hdMs = 0;
		fresh = true;
	}
	if (!fresh)
		return;
	const Jc2RumbleBands &L = s_hd[0], &R = s_hd[1];
	if (g_rumbleStyle == RUMBLE_STYLE_HD) {
		hapticSwitchPitch(slot, L.lowAmp, L.highAmp, R.lowAmp,
				  R.highAmp, L.lowHz ? L.lowHz : 160,
				  L.highHz ? L.highHz : 320,
				  R.lowHz ? R.lowHz : 160,
				  R.highHz ? R.highHz : 320);
		return;
	}
	const uint16_t left = L.lowAmp > L.highAmp ? L.lowAmp : L.highAmp;
	const uint16_t right = R.lowAmp > R.highAmp ? R.lowAmp : R.highAmp;
	hapticSteamRumble(left, right, slot);
}

bool Ns2UsbController::pollRadioCoex()
{
	return ns2WakeUsbTask(millis());
}

void Ns2UsbController::task()
{
	const unsigned long now = millis();
	ns2uUpdateBond(now);

	jc2_input_t in;
	memset(&in, 0, sizeof in);
	uint8_t motion[NS2_MOTION_LEN];
	bool motionValid = false;
	if (s_bond >= 0) {
		const uint8_t slot = (uint8_t)s_bond;
		in = ns2IsGc() ? gcInputFromSlot(slot) :
				 ns2Pro2InputFromSlot(slot);
		motionValid = ns2uMotion(slot, motion);
	}
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	g_ns2u.in = in;
	if (motionValid)
		memcpy(g_ns2u.motion, motion, sizeof motion);
	g_ns2u.motionValid = motionValid;
	g_ns2u.dev.ledsNew = false;
	__set_PRIMASK(pm);

	ns2uRumbleTask(now);
}
