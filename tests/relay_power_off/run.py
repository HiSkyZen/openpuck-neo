"""A power-off order must not outlive the connection it was given on.

"off!" (0x9F) is relayed as a burst, and a slot's relay ring is flushed only
while its controller answers polls. What the controller did not live to
receive, or a whole burst queued while it was already off (host sleep), used
to wait there and switched it off again right after its next power-on.

Runs the shipped ring code (haptics.cpp) under rf_link's flush gate against a
controller that dies on "off!", and checks rf_link / the Joy-Con 2 coex path
void the order at the power-off reply (F2) and at a new connection.

  python3 tests/relay_power_off/run.py
"""

import re
import subprocess
import tempfile
from pathlib import Path

R = Path(__file__).resolve().parents[2]
h = (R / "OpenPuck/haptics.cpp").read_text(encoding="utf-8")


def cut(a, b):
    i = h.index(a)
    return h[i:h.index(b, i)]


code = (cut("struct RelayMsg {", "volatile uint16_t g_ringFault")
        + "uint16_t g_ringFault, g_relayDrops;\n"
        + "static bool relayIsPcm(const RelayMsg &m) { return m.isHaptic && m.rid == 0x88; }\n"
        + cut("bool relayEnqueue(uint8_t rid", "#if OPK_DIAG_CAPTURE")
        + cut("void hapticSendShutdown(uint8_t slot)", "// Minimum send interval")
        + cut("static bool hapticPopRelayFrame(", "// Coex-side export"))

src = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#define NSLOT 4
#define RELAY_MAXP 63u
#define RELAY_CMD_MAXP 60u
#define HAPTIC_SHUTDOWN_SHOTS 3u
#define IBEX_CMD_TURN_OFF_CONTROLLER 0x9F
enum { FR_RELAY, FR_RINGF, FR_OFF };
struct { bool used; } g_slot[NSLOT];
struct { uint32_t evicted; } g_pcmDiag;
uint8_t g_relayOp = 0xE3;
static uint32_t __get_PRIMASK() { return 0; }
static void __set_PRIMASK(uint32_t) {}
static void __disable_irq() {}
static uint32_t micros() { return 0; }
static void faultDiagTrace(int, uint16_t) {}
static void puckNotePowerOff(uint8_t) {}
bool relayEnqueue(uint8_t, const uint8_t *, uint8_t, bool, uint8_t = 0xFF,
		  bool = false);
void hapticSendShutdown(uint8_t slot = 0xFF);
''' + code + r'''
static bool ctlOn[NSLOT], replied[NSLOT], linked[NSLOT];
static int offs[NSLOT], sets[NSLOT];
// rf_link doPoll: flush only after an answered poll, then poll
static void poll(uint8_t s, bool announce)
{
	bool died = false;
	for (int i = 0; replied[s] && i < 2; i++) {
		uint8_t p[80], n = 0;
		if (!hapticPopRelayFrame(s, p, &n, sizeof p, nullptr, nullptr))
			break;
		if (!ctlOn[s])
			continue;
		if (p[2] == 0x01 && p[3] == 0x9F && !memcmp(p + 5, "off!", 4)) {
			offs[s]++;
			ctlOn[s] = false;
			died = true;
			break;
		}
		sets[s] += p[3] == 0x87;
	}
	const bool f2 = died && announce;
	replied[s] = ctlOn[s] || f2;
	if (f2)
		relayDropPowerOff(s);
	if (ctlOn[s] && !linked[s])
		relayDropPowerOff(s); // new connection
	linked[s] = ctlOn[s];
}
static void polls(uint8_t s, bool announce)
{
	for (int i = 0; i < 20; i++)
		poll(s, announce);
}
int main()
{
	g_slot[0].used = g_slot[1].used = true;
	for (int announce = 0; announce < 2; announce++) {
		// linked, then switched off by the host
		ctlOn[0] = ctlOn[1] = true;
		polls(0, announce);
		polls(1, announce);
		offs[0] = offs[1] = 0;
		hapticSendShutdown(0);
		polls(0, announce);
		polls(1, announce);
		assert(!ctlOn[0] && offs[0] == 1 && ctlOn[1]);
		// first power-on: it stays on
		ctlOn[0] = true;
		polls(0, announce);
		assert(ctlOn[0]);
		// already off when the host goes to sleep
		ctlOn[0] = false;
		polls(0, announce);
		hapticSendShutdown();
		polls(0, announce);
		polls(1, announce);
		assert(!ctlOn[1] && offs[1] == 1);
		ctlOn[0] = ctlOn[1] = true;
		polls(0, announce);
		polls(1, announce);
		assert(ctlOn[0] && ctlOn[1]);
	}
	// an order given now still works, and other commands survive the void
	const uint8_t set[3] = { 9, 0, 0 };
	relayEnqueue(0x87, set, 3, false, 0);
	hapticSendShutdown(0);
	relayDropPowerOff(0);
	relayEnqueue(0x87, set, 3, false, 0);
	polls(0, false);
	assert(ctlOn[0] && sets[0] == 2);
	hapticSendShutdown(0);
	polls(0, false);
	assert(!ctlOn[0]);
	// a full, wrapped ring
	for (int i = 0; i < 40; i++)
		hapticSendShutdown(1);
	relayDropPowerOff(1);
	uint8_t p[80], n;
	assert(!hapticPopRelayFrame(1, p, &n, sizeof p, nullptr, nullptr));
	relayDropPowerOff(NSLOT);
	puts("relay_power_off: OK");
}
'''
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    (td / "t.cpp").write_text(src)
    subprocess.run(["g++", "-std=c++14", "-Wall", "-Wno-unused-function", "-O1",
                    "-fsanitize=address,undefined", str(td / "t.cpp"),
                    "-o", str(td / "t")], check=True)
    subprocess.run([str(td / "t")], check=True)

# the callers: a new connection and the controller's power-off reply, on both radio paths
for name in ("rf_link.cpp", "jc2_esb_coex.cpp"):
    t = re.sub(r"//[^\n]*", "", (R / "OpenPuck" / name).read_text(encoding="utf-8"))
    t = re.sub(r"\s+", " ", t)
    assert re.search(r"relayDropPowerOff\(\(uint8_t\)\w+\); hapticOnReconnect\(", t), \
        f"{name}: a new connection keeps old power-off orders"
    assert re.search(r"== 0xF2u?\) (\{ )?relayDropPowerOff\(", t), \
        f"{name}: F2 keeps the rest of the burst"
