import { S } from './state.js';
import { $, fmtDur, held, log, N, setNote, setSlider } from './util.js';
import { HAP, PAD_FULL, hapIndex, LIZARD_TAB, PAD_TICK_LABELS, TYPE_DEFS, currentType, etypeForMode, hapValue, gcEl, jc2El, setTab, swStatusApply, typeEls, xbsxEl } from './types.js';
import { refreshRfStatus } from './rf.js';
import { renderSingleCtlr, renderSlotTabs } from './slots.js';
import { renderHangLog, trailAdd } from './diag.js';
import { checkUpdateNotice, updateFwGate, updateVersionUI } from './firmware.js';
import { syncMapNav, syncNav } from './nav.js';
import { syncMotionCap } from './motion.js';
import { advApplyCaps } from './advanced.js';
import { repaintGlyphSelects } from './glyphselect.js';
import { fillIcon } from './icons.js';
import { jc2SetApply, jc2SetNoteBlob } from './jc2set.js';
import { GC_TYPE, JC2_TYPE, QAM_SELECT_INDEX0, XBSX_TYPE, gcProfilesCapable, jc2ProfilesCapable, padClickLock, profilesCapable, profilesNoteBlob, profilesNoteSw, syncProfileVisibility, xbsxProfilesCapable } from './profiles.js';
import { onProfset, psCapable, psOverlay, psReset } from './profset.js';
// another profile on screen, or its record changed: the feedback cards redraw from the last blobs
onProfset(() => { if(S.lastP) applyBlob(S.realP || S.lastP, true); if(S.lastSw) applySw(S.lastSw); });

export const MODE_NAMES = ["Steam","Xbox 360","Switch HORIPAD","Lizard","Switch Pro","DualSense","DualShock 4","DualSense (single HID)","DualShock 4 (single HID)","DualShock 3","Original Xbox","DirectInput","SInput","DualSense — Console (PS5)","Joy-Con 2","Xbox 360 — Console (xSM3)","Wake Keyboard","Switch 2 Pro Controller (Bluetooth)","Switch 2 Pro Controller","GameCube Adapter","Xbox Series X","Xbox Elite Series 2","DualSense Edge","DualSense Edge (single HID)","Xbox Series X (single HID)","Xbox Elite Series 2 (single HID)","NSO GameCube Controller","NSO GameCube Controller (Bluetooth)"];
// display order for mode lists (MODE_NAMES is indexed by the firmware's mode number); single-HID after their base
export const MODE_ORDER = [0, 3, 20, 24, 21, 25, 1, 15, 10, 4, 2, 14, 18, 17, 26, 27, 19, 5, 7, 13, 22, 23, 6, 8, 9, 11, 12, 16];
// Modes without the WebUSB interface. Mirrors firmware config.h modeHasWebUsb(), the source of truth; tests/mode_lockout
// fails if the two lists differ.
// Modes 17..19, 26, 27 (WB_CAP4 bit 0): the Nintendo Switch 2 Pro Controller, GameCube adapter and NSO GameCube controller
export const NINTENDO_MODES = [17, 18, 19, 26, 27];
export const NO_WEBUSB = new Set([7, 8, 9, 13, 15, 16, 18, 19, 20, 21, 23, 24, 25, 26]);
// The firmware's reasons for turning "Remember last mode" off by itself (config.h PERSIST_GUARD_*)
const PERSIST_GUARD_WHY = ["",
  "The puck turned this off when you switched to a mode without WebUSB while mode shortcuts were off. A replug returns to Steam mode, so the puck stays reachable.",
  "The puck turned this off at startup: the saved mode has no WebUSB and mode shortcuts were off, which would have left no way back to this panel.",
  "The puck turned this off because the saved mode has no WebUSB and mode shortcuts are off, which would leave no way back to this panel."];
// Mainline -> variant hierarchy for the Mode page and shortcut dropdowns.
// Flat firmware mode IDs stay unchanged in cfg.bin and mode shortcuts so any variant can still be targeted directly.
export const MODE_MAINLINES = [
  { id: "steam", family: "Steam", name: "Steam", modes: [0] },
  { id: "lizard", family: "Steam", name: "Lizard", modes: [3] },
  { id: "xboxsx", family: "Xbox", name: "Xbox Series X", modes: [20, 24, 21, 25], variantLabels: { 20: "Standard", 24: "Single HID", 21: "Elite Series 2", 25: "Elite Series 2 (single HID)" } },
  { id: "xbox360", family: "Xbox", name: "Xbox 360", modes: [1, 15], variantLabels: { 1: "Standard (PC)", 15: "Console (xSM3)" } },
  { id: "xboxog", family: "Xbox", name: "Original Xbox", modes: [10] },
  { id: "swpro", family: "Nintendo Switch", name: "Switch Pro", modes: [4, 2], variantLabels: { 4: "Standard", 2: "HORIPAD" } },
  { id: "jc2", family: "Nintendo Switch", name: "Joy-Con 2", modes: [14] },
  { id: "pro2", family: "Nintendo Switch", name: "Switch 2 Pro Controller", modes: [18, 17], variantLabels: { 18: "USB", 17: "Bluetooth" } },
  { id: "gc", family: "Nintendo Switch", name: "GameCube", modes: [26, 27, 19], variantLabels: { 26: "NSO controller (USB)", 27: "NSO controller (Bluetooth)", 19: "Adapter (4 ports)" } },
  { id: "ds5", family: "PlayStation", name: "DualSense", modes: [5, 7, 13, 22, 23], variantLabels: { 5: "Standard", 7: "Single HID", 13: "Console (PS5)", 22: "DualSense Edge", 23: "DualSense Edge (single HID)" } },
  { id: "ds4", family: "PlayStation", name: "DualShock 4", modes: [6, 8], variantLabels: { 6: "Standard", 8: "Single HID" } },
  { id: "ps3", family: "PlayStation", name: "DualShock 3", modes: [9] },
  { id: "dinput", family: "PC", name: "DirectInput", modes: [11] },
  { id: "sinput", family: "PC", name: "SInput", modes: [12] },
  { id: "wake", family: "PC", name: "Wake Keyboard", modes: [16] },
];
export function modeAvailable(m){
  if(m <= 12) return true;
  if(m >= 13 && m <= 16) return !!(S.cap & (1 << (m - 9)));
  if(m >= 20 && m <= 25) return !!(S.cap3 & (1 << (m - 20)));
  if(NINTENDO_MODES.includes(m)) return !!(S.cap4 & 1);
  return false;
}
export function mainlineForMode(m){
  return MODE_MAINLINES.find(ml => ml.modes.includes(m)) || null;
}
let modePickerSyncCb = null;
export function onModePickerSync(fn){ modePickerSyncCb = fn; }
// the glyph for each mode's console (panel/icons.js), indexed like MODE_NAMES
const MODE_GLYPHS = ["sysSteam","sysXbox","sysSwitch","sysLizard","sysSwitch","sysPlayStation","sysPlayStation","sysPlayStation","sysPlayStation","sysPlayStation","sysXbox","sysGamepad","sysGamepad","sysPlayStation","sysSwitch","sysXbox","sysLizard","sysSwitch","sysSwitch","sysSwitch","sysXbox","sysXbox","sysPlayStation","sysPlayStation","sysXbox","sysXbox","sysSwitch","sysSwitch"];
// one line per mode for the Mode page (shown for the running mode, or the mode button under the pointer/focus)
const MODE_DESC = [
  "The Steam Controller puck: Steam Input sees a genuine Steam Controller. Without Steam running it works as a keyboard and mouse.",
  "Xbox 360 controller (XInput), the most widely supported. Back buttons and trackpads follow your Xbox profile.",
  "Basic Switch pad: buttons and sticks, no gyro or rumble.",
  "Keyboard and mouse only, even while Steam is running. Configure bindings in your Lizard profile.",
  "Switch Pro Controller with gyro and HD rumble, for a Switch console or PC.",
  "DualSense with gyro, touchpad and 4-channel audio haptics (PC).",
  "DualShock 4 with gyro and touchpad (PC).",
  N("Single-HID DualSense mode for PC games that reject composite USB devices (such as Fortnite).", ["Supports one controller at a time.", "WebUSB is disabled, so this panel cannot connect in this mode."]),
  "The DualShock 4 as a bare single-HID device. One controller; the panel can't connect in this mode.",
  "DualShock 3 / Sixaxis with motion and rumble, for a real PS3. The panel can't connect in this mode.",
  N("Emulates an Original Xbox Controller S for a real console.", ["Uses your Xbox profile; LB and RB act as White and Black.", "Requires a driver if used on a PC."]),
  N("Exposes all analog inputs at once across two joysticks for flight and space sims.", ["Joystick 1 carries sticks, triggers, and buttons; Joystick 2 carries trackpads and gyro.", "Trackpad axes hold their position until you click the pad to recenter."]),
  N("Open SDL-native protocol supported by SDL3 and Steam Input.", ["Reports sticks, analog triggers, gyro, both trackpads, and battery, with host rumble."]),
  N("Connects to a real PS5 console via a MAX3421E host adapter.", ["WebUSB is disabled, so this panel cannot connect in this mode."], "Uses the P5General authentication handshake."),
  N("Emulates Joy-Con 2 over Bluetooth LE, with trackpads acting as a mouse.", ["This panel stays connected; pair in Advanced > Joy-Con 2."]),
  "A real Xbox 360 console, with the xSM3 authentication handshake. The panel can't connect in this mode.",
  N("Wakes a powered-off PC via its BIOS keyboard power-on hotkey when you turn on a controller.", ["Types the configured hotkey (default Alt+P, set in Advanced), then reboots to normal mode.", "WebUSB is disabled, so this panel cannot connect in this mode."]),
  N("Switch 2 Pro Controller over Bluetooth LE, for a Switch 2 console.", ["Pair it from the console's Controllers menu while the puck advertises.", "This panel stays connected over USB.", "Uses the Joy-Con 2 profile, with GL and GR set on its Pro Controller 2 card."]),
  N("Wired Switch 2 Pro Controller (057E:2069) for a Switch 2 console, with gyro, HD rumble and GL / GR.", ["WebUSB is disabled, so this panel cannot connect in this mode; the modifier + A shortcut returns to Steam mode.", "Uses the Joy-Con 2 profile, with GL and GR set on its Pro Controller 2 card."]),
  N("GameCube controller adapter (057E:0337) for a Switch, Switch 2, Wii U or Dolphin, with your controllers on its four ports.", ["WebUSB is disabled, so this panel cannot connect in this mode; the modifier + A shortcut returns to Steam mode.", "Uses the GameCube profile."]),
  N("Xbox Series X controller over MS-GIPUSB (Windows.Gaming.Input) with Share button and 4-motor impulse trigger haptics.", ["Enumerates like a genuine wired pad, with three GIP interfaces.", "WebUSB is disabled, so this panel cannot connect in this mode; the modifier + A shortcut returns to Steam mode.", "Configure Share and impulse trigger actuators on the Xbox Series X profile tab."]),
  N("Xbox Elite Series 2 over MS-GIPUSB with 4 native back paddles (P1–P4) and 4-motor impulse trigger haptics.", ["Enumerates like a genuine wired pad, with three GIP interfaces.", "WebUSB is disabled, so this panel cannot connect in this mode; the modifier + A shortcut returns to Steam mode.", "Configure native paddles and trackpad paddle shortcuts in the Xbox Series X > Elite Series 2 tab."]),
  N("DualSense Edge (054C:0DF2) with gyro, touchpad, audio haptics, and 4 native extra buttons (Left/Right Paddles + Fn).", ["Configure native paddles, Fn buttons, and trackpad shortcuts in the DS5 > DualSense Edge tab."]),
  N("Single-HID DualSense Edge mode for games that reject composite USB devices.", ["Supports one controller at a time.", "WebUSB is disabled, so this panel cannot connect in this mode."]),
  N("Single-HID Xbox Series X: only the GIP data interface, for hosts or games that reject a device with several interfaces.", ["No headset audio interface.", "WebUSB is disabled, so this panel cannot connect in this mode; the modifier + A shortcut returns to Steam mode."]),
  N("Single-HID Xbox Elite Series 2: only the GIP data interface, for hosts or games that reject a device with several interfaces.", ["No headset audio interface.", "WebUSB is disabled, so this panel cannot connect in this mode; the modifier + A shortcut returns to Steam mode."]),
  N("Wired Nintendo Switch Online GameCube controller (057E:2073) for a Switch 2 console.", ["WebUSB is disabled, so this panel cannot connect in this mode; the modifier + A shortcut returns to Steam mode.", "Uses the GameCube profile."]),
  N("Nintendo Switch Online GameCube controller over Bluetooth LE, for a Switch 2 console.", ["Pair it from the console's Controllers menu while the puck advertises.", "This panel stays connected over USB.", "Uses the GameCube profile."]),
];
export function showModeDesc(m){
  const el = $("#modeDesc"); if(!MODE_NAMES[m]){ el.textContent = ""; return; }
  setNote(el, MODE_DESC[m], MODE_NAMES[m]);
}
export const CHORD_FIELD = [17, 18, 19];          // back4 + B/X/Y
export const CHORD_DPAD_FIELD = [34, 35, 36, 37]; // back4 + D-pad left/up/right/down (firmware protocol >= 18)
const CHORD_DPAD_DEF = [9, 8, 7, 2];       // firmware defaults: PS3, DS4 game, PS5 game, Switch HORIPAD
export function applySw(s){
  S.lastSw=s;
  s=psOverlay(null,s)[1]; // the shown profile's feedback (profset.js)
  swStatusApply(s);
  profilesNoteSw(s);
  $("#shortcutToggles").classList.toggle("hide",!s);
  $("#hdPadBlock").classList.toggle("hide",!s);
  if(!s && !psCapable()) $("#swDigTrigBlock").classList.add("hide");
  if(!s) return;
  if(!held($("#hdPadScale"))) $("#hdPadScale").value=s[40]*2;
  // the digital ZL/ZR: byte 1 is 0 on firmware without them
  if(!psCapable()) $("#swDigTrigBlock").classList.toggle("hide",!s[1]);
  if(s[1] && !psCapable()){
    if(!held($("#swDigTrigClick"))) $("#swDigTrigClick").value=s[1]-1;
    if(!held($("#swDigTrigPct"))) $("#swDigTrigPct").value=s[2];
  }
  const flags=s[46],enabled=!!(flags&32);
  // scQam shows the modifier as its glyph (.ic-mod, like the chord labels) instead of on/off;
  // inv flags (scTouchpad, bit 64) are on when the bit is clear for cfg.bin backward compatibility.
  for(const [id,bit,inv] of SC_BITS){
    const el=$("#"+id); if(!el) continue;
    const on=inv ? !(flags&bit) : !!(flags&bit);
    if(id!=="scQam") el.textContent=on?"on":"off";
    el.classList.toggle("active",on);
  }
  for(const rec of typeEls)rec.qam.closest(".row").classList.toggle("hide",enabled && !!(flags&1));
  for(const el of document.querySelectorAll(".ic-mod")) fillIcon(el,(flags&1)?"qam":"back4");
}
// Debug UI (?debug=true): a made-up bonded controller list and Last reset laid over the real blob, so the Status
// page can be laid out without a second controller. Real slots stay as they are; the fakes fill the rest.
const FAKE_CTL = [[1,78,58],[1,41,71],[0,23,0],[1,92,49]]; // up, battery %, signal -dBm
const FAKE_RESET = {poweron:[1,0], usb:[0,0x100000], replug:[2,1], reboot:[6,4], watchdog:[3,2,4], lockup:[4,8,4],
  hardfault:[5,4], debugger:[0,0x40000], unknown:[0,0x80000000]}; // RR code, RESETREAS, hang stage
export function fakeBlob(p){
  const q = new Uint8Array(Math.max(p.length, 179)); q.set(p);
  const real = p.length>60 ? p[60] : 0, n = S.fake.controllers;
  if (n > real) {
    q[60] = n;
    for (let s=real; s<n; s++) {
      const [up,b,r] = FAKE_CTL[s];
      q[61+s*3]=up; q[62+s*3]=b; q[63+s*3]=r;
      const o = 143+s*9, polls = up?250:0;
      q[o]=polls&255; q[o+1]=polls>>8; q[o+2]=up?248-s*30:0; q[o+3]=0; q[o+4]=up?118:0; q[o+5]=0;
      q[o+6]=up?s:0; q[o+7]=up&&s?2:0; q[o+8]=up?1:0;
    }
  }
  const rr = FAKE_RESET[S.fake.reset];
  if (rr && q.length > 138) {
    q[109]=rr[0]; for (let i=0;i<4;i++) q[110+i]=(rr[1]>>>(8*i))&255;
    q[126]=rr[2]===undefined?0xFF:rr[2];
    const hang = rr[2]!==undefined;
    for (let i=0;i<4;i++){ q[131+i]=hang?[0x12,0x34,0x00,0x08][i]:0; q[135+i]=hang?[0x56,0x78,0x00,0x08][i]:0; }
  }
  return q;
}
// again is a redraw for another profile on screen (profset.js), not a new blob from the puck
export function applyBlob(p, again){
  if(!again) S.realP = p;
  if (S.fake.controllers || S.fake.reset) p = fakeBlob(p);
  for(const rec of typeEls) for(const sel of rec.padStick) for(const o of sel.options) if(+o.value>=3) o.disabled=+o.value===PAD_FULL?!(p.length>258 && (p[258]&0x80)):p[0]<(+o.value===5?30:23);
  S.lastP=p; // remember for Export (carries every config field the panel shows)
  if(!again){
    S.blobSeen=true; // the puck answers: it is done booting and takes commands
    window._lastBlobTs=Date.now(); // feeds the host-side heartbeat watchdog (hard-wedge detection)
  }
  p=psOverlay(p,null)[0]; // the cards below show the profile picked on the Profiles page (profset.js)
  // Lazy, capability-gated lizard-map load: only after a blob proves the puck speaks v16+ (the op-0x11 dump).
  // On older firmware 0x11 is dropped silently and readLizard() would block the endpoint forever, so we must
  // NEVER send it blind at connect. One-shot per connection (reset in openDevice). Run by the poll loop once this
  // poll is done (startPolling): started from here it raced this poll's own reads on the shared IN pipe.
  if(!S.lizardLoaded && p[0]>=16){ S.lizardLoaded=true; S.lizardLoadDue=true; }
  const mode=p[1], mDiv=p[2], mFric=p[3]; // p[4..11] mirror the active type (per-type block below is authoritative)
  const slot=p[10], up=p[11], f1=(p[12]|(p[13]<<8));
  const newps=(p.length>16?(p[15]|(p[16]<<8)):0), persistMode=(p.length>22?p[22]:0);
  const chord=(p.length>25)?[p[23],p[24],p[25]]:[3,1,4];
  // D-pad chords land at the tail of the v18 payload (firmware p[182..185] = payload p[180..183]).
  const dpadCap=(p[0]>=18 && p.length>183);
  const chordD=dpadCap?[p[180],p[181],p[182],p[183]]:CHORD_DPAD_DEF;
  const polls=(p.length>27?(p[26]|(p[27]<<8)):0);
  const loopUs=(p.length>29?(p[28]|(p[29]<<8)):0);
  const worstIdx=(p.length>30?p[30]:0), worstUs=(p.length>32?(p[31]|(p[32]<<8)):0);
  const WORST=["webusb","ctrl.task","serial","rfdiag","rflink","haptic","led"];
  const pollUs=(p.length>34?(p[33]|(p[34]<<8)):0);
  const pollIntended=(p.length>14?p[14]*100:0);
  const logEnabled=(p.length>35?p[35]:0);
  for(const el of document.querySelectorAll(".logonly")) el.style.display = logEnabled ? "" : "none";
  // v31 capability tail (firmware p[252]/p[253]/p[260] = payload p[250]/p[251]/p[258], present only when p[0]>=31):
  // consolidated modes 13..16 (WB_CAP bits 4..7), 20..25 (WB_CAP3 bits 0..5), and JC2 interface (WB_CAP2 bit0)
  // show only when their bit is set, so a v30 puck shows exactly what it showed before.
  const v31cap = p[0]>=31 && p.length>251;
  S.cap = v31cap ? p[250] : 0;
  { const was2 = S.cap2, was3 = S.cap3, was4 = S.cap4;
    S.cap2 = v31cap ? p[251] : 0;
    S.cap3 = (v31cap && p.length>258) ? p[258] : 0;
    // WB_CAP4 (firmware p[257]): bit 0 the Nintendo modes, bit 1 the GameCube profiles, bit 2 their settings
    S.cap4 = (v31cap && p.length>255) ? p[255] : 0;
    // other firmware: the per-profile records read so far are not its own
    if(was2 !== S.cap2 || was3 !== S.cap3 || was4 !== S.cap4){ psReset(); queueMicrotask(() => document.dispatchEvent(new CustomEvent("profctx"))); } }
  if(modePickerSyncCb) modePickerSyncCb(mode);
  const jc2=$("#jc2Cap"); if(jc2) jc2.classList.toggle("hide", !(S.cap2 & 1));
  advApplyCaps(); // Advanced page cards follow WB_CAP2 (bit1 settings, bit0 Joy-Con 2, bit3 hitch readout)
  if(S.hoveredMode===null) showModeDesc(mode);
  $("#hdrMode").textContent = MODE_NAMES[mode] || ("mode "+mode);
  $("#hdrModeIc").classList.toggle("hide", !MODE_GLYPHS[mode]);
  if(MODE_GLYPHS[mode]) fillIcon($("#hdrModeIc"), MODE_GLYPHS[mode]);
  // The custom map applies ONLY to pure Lizard mode. Firmware v28+ edits the saved map from any mode;
  // before that the map ops hit the running map, which outside Lizard mode is the built-in defaults, so a save
  // there would overwrite the saved map with them. Older firmware gets a switch-mode note instead of the editor.
  const lizCap=p[0]>=16, lizAnyMode=p[0]>=28, lizEdit=mode===3||lizAnyMode;
  $("#mapTabLizard").classList.toggle("hide", !lizCap);
  $("#mapTabLizard .active-dot").style.display = mode===3 ? "" : "none";
  if(!lizCap && currentType()===LIZARD_TAB) setTab(0);
  $("#lzEditor").classList.toggle("hide", !lizEdit);
  $("#lzModeNote").classList.toggle("hide", lizEdit);
  $("#lzOtherMode").classList.toggle("hide", mode===3);
  $("#lzCurMode").textContent = MODE_NAMES[mode] || ("mode "+mode);
  const battery=(p.length>36?p[36]:0);
  // Switch Pro gyro mapping (protocol v19, firmware p[186] = payload p[184]). Older firmware has no such
  // setting at all -> the select hides (see #swGyroMap below). p[51..53] are the reserved bytes that used to
  // carry rumble strength / Switch report rate / Switch gyro scale, all removed settings.
  const gyroMapCap=(p[0]>=19 && p.length>184);
  const swGyroLegacy=gyroMapCap?p[184]:0;
  // Rumble shaping (protocol v21): firmware p[53]/p[195] = payload p[51]/p[193]. Strength is percent/2.
  const rumbleCap=(p[0]>=21 && p.length>193);
  // Reconciled firmware advertises RF recovery in the append-only v22 byte (firmware p[196] -> JS p[194]).
  // Keep the old p[179] check so the same panel can still talk to the hardware-validated pre-reconcile RF build.
  S.rfCapable=(p.length>194 && p[194]===0x52) || (p.length>179 && p[179]===0x52);
  $("#rfRecoveryBody").classList.toggle("hide", !S.rfCapable); syncRfCard();
  if(S.rfCapable&&Date.now()-S.rfLastRefresh>(S.rfHandoffActive||S.rfHopPending||S.rfSurveyRunning||S.rfSurveyPending?100:S.rfBuilderActive?500:2000)) refreshRfStatus(false);
  const rssi=(p.length>37?p[37]:0);

  // per-slot link status (protocol v8, p.length >= 73)
  const hasSlotsData = p.length >= 73;
  if (hasSlotsData) {
    const bondedN = p[60];
    S.g_slotData = [];
    for (let s=0; s<4; s++) {
      const base = 61 + s*3;
      if (p.length >= base+3) {
        // only include bonded slots (a slot with up=0 could be bonded but offline)
        // check if the slot appears at all in the bonded map by checking if bondedN covers it;
        // the firmware only sets non-zero battery/rssi for actually-bonded slots
        const slotUp = !!p[base];
        const slotBatt = p[base+1];
        const slotRssi = p[base+2];
        // slot is "bonded" if firmware included it in bondedN coverage
        // we populate slotData for all 4 and renderSlotTabs skips gaps
        S.g_slotData[s] = {up: slotUp, battery: slotBatt, rssi: slotRssi};
      }
    }
    // keep only bonded slots by cross-referencing bondedN
    // firmware sends bondedSlotCount but not a slot bitmask; use battery>0 || rssi>0 || up as presence hint
    // simpler: just count how many of the 4 slots have any non-zero data OR are marked up
    // Actually the firmware always writes all 4 slots; we filter by the bond system's "used" flag via presence.
    // For clean display: we'll show tabs only for slots that have ever had a reply OR are bonded (battery/rssi set).
    // The firmware sets g_battery[s]=0 and g_linkRssi[s]=0 for unused slots, so 0/0/0 = not bonded.
    // But a bonded offline slot also has 0/0/0 initially. We rely on bondedN for count and show the first bondedN slots
    // that have g_slot[s].used — but we can't easily know which slots are used from the blob.
    // Best heuristic: show all 4 slots if bondedN==4, otherwise use slot indices where battery or rssi != 0 OR up==1,
    // OR fall back to showing slots 0..bondedN-1 if none have data yet (device just booted).
    // firmware that sends the bond mask (blob p[259] bit 7) says exactly which slots are paired: the guess below
    // kept a moved or deleted pairing on its old slot, from the battery reading left there
    S.bondMask = (p.length > 259 && (p[259] & 0x80)) ? (p[259] & 0x0F) : null;
    let bondedSlots = [];
    for (let s=0; s<4; s++) {
      if (S.bondMask !== null) { if (S.bondMask & (1 << s)) bondedSlots.push(s); }
      else if (S.g_slotData[s] && (S.g_slotData[s].up || S.g_slotData[s].battery || S.g_slotData[s].rssi)) bondedSlots.push(s);
    }
    // fallback: if no data yet (all offline, just booted), show slots 0..bondedN-1
    if (S.bondMask === null && bondedSlots.length === 0 && bondedN > 0) {
      for (let s=0; s<bondedN; s++) bondedSlots.push(s);
    }
    // remove slotData for non-bonded slots so tabs don't appear for them
    const bondedSet = new Set(bondedSlots);
    for (let s=0; s<4; s++) { if (!bondedSet.has(s)) S.g_slotData[s] = null; }
    // clamp active slot to a valid bonded slot
    if (!S.g_slotData[S.g_activeSlot]) S.g_activeSlot = bondedSlots[0] || 0;
    // v13: per-slot link stats (fw p[145..180] -> js index 143..178): each controller's own
    // polls/delivered/new/crc/noRx/relay, so the tabs no longer show every controller merged into one number
    if (p.length >= 179) {
      for (let s=0; s<4; s++) {
        if (!S.g_slotData[s]) continue;
        const b = 143 + s*9;
        S.g_slotData[s].stats = { polls: p[b]|(p[b+1]<<8), f1: p[b+2]|(p[b+3]<<8),
                                newps: p[b+4]|(p[b+5]<<8), crc: p[b+6], norx: p[b+7], relay: p[b+8] };
      }
    }
    renderSlotTabs(bondedN);
  } else {
    // old firmware: single-slot display
    renderSingleCtlr(up, battery, rssi);
  }

  // puck-wide totals: with one controller they repeat the Controller card, so they show only with more
  { const multi = !(hasSlotsData && p.length >= 179) || (S.g_slotData||[]).filter(Boolean).length >= 2;
    for (const el of document.querySelectorAll(".multi-only")) el.classList.toggle("off", !multi); }
  // global stats
  $("#stRate").textContent = up? f1+" /s" : "0 /s (idle)";
  $("#stNew").textContent = up? newps+" /s" : "0 /s (idle)";
  // Poll TX + RF-fail counts: shown ALWAYS (even when the link reads down) so a wedge is diagnosable --
  // polls>0 here while Delivered is "—" means the puck is still polling but getting no usable replies.
  $("#stPolls").textContent = polls+" /s";
  { const crc=(p.length>117?p[117]:0), norx=(p.length>118?p[118]:0), heal=(p.length>119?p[119]:0);
    const rf=(p.length>130?(p[129]|(p[130]<<8)):0);
    $("#stRfFailAll").textContent = crc+" · "+norx;
    $("#stHeal").innerHTML = heal + (rf?' · <span class="pill dn">ring fault '+rf+'</span>':"");
    // ring fault = we caught+recovered a relay-ring corruption that would otherwise be an invisible IRQ-off
    // watchdog hang. Log each new one (persists across the device reset + panel reconnect).
    if(rf>(window._ringFault||0)) log("RING FAULT #"+rf+" recovered — caught a relay-ring desync/corruption (would have hung loop with IRQs off)", {level:"warn", kind:"device"});
    window._ringFault=rf; }
  // v12: relay-frame rate + clock fingerprint (browser index = firmware index − 2)
  { const relay=(p.length>121?(p[120]|(p[121]<<8)):null);
    $("#stRelay").textContent = relay==null ? "—" : (relay+" /s"); }
  if(p.length>125){
    const LF=["stopped","RC","xtal","synth"], HF=["RC","?","xtal","?"];
    const lf=p[122], hf=p[123], upm=(p[124]|(p[125]<<8));
    const lfBad=(lf!==2), hfBad=(hf!==2), upmBad=(upm && (upm<985||upm>1015));
    const tag=(t,bad)=> bad ? '<span class="pill dn">'+t+'</span>' : t;
    $("#stClock").innerHTML = tag(LF[lf]||lf, lfBad)+" / "+tag(HF[hf]||hf, hfBad);
    $("#stUsPerMs").innerHTML = upm ? tag(""+upm, upmBad) : "—";
  }
  // v12: LIVE loop heartbeat — curStage (firmware p[129]) + ms-since-beat (p[130], 40ms units). Updates even
  // while loop() is wedged (blob is pushed from the SOF interrupt), so a hang shows "STALLED @ <stage>" live.
  if(p.length>128){
    const STAGE=["webusb","ctrl.task","serial","rfdiag","rflink","haptic","led","usbmount","usbtx","save"];
    const cur=p[127], stallMs=p[128]*40, name=(STAGE[cur]||("stage "+cur));
    if(stallMs>=200){
      const save=name==="save";
      $("#stLoopState").innerHTML=save ? '<span class="pill">saving to flash '+stallMs+'ms</span>'
        : '<span class="pill dn">STALLED @ '+name+' '+stallMs+'ms</span>';
      if(!window._stallEpisode) trailAdd(save ? ("flash save "+stallMs+"ms (loop paused by design)")
        : ("STALLED @ "+name+" ("+stallMs+"ms, soft wedge — usbd still alive)"));
      if(!window._stallEpisode){ window._stallEpisode=true; window._stallPeak=0; window._stallSave=save; }
      if(!save) window._stallSave=false;
      // A settings / pairing save stops the CPU for ~0.7 s per file by design (flash page writes); with no
      // controller linked the settings journal is also written back to LittleFS, several files in one go. The
      // firmware feeds the watchdog between files, so a save is expected: one info line when it ends. Any other
      // stall is a warning, latched + escalated as it climbs toward the ~8 s watchdog (the log survives the
      // reset + reconnect); it becomes an error only if the puck actually resets (logged on reconnect).
      if(!window._stallSave && stallMs>window._stallPeak+800)
        log("loop stall @ "+name+" ("+stallMs+" ms)"+(stallMs>=2000 ? " — the watchdog resets the puck at ~8 s if it stays stuck" : ""), {level:"warn", kind:"device"});
      if(window._stallSave || stallMs>window._stallPeak+800) window._stallPeak=Math.max(window._stallPeak, stallMs);
    } else {
      if(window._stallEpisode){
        trailAdd("running again — stall recovered without a reset (peaked "+window._stallPeak+"ms)");
        if(window._stallSave) log("flash save paused the loop "+window._stallPeak+" ms (settings / pairing write — expected)", {level:"info", kind:"device"});
      }
      window._stallEpisode=false; window._stallPeak=0; window._stallSave=false;
      $("#stLoopState").innerHTML='<span class="pill up">running</span>';
    }
  }
  // v12: least-ever free stack on the usbd task (words). Low = overflow risk (multi-controller haptic-relay
  // hang hypothesis). Firmware p[141] -> browser p[139]. Red under 24 words (~96B), amber under 48.
  if(p.length>140){ const usbdW=(p[139]|(p[140]<<8));
    $("#stUsbdStack").innerHTML = usbdW<24 ? ('<span class="pill dn">'+usbdW+'</span>')
      : (usbdW<48 ? ('<span class="pill" style="background:#3a3216;color:#e5c76b">'+usbdW+'</span>') : (""+usbdW));
  }
  $("#stLoop").textContent = loopUs? loopUs+" µs" : "—";
  $("#stWorst").textContent = loopUs? (WORST[worstIdx]||worstIdx)+" "+worstUs+"µs" : "—";
  $("#stPollPer").textContent = up? (pollUs+" / "+pollIntended+" µs") : "—";
  // last-boot reset cause (protocol v11): a single classified code (firmware classifies it from RESETREAS +
  // a GPREGRET2 marker) plus the raw RESETREAS. Codes match RR_* in fault_diag.h. Earlier firmware (<v11)
  // didn't send this -> guard on length and leave the tile blank.
  const RR_NAMES = ["unknown","power-on","pin/replug","watchdog (hang)","CPU lockup",
                    "HARDFAULT","reboot","soft reset","wake-from-off"];
  const RR_FAULT = new Set([3,4,5]); // watchdog / lockup / hardfault = a real crash worth reporting (#72)
  // What each cause means, for the Last reset card: "ok" = a normal start, "bad" = a crash worth reporting
  // (#72), "" = not explained by the firmware.
  const RR_INFO = [
    ["", "The firmware doesn't classify this reset."],
    ["ok", "A normal start: the puck was powered on, or its supply dipped."],
    ["ok", "A normal start: the reset pin was pressed or the puck was replugged."],
    ["bad", "The firmware hung and the watchdog restarted it. This is a bug: the stage and PC/LR below show where it was stuck, so please report them."],
    ["bad", "The CPU locked up (a fault while handling a fault) and restarted. This is a bug worth reporting."],
    ["bad", "The firmware crashed (HardFault) and restarted itself. This is a bug worth reporting."],
    ["ok", "An intentional restart: a mode switch, a setting that needs one, or a firmware update."],
    ["", "A software reset the firmware didn't mark as intentional or as a crash."],
    ["ok", "A normal start: it woke from power-off."],
  ];
  // nRF52840 POWER.RESETREAS bits: [bit, name, meaning when the firmware left the cause unclassified]
  const RESETREAS_BITS = [
    [0, "reset pin", "the reset pin was pressed or the puck was replugged"],
    [1, "watchdog", "the watchdog restarted a hung firmware"],
    [2, "soft reset", "the firmware restarted itself"],
    [3, "CPU lockup", "the CPU locked up"],
    [16, "wake from off", "it woke from power-off"],
    [17, "wake (LPCOMP)", "it woke from power-off on the comparator"],
    [18, "debugger", "a debugger reset it"],
    [19, "wake (NFC)", "it woke from power-off on an NFC field"],
    [20, "wake (USB power)", "it woke from power-off when USB power came on, a normal plug-in"],
  ];
  if (p.length > 113) {
    const code = p[109];
    const raw = ((p[110]|(p[111]<<8)|(p[112]<<16)|(p[113]<<24))>>>0);
    const name = RR_NAMES[code] || ("code "+code);
    // v12: which loop stage was stuck when the last watchdog/lockup hang fired (0xFF = last boot wasn't a hang)
    const STAGE_NAMES = ["webusb","ctrl.task","serial","rfdiag","rflink","haptic","led","usbmount","usbtx","save"];
    const hangStage = (p.length>126 ? p[126] : 0xFF);
    const stageName = hangStage!==0xFF ? (STAGE_NAMES[hangStage]||("stage "+hangStage)) : "";
    let label = name;
    if (stageName) label += " @ "+stageName;
    const bits = RESETREAS_BITS.filter(([b])=>raw & (1<<b));
    let [sev, what] = RR_INFO[code] || ["", "Reset code "+code+"."];
    let head = label;
    // unclassified, but the chip's flags still say what happened
    if (code === 0 && bits.length) {
      head = bits.map(b=>b[1]).join(" + ");
      what = "The firmware doesn't classify this one, but the chip's flags say "+bits.map(b=>b[2]).join(", and ")+".";
      if (bits.every(([b])=>b>=16 && b!==18)) sev = "ok";
    }
    if (stageName) what += " Stuck in: "+stageName+".";
    $("#stReset").innerHTML = '<span class="pill'+(sev==="ok"?" up":sev==="bad"?" dn":"")+'">'+head+'</span>';
    $("#resetWhat").textContent = what;
    $("#resetBits").textContent = (bits.length ? bits.map(b=>b[1]).join(", ") : (raw ? "unrecognised" : "none (power-on)"))
      + "  (RESETREAS 0x"+raw.toString(16).padStart(8,"0")+")";
    // v12: PC/LR captured by the WDT pre-reset ISR (browser idx = firmware−2: hangPC@131, hangLR@135)
    const hpc=(p.length>134?((p[131]|(p[132]<<8)|(p[133]<<16)|(p[134]<<24))>>>0):0);
    const hlr=(p.length>138?((p[135]|(p[136]<<8)|(p[137]<<16)|(p[138]<<24))>>>0):0);
    const hx=v=>"0x"+v.toString(16).padStart(8,"0");
    const el = $("#resetHist");
    if (el) {
      el.textContent = (hpc ? "hang PC="+hx(hpc)+" LR="+hx(hlr) : "")
        + (S.stabLastRun ? (hpc ? "  ·  " : "")+"stability test: stayed up "+fmtDur(S.stabLastRun.secs)+" before this reset" : "");
      el.parentElement.classList.toggle("hide", !el.textContent);
    }
    if (hpc && hpc!==window._hangPC){ window._hangPC=hpc; log("⚑ HANG PC="+hx(hpc)+" LR="+hx(hlr)+" — send me this; I'll map it to the stuck function", {level:"error", kind:"device"}); }
    // append the queued reset to the running hang log, now that we have this boot's reason/PC/stack
    if (S.pendingHang){
      const usbdW2=(p.length>140?(p[139]|(p[140]<<8)):0);
      S.hangLog.unshift({ time:new Date(S.pendingHang.t).toLocaleTimeString(), uptime:S.pendingHang.uptimeSecs,
        reason:name, stage:(hangStage!==0xFF)?(STAGE_NAMES[hangStage]||("stage"+hangStage)):"",
        pc:hpc?hx(hpc):"", lr:hlr?hx(hlr):"", usbd:usbdW2 });
      if(RR_FAULT.has(code)) log("the puck reset after a "+label
        +" — open Diagnostics for the flight trail", {level:"error", kind:"device"});
      trailAdd("reconnected — last reset: "+name
        +(hangStage!==0xFF?(" @ "+(STAGE_NAMES[hangStage]||("stage "+hangStage))):"")
        +(hpc?(" PC="+hx(hpc)):"")
        +(S.pendingHang.uptimeSecs!=null?("  (up "+fmtDur(S.pendingHang.uptimeSecs)+" before it)"):""));
      try{ localStorage.setItem("opk_trail_rrfp", code+"/"+raw.toString(16)+"/"+hangStage+"/"+hpc.toString(16)); }catch(e){}
      S.pendingHang=null; renderHangLog();
    }
    // Page wasn't open when it reset (refresh / closed browser): a fault-class boot still lands in the trail,
    // once per distinct reset -- fingerprinted + persisted so every later page load doesn't re-log the same one.
    else if (RR_FAULT.has(code)){
      const fp=code+"/"+raw.toString(16)+"/"+hangStage+"/"+hpc.toString(16);
      if(localStorage.getItem("opk_trail_rrfp")!==fp){
        try{ localStorage.setItem("opk_trail_rrfp", fp); }catch(e){}
        trailAdd("connected — last boot was a "+label+(hpc?(" PC="+hx(hpc)):"")+" (page wasn't open to catch it live)");
        log("the puck's last boot followed a "+label+" (the panel wasn't open to see it) — open Diagnostics for the flight trail", {level:"error", kind:"device"});
      }
    }
    // Auto-load the flight-recorder trail once per connection when the last boot was a real crash (watchdog/
    // lockup/hardfault) -- the trail is the post-mortem of what wedged the board. Deferred to the poll loop so
    // it doesn't nest transferIn inside this refresh.
    if (RR_FAULT.has(code) && !window._flightAuto){ window._flightAuto=true; window._autoFlight=true; }
  }

  // per-type trackpad->stick mapping (blob v20, firmware p[187..194] -> JS p[185..192])
  const padStickCap=(p[0]>=20 && p.length>192);
  let buildId="";
  for(let i=39;i<51 && i<p.length && p[i];i++) buildId+=String.fromCharCode(p[i]);
  $("#updInstalled").textContent = buildId || "—"; // mirrored on the Firmware-update tab
  updateVersionUI();
  updateFwGate(); // (re)evaluate the firmware-tab gate on every blob — version is at p[0]
  checkUpdateNotice(); // needs BOTH the installed version (this blob) and relCache (fetched on connect)
  setSlider("mDiv",mDiv); setSlider("mFric",mFric);
  $("#persistMode").textContent = persistMode? "on":"off"; $("#persistMode").classList.toggle("active",!!persistMode);
  // why the firmware turned it off by itself (blob p[254], JS [252]: bit 7 = guard present, bits 0..1 = reason)
  const pg=$("#persistGuardNote");
  if(pg){
    const why=(p.length>252 && (p[252]&0x80) && !persistMode) ? (p[252]&3) : 0;
    pg.textContent=PERSIST_GUARD_WHY[why]||"";
    pg.classList.toggle("hide",!why);
  }
  { const la=((p.length>179 && p[179] === 0xEE) || (p.length>197 && p[197] === 0xEE)); $("#isMachineInternal").textContent = la?"on":"off"; $("#isMachineInternal").classList.toggle("active",!!la); }
  // per-type button config (blob v10/v17): 4 types x 9 bytes. readBlob() strips the 2-byte [0xA5][len] header, so
  // the firmware's buffer index 75 lands at JS index 73 here.
  const profCap=profilesCapable();
  syncProfileVisibility();
  profilesNoteBlob(p);
  jc2SetNoteBlob(); jc2SetApply();
  // Joy-Con 2 and Xbox Series X own profiles have their own tabs; there the dot is on them rather than Switch/Xbox
  const jc2Own=jc2ProfilesCapable(), xbsxOwn=xbsxProfilesCapable(), gcOwn=gcProfilesCapable();
  const isXbsxMode=mode===20||mode===21||mode===24||mode===25;
  // the Switch 2 modes (Joy-Con 2, Pro Controller 2) share the Joy-Con 2 profiles; the GameCube ones have their own
  const isSw2Mode=mode===14||mode===17||mode===18, isGcMode=mode===19||mode===26||mode===27;
  if(gcEl.tab){
    gcEl.tab.classList.toggle("hide",!gcOwn);
    gcEl.activeDot.style.display = gcOwn && isGcMode ? "" : "none";
    if(!gcOwn && currentType()===GC_TYPE) setTab(1);
  }
  if(jc2El.tab){
    jc2El.tab.classList.toggle("hide",!jc2Own);
    jc2El.activeDot.style.display = jc2Own && isSw2Mode ? "" : "none";
    if(!jc2Own && currentType()===JC2_TYPE) setTab(1);
  }
  if(xbsxEl.tab){
    xbsxEl.tab.classList.toggle("hide",!xbsxOwn);
    xbsxEl.activeDot.style.display = xbsxOwn && isXbsxMode ? "" : "none";
    if(!xbsxOwn && currentType()===XBSX_TYPE) setTab(0);
  }
  if(p.length>=73+TYPE_DEFS.length*9){
    const activeEt=(jc2Own && isSw2Mode) || (xbsxOwn && isXbsxMode) || (gcOwn && isGcMode) ? -1 : etypeForMode(mode);
    typeEls.forEach((rec,et)=>{
      const q=73+et*9;
      const back=[p[q],p[q+1],p[q+2],p[q+3]], qam=p[q+4], ab=p[q+5], pad=p[q+6], led=p[q+7], rum=p[q+8];
      rec.back.forEach((sel,i)=>{ if(!held(sel)) sel.value=back[i]; });
      if(!held(rec.qam)) rec.qam.value=qam;
      rec.abSwap.textContent=ab?"on":"off"; rec.abSwap.classList.toggle("active",!!ab);
      if(document.activeElement!==rec.pad) rec.pad.value=pad;
      rec.rumble.textContent=rum?"on":"off"; rec.rumble.classList.toggle("active",!!rum);
      if(rec.audioHaptics){
        const audOn = (p.length>196)?(p[196]!==0):true;
        rec.audioHaptics.textContent=audOn?"on":"off";
        rec.audioHaptics.classList.toggle("active",audOn);
      }
      if(rec.createTouch){
        const on=p[0]>=29 && p.length>208 && p[208]!==0;
        rec.createTouch.textContent=on?"on":"off";
        rec.createTouch.classList.toggle("active",on);
      }
      const perType=p[0]>=30;
      if(rec.audioStyle){
        const v = perType ? hapValue(p,HAP.STYLE,et) : (p.length>203 && p[203]<=3)?p[203]:1;
        if(document.activeElement!==rec.audioStyle) rec.audioStyle.value=v;
      }
      if(rec.speaker){
        const cap=p[0]>=26 && p.length>206;
        rec.speakerWrap.classList.toggle("hide",!cap);
        if(cap && document.activeElement!==rec.speaker) rec.speaker.value=p[206]*2;
      }
      if(rec.speakerOut){
        // firmware p[259] = 1 + output (0 = no such setting)
        const cap=p.length>257 && p[257]>0 && p[257]<=4;
        rec.speakerOutWrap.classList.toggle("hide",!cap);
        if(cap && document.activeElement!==rec.speakerOut) rec.speakerOut.value=p[257]-1;
      }
      if(rec.lift){
        const cap=perType && p.length>hapIndex(HAP.LIFT,et);
        rec.liftWrap.classList.toggle("hide",!cap);
        if(cap && document.activeElement!==rec.lift) rec.lift.value=hapValue(p,HAP.LIFT,et);
      }
      if(rec.prof && rec.prof.qamSelect){
        const cap=p.length>QAM_SELECT_INDEX0+et;
        rec.prof.qamSelect.closest(".row").classList.toggle("hide",!cap);
        if(cap && !held(rec.prof.qamSelect)){ rec.prof.qamSelect.value=p[QAM_SELECT_INDEX0+et]; repaintGlyphSelects(); }
      }
      if(rec.dpad){
        const cap=perType && p.length>hapIndex(HAP.DPAD,et);
        rec.dpadWrap.classList.toggle("hide",!cap);
        if(cap && document.activeElement!==rec.dpad) rec.dpad.value=hapValue(p,HAP.DPAD,et);
      }
      if(rec.trig){
        const cap=perType && p.length>hapIndex(HAP.TRIG,et);
        rec.trigWrap.classList.toggle("hide",!cap);
        if(cap && document.activeElement!==rec.trig) rec.trig.value=hapValue(p,HAP.TRIG,et);
      }
      if(rec.limiter){
        const cap=p[0]>=27 && p.length>207;
        rec.limiterWrap.classList.toggle("hide",!cap);
        if(cap && document.activeElement!==rec.limiter) rec.limiter.value=perType?hapValue(p,HAP.KNEE,et):p[207];
      }
      // v30: per-type click strength and movement-tick spacing / strength. Click needs Trackpad haptics on or clicks-only, ticks need On.
      rec.padHap.classList.toggle("hide", !perType);
      if(perType){
        const click=hapValue(p,HAP.CLICK,et), tick=hapValue(p,HAP.TICK,et), tickG=hapValue(p,HAP.TICKGAIN,et)??11;
        if(!held(rec.padClick)){ rec.padClick.value=click; rec.padClickV.textContent=rec.padClickFmt(click); }
        if(!held(rec.padTick)){ rec.padTick.value=tick; rec.padTickV.textContent=PAD_TICK_LABELS[tick]||tick; }
        if(!held(rec.padTickG)){ rec.padTickG.value=tickG; rec.padTickGV.textContent=rec.padClickFmt(tickG,"tickGain"); }
        rec.padClick.disabled=(pad===0); rec.padTick.disabled=(pad!==1); rec.padTickG.disabled=(pad!==1||tick===0);
      }
      if(rec.hdStyle){
        rec.hdStyleWrap.classList.toggle("hide",!perType);
        if(perType && document.activeElement!==rec.hdStyle) rec.hdStyle.value=hapValue(p,HAP.STYLE,et);
      }
      if(rec.audioGain && p.length>195){
        // v30: 0-100%; older builds report percent/2 of 10-500%
        const gain = p[0]>=30 ? p[195] : Math.min(100, Math.round(p[195]*2/5));
        if(document.activeElement!==rec.audioGain){
          rec.audioGain.value = gain;
          rec.audioGainV.textContent = rec.audioGainLabel(gain);
        }
      }
      if(document.activeElement!==rec.led){ rec.led.value=led; rec.ledV.textContent=(led===0)?"Auto":led+"%"; }
      rec.padStick.forEach((sel,pad)=>{
        // hidden entirely on firmware too old to speak the mapping, so the panel never shows a dead control
        sel.closest(".row").classList.toggle("hide", !padStickCap);
        // with profiles the selects show the profile being edited (renderProfiles), not the active one
        if(padStickCap && !profCap && !held(sel)) sel.value=p[185+et*2+pad];
      });
      padClickLock(et);
      // dot marks the type matching the current puck mode
      rec.activeDot.style.display = (et===activeEt) ? "" : "none";
    });
    // open the tab for the current mode's type on first load (then leave the user's choice alone)
    if(!S.tabInited){ S.tabInited=true; setTab(mode===3 && lizCap ? LIZARD_TAB : isSw2Mode && jc2Own ? JC2_TYPE : isXbsxMode && xbsxOwn ? XBSX_TYPE : isGcMode && gcOwn ? GC_TYPE : (activeEt>=0?activeEt:0)); syncMapNav(); }
  }
  syncMotionCap(p); // op 0x2A (status v28+)
  // v28+: the motion view writes this line from the selected controller; the blob's copy is whichever slot was
  // polled last, so with a second controller bonded it would keep flipping to that one's (offline) zeros
  if(p.length>=60 && p[0]<28){ const s16=(o)=>{ let v=p[o]|(p[o+1]<<8); return v>32767?v-65536:v; };
    const ax=s16(54),ay=s16(56),az=s16(58);
    const amag=Math.round(Math.sqrt(ax*ax+ay*ay+az*az));
    $("#stImu").textContent = `a=(${ax}, ${ay}, ${az})  |a|=${amag}`;
  }
  { const sel=$("#swGyroMap");
    $("#swGyroMapBlock").classList.toggle("hide", !gyroMapCap);
    $("#swGyroOld").classList.toggle("hide", gyroMapCap);
    if(gyroMapCap && document.activeElement!==sel) sel.value=swGyroLegacy; }
  { // v25: grip strength is per type (the Profiles page's Feedback tab)
    const perType=(p[0]>=25 && p.length>213);
    typeEls.forEach((rec,et)=>{
      rec.rumbleSclWrap.classList.toggle("hide", !perType);
      if(!perType) return;
      const pct=p[210+et]*2;
      if(!held(rec.rumbleScl)) rec.rumbleScl.value=pct;
    }); }
  { const trigCap=(p[0]>=24 && p.length>205), ti=$("#trigInner"), to=$("#trigOuter");
    $("#trigCard").classList.toggle("hide", !trigCap);
    // per-profile firmware: the card shows the profile picked on the Profiles page (profset.js), not the live value
    if(trigCap && !psCapable()){
      if(!held(ti)) ti.value=p[204];
      if(!held(to)) to.value=p[205];
    } }
  { const ledCap = (p.length >= 201);
    $("#ledBlock").classList.toggle("hide", !ledCap);
    $("#ledOld").classList.toggle("hide", ledCap);
    if(ledCap){
      const ledMode = p[197], ledPinA = p[198], ledPinB = p[199], ledPolarity = p[200];
      const ledModeB = p.length >= 202 ? p[201] : 3;
      const ledPolarityB = p.length >= 203 ? p[202] : 1;
      const modeSel = $("#ledMode"), modeASel = $("#ledModeA"), modeBSel = $("#ledModeB");
      const polASel = $("#ledPolarityA"), polBSel = $("#ledPolarityB");
      const preSel = $("#ledPreset");
      const pinAIn = $("#ledPinA"), pinBIn = $("#ledPinB");
      if(document.activeElement !== modeSel) modeSel.value = ledMode;
      if(modeASel && document.activeElement !== modeASel) modeASel.value = ledMode;
      if(modeBSel && document.activeElement !== modeBSel) modeBSel.value = ledModeB;
      if(polASel && document.activeElement !== polASel) polASel.value = ledPolarity;
      if(polBSel && document.activeElement !== polBSel) polBSel.value = ledPolarityB;
      if(document.activeElement !== pinAIn) pinAIn.value = ledPinA;
      if(document.activeElement !== pinBIn) pinBIn.value = ledPinB;
      const customFocused = $("#ledCustomPins").contains(document.activeElement);
      if(document.activeElement !== preSel && !customFocused){
        let preset = "custom";
        if(ledPinA === 24 && ledPinB === 255 && ledPolarity === 1) preset = "supermini";
        else if(ledPinA === 11 && ledPinB === 255 && ledPolarity === 0) preset = "nordic_dongle";
        else if(ledPinA === 3 && ledPinB === 255 && ledPolarity === 1) preset = "feather";
        else if(ledPinA === 4 && ledPinB === 255 && ledPolarity === 1) preset = "feather_conn";
        if(preSel.value !== "custom" || preset === "custom"){
          preSel.value = preset;
          const isCustom = (preset === "custom");
          $("#ledCustomPins").classList.toggle("hide", !isCustom);
          if($("#ledModeRow")) $("#ledModeRow").classList.toggle("hide", isCustom);
        }
      }
    } }
  for(const sel of document.querySelectorAll("select.chord")){
    for(const o of sel.options) o.hidden = !modeAvailable(+o.value) && +o.value !== chord[+sel.dataset.i];
    if(document.activeElement!==sel) sel.value=chord[+sel.dataset.i];
  }
  $("#dpadChords").classList.toggle("hide", !dpadCap);
  $("#dpadOld").classList.toggle("hide", dpadCap);
  if(dpadCap) for(const sel of document.querySelectorAll("select.chordD")){
    for(const o of sel.options) o.hidden = !modeAvailable(+o.value) && +o.value !== chordD[+sel.dataset.i];
    if(document.activeElement!==sel) sel.value=chordD[+sel.dataset.i];
  }
  repaintGlyphSelects();
  syncNav(); // cards above may have appeared or hidden (lizard, triggers, RF, logging build)
}
export const SC_BITS=[['scQam',1,false],['scFeedback',8,false],['scEnabled',32,false],['scTouchpad',64,true]];

// RF channels (Advanced): the recovery readout and the hitch-aware moves share one card, shown while either is
export function syncRfCard(){
  const c=$("#rfRecoveryCard");
  if(c) c.classList.toggle("hide", $("#rfRecoveryBody").classList.contains("hide") && $("#advHitchCard").classList.contains("hide"));
}
