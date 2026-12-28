import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $, held, log, N, setNote } from './util.js';
import { setField } from './protocol.js';
import { PSF, PS_GC, PS_XBSX, onProfset, psRec, psSet, psWriteField } from './profset.js';
// the cards here set the shown profile's record on firmware that keeps feedback per profile (profset.js), else the field
const typeField = (f, v) => psWriteField(f, v, setField);
import { MODE_MAINLINES, MODE_NAMES } from './status.js';
import { openNav } from './nav.js';
import { iconEl } from './icons.js';
import { glyphSelect } from './glyphselect.js';
import { makeStepper } from './stepper.js';
import { makeOnOff } from './onoff.js';
import { GC_TYPE, JC2_TYPE, XBSX_TYPE, buildPadClick, buildProfileCards, gcProfilesCapable, jc2ProfilesCapable, padClickLock, profileOp, profilesCapable, setPadStick, xbsxProfilesCapable } from './profiles.js';
import { buildGcSettings, buildJc2Settings, jc2SetCapable } from './jc2set.js';
import { tagCard } from './profnav.js';
import { buildOctCard, renderOct } from './octagon.js';
import { buildImpTone, impCapable, impRender } from './imptone.js';

// Per-emulated-type config (must match firmware ET_* order: Xbox=0, Switch=1, DS4=2, DS5=3). Each type lists
// only the remap targets that exist on that controller. Field id sent to firmware = 40 + et*9 + k
// (k: 0..3 back paddles, 4 QAM, 5 A/B-swap, 6 trackpad-haptics, 7 LED brightness, 8 rumble). Blob v17 reads them back at p[73 + et*9 + ...].
const DPAD = {12:"D-pad Up",13:"D-pad Down",14:"D-pad Left",15:"D-pad Right"};
// each label's glyph, shown beside the name in the remap lists (panel/icons.js)
export const BTN_GLYPH = {
  A:"A", B:"B", X:"X", Y:"Y", LB:"LB", RB:"RB", L3:"L3", R3:"R3", Back:"view", Start:"menu", Guide:"guide", LT:"LT", RT:"RT",
  "D-pad Up":"up", "D-pad Down":"down", "D-pad Left":"left", "D-pad Right":"right",
  L:"swL", R:"swR", "L-Stick":"L3", "R-Stick":"R3", Minus:"minus", Plus:"plus", Home:"home", ZL:"ZL", ZR:"ZR", "Capture / Screenshot":"capture",
  Cross:"cross", Circle:"circle", Square:"square", Triangle:"triangle", L1:"L1", R1:"R1", Create:"view", Options:"menu", PS:"ps", L2:"L2", R2:"R2",
  "Touchpad Click":"padClick", Mute:"mute", Share:"capture",
};
// padTargets: the trackpad click targets (codes 21 left, 22 right) a mode does something with. Xbox 360 mode clicks
// its mouse with them (22 the left button, 21 the right); the PlayStation modes press that half of the touchpad;
// the Switch modes have no use for them, so they are not offered.
const PS_PADS = {21:["Touchpad click, left half","padClickL"],22:["Touchpad click, right half","padClickR"]};
export const TYPE_DEFS = [
  {key:"XBOX", name:"Xbox", labels:{1:"A",2:"B",3:"X",4:"Y",5:"LB",6:"RB",7:"L3",8:"R3",9:"Back",10:"Start",11:"Guide",19:"LT",20:"RT",...DPAD},
    padTargets:{21:["Mouse right click","mouseR"],22:["Mouse left click","mouseL"]}},
  {key:"SWITCH", name:"Switch", nintendo:true, labels:{1:"A",2:"B",3:"X",4:"Y",5:"L",6:"R",7:"L-Stick",8:"R-Stick",9:"Minus",10:"Plus",11:"Home",19:"ZL",20:"ZR",...DPAD,18:"Capture / Screenshot"}, padTargets:{},
    haptics:{rumble:100}},
  {key:"DS4", name:"DS4", labels:{1:"Cross",2:"Circle",3:"Square",4:"Triangle",5:"L1",6:"R1",7:"L3",8:"R3",9:"Create",10:"Options",11:"PS",19:"L2",20:"R2",...DPAD,16:"Touchpad Click"}, padTargets:PS_PADS},
  {key:"DS5", name:"DS5", labels:{1:"Cross",2:"Circle",3:"Square",4:"Triangle",5:"L1",6:"R1",7:"L3",8:"R3",9:"Create",10:"Options",11:"PS",19:"L2",20:"R2",...DPAD,16:"Touchpad Click",17:"Mute"}, padTargets:PS_PADS,
    haptics:{lift:0}},
];
// Joy-Con 2 mode's own profiles (profiles.js JC2_TYPE): the Switch buttons plus the ones only a Joy-Con 2 has, the
// SL/SR on each rail and GameChat (firmware REMAP_CODE_JC2_*). Its trackpad clicks are the Joy-Con 2 mouse buttons
// while that pad is the mouse (L, R), the stick click on that side otherwise.
const JC2_DEF = {key:"JC2", name:"Switch 2", nintendo:true,
  labels:{...TYPE_DEFS[1].labels, 23:"SL (left Joy-Con)", 24:"SR (left Joy-Con)", 25:"SL (right Joy-Con)", 26:"SR (right Joy-Con)", 27:"GameChat (C)"},
  padTargets:{21:["Left mouse click (L, or L-Stick without the mouse)","padClickL"], 22:["Right mouse click (R, or R-Stick without the mouse)","padClickR"]}};
// what touching a pad does in Joy-Con 2 mode: the firmware's PS_OFF, PS_MOUSE, PS_LEFT, PS_RIGHT
const JC2_TOUCH = [[0,"Off"],[6,"Mouse"],[1,"Left stick","stickL"],[2,"Right stick","stickR"]];
export const jc2El = {sec:null, tab:null, activeDot:null, padStick:[], prof:null};
// Xbox Series X / Elite Series 2 own profiles (profiles.js XBSX_TYPE = 6): standard Xbox labels + Share (code 18).
const XBSX_DEF = {key:"XBSX", name:"Xbox Series X",
  labels:{...TYPE_DEFS[0].labels, 18:"Share"}, padTargets:{}};
export const xbsxEl = {sec:null, tab:null, activeDot:null, padStick:[], prof:null};
// The GameCube modes' own profiles (profiles.js GC_TYPE = 7, firmware BM_GC): the NSO GameCube controller's buttons.
// LB / RB press the digital L / R, LT / RT the analog L / R pulled all the way (with its end click); codes 27..29 are
// C (the NSO controller's GameChat button), Z and ZL (firmware REMAP_CODE_JC2_CHAT, REMAP_CODE_GC_Z / _ZL). The
// controller has no stick clicks and no Minus.
const GC_DEF = {key:"GC", name:"GameCube", nintendo:true,
  labels:{1:"A",2:"B",3:"X",4:"Y",5:"L (digital)",6:"R (digital)",10:"Start",11:"Home",19:"L (full pull)",20:"R (full pull)",...DPAD,18:"Capture",27:"C",28:"Z",29:"ZL"}, padTargets:{}};
export const gcEl = {sec:null, tab:null, activeDot:null, padStick:[], prof:null};
function renderGc(){
  const r = psRec(PS_GC, S.profileSel[GC_TYPE] | 0);
  if(!r || !gcEl.rumble) return;
  gcEl.rumble.textContent = r[PSF.RUMBLE] ? "on" : "off"; gcEl.rumble.classList.toggle("active", !!r[PSF.RUMBLE]);
  if(!held(gcEl.rumbleScl)) gcEl.rumbleScl.value = r[PSF.RUMBLE2] * 2;
}
// Extension button option lists for Elite Series 2 and DualSense Edge tabs
const EXT_OPTS = {
  elite2: {
    back: [[0,"— use Button map —"],[1,"P1 (Upper Right)"],[2,"P2 (Lower Right)"],[3,"P3 (Upper Left)"],[4,"P4 (Lower Left)"]],
    pad: [[0,"Off (normal trackpad)"],[1,"Click → P1 (Upper Right)"],[2,"Click → P2 (Lower Right)"],[3,"Click → P3 (Upper Left)"],[4,"Click → P4 (Lower Left)"],
      [5,"Touch → P1 (Upper Right)"],[6,"Touch → P2 (Lower Right)"],[7,"Touch → P3 (Upper Left)"],[8,"Touch → P4 (Lower Left)"],
      [9,"Click top/bottom split"],[10,"Touch top/bottom split"]],
    nativeLabel: "Native back paddles",
    note: N("Controls Elite Series 2 native back paddles (P1–P4) when running in Elite Series 2 mode.",
      ["When Native back paddles is on, SC2 back buttons assigned below send native Elite 2 paddles instead of their Button map entries.",
        "Set any back button to \"— use Button map —\" to keep its Button map entry while other back buttons act as native paddles.",
        "Trackpad split: Left trackpad top = P3, bottom = P4; Right trackpad top = P1, bottom = P2."]),
  },
  edge: {
    back: [[0,"— use Button map —"],[1,"Left Paddle"],[2,"Right Paddle"],[3,"Left Fn"],[4,"Right Fn"]],
    pad: [[0,"Off (normal touchpad)"],[1,"Click → Left Paddle"],[2,"Click → Right Paddle"],[3,"Click → Left Fn"],[4,"Click → Right Fn"],
      [5,"Touch → Left Paddle"],[6,"Touch → Right Paddle"],[7,"Touch → Left Fn"],[8,"Touch → Right Fn"],
      [9,"Click top/bottom split (Paddle / Fn)"],[10,"Touch top/bottom split (Paddle / Fn)"]],
    nativeLabel: "Native Edge buttons (Paddles + Fn)",
    note: N("Controls DualSense Edge native extra buttons (Left/Right Paddles and Left/Right Fn) when running in DualSense Edge mode.",
      ["When enabled, SC2 back buttons assigned below send native DualSense Edge inputs instead of their Button map entries.",
        "Trackpad split: Left trackpad top = Left Paddle, bottom = Left Fn; Right trackpad top = Right Paddle, bottom = Right Fn.",
        "Touch mappings suppress DualSense touchpad contact on that half so the same thumb does not drag a cursor."]),
  },
};
const extCards = {};
function buildExtCard(sec, kind, title, cfgKey){
  const cfg = EXT_OPTS[cfgKey];
  const c = document.createElement("div"); c.className = "card span";
  const h = document.createElement("h2"); h.textContent = title; c.appendChild(h);
  tagCard(c, title);
  const mkRow = (label, el) => { const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label"); l.textContent = label; r.append(l, el); c.appendChild(r); return r; };
  const nativeBtn = document.createElement("button"); nativeBtn.textContent = "on";
  mkRow(cfg.nativeLabel, nativeBtn);
  const psSel = () => (S.profileSel[kind] | 0);
  nativeBtn.onclick = () => {
    const r = psRec(kind, psSel()); if(!r) return;
    psSet(kind, psSel(), PSF.EXT_NATIVE, r[PSF.EXT_NATIVE] ? 0 : 1);
  };
  const backGrid = document.createElement("div"); backGrid.className = "mapsrc"; c.appendChild(backGrid);
  const backSels = BACK_KEYS.map((bk, i) => {
    const s = document.createElement("select");
    for(const [v, lbl] of cfg.back){ const o = document.createElement("option"); o.value = v; o.textContent = lbl; s.appendChild(o); }
    const g = document.createElement("div"); g.className = "mapsrc-group";
    const r = document.createElement("div"); r.className = "row"; r.style.margin = "0";
    const l = document.createElement("label"); l.append(iconEl(bk), " " + bk);
    r.append(l, s); g.appendChild(r); backGrid.appendChild(g);
    s.addEventListener("change", () => psSet(kind, psSel(), PSF.EXT_BACK_L4 + i, +s.value));
    return s;
  });
  const padGrid = document.createElement("div"); padGrid.className = "mapsrc"; padGrid.style.marginTop = "10px"; c.appendChild(padGrid);
  const padSels = ["Left trackpad", "Right trackpad"].map((lbl, p) => {
    const s = document.createElement("select");
    for(const [v, text] of cfg.pad){ const o = document.createElement("option"); o.value = v; o.textContent = text; s.appendChild(o); }
    const g = document.createElement("div"); g.className = "mapsrc-group";
    const r = document.createElement("div"); r.className = "row"; r.style.margin = "0";
    const l = document.createElement("label"); l.append(iconEl(p ? "padR" : "padL"), " " + lbl);
    r.append(l, s); g.appendChild(r); padGrid.appendChild(g);
    s.addEventListener("change", () => psSet(kind, psSel(), PSF.EXT_PAD_L + p, +s.value));
    return s;
  });
  const note = document.createElement("p"); note.className = "note";
  setNote(note, cfg.note); c.appendChild(note);
  sec.appendChild(c);
  extCards[kind] = {card: c, nativeBtn, backSels, padSels};
}
function renderExtAndXbsx(){
  for(const kStr of Object.keys(extCards)){
    const kind = +kStr, ec = extCards[kind], r = psRec(kind, S.profileSel[kind] | 0);
    if(!r || r.length <= PSF.EXT_PAD_R) continue;
    const on = !!r[PSF.EXT_NATIVE];
    ec.nativeBtn.textContent = on ? "on" : "off";
    ec.nativeBtn.classList.toggle("active", on);
    ec.backSels.forEach((s, i) => { s.disabled = !on; if(!held(s)) s.value = r[PSF.EXT_BACK_L4 + i]; });
    ec.padSels.forEach((s, p) => { if(!held(s)) s.value = r[PSF.EXT_PAD_L + p]; });
  }
  const r = psRec(PS_XBSX, S.profileSel[XBSX_TYPE] | 0);
  if(r && xbsxEl.rumble){
    const pad = r[PSF.PAD_HAP], rum = r[PSF.RUMBLE], led = r[PSF.LED];
    if(!held(xbsxEl.pad)) xbsxEl.pad.value = pad;
    if(!held(xbsxEl.dpad)) xbsxEl.dpad.value = r[PSF.HAP + HAP.DPAD];
    const click = r[PSF.HAP + HAP.CLICK], tick = r[PSF.HAP + HAP.TICK], tickG = r[PSF.HAP + HAP.TICKGAIN];
    if(!held(xbsxEl.padClick)){ xbsxEl.padClick.value = click; xbsxEl.padClickV.textContent = xbsxEl.padClickFmt(click); }
    if(!held(xbsxEl.padTick)){ xbsxEl.padTick.value = tick; xbsxEl.padTickV.textContent = PAD_TICK_LABELS[tick] || tick; }
    if(!held(xbsxEl.padTickG)){ xbsxEl.padTickG.value = tickG; xbsxEl.padTickGV.textContent = xbsxEl.padClickFmt(tickG, "tickGain"); }
    xbsxEl.padClick.disabled = (pad === 0); xbsxEl.padTick.disabled = (pad !== 1); xbsxEl.padTickG.disabled = (pad !== 1 || tick === 0);
    xbsxEl.rumble.textContent = rum ? "on" : "off"; xbsxEl.rumble.classList.toggle("active", !!rum);
    if(!held(xbsxEl.rumbleScl)) xbsxEl.rumbleScl.value = r[PSF.RUMBLE2] * 2;
    if(!held(xbsxEl.trig)) xbsxEl.trig.value = r[PSF.HAP + HAP.TRIG];
    // with the trackpad tones (imptone.js) the older strength is the grips' alone; before them it scaled both
    const trig = r[PSF.HAP + HAP.TRIG], tones = impCapable(), hasImp = r.length > PSF.IMP_GAIN;
    xbsxEl.impRow.classList.toggle("hide", !hasImp || (tones && !(trig & 2)));
    xbsxEl.impRow.firstChild.textContent = tones ? "Grip strength" : "Trigger haptics strength";
    xbsxEl.trigNote.querySelectorAll("li")[1].classList.toggle("hide", tones);
    if(hasImp){
      if(!held(xbsxEl.imp)){ xbsxEl.imp.value = r[PSF.IMP_GAIN]; xbsxEl.impV.textContent = xbsxEl.impFmt(r[PSF.IMP_GAIN]); }
      xbsxEl.imp.disabled = trig === 0;
    }
    impRender(!!(trig & 1));
    if(!held(xbsxEl.led)){ xbsxEl.led.value = led; xbsxEl.ledV.textContent = led === 0 ? "Auto" : led + "%"; }
  }
}
// Grip strength (percent) and haptic style a type starts with: the firmware's g_typeRumbleScaleDefault and kHapticStyleDefault
const typeDefaults=def=>({rumble:200,style:3,click:26,tick:0,tickGain:11,knee:85,lift:1,trig:1,dpad:1,...def.haptics});
// movement-tick spacing: 0 leaves the ticks to the controller (fixed strength), 1..4 have the puck play them, a wider to a
// narrower distance apart
export const PAD_TICK_LABELS=["Controller's own","Sparse","Normal","Dense","Densest"];
// click step 0..31 to dB (mirror of firmware padClickGainDb): -20..-1, then +1..+12; 0 dB is the legacy haptic stop
export const clickDb=step=>step<20?step-20:step-19;
// Which emulated type a USB mode belongs to (mirror of firmware etypeForMode); -1 = puck mode (no type).
export function etypeForMode(m){ switch(m){case 1:case 10:case 15:case 20:case 21:case 24:case 25:return 0; case 2:case 4:case 14:case 17:case 18:case 19:case 26:case 27:return 1; case 6:case 8:case 9:return 2; case 5:case 7:case 13:case 22:case 23:return 3; default:return -1;} }
// the firmware's back[] order; each label is the paddle glyph (full name on hover) plus its short name
const BACK_KEYS = ["L4","R4","L5","R5"];
export const typeEls = []; // one entry per TYPE_DEFS: {sec, tab, activeDot, back[], qam, abSwap, pad, led, ledV, rumble, padStick[]}
// Trackpad -> joystick mapping (firmware PS_OFF/PS_LEFT/PS_RIGHT). Field id = PAD_STICK_FIELD0 + et*2 + pad
// (pad 0 = left trackpad, 1 = right). While mapped and touched the pad drives that stick; on release the
// stick re-centers, and an untouched mapped pad leaves the physical stick in control.
export const PAD_STICK_FIELD0 = 80;
// What touching a pad does, per type and pad. 0 is what the pad does with no mapping: the touchpad on the
// PlayStation types, the mouse on the Xbox right pad, nothing on the rest. 5 ignores the touch; it is offered
// only where 0 does something, as "Off" already is nothing. The D-pad modes read the pad in Switch Pro mode only.
export const PAD_DISABLED = 5;
// a PlayStation trackpad reporting across the whole touchpad instead of its own half (firmware cap3 bit 7)
export const PAD_FULL = 7;
function padTouchOptions(def, pad){
  const off = def.key==="XBOX" ? (pad ? "Mouse" : "Off") : (def.key==="SWITCH" || def.key==="XBSX" || def.key==="GC") ? "Off" : "Touchpad, "+(pad ? "right" : "left")+" half";
  const o = [[0,off]];
  if(def.labels[16]) o.push([PAD_FULL,"Touchpad, whole","padClick"]);
  if(off !== "Off") o.push([PAD_DISABLED,"Disabled"]);
  o.push([1,"Left stick","stickL"],[2,"Right stick","stickR"]);
  o.push([3,"D-pad on touch"],[4,"D-pad on click"]);
  return o;
}
function mkSelect(def, includeNone){
  const sel=document.createElement("select");
  if(includeNone){ const o=document.createElement("option"); o.value=0; o.textContent="— none —"; sel.appendChild(o); }
  else { const o=document.createElement("option"); o.value=0; o.textContent="Default (per-mode)"; sel.appendChild(o); }
  for(const c of Object.keys(def.labels).map(Number).sort((a,b)=>a-b)){
    const o=document.createElement("option"); o.value=c; o.textContent=def.labels[c];
    if(BTN_GLYPH[def.labels[c]]) o.dataset.glyph=BTN_GLYPH[def.labels[c]];
    sel.appendChild(o); }
  return sel;
}
// s = 0xAE frame payload: [ver][digital trigger click + 1 (0 = none)][ZL/ZR point %][35 unused][swDpadHaptics][storageState][hdPadScale/2][4 unused]
// [swQamSelect][shortcutFlags][8 unused]
export function swStatusApply(s){
  lizardHapticsApply(s);
  const capable=!!s;
  // firmware with the per-type D-pad click feedback shows it on every tab instead
  const perTypeDpad=!!(S.lastP && S.lastP.length>hapIndex(HAP.DPAD,3));
  $("#swClickControls").classList.toggle("hide",!capable || perTypeDpad);
  $("#swBonds").textContent=S.lastP && S.lastP.length>60?S.lastP[60]:"—";
  $("#swStorage").textContent=capable?(["Unavailable","Ready","Initialized","Save failed"][s[39]]||"Unknown"):"Not reported";
  const storageBad=capable && (s[39]===0 || s[39]===3);
  $("#swStorageWarning").classList.toggle("hide",!storageBad);
  $("#swStorageWarning").textContent=storageBad?"Saved storage needs attention. Export a backup of your current setup. Failed saves retain the previous saved files; automatic erasing is disabled for nonblank storage.":"";
  if(capable && document.activeElement!==$("#swClickFeedback")) $("#swClickFeedback").value=s[38];
}

// Button mapping tabs: 0..3 = TYPE_DEFS profiles, LIZARD_TAB = the lizard (desktop) binding map
export const LIZARD_TAB = 4;
let curTab=0;
export function setTab(et){
  if(et===JC2_TYPE && !jc2ProfilesCapable()) et=1;
  if(et===XBSX_TYPE && !xbsxProfilesCapable()) et=0;
  if(et===GC_TYPE && !gcProfilesCapable()) et=1;
  curTab=et;
  // the Profiles page's kind (profset.js, profnav.js): told once the panes below have switched
  S.mapKind=et; queueMicrotask(()=>document.dispatchEvent(new CustomEvent("profctx")));
  typeEls.forEach((rec,i)=>{ rec.sec.style.display = (i===et) ? "" : "none"; rec.tab.classList.toggle("active", i===et); });
  if(jc2El.sec){ jc2El.sec.style.display = et===JC2_TYPE ? "" : "none"; jc2El.tab.classList.toggle("active", et===JC2_TYPE); }
  if(xbsxEl.sec){ xbsxEl.sec.style.display = et===XBSX_TYPE ? "" : "none"; xbsxEl.tab.classList.toggle("active", et===XBSX_TYPE); }
  if(gcEl.sec){ gcEl.sec.style.display = et===GC_TYPE ? "" : "none"; gcEl.tab.classList.toggle("active", et===GC_TYPE); }
  $("#mapTabLizard").classList.toggle("active", et===LIZARD_TAB);
  $("#mapTypesPane").classList.toggle("hide", et===LIZARD_TAB);
  $("#mapLizardPane").classList.toggle("hide", et!==LIZARD_TAB);
  // the trackpad mouse card is one setting shared by the Xbox and Lizard profiles: show it in whichever is open
  if(et===0) typeEls[0].mouseHost.appendChild($("#mouseCard"));
  else if(et===LIZARD_TAB) $("#mapLizardPane").appendChild($("#mouseCard"));
  // Steam mode's desktop fallback runs the Lizard profile's trackpad mouse
  $("#mouseSteamNote").classList.toggle("hide", et!==LIZARD_TAB);
  if(et===LIZARD_TAB) return;
  if(et===JC2_TYPE){
    $("#mapTypeName").textContent="· "+JC2_DEF.name;
    $("#mapUsedBy").textContent="Used by "+[14,18,17].map(m=>MODE_NAMES[m]).filter(Boolean).join(", ")+".";
    // the profile in use can change on the controller, and nothing reports it: read the profiles again
    S.profileLoadDue.add(JC2_TYPE);
    if(jc2SetCapable()) S.jc2SetDue = true;
    return;
  }
  if(et===GC_TYPE){
    $("#mapTypeName").textContent="· "+GC_DEF.name;
    $("#mapUsedBy").textContent="Used by "+[26,27,19].map(m=>MODE_NAMES[m]).join(", ")+".";
    S.profileLoadDue.add(GC_TYPE);
    if(jc2SetCapable()) S.jc2SetDue = true;
    return;
  }
  if(et===XBSX_TYPE){
    $("#mapTypeName").textContent="· "+XBSX_DEF.name;
    $("#mapUsedBy").textContent="Used by "+[20,24,21,25].map(m=>MODE_NAMES[m]).join(", ")+".";
    S.profileLoadDue.add(XBSX_TYPE);
    return;
  }
  $("#mapTypeName").textContent="· "+TYPE_DEFS[et].name;
  // Joy-Con 2 and Xbox Series X modes have their own button maps, so exclude them from Switch / Xbox tabs
  const jc2Own=jc2ProfilesCapable(), xbsxOwn=xbsxProfilesCapable(), gcOwn=gcProfilesCapable();
  $("#mapUsedBy").textContent="Used by "+MODE_NAMES.filter((n,m)=>n && etypeForMode(m)===et && !((m===14||m===17||m===18) && jc2Own) && !((m===20||m===21||m===24||m===25) && xbsxOwn) && !((m===19||m===26||m===27) && gcOwn)).join(", ")+".";
}
export function currentType(){ return curTab; }

// Factory values for what one profile's tab shows: the firmware's g_type[] initialisers plus the globals behind
// the DualSense and Switch Pro cards. [field, value, minimum protocol version]. The Trackpad mouse card is shared
// with the Lizard profile, so it is left alone.
function typeResetFields(et){
  const key=TYPE_DEFS[et].key, sw=key==="SWITCH", ds5=key==="DS5", b=40+et*9;
  const f=[[b,5,0],[b+1,6,0],[b+2,7,0],[b+3,8,0],[b+4,sw?18:0,0],[b+5,sw?1:0,0],[b+6,sw?0:1,0],[b+7,0,0],[b+8,1,0],
    [PAD_STICK_FIELD0+et*2,0,20],[PAD_STICK_FIELD0+et*2+1,0,20],[108+et,typeDefaults(TYPE_DEFS[et]).rumble/2,25],
    [hapField(HAP.CLICK,et),typeDefaults(TYPE_DEFS[et]).click,30],[hapField(HAP.TICK,et),typeDefaults(TYPE_DEFS[et]).tick,30],
    [hapField(HAP.TICKGAIN,et),typeDefaults(TYPE_DEFS[et]).tickGain,30]];
  // firmware before protocol 30 has one limiter for both types, and the style only on the DualSense
  const perType=S.lastP && S.lastP[0]>=30;
  if(sw||ds5) f.push(perType ? [hapField(HAP.KNEE,et),typeDefaults(TYPE_DEFS[et]).knee,30] : [115,70,27]);
  if((sw||ds5) && S.lastP && S.lastP.length>hapIndex(HAP.LIFT,et)) f.push([hapField(HAP.LIFT,et),typeDefaults(TYPE_DEFS[et]).lift,30]);
  if(ds5 && S.lastP && S.lastP.length>hapIndex(HAP.TRIG,et)) f.push([hapField(HAP.TRIG,et),typeDefaults(TYPE_DEFS[et]).trig,30]);
  if(S.lastP && S.lastP.length>hapIndex(HAP.DPAD,et)) f.push([hapField(HAP.DPAD,et),typeDefaults(TYPE_DEFS[et]).dpad,30]);
  const style=typeDefaults(TYPE_DEFS[et]).style;
  if(sw) f.push([hapField(HAP.STYLE,et),style,30]);
  if(ds5) f.push([31,1,0],perType ? [hapField(HAP.STYLE,et),style,30] : [88,style,22],[30,0,0],[114,0,26],[116,0,29]);
  // speaker output back to the trackpads, on firmware that has it (blob byte 259 nonzero)
  if(ds5 && S.lastP && S.lastP.length>257 && S.lastP[257]) f.push([189,1,0]);
  if(sw){
    f.push([38,0,19]);
    // the 0xAE frame is absent on firmware that predates these controls
    if(S.lastSw) f.push([230,1,0],[231,50,0],[239,18,0]);
    if(S.lastSw && S.lastSw[1]) f.push([190,1,0],[191,DIG_TRIG_DEFAULT,0]);
  }
  return f;
}
let mapResetBusy=false;
export async function resetTypeDefaults(et){
  if(!S.dev||mapResetBusy) return;
  if(et===JC2_TYPE) return resetJc2Defaults();
  if(et===XBSX_TYPE) return resetXbsxDefaults();
  if(et===GC_TYPE) return resetGcDefaults();
  const name=TYPE_DEFS[et].name, key=TYPE_DEFS[et].key;
  const prof=profilesCapable();
  const shared=key==="XBOX" ? "\n\nThe Trackpad mouse settings are shared with Lizard mode and stay as they are."
    : ((key==="SWITCH"||key==="DS5") && !(S.lastP && S.lastP[0]>=30)) ? "\n\nThe grip limiter is one setting shared by the Switch and DS5 controller types on this firmware, so it resets for both." : "";
  const what=prof ? "All three mapping profiles, and the trackpad, rumble and light settings" : "The button mapping, trackpad, rumble and light settings";
  if(!confirm(i18nDialog("Reset the "+name+" controller type to its defaults?\n\n"+what+" go back to their factory values, and profile 1 is put in use. This saves to the puck immediately; your current choices for this controller type are lost."+shared))) return;
  mapResetBusy=true; $("#mapReset").disabled=true;
  try{
    const ver=S.lastP?S.lastP[0]:0;
    // with profiles, the mapping and trackpad -> stick fields only reach the active profile: reset every profile instead
    const b=40+et*9, mapped=new Set([b,b+1,b+2,b+3,b+4,b+5,PAD_STICK_FIELD0+et*2,PAD_STICK_FIELD0+et*2+1,116]);
    const fields=typeResetFields(et).filter(([field,,min])=>ver>=min && !(prof && mapped.has(field)));
    if(prof){
      for(let i=0;i<3;i++) await profileOp([0x2F,et,i]);
      await profileOp([0x30,et,0]);
      S.profileSel[et]=0;
    }
    for(const [field,value] of fields) await typeField(field,value);
    log(name+" controller type reset to defaults ("+fields.length+" settings"+(prof?", 3 profiles":"")+")");
  }finally{ mapResetBusy=false; $("#mapReset").disabled=false; }
}
async function resetJc2Defaults(){
  if(!confirm(i18nDialog("Reset the Switch 2 button mapping to its defaults?\n\nAll three of its mapping profiles, with their trackpad settings, go back to the factory ones and profile 1 is put in use. The Switch controller type's settings stay as they are."))) return;
  mapResetBusy=true; $("#mapReset").disabled=true;
  try{
    for(let i=0;i<3;i++) await profileOp([0x2F,JC2_TYPE,i]);
    await profileOp([0x30,JC2_TYPE,0]);
    S.profileSel[JC2_TYPE]=0;
    log("Switch 2 button mapping reset to defaults (3 profiles)");
  }finally{ mapResetBusy=false; $("#mapReset").disabled=false; }
}
async function resetGcDefaults(){
  if(!confirm(i18nDialog("Reset the GameCube button mapping to its defaults?\n\nAll three of its mapping profiles, with their trackpad settings, go back to the factory ones and profile 1 is put in use."))) return;
  mapResetBusy=true; $("#mapReset").disabled=true;
  try{
    for(let i=0;i<3;i++) await profileOp([0x2F,GC_TYPE,i]);
    await profileOp([0x30,GC_TYPE,0]);
    S.profileSel[GC_TYPE]=0;
    log("GameCube button mapping reset to defaults (3 profiles)");
  }finally{ mapResetBusy=false; $("#mapReset").disabled=false; }
}
async function resetXbsxDefaults(){
  if(!confirm(i18nDialog("Reset the Xbox Series X controller type to its defaults?\n\nAll three mapping profiles, Share button, impulse trigger haptics, and Elite Series 2 settings go back to factory values, and profile 1 is put in use."))) return;
  mapResetBusy=true; $("#mapReset").disabled=true;
  try{
    for(let i=0;i<3;i++) await profileOp([0x2F,XBSX_TYPE,i]);
    await profileOp([0x30,XBSX_TYPE,0]);
    S.profileSel[XBSX_TYPE]=0;
    log("Xbox Series X controller type reset to defaults (3 profiles)");
  }finally{ mapResetBusy=false; $("#mapReset").disabled=false; }
}
// Strength is sent as percent/2 (field 22), so every value here must be even.
// Protocol 30 keeps the per-type settings in one grid (firmware HAP_* in config.h): WebUSB field
// 120 + 4 * setting + type, status blob byte 216 + 4 * setting + type (index 214 + ... here, the header being cut).
// The release before it (29) has one limiter for all types (field 115) and the style on the DualSense only (field 88).
export const HAP={KNEE:0,STYLE:1,CLICK:2,TICK:3,TICKGAIN:4,LIFT:5,TRIG:6,DPAD:7};
// per setting, in HAP order: the backup key and its range
export const HAP_KEYS=[["limiter",50,100],["hapticStyle",0,3],["padClick",0,31],["padTick",0,4],["padTickGain",0,31],["softBoost",0,4],["triggerHaptics",0,3],["dpadClick",0,1]];
export const hapField=(k,et)=>120+4*k+et;
export const hapIndex=(k,et)=>214+4*k+et;
export const hapValue=(p,k,et)=>p[hapIndex(k,et)];
export const perTypeHaptics=()=>!!(S.lastP && S.lastP[0]>=30);
export const HAPTIC_STYLES=[[3,"Wave"],[1,"Tone"],[2,"Split"],[0,"Rumble"]];
// grip and HD trackpad strength: percent in 2% steps (the fields carry percent/2)
export const RUMBLE_RANGE={min:10,max:500,step:2};
export const HD_PAD_RANGE={min:0,max:500,step:2};
// the Switch modes' digital ZL/ZR point (firmware DTRIG_PCT_*), percent of the trigger's travel
export const DIG_TRIG_RANGE={min:5,max:95,step:1};
export const DIG_TRIG_DEFAULT=16;

// Lizard mode's trackpad haptics (v30): WebUSB fields 156..159, 0xAE payload s[48..51] = Trackpad haptics,
// click strength, tick spacing, tick strength (g_lizardHaptic in config.h)
const LZH_FIELD0 = 156, LZH_INDEX0 = 48;
const LZH_DEFAULTS = [1, 26, 0, 11];
const fmtLzClick=(pos,dflt)=>{ const db=clickDb(pos); return (db>0?"+":"")+db+" dB"+(pos===dflt?" (default)":""); };
function initLizardHaptics(){
  const ctl=[$("#lzHapMode"),$("#lzHapClick"),$("#lzHapTick"),$("#lzHapTickG")];
  ctl.forEach((el,k)=>el.addEventListener("change",()=>typeField(LZH_FIELD0+k,+el.value)));
  $("#lzHapClick").addEventListener("input",()=>{ $("#lzHapClickV").textContent=fmtLzClick(+$("#lzHapClick").value,LZH_DEFAULTS[1]); });
  $("#lzHapTick").addEventListener("input",()=>{ $("#lzHapTickV").textContent=PAD_TICK_LABELS[+$("#lzHapTick").value]; });
  $("#lzHapTickG").addEventListener("input",()=>{ $("#lzHapTickGV").textContent=fmtLzClick(+$("#lzHapTickG").value,LZH_DEFAULTS[3]); });
}
export function lizardHapticsValues(s){
  return (s && S.lastP && S.lastP[0]>=30 && s.length>LZH_INDEX0+3) ? Array.from(s.slice(LZH_INDEX0,LZH_INDEX0+4)) : null;
}
function lizardHapticsApply(s){
  const v=lizardHapticsValues(s);
  $("#lzHapOld").classList.toggle("hide",!!v);
  $("#lzHapControls").classList.toggle("hide",!v);
  if(!v) return;
  const [mode,click,tick,tickG]=v;
  if(!held($("#lzHapMode"))) $("#lzHapMode").value=mode;
  if(!held($("#lzHapClick"))){ $("#lzHapClick").value=click; $("#lzHapClickV").textContent=fmtLzClick(click,LZH_DEFAULTS[1]); }
  if(!held($("#lzHapTick"))){ $("#lzHapTick").value=tick; $("#lzHapTickV").textContent=PAD_TICK_LABELS[tick]||tick; }
  if(!held($("#lzHapTickG"))){ $("#lzHapTickG").value=tickG; $("#lzHapTickGV").textContent=fmtLzClick(tickG,LZH_DEFAULTS[3]); }
  // as on the other types: click strength needs haptics on or clicks only, ticks need On
  $("#lzHapClick").disabled=(mode===0); $("#lzHapTick").disabled=(mode!==1); $("#lzHapTickG").disabled=(mode!==1||tick===0);
}

export function initTypes(){
  initLizardHaptics();
  $("#swClickFeedback").onchange=()=>typeField(230,+$("#swClickFeedback").value);
  (function buildTypeCfgs(){
    const host=document.getElementById("typeCfgs"), tabs=document.getElementById("mapTabs");
    // one tab per controller type; the dot marks the type of the current mode
    const mkTab=(name,et)=>{
      const tab=document.createElement("button"); tab.className="slot-tab"; tab.dataset.page="pgMap"; tab.dataset.type=et;
      tab.innerHTML='<span>'+name+'</span><span class="active-dot" style="display:none" title="Controller type of the current mode">●</span>';
      tab.onclick=()=>openNav(tab); tabs.appendChild(tab); return tab;
    };
    TYPE_DEFS.forEach((def,et)=>{
      const tab=mkTab(def.name,et);
      // the type's page is a grid of small cards, one per area of the controller
      const sec=document.createElement("div"); sec.className="mapgrid"; sec.style.display="none";
      const rec={sec,tab,activeDot:tab.querySelector(".active-dot"),back:[],qam:null,abSwap:null,pad:null,led:null,ledV:null,rumble:null,audioHaptics:null,audioStyle:null,audioGain:null,audioGainV:null,padStick:[]};
      // firmware with mapping profiles (status v30+) shows these first and hides the single-mapping controls below
      rec.prof=buildProfileCards(sec,et,def);
      const group=title=>{ const g=document.createElement("div"); g.className="card"; const h=document.createElement("h2"); h.textContent=title; g.appendChild(h); sec.appendChild(g); return tagCard(g,title); };
      const row=(g,label,...els)=>{ const r=document.createElement("div"); r.className="row"; const l=document.createElement("label"); l.textContent=label; r.append(l,...els); g.appendChild(r); return r; };
      const toggle=(g,label,txt)=>{ const b=document.createElement("button"); b.textContent=txt; row(g,label,b); return b; };
      // a toggle's label made of glyphs and words, like the back-button labels
      const plus=()=>{ const s=document.createElement("span"); s.className="ic-plus"; s.textContent="+"; return s; };
      const relabel=(btn,...parts)=>{ const l=btn.parentElement.querySelector("label"); l.textContent=""; l.append(...parts); };

      // back paddles
      const gBack=group("Back buttons"); gBack.classList.add("prof-legacy");
      for(let i=0;i<4;i++){
        const sel=mkSelect(def,true); row(gBack,"",glyphSelect(sel)).querySelector("label").append(iconEl(BACK_KEYS[i])," "+BACK_KEYS[i]);
        sel.addEventListener("change",()=>typeField(40+et*9+i, +sel.value));
        rec.back.push(sel);
      }
      // QAM + A/B swap
      const gBtn=group("Buttons");
      { const sel=mkSelect(def,false); row(gBtn,"",glyphSelect(sel)).classList.add("prof-legacy"); const lab=sel.closest(".row").querySelector("label"); lab.append(iconEl("qam")," QAM");
        sel.addEventListener("change",()=>typeField(40+et*9+4, +sel.value));
        rec.qam=sel; }
      const ab=toggle(gBtn,"","off"); ab.parentElement.classList.add("prof-legacy");
      // with profiles the whole card is replaced: its Create switch is a preset now
      gBtn.classList.add("prof-legacy");
      relabel(ab,iconEl("A"),iconEl("B"),plus(),iconEl("X"),iconEl("Y")," swap");
      // Trackpads: a column per pad, what touching it does and what its click acts as. Their haptics have their own card below.
      const gPad=group("Trackpads"); gPad.classList.add("span");
      const cols=document.createElement("div"); cols.className="mapsrc"; gPad.appendChild(cols);
      for(let pad=0; pad<2; pad++){
        const col=document.createElement("div"); col.className="mapsrc-group pad-col"; cols.appendChild(col);
        const h=document.createElement("h3"); h.append(iconEl(pad?"padR":"padL")," "+(pad?"Right":"Left")+" trackpad"); col.appendChild(h);
        const sel=document.createElement("select");
        for(const [v,lbl,glyph] of padTouchOptions(def,pad)){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; if(v!==PAD_DISABLED) o.dataset.glyph=glyph||(v===4?(pad?"padClickR":"padClickL"):(pad?"padR":"padL")); sel.appendChild(o); }
        row(col,"Touch",glyphSelect(sel));
        sel.addEventListener("change",()=>{ padClickLock(et); setPadStick(et,pad,+sel.value,PAD_STICK_FIELD0+et*2+pad); });
        rec.padStick.push(sel);
        buildPadClick(et,pad,col);
      }
      // PlayStation types with profiles: Create presses the touchpad (the profile's Create entry, profiles.js)
      if(rec.prof && rec.prof.create){
        const r=row(gPad,"",rec.prof.create); r.classList.add("hide");
        r.querySelector("label").append(iconEl("view")," Create = ",iconEl("padClick")," touchpad click");
        rec.prof.cards.push(r);
      }
      { const note=document.createElement("p"); note.className="note";
        setNote(note, {
          XBOX:N("In Xbox 360 mode, setting Touch to Mouse lets the right trackpad move the cursor.", ["By default, right pad click is left-click and left pad click is right-click.", "Setting Touch to Disabled stops cursor movement; Click is mapped separately.", "Original Xbox mode does not support mouse output."]),
          SWITCH:N("Trackpad clicks do nothing in Switch modes unless mapped here.", ["D-pad trackpad modes work regardless of what Click is set to."]),
        }[def.key] || N("Disabled, stick, and D-pad trackpads stop reporting touch to the touchpad.", ["Their click still triggers the PlayStation touchpad unless you remap Click."]));
        { const li=document.createElement("li"); li.textContent="On D-pad on click, the click presses the D-pad instead."; (note.querySelector(".note-list")||note).append(li); }
        gPad.appendChild(note); }
      // one grid cell for Trackpad feedback and the small cards under it (Adaptive triggers, Lights), balancing the Rumble column
      const stackL=document.createElement("div"); stackL.className="stack";
      const gPadH=group("Trackpad feedback"); gPad.after(stackL); stackL.append(gPadH);
      // 1 = controller's own haptics (ticks while moving + clicks), 2 = clicks only, 0 = off
      const pad=document.createElement("select");
      for(const [v,lbl] of [[1,"On"],[2,"Clicks only"],[0,"Off"]]){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; pad.appendChild(o); }
      row(gPadH,"Trackpad haptics",pad);
      pad.addEventListener("change",()=>typeField(40+et*9+6, +pad.value));
      // D-pad click feedback (every type): a pulse when a trackpad in a D-pad mode is clicked
      { const sel=document.createElement("select");
        for(const [v,lbl] of [[1,"On (default)"],[0,"Off"]]){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; sel.appendChild(o); }
        sel.addEventListener("change",()=>typeField(hapField(HAP.DPAD,et),+sel.value));
        const note=document.createElement("p"); note.className="note";
        setNote(note, N("Pulses a D-pad trackpad each time your thumb crosses into a new direction.", ["Also pulses on click when Trackpad haptics is Off."], "When Trackpad haptics is On, clicks already pulse."));
        const wrap=document.createElement("div"); wrap.className="hide"; wrap.append(row(gPadH,"D-pad feedback",sel),note); gPadH.appendChild(wrap);
        makeOnOff(sel);
        rec.dpad=sel; rec.dpadWrap=wrap; }
      // Click strength (protocol v30): the slider position is the firmware's step, weak -> strong.
      // Movement ticks: the controller plays its own at a fixed strength (spacing 0); any other spacing has the puck play them at the tick strength.
      { const gHap=document.createElement("div"); gHap.className="hide";
        const click=document.createElement("input"); click.type="range"; click.min=0; click.max=31; click.step=1;
        const clickV=document.createElement("span"); clickV.className="val";
        const fmtClick=(pos,key="click")=>{ const db=clickDb(pos); return (db>0?"+":"")+db+" dB"+(pos===typeDefaults(def)[key]?" (default)":""); };
        click.addEventListener("input",()=>{ clickV.textContent=fmtClick(+click.value); });
        click.addEventListener("change",()=>typeField(hapField(HAP.CLICK,et), +click.value));
        const tick=document.createElement("input"); tick.type="range"; tick.min=0; tick.max=4; tick.step=1;
        const tickV=document.createElement("span"); tickV.className="val";
        tick.addEventListener("input",()=>{ tickV.textContent=PAD_TICK_LABELS[+tick.value]; });
        tick.addEventListener("change",()=>typeField(hapField(HAP.TICK,et), +tick.value));
        const tickG=document.createElement("input"); tickG.type="range"; tickG.min=0; tickG.max=31; tickG.step=1;
        const tickGV=document.createElement("span"); tickGV.className="val";
        tickG.addEventListener("input",()=>{ tickGV.textContent=fmtClick(+tickG.value,"tickGain"); });
        tickG.addEventListener("change",()=>typeField(hapField(HAP.TICKGAIN,et), +tickG.value));
        const note=document.createElement("p"); note.className="note";
        setNote(note, N("Controls the strength and spacing of trackpad clicks and movement ticks.", ["Click strength applies to puck-generated clicks (Clicks only, PlayStation, Switch D-pad).", "Movement ticks only play when Trackpad haptics is On.", "Choose a Tick spacing to replace the controller's fixed ticks with custom Tick and Click strengths.", "Set Tick spacing back to Controller's own to restore built-in ticks immediately."], "The puck pauses movement ticks briefly around each click. Tick spacing and strength are untested on Steam Controller 2."));
        gHap.append(row(gPadH,"Click strength",click,clickV),row(gPadH,"Tick spacing",tick,tickV),row(gPadH,"Tick strength",tickG,tickGV),note);
        gPadH.appendChild(gHap);
        Object.assign(rec,{padHap:gHap,padClick:click,padClickV:clickV,padClickFmt:fmtClick,padTick:tick,padTickV:tickV,padTickG:tickG,padTickGV:tickGV}); }
      // the Xbox pointer's speed is one setting shared with Lizard mode: setTab() moves its card in or out of here
      if(def.key==="XBOX"){ rec.mouseHost=document.createElement("div"); rec.mouseHost.className="pad-mouse"; gPad.appendChild(rec.mouseHost); }
      // Rumble is the game's rumble; Haptics is how the grips play the haptic signal, with the same controls in the
      // same order on the Switch and DS5 tabs. A Switch game sends one signal, HD rumble, so its haptics strength is
      // the grip rumble strength. A DualSense game sends motor rumble and audio haptics apart, each with its own.
      const gRum=group("Rumble");
      // one grid cell for Rumble and the Haptics card under it, so they stack at any column count
      const stack=document.createElement("div"); stack.className="stack"; gRum.before(stack); stack.append(gRum);
      const rumble=toggle(gRum,"Rumble","on");
      const sw=def.key==="SWITCH", ds5=def.key==="DS5";
      const gHapt=(sw||ds5)?group("Haptics"):null;
      if(gHapt) stack.append(gHapt);
      if(ds5){
        const aud=toggle(gHapt,"Haptics","on");
        rec.audioHaptics=aud;
        aud.onclick=()=>{ const on=aud.classList.contains("active"); typeField(31, on?0:1); };
      }
      // Haptics style (Switch from protocol v30, DualSense from v22): 0 rumble = the stronger band as motor rumble,
      // 1 tone = smooth per-actuator tones, 2 split = the low band as rumble and the rest as tones, 3 wave = the
      // signal streamed to the grips as PCM (default)
      let sty=null;
      if(sw||ds5){
        sty=document.createElement("select");
        for(const [v,lbl] of HAPTIC_STYLES){ const o=document.createElement("option"); o.value=v; o.textContent=v===typeDefaults(def).style?lbl+" (default)":lbl; sty.appendChild(o); }
        const note=document.createElement("p"); note.className="note";
        setNote(note, sw ? N("Chooses how the grips reproduce Switch HD rumble.", ["Wave: streams both bands as a full waveform.", "Tone: plays each side's stronger band as a smooth tone.", "Split: plays low band as rumble and high band as a tone.", "Rumble: plays the stronger band as standard motor rumble."], "The trackpads always play the high band as tones regardless of grip style.")
          : N("Chooses how the grips play DualSense audio haptics.", ["Wave: streams the audio track directly, closest to a real DualSense.", "Tone: plays each side as a smooth tone.", "Split: plays low frequencies as rumble and higher frequencies as tones.", "Rumble: converts audio haptics to standard motor rumble."]));
        const wrap=document.createElement("div"); wrap.append(row(gHapt,"Style",sty),note); gHapt.appendChild(wrap);
        if(sw){
          sty.addEventListener("change",()=>typeField(hapField(HAP.STYLE,et),+sty.value));
          wrap.classList.add("hide"); rec.hdStyle=sty; rec.hdStyleWrap=wrap;
        } else {
          sty.addEventListener("change",()=>typeField(perTypeHaptics()?hapField(HAP.STYLE,et):88, +sty.value));
          rec.audioStyle=sty;
        }
      }
      // Grip rumble strength, per type (protocol v25). The rumble style follows the mode. On the Switch it is the
      // haptics strength.
      { const sel=document.createElement("input"), label=sw?"Strength":"Grip rumble strength";
        const box=makeStepper(sel,{...RUMBLE_RANGE,label,dflt:typeDefaults(def).rumble});
        const wrap=document.createElement("div"); wrap.className="hide";
        wrap.appendChild(row(sw?gHapt:gRum,label,box));
        const note=document.createElement("p"); note.className="note";
        setNote(note, sw ? N("Scales Switch HD rumble strength on the grips.", ["Wave caps at 100% to prevent the grips from distorting or grinding.", "Values above 100% apply only to Tone, Split, and Rumble."])
          : ds5 ? "The game's motor rumble. The haptics below have their own strength." : "");
        if(note.textContent) wrap.appendChild(note);
        (sw?gHapt:gRum).appendChild(wrap);
        sel.addEventListener("change",()=>typeField(108+et, (+sel.value)/2));
        rec.rumbleScl=sel; rec.rumbleSclWrap=wrap; }
      if(ds5){
        // Haptics strength: 0-100% of the style's strongest (protocol v30). 0 = Auto (firmware default): the loudest
        // recent haptic plays at full strength; Wave skips the auto gain, so there Auto is a fixed 25%: 100% = 2x the game's
        // track, linear
        const sl=document.createElement("input"); sl.type="range"; sl.min=0; sl.max=100; sl.step=5;
        const vspan=document.createElement("span"); vspan.className="val";
        row(gHapt,"Strength",sl,vspan);
        const gainLabel=v=>+v?v+"%":+sty.value===3?"Auto (25%)":"Auto";
        sl.value=0; vspan.textContent=gainLabel(0);
        sl.addEventListener("input",()=>{ vspan.textContent=gainLabel(sl.value); });
        sty.addEventListener("change",()=>{ vspan.textContent=gainLabel(sl.value); });
        sl.addEventListener("change",()=>typeField(30, S.lastP && S.lastP[0]<30 ? Math.round(sl.value*5/2) : +sl.value));
        rec.audioGain=sl; rec.audioGainV=vspan; rec.audioGainLabel=gainLabel;
        const gnote=document.createElement("p"); gnote.className="note";
        setNote(gnote, N("Sets DualSense haptic intensity; 100% is the maximum for the selected style.", ["In Wave, Auto (25%) matches a real DualSense; 100% scales up to 2×.", "In Tone, Split, and Rumble, Auto automatically levels volume per game.", "Use Grip limiter below to soften loud peaks before they clip."], "Above roughly 2× gain, the grips reach their physical maximum output."));
        gHapt.appendChild(gnote);
      }
      // Grip limiter (protocol v27, per controller type from v30): the Switch's HD rumble grips and the DualSense's wave haptics/speaker
      if(sw||ds5){
        const sel=document.createElement("select");
        for(const v of [50,60,70,80,85,90,95,100]){ const o=document.createElement("option"); o.value=v; o.textContent=v===100?"Off (hard clip)":v+"%"+(v===85?" (default)":""); sel.appendChild(o); }
        sel.addEventListener("change",()=>typeField(perTypeHaptics()?hapField(HAP.KNEE,et):115,+sel.value));
        const note=document.createElement("p"); note.className="note";
        setNote(note, N("Softly rounds off loud grip vibrations before they clip and pop.", ["Lower values feel smoother on strong hits; higher values keep more punch.", "Applies to Wave style and DualSense speaker audio on the grips."]));
        const wrap=document.createElement("div"); wrap.className="hide"; wrap.append(row(gHapt,"Grip limiter",sel),note); gHapt.appendChild(wrap);
        rec.limiter=sel; rec.limiterWrap=wrap;
      }
      // Soft boost: raises quiet passages of the stream to the grips, up to 1.5x / 2x / 3x / 4x
      if(sw||ds5){
        const sel=document.createElement("select");
        for(const [v,lbl] of [[0,"Off"],[1,"Gentle (up to 1.5×)"],[2,"Low (up to 2×)"],[3,"Medium (up to 3×)"],[4,"High (up to 4×)"]]){ const o=document.createElement("option"); o.value=v; o.textContent=lbl+(v===typeDefaults(def).lift?" (default)":""); sel.appendChild(o); }
        sel.addEventListener("change",()=>typeField(hapField(HAP.LIFT,et),+sel.value));
        const note=document.createElement("p"); note.className="note";
        setNote(note, N("Boosts subtle haptics like footsteps without changing strong hits.", ["Applies to the Wave style only."], "Very low-level grip vibrations (a few percent of full strength) are hard to feel without a boost."));
        const wrap=document.createElement("div"); wrap.className="hide"; wrap.append(row(gHapt,"Soft boost",sel),note); gHapt.appendChild(wrap);
        rec.lift=sel; rec.liftWrap=wrap;
      }
      // Adaptive triggers: where the DualSense trigger effects are felt; its own group, as it isn't part of the grip stream
      if(ds5){
        const gTrig=group("Adaptive triggers"); gTrig.classList.add("hide");
        stackL.append(gTrig);
        const sel=document.createElement("select");
        for(const [v,lbl] of [[0,"Off"],[1,"Trackpads"],[2,"Grips"],[3,"Trackpads and grips"]]){ const o=document.createElement("option"); o.value=v; o.textContent=lbl+(v===typeDefaults(def).trig?" (default)":""); sel.appendChild(o); }
        sel.addEventListener("change",()=>typeField(hapField(HAP.TRIG,et),+sel.value));
        const note=document.createElement("p"); note.className="note";
        setNote(note, N("Simulates DualSense adaptive-trigger effects using haptic feedback.", ["Resistance steps feel like ticks, weapon breaks feel like sharp clicks, and vibrations buzz.", "L2 plays on the left side and R2 on the right; stationary triggers stay quiet."]));
        row(gTrig,"Trigger haptics",sel); gTrig.appendChild(note);
        rec.trig=sel; rec.trigWrap=gTrig;
      }
      // LED brightness
      { const gLed=group("Lights"); stackL.append(gLed);
        const sl=document.createElement("input"); sl.type="range"; sl.min=0; sl.max=100; sl.step=5;
        const vspan=document.createElement("span"); vspan.className="val";
        row(gLed,"LED brightness",sl,vspan);
        function fmtLed(v){ return (+v===0)?"Auto":v+"%"; }
        sl.addEventListener("input",()=>{ vspan.textContent=fmtLed(sl.value); });
        sl.addEventListener("change",()=>typeField(40+et*9+7, +sl.value));
        rec.led=sl; rec.ledV=vspan; }
      if(ds5){
        // Create button presses the touchpad click instead (protocol v29)
        const ct=toggle(gBtn,"","off");
        relabel(ct,iconEl("view")," Create = ",iconEl("padClick")," touchpad click");
        rec.createTouch=ct;
        ct.onclick=()=>typeField(116, ct.classList.contains("active")?0:1);
        // Controller speaker (protocol v26): the DualSense speaker channels played on the grips
        const sel=document.createElement("select");
        for(const v of [0,25,50,75,100,150,200]){ const o=document.createElement("option"); o.value=v; o.textContent=v?v+"%":"Off (default)"; sel.appendChild(o); }
        sel.addEventListener("change",()=>typeField(114,(+sel.value)/2));
        const note=document.createElement("p"); note.className="note";
        setNote(note, N("Plays DualSense controller speaker audio through the controller's actuators.", ["Voices are audible but thin and buzzy; other sounds mostly feel like vibration.", "100% is full volume; higher values are louder but more compressed.", "Off by default."], "Uses the first two channels of the DualSense audio device up to ~1.6 kHz, with automatic gain and bass cut so it sounds rather than rumbles."));
        const wrap=document.createElement("div"); wrap.className="hide"; wrap.append(row(gHapt,"Controller speaker",sel),note); gHapt.appendChild(wrap);
        rec.speaker=sel; rec.speakerWrap=wrap;
        // Speaker output (field 189): trackpads, grips, both or off; blob byte 259 is 1 + the value
        const out=document.createElement("select");
        for(const [v,t] of [[1,"Trackpads (default)"],[2,"Grips"],[3,"Trackpads + grips"],[0,"Off"]]){ const o=document.createElement("option"); o.value=v; o.textContent=t; out.appendChild(o); }
        out.addEventListener("change",()=>typeField(189,+out.value));
        const outNote=document.createElement("p"); outNote.className="note";
        setNote(outNote, N("Chooses which actuators play DualSense speaker audio.", ["Trackpads: mono audio on both pads (capped at 100%), leaving grips free for haptics.", "Grips: mixed into the grip haptic stream.", "Trackpads + grips: plays on both, which doubles radio traffic."], "The right trackpad cannot be addressed alone. Trackpad speaker streaming is untested on hardware."));
        const outWrap=document.createElement("div"); outWrap.className="hide"; outWrap.append(row(gHapt,"Speaker output",out),outNote); gHapt.appendChild(outWrap);
        rec.speakerOut=out; rec.speakerOutWrap=outWrap;
      }
      ab.onclick=()=>{ const on=ab.classList.contains("active"); typeField(40+et*9+5, on?0:1); };
      rumble.onclick=()=>{ const on=rumble.classList.contains("active"); typeField(40+et*9+8, on?0:1); };
      rec.abSwap=ab; rec.pad=pad; rec.rumble=rumble;
      // the Switch Pro mode's gyro mapping (not the HORIPAD's) gets its own card on the Switch profile
      if(def.key==="SWITCH"){
        const g=group("Switch Pro gyro"); g.classList.add("span"); rec.prof.cards[2].after(g); // right below the Button map card
        for(const id of ["swGyroMapBlock","swGyroOld"]) g.appendChild(document.getElementById(id));
        // the D-pad click feedback and the HD trackpad strength belong with the trackpad feedback
        for(const id of ["swClickControls","hdPadBlock"]) gPadH.appendChild(document.getElementById(id));
      }
      if(def.key==="DS5") buildExtCard(sec, 3, "DualSense Edge", "edge");
      host.appendChild(sec); typeEls.push(rec);
    });
    // Xbox Series X / Elite Series 2: own profiles (Share button), impulse trigger haptics, and Elite Series 2 tab
    { const tab=mkTab(XBSX_DEF.name,XBSX_TYPE); tab.id="mapTabXbsx"; tab.classList.add("hide");
      const sec=document.createElement("div"); sec.className="mapgrid"; sec.style.display="none";
      Object.assign(xbsxEl,{sec,tab,activeDot:tab.querySelector(".active-dot")});
      xbsxEl.prof=buildProfileCards(sec,XBSX_TYPE,XBSX_DEF);
      const cards=xbsxEl.prof.cards;
      const xSel=()=>S.profileSel[XBSX_TYPE]|0;
      const mkCard=title=>{ const c=document.createElement("div"); c.className="card"; const h=document.createElement("h2"); h.textContent=title; c.appendChild(h); sec.appendChild(c); return tagCard(c,title); };
      const mkRow=(g,label,...els)=>{ const r=document.createElement("div"); r.className="row"; const l=document.createElement("label"); l.textContent=label; r.append(l,...els); g.appendChild(r); return r; };
      // Trackpads card
      const gPad=mkCard("Trackpads"); gPad.classList.add("span");
      const cols=document.createElement("div"); cols.className="mapsrc"; gPad.appendChild(cols);
      cards[2].after(gPad); cards.push(gPad);
      for(let pad=0; pad<2; pad++){
        const col=document.createElement("div"); col.className="mapsrc-group pad-col"; cols.appendChild(col);
        const h=document.createElement("h3"); h.append(iconEl(pad?"padR":"padL")," "+(pad?"Right":"Left")+" trackpad"); col.appendChild(h);
        const sel=document.createElement("select");
        for(const [v,lbl,glyph] of padTouchOptions(XBSX_DEF,pad)){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; if(v!==PAD_DISABLED) o.dataset.glyph=glyph||(v===4?(pad?"padClickR":"padClickL"):(pad?"padR":"padL")); sel.appendChild(o); }
        mkRow(col,"Touch",glyphSelect(sel));
        sel.addEventListener("change",()=>{ padClickLock(XBSX_TYPE); setPadStick(XBSX_TYPE,pad,+sel.value,null); });
        xbsxEl.padStick.push(sel);
        buildPadClick(XBSX_TYPE,pad,col);
      }
      // Trackpad feedback + Impulse triggers + Lights (left stack)
      const stackL=document.createElement("div"); stackL.className="stack"; gPad.after(stackL);
      const gPadH=mkCard("Trackpad feedback"); stackL.append(gPadH);
      const padSel=document.createElement("select");
      for(const [v,lbl] of [[1,"On"],[2,"Clicks only"],[0,"Off"]]){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; padSel.appendChild(o); }
      mkRow(gPadH,"Trackpad haptics",padSel);
      padSel.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.PAD_HAP,+padSel.value));
      const dpadSel=document.createElement("select");
      for(const [v,lbl] of [[1,"On (default)"],[0,"Off"]]){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; dpadSel.appendChild(o); }
      mkRow(gPadH,"D-pad feedback",dpadSel);
      makeOnOff(dpadSel);
      dpadSel.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.HAP+HAP.DPAD,+dpadSel.value));
      const fmtClick=(pos,key="click")=>{ const db=clickDb(pos); return (db>0?"+":"")+db+" dB"+(pos===typeDefaults(XBSX_DEF)[key]?" (default)":""); };
      const click=document.createElement("input"); click.type="range"; click.min=0; click.max=31; click.step=1;
      const clickV=document.createElement("span"); clickV.className="val";
      click.addEventListener("input",()=>{ clickV.textContent=fmtClick(+click.value); });
      click.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.HAP+HAP.CLICK,+click.value));
      const tick=document.createElement("input"); tick.type="range"; tick.min=0; tick.max=4; tick.step=1;
      const tickV=document.createElement("span"); tickV.className="val";
      tick.addEventListener("input",()=>{ tickV.textContent=PAD_TICK_LABELS[+tick.value]; });
      tick.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.HAP+HAP.TICK,+tick.value));
      const tickG=document.createElement("input"); tickG.type="range"; tickG.min=0; tickG.max=31; tickG.step=1;
      const tickGV=document.createElement("span"); tickGV.className="val";
      tickG.addEventListener("input",()=>{ tickGV.textContent=fmtClick(+tickG.value,"tickGain"); });
      tickG.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.HAP+HAP.TICKGAIN,+tickG.value));
      mkRow(gPadH,"Click strength",click,clickV);
      mkRow(gPadH,"Tick spacing",tick,tickV);
      mkRow(gPadH,"Tick strength",tickG,tickGV);
      // Impulse triggers card (default: Trackpads)
      const gTrig=mkCard("Impulse triggers"); stackL.append(gTrig);
      const trigSel=document.createElement("select");
      for(const [v,lbl] of [[0,"Off"],[1,"Trackpads (default)"],[2,"Grips"],[3,"Trackpads and grips"]]){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; trigSel.appendChild(o); }
      mkRow(gTrig,"Trigger haptics",trigSel);
      trigSel.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.HAP+HAP.TRIG,+trigSel.value));
      // strength, 25 % steps (firmware with PSF.IMP_GAIN: the row stays hidden on older records)
      const impSl=document.createElement("input"); impSl.type="range"; impSl.min=1; impSl.max=12; impSl.step=1;
      const impV=document.createElement("span"); impV.className="val";
      const fmtImp=v=>(v*25)+"%"+(v===4?" (default)":"");
      impSl.addEventListener("input",()=>{ impV.textContent=fmtImp(+impSl.value); });
      impSl.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.IMP_GAIN,+impSl.value));
      const impRow=mkRow(gTrig,"Trigger haptics strength",impSl,impV); impRow.classList.add("hide");
      buildImpTone(gTrig);
      const trigNote=document.createElement("p"); trigNote.className="note";
      setNote(trigNote, N("Reproduces Xbox Series X / Elite Series 2 impulse trigger motors on Steam Controller 2 actuators.",
        ["Trackpads (default): plays left/right impulse triggers as crisp independent tones on the trackpads, separate from grip rumble.",
          "Strength scales the trigger motors on both actuators; above 100% the trackpad tones also play louder.",
          "Grips: blends trigger motors into left/right grip rumble.",
          "Trackpads and grips: plays on both actuators at once."]));
      gTrig.appendChild(trigNote);
      // Lights card
      const gLed=mkCard("Lights"); stackL.append(gLed);
      const ledSl=document.createElement("input"); ledSl.type="range"; ledSl.min=0; ledSl.max=100; ledSl.step=5;
      const ledV=document.createElement("span"); ledV.className="val";
      mkRow(gLed,"LED brightness",ledSl,ledV);
      ledSl.addEventListener("input",()=>{ ledV.textContent=+ledSl.value===0?"Auto":ledSl.value+"%"; });
      ledSl.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.LED,+ledSl.value));
      // Rumble card
      const gRum=mkCard("Rumble");
      const rumBtn=document.createElement("button"); rumBtn.textContent="on";
      mkRow(gRum,"Rumble",rumBtn);
      rumBtn.onclick=()=>{ const r=psRec(PS_XBSX,xSel()); if(r) psSet(PS_XBSX,xSel(),PSF.RUMBLE,r[PSF.RUMBLE]?0:1); };
      const rumScl=document.createElement("input");
      const rumBox=makeStepper(rumScl,{...RUMBLE_RANGE,label:"Grip rumble strength",dflt:200});
      mkRow(gRum,"Grip rumble strength",rumBox);
      rumScl.addEventListener("change",()=>psSet(PS_XBSX,xSel(),PSF.RUMBLE2,(+rumScl.value)/2));
      Object.assign(xbsxEl,{pad:padSel,dpad:dpadSel,padClick:click,padClickV:clickV,padClickFmt:fmtClick,padTick:tick,padTickV:tickV,padTickG:tickG,padTickGV:tickGV,trig:trigSel,imp:impSl,impV,impFmt:fmtImp,impRow,trigNote,led:ledSl,ledV:ledV,rumble:rumBtn,rumbleScl:rumScl});
      // Elite Series 2 tab card
      buildExtCard(sec, PS_XBSX, "Elite Series 2", "elite2");
      host.appendChild(sec); }
    onProfset(renderExtAndXbsx);
    document.addEventListener("profctx", renderExtAndXbsx);
    // Joy-Con 2: the profile cards, a Trackpads card and its own haptics, lights and gyro (jc2set.js)
    { const tab=mkTab(JC2_DEF.name,JC2_TYPE); tab.id="mapTabJc2"; tab.classList.add("hide");
      const sec=document.createElement("div"); sec.className="mapgrid"; sec.style.display="none";
      Object.assign(jc2El,{sec,tab,activeDot:tab.querySelector(".active-dot")});
      jc2El.prof=buildProfileCards(sec,JC2_TYPE,JC2_DEF);
      const cards=jc2El.prof.cards;
      const gPad=document.createElement("div"); gPad.className="card span hide"; tagCard(gPad,"Trackpads");
      const h2=document.createElement("h2"); h2.textContent="Trackpads"; gPad.appendChild(h2);
      const cols=document.createElement("div"); cols.className="mapsrc"; gPad.appendChild(cols);
      // right below the Button map card, like the Trackpads card of the other types
      cards[2].after(gPad); cards.push(gPad);
      for(let pad=0; pad<2; pad++){
        const col=document.createElement("div"); col.className="mapsrc-group pad-col"; cols.appendChild(col);
        const h=document.createElement("h3"); h.append(iconEl(pad?"padR":"padL")," "+(pad?"Right":"Left")+" trackpad"); col.appendChild(h);
        const sel=document.createElement("select");
        for(const [v,lbl,glyph] of JC2_TOUCH){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; o.dataset.glyph=glyph||(pad?"padR":"padL"); sel.appendChild(o); }
        const r=document.createElement("div"); r.className="row"; const l=document.createElement("label"); l.textContent="Touch"; r.append(l,glyphSelect(sel)); col.appendChild(r);
        sel.addEventListener("change",()=>setPadStick(JC2_TYPE,pad,+sel.value,null));
        jc2El.padStick.push(sel);
        buildPadClick(JC2_TYPE,pad,col);
      }
      const note=document.createElement("p"); note.className="note";
      setNote(note, N("Set Touch to Mouse to use a trackpad as that side's Joy-Con 2 mouse.", ["In Mouse mode, pad click acts as L or R; in other modes it acts as L-Stick or R-Stick.", "Remap Click to override either default.", "Default back buttons: L4 = left SL, L5 = left SR, R4 = right SR, R5 = right SL, QAM = GameChat."]));
      gPad.appendChild(note);
      buildJc2Settings(sec,gPad);
      host.appendChild(sec); }
    // GameCube: the profile cards, Trackpads, its trigger end click (jc2set.js) and rumble
    { const tab=mkTab(GC_DEF.name,GC_TYPE); tab.id="mapTabGc"; tab.classList.add("hide");
      const sec=document.createElement("div"); sec.className="mapgrid"; sec.style.display="none";
      Object.assign(gcEl,{sec,tab,activeDot:tab.querySelector(".active-dot")});
      gcEl.prof=buildProfileCards(sec,GC_TYPE,GC_DEF);
      const cards=gcEl.prof.cards;
      const gSel=()=>S.profileSel[GC_TYPE]|0;
      const mkCard=title=>{ const c=document.createElement("div"); c.className="card"; const h=document.createElement("h2"); h.textContent=title; c.appendChild(h); sec.appendChild(c); return tagCard(c,title); };
      const mkRow=(g,label,...els)=>{ const r=document.createElement("div"); r.className="row"; const l=document.createElement("label"); l.textContent=label; r.append(l,...els); g.appendChild(r); return r; };
      const gPad=mkCard("Trackpads"); gPad.classList.add("span");
      const cols=document.createElement("div"); cols.className="mapsrc"; gPad.appendChild(cols);
      cards[2].after(gPad); cards.push(gPad);
      for(let pad=0; pad<2; pad++){
        const col=document.createElement("div"); col.className="mapsrc-group pad-col"; cols.appendChild(col);
        const h=document.createElement("h3"); h.append(iconEl(pad?"padR":"padL")," "+(pad?"Right":"Left")+" trackpad"); col.appendChild(h);
        const sel=document.createElement("select");
        for(const [v,lbl,glyph] of padTouchOptions(GC_DEF,pad)){ const o=document.createElement("option"); o.value=v; o.textContent=lbl; if(v!==PAD_DISABLED) o.dataset.glyph=glyph||(v===4?(pad?"padClickR":"padClickL"):(pad?"padR":"padL")); sel.appendChild(o); }
        mkRow(col,"Touch",glyphSelect(sel));
        sel.addEventListener("change",()=>{ padClickLock(GC_TYPE); setPadStick(GC_TYPE,pad,+sel.value,null); });
        gcEl.padStick.push(sel);
        buildPadClick(GC_TYPE,pad,col);
      }
      const gRum=mkCard("Rumble");
      const rumBtn=document.createElement("button"); rumBtn.textContent="on";
      mkRow(gRum,"Rumble",rumBtn);
      rumBtn.onclick=()=>{ const r=psRec(PS_GC,gSel()); if(r) psSet(PS_GC,gSel(),PSF.RUMBLE,r[PSF.RUMBLE]?0:1); };
      const rumScl=document.createElement("input");
      mkRow(gRum,"Grip rumble strength",makeStepper(rumScl,{...RUMBLE_RANGE,label:"Grip rumble strength",dflt:200}));
      rumScl.addEventListener("change",()=>psSet(PS_GC,gSel(),PSF.RUMBLE2,(+rumScl.value)/2));
      const rumNote=document.createElement("p"); rumNote.className="note";
      setNote(rumNote, N("The GameCube controller has one rumble motor, played on both grips.", ["The console only turns it on and off."]));
      gRum.appendChild(rumNote);
      Object.assign(gcEl,{rumble:rumBtn,rumbleScl:rumScl});
      buildGcSettings(sec,gPad);
      // the Octagonal Gate tab (octagon.js)
      buildOctCard(sec,gcEl.padStick);
      host.appendChild(sec); }
    onProfset(renderGc);
    document.addEventListener("profctx", renderGc);
    onProfset(renderOct);
    document.addEventListener("profctx", renderOct);
    const lzTab=mkTab("Lizard (desktop)",LIZARD_TAB); lzTab.id="mapTabLizard";
    // Order profile tabs by controller family: Xbox | Xbox Series X | DS4 | DS5 | Switch | Switch 2 | GameCube | Lizard (desktop)
    for(const tab of [typeEls[0].tab, xbsxEl.tab, typeEls[2].tab, typeEls[3].tab, typeEls[1].tab, jc2El.tab, gcEl.tab, lzTab]){
      tabs.appendChild(tab);
    }
    setTab(0);
  })();
  // The single-HID modes and PS3 drop WebUSB, so once in them a chord is the only way to switch; back4+A still
  // gets you back to Steam. Group multi-variant mainlines under optgroups while preserving flat mode IDs so any
  // specific variant can be bound directly to a shortcut.
  for(const sel of document.querySelectorAll("select.chord, select.chordD")){
    for(const ml of MODE_MAINLINES){
      if(ml.modes.length === 1){
        const m = ml.modes[0];
        const o = document.createElement("option"); o.value = m; o.textContent = MODE_NAMES[m]; sel.appendChild(o);
      } else {
        const grp = document.createElement("optgroup"); grp.label = ml.name;
        for(const m of ml.modes){
          const o = document.createElement("option"); o.value = m; o.textContent = MODE_NAMES[m]; grp.appendChild(o);
        }
        sel.appendChild(grp);
      }
    }
  }
  { const sel=document.getElementById("swGyroMap");
    for(const [lbl,v] of [["Corrected (default)",0],["Legacy (untrimmed)",1]]){
      const o=document.createElement("option"); o.value=v; o.textContent=lbl; sel.appendChild(o); }
  }
  // Trigger deadzone / full-press point, percent (fields 102/103, protocol v24)
  makeStepper($("#trigInner"),{min:0,max:50,step:2,label:"Deadzone",dflt:0});
  makeStepper($("#trigOuter"),{min:50,max:100,step:2,label:"Full press at",dflt:100});
  makeStepper($("#hdPadScale"),{...HD_PAD_RANGE,label:"HD trackpad strength",dflt:100});
  makeStepper($("#swDigTrigPct"),{...DIG_TRIG_RANGE,label:"Digital press at",dflt:DIG_TRIG_DEFAULT});
}
