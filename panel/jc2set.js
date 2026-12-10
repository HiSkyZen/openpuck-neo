import { S } from './state.js';
import { $, held, log, N, setNote } from './util.js';
import { readFrame, send } from './protocol.js';
import { DIG_TRIG_DEFAULT, DIG_TRIG_RANGE, HAP, HAPTIC_STYLES, HD_PAD_RANGE, PAD_TICK_LABELS, RUMBLE_RANGE, clickDb, jc2El } from './types.js';
import { makeStepper } from './stepper.js';
import { repaintGlyphSelects } from './glyphselect.js';
import { tagCard } from './profnav.js';
import { PS_JC2, psCapable, psCtx, psJc2Field, psOverlayJc2, psSet } from './profset.js';

// ---- Joy-Con 2 mode's own settings (firmware WB_CAP2 bit4: ops 0x46 / 0x47, frame 0xBD) ----
// Mode 14 is a Switch controller to the firmware, but plays these instead of the Switch type's haptics, gyro and
// other per-type settings (config.h g_jc2Set). Each is set by the Switch type's field for the same setting:
// op 0x46 [field][value]; op 0x47 reads them all. Both answer [1][count][values in J2 order].
const CAP2_JC2_SET = 0x10;
export const jc2SetCapable = () => !!(S.dev && (S.cap2 & CAP2_JC2_SET));
// firmware J2_* index -> the Switch type's field for it
// 17..20: the Nintendo modes' entries (firmware WB_CAP4 bit 2), the GameCube end click and the Pro Controller 2's GL / GR;
// 21: the Pro Controller 2's USB audio interfaces (firmware that sends 22 entries)
const J2I = {PAD:0, LED:1, RUMBLE:2, SCALE2:3, HAP:4, QAM:12, GATE:13, HDPAD2:14, DTCLICK:15, DTPCT:16, GCCLICK:17, GLGR:18, GLSRC:19, GRSRC:20, PRO2AUDIO:21};
const J2_FIELD = [55, 56, 57, 109, 121, 125, 129, 133, 137, 141, 145, 149, 153, 171, 231, 190, 191, 192, 193, 194, 195, 196];
const CAP4_NINTENDO_SET = 0x04;
const nintendoSet = s => !!s && s.length > J2I.GRSRC && !!(S.cap4 & CAP4_NINTENDO_SET);
// the firmware's GC_CLICK_PCT_* (config.h)
const GC_CLICK_RANGE = {min:5, max:100, step:1}, GC_CLICK_DEFAULT = 90;
// the buttons that can press GL / GR: the firmware's RemapSource numbers of the back buttons and Quick Access
const GLGR_SOURCES = [[15, "L4"], [16, "R4"], [17, "L5"], [18, "R5"], [19, "QAM"]];
export const JC2_QAM_FIELD = J2_FIELD[J2I.QAM];
export const JC2_GATE_FIELD = J2_FIELD[J2I.GATE];
const j2Hap = k => J2I.HAP + k;
// the Switch type's starting values (firmware g_typeDefault / kTypeHaptic defaults), for the "(default)" marks
const J2_DFLT = {rumble:100, click:26, tickGain:11, hdPad:100};

const j2Sleep = ms => new Promise(r => setTimeout(r, ms));
function j2Take(p){
  if(!p || p[0] !== 1 || p.length < 2 + p[1]) return false;
  S.jc2Set = Array.from(p.slice(2, 2 + p[1]));
  jc2SetApply();
  return true;
}
async function j2Op(bytes){
  if(!jc2SetCapable()) return false;
  for(let i = 0; i < 60 && (S.inflight || S.rfBusy || S.fieldBusy); i++) await j2Sleep(5);
  S.fieldBusy = true;
  try{
    await send(bytes);
    const ok = j2Take(await readFrame(0xBD, 2, 384));
    if(!ok) log("Joy-Con 2 settings: no answer from the puck");
    return ok;
  }catch(e){ log("Joy-Con 2 settings err: " + e.message); return false; }
  finally{ S.fieldBusy = false; }
}
export const jc2SetLoad = () => j2Op([0x47]);
export const jc2SetSend = (field, v) => {
  const id = psJc2Field(field);
  return id !== null ? psSet(PS_JC2, psCtx().prof, id, v) : j2Op([0x46, field, v & 0xff]);
};
// read them again on the next poll: at connect, and whenever the Joy-Con 2 tab opens
export function jc2SetNoteBlob(){ if(jc2SetCapable() && !S.jc2Set) S.jc2SetDue = true; }
// the settings as a backup keeps them: [Switch field, value] pairs, so a restore needs no index table
export const jc2SetBackup = () => (jc2SetCapable() && S.jc2Set) ? S.jc2Set.map((v, i) => [J2_FIELD[i], v]).filter(([f]) => f !== undefined) : null;
export const jc2SetFieldOk = f => J2_FIELD.includes(f);

const j2Els = {};
// The Joy-Con 2 tab's settings cards, after its Trackpads card: the Switch tab's, less what mode 14 cannot play.
// Its grip haptics are tones (the radio time BLE leaves has no room for the Wave stream), so the Wave style and the
// limiter and soft boost that shape that stream are not offered.
export function buildJc2Settings(sec, after){
  const cards = [];
  const group = title => { const g = document.createElement("div"); g.className = "card hide"; const h = document.createElement("h2"); h.textContent = title; g.appendChild(h); cards.push(g); return tagCard(g, title, true); };
  const row = (g, label, ...el) => { const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label"); l.textContent = label; r.append(l, ...el); g.appendChild(r); return r; };
  const note = (g, text) => { const n = document.createElement("p"); n.className = "note"; setNote(n, text); g.appendChild(n); return n; };
  const select = (items, field, dflt) => {
    const s = document.createElement("select");
    for(const [v, lbl] of items){ const o = document.createElement("option"); o.value = v; o.textContent = lbl + (v === dflt ? " (default)" : ""); s.appendChild(o); }
    s.addEventListener("change", () => jc2SetSend(field, +s.value));
    return s;
  };
  const range = (min, max, field, fmt) => {
    const r = document.createElement("input"); r.type = "range"; r.min = min; r.max = max; r.step = 1;
    const v = document.createElement("span"); v.className = "val";
    r.addEventListener("input", () => { v.textContent = fmt(+r.value); });
    r.addEventListener("change", () => jc2SetSend(field, +r.value));
    return [r, v, fmt];
  };
  const fmtGain = d => p => { const db = clickDb(p); return (db > 0 ? "+" : "") + db + " dB" + (p === d ? " (default)" : ""); };

  const gPad = group("Trackpad feedback");
  j2Els.pad = select([[1, "On"], [2, "Clicks only"], [0, "Off"]], J2_FIELD[J2I.PAD]);
  row(gPad, "Trackpad haptics", j2Els.pad);
  j2Els.dpad = select([[1, "On (default)"], [0, "Off"]], J2_FIELD[j2Hap(HAP.DPAD)]);
  row(gPad, "D-pad feedback", j2Els.dpad);
  j2Els.click = range(0, 31, J2_FIELD[j2Hap(HAP.CLICK)], fmtGain(J2_DFLT.click));
  row(gPad, "Click strength", j2Els.click[0], j2Els.click[1]);
  j2Els.tick = range(0, 4, J2_FIELD[j2Hap(HAP.TICK)], t => PAD_TICK_LABELS[t] || t);
  row(gPad, "Tick spacing", j2Els.tick[0], j2Els.tick[1]);
  j2Els.tickG = range(0, 31, J2_FIELD[j2Hap(HAP.TICKGAIN)], fmtGain(J2_DFLT.tickGain));
  row(gPad, "Tick strength", j2Els.tickG[0], j2Els.tickG[1]);
  j2Els.hdPad = document.createElement("input");
  row(gPad, "HD trackpad strength", makeStepper(j2Els.hdPad, {...HD_PAD_RANGE, label:"HD trackpad strength", dflt:J2_DFLT.hdPad}));
  j2Els.hdPad.addEventListener("change", () => jc2SetSend(J2_FIELD[J2I.HDPAD2], (+j2Els.hdPad.value) / 2));
  note(gPad, N("Trackpad feedback settings for Joy-Con 2 mode only.", ["HD trackpad strength scales the high-frequency HD rumble tones played on the trackpads."]));

  // ZL/ZR: firmware that has them answers 17 entries
  const gTrig = group("Triggers");
  j2Els.dtClick = select([[1, "On"], [0, "Off"]], J2_FIELD[J2I.DTCLICK], 1);
  row(gTrig, "Trigger click", j2Els.dtClick);
  j2Els.dtPct = document.createElement("input");
  row(gTrig, "ZL/ZR press at", makeStepper(j2Els.dtPct, {...DIG_TRIG_RANGE, label:"ZL/ZR press at", dflt:DIG_TRIG_DEFAULT}));
  j2Els.dtPct.addEventListener("change", () => jc2SetSend(J2_FIELD[J2I.DTPCT], +j2Els.dtPct.value));
  note(gTrig, N("Sets how far you must pull the analog triggers to press digital ZL and ZR.", ["Release happens slightly before the press threshold.", "Trigger click adds a short haptic click on the matching trackpad on press and release."]));
  j2Els.trigCard = gTrig;

  const gRum = group("Rumble");
  j2Els.rumble = document.createElement("button"); j2Els.rumble.textContent = "on";
  j2Els.rumble.onclick = () => jc2SetSend(J2_FIELD[J2I.RUMBLE], j2Els.rumble.classList.contains("active") ? 0 : 1);
  row(gRum, "Rumble", j2Els.rumble);

  const gHap = group("Haptics");
  j2Els.style = select(HAPTIC_STYLES.filter(([v]) => v !== 3), J2_FIELD[j2Hap(HAP.STYLE)], 1);
  row(gHap, "Style", j2Els.style);
  note(gHap, N("Chooses how the grips reproduce HD rumble in Joy-Con 2 mode.", ["Tone: plays each side's stronger band as a smooth tone.", "Split: plays low band as rumble and high band as a tone.", "Rumble: plays the stronger band as standard motor rumble."], "Wave style is not available in Joy-Con 2 mode because Bluetooth leaves no radio airtime for PCM streaming; Wave falls back to Tone."));
  j2Els.scale = document.createElement("input");
  row(gHap, "Strength", makeStepper(j2Els.scale, {...RUMBLE_RANGE, label:"Strength", dflt:J2_DFLT.rumble}));
  j2Els.scale.addEventListener("change", () => jc2SetSend(J2_FIELD[J2I.SCALE2], (+j2Els.scale.value) / 2));

  const gLed = group("Lights");
  j2Els.led = range(0, 100, J2_FIELD[J2I.LED], v => +v === 0 ? "Auto" : v + "%");
  j2Els.led[0].step = 5;
  row(gLed, "LED brightness", j2Els.led[0], j2Els.led[1]);

  // Gyro active: the Joy-Con 2 row of the Gyro tab's "Gyro activation & dampening" card (advanced.js)

  // the Pro Controller 2 (modes 17 / 18) shares these profiles; its rear GL / GR buttons are its own
  const gPro = group("Pro Controller 2");
  j2Els.glgr = select([[1, "Pressed by their own buttons"], [0, "Follow the button map"]], J2_FIELD[J2I.GLGR], 1);
  row(gPro, "GL / GR", j2Els.glgr);
  j2Els.glSrc = select(GLGR_SOURCES, J2_FIELD[J2I.GLSRC], 15);
  row(gPro, "GL button", j2Els.glSrc);
  j2Els.grSrc = select(GLGR_SOURCES, J2_FIELD[J2I.GRSRC], 16);
  row(gPro, "GR button", j2Els.grSrc);
  note(gPro, N("Chooses which Steam Controller buttons press the Switch 2 Pro Controller's rear GL and GR buttons.", ["Follow the button map: the back buttons do what the Button map card says, and nothing presses GL or GR.", "Applies to the Switch 2 Pro Controller modes only."]));
  j2Els.audio = select([[1, "On"], [0, "Off"]], J2_FIELD[J2I.PRO2AUDIO], 1);
  j2Els.audioRow = row(gPro, "USB audio", j2Els.audio);
  j2Els.audioNote = note(gPro, N("The wired Switch 2 Pro Controller includes a headset audio device, as the real controller does. On a PC it can become the default speaker and microphone.", ["Off: the puck connects as a controller without audio. Windows then sends no sound to it.", "Takes effect the next time the puck connects over USB in the Switch 2 Pro Controller (USB) mode."]));
  j2Els.proCard = gPro;

  // after the Trackpads card, in the order of the other types' pages
  let at = after;
  for(const c of cards){ at.after(c); at = c; }
  j2Els.cards = cards;
  return cards;
}

const j2Range = ([r, v, fmt], val) => { if(!held(r)){ r.value = val; v.textContent = fmt(val); } };
export function jc2SetApply(){
  if(!j2Els.cards) return;
  const s = jc2SetCapable() ? psOverlayJc2(S.jc2Set) : null;
  for(const c of j2Els.cards) c.classList.toggle("hide", !s || (c === j2Els.trigCard && s.length <= J2I.DTPCT) || (c === j2Els.proCard && !nintendoSet(s)));
  if(j2Els.gcCard){
    j2Els.gcCard.classList.toggle("hide", !nintendoSet(s));
    if(nintendoSet(s) && !held(j2Els.gcClick)) j2Els.gcClick.value = s[J2I.GCCLICK];
  }
  if(nintendoSet(s)){
    if(!held(j2Els.glgr)) j2Els.glgr.value = s[J2I.GLGR];
    if(!held(j2Els.glSrc)) j2Els.glSrc.value = s[J2I.GLSRC];
    if(!held(j2Els.grSrc)) j2Els.grSrc.value = s[J2I.GRSRC];
    j2Els.glSrc.disabled = j2Els.grSrc.disabled = !s[J2I.GLGR];
    const hasAudio = s.length > J2I.PRO2AUDIO;
    for(const el of [j2Els.audioRow, j2Els.audioNote]) if(el) el.classList.toggle("hide", !hasAudio);
    if(hasAudio && !held(j2Els.audio)) j2Els.audio.value = s[J2I.PRO2AUDIO];
  }
  const gate = $("#advGateJc2");
  // the Gyro card's Joy-Con 2 row: per-profile firmware keeps it in the profile's record, older firmware here
  if(gate) gate.closest(".row").classList.toggle("hide", !s && !psCapable());
  const qam = jc2El.prof && jc2El.prof.qamSelect;
  if(qam) qam.closest(".row").classList.toggle("hide", !s);
  if(!s) return;
  const pad = s[J2I.PAD];
  if(!held(j2Els.pad)) j2Els.pad.value = pad;
  if(!held(j2Els.dpad)) j2Els.dpad.value = s[j2Hap(HAP.DPAD)];
  j2Range(j2Els.click, s[j2Hap(HAP.CLICK)]);
  j2Range(j2Els.tick, s[j2Hap(HAP.TICK)]);
  j2Range(j2Els.tickG, s[j2Hap(HAP.TICKGAIN)]);
  // as on the other types: click strength needs haptics on or clicks only, ticks need On
  j2Els.click[0].disabled = pad === 0; j2Els.tick[0].disabled = pad !== 1; j2Els.tickG[0].disabled = pad !== 1 || s[j2Hap(HAP.TICK)] === 0;
  if(!held(j2Els.hdPad)) j2Els.hdPad.value = s[J2I.HDPAD2] * 2;
  j2Els.rumble.textContent = s[J2I.RUMBLE] ? "on" : "off"; j2Els.rumble.classList.toggle("active", !!s[J2I.RUMBLE]);
  // the Wave style plays as Tone in this mode
  if(!held(j2Els.style)) j2Els.style.value = s[j2Hap(HAP.STYLE)] === 3 ? 1 : s[j2Hap(HAP.STYLE)];
  if(!held(j2Els.scale)) j2Els.scale.value = s[J2I.SCALE2] * 2;
  j2Range(j2Els.led, s[J2I.LED]);
  if(gate && !psCapable() && !held(gate)) gate.value = s[J2I.GATE];
  if(s.length > J2I.DTPCT){
    if(!held(j2Els.dtClick)) j2Els.dtClick.value = s[J2I.DTCLICK];
    if(!held(j2Els.dtPct)) j2Els.dtPct.value = s[J2I.DTPCT];
  }
  if(gate && !held(gate)) gate.value = s[J2I.GATE];
  if(qam && !held(qam)){ qam.value = s[J2I.QAM]; repaintGlyphSelects(); }
}

// The GameCube tab's Triggers card (types.js): where the analog L / R press their digital end click, one setting of
// the puck (firmware J2_GC_CLICK, field 192) rather than of a profile.
export function buildGcSettings(sec, after){
  const g = document.createElement("div"); g.className = "card hide"; tagCard(g, "Trigger click");
  const h = document.createElement("h2"); h.textContent = "Trigger click"; g.appendChild(h);
  const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label"); l.textContent = "L / R click at";
  j2Els.gcClick = document.createElement("input");
  r.append(l, makeStepper(j2Els.gcClick, {...GC_CLICK_RANGE, label:"L / R click at", dflt:GC_CLICK_DEFAULT}));
  g.appendChild(r);
  j2Els.gcClick.addEventListener("change", () => j2Op([0x46, J2_FIELD[J2I.GCCLICK], +j2Els.gcClick.value]));
  const n = document.createElement("p"); n.className = "note";
  setNote(n, N("Sets how far you pull LT or RT before the GameCube L or R trigger clicks.", ["The trigger stays analog all the way; the click lets go a little before the point it pressed.", "One setting for all three GameCube modes."]));
  g.appendChild(n);
  after.after(g);
  j2Els.gcCard = g;
  jc2SetApply();
}
