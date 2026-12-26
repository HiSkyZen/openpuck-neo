// config.h -- USB-presentation modes + persisted, runtime-tunable settings.
//
// One puck speaks the SAME RF protocol no matter which USB face it wears; only the USB enumeration and the
// input-report mapping change. The active face is g_usbMode, persisted to flash (cfg.bin). Tunables here are
// set over the CDC console (serial_console.cpp) and the WebUSB panel (webusb_config.cpp) and likewise persist.
#pragma once
#include <stdint.h>

// Diagnostics: one build flag each, all off by default. Turn on only the one a diagnosis needs, e.g.
//   make uf2 EXTRA_FLAGS="-DOPK_DIAG_CAPTURE=1"
// Several run on the usbd task (every TinyUSB callback) or hold RAM; switched on together they once
// overflowed the usbd stack and ran the puck out of memory at boot.
//  OPK_DIAG_CAPTURE      ring of host->controller commands, frames sent to the controller and link edges,
//                        read by the panel's capture view (WebUSB ops 0x05/0x06) and the console "H" dump.
//                        Logs from the usbd task. OPK_HAPLOG_N entries of 24 B (default 1024, 24 KB).
//  OPK_DIAG_HID_LOG      serial echo of host HID OUTPUT/SET/GET reports and pairing/bond changes.
//                        Serial.printf ON the usbd task (200-500 B of its stack each): pair with care.
//  OPK_DIAG_FC           serial log of Steam's feature commands, queued from the usbd task and printed from
//                        loop(); console "FC" toggles it
//  OPK_DIAG_PCM          grip PCM stream counters frame (WebUSB op 0x35), for tools/switch_hd_test.py --diag
//  OPK_DIAG_LOOP_TIMING  per-section loop() timing (slowest section and loop period) for the panel
#ifdef OPK_LOG
#error "OPK_LOG was split into per-diagnostic flags: use the OPK_DIAG_* flag you need (config.h)"
#endif
#ifndef OPK_DIAG_CAPTURE
#define OPK_DIAG_CAPTURE 0
#endif
#ifndef OPK_DIAG_HID_LOG
#define OPK_DIAG_HID_LOG 0
#endif
#ifndef OPK_DIAG_FC
#define OPK_DIAG_FC 0
#endif
#ifndef OPK_DIAG_PCM
#define OPK_DIAG_PCM 0
#endif
#ifndef OPK_DIAG_LOOP_TIMING
#define OPK_DIAG_LOOP_TIMING 0
#endif

// Build-time FACTORY RESET (recovery build). 0 (default) = normal. -DOPK_FACTORY_RESET=1 wipes ALL persistent
// storage (cfg.bin + bonds.bin) ONCE -- on the first boot after flashing -- then persists normally. A git-hash
// tag file (written after the wipe) records that this build already reset, so subsequent boots skip it. Flashing
// a DIFFERENT build re-triggers the one-time wipe. Re-pair the controller after the reset. See factoryResetOnce().
#ifndef OPK_FACTORY_RESET
#define OPK_FACTORY_RESET 0
#endif

// Optional GPIO trigger wired to the HOST motherboard's front-panel power-switch header: fires a
// momentary pulse when the paired Steam Controller's STEAM button is short-pressed WHILE the host
// is off (USB not enumerated). 0 (default) = feature compiled out entirely -- no pin driven, no
// behavior change for anyone without the extra wiring. -DOPK_PWR_SWITCH=1 to enable. See
// pwr_switch.h for the pin/timing knobs.
#ifndef OPK_PWR_SWITCH
#define OPK_PWR_SWITCH 0
#endif

// ---- USB presentation modes (g_usbMode). RF poll/relay is identical across all; only USB enumeration +
//      report mapping differ. ----
#define MODE_STEAM 0 // Valve puck; auto-lizard when Steam closed
#define MODE_XBOX 1 // XInput + right-pad mouse
#define MODE_SW_HORI 2 // HORIPAD (Switch console whitelist)
#define MODE_LIZARD \
	3 // Puck HID; always keyboard+mouse (ignores Steam heartbeat)
#define MODE_SW_PRO 4 // Nintendo Switch Pro Controller (057E:2009) + gyro
// Sony DualSense (054C:0CE6) + gyro + split trackpad (+ wake mouse + WebUSB panel)
#define MODE_PS5 5
// DS4-layout generic HID gamepad + gyro (+ wake mouse + WebUSB panel)
#define MODE_HIDGYRO 6
// DualSense, CLEAN single-HID (no wake/WebUSB) so PC games classify it as PlayStation (Fortnite)
#define MODE_PS5_GAME 7
// DS4, CLEAN single-HID (no wake/WebUSB) for game PlayStation classification
#define MODE_DS4_GAME 8
// Sony DualShock 3 / Sixaxis (054C:0268) -- CLEAN single-HID so it enumerates on a REAL PS3 console (the
// console wants a bare Sixaxis HID, not a composite). Answers the PS3's GET_REPORT(0xF2/0xF5/0xEF/0x01)
// enable handshake. + gyro/accel + rumble.
#define MODE_PS3 9
// Microsoft Original Xbox Controller S (045E:0289)
#define MODE_XBOX_OG 10
// Generic DirectInput joystick -- presents EVERY analog input at once (sticks, triggers, both trackpads, gyro)
// as two DirectInput devices, for flight/space sims that bind axes through DirectInput rather than XInput.
#define MODE_DINPUT 11
// SInput: the open SDL-native gamepad protocol (docs.handheldlegend.com/s/sinput). Sticks + analog triggers +
// gyro/accel + BOTH trackpads + battery, all bound natively by SDL3 / Steam Input with no impersonation.
#define MODE_SINPUT 12
// PS5 console mode: the P5General auth handshake over a MAX3421E host-side
// adapter (upstream #342)
#define MODE_PS5_AUTH 13
// Joy-Con 2 over BLE; the pads act as a mouse (upstream #343). USB keeps
// CDC + WebUSB only -- no HID is exposed
#define MODE_SW_JC2 14
// Xbox 360 console mode with the xSM3 auth handshake (upstream #296; mode 1
// stays the PC XInput pad)
#define MODE_XBOX360 15
// Boot-keyboard-only wake personality (upstream safijari/openpuck#235, renumbered from that PR's 10,
// which collides with MODE_XBOX_OG): types the firmware smart-power-on hotkey (default Alt+P, Lenovo
// ThinkCentre) when a controller connects, then reboots back into the normal mode. One bare HID keyboard,
// no wake mouse / WebUSB / CDC, because the EC that watches the port in S5 runs a minimal USB stack.
// See mode_wake.h.
#define MODE_WAKE 16
// Switch 2 Pro Controller over BLE (PID 0x2069): libjoycon2's link layer with the Pro 2 profile, one link
#define MODE_SW_PRO2_BLE 17
// Switch 2 Pro Controller over USB (057E:2069): the genuine 5-interface device (HID, vendor bulk, UAC1). Clean: no
// wake mouse, no WebUSB; back4 + A back to Steam.
#define MODE_SW_PRO2_USB 18
// Wii U / Switch GameCube Controller Adapter (WUP-028, 057E:0337): four fixed ports from slots 0..3. Clean.
#define MODE_GC_ADAPTER 19
// Xbox Series X|S (045E:0B12) GIP / MS-GIPUSB + 4-motor impulse triggers. Every GIP mode is one device with
// the genuine pad's descriptors (gip_usb_desc.h): no wake mouse, no WebUSB; Quick Access + A back to Steam.
#define MODE_XBOX_SX 20
// Xbox Elite Wireless Controller Series 2 (045E:0B00) GIP + 4 paddles + 4-motor rumble
#define MODE_XBOX_ELITE2 21
// Sony DualSense Edge (054C:0DF2) + gyro + split trackpad + FnL/FnR/paddles (+ UAC1 audio + WebUSB)
#define MODE_PS5_EDGE 22
// DualSense Edge, CLEAN single-HID (+ UAC1 audio, no WebUSB/serial) for strict PC/console classification
#define MODE_PS5_EDGE_GAME 23
// 20 / 21 with the GIP data interface alone (gip_usb_desc.h GIP_SINGLE_FUNC_DESC_LEN): one interface instead of
// the genuine pad's three; serial differs per mode
#define MODE_XBOX_SX_CLEAN 24
#define MODE_XBOX_ELITE2_CLEAN 25
// Nintendo Switch Online GameCube Controller for Switch 2 over USB (057E:2073), 2 interfaces. Clean.
#define MODE_NSO_GC_USB 26
// the same controller over BLE (PID 0x2073), one link
#define MODE_NSO_GC_BLE 27
#define MODE_MAX 27

// The Switch 2 family: Joy-Con 2 and the Pro Controller 2 share the Joy-Con 2 settings (g_jc2Set), map kind BM_JC2,
// profile settings PS_JC2 and binds table BINDS_JC2. The GameCube family shares BM_GC / PS_GC / BINDS_GC.
static inline bool modeIsPro2(uint8_t m)
{
	return m == MODE_SW_PRO2_BLE || m == MODE_SW_PRO2_USB;
}
static inline bool modeIsSw2(uint8_t m)
{
	return m == MODE_SW_JC2 || modeIsPro2(m);
}
static inline bool modeIsGc(uint8_t m)
{
	return m == MODE_GC_ADAPTER || m == MODE_NSO_GC_USB ||
	       m == MODE_NSO_GC_BLE;
}
// the Switch 2 USB personalities (ns2_usb.h) and the BLE ones (libjoycon2)
static inline bool modeIsNs2Usb(uint8_t m)
{
	return m == MODE_SW_PRO2_USB || m == MODE_NSO_GC_USB;
}
static inline bool modeIsNs2Ble(uint8_t m)
{
	return m == MODE_SW_JC2 || m == MODE_SW_PRO2_BLE ||
	       m == MODE_NSO_GC_BLE;
}

// The "game" PlayStation modes drop the wake-mouse + WebUSB interfaces so the device is a genuine single-HID PS
// controller (some PC games -- e.g. Fortnite/UE GameInput -- refuse PS classification when extra interfaces are
// present). Cost: no config panel / host-wake while in these modes; chord back to Steam (back4 + A) for the panel.
static inline bool modeIsCleanPS(uint8_t m)
{
	return m == MODE_PS5_GAME || m == MODE_DS4_GAME || m == MODE_PS3 ||
	       m == MODE_PS5_AUTH || m == MODE_PS5_EDGE_GAME;
}

static inline bool modeIsDualSenseEdge(uint8_t m)
{
	return m == MODE_PS5_EDGE || m == MODE_PS5_EDGE_GAME;
}

static inline bool modeIsPS(uint8_t m)
{
	return m == MODE_PS5 || m == MODE_PS5_GAME || m == MODE_HIDGYRO ||
	       m == MODE_DS4_GAME || m == MODE_PS3 || m == MODE_PS5_EDGE ||
	       m == MODE_PS5_EDGE_GAME;
}

static inline bool modeIsXboxGip(uint8_t m)
{
	return m == MODE_XBOX_SX || m == MODE_XBOX_ELITE2 ||
	       m == MODE_XBOX_SX_CLEAN || m == MODE_XBOX_ELITE2_CLEAN;
}

static inline bool modeIsXboxGipSingle(uint8_t m)
{
	return m == MODE_XBOX_SX_CLEAN || m == MODE_XBOX_ELITE2_CLEAN;
}

// DirectInput and SInput report the controller as it is: sticks, triggers, buttons and gyro reach the host
// with no profile shaping (no trigger range, no gyro dampening) -- binding and tuning happen in the game / SDL.
static inline bool modeIsRawInput(uint8_t m)
{
	return m == MODE_DINPUT || m == MODE_SINPUT;
}

static inline bool modeIsXboxElite2(uint8_t m)
{
	return m == MODE_XBOX_ELITE2 || m == MODE_XBOX_ELITE2_CLEAN;
}

static inline bool modeIsPuck(uint8_t m)
{
	return m == MODE_STEAM || m == MODE_LIZARD;
}
// no mode number is held back now; kept as the one place a future gap would be declared
static inline bool modeReserved(uint8_t m)
{
	(void)m;
	return false;
}
static inline bool modeValid(uint8_t m)
{
	return m <= MODE_MAX && !modeReserved(m);
}

// Wake mode is a one-shot utility personality, not a controller: it forwards no input and enumerates as a
// bare keyboard, so setup() gates it out of the wake-mouse / WebUSB interfaces like the clean-PS modes.
static inline bool modeIsWake(uint8_t m)
{
	return m == MODE_WAKE;
}

// A mode that is safe to SWITCH into. Every allocated mode has its port now (16 = wake landed with
// mode_wake.cpp); kept as its own predicate so a future allocated-but-unported mode can be refused here
// while stored chord targets holding it still load (modeValid).
static inline bool modeSwitchable(uint8_t m)
{
	return modeValid(m);
}

// The modes that enumerate WITHOUT the WebUSB panel interface: the clean PlayStation modes, the Xbox 360 console
// mode, every Xbox GIP mode, wake mode and the Nintendo USB console modes (Pro Controller 2, GC adapter, NSO GC). The one source of truth: setup() gates usb_web on it, the lockout guard
// below reads it, and tests/mode_lockout checks that the panel's NO_WEBUSB fallback list (panel/status.js) matches.
static inline bool modeHasWebUsb(uint8_t m)
{
	return !(modeIsCleanPS(m) || m == MODE_XBOX360 || modeIsXboxGip(m) ||
		 modeIsWake(m) || modeIsNs2Usb(m) || m == MODE_GC_ADAPTER);
}

// Lockout rule. A sealed puck is reachable over USB only, so it must never boot into a mode that has no WebUSB
// while the mode shortcuts (the controller chord back to Steam) are off: with "remember last mode" on, a replug
// would land there again and nothing could reach the puck. persistLocksOut() is true exactly in that state.
static inline bool persistLocksOut(bool persist, bool modeShortcutsOn,
				   uint8_t mode)
{
	return persist && !modeShortcutsOn && !modeHasWebUsb(mode);
}
// Why the firmware last turned "remember last mode" off on its own (g_persistGuard, cfg.bin tail, blob p[254]
// bits 0..1). Sticky until the user writes field 16 or 240 again, so the panel can say why after the reboot.
// PERSIST_GUARD_SWITCH: a mode switch into a no-WebUSB mode. PERSIST_GUARD_BOOT: a stored state that would have
// locked the puck out at boot. PERSIST_GUARD_SAVE: a settings write (field 16 / 240, restore, console).
#define PERSIST_GUARD_NONE 0u
#define PERSIST_GUARD_SWITCH 1u
#define PERSIST_GUARD_BOOT 2u
#define PERSIST_GUARD_SAVE 3u
extern uint8_t g_persistGuard;
// Applies the lockout rule to `mode` (the mode a reboot would land in): clears g_persistMode and records `why`
// when it locks out. Returns true when it did. Called at every write path (saveMode, saveCfg, the WebUSB setters
// of fields 16 / 240) and at boot (loadCfg).
bool persistModeGuard(uint8_t mode, uint8_t why);
// The mode saveCfg persists (a wake trip keeps the real personality).
uint8_t persistedModeNow(void);

// ---- Emulated controller TYPES. Button-remap config (back paddles / QAM / A-B swap / trackpad haptics) is kept
//      per-type, not per-mode: the right mapping depends on what controller we present, and the variant modes of
//      one controller share it. Steam + Lizard are native puck presentations -- they forward raw input to Steam,
//      which does its own remapping -- so they are NOT emulated types (ET_NONE) and ignore this config. ----
#define ET_XBOX 0
#define ET_SWITCH 1
#define ET_DS4 2
#define ET_DS5 3
#define ET_COUNT 4
#define ET_NONE 0xFF
static inline uint8_t etypeForMode(uint8_t m)
{
	switch (m) {
	case MODE_XBOX:
	// OG Xbox Controller S shares the Xbox layout / button config minus guide button
	case MODE_XBOX_OG:
	case MODE_XBOX360:
	case MODE_XBOX_SX:
	case MODE_XBOX_ELITE2:
	case MODE_XBOX_SX_CLEAN:
	case MODE_XBOX_ELITE2_CLEAN:
		return ET_XBOX;
	case MODE_SW_HORI:
	case MODE_SW_PRO:
	case MODE_SW_JC2:
	case MODE_SW_PRO2_BLE:
	case MODE_SW_PRO2_USB:
	case MODE_GC_ADAPTER:
	case MODE_NSO_GC_USB:
	case MODE_NSO_GC_BLE:
		return ET_SWITCH;
	case MODE_HIDGYRO:
	case MODE_DS4_GAME:
	case MODE_PS3: // DS3 shares the PlayStation face layout / button config
		return ET_DS4;
	case MODE_PS5:
	case MODE_PS5_GAME:
	case MODE_PS5_AUTH:
	case MODE_PS5_EDGE:
	case MODE_PS5_EDGE_GAME:
		return ET_DS5;
	default:
		// Steam / Lizard forward raw input for the host to remap. DirectInput and SInput expose every
		// physical button as its own bindable button (paddles included), so they have nothing to remap
		// either -- binding happens in the sim / in SDL.
		return ET_NONE;
	}
}

extern uint8_t g_usbMode; // loaded from flash at boot

// true for all non-puck presentations (cached !modeIsPuck(g_usbMode))
extern bool g_xbox;
extern uint8_t g_chordBtn[3]; // back4+B/X/Y -> these modes (A always STEAM)

// back4+D-pad -> these modes, indexed CHD_LEFT/UP/RIGHT/DOWN. Same deal as g_chordBtn: configurable from the
// panel, defaults reach the console modes that have no config interface (so a controller-only route in exists).
#define CHD_LEFT 0
#define CHD_UP 1
#define CHD_RIGHT 2
#define CHD_DOWN 3
extern uint8_t g_chordDpad[4];

// Run-time toggle for Steam trackpad reporting (touch & click), flipped via
// the Back-4 + Trackpad Click chord.
extern bool g_touchpadDisabled;

// Mode persistence policy: by DEFAULT every fresh power-on/reconnect lands in STEAM mode (0). An explicit
// mode switch still works for the session via a ONE-SHOT bootMode (honored once, then cleared). g_persistMode
// instead remembers the last selected mode across reboots.
// false (default) = always boot Steam; true = boot into last mode
extern bool g_persistMode;
// one-shot: boot into this mode once then clear (!persistMode + explicit switch)
extern uint8_t g_bootMode;
// One-shot wake-mode boot markers, both persisted in Cfg.wakeHandoff (flash: this board class's bootloader
// wipes .noinit RAM on reset). g_wakeHandoffArm is what the next saveCfg writes; g_wakeHandoffBoot = this boot
// follows a wake-hotkey fire (0xA5); g_wakeRearmBoot = this MODE_WAKE boot came from the auto re-arm against a
// host already proven down (0xC3). See mode_wake.h.
extern uint8_t g_wakeHandoffArm;
extern bool g_wakeHandoffBoot;
extern bool g_wakeRearmBoot;
// MODE_WAKE hotkey: modifier bitmask (HID boot-keyboard modifier byte) + HID key usage. Default Alt+P (Lenovo
// Smart Power On); WebUSB fields 185/186, persisted in cfg.bin.
#define WAKE_MOD_DEFAULT 0x04u // KEYBOARD_MODIFIER_LEFTALT
#define WAKE_KEY_DEFAULT 0x13u // HID_KEY_P
extern uint8_t g_wakeMod, g_wakeKey;
// A byte the wake press may type: the defined HID keyboard usages, A (0x04) .. right GUI (0xE7). Shared by
// loadCfg and the WebUSB setter so the two accept policies cannot drift apart.
static inline bool wakeKeyValid(uint8_t k)
{
	return k >= 0x04u && k <= 0xE7u;
}

extern bool g_isMachineInternal;

// One-shot debug CDC. Puck mode normally DROPS the CDC serial console to free the USB endpoint its wake-mouse
// interface needs (to wake a sleeping Windows host). Arming this keeps CDC for the NEXT boot only -- dropping
// the wake mouse that boot -- to attach the serial debugger; the boot after reverts automatically.
// decision for THIS boot: true => keep CDC, skip the wake interface
extern bool g_debugCdcThisBoot;
void armDebugCdcNextBoot(); // persist the one-shot (caller reboots)

// persisted, runtime-tunable config:
extern int g_mDiv, g_mFric; // xbox/lizard mouse sensitivity divisor / friction%
// Xbox mode's trackpad mouse: the left trackpad turns the scroll wheel (profile field PSF_X_SCROLL)
extern uint8_t g_padScroll;

// Per-emulated-type button config. One entry per ET_* type. back[] = paddle L4,R4,L5,R5 -> button codes
// (0..15 standard, 16=PS Touch Click, 17=PS5 Mute, 18=Switch Capture/Screenshot). qamMap = QAM (3 dots)
// physical button -> same code space (0 = default/unmapped). abSwap = swap A/B and X/Y (Nintendo layout).
// padHaptics = PAD_HAPTICS_*: ON keeps the controller's autonomous trackpad haptics, OFF disables them for
// this type, CLICK holds the autonomous engine off (no movement ticks) and has the puck pulse each pad click.
// rumble = 1 enables host rumble relay (default), 0 silences it for this type.
// ledBright = LED brightness sent to the controller on connect: 0 = no override (controller default),
// 1-100 = brightness %. Steam sets brightness each session; emulated modes never do, so the controller
// comes up at full brightness. Setting a value here preserves the preferred brightness across mode switches.
struct TypeCfg {
	uint8_t back[4];
	uint8_t qamMap;
	uint8_t abSwap;
	uint8_t padHaptics;
	uint8_t ledBright;
	uint8_t rumble;
};
extern TypeCfg g_type[ET_COUNT];
// what g_type starts as, and what a mapping profile resets to
extern const TypeCfg g_typeDefault[ET_COUNT];
// Per-type grip rumble strength (percent). g_rumbleScale is the active type's live copy (applyActiveType); an
// edit to it is kept with rumbleStoreActive(). The rumble style is not a setting: applyActiveType picks HD
// Emulation in Switch Pro mode and Normal everywhere else.
extern uint16_t g_typeRumbleScale[ET_COUNT];
// what each type starts with, and what a config that predates its own value falls back to
extern const uint16_t g_typeRumbleScaleDefault[ET_COUNT];
void rumbleStoreActive();

// What touching a trackpad does, per emulated type: {left pad, right pad}. PS_OFF is the mode's own use of the
// pad (the touchpad, the Xbox right pad's mouse, nothing in the Switch modes); PS_DISABLED ignores the touch
// altogether. While a pad mapped to a stick is touched its coordinates drive that stick; releasing it
// re-centers the stick (the physical stick still drives it whenever the pad is untouched). The pad's CLICK is
// its own button in the profile's map, not part of this. Kept OUTSIDE TypeCfg so the on-flash Cfg layout only
// grows in its tail -- an existing cfg.bin still loads and keeps every other setting.
#define PS_OFF 0
#define PS_LEFT 1
#define PS_RIGHT 2
#define PS_DPAD_TOUCH 3
#define PS_DPAD_CLICK 4
#define PS_DISABLED 5
// The pad drives a mouse cursor (the Joy-Con 2 mode's pad-mouse). Upstream #343
// numbered its mouse 3, which here is PS_DPAD_TOUCH, so it moved to 6.
#define PS_MOUSE 6
// The pad reports as a touchpad contact across the WHOLE PlayStation touchpad (its x spans the full width)
// instead of its own half. Only the PlayStation types have a touchpad.
#define PS_TOUCH_FULL 7
#define PS_MAX 7
// The pad-mouse's only consumer is the Joy-Con 2 mode (etype SWITCH); on the PlayStation/
// Xbox types the value would silently disable the pad instead (audit #2, finding 8), so
// every padStick write/load gate goes through this per-type check.
static inline bool padStickAllowed(uint8_t et, uint8_t v)
{
	if (v == PS_TOUCH_FULL)
		return et == ET_DS4 || et == ET_DS5;
	return v <= PS_MAX && (v != PS_MOUSE || et == ET_SWITCH);
}
// A pad whose touch the PlayStation touchpad reports: its own half (PS_OFF) or the whole pad.
static inline bool padTouchesTouchpad(uint8_t v)
{
	return v == PS_OFF || v == PS_TOUCH_FULL;
}
extern uint8_t g_padStickCfg[ET_COUNT][2];
extern uint8_t
	g_etype; // etypeForMode(g_usbMode), resolved at boot (ET_NONE for puck modes)

// Live, resolved-active-type mirrors of g_type[g_etype], read by the hot-path mode builders. Refreshed by
// applyActiveType() at boot and after any edit to the active type.
extern uint8_t g_abSwap; // 1 = swap A/B and X/Y (Nintendo face-button layout)
extern uint8_t g_back[4];

extern uint8_t g_qamMap;
// What Quick Access + Select (Menu) acts as, a remap target code (0 none; 18 is the Switch's Capture), per
// controller type; g_qamSelect is the active type's copy. None until chosen: the chord needs no other switch.
extern uint8_t g_typeQamSelect[ET_COUNT];
extern uint8_t g_qamSelect;
#define QAM_SELECT_MAX 20
// Store a target for a type (false when out of range) and refresh the live copy.
bool typeQamSelectSet(uint8_t et, uint8_t value);
extern uint8_t g_shortcutFlags;
void shortcutModeRequest(uint8_t mode, uint8_t slot);
void shortcutModeTask();
void captureFeedbackChord(uint8_t slot, uint32_t buttons);
#define PAD_HAPTICS_OFF 0
#define PAD_HAPTICS_ON 1
#define PAD_HAPTICS_CLICK 2
// PAD_HAPTICS_* for the active type (ON in puck modes)
extern uint8_t g_padHaptics;
// 1 = host rumble relay on (default), 0 = silenced for the active emulated type
extern uint8_t g_rumble;
// 1 = audio-driven haptics on (default), 0 = silenced for DualSense UAC1 audio
extern uint8_t g_audioHaptics;
// Audio-driven haptic gain: 0 = auto (default, see ps5AudioTask), else a fixed 10-500%
extern uint16_t g_audioHapticGain;
// How audio-driven haptics drive the controller (see ps5AudioTask)
#define AUDIO_STYLE_RUMBLE 0
#define AUDIO_STYLE_TONE 1
// below ~80 Hz as rumble, the rest as tones
#define AUDIO_STYLE_SPLIT 2
// the haptic channels themselves, streamed to the grip actuators as PCM (0x88)
#define AUDIO_STYLE_WAVE 3
extern uint8_t g_audioHapticStyle;
// DualSense speaker channels played on the controller: volume percent, 0 = off (default), 100 = full, up to 200
extern uint16_t g_audioSpeaker;
// Where the speaker plays (bit 0 trackpads, bit 1 grips): SPK_OUT_*. The trackpads take a mono stream with the
// volume capped at 100%. Default trackpads; a config file from before this setting keeps the grips if the
// speaker was on (it only played there).
#define SPK_OUT_OFF 0
#define SPK_OUT_PADS 1
#define SPK_OUT_GRIPS 2
#define SPK_OUT_BOTH 3
extern uint8_t g_audioSpeakerOut;
// Per-type haptic settings, kept as one table: g_typeHaptic[setting][type]. Not every type has every setting
// (typeHapticSet refuses the rest), and each has its own range. On the wire setting k of type et is WebUSB field
// 120 + 4 * k + et and status blob byte p[216 + 4 * k + et]; the config file keeps the same grid in its tail.
//  HAP_KNEE:  grip PCM soft-limit knee (DualSense wave/speaker, Switch HD grips), percent of full scale, 50..100
//             (85 default). Peaks above it are rounded off toward full scale; 100 leaves only the hard clip.
//             Switch and DualSense. g_hapticLimitKnee is the active type's live copy (applyActiveType).
//  HAP_STYLE: AUDIO_STYLE_*: how the DualSense plays its audio haptics and how the Switch plays HD rumble on the
//             grips. Switch and DualSense. g_audioHapticStyle is the DualSense entry's live copy.
//  HAP_CLICK: gain of the pulse the puck sends for a trackpad click, as a step 0..31 (padClickGainDb: -20..-1 dB,
//             then +1..+12 dB). 0 dB is skipped: the legacy haptic stop is a 0x82 with gain byte 0.
//  HAP_TICK:  spacing of the trackpad movement ticks while Trackpad haptics is On: 0 leaves them to the
//             controller, which plays them at a fixed strength; 1..4 make the puck play them itself, a wider to a
//             narrower distance apart (padTickSpacing).
//  HAP_TICKGAIN: gain of the ticks the puck plays, in HAP_CLICK's steps.
//  HAP_LIFT:  soft boost of the grip PCM stream (DualSense wave, Switch HD wave): 0 off, 1..4 raise quiet passages
//             by up to 1.5x / 2x / 3x / 4x (hapticLiftGain). Switch and DualSense. g_hapticLift is the active type's copy.
//  HAP_TRIG:  where the DualSense adaptive-trigger effects are felt (TRIG_HAPTICS_*): off, the trackpads, the
//             grips, or both. DualSense only. g_trigHaptics is the live copy.
//  HAP_DPAD:  1 = a click on a trackpad in a D-pad mode pulses that pad while Trackpad haptics is off
//             (padDpadClickFeedback). Every type; the Switch's starts from the old Switch-only setting.
//             g_dpadClick is the active type's copy.
// Click, tick and tick gain apply to every type.
enum {
	HAP_KNEE,
	HAP_STYLE,
	HAP_CLICK,
	HAP_TICK,
	HAP_TICKGAIN,
	HAP_LIFT,
	HAP_TRIG,
	HAP_DPAD,
	HAP_COUNT
};
// Measured on the controller's IMU (Switch HD and DualSense wave), the grips stay linear to ~0.7 of full scale
// and ease off toward it: a knee of 85 costs no measurable strength, 70 loses 3-5% near the top
#define HAPTIC_LIMIT_KNEE_DEFAULT 85u
#define PAD_CLICK_MIN 0
#define PAD_CLICK_DEFAULT 26
#define PAD_CLICK_MAX 31
#define PAD_TICK_DEFAULT 0
#define PAD_TICK_MAX 4
#define PAD_TICKGAIN_DEFAULT 11
#define HAPTIC_LIFT_DEFAULT 1
// The DualSense plays its wave track as the game mixed it (gain 0.5x, the expander lifting louder passages), so
// its soft boost starts off
#define HAPTIC_LIFT_DS5_DEFAULT 0
#define HAPTIC_LIFT_MAX 4
#define TRIG_HAPTICS_OFF 0
#define TRIG_HAPTICS_PADS 1
#define TRIG_HAPTICS_GRIPS 2
#define TRIG_HAPTICS_BOTH 3
#define TRIG_HAPTICS_DEFAULT TRIG_HAPTICS_PADS
#define DPAD_CLICK_DEFAULT 1
// Each setting's range and the types that have it (bit et).
struct TypeHapticSpec {
	uint8_t min, max;
	uint8_t types;
};
static const TypeHapticSpec kTypeHaptic[HAP_COUNT] = {
	/* HAP_KNEE  */ { 50, 100, (1u << ET_SWITCH) | (1u << ET_DS5) },
	/* HAP_STYLE */ { 0, AUDIO_STYLE_WAVE, (1u << ET_SWITCH) | (1u << ET_DS5) },
	/* HAP_CLICK */ { PAD_CLICK_MIN, PAD_CLICK_MAX, 0xF },
	/* HAP_TICK  */ { 0, PAD_TICK_MAX, 0xF },
	/* HAP_TICKGAIN */ { PAD_CLICK_MIN, PAD_CLICK_MAX, 0xF },
	/* HAP_LIFT  */ { 0, HAPTIC_LIFT_MAX, (1u << ET_SWITCH) | (1u << ET_DS5) },
	/* HAP_TRIG  */ { 0, TRIG_HAPTICS_BOTH, (1u << ET_XBOX) | (1u << ET_DS5) },
	/* HAP_DPAD  */ { 0, 1, 0xF },
};
static inline bool typeHapticInRange(uint8_t setting, uint8_t value)
{
	return setting < HAP_COUNT && value >= kTypeHaptic[setting].min &&
	       value <= kTypeHaptic[setting].max;
}
extern uint8_t g_typeHaptic[HAP_COUNT][ET_COUNT];
extern uint8_t g_hapticLimitKnee;
extern uint8_t g_hapticLift;
extern uint8_t g_trigHaptics;
extern uint8_t g_dpadClick;
// Store a value if it is in range and the type has the setting, and refresh the live mirrors.
bool typeHapticSet(uint8_t setting, uint8_t et, uint8_t value);

// Digital triggers. A Switch Pro, HORIPAD or Joy-Con 2 has ZL/ZR as plain buttons, which the analog triggers
// press past a point. g_swDigTrig = { click, percent }: click 1 has the trackpad on that side click as the
// trigger presses and lets go, the feel of a real ZL/ZR (default on); percent is where it presses, 5..95.
// The Switch type's are WebUSB fields 190 / 191 (0xAE frame bytes 1 / 2); Joy-Con 2 mode has its own
// (J2_DTRIG_*). g_digTrigClick / g_digTrigPct are the active mode's (click off outside these modes).
#define DTRIG_PCT_MIN 5
#define DTRIG_PCT_MAX 95
// the fixed point before this setting (SW_TRIG_ON, 40 of 255)
#define DTRIG_PCT_DEFAULT 16
extern uint8_t g_swDigTrig[2];
// boot guard counter persisted in cfg.bin (usb_safety.h)
extern uint8_t g_bootGuard;
extern uint8_t g_digTrigClick, g_digTrigPct;
// The Xbox and PlayStation kinds' digital triggers are on (profset.h PSF_DT_ON of the active profile); 0 in
// the Switch modes, whose ZL/ZR are digital anyway.
extern uint8_t g_digTrigOn;

// Joy-Con 2 mode's own per-type settings: mode 14 is the Switch type (etypeForMode) but plays these instead of
// the Switch type's, so Switch Pro / HORIPAD and Joy-Con 2 can be set apart. On the wire each is addressed by
// the Switch type's WebUSB field for the same setting (g_jc2SetField), set with op 0x46 [field][value] and read
// back with op 0x47 (frame 0xBD). Values a cfg.bin does not hold (one from before them) are copied from the
// Switch type, so mode 14 plays as before until they are edited.
enum {
	J2_PAD_HAPTICS, // TypeCfg.padHaptics
	J2_LED, // TypeCfg.ledBright
	J2_RUMBLE, // TypeCfg.rumble
	J2_RUMBLE_SCALE2, // grip strength, percent / 2
	J2_HAP, // HAP_COUNT entries, g_typeHaptic's settings
	J2_QAM_SELECT = J2_HAP + HAP_COUNT,
	J2_GYRO_GATE,
	J2_HD_PAD2, // HD trackpad strength, percent / 2
	J2_DTRIG_CLICK, // g_swDigTrig[0]'s copy
	J2_DTRIG_PCT, // g_swDigTrig[1]'s copy
	// Nintendo modes (17-19, 26, 27), kept here as these entries' cfg.bin slots were spare (field ids 192..196):
	J2_GC_CLICK, // GameCube L / R end click: percent of the analog pull, 5..100 (90 = 230 / 255)
	J2_PRO2_GLGR, // Pro Controller 2: 1 = the rear-button sources press GL / GR natively, 0 = they follow the map
	J2_PRO2_GL_SRC, // the RemapSource that presses GL / GR (default L4 / R4)
	J2_PRO2_GR_SRC,
	// Pro Controller 2 on USB (mode 18): 1 = the firmware 2.x pad with its headset audio interfaces (268-byte
	// configuration), 0 = the factory pad without them, so Windows gets no audio device (field id 196)
	J2_PRO2_AUDIO,
	J2_COUNT
};
#define GC_CLICK_PCT_MIN 5
#define GC_CLICK_PCT_MAX 100
#define GC_CLICK_PCT_DEFAULT 90
// the end click lets go this many percent below where it pressed
#define GC_CLICK_HYST_PCT 5
// room for the entries in cfg.bin, so new ones keep its layout
#define J2_STORE 24
extern uint8_t g_jc2Set[J2_COUNT];
extern const uint8_t g_jc2SetField[J2_COUNT];
// Store a Joy-Con 2 setting by its Switch field id; false when the field is not one or the value is out of range.
bool jc2SetField(uint8_t field, uint8_t value);
// Copy every Joy-Con 2 setting that fails its range check from the Switch type's.
void jc2SetSeed();
// Live copies of the active type's click strength and tick level (the defaults in puck modes)
extern uint8_t g_padClick, g_padTick, g_padTickGain;
// Trackpad haptics for Lizard mode, which has no emulated type: Trackpad haptics (PAD_HAPTICS_*), then click
// strength, tick spacing and tick strength with HAP_CLICK / HAP_TICK / HAP_TICKGAIN's ranges and meaning.
// WebUSB fields 156 + k, 0xAE frame bytes p[50 + k]. Steam mode's seamless lizard leaves the pads to Steam.
enum { LZH_MODE, LZH_CLICK, LZH_TICK, LZH_TICKGAIN, LZH_COUNT };
extern uint8_t g_lizardHaptic[LZH_COUNT];
// Store a value if it is in range, and refresh the live mirrors.
bool lizardHapticSet(uint8_t setting, uint8_t value);
// gain in dB of click step 0..31: -20..-1, then +1..+12 (Steam's own haptic range tops out at 12 dB)
static inline int padClickGainDb(uint8_t step)
{
	return step < 20 ? (int)step - 20 : (int)step - 19;
}
// the s8 gain_db byte of a 0x82 click pulse at the active type's strength
static inline uint8_t padClickGain(void)
{
	return (uint8_t)(int8_t)padClickGainDb(g_padClick);
}
// the s8 gain_db byte of a 0x82 movement tick at the active type's tick strength
static inline uint8_t padTickGain(void)
{
	return (uint8_t)(int8_t)padClickGainDb(g_padTickGain);
}
// Pad travel between the ticks the puck plays, at tick level 1..4, in the trackpad's own int16 units. The widest
// is the controller's default spacing.
static inline uint16_t padTickSpacing(uint8_t level)
{
	static const uint16_t kSpacing[PAD_TICK_MAX] = { 11000, 5500, 2500,
							 1500 };
	return kSpacing[level - 1];
}
// What the puck takes over from the controller when it plays the movement ticks and the clicks itself. The
// controller's tick spacing (its setting 14) goes to the largest value it takes, which leaves its own ticks too
// rare to be heard under ours; its trackpad click pressure (settings 52 and 53) goes to -1, which turns off the
// click pulse it plays by itself. The defaults are what it starts with.
#define PAD_TICK_CTRL_DEFAULT 5500u
#define PAD_TICK_CTRL_OFF 32767u
#define PAD_CLICK_CTRL_DEFAULT 40u
#define PAD_CLICK_CTRL_OFF 0xFFFFu
enum { PAD_CTRL_NONE, PAD_CTRL_TAKE, PAD_CTRL_GIVE };
// Whether the settings above still have to be written to a controller (PAD_CTRL_*). landed is what this connect
// episode has done (1 = taken over, 0 = given back, 0xFF = nothing); a write is recorded here. The defaults are
// written once on connect too: the controller keeps its settings while it is powered, so a take-over from an
// earlier session would otherwise linger.
static inline uint8_t padTickCtrlDue(uint8_t level, uint8_t *landed)
{
	if (level && *landed != 1) {
		*landed = 1;
		return PAD_CTRL_TAKE;
	}
	if (!level && *landed != 0) {
		*landed = 0;
		return PAD_CTRL_GIVE;
	}
	return PAD_CTRL_NONE;
}
// 1 = the active DualSense profile maps Create to the touchpad click. A view of that profile (btnmap.cpp), kept
// for cfg.bin, the status blob and older panels; the map itself does the work.
extern uint8_t g_createAsTouch;
// Analog trigger response for the emulated modes (Steam mode relays raw input): travel at or below
// g_trigInner % reads 0, travel at or past g_trigOuter % reads full, linear between. 0/100 = raw. A lower
// full-press point lets games that expect DualSense-style resistive triggers see a complete pull.
extern uint8_t g_trigInner, g_trigOuter;
static inline uint8_t trigShape(uint8_t v)
{
	uint16_t lo = (uint16_t)g_trigInner * 255u / 100u,
		 hi = (uint16_t)g_trigOuter * 255u / 100u;
	if (v <= lo)
		return 0;
	if (v >= hi)
		return 255;
	return (uint8_t)((uint16_t)(v - lo) * 255u / (hi - lo));
}
// The trigger the decode stores in g_in: shaped by the profile's range, except in DirectInput and SInput, which
// report it as measured.
static inline uint8_t trigInput(uint8_t v)
{
	return modeIsRawInput(g_usbMode) ? v : trigShape(v);
}
// LED brightness for the active emulated type (0 = no override, 1-100 = brightness %)
extern uint8_t g_ledBright;
// Live mirror of g_padStickCfg[g_etype]: {left pad, right pad} -> stick (PS_*).
extern uint8_t g_padStick[2];

// Copy g_type[g_etype] into the live mirrors above (safe defaults when g_etype == ET_NONE).
void applyActiveType();
// Switch Pro motion setting. Persisted in its OWN flash file (mode_switch_pro.cpp), NOT in Cfg -- so changing
// it never resets the rest of the config. Set from the WebUSB panel.
// Switch Pro gyro mapping: 0 = corrected (default, PR #189 sensitivity trim), 1 = legacy (raw, pre-#189)
extern uint8_t g_swGyroLegacy;

// persist g_swGyroLegacy to its flash file
void swProSaveCfg();

// RF poll cadence: 250 Hz (4000 us) -- matches the real Valve puck's rate. The controller does NOT stream
// on its own; the puck POLLS (short frame) and the controller auto-ACKs one input frame per poll (RE air
// capture, nrf-sniffer HANDOFF.md), and it stuffs fresh IMU into every report, so the DELIVERED report
// rate simply equals the poll rate. The real puck polls ~230-250 Hz, so we match it here. (The genuine
// smoothness bug was never the rate -- it was onReport45 dropping ~1/3 of captured reports via a bogus
// hid.ready() gate; see puck_hid.cpp. Poll rate is live-tunable via console "PR<hz>" for sweeps.)
#define POLL_US_DEFAULT 4000u
// Default RF session channel (18 = standard puck channel)
#define CH_DEFAULT 18
// host-side HID stream cadence for translated modes (~250 Hz)
#define USB_STREAM_MS 4u
// How long a USB suspend must PERSIST before we power the controllers off. A brief selective-suspend
// (host idle power-management) resumes in <1s and must not trigger a self-inflicted power-off -> the
// resulting disconnect/reconnect churn looked like random controller drops. Real host sleep persists.
#define SUSPEND_OFF_MS 4000u
// Reset-style shutdowns: some ECs RESET the bus when they take the port for S5 instead of suspending it, so
// suspended() never reads true and the edge above never fires. "Was mounted, then the bus stayed dead this
// long" is the equivalent signal (mode_wake.h: only acted on around the wake flow). Long past a normal
// reboot's re-enumeration gap.
#define SUSPEND_OFF_LOST_MS 30000u
// re-check window for the lost-bus / never-booted power-offs (see hapticTask)
#define SUSPEND_OFF_RETRY_MS 4000u
// RF poll cadence (us). Defaults to POLL_US_DEFAULT; live-adjustable via the console "PR<hz>" command
// (session-only -- NOT persisted; loadCfg always forces the default on boot) so the sweet spot can be
// swept on hardware while watching the delivered report rate.
extern uint32_t g_pollUs;

// loop-timing diagnostics (defined in OpenPuck.ino) -- surfaced in the WebUSB status blob to find what caps
// the poll rate: avg loop period, slowest section index, and that section's avg us/iteration.
extern uint16_t g_loopPeriodUs;
extern uint8_t g_loopWorst;
extern uint16_t g_loopWorstUs;
#define CFG_EXT_STORAGE_BYTES 16u
uint8_t cfgExtRead(uint8_t index);
void cfgExtWrite(uint8_t index, uint8_t value);

void loadCfg();
void saveCfg();
// A setting applies at once; saveCfgSoon only marks it for saving, and cfgSaveTask writes it from the loop task.
// WebUSB handlers run in the usbd task, whose 800-byte stack (fixed in the core) a LittleFS write nearly
// exhausts, and a flash save stalls the CPU long enough to break a running DualSense USB audio stream: the game
// loses the grip haptics and the controller's input reports stop. So the write also waits while one streams. A
// reboot writes it first (cfgSaveFlush). The write also waits until the settings have been quiet for
// CFG_SAVE_QUIET_MS, since a save stalls the radio for ~650 ms. Power lost before then loses it.
#define CFG_SAVE_QUIET_MS 1500u
void saveCfgSoon();
void cfgSaveTask();
void cfgSaveFlush();
// a host has the DualSense audio streaming interface open (mode_ps5_audio.cpp)
bool ps5AudioStreaming();
// FULL factory wipe: reformat the internal LittleFS, erasing cfg.bin (modes/tunables/chords) AND bonds.bin
// (paired controller). Irreversible; the caller reboots so the next boot comes up on clean defaults and the
// controller must be re-paired. Gated behind explicit confirmation at every call site.
void factoryErase();
// One-time factory reset for the -DOPK_FACTORY_RESET recovery build: wipe ONCE on the first boot after flashing
// (tracked by a git-hash tag file so it doesn't wipe on every boot), then persist normally. buildTag = OPK_GIT_HASH.
bool factoryResetOnce(const char *buildTag);
// Mode switch (chord / WebUI): persist mode if the toggle is on, else arm a one-shot so this reboot lands in
// the new mode but the next cold boot returns to Steam. Either way saveCfg + caller reboots.
void saveMode(uint8_t m);

// ---- Grip-sense gyro activation + gyro dampening + lizard gyro mouse (silevence port) ----
// Kept OUTSIDE TypeCfg (like g_padStickCfg) so the on-flash Cfg layout only grows in its tail.

// Grip-sense gyro activation, per emulated type (g_gyroGateCfg; g_gyroGate is the active type's copy).
// While the chosen grip condition is NOT met, the gyro RATES a mode reports are zero (the accelerometer
// still passes, so the host keeps its gravity vector). Steam mode forwards the raw report and keeps its
// own gyro handling; Lizard gates its gyro mouse per binding instead (lizard_map.h LZ_GYRO_GRIP_*).
// GYRO_ALWAYS is the default: gyro always live (the behaviour before this setting existed).
#define GYRO_ALWAYS 0
#define GYRO_GRIP_EITHER 1 // live while either grip is touched
#define GYRO_GRIP_BOTH 2 // live while both grips are touched
#define GYRO_GRIP_LEFT 3 // live while the left grip is touched
#define GYRO_GRIP_RIGHT 4 // live while the right grip is touched
#define GYRO_GATE_MAX 4
extern uint8_t g_gyroGateCfg[ET_COUNT];
extern uint8_t g_gyroGate;

// Gyro dampening, Steam Input-style "gyro dampening buttons": while any selected button group is
// pressed, and for a short hold after release (a trigger's release kicks the aim too), gyro rates are
// scaled down to g_gyroDampPct percent. Applies to every mode that reports gyro from g_in (emulated
// types, SInput/DInput, Lizard's gyro mouse) -- Steam mode forwards the raw report, so there Steam's own
// dampening setting applies. g_gyroDampBtns 0 = dampening off (the default).
#define GYRO_DAMP_TRIGGERS \
	0x01u // either analog trigger pulled past GYRO_DAMP_TRIG_MIN
#define GYRO_DAMP_BUMPERS 0x02u // LB / RB
#define GYRO_DAMP_FACE 0x04u // A / B / X / Y
#define GYRO_DAMP_BACK 0x08u // L4 / L5 / R4 / R5
#define GYRO_DAMP_STICKS 0x10u // L3 / R3 (stick clicks)
#define GYRO_DAMP_DPAD 0x20u // d-pad
#define GYRO_DAMP_PADS 0x40u // trackpad clicks
#define GYRO_DAMP_ALL 0x7Fu // every valid group bit
#define GYRO_DAMP_TRIG_MIN \
	20 // analog trigger (0..255) counted as "pulled" above this (~8%)
#define GYRO_DAMP_PCT_DEFAULT \
	25 // gyro strength while dampened, percent (0 = freeze)
#define GYRO_DAMP_HOLD_DEFAULT \
	10 // keep dampening 10 x 10 ms = 100 ms after release
#define GYRO_DAMP_HOLD_MAX 50 // 500 ms
extern uint8_t
	g_gyroDampBtns; // GYRO_DAMP_* group bits; 0 = dampening off (default)
extern uint8_t g_gyroDampPct; // 0..100
extern uint8_t g_gyroDampHold; // 0..GYRO_DAMP_HOLD_MAX, in 10 ms steps

// Lizard gyro mouse output settings (mode_lizard.cpp gyroMouseRate), Steam Input-style.
#define LZG_STYLE_MASK \
	0x03u // g_lzGyroFlags bits 0..1: how controller rotation becomes left/right
#define LZG_STYLE_YAW \
	0u // turn the controller flat like a steering wheel lying down (Steam "Yaw")
#define LZG_STYLE_ROLL 1u // lean the controller left/right (Steam "Roll")
#define LZG_STYLE_PLAYER \
	2u // yaw around real-world vertical, ignores grip tilt (JoyShockMapper "player space")
#define LZG_INVERT_X 0x04u
#define LZG_INVERT_Y 0x08u
#define LZG_FLAGS_ALL 0x0Fu
extern uint8_t g_lzGyroFlags; // LZG_* (default: Yaw, no invert)
extern uint8_t
	g_lzGyroDots; // Dots Per 360 / 100, 4..200 (default 43 = 4300 px per full turn)
extern uint8_t g_lzGyroSens; // sensitivity in tenths, 1..100 (default 10 = 1.0x)
extern uint8_t
	g_lzGyroMix; // vertical/horizontal mixer, 0..200, 100 = 0% (below reduces vertical)
extern uint8_t
	g_lzGyroDz; // speed deadzone, tenths of deg/s, 0..50 (default 15 = 1.5 deg/s)
extern uint8_t
	g_lzGyroPrec; // precision speed, tenths of deg/s, 0..100 (default 0 = off)

// Hitch-aware channel moves (#332, hitch_policy.h). 0 = off (the default): the link statistics and the panel's
// quality readout keep running, but only the average-delivery recovery (g_qos) moves the channel. 1 = the
// hitch policy may also move the channel when a single controller's input stutters. Opt-in because it has no
// hardware measurement yet; it never runs in mode 14 (Joy-Con 2), where rfLinkTask is not stepped at all.
extern uint8_t g_hitchEnable;

// Radial deadzone of the left / right physical stick in the emulated gamepad modes, percent of full deflection
// (0..STICK_DZ_MAX; 0 = off, the default; stickDeadzone() in gamepad_util.h). Applied in slotSticks(), so every mode that sends
// sticks through it gets it; Steam / Lizard (raw relay) and DInput / SInput (the PC maps them) do not.
#define STICK_DZ_MAX 50
extern uint8_t g_stickDz[2];
// Outer stick deadzone, left / right, percent (0..STICK_DZ_OUTER_MAX, 0 = off, the default): past (100 - this)%
// of full deflection the stick reads full, and the travel from the inner deadzone up to there is rescaled.
// The cap keeps the outer edge (>= 70%) well clear of the largest inner deadzone (50%).
#define STICK_DZ_OUTER_MAX 30
extern uint8_t g_stickDzOuter[2];

// DirectInput trackpad axes, for both pads (fields 234 / 235, blob p[255]). 0 = off, the default: an axis holds the
// last touched position, and a click changes only the click button.
#define DI_PAD_CENTER_LIFT 0x01 // lifting the finger centers the pad's axes
#define DI_PAD_CENTER_CLICK 0x02 // clicking the pad centers them till lift
#define DI_PAD_ALL 0x03
extern uint8_t g_diPadFlags;

// Elite Series 2 / DualSense Edge native extension buttons (4 slots: 1..4) and trackpad mapping.
// Stored per profile in profset.bin (PSF_EXT_*); mirrored here by applyActiveType() for the hot path.
// Elite 2 slots: 1=P1(UR), 2=P2(LR), 3=P3(UL), 4=P4(LL).
// DualSense Edge slots: 1=Left Paddle, 2=Right Paddle, 3=Left Fn, 4=Right Fn.
#define EXT_PAD_OFF 0
#define EXT_PAD_CLICK_BASE 1 // 1..4: click triggers native button 1..4
#define EXT_PAD_TOUCH_BASE 5 // 5..8: touch triggers native button 1..4
#define EXT_PAD_SPLIT_CLICK 9 // click top/bottom split
#define EXT_PAD_SPLIT_TOUCH 10 // touch top/bottom split
#define EXT_PAD_MAX 10
extern uint8_t g_extNative;
extern uint8_t g_extBack[4];
extern uint8_t g_extPad[2];

// Evaluate native extension buttons (Elite 2 paddles / DualSense Edge paddles+Fn) from raw shortcut-masked
// buttons and trackpad state. splitMap[4] = {leftTop, leftBot, rightTop, rightBot} 0-based bit indices.
// Sets outExtMask (bits 0..3), outConsumeBtn (TB_* bits consumed so standard remap ignores them), and
// outSuppressPad (bit 0 = left pad touch/mouse suppressed, bit 1 = right pad).
static inline void extEvalButtons(uint32_t raw, int16_t lpy, int16_t rpy,
				  uint8_t nativeOn, const uint8_t back[4],
				  const uint8_t pad[2],
				  const uint8_t splitMap[4],
				  uint8_t *outExtMask, uint32_t *outConsumeBtn,
				  uint8_t *outSuppressPad)
{
	// TB_L4, TB_R4, TB_L5, TB_R5 (avoid pulling triton.h into config.h)
	static const uint32_t kBackTb[4] = { 0x20000u, 0x80u, 0x40000u,
					     0x100u };
	static const uint32_t kPadClickTb[2] = { 0x4000000u, 0x400000u };
	static const uint32_t kPadTouchTb[2] = { 0x2000000u, 0x200000u };
	const int16_t py[2] = { lpy, rpy };
	uint8_t ext = 0, sup = 0;
	uint32_t consume = 0;
	if (nativeOn) {
		for (uint8_t i = 0; i < 4; i++) {
			if (back[i] >= 1 && back[i] <= 4) {
				consume |= kBackTb[i];
				if (raw & kBackTb[i])
					ext |= (uint8_t)(1u << (back[i] - 1));
			}
		}
	}
	for (uint8_t p = 0; p < 2; p++) {
		const uint8_t mode = pad[p];
		if (!mode || mode > EXT_PAD_MAX)
			continue;
		if (mode >= EXT_PAD_CLICK_BASE && mode < EXT_PAD_TOUCH_BASE) {
			consume |= kPadClickTb[p];
			if (raw & kPadClickTb[p])
				ext |= (uint8_t)(1u << (mode -
							EXT_PAD_CLICK_BASE));
		} else if (mode >= EXT_PAD_TOUCH_BASE &&
			   mode < EXT_PAD_SPLIT_CLICK) {
			sup |= (uint8_t)(1u << p);
			if (raw & (kPadTouchTb[p] | kPadClickTb[p]))
				ext |= (uint8_t)(1u << (mode -
							EXT_PAD_TOUCH_BASE));
		} else if (mode == EXT_PAD_SPLIT_CLICK) {
			consume |= kPadClickTb[p];
			if (raw & kPadClickTb[p])
				ext |= (uint8_t)(1u
						 << splitMap[p * 2 +
							     (py[p] < 0 ? 1 :
									  0)]);
		} else if (mode == EXT_PAD_SPLIT_TOUCH) {
			sup |= (uint8_t)(1u << p);
			if (raw & (kPadTouchTb[p] | kPadClickTb[p]))
				ext |= (uint8_t)(1u
						 << splitMap[p * 2 +
							     (py[p] < 0 ? 1 :
									  0)]);
		}
	}
	*outExtMask = ext;
	if (outConsumeBtn)
		*outConsumeBtn = consume;
	if (outSuppressPad)
		*outSuppressPad = sup;
}
