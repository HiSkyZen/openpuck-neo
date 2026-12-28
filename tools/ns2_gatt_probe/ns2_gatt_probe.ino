// ns2_gatt_probe.ino -- BLE central probe for genuine Switch 2 controllers (NSO GameCube 0x2073, Pro 2 0x2069).
//
// Flash it onto a SPARE nRF52840 board (never the puck). It scans for a controller in sync mode, connects as
// a central and reads what a Windows host cannot:
//   1. ATT Read By Type for the GATT cache value UUID 00c5af5d-1964-4e30-8f51-1956f96bd283 (the 8-byte cache
//      key the console keeps at handle 0x0007; Windows' plain Read gets "Read Not Permitted"),
//   2. ATT Read By Type for the standard Database Hash 0x2B2A,
//   3. a plain Read of 0x0007,
//   4. a dump of the whole attribute table (Find Information) plus a Read of every attribute,
//   and, only with the "pair" command, the Nintendo 0x15 key exchange (LTK = A1 ^ B1, as libjoycon2 answers
//   it from the peripheral side), LL encryption with that LTK, then steps 1..3 again.
// Pairing makes the controller remember this board as its host: sync it to the Switch 2 again afterwards.
//
// Everything is reported as text lines over WebUSB (the panel's Switch 2 GATT tab) and USB CDC serial (115200).
// Commands, one byte, on either port:
//   's' scan for the NSO GC (PID 0x2073) and probe without pairing
//   'p' the same, then Nintendo pairing + encryption + the reads again
//   'o' / 'k' like 's' / 'p' for the Pro Controller 2 (PID 0x2069)
//   'l' / 'j' like 's' for Joy-Con 2 (L) 0x2067 / (R) 0x2066, no pairing
//   'a' / 'q' like 's' / 'p' but take the first Switch 2 controller of any PID
//   'x' abort / disconnect      'r' replay the log kept since boot
//   'b' or 0x0C  reboot into the UF2 bootloader (0x0C is the main firmware's op for the same thing)
// A 1200-baud open/close of the CDC port also enters the UF2 bootloader (Adafruit core).
//
// Build (from the repo root, Git Bash):
//   arduino-cli compile -b adafruit:nrf52:feather52840 \
//     --build-property "build.extra_flags=-DNRF52840_XXAA {build.flags.usb}" \
//     --output-dir build/ns2_gatt_probe tools/ns2_gatt_probe
//   tools/gen_uf2.sh build/ns2_gatt_probe/ns2_gatt_probe.ino.hex build/ns2_gatt_probe/ns2_gatt_probe.uf2
#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <bluefruit.h>

Adafruit_USBD_WebUSB usb_web;

// declared early so Arduino's generated prototypes can name it
struct Attr;

// ---- log: every line goes to WebUSB + CDC and into a ring that 'r' replays --------------------------------
static char g_ring[6144];
static uint16_t g_ringLen = 0;

static void emit(const char *s, size_t n)
{
	if (usb_web.connected())
		usb_web.write((const uint8_t *)s, n);
	if (Serial)
		Serial.write(s, n);
}

static void say(const char *fmt, ...)
{
	char line[200];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(line, sizeof line - 2, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n > (int)sizeof line - 2)
		n = sizeof line - 2;
	line[n++] = '\n';
	line[n] = 0;
	if (g_ringLen + n > sizeof g_ring) {
		// keep the newest half
		uint16_t keep = sizeof g_ring / 2;
		memmove(g_ring, g_ring + g_ringLen - keep, keep);
		g_ringLen = keep;
	}
	memcpy(g_ring + g_ringLen, line, n);
	g_ringLen += n;
	emit(line, n);
	if (usb_web.connected())
		usb_web.flush();
}

static void hexs(char *out, size_t cap, const uint8_t *p, size_t n)
{
	size_t o = 0;
	out[0] = 0;
	for (size_t i = 0; i < n && o + 2 < cap; i++)
		o += snprintf(out + o, cap - o, "%02x", p[i]);
}

// ---- UUIDs (little-endian, as on the air) -----------------------------------------------------------------
// 00c5af5d-1964-4e30-8f51-1956f96bd283: the cache value at 0x0007 (jc2_att.c UUID_CACHE_C3)
static const uint8_t UUID_CACHE_C3[16] = { 0x83, 0xD2, 0x6B, 0xF9, 0x56, 0x19,
					   0x51, 0x8F, 0x30, 0x4E, 0x64, 0x19,
					   0x5D, 0xAF, 0xC5, 0x00 };
// 649d4ac9-8eb7-4e6c-af44-1ea54fe5f005: command write
static const uint8_t UUID_CMD_WRITE[16] = { 0x05, 0xF0, 0xE5, 0x4F, 0xA5, 0x1E,
					    0x44, 0xAF, 0x6C, 0x4E, 0xB7, 0x8E,
					    0xC9, 0x4A, 0x9D, 0x64 };
// c765a961-d9d8-4d36-a20a-5315b111836a: command response (notify)
static const uint8_t UUID_CMD_RESP[16] = { 0x6A, 0x83, 0x11, 0xB1, 0x15, 0x53,
					   0x0A, 0xA2, 0x36, 0x4D, 0xD8, 0xD9,
					   0x61, 0xA9, 0x65, 0xC7 };

// ---- state shared with the BLE task (event callback copies, loop() prints) --------------------------------
static volatile uint16_t g_conn = BLE_CONN_HANDLE_INVALID;
static volatile uint8_t g_discReason = 0;

struct Rsp {
	volatile bool done;
	uint16_t status; // gatt_status (0 = ok; 0x01xx = ATT error xx)
	uint16_t errHandle;
	uint16_t handle;
	uint16_t len;
	uint16_t count;
	uint8_t data[520];
};
static Rsp g_rsp;

struct Attr {
	uint16_t h;
	uint8_t is128;
	uint8_t uuid[16]; // 16-bit: uuid[0..1]
};
#define MAX_ATTRS 96
static Attr g_attrs[MAX_ATTRS];
static volatile uint16_t g_nattrs = 0;

static volatile bool g_hvx = false;
static uint16_t g_hvxHandle = 0, g_hvxLen = 0;
static uint8_t g_hvx_data[256];

static volatile bool g_secDone = false;
static volatile uint8_t g_secLevel = 0;
static volatile uint8_t g_authStatus = 0xFF;
static volatile bool g_secRequest = false;

// scan
struct Seen {
	uint8_t addr[6];
	uint8_t type;
	uint16_t pid;
	int8_t rssi;
	bool printed;
};
static Seen g_seen[8];
static volatile uint8_t g_nseen = 0;
static volatile bool g_wantConnect = false;
static volatile bool g_scanning = false; // runProbe is in its scan phase
static volatile uint16_t g_targetPid = 0x2073; // 0 = any Switch 2 controller

static void evtCb(ble_evt_t *evt)
{
	const uint16_t id = evt->header.evt_id;
	switch (id) {
	case BLE_GAP_EVT_DISCONNECTED:
		g_discReason = evt->evt.gap_evt.params.disconnected.reason;
		g_conn = BLE_CONN_HANDLE_INVALID;
		break;
	case BLE_GAP_EVT_CONN_SEC_UPDATE:
		g_secLevel = evt->evt.gap_evt.params.conn_sec_update.conn_sec
				     .sec_mode.lv;
		g_secDone = true;
		break;
	case BLE_GAP_EVT_AUTH_STATUS:
		g_authStatus = evt->evt.gap_evt.params.auth_status.auth_status;
		break;
	case BLE_GAP_EVT_SEC_REQUEST:
		g_secRequest = true;
		break;
	case BLE_GAP_EVT_TIMEOUT:
		// the connection attempt timed out (the controller stopped advertising or moved): scan again
		if (evt->evt.gap_evt.params.timeout.src ==
			    BLE_GAP_TIMEOUT_SRC_CONN &&
		    g_scanning) {
			g_wantConnect = true;
			Bluefruit.Scanner.start(0);
		}
		break;
	case BLE_GATTC_EVT_ATTR_INFO_DISC_RSP: {
		const ble_gattc_evt_attr_info_disc_rsp_t *p =
			&evt->evt.gattc_evt.params.attr_info_disc_rsp;
		g_rsp.status = evt->evt.gattc_evt.gatt_status;
		g_rsp.errHandle = evt->evt.gattc_evt.error_handle;
		g_rsp.count = 0;
		if (g_rsp.status == BLE_GATT_STATUS_SUCCESS) {
			for (uint16_t i = 0;
			     i < p->count && g_nattrs < MAX_ATTRS; i++) {
				Attr &a = g_attrs[g_nattrs];
				if (p->format ==
				    BLE_GATTC_ATTR_INFO_FORMAT_128BIT) {
					a.h = p->info.attr_info128[i].handle;
					a.is128 = 1;
					memcpy(a.uuid,
					       p->info.attr_info128[i]
						       .uuid.uuid128,
					       16);
				} else {
					a.h = p->info.attr_info16[i].handle;
					a.is128 = 0;
					a.uuid[0] =
						(uint8_t)p->info.attr_info16[i]
							.uuid.uuid;
					a.uuid[1] =
						(uint8_t)(p->info.attr_info16[i]
								  .uuid.uuid >>
							  8);
				}
				g_nattrs++;
				g_rsp.count++;
			}
		}
		g_rsp.done = true;
		break;
	}
	case BLE_GATTC_EVT_READ_RSP: {
		const ble_gattc_evt_read_rsp_t *p =
			&evt->evt.gattc_evt.params.read_rsp;
		g_rsp.status = evt->evt.gattc_evt.gatt_status;
		g_rsp.errHandle = evt->evt.gattc_evt.error_handle;
		g_rsp.handle = p->handle;
		g_rsp.len = p->len > sizeof g_rsp.data ? sizeof g_rsp.data :
							 p->len;
		memcpy(g_rsp.data, p->data, g_rsp.len);
		g_rsp.done = true;
		break;
	}
	case BLE_GATTC_EVT_CHAR_VAL_BY_UUID_READ_RSP: {
		const ble_gattc_evt_char_val_by_uuid_read_rsp_t *p =
			&evt->evt.gattc_evt.params.char_val_by_uuid_read_rsp;
		g_rsp.status = evt->evt.gattc_evt.gatt_status;
		g_rsp.errHandle = evt->evt.gattc_evt.error_handle;
		g_rsp.count = p->count;
		g_rsp.len = p->value_len;
		uint32_t raw = (uint32_t)p->count * (2u + p->value_len);
		if (raw > sizeof g_rsp.data)
			raw = sizeof g_rsp.data;
		if (g_rsp.status == BLE_GATT_STATUS_SUCCESS)
			memcpy(g_rsp.data, p->handle_value, raw);
		g_rsp.done = true;
		break;
	}
	case BLE_GATTC_EVT_WRITE_RSP:
		g_rsp.status = evt->evt.gattc_evt.gatt_status;
		g_rsp.errHandle = evt->evt.gattc_evt.error_handle;
		g_rsp.done = true;
		break;
	case BLE_GATTC_EVT_HVX: {
		const ble_gattc_evt_hvx_t *p = &evt->evt.gattc_evt.params.hvx;
		if (!g_hvx) {
			g_hvxHandle = p->handle;
			g_hvxLen = p->len > sizeof g_hvx_data ?
					   sizeof g_hvx_data :
					   p->len;
			memcpy(g_hvx_data, p->data, g_hvxLen);
			g_hvx = true;
		}
		if (p->type == BLE_GATT_HVX_INDICATION)
			sd_ble_gattc_hv_confirm(evt->evt.gattc_evt.conn_handle,
						p->handle);
		break;
	}
	default:
		break;
	}
}

// Manufacturer data of a Switch 2 controller: 53 05 | 01 00 03 | 7E 05 | PID(LE) ... (jc2_proto_build_adv)
static bool parseNintendo(const uint8_t *d, uint8_t n, uint16_t *pid)
{
	for (uint8_t i = 0; i + 1 < n;) {
		uint8_t l = d[i];
		if (l == 0 || i + 1 + l > n)
			break;
		if (d[i + 1] == 0xFF && l >= 3 && d[i + 2] == 0x53 &&
		    d[i + 3] == 0x05) {
			*pid = (l >= 11) ?
				       (uint16_t)(d[i + 9] | (d[i + 10] << 8)) :
				       0;
			return true;
		}
		i += 1 + l;
	}
	return false;
}

static void scanCb(ble_gap_evt_adv_report_t *r)
{
	uint16_t pid = 0;
	if (parseNintendo(r->data.p_data, r->data.len, &pid)) {
		bool known = false;
		for (uint8_t i = 0; i < g_nseen; i++)
			if (!memcmp(g_seen[i].addr, r->peer_addr.addr, 6))
				known = true;
		if (!known && g_nseen < 8) {
			Seen &s = g_seen[g_nseen];
			memcpy(s.addr, r->peer_addr.addr, 6);
			s.type = r->peer_addr.addr_type;
			s.pid = pid;
			s.rssi = r->rssi;
			s.printed = false;
			g_nseen++;
		}
		if (g_wantConnect && (g_targetPid == 0 || pid == g_targetPid)) {
			g_wantConnect = false;
			if (Bluefruit.Central.connect(r))
				return; // the scanner stops on connect
			g_wantConnect = true; // could not start: keep scanning
		}
	}
	Bluefruit.Scanner.resume();
}

static void connCb(uint16_t conn)
{
	g_conn = conn;
}

// ---- command input (also polled while a probe runs, so 'x' and 'b' always work) --------------------------
static volatile bool g_abort = false;
static char g_pending = 0;

static void enterBootloader()
{
	say("REBOOT -> UF2 bootloader");
	delay(100);
	enterUf2Dfu();
}

static void replay()
{
	emit("--- replay ---\n", 15);
	for (uint16_t o = 0; o < g_ringLen; o += 64)
		emit(g_ring + o, (g_ringLen - o) < 64 ? (g_ringLen - o) : 64);
	emit("--- end replay ---\n", 19);
	if (usb_web.connected())
		usb_web.flush();
}

static void pollInput()
{
	int c = -1;
	if (usb_web.available())
		c = usb_web.read();
	else if (Serial.available())
		c = Serial.read();
	if (c < 0)
		return;
	if (c == 'b' || c == 'B' || c == 0x0C)
		enterBootloader();
	else if (c == 'x' || c == 'X')
		g_abort = true;
	else if (c == 'r' || c == 'R')
		replay();
	else if (strchr("spaqokjl", c))
		g_pending = (char)c;
}

static bool linkUp()
{
	return g_conn != BLE_CONN_HANDLE_INVALID;
}

static bool waitRsp(uint32_t ms)
{
	uint32_t t0 = millis();
	while (!g_rsp.done) {
		pollInput();
		if (g_abort || !linkUp() || millis() - t0 > ms)
			return false;
		delay(1);
	}
	return true;
}

static uint32_t sdRetry(uint32_t (*fn)(void *), void *ctx)
{
	uint32_t err = NRF_ERROR_BUSY;
	for (int i = 0; i < 50 && err == NRF_ERROR_BUSY; i++) {
		err = fn(ctx);
		if (err == NRF_ERROR_BUSY)
			delay(5);
	}
	return err;
}

static const char *attErr(uint16_t st)
{
	switch (st) {
	case 0:
		return "ok";
	case BLE_GATT_STATUS_ATTERR_INVALID_HANDLE:
		return "Invalid Handle";
	case BLE_GATT_STATUS_ATTERR_READ_NOT_PERMITTED:
		return "Read Not Permitted";
	case BLE_GATT_STATUS_ATTERR_INSUF_AUTHENTICATION:
		return "Insufficient Authentication";
	case BLE_GATT_STATUS_ATTERR_REQUEST_NOT_SUPPORTED:
		return "Request Not Supported";
	case BLE_GATT_STATUS_ATTERR_INVALID_OFFSET:
		return "Invalid Offset";
	case BLE_GATT_STATUS_ATTERR_INSUF_AUTHORIZATION:
		return "Insufficient Authorization";
	case BLE_GATT_STATUS_ATTERR_ATTRIBUTE_NOT_FOUND:
		return "Attribute Not Found";
	case BLE_GATT_STATUS_ATTERR_ATTRIBUTE_NOT_LONG:
		return "Attribute Not Long";
	case BLE_GATT_STATUS_ATTERR_INSUF_ENCRYPTION:
		return "Insufficient Encryption";
	case BLE_GATT_STATUS_ATTERR_UNSUPPORTED_GROUP_TYPE:
		return "Unsupported Group Type";
	case BLE_GATT_STATUS_ATTERR_INSUF_ENC_KEY_SIZE:
		return "Insufficient Encryption Key Size";
	case BLE_GATT_STATUS_ATTERR_INVALID_ATT_VAL_LENGTH:
		return "Invalid Attribute Value Length";
	default:
		return "error";
	}
}

// ---- GATT client steps -------------------------------------------------------------------------------------
struct ByTypeCtx {
	ble_uuid_t uuid;
	ble_gattc_handle_range_t range;
};
static uint32_t doByType(void *c)
{
	ByTypeCtx *x = (ByTypeCtx *)c;
	return sd_ble_gattc_char_value_by_uuid_read(g_conn, &x->uuid,
						    &x->range);
}

static void readByType(const char *tag, ble_uuid_t uuid)
{
	ByTypeCtx x = { uuid, { 0x0001, 0xFFFF } };
	g_rsp.done = false;
	uint32_t err = sdRetry(doByType, &x);
	if (err != NRF_SUCCESS) {
		say("RESULT %s read_by_type sd_err=0x%lx", tag,
		    (unsigned long)err);
		return;
	}
	if (!waitRsp(3000)) {
		say("RESULT %s read_by_type no response (link %s)", tag,
		    linkUp() ? "up" : "down");
		return;
	}
	if (g_rsp.status != BLE_GATT_STATUS_SUCCESS) {
		say("RESULT %s read_by_type ATT error 0x%02x %s (handle 0x%04x)",
		    tag, g_rsp.status & 0xFF, attErr(g_rsp.status),
		    g_rsp.errHandle);
		return;
	}
	char hx[2 * 64 + 1];
	const uint8_t *p = g_rsp.data;
	for (uint16_t i = 0;
	     i < g_rsp.count &&
	     (uint32_t)(p - g_rsp.data) + 2 + g_rsp.len <= sizeof g_rsp.data;
	     i++) {
		uint16_t h = (uint16_t)(p[0] | (p[1] << 8));
		hexs(hx, sizeof hx, p + 2, g_rsp.len);
		say("RESULT %s read_by_type handle=0x%04x len=%u value=%s", tag,
		    h, g_rsp.len, hx);
		p += 2 + g_rsp.len;
	}
}

struct ReadCtx {
	uint16_t h, off;
};
static uint32_t doRead(void *c)
{
	ReadCtx *x = (ReadCtx *)c;
	return sd_ble_gattc_read(g_conn, x->h, x->off);
}

// Plain Read (+ Read Blob continuation). Returns the ATT status; value in out/outLen.
static uint16_t readHandle(uint16_t h, uint8_t *out, uint16_t cap,
			   uint16_t *outLen, bool *timeout)
{
	uint16_t total = 0, mtu = 23;
	BLEConnection *conn = Bluefruit.Connection(g_conn);
	if (conn)
		mtu = conn->getMtu();
	*timeout = false;
	for (int part = 0; part < 24; part++) {
		ReadCtx x = { h, total };
		g_rsp.done = false;
		if (sdRetry(doRead, &x) != NRF_SUCCESS || !waitRsp(2000)) {
			*timeout = true;
			break;
		}
		if (g_rsp.status != BLE_GATT_STATUS_SUCCESS) {
			*outLen = total;
			// a Blob read past the end is just the end of the value
			return (total &&
				g_rsp.status ==
					BLE_GATT_STATUS_ATTERR_INVALID_OFFSET) ?
				       0 :
				       g_rsp.status;
		}
		uint16_t n = g_rsp.len;
		if (total + n > cap)
			n = cap - total;
		memcpy(out + total, g_rsp.data, n);
		total += n;
		if (g_rsp.len < mtu - 1 || total >= cap)
			break;
	}
	*outLen = total;
	return 0;
}

static void readOne(const char *tag, uint16_t h)
{
	uint8_t v[256];
	uint16_t n = 0;
	bool to = false;
	uint16_t st = readHandle(h, v, sizeof v, &n, &to);
	if (to) {
		say("RESULT %s read 0x%04x: no response (link %s)", tag, h,
		    linkUp() ? "up" : "down");
		return;
	}
	if (st) {
		say("RESULT %s read 0x%04x: ATT error 0x%02x %s", tag, h,
		    st & 0xFF, attErr(st));
		return;
	}
	char hx[2 * 64 + 1];
	hexs(hx, sizeof hx, v, n > 64 ? 64 : n);
	say("RESULT %s read 0x%04x len=%u value=%s%s", tag, h, n, hx,
	    n > 64 ? "..." : "");
}

static void uuidStr(char *out, const Attr &a)
{
	if (!a.is128) {
		sprintf(out, "0x%04x", a.uuid[0] | (a.uuid[1] << 8));
		return;
	}
	// printed big-endian, canonical form
	const uint8_t *u = a.uuid;
	sprintf(out,
		"%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
		u[15], u[14], u[13], u[12], u[11], u[10], u[9], u[8], u[7],
		u[6], u[5], u[4], u[3], u[2], u[1], u[0]);
}

static uint32_t doAttrInfo(void *c)
{
	return sd_ble_gattc_attr_info_discover(g_conn,
					       (ble_gattc_handle_range_t *)c);
}

static void dumpTable()
{
	g_nattrs = 0;
	uint16_t start = 1;
	while (start && start <= 0xFFFF && g_nattrs < MAX_ATTRS) {
		ble_gattc_handle_range_t r = { start, 0xFFFF };
		g_rsp.done = false;
		if (sdRetry(doAttrInfo, &r) != NRF_SUCCESS || !waitRsp(3000)) {
			say("DUMP find-information stopped at 0x%04x (no response)",
			    start);
			break;
		}
		if (g_rsp.status != BLE_GATT_STATUS_SUCCESS) {
			if (g_rsp.status !=
			    BLE_GATT_STATUS_ATTERR_ATTRIBUTE_NOT_FOUND)
				say("DUMP find-information at 0x%04x: ATT error 0x%02x %s",
				    start, g_rsp.status & 0xFF,
				    attErr(g_rsp.status));
			break;
		}
		if (!g_rsp.count || !g_nattrs)
			break;
		uint16_t last = g_attrs[g_nattrs - 1].h;
		start = last == 0xFFFF ? 0 : last + 1;
	}
	say("DUMP %u attributes", g_nattrs);
	char us[40], hx[2 * 48 + 1];
	uint8_t v[256];
	for (uint16_t i = 0; i < g_nattrs; i++) {
		pollInput();
		if (g_abort || !linkUp())
			return;
		uuidStr(us, g_attrs[i]);
		uint16_t n = 0;
		bool to = false;
		uint16_t st = readHandle(g_attrs[i].h, v, sizeof v, &n, &to);
		if (to)
			say("ATTR 0x%04x %s read: no response", g_attrs[i].h,
			    us);
		else if (st)
			say("ATTR 0x%04x %s read: 0x%02x %s", g_attrs[i].h, us,
			    st & 0xFF, attErr(st));
		else {
			hexs(hx, sizeof hx, v, n > 48 ? 48 : n);
			say("ATTR 0x%04x %s len=%u %s%s", g_attrs[i].h, us, n,
			    hx, n > 48 ? "..." : "");
		}
	}
}

// value handle of the characteristic with this 128-bit UUID (from the dumped table), or fallback
static uint16_t findValue(const uint8_t uuid[16], uint16_t fallback)
{
	for (uint16_t i = 0; i < g_nattrs; i++)
		if (g_attrs[i].is128 && !memcmp(g_attrs[i].uuid, uuid, 16))
			return g_attrs[i].h;
	return fallback;
}
static uint16_t findCccdAfter(uint16_t valueHandle, uint16_t fallback)
{
	for (uint16_t i = 0; i < g_nattrs; i++) {
		if (g_attrs[i].h <= valueHandle)
			continue;
		if (!g_attrs[i].is128 && g_attrs[i].uuid[0] == 0x02 &&
		    g_attrs[i].uuid[1] == 0x29)
			return g_attrs[i].h;
		if (!g_attrs[i].is128 &&
		    g_attrs[i].uuid[1] == 0x28) // next declaration / service
			break;
	}
	return fallback;
}

struct WriteCtx {
	ble_gattc_write_params_t p;
};
static uint32_t doWrite(void *c)
{
	return sd_ble_gattc_write(g_conn, &((WriteCtx *)c)->p);
}

static bool writeReq(uint16_t h, const uint8_t *d, uint16_t n)
{
	WriteCtx x;
	memset(&x, 0, sizeof x);
	x.p.write_op = BLE_GATT_OP_WRITE_REQ;
	x.p.handle = h;
	x.p.len = n;
	x.p.p_value = d;
	g_rsp.done = false;
	if (sdRetry(doWrite, &x) != NRF_SUCCESS || !waitRsp(2000))
		return false;
	return g_rsp.status == BLE_GATT_STATUS_SUCCESS;
}

static bool writeCmd(uint16_t h, const uint8_t *d, uint16_t n)
{
	WriteCtx x;
	memset(&x, 0, sizeof x);
	x.p.write_op = BLE_GATT_OP_WRITE_CMD;
	x.p.handle = h;
	x.p.len = n;
	x.p.p_value = d;
	uint32_t err = NRF_ERROR_RESOURCES;
	for (int i = 0;
	     i < 100 && (err == NRF_ERROR_RESOURCES || err == NRF_ERROR_BUSY);
	     i++) {
		err = sd_ble_gattc_write(g_conn, &x.p);
		if (err != NRF_SUCCESS)
			delay(5);
	}
	return err == NRF_SUCCESS;
}

// Send one 0x15 pairing command and wait for its notification. Returns the response length (0 = none).
static uint16_t pairCmd(uint16_t hWrite, uint8_t sub, const uint8_t *payload,
			uint8_t plen, uint8_t *resp)
{
	uint8_t c[8 + 32];
	c[0] = 0x15;
	c[1] = 0x91;
	c[2] = 0x01;
	c[3] = sub;
	c[4] = 0x00;
	c[5] = plen;
	c[6] = 0x00;
	c[7] = 0x00;
	memcpy(c + 8, payload, plen);
	char hx[2 * 40 + 1];
	hexs(hx, sizeof hx, c, 8 + plen);
	say("PAIR -> %s", hx);
	g_hvx = false;
	if (!writeCmd(hWrite, c, 8 + plen)) {
		say("PAIR write failed");
		return 0;
	}
	uint32_t t0 = millis();
	while (millis() - t0 < 2000 && linkUp() && !g_abort) {
		pollInput();
		if (g_hvx) {
			uint16_t n = g_hvxLen;
			memcpy(resp, g_hvx_data, n);
			char rx[2 * 64 + 1];
			hexs(rx, sizeof rx, resp, n > 64 ? 64 : n);
			say("PAIR <- 0x%04x %s", g_hvxHandle, rx);
			g_hvx = false;
			if (n >= 4 && resp[0] == 0x15 && resp[3] == sub)
				return n;
			// some other notification (input report etc.): keep waiting
		}
		delay(1);
	}
	say("PAIR no response to sub 0x%02x", sub);
	return 0;
}

static bool nintendoPairAndEncrypt()
{
	uint16_t hWrite = findValue(UUID_CMD_WRITE, 0x0014);
	uint16_t hResp = findValue(UUID_CMD_RESP, 0x001A);
	uint16_t hCccd = findCccdAfter(hResp, (uint16_t)(hResp + 1));
	say("PAIR cmd write 0x%04x, response 0x%04x (CCCD 0x%04x)", hWrite,
	    hResp, hCccd);
	uint8_t on[2] = { 0x01, 0x00 };
	if (!writeReq(hCccd, on, 2))
		say("PAIR enabling notifications failed (status 0x%04x)",
		    g_rsp.status);

	ble_gap_addr_t own;
	sd_ble_gap_addr_get(&own);
	uint8_t resp[256];

	// 01: host address (twice, as the console sends it)
	uint8_t p1[14] = { 0x00, 0x02 };
	memcpy(p1 + 2, own.addr, 6);
	memcpy(p1 + 8, own.addr, 6);
	if (!pairCmd(hWrite, 0x01, p1, sizeof p1, resp))
		return false;

	// 04: A1 -> B1; LTK = A1 ^ B1 (little-endian, as libjoycon2 stores it)
	uint8_t p4[17] = { 0x00 };
	uint8_t a1[16];
	sd_rand_application_vector_get(a1, 16);
	memcpy(p4 + 1, a1, 16);
	uint16_t n = pairCmd(hWrite, 0x04, p4, sizeof p4, resp);
	if (n < 25)
		return false;
	uint8_t ltk[16];
	for (int i = 0; i < 16; i++)
		ltk[i] = a1[i] ^ resp[9 + i];
	char hx[33];
	hexs(hx, sizeof hx, resp + 9, 16);
	say("PAIR B1 = %s", hx);
	hexs(hx, sizeof hx, ltk, 16);
	say("PAIR LTK = %s", hx);

	// 02: challenge, check the controller's AES-128 answer against our LTK
	uint8_t p2[17] = { 0x00 };
	uint8_t ch[16];
	sd_rand_application_vector_get(ch, 16);
	memcpy(p2 + 1, ch, 16);
	n = pairCmd(hWrite, 0x02, p2, sizeof p2, resp);
	if (n >= 25) {
		nrf_ecb_hal_data_t ecb;
		for (int i = 0; i < 16; i++) {
			ecb.key[i] = ltk[15 - i];
			ecb.cleartext[i] = ch[15 - i];
		}
		if (sd_ecb_block_encrypt(&ecb) == NRF_SUCCESS)
			say("PAIR challenge answer %s",
			    memcmp(ecb.ciphertext, resp + 9, 16) ? "DIFFERS" :
								   "matches");
	}

	// 03: commit
	pairCmd(hWrite, 0x03, (const uint8_t *)"\x00", 1, resp);

	// LL encryption with the LTK (EDIV 0, Rand 0)
	ble_gap_master_id_t mid;
	memset(&mid, 0, sizeof mid);
	ble_gap_enc_info_t ei;
	memset(&ei, 0, sizeof ei);
	memcpy(ei.ltk, ltk, 16);
	ei.ltk_len = 16;
	g_secDone = false;
	uint32_t err = sd_ble_gap_encrypt(g_conn, &mid, &ei);
	if (err != NRF_SUCCESS) {
		say("ENC sd_ble_gap_encrypt err 0x%lx", (unsigned long)err);
		return false;
	}
	uint32_t t0 = millis();
	while (!g_secDone && linkUp() && millis() - t0 < 4000 && !g_abort) {
		pollInput();
		delay(2);
	}
	if (!g_secDone) {
		say("ENC no security update (link %s, reason 0x%02x)",
		    linkUp() ? "up" : "down", g_discReason);
		return false;
	}
	say("ENC link security level %u", g_secLevel);
	return g_secLevel >= 2;
}

static void probeReads(const char *phase)
{
	char tag[24];
	ble_uuid_t c3 = { 0, BLE_UUID_TYPE_UNKNOWN };
	ble_uuid128_t base;
	memcpy(base.uuid128, UUID_CACHE_C3, 16);
	if (sd_ble_uuid_vs_add(&base, &c3.type) == NRF_SUCCESS) {
		c3.uuid = (uint16_t)(UUID_CACHE_C3[12] |
				     (UUID_CACHE_C3[13] << 8));
		snprintf(tag, sizeof tag, "%s.cache_c3", phase);
		readByType(tag, c3);
	} else {
		say("RESULT %s.cache_c3 could not register the UUID", phase);
	}
	ble_uuid_t dbh = { 0x2B2A, BLE_UUID_TYPE_BLE };
	snprintf(tag, sizeof tag, "%s.db_hash", phase);
	readByType(tag, dbh);
	snprintf(tag, sizeof tag, "%s.h0007", phase);
	readOne(tag, 0x0007);
}

static void disconnectNow()
{
	if (linkUp())
		sd_ble_gap_disconnect(
			g_conn, BLE_HCI_REMOTE_USER_TERMINATED_CONNECTION);
	uint32_t t0 = millis();
	while (linkUp() && millis() - t0 < 1000)
		delay(5);
}

static void runProbe(bool pair, uint16_t pid)
{
	g_abort = false;
	g_nseen = 0;
	g_targetPid = pid;
	g_conn = BLE_CONN_HANDLE_INVALID;
	if (pid)
		say("SCAN for PID 0x%04x - press the controller's sync button now (60 s)",
		    pid);
	else
		say("SCAN for any Switch 2 controller - press its sync button now (60 s)");
	g_wantConnect = true;
	g_scanning = true;
	Bluefruit.Scanner.start(0);
	uint32_t t0 = millis();
	while (!linkUp() && millis() - t0 < 60000) {
		pollInput();
		for (uint8_t i = 0; i < g_nseen; i++)
			if (!g_seen[i].printed) {
				Seen &s = g_seen[i];
				s.printed = true;
				say("SEEN %02x:%02x:%02x:%02x:%02x:%02x type %u PID 0x%04x rssi %d",
				    s.addr[5], s.addr[4], s.addr[3], s.addr[2],
				    s.addr[1], s.addr[0], s.type, s.pid,
				    s.rssi);
			}
		if (g_abort)
			break;
		delay(5);
	}
	g_scanning = false;
	g_wantConnect = false;
	Bluefruit.Scanner.stop();
	if (!linkUp()) {
		say(g_abort ? "ABORTED" :
			      "SCAN timed out - no matching controller");
		return;
	}
	say("CONNECTED (handle %u)", g_conn);
	delay(300);

	probeReads("plain");
	if (!linkUp() || g_abort)
		goto done;

	{
		BLEConnection *conn = Bluefruit.Connection(g_conn);
		if (conn && conn->requestMtuExchange(247))
			say("MTU %u", conn->getMtu());
	}
	dumpTable();
	if (g_secRequest)
		say("NOTE the controller sent an SMP Security Request");
	if (!linkUp() || g_abort)
		goto done;

	if (pair) {
		if (nintendoPairAndEncrypt()) {
			probeReads("encrypted");
		} else {
			say("PAIR/ENC did not complete");
		}
	}
done:
	if (!linkUp())
		say("DISCONNECTED by the controller (reason 0x%02x)",
		    g_discReason);
	disconnectNow();
	say("DONE");
}

void setup()
{
	USBDevice.setProductDescriptor("OpenPuck NS2 GATT Probe");
	usb_web.begin();
	Serial.begin(115200);
	for (int i = 0; i < 200 && !USBDevice.mounted(); i++)
		delay(10);

	Bluefruit.configCentralConn(247, BLE_GAP_EVENT_LENGTH_DEFAULT, 4, 4);
	Bluefruit.begin(0, 1);
	Bluefruit.autoConnLed(false);
	Bluefruit.setEventCallback(evtCb);
	Bluefruit.Central.setConnectCallback(connCb);
	Bluefruit.Scanner.setRxCallback(scanCb);
	Bluefruit.Scanner.restartOnDisconnect(false);
	Bluefruit.Scanner.setInterval(160, 80);
	Bluefruit.Scanner.useActiveScan(false);
	say("READY ns2_gatt_probe - commands: s=probe GC, p=probe GC + Nintendo pairing, o/k=Pro 2, l/j=Joy-Con 2 L/R, a/q=any PID, x=abort, "
	    "b=bootloader, r=replay");
}

void loop()
{
	pollInput();
	char c = g_pending;
	g_pending = 0;
	if (c == 's' || c == 'p')
		runProbe(c == 'p', 0x2073);
	else if (c == 'o' || c == 'k')
		runProbe(c == 'k', 0x2069);
	else if (c == 'l')
		runProbe(false, 0x2067); // Joy-Con 2 (L)
	else if (c == 'j')
		runProbe(false, 0x2066); // Joy-Con 2 (R)
	else if (c == 'a' || c == 'q')
		runProbe(c == 'q', 0);
	delay(5);
}
