// mode_xbox_gip.cpp -- Xbox Series X (045E:0B12) and Elite Series 2 (045E:0B00)
// MS-GIPUSB personality, enumerating as the genuine wired pad (gip_usb_desc.h)
#include "mode_xbox_gip.h"
#include "gip_proto.h"
#include "gip_usb_desc.h"
#include "triton.h"
#include "gamepad_util.h"
#include "config.h"
#include "haptics.h"
#include "bonds.h"
#include "identity.h"
#include "host_detect.h"
#include "usb_tx.h"
#include "usb_app_drivers.h"
#include "settings_journal.h"
#include "storage.h"
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <string.h>

XboxGipController g_xboxGipCtl;

#define GIP_CONN_MS 1200u
#define GIP_RX_QLEN 8u

// No GIP mode serves a BOS or an MS OS 2.0 set: a genuine pad has neither, and
// the build that did (1209:4F58, XGIP10 in an MS OS 2.0 function subset) let
// usbccgp split IF0 off; dc1-controller starting on that child PDO bugchecked
// Windows.
extern "C" uint8_t const *__real_tud_descriptor_bos_cb(void);
extern "C" uint8_t const *__wrap_tud_descriptor_bos_cb(void)
{
	if (modeIsXboxGip(g_usbMode))
		return nullptr;
	return __real_tud_descriptor_bos_cb();
}

const uint8_t *xboxGipMsos1Compat(uint16_t *len)
{
	if (len)
		*len = sizeof(GIP_MS_OS_10_COMPAT);
	return GIP_MS_OS_10_COMPAT;
}

bool xboxGipVendorControlXfer(uint8_t rhport, uint8_t stage,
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
// Owned by the loop task alone (gipSyncSession)
static GipProto g_gipProto;
// Elite 2 profiles as the Accessories app last committed them
static Elite2Store s_e2;
static_assert(sizeof(Elite2Store) <= SJ_CAP_ELITE2,
	      "elite2.bin outgrew its journal slot");
static bool s_e2Loaded;
static unsigned long s_e2SaveAtMs;
#define E2_FILE "/elite2.bin"
#define E2_SAVE_DELAY_MS 2000u
static volatile uint32_t g_gipGeneration;
static volatile uint8_t g_gipStopBonds;

static void gipResetState(void)
{
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gipUsb.inUse && g_gipUsb.bond >= 0)
		g_gipStopBonds |= (uint8_t)(1u << g_gipUsb.bond);
	g_gipGeneration++;
	memset(&g_gipUsb, 0, sizeof(g_gipUsb));
	g_gipUsb.bond = -1;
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
	    itf->bInterfaceProtocol != 0xD0 || itf->bAlternateSetting != 0 ||
	    itf->bInterfaceNumber >= gipNumItf(modeIsXboxGipSingle(g_usbMode)))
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
	if (itf >= gipNumItf(modeIsXboxGipSingle(g_usbMode)))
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
	return xboxGipVendorControlXfer(rhport, stage, request);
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
		const bool single = modeIsXboxGipSingle(g_usbMode);
		const uint16_t len = gipFuncDescLen(single);
		if (!buf)
			return len;
		if (bufsize < len)
			return 0;
		// Fixed numbers, as on the genuine pad: a GIP mode registers
		// nothing else (OpenPuck.ino), and usbDescGuardBeforeAttach
		// refuses any other layout before the host sees it.
		if (TinyUSBDevice.allocInterface(gipNumItf(single)) != 0)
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

// Last 0x20 payload staged for the host, so unchanged reports are not
// resent (MS-GIPUSB: input reports go out only when a field changes).
static uint8_t s_lastInput[GIP_MAX_PACKET];
static uint8_t s_lastInputLen;
static uint8_t s_lastElitePaddles = 0xFF;

// The USB session g_gipProto belongs to
static uint32_t s_sessionGen;

// A bus reset arrives on the usbd task, possibly in the middle of a protocol
// step, so it only bumps the generation; the loop starts the protocol over
// here. Whatever the loop then stages is checked against the returned value.
static uint32_t gipSyncSession(void)
{
	const uint32_t gen = g_gipGeneration;
	if (s_sessionGen == gen)
		return gen;
	const bool elite2 = modeIsXboxElite2(g_usbMode);
	// a commit the host already got its answer for is still saved
	const bool persist = g_gipProto.e2PersistReq;
	uint8_t addr[6];
	// a deterministic device ID from g_unit (gip_proto.h)
	gipDeriveId(g_unit, addr);
	gipProtoInit(&g_gipProto, addr, 0x045Eu, elite2 ? 0x0B00u : 0x0B12u,
		     elite2);
	g_gipProto.e2 = elite2 ? &s_e2 : nullptr;
	g_gipProto.e2PersistReq = persist;
	gipSerialDigits(g_gipProto.serial, g_unit, g_usbMode);
	// MS-GIPUSB 5.1: a PC controller opts out of the USB security
	// exchange, which the puck cannot complete (no security chip)
	gipProtoSetAuthOptOut(&g_gipProto, true);
	s_lastInputLen = 0;
	s_lastElitePaddles = 0xFF;
	s_sessionGen = gen;
	return gen;
}

static bool gipRxPop(uint32_t gen, GipRxMsg *msg)
{
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	const uint8_t t = g_gipUsb.rxTail;
	const bool have = gen == g_gipGeneration && t != g_gipUsb.rxHead;
	if (have) {
		*msg = g_gipUsb.rxQ[t];
		g_gipUsb.rxTail = (uint8_t)((t + 1u) % GIP_RX_QLEN);
	}
	__set_PRIMASK(pm);
	return have;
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
	const bool lost = slot >= 0 && !gipBondAlive(slot, now);
	if (lost) {
		g_gipStopBonds |= (uint8_t)(1u << slot);
		g_gipUsb.bond = -1;
		g_gipUsb.inTxPending = false;
	}
	__set_PRIMASK(pm);
	// rf_link's own neutral report comes too late for a slot that is no
	// longer selected
	if (lost)
		gipProtoReleaseInput(&g_gipProto);
}

void XboxGipController::usbIdentity()
{
	const bool elite2 = modeIsXboxElite2(g_usbMode);
	USBDevice.setID(0x045E, gipUsbPid(elite2));
	USBDevice.setVersion(GIP_USB_BCD);
	USBDevice.setDeviceVersion(gipUsbBcdDevice(elite2));
	USBDevice.setManufacturerDescriptor("Microsoft");
	// the genuine iProduct; Windows names the device from its INF
	USBDevice.setProductDescriptor("Controller");
	// after setup()'s per-mode serial, which this replaces
	static char serial[29];
	gipBuildSerial(serial, g_unit, g_usbMode);
	USBDevice.setSerialDescriptor(serial);
	USBDevice.setConfigurationAttribute(0xA0);
	USBDevice.setConfigurationMaxPower(500);
	tusb_desc_device_t *dev =
		(tusb_desc_device_t *)tud_descriptor_device_cb();
	dev->bDeviceClass = GIP_DEV_CLASS;
	dev->bDeviceSubClass = GIP_DEV_SUBCLASS;
	dev->bDeviceProtocol = GIP_DEV_PROTOCOL;
}

bool xboxGipHostStarted(void)
{
	// a Start from before a bus reset the loop has not handled yet does
	// not count (boot guard)
	return s_sessionGen == g_gipGeneration && g_gipProto.poweredOn;
}

// Loop context only (setup): reads flash
static void gipLoadElite2(void)
{
	if (s_e2Loaded)
		return;
	s_e2Loaded = true;
	Elite2Store st;
	if (storageReadFile(E2_FILE, (uint8_t *)&st, sizeof st) ==
		    (int)sizeof st &&
	    e2Valid(&st))
		s_e2 = st;
	else
		e2Defaults(&s_e2);
}

// A commit (0x4D sub 0x03 after page writes) persists the store. The app
// sends its reload (05 05) and four page reads right after the commit; the
// flash write (CPU stopped ~0.7 s) waits until that burst is over.
static void gipElite2SaveTask(unsigned long now)
{
	if (g_gipProto.e2PersistReq) {
		g_gipProto.e2PersistReq = false;
		s_e2SaveAtMs = now ? now : 1u;
	}
	if (!s_e2SaveAtMs || now - s_e2SaveAtMs < E2_SAVE_DELAY_MS ||
	    storageBusy())
		return;
	s_e2SaveAtMs = 0;
	storageWriteFile(E2_FILE, "/elite2.tmp", (const uint8_t *)&s_e2,
			 sizeof s_e2);
}

void XboxGipController::begin()
{
	gipLoadElite2();
	gipResetState();
	usbIdentity();
	g_xboxGipIf.begin();
	usbTxRegisterDrain(gipTxDrain);
}

// Elite 2: Quick Access + Start stands in for the controller's profile
// button (Quick Access + Select is the Share / capture chord). Each press
// steps 0 -> 1 -> 2 -> 3 -> 0 like the genuine button; profiles 1..3 pulse
// that many times, 0 (no mapping) not at all. Start stays consumed until
// it is let go, so releasing Quick Access first sends no Start.
static void gipEliteProfileChord(uint8_t slot, uint32_t &raw)
{
	static bool held[NSLOT] = {}, consumed[NSLOT] = {};
	if (slot >= NSLOT)
		return;
	const bool chord = (raw & (TB_QAM | TB_VIEW)) == (TB_QAM | TB_VIEW);
	if (chord && !held[slot]) {
		s_e2.active = (uint8_t)((s_e2.active + 1u) & 3u);
		s_e2SaveAtMs = millis() | 1u;
		if (s_e2.active)
			hapticShortcutFeedback(slot, s_e2.active, true);
	}
	held[slot] = chord;
	if (!(raw & TB_VIEW))
		consumed[slot] = false;
	else if (chord)
		consumed[slot] = true;
	if (consumed[slot])
		raw &= ~(uint32_t)TB_VIEW;
	if (chord)
		raw &= ~(uint32_t)TB_QAM;
}

static void gipBuildAndStageInput(uint8_t slot, uint32_t gen)
{
	if (!gipProtoInputOpen(&g_gipProto))
		return;
	uint32_t raw = padDpadApplyIn(g_in[slot]);
	static uint8_t s_lastProfile = 0xFF;
	if (g_gipProto.isElite2) {
		gipEliteProfileChord(slot, raw);
		// a profile change goes out in 0x0C too (SDL reads it there)
		if (s_e2.active != s_lastProfile) {
			s_lastProfile = s_e2.active;
			s_lastElitePaddles = 0xFF;
		}
	}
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

	// g_in triggers already carry the profile's range (triton.h)
	uint8_t lt8 = g_in[slot].lt, rt8 = g_in[slot].rt;
	digTrigAnalog(slot, &lt8, &rt8);
	uint16_t lt10 = (uint16_t)lt8 * 1023u / 255u;
	uint16_t rt10 = (uint16_t)rt8 * 1023u / 255u;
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
	g_gipProto.nowUs = micros();
	// 0x20 carries the active profile's mapping, 0x0C the raw state
	E2Pad mp = { btn0, btn1, extMask, lt10, rt10, lx, ly, rx, ry };
	if (g_gipProto.isElite2)
		e2Apply(&s_e2, s_e2.active, &mp);
	uint8_t len = gipBuildInputReport(&g_gipProto, pkt, mp.btn0, mp.btn1,
					  mp.lt, mp.rt, mp.lx, mp.ly, mp.rx,
					  mp.ry, share, mp.paddles);
	// Byte 2 is the sequence number, which always differs; the clock
	// stamps change every report and are not state
	const uint8_t cmpLen = (uint8_t)(4u + gipInputStampAt(&g_gipProto));
	const bool same = !resend && len == s_lastInputLen &&
			  memcmp(pkt, s_lastInput, 2) == 0 &&
			  memcmp(pkt + 3, s_lastInput + 3, cmpLen - 3u) == 0;
	if (!same) {
		g_gipProto.inputResend = false;
		g_gipProto.inputChangeUs = g_gipProto.nowUs;
		gipStampInput(&g_gipProto, pkt);
	}
	if (!same) {
		memcpy(s_lastInput, pkt, len);
		s_lastInputLen = len;
	}

	// When an Elite 2 host enables extended/unmapped state (0x4D sub 0x07),
	// also emit 0x0C on paddle changes so SDL3 / xbelite2 see unmapped
	// state, and after each answered page write, as the genuine pad does.
	uint8_t unmapPkt[GIP_MAX_PACKET];
	uint8_t unmapLen = 0;
	if (g_gipProto.isElite2 && g_gipProto.eliteUnmapped &&
	    (extMask != s_lastElitePaddles || g_gipProto.e2UnmappedKick) &&
	    !g_gipUsb.ctrlTxPending) {
		s_lastElitePaddles = extMask;
		g_gipProto.e2UnmappedKick = false;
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
	const uint32_t gen = gipSyncSession();
	gipDisconnect(now);
	uint32_t pm = __get_PRIMASK();
	__disable_irq();
	if (g_gipUsb.inUse && g_gipUsb.bond < 0 && fresh &&
	    gipBondAlive(slot, now) && now - g_connReplyMs[slot] < 300u) {
		g_gipUsb.bond = (int8_t)slot;
	}
	bool selected = g_gipUsb.bond == slot;
	__set_PRIMASK(pm);
	if (selected)
		gipBuildAndStageInput((uint8_t)slot, gen);
}

void XboxGipController::task()
{
	unsigned long now = millis();
	const uint32_t gen = gipSyncSession();
	gipDisconnect(now);
	gipElite2SaveTask(now);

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
	GipRxMsg msg;
	while (!gipProtoReplyPending(&g_gipProto) && gipRxPop(gen, &msg)) {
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
			if (g_gipGeneration == gen) {
				memcpy(g_gipUsb.ctrlTxBuf, pkt, len);
				g_gipUsb.ctrlTxLen = len;
				g_gipUsb.ctrlTxPending = true;
			}
			__set_PRIMASK(pm);
		}
	}

	// Tick 4-channel rumble envelopes and drive haptics. An Elite 2
	// profile scales each motor (mapping bytes 28..31); a profile change
	// re-applies the scale to what is playing.
	static uint8_t s_rumbleProfile;
	uint8_t motors[4] = { 0, 0, 0, 0 };
	bool rumbleChanged = gipRumbleTick(&g_gipProto.rumble, now, motors);
	if (g_gipProto.isElite2) {
		if (s_e2.active != s_rumbleProfile) {
			s_rumbleProfile = s_e2.active;
			rumbleChanged = true;
		}
		e2ScaleRumble(&s_e2, s_e2.active, motors);
	}
	if (rumbleChanged) {
		if (slot >= 0 && gipBondAlive(slot, now))
			hapticXboxGipRumble((uint8_t)slot, motors[0], motors[1],
					    motors[2], motors[3]);
	}
}
