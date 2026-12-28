"""Xbox GIP modes (20/21/24/25): USB session and held input, on the real mode_xbox_gip.cpp.

Compiles mode_xbox_gip.cpp against small SDK stand-ins and drives it as the firmware does (the class driver's
callbacks on one side, task() / onReport45() / the drain on the other), in every GIP mode:
  - a bus reset that lands in the middle of a loop pass: nothing of the old session (a host packet already taken, a
    staged reply, a Start) reaches the new one, and the boot guard does not take the old Start for the new one;
  - an Elite 2 profile committed right before a bus reset is still saved;
  - a controller that is dropped with a button, Guide or a paddle held: the host gets a neutral 0x20, a Guide release
    and (Elite 2) a neutral 0x0C;
  - after a host Reset or a bus reset, whatever is still held is reported again, whether the neutral first report or
    the controller's own report comes first;
  - Set Device State Off / Stop / Reset with a second payload byte.

  python3 tests/gip_session/run.py
"""

from pathlib import Path
import subprocess
import tempfile

r = Path(__file__).resolve().parents[2]

ARDUINO = r'''
#pragma once
#include <stdint.h>
#include <stddef.h>
unsigned long millis();
unsigned long micros();
uint32_t __get_PRIMASK();
void __disable_irq();
void __set_PRIMASK(uint32_t mask);
'''

TINYUSB = r'''
#pragma once
#include <stdint.h>
#include <stddef.h>
#define CFG_TUD_MEM_ALIGN __attribute__((aligned(4)))
#define CFG_TUSB_DEBUG 0
enum xfer_result_t { XFER_RESULT_SUCCESS, XFER_RESULT_FAILED };
enum { TUSB_DESC_INTERFACE = 4, TUSB_DESC_ENDPOINT = 5, TUSB_DESC_INTERFACE_ASSOCIATION = 11 };
enum { TUSB_REQ_TYPE_STANDARD, TUSB_REQ_TYPE_CLASS, TUSB_REQ_TYPE_VENDOR };
enum { TUSB_REQ_RCPT_DEVICE, TUSB_REQ_RCPT_INTERFACE };
enum { TUSB_REQ_GET_INTERFACE = 10, TUSB_REQ_SET_INTERFACE = 11 };
enum { CONTROL_STAGE_SETUP, CONTROL_STAGE_DATA, CONTROL_STAGE_ACK };
struct __attribute__((packed)) tusb_desc_interface_t {
	uint8_t bLength, bDescriptorType, bInterfaceNumber, bAlternateSetting, bNumEndpoints, bInterfaceClass,
		bInterfaceSubClass, bInterfaceProtocol, iInterface;
};
struct __attribute__((packed)) tusb_desc_endpoint_t {
	uint8_t bLength, bDescriptorType, bEndpointAddress, bmAttributes;
	uint16_t wMaxPacketSize;
	uint8_t bInterval;
};
struct tusb_desc_device_t {
	uint8_t bDeviceClass, bDeviceSubClass, bDeviceProtocol;
};
struct tusb_control_request_t {
	struct {
		uint8_t recipient : 5, type : 2, direction : 1;
	} bmRequestType_bit;
	uint8_t bRequest;
	uint16_t wValue, wIndex, wLength;
};
static inline uint8_t tu_u16_low(uint16_t v)
{
	return (uint8_t)v;
}
extern "C" {
bool tud_mounted();
const uint8_t *tud_descriptor_device_cb();
bool tud_control_xfer(uint8_t, const tusb_control_request_t *, void *, uint16_t);
bool tud_control_status(uint8_t, const tusb_control_request_t *);
}
class Adafruit_USBD_Interface {
    public:
	virtual ~Adafruit_USBD_Interface() = default;
	virtual uint16_t getInterfaceDescriptor(uint8_t, uint8_t *, uint16_t) = 0;
};
class Adafruit_USBD_HID;
struct Adafruit_USBD_Device {
	uint8_t allocInterface(uint8_t) { return 0; }
	bool addInterface(Adafruit_USBD_Interface &) { return true; }
	void setID(uint16_t, uint16_t) {}
	void setVersion(uint16_t) {}
	void setDeviceVersion(uint16_t) {}
	void setManufacturerDescriptor(const char *) {}
	void setProductDescriptor(const char *) {}
	void setSerialDescriptor(const char *) {}
	void setConfigurationAttribute(uint8_t) {}
	void setConfigurationMaxPower(uint16_t) {}
};
extern Adafruit_USBD_Device TinyUSBDevice;
#define USBDevice TinyUSBDevice
'''

USBD = r'''
#pragma once
#include <Adafruit_TinyUSB.h>
struct usbd_class_driver_t {
	void (*init)();
	bool (*deinit)();
	void (*reset)(uint8_t);
	uint16_t (*open)(uint8_t, const tusb_desc_interface_t *, uint16_t);
	bool (*control_xfer_cb)(uint8_t, uint8_t, const tusb_control_request_t *);
	bool (*xfer_cb)(uint8_t, uint8_t, xfer_result_t, uint32_t);
	void (*sof)(uint8_t, uint32_t);
};
bool usbd_edpt_open(uint8_t, const tusb_desc_endpoint_t *);
void usbd_edpt_close(uint8_t, uint8_t);
bool usbd_edpt_xfer(uint8_t, uint8_t, uint8_t *, uint16_t);
bool usbd_edpt_busy(uint8_t, uint8_t);
bool usbd_edpt_claim(uint8_t, uint8_t);
bool usbd_edpt_release(uint8_t, uint8_t);
'''

TEST = r'''
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include "mode_xbox_gip.cpp"

#define CHECK(x)                                                                                   \
	do {                                                                                       \
		if (!(x)) {                                                                        \
			printf("FAIL mode %u line %d: %s\n", g_usbMode, __LINE__, #x);             \
			g_fail = true;                                                             \
		}                                                                                  \
	} while (0)
static bool g_fail;
typedef std::vector<uint8_t> Bytes;

// ---- the firmware around the mode ----
uint8_t g_usbMode;
uint8_t g_extNative = 1, g_extBack[4] = { 1, 2, 3, 4 }, g_extPad[2];
uint8_t g_trigInner, g_trigOuter = 100;
uint8_t g_shortcutFlags;
uint8_t g_gestureMod;
uint32_t g_gestureMask;
uint32_t g_paddlePark[4];
PuckInput g_in[NSLOT];
Slot g_slot[NSLOT];
unsigned long g_connReplyMs[NSLOT];
char g_unit[16] = "FXA0000000001";
Adafruit_USBD_Device TinyUSBDevice;

static unsigned long s_ms = 1000;
static bool s_mounted;
static uint8_t *s_out;
static std::vector<Bytes> s_sent;
static unsigned s_saves;
// runs once inside the next micros(): the mode reads the clock between taking a host packet and handling it, and
// between choosing and staging a reply, so this is the usbd task preempting the loop there
static std::function<void()> s_preempt;

unsigned long millis() { return s_ms; }
unsigned long micros()
{
	if (s_preempt) {
		auto f = s_preempt;
		s_preempt = nullptr;
		f();
	}
	return s_ms * 1000u;
}
uint32_t __get_PRIMASK() { return 0; }
void __disable_irq() {}
void __set_PRIMASK(uint32_t) {}
extern "C" {
bool tud_mounted() { return s_mounted; }
const uint8_t *tud_descriptor_device_cb()
{
	static tusb_desc_device_t d;
	return (const uint8_t *)&d;
}
const uint8_t *__real_tud_descriptor_bos_cb() { return nullptr; }
bool tud_control_xfer(uint8_t, const tusb_control_request_t *, void *, uint16_t) { return true; }
bool tud_control_status(uint8_t, const tusb_control_request_t *) { return true; }
}
bool usbd_edpt_open(uint8_t, const tusb_desc_endpoint_t *) { return true; }
void usbd_edpt_close(uint8_t, uint8_t) {}
bool usbd_edpt_busy(uint8_t, uint8_t) { return false; }
bool usbd_edpt_claim(uint8_t, uint8_t) { return true; }
bool usbd_edpt_release(uint8_t, uint8_t) { return true; }
bool usbd_edpt_xfer(uint8_t, uint8_t ep, uint8_t *b, uint16_t n)
{
	if (ep == GIP_EP_DATA_IN)
		s_sent.push_back(Bytes(b, b + n));
	else if (ep == GIP_EP_DATA_OUT)
		s_out = b;
	return true;
}
static usbTxDrainFn s_drain;
void usbTxRegisterDrain(usbTxDrainFn f) { s_drain = f; }
int storageReadFile(const char *, uint8_t *, size_t) { return -1; }
bool storageBusy() { return false; }
bool storageWriteFile(const char *, const char *, const uint8_t *, size_t)
{
	s_saves++;
	return true;
}
void hapticShortcutFeedback(uint8_t, uint8_t, bool) {}
void hapticXboxGipRumble(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t) {}
uint32_t remapHostButtons(uint8_t, uint32_t b, bool *cap)
{
	if (cap)
		*cap = false;
	return b;
}
uint32_t padDpadApply(uint32_t b, int16_t, int16_t, int16_t, int16_t) { return b; }
void digTrigAnalog(uint8_t, uint8_t *, uint8_t *) {}
void inSticks(const PuckInput &in, int16_t *lx, int16_t *ly, int16_t *rx, int16_t *ry)
{
	*lx = in.lx;
	*ly = in.ly;
	*rx = in.rx;
	*ry = in.ry;
}

// ---- the host and the controller ----
static const uint8_t ON = GIP_POWER_ON, STOP = GIP_POWER_SLEEP, OFF = GIP_POWER_OFF, RESET = GIP_POWER_RESET;
static uint8_t s_hostSeq;
static void host(uint8_t cmd, uint8_t flags, const Bytes &pl)
{
	s_out[0] = cmd;
	s_out[1] = flags;
	s_out[2] = ++s_hostSeq ? s_hostSeq : ++s_hostSeq;
	s_out[3] = (uint8_t)pl.size();
	memcpy(s_out + 4, pl.data(), pl.size());
	xboxGipClassDriver()->xfer_cb(0, GIP_EP_DATA_OUT, XFER_RESULT_SUCCESS, (uint32_t)(4 + pl.size()));
}
static void power(const Bytes &pl) { host(0x05, 0x20, pl); }
static void configure()
{
	const uint8_t *p = GIP_FUNC_DESC;
	uint16_t left = gipFuncDescLen(modeIsXboxGipSingle(g_usbMode));
	while (left) {
		const uint16_t n = xboxGipClassDriver()->open(0, (const tusb_desc_interface_t *)p, left);
		if (!n)
			abort();
		p += n;
		left = (uint16_t)(left - n);
	}
	s_mounted = true;
}
static void busReset() { xboxGipClassDriver()->reset(0); }
static void report(uint32_t buttons)
{
	uint8_t rep[46] = { 0x45 };
	g_in[0].buttons = buttons;
	g_connReplyMs[0] = s_ms;
	g_xboxGipCtl.onReport45(0, rep, true, sizeof rep);
}
// one loop pass; `held` < 0: the controller sends nothing
static void pass(int64_t held)
{
	s_ms += 5;
	g_xboxGipCtl.task();
	s_drain();
	if (held >= 0)
		report((uint32_t)held);
	s_drain();
}
static void passes(int n, int64_t held)
{
	while (n--)
		pass(held);
}
static void boot(uint8_t mode)
{
	g_usbMode = mode;
	s_ms += 100000;
	s_preempt = nullptr;
	memset(g_in, 0, sizeof g_in);
	g_slot[0].used = true;
	g_xboxGipCtl.begin();
	configure();
	s_sent.clear();
}
static void started(uint8_t mode, uint32_t held)
{
	boot(mode);
	power({ ON });
	passes(20, held);
}
// what the host believes, from everything sent since `from`
struct View {
	int a = -1, guide = -1, paddles = -1;
	unsigned count[256] = {};
};
static View view(size_t from = 0)
{
	View v;
	for (size_t i = from; i < s_sent.size(); i++) {
		const Bytes &p = s_sent[i];
		v.count[p[0]]++;
		if (p[0] == 0x20)
			v.a = (p[4] & GIP_BTN_A) != 0;
		else if (p[0] == 0x07)
			v.guide = p[4];
		else if (p[0] == 0x0C)
			v.paddles = p[18];
	}
	return v;
}

static void resetRace(uint8_t mode)
{
	// the reset lands between taking a Start off the queue and handling it
	boot(mode);
	pass(-1);
	power({ ON });
	s_preempt = [] {
		busReset();
		configure();
		s_sent.clear();
	};
	pass(-1);
	CHECK(!s_preempt);
	passes(200, -1);
	// the new session has had no Start: nothing but Hello
	View v = view();
	CHECK(v.count[0x02] > 0);
	CHECK(v.count[0x02] == s_sent.size());
	CHECK(!xboxGipHostStarted());

	// the reset lands between choosing a reply and staging it
	boot(mode);
	pass(-1);
	power({ ON });
	pass(-1);
	host(0x1E, 0x20, { 0x04 });
	s_preempt = [] {
		s_preempt = [] {
			busReset();
			configure();
			s_sent.clear();
		};
	};
	pass(-1);
	CHECK(!s_preempt);
	passes(200, -1);
	v = view();
	CHECK(v.count[0x02] == s_sent.size());

	// the boot guard runs before the mode's own task
	started(mode, 0);
	CHECK(xboxGipHostStarted());
	busReset();
	configure();
	CHECK(!xboxGipHostStarted());
}

static void commitSurvivesReset(uint8_t mode)
{
	if (!modeIsXboxElite2(mode))
		return;
	started(mode, 0);
	Bytes w(3 + 56, 0);
	w[0] = 0x01;
	w[1] = 0x20;
	w[2] = 0x38;
	w[3] = 0x11;
	host(0x4D, 0x10, w);
	passes(4, 0);
	const unsigned before = s_saves;
	host(0x4D, 0x10, { 0x03 });
	pass(0);
	busReset();
	configure();
	passes(600, 0);
	CHECK(s_saves == before + 1);
}

static void droppedWhileHeld(uint8_t mode)
{
	const bool elite = modeIsXboxElite2(mode);
	const uint32_t held = TB_A | TB_STEAM | (elite ? (uint32_t)TB_R4 : 0u);
	started(mode, 0);
	if (elite)
		host(0x4D, 0x10, { 0x07, 0x00 });
	passes(4, 0);
	passes(4, held);
	View v = view();
	CHECK(v.a == 1);
	CHECK(v.guide == 1);
	CHECK(!elite || v.paddles > 0);
	// the bond goes, or the loop stood still past the timeout
	for (int how = 0; how < 2; how++) {
		size_t from = s_sent.size();
		if (how)
			s_ms += 1500;
		else
			g_slot[0].used = false;
		passes(6, -1);
		v = view(from);
		CHECK(v.a == 0 && v.guide == 0 && (!elite || v.paddles == 0));
		// back with the same buttons down: they count again
		g_slot[0].used = true;
		from = s_sent.size();
		passes(6, held);
		v = view(from);
		CHECK(v.a == 1);
		CHECK(v.guide == 1);
		CHECK(!elite || v.paddles > 0);
	}
}

static void heldAcrossReset(uint8_t mode)
{
	const bool elite = modeIsXboxElite2(mode);
	const uint32_t held = TB_A | TB_STEAM | (elite ? (uint32_t)TB_R4 : 0u);
	for (int bus = 0; bus < 2; bus++)
		for (int reportFirst = 0; reportFirst < 2; reportFirst++) {
			started(mode, 0);
			if (elite)
				host(0x4D, 0x10, { 0x07, 0x00 });
			passes(6, held);
			CHECK(view().a == 1);
			if (bus) {
				busReset();
				configure();
			} else {
				power({ RESET });
			}
			passes(200, held);
			s_sent.clear();
			power({ ON });
			if (elite)
				host(0x4D, 0x10, { 0x07, 0x00 });
			// The Start is handled; the controller's report arrives before the neutral first report has
			// gone out, or only after it
			if (reportFirst)
				passes(20, held);
			else {
				passes(10, -1);
				passes(10, held);
			}
			const View v = view();
			CHECK(v.a == 1);
			CHECK(v.guide == 1);
			CHECK(!elite || v.paddles > 0);
			// held and unchanged: said, then quiet
			const size_t from = s_sent.size();
			passes(50, held);
			CHECK(view(from).count[0x20] == 0);
		}
}

static void twoBytePower(uint8_t mode)
{
	for (uint8_t state : { STOP, OFF, RESET }) {
		started(mode, 0);
		CHECK(xboxGipHostStarted());
		power({ state, 0x00 });
		pass(0);
		CHECK(!xboxGipHostStarted());
		power({ ON, 0x00 });
		pass(0);
		CHECK(xboxGipHostStarted());
	}
	// transport switch: 0F 06 is a Start, 0F 00 nothing
	boot(mode);
	power({ 0x0F, 0x00 });
	pass(-1);
	CHECK(!xboxGipHostStarted());
	power({ 0x0F, 0x06 });
	pass(-1);
	CHECK(xboxGipHostStarted());
}

int main()
{
	for (uint8_t mode : { MODE_XBOX_SX, MODE_XBOX_ELITE2, MODE_XBOX_SX_CLEAN, MODE_XBOX_ELITE2_CLEAN }) {
		resetRace(mode);
		commitSurvivesReset(mode);
		droppedWhileHeld(mode);
		heldAcrossReset(mode);
		twoBytePower(mode);
	}
	if (g_fail)
		return 1;
	puts("gip_session: all tests passed");
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    (td / 'device').mkdir()
    (td / 'Arduino.h').write_text(ARDUINO, encoding='utf-8')
    (td / 'Adafruit_TinyUSB.h').write_text(TINYUSB, encoding='utf-8')
    (td / 'device' / 'usbd_pvt.h').write_text(USBD, encoding='utf-8')
    (td / 'test.cpp').write_text(TEST, encoding='utf-8')
    subprocess.run(
        ['g++', '-std=c++14', '-Wall', '-Wextra', '-g', '-fsanitize=address,undefined',
         '-fno-sanitize-recover=all', '-I', str(td), '-I', str(r / 'OpenPuck'),
         str(td / 'test.cpp'), '-o', str(td / 'test')],
        check=True,
    )
    subprocess.run([str(td / 'test')], check=True)
