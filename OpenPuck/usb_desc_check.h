#pragma once
// usb_desc_check.h -- structural validation of the descriptors a mode is about
// to enumerate with. Pure C++, no Arduino: the firmware runs it on the live
// descriptors before every attach (usb_desc_guard.cpp) and tests/usb_desc
// runs it on the host.
//
// The rules are hard USB 2.0 / nRF52840 / Windows-stack constraints, not
// style: a descriptor set that breaks one either fails enumeration or, for
// UDC_XGIP_COMPOSITE, crashes Windows (see udcCheckMsos2 below).
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum UdcErr {
	UDC_OK = 0,
	UDC_DEV_LEN, // device descriptor bLength / type / size
	UDC_DEV_EP0, // bMaxPacketSize0 not 8/16/32/64
	UDC_DEV_NCFG, // bNumConfigurations != 1
	UDC_CFG_HDR, // configuration header bLength / type
	UDC_CFG_TOTAL, // wTotalLength disagrees with the bytes walked
	UDC_DESC_LEN, // a descriptor with bLength < 2 or past the end
	UDC_NUM_IF, // bNumInterfaces != interfaces present
	UDC_IF_ORDER, // interface numbers not 0..n-1 / alternates out of order
	UDC_NUM_EP, // bNumEndpoints disagrees with the endpoints that follow
	UDC_EP_ADDR, // endpoint 0, or a number the nRF52840 does not have
	UDC_EP_DUP, // one endpoint address used by two interfaces
	UDC_EP_SIZE, // wMaxPacketSize 0 or above the full-speed limit
	UDC_EP_INTERVAL, // interrupt bInterval 0, isochronous bInterval != 1
	UDC_IAD, // IAD outside the interfaces it covers
	UDC_POWER, // bMaxPower above 500 mA / bmAttributes bit 7 clear
	UDC_BOS, // BOS header / capability lengths
	UDC_BOS_BCD, // BOS served while bcdUSB < 0x0201 or vice versa
	UDC_MSOS2, // MS OS 2.0 set lengths / subset bounds
	UDC_MSOS1, // MS OS 1.0 Extended Compat ID lengths / interface
	UDC_XGIP_COMPOSITE, // XGIP10 on a function usbccgp would split off
	UDC_GIP_LAYOUT, // FF/47/D0 device whose IF0 is not a GIP data interface
	UDC_NINTENDO_LAYOUT, // a Nintendo mode (18/19/26) not byte for byte the genuine device
};

static inline const char *udcErrName(int e)
{
	static const char *const n[] = { "ok",
					 "dev_len",
					 "dev_ep0",
					 "dev_ncfg",
					 "cfg_hdr",
					 "cfg_total",
					 "desc_len",
					 "num_if",
					 "if_order",
					 "num_ep",
					 "ep_addr",
					 "ep_dup",
					 "ep_size",
					 "ep_interval",
					 "iad",
					 "power",
					 "bos",
					 "bos_bcd",
					 "msos2",
					 "msos1",
					 "xgip_composite",
					 "gip_layout",
					 "nintendo_layout" };
	return (e >= 0 && e < (int)(sizeof(n) / sizeof(n[0]))) ? n[e] : "?";
}

// nRF52840 USBD: EP0 control, EP1..EP7 bulk/interrupt, EP8 isochronous.
#define UDC_MAX_EPNUM 8u
#define UDC_ISO_EPNUM 8u

struct UdcInfo {
	uint8_t numIf;
	uint8_t devClass, devSub, devProto;
	// Windows loads usbccgp and gives every function its own PDO
	bool composite;
	// IF0 class triple, alt 0
	uint8_t if0Class, if0Sub, if0Proto;
	uint8_t epUsedIn, epUsedOut; // bit n = endpoint n used
};

static inline uint16_t udcLe16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t udcLe32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

static inline int udcCheckDevice(const uint8_t *d, uint16_t len)
{
	if (!d || len < 18 || d[0] != 18 || d[1] != 1)
		return UDC_DEV_LEN;
	if (d[7] != 8 && d[7] != 16 && d[7] != 32 && d[7] != 64)
		return UDC_DEV_EP0;
	if (d[17] != 1)
		return UDC_DEV_NCFG;
	return UDC_OK;
}

// Which composite rule Windows applies (usbccgp INF): class 00/00/00 with
// more than one interface, or the IAD triple EF/02/01. Anything else (for
// example FF/47/D0) is one device and one function driver gets all of it.
static inline bool udcWindowsComposite(uint8_t cls, uint8_t sub, uint8_t proto,
				       uint8_t numIf)
{
	if (numIf < 2)
		return false;
	if (cls == 0 && sub == 0 && proto == 0)
		return true;
	return cls == 0xEF && sub == 0x02 && proto == 0x01;
}

// nrf52840: also hold the endpoints to what the nRF52840 USBD has. Off only
// to check a reference descriptor of another device (tests).
static inline int udcCheckConfig(const uint8_t *dev, const uint8_t *c,
				 uint16_t len, UdcInfo *out,
				 bool nrf52840 = true)
{
	UdcInfo info;
	memset(&info, 0, sizeof info);
	if (!c || len < 9 || c[0] != 9 || c[1] != 2)
		return UDC_CFG_HDR;
	const uint16_t total = udcLe16(c + 2);
	if (total < 9 || total > len)
		return UDC_CFG_TOTAL;
	if (!(c[7] & 0x80u) || c[8] > 250u)
		return UDC_POWER;

	// interface state
	int curIf = -1, curAlt = -1, nextIf = 0;
	uint8_t epLeft = 0;
	bool inIf = false;
	uint8_t ifSeenMask[32];
	memset(ifSeenMask, 0, sizeof ifSeenMask);
	// endpoints owned per interface number: [n] = interface owning EPn
	int16_t ownIn[16], ownOut[16];
	for (int i = 0; i < 16; i++)
		ownIn[i] = ownOut[i] = -1;
	int iadFirst = -1, iadCount = 0;

	uint16_t pos = 9;
	while (pos < total) {
		if (total - pos < 2)
			return UDC_DESC_LEN;
		const uint8_t bl = c[pos], ty = c[pos + 1];
		if (bl < 2 || pos + bl > total)
			return UDC_DESC_LEN;
		const uint8_t *p = c + pos;
		if (ty == 4) { // interface
			if (bl < 9)
				return UDC_DESC_LEN;
			if (inIf && epLeft)
				return UDC_NUM_EP;
			const int n = p[2], alt = p[3];
			if (n == curIf) {
				if (alt != curAlt + 1)
					return UDC_IF_ORDER;
			} else {
				if (n != nextIf || alt != 0)
					return UDC_IF_ORDER;
				nextIf++;
			}
			curIf = n;
			curAlt = alt;
			epLeft = p[4];
			inIf = true;
			if (n < 256)
				ifSeenMask[n >> 3] |= (uint8_t)(1u << (n & 7));
			if (n == 0 && alt == 0) {
				info.if0Class = p[5];
				info.if0Sub = p[6];
				info.if0Proto = p[7];
			}
		} else if (ty == 5) { // endpoint
			if (bl < 7)
				return UDC_DESC_LEN;
			if (!inIf || !epLeft)
				return UDC_NUM_EP;
			epLeft--;
			const uint8_t a = p[2], attr = p[3] & 3u;
			const uint8_t num = a & 0x0Fu;
			const bool in = (a & 0x80u) != 0;
			const uint16_t mps = udcLe16(p + 4) & 0x7FFu;
			if (num == 0 || (a & 0x70u))
				return UDC_EP_ADDR;
			if (nrf52840 && (num > UDC_MAX_EPNUM ||
					 (attr == 1) != (num == UDC_ISO_EPNUM)))
				return UDC_EP_ADDR;
			if (attr == 0)
				return UDC_EP_ADDR;
			if (mps == 0 || (attr == 1 ? mps > 1023u : mps > 64u))
				return UDC_EP_SIZE;
			if (attr == 3 && p[6] == 0)
				return UDC_EP_INTERVAL;
			if (attr == 1 && p[6] != 1)
				return UDC_EP_INTERVAL;
			int16_t *own = in ? ownIn : ownOut;
			if (own[num] >= 0 && own[num] != curIf)
				return UDC_EP_DUP;
			own[num] = (int16_t)curIf;
			if (in)
				info.epUsedIn |= (uint8_t)(1u << (num & 7));
			else
				info.epUsedOut |= (uint8_t)(1u << (num & 7));
		} else if (ty == 11) { // interface association
			if (bl < 8)
				return UDC_DESC_LEN;
			if (inIf && epLeft)
				return UDC_NUM_EP;
			if (p[2] != nextIf || p[3] == 0)
				return UDC_IAD;
			iadFirst = p[2];
			iadCount = p[3];
		} else if (ty == 2 || ty == 1) {
			return UDC_DESC_LEN;
		}
		// class-specific (0x21 HID, 0x24/0x25 audio/CDC, 0x41 XInput,
		// ...) are skipped by bLength
		pos = (uint16_t)(pos + bl);
	}
	if (pos != total)
		return UDC_CFG_TOTAL;
	if (inIf && epLeft)
		return UDC_NUM_EP;
	if (iadFirst >= 0 && iadFirst + iadCount > nextIf)
		return UDC_IAD;
	if (c[4] != nextIf || nextIf == 0)
		return UDC_NUM_IF;

	info.numIf = (uint8_t)nextIf;
	if (dev) {
		info.devClass = dev[4];
		info.devSub = dev[5];
		info.devProto = dev[6];
	}
	info.composite = udcWindowsComposite(info.devClass, info.devSub,
					     info.devProto, info.numIf);
	// An FF/47/D0 device is bound whole by dc1-controller: its IF0 must be
	// the GIP data interface (MS-GIPUSB 2.2.2: FF/47/D0, interrupt IN + OUT,
	// 64 B, bInterval <= 4)
	if (info.devClass == 0xFF && info.devSub == 0x47 &&
	    info.devProto == 0xD0) {
		if (info.if0Class != 0xFF || info.if0Sub != 0x47 ||
		    info.if0Proto != 0xD0)
			return UDC_GIP_LAYOUT;
	}
	if (out)
		*out = info;
	return UDC_OK;
}

// MS-GIPUSB data interface check on IF0 alt 0: exactly one interrupt IN and
// one interrupt OUT, 64 B each, bInterval 1..4.
static inline int udcCheckGipDataInterface(const uint8_t *c, uint16_t len)
{
	if (!c || len < 9)
		return UDC_CFG_HDR;
	const uint16_t total = udcLe16(c + 2);
	uint16_t pos = 9;
	bool inIf0 = false;
	int nIn = 0, nOut = 0;
	while (pos + 2 <= total && pos + c[pos] <= total && c[pos] >= 2) {
		const uint8_t *p = c + pos;
		if (p[1] == 4)
			inIf0 = (p[2] == 0 && p[3] == 0);
		else if (p[1] == 5 && inIf0) {
			if ((p[3] & 3u) != 3u || udcLe16(p + 4) != 64u ||
			    p[6] < 1 || p[6] > 4)
				return UDC_GIP_LAYOUT;
			if (p[2] & 0x80u)
				nIn++;
			else
				nOut++;
		}
		pos = (uint16_t)(pos + p[0]);
	}
	return (nIn == 1 && nOut == 1) ? UDC_OK : UDC_GIP_LAYOUT;
}

static const uint8_t UDC_MSOS20_UUID[16] = { 0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45,
					     0xC7, 0x4C, 0x9C, 0xD2, 0x65, 0x9D,
					     0x9E, 0x64, 0x8A, 0x9F };

// BOS: header + capabilities. Reports the MS OS 2.0 set length and vendor
// code it advertises (0 / 0 when there is none).
static inline int udcCheckBos(const uint8_t *dev, const uint8_t *b,
			      uint16_t len, uint16_t *msos2Len,
			      uint8_t *msos2Vendor)
{
	if (msos2Len)
		*msos2Len = 0;
	if (msos2Vendor)
		*msos2Vendor = 0;
	const uint16_t bcd = dev ? udcLe16(dev + 2) : 0x0210u;
	if (!b)
		return bcd >= 0x0201u ? UDC_BOS_BCD : UDC_OK;
	if (bcd < 0x0201u)
		return UDC_BOS_BCD;
	if (len < 5 || b[0] != 5 || b[1] != 0x0F)
		return UDC_BOS;
	const uint16_t total = udcLe16(b + 2);
	if (total < 5 || total > len)
		return UDC_BOS;
	uint16_t pos = 5;
	uint8_t caps = 0;
	while (pos < total) {
		const uint8_t bl = b[pos];
		if (bl < 3 || pos + bl > total || b[pos + 1] != 0x10)
			return UDC_BOS;
		// platform capability carrying the MS OS 2.0 UUID
		if (b[pos + 2] == 0x05 && bl >= 28 &&
		    memcmp(b + pos + 4, UDC_MSOS20_UUID, 16) == 0) {
			if (msos2Len)
				*msos2Len = udcLe16(b + pos + 24);
			if (msos2Vendor)
				*msos2Vendor = b[pos + 26];
		}
		caps++;
		pos = (uint16_t)(pos + bl);
	}
	if (pos != total || caps != b[4])
		return UDC_BOS;
	return UDC_OK;
}

static inline bool udcIsXgip(const uint8_t id[8])
{
	static const uint8_t x[8] = { 'X', 'G', 'I', 'P', '1', '0', 0, 0 };
	return memcmp(id, x, 8) == 0;
}

// MS OS 2.0 descriptor set (Microsoft OS 2.0 Descriptors Specification):
// header, optional configuration subset, function subsets, features. Each
// subset's wTotalLength must cover exactly its contents.
//
// XGIP10 on a usbccgp function is refused: dc1-controller / xboxgip then
// start on usbccgp's WDM child PDO, and on Windows 11 26100 with the
// steamxbox KMDF lower filter that start dereferences a NULL KMDF power
// thread (bugcheck 0x7E in Wdf01000!FxSystemThread::QueueWorkItem, seen on
// 1209:4F58 MI_00). Genuine controllers are never split by usbccgp.
static inline int udcCheckMsos2(const uint8_t *s, uint16_t len,
				uint16_t advertised, const UdcInfo *info)
{
	if (!s || len < 10 || udcLe16(s) != 10 || udcLe16(s + 2) != 0)
		return UDC_MSOS2;
	const uint16_t total = udcLe16(s + 8);
	if (total != len || (advertised && advertised != total))
		return UDC_MSOS2;
	if (udcLe32(s + 4) < 0x06030000u)
		return UDC_MSOS2;
	uint16_t pos = 10;
	uint16_t cfgEnd = total, fnEnd = 0;
	bool inCfg = false;
	while (pos < total) {
		if (total - pos < 4)
			return UDC_MSOS2;
		const uint16_t wl = udcLe16(s + pos), wt = udcLe16(s + pos + 2);
		if (wl < 4 || pos + wl > total)
			return UDC_MSOS2;
		if (fnEnd && pos >= fnEnd)
			fnEnd = 0;
		if (wt == 1) { // configuration subset header
			if (wl != 8 || inCfg)
				return UDC_MSOS2;
			const uint16_t st = udcLe16(s + pos + 6);
			if (pos + st > total || st < 8)
				return UDC_MSOS2;
			cfgEnd = (uint16_t)(pos + st);
			inCfg = true;
		} else if (wt == 2) { // function subset header
			if (wl != 8 || !inCfg)
				return UDC_MSOS2;
			const uint16_t st = udcLe16(s + pos + 6);
			if (st < 8 || pos + st > cfgEnd)
				return UDC_MSOS2;
			if (info && s[pos + 4] >= info->numIf)
				return UDC_MSOS2;
			fnEnd = (uint16_t)(pos + st);
		} else if (wt == 3) { // compatible ID
			if (wl != 20)
				return UDC_MSOS2;
			// a compatible ID outside a function subset applies to
			// the whole device; inside one, to that function
			if (udcIsXgip(s + pos + 4) && info && info->composite)
				return UDC_XGIP_COMPOSITE;
		} else if (wt == 4) { // registry property
			if (wl < 10)
				return UDC_MSOS2;
			const uint16_t nl = udcLe16(s + pos + 6);
			if (10u + nl > wl ||
			    udcLe16(s + pos + 8 + nl) + nl + 10u != wl)
				return UDC_MSOS2;
		} else if (wt > 9) {
			return UDC_MSOS2;
		}
		pos = (uint16_t)(pos + wl);
	}
	if (pos != total || (inCfg && cfgEnd != total))
		return UDC_MSOS2;
	return UDC_OK;
}

// MS OS 1.0 Extended Compat ID descriptor (wIndex 4): 16 B header + 24 B per
// function. usbccgp applies each function's ID to that function's PDO, so
// XGIP10 in a composite device is the same crash as in MS OS 2.0.
static inline int udcCheckMsos1Compat(const uint8_t *d, uint16_t len,
				      const UdcInfo *info)
{
	if (!d || len < 16)
		return UDC_MSOS1;
	const uint32_t dw = udcLe32(d);
	const uint8_t n = d[8];
	if (dw != len || dw != 16u + 24u * n || udcLe16(d + 4) != 0x0100u ||
	    udcLe16(d + 6) != 4u || n == 0)
		return UDC_MSOS1;
	for (uint8_t i = 0; i < n; i++) {
		const uint8_t *f = d + 16 + 24u * i;
		if (info && f[0] >= info->numIf)
			return UDC_MSOS1;
		if (udcIsXgip(f + 2) && info && info->composite)
			return UDC_XGIP_COMPOSITE;
	}
	return UDC_OK;
}

// MS OS 1.0 string descriptor (index 0xEE): "MSFT100" + vendor code + pad.
static inline int udcCheckMsos1String(const uint8_t *d, uint16_t len,
				      uint8_t *vendorCode)
{
	static const char sig[7] = { 'M', 'S', 'F', 'T', '1', '0', '0' };
	if (!d || len < 18 || d[0] != 18 || d[1] != 3)
		return UDC_MSOS1;
	for (int i = 0; i < 7; i++)
		if (d[2 + 2 * i] != (uint8_t)sig[i] || d[3 + 2 * i] != 0)
			return UDC_MSOS1;
	if (vendorCode)
		*vendorCode = d[16];
	return UDC_OK;
}
