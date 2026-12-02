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
  DT_CLICK:10, DT_PCT:11, LZ_FLAGS:12, LZ_DOTS:13, LZ_SENS:14, LZ_MIX:15, LZ_DZ:16, LZ_PREC:17, PRESS_ON:18, PRESS_SRC:19, PRESS_TGT:20};
export const PS_KINDS = 6, PS_LIZARD = 4, PS_JC2 = 5;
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
  return null;
}

// what the Profiles page shows: the kind and the profile picked there
export const psCtx = () => ({kind: S.mapKind | 0, prof: (S.profileSel[S.mapKind | 0] | 0)});
export const psRec = (kind, prof) => { const k = S.profset && S.profset[kind]; return k && k.recs[prof] ? k.recs[prof] : null; };
export const psCtxRec = () => { const c = psCtx(); return psRec(c.kind, c.prof); };

const listeners = [];
export const onProfset = fn => listeners.push(fn);
const notify = () => { for(const fn of listeners) try{ fn(); }catch(e){ log("profile settings: " + e.message); } };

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
  for(let k = 0; k < PS_KINDS; k++) if(!await psOp([0x48, k], true)) return null;
  return S.profset.map(k => k.recs.map(r => r.slice()));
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
  const c = psCtx(), dig = c.kind === 1 || c.kind === PS_JC2;
  const r = psCapable() ? psRec(c.kind, c.prof) : null;
  if(psCapable()){
    $("#trigCard").classList.toggle("hide", c.kind === PS_LIZARD);
    $("#swDigTrigBlock").classList.toggle("hide", !dig);
  }
  if(!r) return;
  const set = (id, v) => { const el = $("#" + id); if(!held(el)) el.value = v; };
  set("trigInner", r[PSF.TRIG_IN]); set("trigOuter", r[PSF.TRIG_OUT]);
  if(dig){ set("swDigTrigClick", r[PSF.DT_CLICK]); set("swDigTrigPct", r[PSF.DT_PCT]); }
}

let loading = null;
// the Profiles page shows another kind or profile (or the puck reconnected): read that kind's records once
export async function psRefresh(force){
  if(!psCapable()){ notify(); return; }
  const k = psCtx().kind;
  if(!force && S.profset && S.profset[k]){ notify(); return; }
  if(loading === k) return;
  loading = k;
  try{ await psLoad(k); } finally{ loading = null; }
}
export function initProfset(){
  onProfset(psRenderTrig);
  document.addEventListener("profctx", () => psRefresh(false));
  document.addEventListener("pagechange", ev => { if(ev.detail === "pgMap") psRefresh(true); });
}
// a new connection or firmware: nothing read yet
export function psReset(){ S.profset = null; }
