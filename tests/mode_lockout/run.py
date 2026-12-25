"""Mode lockout guard: a sealed puck (USB is the only way in) must never be left booting a mode without WebUSB while
the mode shortcuts are off and "remember last mode" is on.

Checks the rule itself (config.h modeHasWebUsb / persistLocksOut, every mode), the guard and saveMode (config.cpp,
compiled with stubs), that every write path and boot call the guard, that setup() gates WebUSB on the same list,
and that the panel's NO_WEBUSB fallback (panel/status.js) is that list too and the panel defers to the firmware."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(__file__).resolve().parents[2]
fw = root / 'OpenPuck'
cfg_h = (fw / 'config.h').read_text(encoding='utf-8')
cfg_cpp = (fw / 'config.cpp').read_text(encoding='utf-8')
wb = (fw / 'webusb_config.cpp').read_text(encoding='utf-8')
sys.path.insert(0, str(root / 'tests/webusb_fields'))
import link  # the shipped field setter, linked
ino = (fw / 'OpenPuck.ino').read_text(encoding='utf-8')
status_js = (root / 'panel/status.js').read_text(encoding='utf-8')
app_js = (root / 'panel/app.js').read_text(encoding='utf-8')


def func(src, sig):
    a = src.index(sig)
    b = src.index('\n}\n', a) + 3
    return src[a:b]


# ---- the panel's fallback list is the firmware's ----
m = re.search(r'export const NO_WEBUSB = new Set\(\[([\d, ]+)\]\)', status_js)
assert m, 'panel/status.js NO_WEBUSB not found'
panel_no_web = sorted(int(x) for x in m.group(1).split(','))

a = cfg_h.index('#define MODE_STEAM 0')
b = cfg_h.index('#define PERSIST_GUARD_NONE')
rules = cfg_h[a:b]
guard_defs = '\n'.join(l for l in cfg_h[b:].splitlines()[:5] if l.startswith('#define PERSIST_GUARD_'))

helpers = func(cfg_cpp, 'uint8_t persistedModeNow(void)') + func(cfg_cpp, 'bool persistModeGuard(uint8_t mode, uint8_t why)') + \
    func(cfg_cpp, 'void saveMode(uint8_t m)')

src = '''#include <stdint.h>
#include <stdio.h>
#include <cassert>
#include <initializer_list>
#define SHORTCUT_ENABLED 32u
''' + rules + guard_defs + '''
uint8_t g_usbMode = 0, g_modePersist = 0, g_bootMode = 0xFF, g_shortcutFlags = SHORTCUT_ENABLED,
	g_persistGuard = PERSIST_GUARD_NONE;
bool g_persistMode = false;
int saves = 0;
void saveCfg() { ++saves; }
''' + helpers + '''
int main()
{
	// print the no-WebUSB list for the panel comparison
	for (int m = 0; m <= MODE_MAX; m++)
		if (modeValid(m) && !modeHasWebUsb(m))
			printf("%d ", m);
	putchar(10);
	// the rule: all three conditions, nothing less
	for (int m = 0; m <= MODE_MAX; m++) {
		if (!modeValid(m))
			continue;
		const bool web = modeHasWebUsb(m);
		assert(persistLocksOut(true, false, m) == !web);
		assert(!persistLocksOut(true, true, m));
		assert(!persistLocksOut(false, false, m));
	}
	assert(modeHasWebUsb(MODE_STEAM) && modeHasWebUsb(MODE_LIZARD) && modeHasWebUsb(MODE_SW_JC2));
	assert(!modeHasWebUsb(MODE_XBOX_SX) && !modeHasWebUsb(MODE_WAKE) && !modeHasWebUsb(MODE_PS5_GAME));
	// the Nintendo USB modes are clean (Pro Controller 2 USB, GameCube Adapter, NSO GameCube USB); their Bluetooth
	// twins keep the puck's own USB, WebUSB included
	assert(!modeHasWebUsb(MODE_SW_PRO2_USB) && !modeHasWebUsb(MODE_GC_ADAPTER) && !modeHasWebUsb(MODE_NSO_GC_USB));
	assert(modeHasWebUsb(MODE_SW_PRO2_BLE) && modeHasWebUsb(MODE_NSO_GC_BLE));
	for (int m : { MODE_SW_PRO2_USB, MODE_GC_ADAPTER, MODE_NSO_GC_USB }) {
		assert(modeValid(m) && persistLocksOut(true, false, m) && !persistLocksOut(true, true, m));
		// switching into one with the shortcuts off makes it one-shot, so the next reset is back in a WebUSB mode
		g_usbMode = MODE_STEAM; g_persistMode = true; g_shortcutFlags = 0; g_bootMode = 0xFF;
		g_persistGuard = PERSIST_GUARD_NONE;
		saveMode((uint8_t)m);
		assert(!g_persistMode && g_bootMode == m && g_persistGuard == PERSIST_GUARD_SWITCH);
	}
	saves = 0;
	g_bootMode = 0xFF;

	// mode switch into a no-WebUSB mode with shortcuts off: remembered -> one-shot, reason recorded
	g_usbMode = MODE_STEAM; g_persistMode = true; g_shortcutFlags = 0;
	saveMode(MODE_XBOX_SX);
	assert(!g_persistMode && g_bootMode == MODE_XBOX_SX && g_usbMode == MODE_STEAM);
	assert(g_persistGuard == PERSIST_GUARD_SWITCH && saves == 1);

	// same switch with the shortcuts on: remembered as before, no reason
	g_bootMode = 0xFF; g_persistMode = true; g_shortcutFlags = SHORTCUT_ENABLED; g_persistGuard = PERSIST_GUARD_NONE;
	saveMode(MODE_XBOX_SX);
	assert(g_persistMode && g_usbMode == MODE_XBOX_SX && g_bootMode == 0xFF && g_persistGuard == PERSIST_GUARD_NONE);

	// a WebUSB mode is remembered with the shortcuts off
	g_usbMode = MODE_STEAM; g_shortcutFlags = 0;
	saveMode(MODE_XBOX);
	assert(g_persistMode && g_usbMode == MODE_XBOX && g_persistGuard == PERSIST_GUARD_NONE);

	// wake is never remembered, and the guard looks at the real personality behind it
	g_usbMode = MODE_WAKE; g_modePersist = MODE_PS5_GAME; g_persistMode = true; g_shortcutFlags = 0;
	assert(persistedModeNow() == MODE_PS5_GAME);
	assert(persistModeGuard(persistedModeNow(), PERSIST_GUARD_BOOT) && !g_persistMode &&
	       g_persistGuard == PERSIST_GUARD_BOOT);
	assert(!persistModeGuard(MODE_XBOX_SX, PERSIST_GUARD_SAVE)); // already off: nothing to do
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
    p = Path(td) / 'test.cpp'
    p.write_text(src)
    subprocess.run(['g++', '-std=c++11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', str(p), '-o',
                    td + '/test'], check=True)
    out = subprocess.run([td + '/test'], check=True, capture_output=True, text=True,
                         env={'ASAN_OPTIONS': 'detect_leaks=0'}).stdout
fw_no_web = sorted(int(x) for x in out.split())
assert fw_no_web == panel_no_web, f'panel NO_WEBUSB {panel_no_web} != firmware modeHasWebUsb {fw_no_web}'

# ---- every write path and boot run the guard (whitespace-insensitive: clang-format wraps these) ----
def ns(x):
    return re.sub(r'\s+', '', x)


save_cfg = ns(func(cfg_cpp, 'void saveCfg()'))
assert ns('persistModeGuard(persistedModeNow(), PERSIST_GUARD_SAVE)') in save_cfg, 'saveCfg must run the guard'
assert ns('c.persistGuard = g_persistGuard') in save_cfg
load_cfg = ns(func(cfg_cpp, 'void loadCfg()'))
assert ns('persistModeGuard(persistedModeNow(), PERSIST_GUARD_BOOT)') in load_cfg, 'loadCfg must run the guard at boot'
assert load_cfg.index(ns('g_shortcutFlags = c.shortcutFlags')) < load_cfg.index('PERSIST_GUARD_BOOT'), (
    'the boot guard must run after the shortcut flags are loaded')
setter = '''#include <cassert>
#include <stdint.h>
#include "webusb_fields.h"
extern bool g_persistMode, g_touchpadDisabled;
extern uint8_t g_persistGuard, g_shortcutFlags;
int guards = 0;
uint8_t seenWhy = 0;
uint8_t persistedModeNow(void) { return 5; }
bool persistModeGuard(uint8_t mode, uint8_t why)
{
	assert(mode == 5 && g_persistGuard == 0); // the user's own choice clears the old reason first
	seenWhy = why;
	++guards;
	return false;
}
int main()
{
	uint8_t page = 0;
	g_persistGuard = 2;
	webusbSetField(16, 1, &page);
	assert(guards == 1 && g_persistMode && seenWhy == WHY);
	g_persistGuard = 2;
	webusbSetField(240, 0, &page);
	assert(guards == 2 && g_shortcutFlags == 0 && seenWhy == WHY);
}
'''
why = re.search(r'#define PERSIST_GUARD_SAVE (\w+)', cfg_h).group(1)
with tempfile.TemporaryDirectory() as td:
    p = Path(td) / 'setter.cpp'
    p.write_text(setter.replace('WHY', why))
    link.build(p, td + '/setter')
    subprocess.run([td + '/setter'], check=True, env={'ASAN_OPTIONS': 'detect_leaks=0'})
assert ns('p[254] = (uint8_t)(0x80u | (g_persistGuard & 3u));') in ns(wb), 'blob p[254] must advertise the guard'

# ---- setup() gates WebUSB on the same list ----
assert ns('s_dynWantWebusb = modeHasWebUsb(g_usbMode);') in ns(ino)
assert ns('if (!puckMode && modeHasWebUsb(g_usbMode)) usb_web.begin();') in ns(ino)

# ---- the panel reads the firmware's verdict back instead of writing its own ----
assert re.search(r'fwGuard\s*=.*\[252\]\s*&\s*0x80', app_js), 'panel must key off blob p[254] bit 7'
assert 'if(lockoutRisk && !fwGuard)' in app_js, 'panel must leave field 16 to a firmware that guards it'
print('Mode lockout guard tests passed')
