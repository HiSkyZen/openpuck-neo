import { S } from './state.js';
import { $, held, log } from './util.js';
import { readFrame, send } from './protocol.js';
import { DIG_TRIG_DEFAULT, DIG_TRIG_RANGE, HAP, HAPTIC_STYLES, HD_PAD_RANGE, PAD_TICK_LABELS, RUMBLE_RANGE, clickDb, jc2El } from './types.js';
import { makeStepper } from './stepper.js';
import { GATE_NAMES } from './advanced.js';
import { repaintGlyphSelects } from './glyphselect.js';
import { tagCard } from './profnav.js';
import { psCapable } from './profset.js';

// ---- Joy-Con 2 mode's own settings (firmware WB_CAP2 bit4: ops 0x46 / 0x47, frame 0xBD) ----
// Mode 14 is a Switch controller to the firmware, but plays these instead of the Switch type's haptics, gyro and
// other per-type settings (config.h g_jc2Set). Each is set by the Switch type's field for the same setting:
// op 0x46 [field][value]; op 0x47 reads them all. Both answer [1][count][values in J2 order].
const CAP2_JC2_SET = 0x10;
export const jc2SetCapable = () => !!(S.dev && (S.cap2 & CAP2_JC2_SET));
// firmware J2_* index -> the Switch type's field for it
const J2I = {PAD:0, LED:1, RUMBLE:2, SCALE2:3, HAP:4, QAM:12, GATE:13, HDPAD2:14, DTCLICK:15, DTPCT:16};
const J2_FIELD = [55, 56, 57, 109, 121, 125, 129, 133, 137, 141, 145, 149, 153, 171, 231, 190, 191];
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
export const jc2SetSend = (field, v) => j2Op([0x46, field, v & 0xff]);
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
  const note = (g, text) => { const n = document.createElement("p"); n.className = "note"; n.textContent = text; g.appendChild(n); return n; };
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
  note(gPad, "The same trackpad settings as on the Switch tab, for Joy-Con 2 mode only. HD trackpad strength scales the high band of the game's HD rumble, which plays on the trackpads as tones.");

  // ZL/ZR: firmware that has them answers 17 entries
  const gTrig = group("Triggers");
  j2Els.dtClick = select([[1, "On"], [0, "Off"]], J2_FIELD[J2I.DTCLICK], 1);
  row(gTrig, "Trigger click", j2Els.dtClick);
  j2Els.dtPct = document.createElement("input");
  row(gTrig, "ZL/ZR press at", makeStepper(j2Els.dtPct, {...DIG_TRIG_RANGE, label:"ZL/ZR press at", dflt:DIG_TRIG_DEFAULT}));
  j2Els.dtPct.addEventListener("change", () => jc2SetSend(J2_FIELD[J2I.DTPCT], +j2Els.dtPct.value));
  note(gTrig, "ZL and ZR are plain buttons on a Switch controller. The analog triggers press them at this point of their travel and let go a little before it. Trigger click has the trackpad on that side give a short click as each one presses and lets go, the feel of a real ZL/ZR.");
  j2Els.trigCard = gTrig;

  const gRum = group("Rumble");
  j2Els.rumble = document.createElement("button"); j2Els.rumble.textContent = "on";
  j2Els.rumble.onclick = () => jc2SetSend(J2_FIELD[J2I.RUMBLE], j2Els.rumble.classList.contains("active") ? 0 : 1);
  row(gRum, "Rumble", j2Els.rumble);

  const gHap = group("Haptics");
  j2Els.style = select(HAPTIC_STYLES.filter(([v]) => v !== 3), J2_FIELD[j2Hap(HAP.STYLE)], 1);
  row(gHap, "Style", j2Els.style);
  note(gHap, "How the grips play the game's HD rumble. Tone plays each side's stronger band as a smooth tone. Split plays the low band as rumble and the high band as a tone. Rumble plays the stronger band as plain motor rumble. Joy-Con 2 mode has no Wave style: the radio time Bluetooth leaves has no room for the stream, so Wave plays as Tone there.");
  j2Els.scale = document.createElement("input");
  row(gHap, "Strength", makeStepper(j2Els.scale, {...RUMBLE_RANGE, label:"Strength", dflt:J2_DFLT.rumble}));
  j2Els.scale.addEventListener("change", () => jc2SetSend(J2_FIELD[J2I.SCALE2], (+j2Els.scale.value) / 2));

  const gLed = group("Lights");
  j2Els.led = range(0, 100, J2_FIELD[J2I.LED], v => +v === 0 ? "Auto" : v + "%");
  j2Els.led[0].step = 5;
  row(gLed, "LED brightness", j2Els.led[0], j2Els.led[1]);

  const gGyro = group("Gyro");
  j2Els.gate = select(GATE_NAMES.map((n, i) => [i, n]), J2_FIELD[J2I.GATE]);
  row(gGyro, "Gyro active", j2Els.gate);
  note(gGyro, "While the chosen grip is not touched the Joy-Con 2 hold still, so a loose hand cannot move the aim. Gyro dampening (Advanced) applies here too.");

  // after the Trackpads card, in the order of the other types' pages
  let at = after;
  for(const c of cards){ at.after(c); at = c; }
  j2Els.cards = cards;
  return cards;
}

const j2Range = ([r, v, fmt], val) => { if(!held(r)){ r.value = val; v.textContent = fmt(val); } };
export function jc2SetApply(){
  if(!j2Els.cards) return;
  const s = jc2SetCapable() ? S.jc2Set : null;
  for(const c of j2Els.cards) c.classList.toggle("hide", !s || (c === j2Els.trigCard && s.length <= J2I.DTPCT));
  const gate = $("#advGateJc2");
  // per-profile firmware keeps it in the profile's record, which the Gyro card shows on the Joy-Con 2 tab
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
  if(!held(j2Els.gate)) j2Els.gate.value = s[J2I.GATE];
  if(s.length > J2I.DTPCT){
    if(!held(j2Els.dtClick)) j2Els.dtClick.value = s[J2I.DTCLICK];
    if(!held(j2Els.dtPct)) j2Els.dtPct.value = s[J2I.DTPCT];
  }
  if(gate && !held(gate)) gate.value = s[J2I.GATE];
  if(qam && !held(qam)){ qam.value = s[J2I.QAM]; repaintGlyphSelects(); }
}
