"""Steam's view of a controller that goes quiet: the 0x79 connection report and the 0xB4 answer.

A short radio fade must not close and reopen the controller in the running game (upstream PR #354), the two answers
must never contradict each other, and a power-off must still disconnect at once. Runs the shipped per-slot block of
SteamPuckController::task() and the shipped 0xB4 answer.

  python3 tests/steam_conn/run.py
"""
import re
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
s = (R / "OpenPuck/puck_hid.cpp").read_text(encoding="utf-8")
cut = lambda a, b: s[s.index(a):s.index(b, s.index(a))]
top = cut("static volatile unsigned long g_powerOffMs", "// The controller persists IMU mode")
task = cut("\t// Per-slot 0x79/0x7B: each connected", "\n}\n")
b4 = s[s.index("case IBEX_CMD_DONGLE_GET_WIRELESS_STATE:"):]
b4 = b4[b4.index("S.resp[1] = 0x01;"):b4.index("S.resp_len")]
up = re.search(r"#define RF_LINK_UP_MS \w+", (R / "OpenPuck/bonds.h").read_text(encoding="utf-8")).group(0)
resend = re.search(r"#define DISC_RESEND_MS \w+", s).group(0)

src = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#define NSLOT 4
#define RSSI_DBM_OFFSET 0
""" + up + "\n" + resend + r"""
static unsigned long now = 100000;
static unsigned long millis() { return now; }
struct { bool used; } g_slot[NSLOT];
static unsigned long g_connReplyMs[NSLOT], g_steamAliveMs;
static uint8_t g_battery[NSLOT], g_batteryState[NSLOT], g_linkRssi[NSLOT];
static bool g_xbox, grace, saidOff, usbUp = true;
static bool rfChannelHandoffHostGrace(int) { return grace; }
[[maybe_unused]] static bool rfSlotSaidOff(int) { return saidOff; }
struct Hid { bool ready() { return true; } } hid[NSLOT];
struct { bool mounted() { return usbUp; } } USBDevice;
static void hapLogAdd(uint8_t, uint8_t, const uint8_t *, uint8_t) {}
static int shown[NSLOT], edges[NSLOT]; // what the host was last told, and how often it changed
static bool usbTxHid(Hid *h, uint8_t rid, const uint8_t *p, unsigned)
{
	const int i = (int)(h - hid);
	if (rid == 0x79 && shown[i] != p[0]) {
		shown[i] = p[0];
		edges[i]++;
	}
	return true;
}
""" + top + "static void task()\n{\n" + task + "\n}\n" + r"""
static int b4(int slot)
{
	struct { uint8_t resp[64]; } S;
	""" + b4 + r"""
	return S.resp[2];
}
// slot 0 answers until t0, then stays silent; returns the silence at which the host is told it left
static unsigned long lost()
{
	const unsigned long t0 = now;
	while (shown[0] == 2 && now - t0 < 5000) {
		now += 5;
		task();
		assert(b4(0) == shown[0]); // never two answers
	}
	return now - t0;
}
static void connect()
{
	for (int i = 0; i < 600; i++) { // past any power-off hold
		now += 5;
		g_connReplyMs[0] = now;
		task();
	}
	assert(shown[0] == 2 && b4(0) == 2);
}

int main()
{
	g_slot[0].used = true;
	connect();
	// a fade of 0.9 s changes nothing for the host
	edges[0] = 0;
	for (int i = 0; i < 180; i++) {
		now += 5;
		task();
		assert(shown[0] == 2 && b4(0) == 2);
	}
	connect();
	assert(edges[0] == 0);
	// a real loss is reported after 1 s, once
	const unsigned long t = lost();
	assert(t >= 1000 && t <= 1010);
	assert(edges[0] == 1);
	// a controller that isn't shown as connected gets no hold: silence older than the link window stays "gone"
	g_connReplyMs[0] = now - 700;
	task();
	assert(shown[0] == 1 && b4(0) == 1);
	// one live reply connects it
	g_connReplyMs[0] = now;
	task();
	assert(shown[0] == 2 && b4(0) == 2);
	// power-off order: at once, and the replies that trail it don't bring the controller back
	connect();
	puckNotePowerOff(0);
	assert(b4(0) == 1); // before the loop ran
	for (int i = 0; i < 200; i++) {
		task();
		assert(shown[0] == 1 && b4(0) == 1);
		now += 5;
		g_connReplyMs[0] = now;
	}
	connect();
	puckNotePowerOff(0xFF);
	task();
	assert(shown[0] == 1 && b4(0) == 1);
	// the controller switched itself off (F2): the link window only, no hold on top
	connect();
	saidOff = true;
	assert(lost() <= RF_LINK_UP_MS + 5);
	saidOff = false;
	// a planned channel move keeps it, an unpaired or absent slot is never connected, nor is Xbox mode
	connect();
	grace = true;
	now += 3000;
	task();
	assert(shown[0] == 2 && b4(0) == 2);
	grace = false;
	connect();
	assert(b4(-1) == 1 && b4(NSLOT) == 1 && b4(1) == 1);
	g_xbox = true;
	assert(b4(0) == 1);
	puts("steam_conn: ok");
}
"""
with tempfile.TemporaryDirectory() as td:
    p = Path(td) / "t.cpp"
    p.write_text(src, encoding="utf-8")
    subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(p), "-o", td + "/t"], check=True)
    subprocess.run([td + "/t"], check=True)
