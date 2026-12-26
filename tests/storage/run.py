from pathlib import Path
import gzip,subprocess,sys,tempfile
r=Path(__file__).resolve().parents[2]
here=Path(__file__).resolve().parent
update_golden='--update-golden' in sys.argv
s=(r/'OpenPuck/storage.cpp').read_text().replace('0xED000','(uintptr_t)testFlash')
healthy=gzip.decompress((r/'tests/lfs_check/healthy.bin.gz').read_bytes())
healthyArr='static const uint8_t healthyImage[]={'+','.join(str(b) for b in healthy)+'};\n'
test='''
#include <cassert>
#include <algorithm>
bool mountOk=false,failWrite=false,failRead=false,failRename=false;
int formats=0,erases=0;
std::map<std::string,std::vector<uint8_t>> files;
InternalFileSystem InternalFS;
uint32_t testFlash[7168];
int main(){
 // flash LittleFS could not walk is erased and initialized
 std::fill(testFlash,testFlash+7168,0xFFFFFFFF);testFlash[100]=0;
 assert(storageBegin());assert(erases==7);assert(formats==1);assert(g_storageState==4);
 assert(std::all_of(testFlash,testFlash+7168,[](uint32_t w){return w==0xFFFFFFFF;}));
 // blank flash is initialized, a mounted one is left alone
 mountOk=false;erases=0;formats=0;
 assert(storageBegin());assert(erases==0);assert(formats==1);assert(g_storageState==2);
 assert(storageBegin());assert(formats==1);assert(g_storageState==1);
 // a sound image that does not mount keeps its data
 memcpy(testFlash,healthyImage,sizeof healthyImage);mountOk=false;formats=0;
 assert(!storageBegin());assert(erases==0);assert(formats==0);assert(g_storageState==0);
 assert(memcmp(testFlash,healthyImage,sizeof healthyImage)==0);
 mountOk=true;assert(storageBegin());assert(g_storageState==1);assert(erases==0);
 const uint8_t old[]={1,2,3};const uint8_t next[]={8,9,10,11};
 files["/cfg.bin"]={old,old+3};
 failWrite=true;assert(!storageWriteFile("/cfg.bin","/cfg.tmp",next,4));
 assert(files["/cfg.bin"]==std::vector<uint8_t>(old,old+3));assert(g_storageState==3);
 failWrite=false;failRead=true;assert(!storageWriteFile("/cfg.bin","/cfg.tmp",next,4));
 assert(files["/cfg.bin"]==std::vector<uint8_t>(old,old+3));
 failRead=false;failRename=true;assert(!storageWriteFile("/cfg.bin","/cfg.tmp",next,4));
 assert(files["/cfg.bin"]==std::vector<uint8_t>(old,old+3));
 failRename=false;assert(storageWriteFile("/cfg.bin","/cfg.tmp",next,4));
 assert(files["/cfg.bin"]==std::vector<uint8_t>(next,next+4));assert(g_storageState==1);
 files["/bonds.bin"]={old,old+3};failWrite=true;
 assert(!storageWriteFile("/bonds.bin","/bonds.tmp",next,4));
 assert(files["/bonds.bin"]==std::vector<uint8_t>(old,old+3));
 // a new file exists (empty) before its rename, so the rename replaces an entry instead of adding one
 failWrite=false;failRename=true;assert(!files.count("/lizard_map3.bin"));
 assert(!storageWriteFile("/lizard_map3.bin","/lizard.tmp",next,4));
 assert(files.count("/lizard_map3.bin")&&files["/lizard_map3.bin"].empty());
 failRename=false;assert(storageWriteFile("/lizard_map3.bin","/lizard.tmp",next,4));
 assert(files["/lizard_map3.bin"]==std::vector<uint8_t>(next,next+4));
 // the busy flag that gates the between-flush controller poll (flash_yield.cpp) is down after every save
 assert(!storageBusy());
}
'''
with tempfile.TemporaryDirectory() as td:
 p=Path(td)/'test.cpp';p.write_text(s+healthyArr+test)
 subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(r/'tests/storage/stubs'),'-I'+str(r/'OpenPuck'),str(p),str(r/'OpenPuck/lfs_check.cpp'),'-o',td+'/test'],check=True)
 subprocess.run([td+'/test'],check=True,env={'ASAN_OPTIONS':'detect_leaks=0'})
# flash_yield.cpp only runs if the link wraps both core entry points that can write a flash page back
mk=(r/'Makefile').read_text();fy=(r/'OpenPuck/flash_yield.cpp').read_text()
for sym in ('flash_nrf5x_write','flash_nrf5x_flush'):
 assert '-Wl,--wrap='+sym in mk, sym+' not wrapped in Makefile'
 assert '__wrap_'+sym in fy and '__real_'+sym in fy, sym+' wrapper missing'
print('Storage mount, corruption repair and interrupted-save tests passed')

# cfg.bin golden fixtures: the real struct Cfg + loadCfg (sliced verbatim out of
# config.cpp, so the test always exercises the current on-flash layout) against
# files a device wrote. The committed fixtures pin that layout: a struct Cfg
# change fails the length checks in the harness until
#   python tests/storage/run.py --update-golden
# regenerates them from the new layout.
cs=(r/'OpenPuck/config.cpp').read_text()
# haptic defaults + range helpers loadCfg's tail handling calls into
hapt=cs[cs.index('uint8_t g_abSwap = 0;'):cs.index('bool lizardHapticSet(')]
# Cfg struct, CFG_MAGIC/CFG_LEN_MIN and the ext-byte storage
cfgs=cs[cs.index('#define CFG_FILE "/cfg.bin"'):cs.index('static bool g_cfgSavePending;')]
load=cs[cs.index('void loadCfg()'):cs.index('void saveMode(')]
# Joy-Con 2 mode's own settings: loadCfg seeds the ones a file lacks from the Switch type
jc2s=cs[cs.index('uint8_t g_swDigTrig[2]'):cs.index('void captureFeedbackChord(')]
# the stored grip gate must be loaded before applyActiveType() copies g_gyroGateCfg[g_etype] into the live g_gyroGate
assert load.index('g_gyroGateCfg[i] = c.gyroGate[i]') < load.rindex('applyActiveType();'), 'gyro gate loaded after applyActiveType'
head=r'''
// cfg.bin golden-fixture harness: struct Cfg + loadCfg come from config.cpp
// (sliced in below this block), so offsets and load semantics cannot drift
// from the firmware.
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cassert>
#include <string>
#include <vector>
#include "config.h" // the real one: MODE_*, PS_*, modeValid(), ET_*, HAP_*
#include "binds.h" // bindsChordValid (CHORD_NONE) used by the loadCfg slice
#include "remap.h" // REMAP_CODE_JC2_* (the Joy-Con 2 settings' range check)
#include "settings_journal.h" // SJ_CAP_CFG (the slice asserts cfg.bin fits its journal slot)
#include "Adafruit_LittleFS.h"
#include "InternalFileSystem.h"
using namespace Adafruit_LittleFS_Namespace;

// stand-ins for the modules loadCfg reaches into; types and defaults mirror
// the real ones (triton.h, haptics.h, status_led.h, rf_link.h)
#define RUMBLE_SCALE_PCT 200u
#define RUMBLE_SCALE_MIN 10u
#define RUMBLE_SCALE_MAX 500u
#define SHORTCUT_CAPTURE 16u
#define SHORTCUT_ENABLED 32u
#define LED_MODE_MAX 4
#define RF_CHANNEL_MASK_ALL_H ((1ull << 39) - 1ull)
static const uint64_t RF_CHANNEL_MASK_DEFAULT =
	((1ull << 7) | (1ull << 8) | (1ull << 9) | (1ull << 15) | (1ull << 19) |
	 (1ull << 21) | (1ull << 24) | (1ull << 26) | (1ull << 32) | (1ull << 33) |
	 (1ull << 34) | (1ull << 35) | (1ull << 36) | (1ull << 38));

bool mountOk = true, failWrite = false, failRead = false, failRename = false;
int formats = 0;
std::map<std::string, std::vector<uint8_t>> files;
InternalFileSystem InternalFS;
// storage.cpp's reader without the settings journal (no journal record = LittleFS)
int storageReadFile(const char *path, uint8_t *buf, size_t max)
{
	File f(InternalFS);
	if (!f.open(path, FILE_O_READ))
		return -1;
	int n = f.read(buf, max);
	f.close();
	return n;
}

uint8_t g_storageState = 1;
int g_mDiv = 64, g_mFric = 94;
TypeCfg g_type[ET_COUNT] = {};
bool g_persistMode = false;
uint8_t g_debugCdc = 0;
bool g_debugCdcThisBoot = false;
uint8_t g_usbMode = 0;
uint8_t g_bootMode = 0xFF;
uint8_t g_chordBtn[3] = { MODE_LIZARD, MODE_XBOX, MODE_SW_PRO };
uint8_t g_chordDpad[4] = { MODE_PS3, MODE_DS4_GAME, MODE_PS5_GAME,
			   MODE_SW_HORI };
uint8_t g_padStickCfg[ET_COUNT][2] = {};
uint8_t g_lizKeep = 1;
uint8_t g_gyroGateCfg[ET_COUNT] = {};
uint8_t g_gyroDampBtns = 0;
uint8_t g_gyroDampPct = GYRO_DAMP_PCT_DEFAULT;
uint8_t g_gyroDampHold = GYRO_DAMP_HOLD_DEFAULT;
uint8_t g_lzGyroFlags = LZG_STYLE_YAW;
uint8_t g_lzGyroDots = 43;
uint8_t g_lzGyroSens = 10;
uint8_t g_lzGyroMix = 100;
uint8_t g_lzGyroDz = 15;
uint8_t g_lzGyroPrec = 0;
uint8_t g_hitchEnable = 0;
uint8_t g_stickDz[2] = {};
uint8_t g_stickDzOuter[2] = {};
uint8_t g_diPadFlags = 0;
uint8_t g_wakeHandoffArm = 0;
bool g_wakeHandoffBoot = false, g_wakeRearmBoot = false;
uint8_t g_wakeMod = WAKE_MOD_DEFAULT, g_wakeKey = WAKE_KEY_DEFAULT;
static uint8_t g_modePersist = 0;
bool g_isMachineInternal = false;
uint16_t g_rumbleScale = RUMBLE_SCALE_PCT;
uint8_t g_suspendOff = 1;
uint8_t g_createAsTouch = 0;
uint8_t g_trigInner = 0, g_trigOuter = 100;
uint8_t g_ledMode = 0, g_ledModeB = 0, g_ledPinA = 0xFF, g_ledPinB = 0xFF,
	g_ledActiveLevel = 0, g_ledActiveLevelB = 0;
uint8_t g_typeQamSelect[ET_COUNT] = {};
uint8_t g_shortcutFlags = SHORTCUT_ENABLED;
const uint16_t g_typeRumbleScaleDefault[ET_COUNT] = { RUMBLE_SCALE_PCT,
						      100u, RUMBLE_SCALE_PCT,
						      RUMBLE_SCALE_PCT };
uint16_t g_typeRumbleScale[ET_COUNT] = { RUMBLE_SCALE_PCT, 100u,
					 RUMBLE_SCALE_PCT,
					 RUMBLE_SCALE_PCT };
uint16_t g_hdPadScale = 100;
uint64_t g_rfChannelMask = 0;

int s_btnmapLoads = 0, s_applies = 0, s_saves = 0;
bool s_ledCalled = false;
uint8_t s_ledApplied[4] = {};
void btnmapLoad() { ++s_btnmapLoads; }
void applyActiveType() { ++s_applies; }
void saveCfg() { ++s_saves; }
void ledApplyPins(uint8_t a, uint8_t b, uint8_t al, uint8_t alb)
{
	s_ledCalled = true;
	s_ledApplied[0] = a;
	s_ledApplied[1] = b;
	s_ledApplied[2] = al;
	s_ledApplied[3] = alb;
}
bool rfChannelMaskValid(uint64_t mask)
{
	return mask != 0u && !(mask & ~RF_CHANNEL_MASK_ALL_H);
}
'''
main=r'''
// compiled defaults of the slice-defined globals, captured once so every load
// starts from a fresh boot
struct Snapshot {
	uint8_t audioHaptics, audioHapticStyle, hapticLimitKnee;
	uint16_t audioSpeaker, audioHapticGain;
	uint8_t lizardHaptic[LZH_COUNT];
	uint8_t typeHaptic[HAP_COUNT][ET_COUNT];
};
static void resetAll(const Snapshot &d)
{
	g_storageState = 1;
	g_mDiv = 64;
	g_mFric = 94;
	for (int i = 0; i < ET_COUNT; i++) {
		TypeCfg z = {};
		g_type[i] = z;
	}
	g_persistMode = false;
	g_debugCdc = 0;
	g_debugCdcThisBoot = false;
	g_usbMode = 0;
	g_bootMode = 0xFF;
	g_chordBtn[0] = MODE_LIZARD;
	g_chordBtn[1] = MODE_XBOX;
	g_chordBtn[2] = MODE_SW_PRO;
	g_chordDpad[0] = MODE_PS3;
	g_chordDpad[1] = MODE_DS4_GAME;
	g_chordDpad[2] = MODE_PS5_GAME;
	g_chordDpad[3] = MODE_SW_HORI;
	memset(g_padStickCfg, 0, sizeof g_padStickCfg);
	g_lizKeep = 1;
	memset(g_gyroGateCfg, 0, sizeof g_gyroGateCfg);
	g_gyroDampBtns = 0;
	g_gyroDampPct = GYRO_DAMP_PCT_DEFAULT;
	g_gyroDampHold = GYRO_DAMP_HOLD_DEFAULT;
	g_lzGyroFlags = LZG_STYLE_YAW;
	g_lzGyroDots = 43;
	g_lzGyroSens = 10;
	g_lzGyroMix = 100;
	g_lzGyroDz = 15;
	g_lzGyroPrec = 0;
	g_hitchEnable = 0;
	// not the default, so a load that skipped the field would show
	g_stickDz[0] = g_stickDz[1] = 7;
	g_stickDzOuter[0] = g_stickDzOuter[1] = 7;
	g_diPadFlags = 1;
	g_audioSpeakerOut = 0xEE;
	g_wakeHandoffArm = 0;
	g_wakeHandoffBoot = g_wakeRearmBoot = false;
	g_wakeMod = WAKE_MOD_DEFAULT;
	g_wakeKey = WAKE_KEY_DEFAULT;
	g_modePersist = 0;
	g_isMachineInternal = false;
	g_rumbleScale = RUMBLE_SCALE_PCT;
	g_suspendOff = 1;
	g_createAsTouch = 0;
	g_trigInner = 0;
	g_trigOuter = 100;
	g_ledMode = 0;
	g_ledModeB = 0;
	g_ledPinA = 0xFF;
	g_ledPinB = 0xFF;
	g_ledActiveLevel = 0;
	g_ledActiveLevelB = 0;
	memset(g_typeQamSelect, 0, sizeof g_typeQamSelect);
	g_shortcutFlags = SHORTCUT_ENABLED;
	for (int i = 0; i < ET_COUNT; i++)
		g_typeRumbleScale[i] = g_typeRumbleScaleDefault[i];
	g_hdPadScale = 100;
	g_rfChannelMask = 0;
	s_btnmapLoads = s_applies = s_saves = 0;
	s_ledCalled = false;
	memset(s_ledApplied, 0, sizeof s_ledApplied);
	g_audioHaptics = d.audioHaptics;
	g_audioHapticStyle = d.audioHapticStyle;
	g_hapticLimitKnee = d.hapticLimitKnee;
	g_audioSpeaker = d.audioSpeaker;
	g_audioHapticGain = d.audioHapticGain;
	memcpy(g_lizardHaptic, d.lizardHaptic, sizeof g_lizardHaptic);
	memcpy(g_typeHaptic, d.typeHaptic, sizeof g_typeHaptic);
}

// the golden "a device wrote this" image: values chosen so every load gate
// below has something to accept or reject
static std::vector<uint8_t> makeFull()
{
	Cfg c;
	memset(&c, 0xFF, sizeof c); // bytes a field never wrote read as "unset"
	c.magic = CFG_MAGIC;
	c.mode = MODE_SW_PRO;
	c.mDiv = 32;
	c.mFric = 50;
	c.rsvd0 = 0;
	c.pollU100 = (uint8_t)(POLL_US_DEFAULT / 100);
	c.persistMode = 1;
	c.bootMode = 0xFF;
	// chord targets on the NEW mode IDs: kept by the MODE_MAX=16 gate
	c.chordBtn[0] = MODE_PS5_AUTH;
	c.chordBtn[1] = MODE_SW_JC2;
	c.chordBtn[2] = MODE_XBOX360;
	c.rumbScale2 = 60; // host rumble 120%
	c.rxWin10 = 10; // legacy slot, ignored on load
	c.lizKeep = 1;
	c.isMachineInternal = 0;
	const TypeCfg t[ET_COUNT] = { { { 1, 2, 3, 4 }, 5, 1, 2, 50, 1 },
				      { { 5, 6, 7, 8 }, 18, 1, 0, 0, 1 },
				      { { 9, 10, 11, 12 }, 0, 0, 1, 20, 1 },
				      { { 13, 14, 15, 16 }, 0, 0, 1, 30, 0 } };
	for (int i = 0; i < ET_COUNT; i++)
		c.type[i] = t[i];
	c.chordDpad[0] = MODE_WAKE; // a D-pad chord rides a new ID too
	c.chordDpad[1] = MODE_PS3;
	c.chordDpad[2] = MODE_DS4_GAME;
	c.chordDpad[3] = MODE_PS5_GAME;
	// pad->stick: 3 = D-pad-on-touch (the ripps meaning of 3), 6 = the pad-mouse
	// (valid ONLY for the Switch etype, the Joy-Con 2 consumer -- padStickAllowed),
	// 8 = past PS_MAX -> ignored
	c.padStick[ET_XBOX][0] = PS_DPAD_TOUCH;
	c.padStick[ET_XBOX][1] = PS_DISABLED;
	c.padStick[ET_SWITCH][0] = 8;
	c.padStick[ET_SWITCH][1] = PS_MOUSE;
	c.padStick[ET_DS4][0] = PS_DPAD_TOUCH;
	c.padStick[ET_DS4][1] = PS_DPAD_TOUCH;
	c.padStick[ET_DS5][0] = PS_MOUSE; // per-type reject: DS5 has no pad-mouse
	c.padStick[ET_DS5][1] = PS_DPAD_CLICK;
	c.rumbleStyle = 8; // ignored on load (the style follows the mode)
	c.suspendOff = 1;
	c.ext[4] = 1; // audio haptics on
	c.ext[5] = 2; // LED mode A
	c.ext[6] = 10; // LED pin A
	c.ext[7] = 11; // LED pin B
	c.ext[8] = 0; // LED active level A
	c.ext[9] = 4; // LED mode B
	c.ext[10] = 1; // LED active level B
	c.ext[11] = 2; // DualSense haptic style
	c.ext[12] = 30; // trigger inner edge
	c.ext[13] = 60; // trigger outer edge
	c.ext[14] = 90; // limiter knee
	c.ext[15] = 50; // speaker volume (x2 on load)
	memset(c.reservedProfiles, 0, sizeof c.reservedProfiles);
	c.swDpadHaptics = 1;
	c.hdPadScale2 = 150; // HD pad scale 300%
	c.swQamSelect = 18;
	c.shortcutFlags = 62; // bits 1/2 (removed behaviors) drop -> 56
	memset(c.reservedShortcutRumble, 0, sizeof c.reservedShortcutRumble);
	memset(c.reservedTypeRumbleStyle, 0xFF,
	       sizeof c.reservedTypeRumbleStyle);
	c.typeRumbleScale2[0] = 50; // 100%
	c.typeRumbleScale2[1] = 75; // 150%
	c.typeRumbleScale2[2] = 10; // 20%
	c.typeRumbleScale2[3] = 100; // 200%
	c.typeQamSelect[0] = 5;
	c.typeQamSelect[1] = 18;
	c.typeQamSelect[2] = 0;
	c.typeQamSelect[3] = 3;
	c.createAsTouch = 1;
	memset(c.rfChannelMask, 0, sizeof c.rfChannelMask);
	c.rfChannelMask[0] = 0x01; // candidate bit 0 (channel 4)
	memset(c.typeHaptic, 0xFF, sizeof c.typeHaptic);
	c.typeHaptic[HAP_KNEE][ET_SWITCH] = 75;
	c.typeHaptic[HAP_STYLE][ET_DS5] = 2;
	c.typeHaptic[HAP_DPAD][ET_XBOX] = 1;
	c.lizardHaptic[0] = 1; // mode
	c.lizardHaptic[1] = 26; // click
	c.lizardHaptic[2] = 2; // tick
	c.lizardHaptic[3] = 28; // tick gain
	c.audioGain = 42;
	// gyro tail: one field past its gate so the load has something to reject
	c.gyroGate[ET_XBOX] = GYRO_GRIP_EITHER;
	c.gyroGate[ET_SWITCH] = GYRO_GRIP_BOTH;
	c.gyroGate[ET_DS4] = GYRO_GRIP_LEFT;
	c.gyroGate[ET_DS5] = GYRO_GATE_MAX + 1; // rejected -> GYRO_ALWAYS
	c.gyroDampBtns = GYRO_DAMP_TRIGGERS | GYRO_DAMP_BUMPERS;
	c.gyroDampPct = 40;
	c.gyroDampHold = 20;
	c.lzGyroFlags = LZG_STYLE_ROLL;
	c.lzGyroDots = 60;
	c.lzGyroSens = 25;
	c.lzGyroMix = 150;
	c.lzGyroDz = 51; // past the 50 cap -> the default 15
	c.lzGyroPrec = 30;
	c.hitchEnable = 1;
	c.wakeHandoff = 0; // no one-shot pending
	c.wakeMod = 0x01; // left Ctrl
	c.wakeKey = 0x3A; // F1
	c.stickDz[0] = 20;
	c.stickDz[1] = 51; // past the 50 cap -> off
	c.spkOut = SPK_OUT_BOTH;
	c.stickDzOuter[0] = 10;
	c.stickDzOuter[1] = 31; // past the 30 cap -> off
	// Joy-Con 2 settings: one set, one out of range (-> the Switch type's), the rest unset (-> likewise)
	c.jc2Set[J2_LED] = 77;
	c.jc2Set[J2_GYRO_GATE] = GYRO_GATE_MAX + 1;
	// the Switch type's digital triggers: click off, point out of range (-> the default)
	c.swDigTrig[0] = 0;
	c.swDigTrig[1] = DTRIG_PCT_MAX + 1;
	// boot guard: only the low nibble is the count
	c.bootGuard = 0x12;
	c.diPadFlags = DI_PAD_CENTER_CLICK;
	return std::vector<uint8_t>((uint8_t *)&c, (uint8_t *)&c + sizeof c);
}

static void die(const char *what, const char *file, size_t got, size_t want)
{
	fprintf(stderr,
		"cfgtest: %s is %zu bytes, expected %zu -- struct Cfg changed; "
		"regenerate with: python tests/storage/run.py --update-golden\n",
		file, got, want);
	exit(2);
	(void)what;
}

static std::vector<uint8_t> readFx(const std::string &path)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) {
		fprintf(stderr,
			"cfgtest: %s missing (regenerate with: python tests/storage/run.py --update-golden)\n",
			path.c_str());
		exit(2);
	}
	std::vector<uint8_t> v;
	uint8_t buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof buf, f)) > 0)
		v.insert(v.end(), buf, buf + n);
	fclose(f);
	return v;
}

static void writeFx(const std::string &path, const std::vector<uint8_t> &v)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f) {
		fprintf(stderr, "cfgtest: cannot write %s\n", path.c_str());
		exit(2);
	}
	fwrite(v.data(), 1, v.size(), f);
	fclose(f);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: cfgtest <fixtures-dir> [--write-golden]\n");
		return 2;
	}
	const std::string dir = argv[1];
	const bool write = argc > 2 && std::string(argv[2]) == "--write-golden";

	// the C1 contract this file pins
	assert(MODE_MAX == 27);
	assert(modeValid(MODE_PS5_AUTH) && modeValid(MODE_SW_JC2) &&
	       modeValid(MODE_XBOX360) && modeValid(MODE_WAKE));
	assert(modeValid(MODE_SW_PRO2_BLE) && modeValid(MODE_SW_PRO2_USB) &&
	       modeValid(MODE_GC_ADAPTER) && modeValid(MODE_NSO_GC_USB) &&
	       modeValid(MODE_NSO_GC_BLE) && !modeValid(28));
	assert(modeValid(MODE_XBOX_SX) && modeValid(MODE_XBOX_ELITE2) &&
	       modeValid(MODE_PS5_EDGE) && modeValid(MODE_PS5_EDGE_GAME) &&
	       modeValid(MODE_XBOX_SX_CLEAN) && modeValid(MODE_XBOX_ELITE2_CLEAN));
	assert(PS_DPAD_TOUCH == 3 && PS_MOUSE == 6 && PS_TOUCH_FULL == 7 &&
	       PS_MAX == 7);

	// golden images built through the REAL struct
	std::vector<uint8_t> full = makeFull();
	std::vector<uint8_t> shortf(full.begin(), full.begin() + CFG_LEN_MIN);
	std::vector<uint8_t> blank(sizeof(Cfg), 0xFF);
	if (write) {
		writeFx(dir + "/cfg_v30_full.bin", full);
		writeFx(dir + "/cfg_v30_short.bin", shortf);
		writeFx(dir + "/cfg_blank.bin", blank);
	}
	// the committed fixtures must pin the CURRENT layout
	std::vector<uint8_t> fullFx = readFx(dir + "/cfg_v30_full.bin");
	std::vector<uint8_t> shortFx = readFx(dir + "/cfg_v30_short.bin");
	std::vector<uint8_t> blankFx = readFx(dir + "/cfg_blank.bin");
	if (fullFx.size() != sizeof(Cfg))
		die("layout", "cfg_v30_full.bin", fullFx.size(), sizeof(Cfg));
	if (shortFx.size() != (size_t)CFG_LEN_MIN)
		die("layout", "cfg_v30_short.bin", shortFx.size(), (size_t)CFG_LEN_MIN);
	if (blankFx.size() != sizeof(Cfg))
		die("layout", "cfg_blank.bin", blankFx.size(), sizeof(Cfg));

	Snapshot d;
	d.audioHaptics = g_audioHaptics;
	d.audioHapticStyle = g_audioHapticStyle;
	d.hapticLimitKnee = g_hapticLimitKnee;
	d.audioSpeaker = g_audioSpeaker;
	d.audioHapticGain = g_audioHapticGain;
	memcpy(d.lizardHaptic, g_lizardHaptic, sizeof d.lizardHaptic);
	memcpy(d.typeHaptic, g_typeHaptic, sizeof d.typeHaptic);

	// ---- full file: every field loads ----
	resetAll(d);
	files["/cfg.bin"] = fullFx;
	loadCfg();
	assert(g_usbMode == MODE_SW_PRO);
	assert(g_mDiv == 32 && g_mFric == 50);
	assert(g_chordBtn[0] == MODE_PS5_AUTH && g_chordBtn[1] == MODE_SW_JC2 &&
	       g_chordBtn[2] == MODE_XBOX360);
	assert(g_chordDpad[0] == MODE_WAKE && g_chordDpad[1] == MODE_PS3 &&
	       g_chordDpad[2] == MODE_DS4_GAME &&
	       g_chordDpad[3] == MODE_PS5_GAME);
	assert(g_padStickCfg[ET_XBOX][0] == PS_DPAD_TOUCH &&
	       g_padStickCfg[ET_XBOX][1] == PS_DISABLED);
	assert(g_padStickCfg[ET_SWITCH][0] == 0 && // 8 > PS_MAX -> default
	       g_padStickCfg[ET_SWITCH][1] == PS_MOUSE);
	assert(g_padStickCfg[ET_DS4][0] == PS_DPAD_TOUCH &&
	       g_padStickCfg[ET_DS4][1] == PS_DPAD_TOUCH);
	assert(g_padStickCfg[ET_DS5][0] == 0 && // PS_MOUSE: per-type reject -> default
	       g_padStickCfg[ET_DS5][1] == PS_DPAD_CLICK);
	assert(g_rumbleScale == 120);
	assert(g_lizKeep == 1);
	assert(g_type[ET_XBOX].back[0] == 1 && g_type[ET_XBOX].ledBright == 50);
	assert(g_type[ET_SWITCH].qamMap == 18 &&
	       g_type[ET_SWITCH].padHaptics == 0);
	assert(g_type[ET_DS4].ledBright == 20 && g_type[ET_DS5].rumble == 0);
	assert(g_hdPadScale == 300);
	assert(g_jc2Set[J2_LED] == 77);
	assert(g_jc2Set[J2_GYRO_GATE] == g_gyroGateCfg[ET_SWITCH]);
	assert(g_jc2Set[J2_PAD_HAPTICS] == g_type[ET_SWITCH].padHaptics &&
	       g_jc2Set[J2_RUMBLE] == g_type[ET_SWITCH].rumble);
	assert(g_jc2Set[J2_HD_PAD2] == 150);
	assert(g_jc2Set[J2_QAM_SELECT] == g_typeQamSelect[ET_SWITCH]);
	assert(g_jc2Set[J2_RUMBLE_SCALE2] * 2 == g_typeRumbleScale[ET_SWITCH]);
	assert(g_jc2Set[J2_HAP + HAP_STYLE] == g_typeHaptic[HAP_STYLE][ET_SWITCH]);
	assert(g_swDigTrig[0] == 0 && g_swDigTrig[1] == DTRIG_PCT_DEFAULT);
	assert(g_bootGuard == 2);
	// an older file's Joy-Con 2 settings take the Switch type's, these included
	assert(g_jc2Set[J2_DTRIG_CLICK] == 0 && g_jc2Set[J2_DTRIG_PCT] == DTRIG_PCT_DEFAULT);
	// ... and the Pro Controller 2's USB audio starts on, as the firmware 2.x pad; field 196 sets it, 0 / 1 only
	assert(g_jc2Set[J2_PRO2_AUDIO] == 1);
	assert(g_jc2SetField[J2_PRO2_AUDIO] == 196);
	assert(g_shortcutFlags == 56);
	assert(g_typeRumbleScale[0] == 100 && g_typeRumbleScale[1] == 150 &&
	       g_typeRumbleScale[2] == 20 && g_typeRumbleScale[3] == 200);
	assert(g_typeQamSelect[0] == 5 && g_typeQamSelect[1] == 18 &&
	       g_typeQamSelect[2] == 0 && g_typeQamSelect[3] == 3);
	assert(g_createAsTouch == 1);
	assert(g_rfChannelMask == 1);
	assert(g_audioHapticGain == 42);
	assert(g_audioHaptics == 1 && g_audioHapticStyle == 2);
	assert(g_hapticLimitKnee == 90 && g_audioSpeaker == 100);
	assert(g_trigInner == 30 && g_trigOuter == 60);
	assert(g_ledMode == 2 && g_ledModeB == 4);
	assert(s_ledCalled && s_ledApplied[0] == 10 && s_ledApplied[1] == 11 &&
	       s_ledApplied[2] == 0 && s_ledApplied[3] == 1);
	assert(g_lizardHaptic[0] == 1 && g_lizardHaptic[1] == 26 &&
	       g_lizardHaptic[2] == 2 && g_lizardHaptic[3] == 28);
	assert(g_typeHaptic[HAP_KNEE][ET_SWITCH] == 75);
	assert(g_typeHaptic[HAP_STYLE][ET_DS5] == 2);
	assert(g_typeHaptic[HAP_DPAD][ET_XBOX] == 1);
	assert(g_typeHaptic[HAP_KNEE][ET_XBOX] == 90); // unset -> the live knee
	assert(g_typeHaptic[HAP_STYLE][ET_SWITCH] == AUDIO_STYLE_WAVE);
	assert(g_gyroGateCfg[ET_XBOX] == GYRO_GRIP_EITHER &&
	       g_gyroGateCfg[ET_SWITCH] == GYRO_GRIP_BOTH &&
	       g_gyroGateCfg[ET_DS4] == GYRO_GRIP_LEFT &&
	       g_gyroGateCfg[ET_DS5] == GYRO_ALWAYS); // 5 past the gate
	assert(g_gyroDampBtns == (GYRO_DAMP_TRIGGERS | GYRO_DAMP_BUMPERS) &&
	       g_gyroDampPct == 40 && g_gyroDampHold == 20);
	assert(g_lzGyroFlags == LZG_STYLE_ROLL && g_lzGyroDots == 60 &&
	       g_lzGyroSens == 25 && g_lzGyroMix == 150);
	assert(g_lzGyroDz == 15); // 51 past the cap -> the default
	assert(g_lzGyroPrec == 30);
	assert(g_hitchEnable == 1);
	assert(g_wakeMod == 0x01 && g_wakeKey == 0x3A);
	assert(g_stickDz[0] == 20 && g_stickDz[1] == 0);
	assert(g_stickDzOuter[0] == 10 && g_stickDzOuter[1] == 0);
	assert(g_diPadFlags == DI_PAD_CENTER_CLICK);
	assert(g_audioSpeakerOut == SPK_OUT_BOTH);
	assert(!g_wakeHandoffBoot && !g_wakeRearmBoot);
	assert(!g_debugCdcThisBoot);
	assert(s_btnmapLoads == 1 && s_applies == 1 && s_saves == 0);
	assert(jc2SetField(196, 0) && g_jc2Set[J2_PRO2_AUDIO] == 0);
	assert(!jc2SetField(196, 2) && g_jc2Set[J2_PRO2_AUDIO] == 0);
	assert(jc2SetField(196, 1) && g_jc2Set[J2_PRO2_AUDIO] == 1);

	// ---- wake one-shots: honored for this boot, consumed (one rewrite) ----
	{
		std::vector<uint8_t> v = fullFx;
		Cfg *pc = (Cfg *)v.data();
		pc->wakeHandoff = 0xA5;
		resetAll(d);
		files["/cfg.bin"] = v;
		loadCfg();
		assert(g_wakeHandoffBoot && !g_wakeRearmBoot);
		assert(g_wakeHandoffArm == 0 && s_saves == 1);
		pc->wakeHandoff = 0xC3;
		resetAll(d);
		files["/cfg.bin"] = v;
		loadCfg();
		assert(!g_wakeHandoffBoot && g_wakeRearmBoot && s_saves == 1);
		pc->wakeHandoff = 7; // a stray value: not honored, still scrubbed
		resetAll(d);
		files["/cfg.bin"] = v;
		loadCfg();
		assert(!g_wakeHandoffBoot && !g_wakeRearmBoot && s_saves == 1);
		// an invalid key keeps the default; a wake mode persisted by an older build boots the last real mode
		pc->wakeHandoff = 0;
		pc->wakeKey = 0xF0;
		pc->persistMode = 1;
		pc->mode = MODE_WAKE;
		resetAll(d);
		files["/cfg.bin"] = v;
		loadCfg();
		assert(g_wakeKey == WAKE_KEY_DEFAULT && g_usbMode == 0);
	}

	// ---- short file: the head loads, the tail stays at defaults ----
	resetAll(d);
	files["/cfg.bin"] = shortFx;
	loadCfg();
	assert(g_usbMode == MODE_SW_PRO);
	assert(g_mDiv == 32);
	assert(g_chordBtn[0] == MODE_PS5_AUTH && g_chordBtn[1] == MODE_SW_JC2 &&
	       g_chordBtn[2] == MODE_XBOX360);
	assert(g_rumbleScale == 120);
	assert(g_lizKeep == 1);
	// the tail never reached the file: every tail gate keeps its default
	assert(g_chordDpad[0] == MODE_PS3 && g_chordDpad[1] == MODE_DS4_GAME &&
	       g_chordDpad[2] == MODE_PS5_GAME &&
	       g_chordDpad[3] == MODE_SW_HORI);
	for (int i = 0; i < ET_COUNT; i++)
		assert(g_padStickCfg[i][0] == 0 && g_padStickCfg[i][1] == 0);
	assert(g_hdPadScale == 100);
	assert(g_audioHapticGain == 0);
	assert(g_audioHapticStyle == d.audioHapticStyle);
	assert(g_hapticLimitKnee == d.hapticLimitKnee);
	assert(g_shortcutFlags == SHORTCUT_ENABLED);
	// a pre-tail file has no per-type strength, so the legacy global seeds
	// every type (the documented migration in config.cpp's loadCfg)
	for (int i = 0; i < ET_COUNT; i++)
		assert(g_typeRumbleScale[i] == 120);
	assert(g_typeQamSelect[0] == 0 && g_typeQamSelect[1] == 0 &&
	       g_typeQamSelect[2] == 0 && g_typeQamSelect[3] == 0);
	assert(g_rfChannelMask == RF_CHANNEL_MASK_DEFAULT);
	assert(g_createAsTouch == 0);
	for (int k = 0; k < LZH_COUNT; k++)
		assert(g_lizardHaptic[k] == d.lizardHaptic[k]);
	// the gyro tail never reached the file either: compiled defaults
	for (int i = 0; i < ET_COUNT; i++)
		assert(g_gyroGateCfg[i] == GYRO_ALWAYS);
	assert(g_gyroDampBtns == 0 && g_gyroDampPct == GYRO_DAMP_PCT_DEFAULT &&
	       g_gyroDampHold == GYRO_DAMP_HOLD_DEFAULT);
	assert(g_lzGyroFlags == LZG_STYLE_YAW && g_lzGyroDots == 43 &&
	       g_lzGyroSens == 10 && g_lzGyroMix == 100 && g_lzGyroDz == 15 &&
	       g_lzGyroPrec == 0);
	assert(g_hitchEnable == 0); // hitch moves stay opt-in on an older file
	// no stick deadzone on an older file: sticks behave as before
	assert(g_stickDz[0] == 0 && g_stickDz[1] == 0);
	assert(g_stickDzOuter[0] == 0 && g_stickDzOuter[1] == 0);
	assert(g_diPadFlags == 0); // DirectInput pads keep holding on an older file
	// an older file: the speaker stays on the grips if it was on, else the trackpad default
	assert(g_audioSpeakerOut ==
	       (g_audioSpeaker ? SPK_OUT_GRIPS : SPK_OUT_PADS));
	assert(g_wakeMod == WAKE_MOD_DEFAULT && g_wakeKey == WAKE_KEY_DEFAULT &&
	       !g_wakeHandoffBoot && !g_wakeRearmBoot);
	assert(!s_ledCalled);
	// a pre-tail file forces one rewrite (the missing ext region is added)
	assert(s_saves == 1);

	// ---- blank flash (all 0xFF): magic mismatch -> everything default ----
	resetAll(d);
	files["/cfg.bin"] = blankFx;
	loadCfg();
	assert(g_usbMode == 0);
	assert(g_chordBtn[0] == MODE_LIZARD && g_chordBtn[1] == MODE_XBOX &&
	       g_chordBtn[2] == MODE_SW_PRO);
	assert(g_chordDpad[0] == MODE_PS3 && g_chordDpad[1] == MODE_DS4_GAME &&
	       g_chordDpad[2] == MODE_PS5_GAME &&
	       g_chordDpad[3] == MODE_SW_HORI);
	assert(g_mDiv == 64 && g_mFric == 94);
	for (int i = 0; i < ET_COUNT; i++)
		assert(g_padStickCfg[i][0] == 0 && g_padStickCfg[i][1] == 0);
	assert(g_rumbleScale == RUMBLE_SCALE_PCT);
	assert(g_shortcutFlags == SHORTCUT_ENABLED);
	assert(g_rfChannelMask == RF_CHANNEL_MASK_DEFAULT);
	assert(g_audioHapticGain == 0);
	assert(g_lizKeep == 1);
	assert(g_typeHaptic[HAP_KNEE][ET_XBOX] == d.hapticLimitKnee);
	// all-0xFF is an unset gyro tail too: compiled defaults
	for (int i = 0; i < ET_COUNT; i++)
		assert(g_gyroGateCfg[i] == GYRO_ALWAYS);
	assert(g_gyroDampBtns == 0 && g_gyroDampPct == GYRO_DAMP_PCT_DEFAULT);
	assert(g_lzGyroFlags == LZG_STYLE_YAW && g_lzGyroDz == 15);
	assert(g_lizardHaptic[0] == d.lizardHaptic[0] &&
	       g_lizardHaptic[1] == d.lizardHaptic[1] &&
	       g_lizardHaptic[2] == d.lizardHaptic[2] &&
	       g_lizardHaptic[3] == d.lizardHaptic[3]);
	assert(!g_debugCdcThisBoot);
	assert(!s_ledCalled);
	assert(s_saves == 0);

	// ---- right magic but shorter than CFG_LEN_MIN: a layout change, rejected
	std::vector<uint8_t> stub(fullFx.begin(),
				  fullFx.begin() + CFG_LEN_MIN - 1);
	resetAll(d);
	files["/cfg.bin"] = stub;
	loadCfg();
	assert(g_usbMode == 0 && g_mDiv == 64);
	assert(g_chordBtn[0] == MODE_LIZARD);
	assert(s_saves == 0);

	// ---- no cfg.bin at all: defaults, and nothing to consume ----
	resetAll(d);
	files.erase("/cfg.bin");
	loadCfg();
	assert(g_usbMode == 0 && g_mDiv == 64);
	assert(g_chordBtn[0] == MODE_LIZARD);
	assert(s_saves == 0);
	return 0;
}
'''
test2=head+hapt+jc2s+cfgs+load+main
with tempfile.TemporaryDirectory() as td:
 p=Path(td)/'cfgtest.cpp';p.write_text(test2)
 subprocess.run(['g++','-std=c++11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(r/'tests/storage/stubs'),'-I'+str(r/'OpenPuck'),str(p),'-o',td+'/cfgtest'],check=True)
 if update_golden:
  (here/'fixtures').mkdir(exist_ok=True)
 subprocess.run([td+'/cfgtest',str(here/'fixtures')]+(['--write-golden'] if update_golden else []),check=True,env={'ASAN_OPTIONS':'detect_leaks=0'})
print('cfg.bin golden fixture load tests passed'+(' (fixtures regenerated)' if update_golden else ''))
