# WebUSB fields 170..188 and 232/233 (advanced settings) and the 0xBC readback: the field block and the frame builder are
# sliced verbatim out of webusb_config.cpp and run against stubs, so range checks and the frame layout stay pinned.
from pathlib import Path
import subprocess, tempfile

root = Path(__file__).resolve().parents[2]
web = (root / 'OpenPuck/webusb_config.cpp').read_text()
cfg_h = (root / 'OpenPuck/config.h').read_text()
a = web.index('\t\t\t\t// fields 170..188: advanced settings')
b = web.index('\t\t\t\tswitch (f) {\n\t\t\t\t// the Switch-only D-pad', a)
field = web[a:b]
fa = web.index('#define ADV_FRAME_LEN')
fb = web.index('// 0xBD: Joy-Con 2 mode', fa)
frame = web[fa:fb]
defs = cfg_h[cfg_h.index('#define GYRO_ALWAYS 0'):cfg_h.index('extern uint8_t g_hitchEnable;')]
defs = '\n'.join(l for l in defs.splitlines() if not l.startswith('extern') and not l.startswith('\tg_'))

src = '''#include <cassert>
#include <cstdint>
#include <cstring>
#define ET_COUNT 4
''' + defs + '''
uint8_t g_gyroGateCfg[ET_COUNT] = {}, g_gyroGate = 0, g_etype = 1;
uint8_t g_gyroDampBtns = 0, g_gyroDampPct = GYRO_DAMP_PCT_DEFAULT, g_gyroDampHold = GYRO_DAMP_HOLD_DEFAULT;
uint8_t g_lzGyroFlags = 0, g_lzGyroDots = 43, g_lzGyroSens = 10, g_lzGyroMix = 100, g_lzGyroDz = 15, g_lzGyroPrec = 0;
uint8_t g_hitchEnable = 0, g_hostSetting = 0;
uint8_t g_wakeMod = 0x04, g_wakeKey = 0x13;
#define STICK_DZ_MAX 50
uint8_t g_stickDz[2] = {};
#define STICK_DZ_OUTER_MAX 30
uint8_t g_stickDzOuter[2] = {};
static inline bool wakeKeyValid(uint8_t k) { return k >= 0x04u && k <= 0xE7u; }
bool g_blobRequest = false, g_advRequest = false;
int saves = 0;
void saveCfgSoon() { ++saves; }
int applies = 0;
// the gyro gate field refreshes the live mirrors (config.cpp; Joy-Con 2 mode is not active here)
void applyActiveType() { ++applies; g_gyroGate = g_gyroGateCfg[g_etype]; }
bool kbmFwSetHostSetting(uint8_t v) { if (v > 2) return false; g_hostSetting = v; return true; }
uint8_t kbmFwHostByte() { return (uint8_t)(1u | (g_hostSetting << 2) | (3u << 4)); }
static uint8_t s_out[64]; static unsigned s_outLen = 0;
unsigned tud_vendor_write_available() { return 64; }
struct { void write(const uint8_t *p, uint16_t n) { memcpy(s_out, p, n); s_outLen = n; } void flush() {} } usb_web;
''' + frame + '''
static uint8_t buf[8]; static uint8_t n;
static void field(uint8_t f, uint8_t v)
{
	buf[0] = 0x02; buf[1] = f; buf[2] = v; n = 3; const uint8_t need = 3;
	do { // continue = handled (leaves the loop)
''' + field + '''
		assert(0 && "field not handled");
	} while (0);
}
int main()
{
	// grip gate: per type, the active type's live copy follows, out of range refused
	field(170, GYRO_GRIP_BOTH); assert(g_gyroGateCfg[0] == GYRO_GRIP_BOTH && g_gyroGate == 0);
	field(171, GYRO_GRIP_LEFT); assert(g_gyroGateCfg[1] == GYRO_GRIP_LEFT && g_gyroGate == GYRO_GRIP_LEFT);
	field(171, GYRO_GATE_MAX + 1); assert(g_gyroGateCfg[1] == GYRO_GRIP_LEFT);
	assert(saves == 2 && !g_advRequest && g_blobRequest && n == 0);
	field(174, GYRO_DAMP_ALL); assert(g_gyroDampBtns == GYRO_DAMP_ALL);
	field(174, 0x80); assert(g_gyroDampBtns == GYRO_DAMP_ALL);
	field(175, 101); assert(g_gyroDampPct == GYRO_DAMP_PCT_DEFAULT); field(175, 0); assert(g_gyroDampPct == 0);
	field(176, GYRO_DAMP_HOLD_MAX + 1); assert(g_gyroDampHold == GYRO_DAMP_HOLD_DEFAULT);
	field(176, GYRO_DAMP_HOLD_MAX); assert(g_gyroDampHold == GYRO_DAMP_HOLD_MAX);
	field(177, 3); assert(g_lzGyroFlags == 0); // style 3 does not exist
	field(177, LZG_STYLE_PLAYER | LZG_INVERT_Y); assert(g_lzGyroFlags == (LZG_STYLE_PLAYER | LZG_INVERT_Y));
	field(178, 3); field(178, 201); assert(g_lzGyroDots == 43); field(178, 200); assert(g_lzGyroDots == 200);
	field(179, 0); assert(g_lzGyroSens == 10); field(179, 100); assert(g_lzGyroSens == 100);
	field(180, 201); assert(g_lzGyroMix == 100); field(180, 0); assert(g_lzGyroMix == 0);
	field(181, 51); assert(g_lzGyroDz == 15); field(181, 50); assert(g_lzGyroDz == 50);
	field(182, 101); assert(g_lzGyroPrec == 0); field(182, 100); assert(g_lzGyroPrec == 100);
	field(183, 2); assert(g_hitchEnable == 0); field(183, 1); assert(g_hitchEnable == 1);
	int before = saves;
	field(184, 3); assert(g_hostSetting == 0); field(184, 2); assert(g_hostSetting == 2);
	assert(saves == before); // the host setting is saved by kbm_fw, not cfg.bin
	// wake hotkey: any modifier but the 0xFF unset fill, keys limited to the defined keyboard usages
	field(185, 0xFF); assert(g_wakeMod == 0x04); field(185, 0); assert(g_wakeMod == 0);
	field(185, 0x05); assert(g_wakeMod == 0x05);
	field(186, 0x03); field(186, 0xE8); assert(g_wakeKey == 0x13); field(186, 0x3A); assert(g_wakeKey == 0x3A);
	assert(saves == before + 3);
	// stick deadzones, percent, 0..STICK_DZ_MAX per stick
	field(187, 51); assert(g_stickDz[0] == 0); field(187, 12); assert(g_stickDz[0] == 12);
	field(188, 50); assert(g_stickDz[1] == 50 && g_stickDz[0] == 12);
	assert(saves == before + 5);
	// outer stick deadzones, fields 232/233, 0..STICK_DZ_OUTER_MAX
	field(232, 31); assert(g_stickDzOuter[0] == 0); field(232, 8); assert(g_stickDzOuter[0] == 8);
	field(233, 30); assert(g_stickDzOuter[1] == 30 && g_stickDzOuter[0] == 8);
	assert(g_stickDz[0] == 12 && g_stickDz[1] == 50); // the inner ones untouched
	assert(saves == before + 7);
	webusbSendAdvanced();
	const uint8_t want[24] = { 0xBC, 22, 1, GYRO_GRIP_BOTH, GYRO_GRIP_LEFT, 0, 0, GYRO_DAMP_ALL, 0, GYRO_DAMP_HOLD_MAX,
				   LZG_STYLE_PLAYER | LZG_INVERT_Y, 200, 100, 0, 50, 100, 1, 2, 0x05, 0x3A, 12, 50, 8, 30 };
	assert(s_outLen == sizeof want && memcmp(s_out, want, sizeof want) == 0);
	return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
	p = Path(td) / 'test.cpp'
	p.write_text(src)
	subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-variable', '-fsanitize=address,undefined', str(p), '-o', td + '/test'], check=True)
	subprocess.run([td + '/test'], check=True, env={'ASAN_OPTIONS': 'detect_leaks=0'})
print('Advanced WebUSB fields 170..188, 232/233 and the 0xBC readback frame tests passed')
