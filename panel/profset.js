import { S } from './state.js';
import { $, held, log } from './util.js';
import { readFrame, send } from './protocol.js';

// ---- per-profile settings (firmware WB_CAP2 bit6: ops 0x48 / 0x49, frame 0xBE; docs/PROTOCOL.md 10.5) ----
// Every mapping profile of every kind (the four controller types, Lizard 4, Joy-Con 2 5) carries the triggers,
// gyro, stick deadzones, digital trigger, Lizard gyro mouse and pressure. The Profiles page edits the record of
// the kind and profile it shows (S.mapKind, S.profileSel); on older firmware the same cards set the one value the
// puck has, through the older fields.
const CAP2_PROFSET = 0x40;
export const psCapable = () => !!(S.dev && (S.cap2 & CAP2_PROFSET));
export const PSF = {TRIG_IN:0, TRIG_OUT:1, GATE:2, DAMP_BTNS:3, DAMP_PCT:4, DAMP_HOLD:5, DZ_L:6, DZ_R:7, DZO_L:8, DZO_R:9,
  DT_CLICK:10, DT_PCT:11, LZ_FLAGS:12, LZ_DOTS:13, LZ_SENS:14, LZ_MIX:15, LZ_DZ:16, LZ_PREC:17, PRESS_ON:18, PRESS_SRC:19, PRESS_TGT:20,
  // the feedback block (firmware whose records have 41 fields): what the Feedback and Trackpads cards set
  PAD_HAP:21, LED:22, RUMBLE:23, RUMBLE2:24, HAP:25, AUD_HAP:33, AUD_GAIN:34, SPK2:35, SPK_OUT:36, SW_GYRO:37, HD_PAD2:38,
  M_DIV:39, M_FRIC:40,
  // Elite Series 2 / DualSense Edge extension block (firmware with 48 fields, WB_CAP3 bit 6)
  EXT_NATIVE:41, EXT_BACK_L4:42, EXT_BACK_R4:43, EXT_BACK_L5:44, EXT_BACK_R5:45, EXT_PAD_L:46, EXT_PAD_R:47,
  // the Xbox and PlayStation kinds' digital triggers (49 fields, WB_CAP3 bit 7)
  DT_ON:48,
  // the Xbox Series X / Elite 2 impulse trigger strength, 25 % steps (50 fields)
  IMP_GAIN:49,
  // the GameCube virtual octagonal gate, Main Stick then C-Stick, 12 fields each (74 fields, WB_CAP4 bit 3; octagon.js)
  GO_M:50, GO_C:62,
  // the Xbox kind's trackpad mouse: left trackpad scroll wheel (75 fields)
  X_SCROLL:74};
// HAP_* (config.h): the order of the per-type haptic settings inside PSF.HAP
const H_CLICK = 2, H_TICK = 3, H_TICKGAIN = 4, H_DPAD = 7;
// the records carry the feedback block: read from any kind's frame (the field count is the firmware's)
export const psFeedback = () => psCapable() && !!S.profset && S.profset.some(k => k && k.recs[0] && k.recs[0].length > PSF.M_FRIC);
export const psExtCapable = () => psCapable() && !!(S.cap3 & 0x40);
export const psDigTrigCapable = () => psCapable() && !!(S.cap3 & 0x80);
export const PS_KINDS = 8, PS_LIZARD = 4, PS_JC2 = 5, PS_XBSX = 6, PS_GC = 7;
// the GameCube kind (firmware PS_GC): WB_CAP4 bit 1
export const psGcCapable = () => psCapable() && !!(S.cap4 & 0x02);
// the pressure mode a kind's pressure fields drive: PS3 mode is the DS4 type, Original Xbox the Xbox type
export const pressModeOf = kind => kind === 2 ? 0 : kind === 0 ? 1 : -1;

// The record behind an older field: [kind or null (the shown kind), PSF id]. Fields 170..173 are the gate of one
// type, 164..169 the pressure of one mode.
export function fieldPsf(f){
  if(f === 102) return [null, PSF.TRIG_IN];
  if(f === 103) return [null, PSF.TRIG_OUT];
  if(f >= 170 && f <= 173) return [f - 170, PSF.GATE];
  if(f >= 174 && f <= 176) return [null, PSF.DAMP_BTNS + f - 174];
  if(f >= 177 && f <= 182) return [PS_LIZARD, PSF.LZ_FLAGS + f - 177];
  if(f === 187 || f === 188) return [null, PSF.DZ_L + f - 187];
  if(f === 232 || f === 233) return [null, PSF.DZO_L + f - 232];
  if(f === 190 || f === 191) return [null, PSF.DT_CLICK + f - 190];
  if(f >= 164 && f <= 169){ const m = Math.floor((f - 164) / 3); return [m === 0 ? 2 : 0, PSF.PRESS_ON + (f - 164) % 3]; }
  return psFeedback() ? feedbackPsf(f) : null;
}
// the feedback fields: the per-type block 40 + type * 9 (6 trackpad haptics, 7 LED, 8 rumble), grip strength
// 108 + type, the haptic grid 120 + 4 * setting + type, the DualSense's 30 / 31 / 114 / 189, the Switch's 38 / 231
// (and 230, its D-pad feedback), Lizard's 156..159 and the trackpad mouse 1 / 2 (Xbox or Lizard, the shown one)
function feedbackPsf(f){
  if(f >= 40 && f < 76){ const et = Math.floor((f - 40) / 9), k = (f - 40) % 9; return k >= 6 ? [et, [PSF.PAD_HAP, PSF.LED, PSF.RUMBLE][k - 6]] : null; }
  if(f >= 108 && f <= 111) return [f - 108, PSF.RUMBLE2];
  if(f >= 120 && f < 152) return [(f - 120) % 4, PSF.HAP + Math.floor((f - 120) / 4)];
  const one = {31: [3, PSF.AUD_HAP], 30: [3, PSF.AUD_GAIN], 114: [3, PSF.SPK2], 189: [3, PSF.SPK_OUT], 38: [1, PSF.SW_GYRO],
    231: [1, PSF.HD_PAD2], 230: [1, PSF.HAP + H_DPAD], 156: [PS_LIZARD, PSF.PAD_HAP], 157: [PS_LIZARD, PSF.HAP + H_CLICK],
    158: [PS_LIZARD, PSF.HAP + H_TICK], 159: [PS_LIZARD, PSF.HAP + H_TICKGAIN]}[f];
  if(one) return one;
  const k = psCtx().kind;
  if((f === 1 || f === 2) && (k === 0 || k === PS_LIZARD)) return [k, f === 1 ? PSF.M_DIV : PSF.M_FRIC];
  return null;
}
// Joy-Con 2 mode's own settings (jc2set.js, op 0x46) are numbered as the Switch's fields: on firmware with the
// feedback block they are the shown Joy-Con 2 profile's record
export function psJc2Field(f){
  if(!psFeedback() || psCtx().kind !== PS_JC2) return null;
  const m = feedbackPsf(f);
  return m && m[0] === 1 ? m[1] : null;
}

// The status blob (p), the 0xAE frame (s) and the Joy-Con 2 frame carry the live settings: the active profile's.
// The Profiles page shows the profile picked there, so its record goes over the copies the cards read.
export function psOverlay(p, s){
  const c = psCtx(), r = psFeedback() ? psRec(c.kind, c.prof) : null, k = c.kind;
  if(!r) return [p, s];
  if(p){
    p = Array.from(p);
    const put = (i, v) => { if(i < p.length) p[i] = v; };
    if(k < 4){
      put(73 + k * 9 + 6, r[PSF.PAD_HAP]); put(73 + k * 9 + 7, r[PSF.LED]); put(73 + k * 9 + 8, r[PSF.RUMBLE]);
      put(210 + k, r[PSF.RUMBLE2]);
      for(let h = 0; h < 8; h++) put(214 + 4 * h + k, r[PSF.HAP + h]);
    }
    if(k === 3){
      put(196, r[PSF.AUD_HAP]); put(195, r[PSF.AUD_GAIN]); put(206, r[PSF.SPK2]);
      if(p.length > 257 && p[257] > 0) p[257] = r[PSF.SPK_OUT] + 1;
    }
    if(k === 1) put(184, r[PSF.SW_GYRO]);
    if(k === 0 || k === PS_LIZARD){ put(2, r[PSF.M_DIV]); put(3, r[PSF.M_FRIC]); }
  }
  if(s){
    s = Array.from(s);
    if(k === 1 && s.length > 40) s[40] = r[PSF.HD_PAD2];
    if(k === PS_LIZARD && s.length > 51){ s[48] = r[PSF.PAD_HAP]; s[49] = r[PSF.HAP + H_CLICK]; s[50] = r[PSF.HAP + H_TICK]; s[51] = r[PSF.HAP + H_TICKGAIN]; }
  }
  return [p, s];
}
// the Joy-Con 2 frame's entries (jc2set.js J2I): 0 trackpad haptics, 1 LED, 2 rumble, 3 strength / 2, 4..11 the
// haptic grid, 14 HD trackpad strength / 2
export function psOverlayJc2(s){
  const c = psCtx(), r = s && c.kind === PS_JC2 && psFeedback() ? psRec(c.kind, c.prof) : null;
  if(!r) return s;
  s = Array.from(s);
  [PSF.PAD_HAP, PSF.LED, PSF.RUMBLE, PSF.RUMBLE2].forEach((f, i) => { s[i] = r[f]; });
  for(let h = 0; h < 8; h++) s[4 + h] = r[PSF.HAP + h];
  if(s.length > 14) s[14] = r[PSF.HD_PAD2];
  return s;
}

// what the Profiles page shows: the kind and the profile picked there
export const psCtx = () => ({kind: S.mapKind | 0, prof: (S.profileSel[S.mapKind | 0] | 0)});
export const psRec = (kind, prof) => { const k = S.profset && S.profset[kind]; return k && k.recs[prof] ? k.recs[prof] : null; };
export const psCtxRec = () => { const c = psCtx(); return psRec(c.kind, c.prof); };

const listeners = [];
export const onProfset = fn => listeners.push(fn);
const notify = () => { for(const fn of listeners) try{ fn(); }catch(e){ log("profile settings: " + e.message, {level:"error"}); } };

const psSleep = ms => new Promise(r => setTimeout(r, ms));
function take(p){
  if(!p || p[0] !== 1 || p.length < 5) return false;
  const kind = p[1], n = p[2], fields = p[3];
  if(kind >= PS_KINDS || p.length < 5 + n * fields) return false;
  if(!S.profset) S.profset = [];
  S.profset[kind] = {active: p[4], recs: [...Array(n).keys()].map(i => Array.from(p.slice(5 + i * fields, 5 + (i + 1) * fields)))};
  return true;
}
// raw: the caller already holds the pipe (a backup export or import)
async function psOp(bytes, raw){
  if(!psCapable()) return false;
  if(raw){
    try{ await send(bytes); return take(await readFrame(0xBE, 5, 384)); }
    catch(e){ log("profile settings err: " + e.message); return false; }
  }
  for(let i = 0; i < 400 && (S.inflight || S.rfBusy || S.fieldBusy || S.lizardBusy || S.backupBusy); i++) await psSleep(5);
  if(S.fieldBusy) return false;
  S.fieldBusy = true;
  try{
    await send(bytes);
    const ok = take(await readFrame(0xBE, 5, 384));
    if(!ok) log("profile settings: no answer from the puck");
    return ok;
  }catch(e){ log("profile settings err: " + e.message); return false; }
  finally{ S.fieldBusy = false; }
}
// the shown profile's own digital trigger switch (Xbox and PlayStation kinds)
export const psSetDigTrig = v => { const c = psCtx(); return psSet(c.kind, c.prof, PSF.DT_ON, v ? 1 : 0); };
export const psLoad = async kind => { const ok = await psOp([0x48, kind]); if(ok) notify(); return ok; };
export async function psSet(kind, prof, id, v){
  const ok = await psOp([0x49, kind, prof, id, v & 0xff]);
  notify();
  return ok;
}
// a write from one of the shared cards: the record of the shown kind and profile, or the older field
export async function psWriteField(f, v, legacy){
  const m = psCapable() ? fieldPsf(f) : null;
  if(!m) return legacy(f, v);
  const c = psCtx();
  return psSet(m[0] === null ? c.kind : m[0], c.prof, m[1], v);
}
// every kind's records, for a backup (the caller holds the pipe); null when the firmware has none
export async function psReadAll(){
  if(!psCapable()) return null;
  const nKinds = psGcCapable() ? PS_KINDS : psExtCapable() ? PS_GC : PS_XBSX;
  for(let k = 0; k < nKinds; k++) if(!await psOp([0x48, k], true)) return null;
  return S.profset.slice(0, nKinds).map(k => k.recs.map(r => r.slice()));
}
// a backup's records back onto the puck (the caller holds the pipe): only the bytes that differ, each checked by
// the record the puck answers with. Returns [written, refused]; a field the kind does not use is refused.
export async function psRestore(all, onStep){
  let written = 0, refused = 0;
  if(!psCapable() || !await psReadAll()) return null;
  for(let k = 0; k < Math.min(all.length, PS_KINDS); k++){
    for(let p = 0; p < Math.min(all[k].length, S.profset[k].recs.length); p++){
      const want = all[k][p], have = S.profset[k].recs[p];
      for(let f = 0; f < Math.min(want.length, have.length); f++){
        if(want[f] === S.profset[k].recs[p][f]) continue;
        if(!await psOp([0x49, k, p, f, want[f] & 0xff], true)) return null;
        if(S.profset[k].recs[p][f] === want[f]) written++; else refused++;
        if(onStep) onStep();
      }
    }
  }
  notify();
  return [written, refused];
}

// ---- the Triggers card: deadzone / full press, and the Switch and Joy-Con 2 digital ZL/ZR ----
export function psRenderTrig(){
  const c = psCtx(), sw = c.kind === 1 || c.kind === PS_JC2;
  const r = psCapable() ? psRec(c.kind, c.prof) : null;
  // the Xbox and PlayStation kinds turn their analog triggers digital with the same press point and click
  const opt = !sw && c.kind !== PS_LIZARD && psDigTrigCapable() && !!r && r.length > PSF.DT_ON, dig = sw || opt;
  if(psCapable()){
    $("#trigCard").classList.toggle("hide", c.kind === PS_LIZARD);
    $("#swDigTrigBlock").classList.toggle("hide", !dig);
    $("#digTrigOnRow").classList.toggle("hide", !opt);
  }
  if(!r) return;
  const set = (id, v) => { const el = $("#" + id); if(!held(el)) el.value = v; };
  set("trigInner", r[PSF.TRIG_IN]); set("trigOuter", r[PSF.TRIG_OUT]);
  if(dig){ set("swDigTrigClick", r[PSF.DT_CLICK]); set("swDigTrigPct", r[PSF.DT_PCT]); }
  if(opt) set("digTrigOn", r[PSF.DT_ON]);
  psDimDigTrig(opt && !+$("#digTrigOn").value);
}
// the trigger click and press point do nothing while the Xbox / PlayStation digital triggers are off: grey them out
export function psDimDigTrig(off){
  for(const id of ["swDigTrigClick", "swDigTrigPct"]){
    const el = $("#" + id), row = el && el.closest(".row");
    if(!row) continue;
    row.classList.toggle("off", !!off);
    for(const c of row.querySelectorAll("select,input,button")) c.disabled = !!off;
  }
}

let loading = null, failedAt = 0;
// the Profiles page shows another kind or profile (or the puck reconnected): read that kind's records once. A read
// that went unanswered waits 5 s before the next redraw asks again: each try holds the pipe for its 1.5 s timeout,
// so asking on every redraw starved the status poll (a false "heartbeat lost")
export async function psRefresh(force){
  if(!psCapable()){ notify(); return; }
  const k = psCtx().kind;
  if(!force && S.profset && S.profset[k]){ notify(); return; }
  if(loading === k || (!force && Date.now() - failedAt < 5000)) return;
  loading = k;
  try{ failedAt = await psLoad(k) ? 0 : Date.now(); } finally{ loading = null; }
}
export function initProfset(){
  onProfset(psRenderTrig);
  document.addEventListener("profctx", () => psRefresh(false));
  document.addEventListener("pagechange", ev => { if(ev.detail === "pgMap") psRefresh(true); });
}
// a new connection or firmware: nothing read yet
export function psReset(){ S.profset = null; }
