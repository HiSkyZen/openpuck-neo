// Weak stand-ins for everything OpenPuck/webusb_fields.cpp links against, so a test builds the shipped field
// setter and defines (strongly) only the settings and calls it looks at. See link.py.
#include "binds.h"
#include "binds_fw.h"
#include "btnmap.h"
#include "config.h"
#include "haptics.h"
#include "kbm_fw.h"
#include "pressure.h"
#include "profset_fw.h"
#include "puck_hid.h"
#include "radio.h"
#include "rf_link.h"
#include "status_led.h"

#define W __attribute__((weak))

W BindsCfg g_binds;
W PressureCfg g_pressCfg[PRESS_MODES];
W TypeCfg g_type[ET_COUNT];
W uint8_t g_etype, g_gyroGateCfg[ET_COUNT], g_stickDz[2], g_stickDzOuter[2], g_diPadFlags;
W uint16_t g_typeRumbleScale[ET_COUNT], g_rumbleScale, g_hdPadScale;
W uint16_t g_audioHapticGain, g_audioSpeaker;
W uint8_t g_audioHaptics, g_audioSpeakerOut, g_chordBtn[3], g_chordDpad[4];
W uint8_t g_e7b, g_fwdNewOnly, g_gyroDampBtns, g_gyroDampPct, g_gyroDampHold, g_hitchEnable;
W uint8_t g_ledActiveLevel, g_ledActiveLevelB, g_ledMode, g_ledModeB, g_ledPinA, g_ledPinB;
W uint8_t g_lzGyroFlags, g_lzGyroDots, g_lzGyroSens, g_lzGyroMix, g_lzGyroDz, g_lzGyroPrec;
W uint8_t g_persistGuard, g_qos, g_hopIdx, g_relayOp, g_relaySub, g_shortcutFlags;
W uint8_t g_swDigTrig[2], g_swGyroLegacy, g_trigInner, g_trigOuter, g_wakeMod, g_wakeKey;
W int g_mDiv, g_mFric;
W bool g_isMachineInternal, g_persistMode, g_touchpadDisabled;
W volatile uint8_t g_testHaptic;
W volatile uint16_t g_qosBad;
W unsigned long g_qosCheckMs;

W uint32_t millis() { return 0; }
W void applyActiveType() {}
W void bindsFwSaveSoon() {}
W void btnmapLegacySet(uint8_t, uint8_t, uint8_t) {}
W void btnmapSetPadStick(uint8_t, uint8_t, uint8_t) {}
W bool kbmFwSetHostSetting(uint8_t) { return false; }
W void ledApplyPins(uint8_t, uint8_t, uint8_t, uint8_t) {}
W void ledTriggerTest(uint32_t) {}
W bool lizardHapticSet(uint8_t, uint8_t) { return false; }
W bool persistModeGuard(uint8_t, uint8_t) { return false; }
W uint8_t persistedModeNow(void) { return 0; }
W bool pressureFieldValid(uint8_t, uint8_t, uint8_t) { return false; }
W void profsetCapture() {}
W void rfRecoveryCancelJournalBuilder() {}
W bool rfRecoveryRequestAmbientSurvey() { return false; }
W bool rfRecoveryRequestHop(uint8_t) { return false; }
W bool rfRecoveryRequestJournalBuilder() { return false; }
W bool rfRecoveryRequestJournalClear() { return false; }
W void rumbleStoreActive() {}
W void saveCfgSoon() {}
W bool saveRfStartupLastGoodChannel(uint8_t) { return false; }
W void swProSaveCfg() {}
W bool typeHapticSet(uint8_t, uint8_t, uint8_t) { return false; }
W bool typeQamSelectSet(uint8_t, uint8_t) { return false; }
