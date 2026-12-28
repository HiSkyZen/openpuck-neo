import { S } from './state.js';
import { log } from './util.js';
import { readFrame, send } from './protocol.js';
import { transact } from './pipe.js';
import { PS_XBSX, psCapable } from './profset.js';
import { IMP_HZ, IMP_LEN, IMP_LEVEL, IMP_LFO, IMP_PROFILES, IMP_RANGES, impAddRange, impBytes, impDefaults, impParse, impRemoveRange, impSetEnd, impSetSplit, impSplitLimits } from './impcfg.js';

// ---- the impulse trigger tones on the trackpads (firmware WB_CAP4 bit 5: ops 0x4C / 0x4D, frame 0xBF) ----
// Part of the Xbox Series X kind's Impulse triggers card (types.js): one record per mapping profile, sent whole.
export const impCapable = () => psCapable() && !!(S.cap4 & 0x20);

// raw: the caller already holds the pipe (a backup)
async function impOp(bytes, raw){
  if(!impCapable()) return false;
  const run = async () => {
    await send(bytes);
    const p = await readFrame(0xBF, 4 + IMP_PROFILES * IMP_LEN, 384);
    if(!p || p[0] !== 1 || p[1] !== IMP_PROFILES || p[2] !== IMP_LEN){ log("impulse trigger tones: no answer from the puck"); return false; }
    S.impTones = [...Array(IMP_PROFILES).keys()].map(i => Array.from(p.slice(4 + i * IMP_LEN, 4 + (i + 1) * IMP_LEN)));
    return true;
  };
  try{ return !!await (raw ? run() : transact(run)); }
  catch(e){ log("impulse trigger tones err: " + e.message); return false; }
}
const same = (a, b) => a.every((v, i) => v === b[i]);
// every profile's record for a backup (the caller holds the pipe); null when the firmware has none
export const impReadAll = async () => await impOp([0x4C], true) ? S.impTones.map(r => r.slice()) : null;
// a backup's records back onto the puck (the caller holds the pipe): how many changed, null when it did not answer
export async function impRestore(all){
  if(!await impReadAll()) return null;
  let n = 0;
  for(let p = 0; p < Math.min(all.length, IMP_PROFILES); p++){
    if(same(all[p], S.impTones[p])) continue;
    if(!await impOp([0x4D, p, ...all[p]], true) || !same(all[p], S.impTones[p])) return null;
    n++;
  }
  return n;
}

// ---- the card's part ----
const sel = () => S.profileSel[PS_XBSX] | 0;
let ui = null;
let draft = null, shown = -1; // what the controls show, and the profile it is of
let moving = false; // a slider is being dragged: an answer must not pull it back
const due = new Map(); // profile -> record still to send; the latest one wins
let sending = false;

async function flush(){
  if(sending) return;
  sending = true;
  try{
    while(due.size){
      const [p, rec] = due.entries().next().value;
      due.delete(p);
      if(await impOp([0x4D, p, ...rec]) && !same(rec, S.impTones[p])) log("impulse trigger tones: the puck kept its settings", {level:"warn"});
    }
  } finally{ sending = false; }
  impRender();
}
function changed(){
  moving = false;
  due.set(shown, impBytes(draft));
  draw();
  flush();
}

const mk = (tag, cls, text) => { const e = document.createElement(tag); if(cls) e.className = cls; if(text) e.textContent = text; return e; };
const range = (min, max) => { const r = mk("input"); r.type = "range"; r.min = min; r.max = max; r.step = 1; return r; };
const row = (label, ...els) => { const r = mk("div", "row"); r.append(mk("label", "", label), ...els); return r; };
// a slider: on every step the draft, on release the puck
function slide(el, apply){
  el.addEventListener("input", () => { moving = true; apply(+el.value); draw(); });
  el.addEventListener("change", () => { apply(+el.value); changed(); });
}
// One track with a handle for each end of a range. pair(): the [low, high] of the draft it moves.
function dual(min, max, pair){
  const box = mk("div", "dual"), bar = mk("i"), ends = [range(min, max), range(min, max)];
  ends[0].setAttribute("aria-label", "Lowest"); ends[1].setAttribute("aria-label", "Highest");
  box.append(bar, ...ends);
  ends.forEach((el, i) => slide(el, v => impSetEnd(pair(), i, v)));
  const pos = v => (v - min) / (max - min);
  box.show = () => {
    const p = pair();
    ends.forEach((el, i) => { el.value = p[i]; });
    // a handle's centre runs from half its width inside one end to the same inside the other (index.html .dual)
    bar.style.left = "calc(8px + (100% - 16px) * " + pos(p[0]) + ")";
    bar.style.right = "calc(8px + (100% - 16px) * " + (1 - pos(p[1])) + ")";
  };
  return box;
}

// the controls, placed on the card by types.js
export function buildImpTone(card){
  const box = mk("div", "imptone hide"); card.appendChild(box);
  const val = () => mk("span", "val");
  const level = range(...IMP_LEVEL), levelV = val();
  slide(level, v => { draft.level = v; });
  box.append(row("Trackpad strength", level, levelV));
  const curve = mk("select");
  for(const [v, t] of [[0, "As sent (default)"], [1, "Boosted"]]){ const o = mk("option", "", t); o.value = v; curve.appendChild(o); }
  curve.addEventListener("change", () => { draft.curve = +curve.value; changed(); });
  box.append(row("Weak signals", curve));
  const lfo = dual(...IMP_LFO, () => draft.lfo), lfoV = val();
  box.append(row("LFO speed", lfo, lfoV));
  const depth = range(0, 255), depthV = val();
  slide(depth, v => { draft.depth = v; });
  box.append(row("LFO depth", depth, depthV));

  box.append(mk("h3", "sub", "Frequency ranges"));
  const rows = [...Array(IMP_RANGES).keys()].map(i => {
    const split = range(1, 99), splitV = val();
    slide(split, v => impSetSplit(draft, i - 1, v));
    const splitRow = row("Range " + (i + 1) + " starts at", split, splitV);
    const hz = dual(...IMP_HZ, () => draft.ranges[i]), hzV = val(), del = mk("button", "", "Remove");
    del.onclick = () => { if(impRemoveRange(draft, i)) changed(); };
    const hzRow = row("Range " + (i + 1), hzV, del, hz);
    hzRow.classList.add("rng"); // the slider on a line of its own: 210 Hz need the width
    box.append(splitRow, hzRow);
    return {split, splitV, splitRow, hz, hzV, hzRow, del};
  });
  const add = mk("button", "", "Add range"), reset = mk("button", "", "Reset to defaults");
  add.onclick = () => { if(impAddRange(draft) >= 0) changed(); };
  reset.onclick = () => { draft = impDefaults(); changed(); };
  const acts = mk("div", "row"); acts.append(add, reset);
  box.append(acts, mk("p", "note", "Stronger trigger signals move up through the ranges in order. The trackpads ring near 135, 185, and 190 Hz, and above 225 Hz you hear the tone more than you feel it."));
  ui = {box, level, levelV, curve, lfo, lfoV, depth, depthV, rows, add};
}

const dB = v => (v > 0 ? "+" : "") + v + " dB";
const span = p => p[0] === p[1] ? p[0] + " Hz" : p[0] + "–" + p[1] + " Hz";
function draw(){
  const c = draft, d = impDefaults(), dflt = on => on ? " (default)" : "";
  ui.level.value = c.level; ui.levelV.textContent = dB(c.level) + dflt(c.level === d.level);
  ui.curve.value = c.curve;
  ui.lfo.show(); ui.lfoV.textContent = span(c.lfo) + dflt(same(c.lfo, d.lfo));
  ui.depth.value = c.depth; ui.depthV.textContent = c.depth + dflt(c.depth === d.depth);
  ui.rows.forEach((r, i) => {
    const on = i < c.ranges.length;
    r.hzRow.classList.toggle("hide", !on); r.splitRow.classList.toggle("hide", !on || !i);
    if(!on) return;
    r.hz.show(); r.hzV.textContent = span(c.ranges[i]);
    r.del.classList.toggle("hide", c.ranges.length < 2);
    if(!i) return;
    // the whole scale is shown; the draft holds the handle between its neighbours
    r.split.value = c.splits[i - 1]; r.splitV.textContent = c.splits[i - 1] + "%";
    r.split.title = impSplitLimits(c, i - 1).join("–") + "%";
  });
  ui.add.disabled = c.ranges.length >= IMP_RANGES;
}
// pads: the shown profile plays the triggers on the trackpads
let padsOn = false;
export function impRender(pads){
  if(!ui) return;
  if(pads !== undefined) padsOn = pads;
  const on = padsOn && impCapable() && !!S.impTones;
  ui.box.classList.toggle("hide", !on);
  if(!on){ moving = false; shown = -1; return; }
  const p = sel();
  if(p === shown && (moving || sending || due.size)) return;
  shown = p; moving = false;
  draft = impParse(due.get(p) || S.impTones[p]);
  draw();
}

let loading = false, failedAt = 0;
// read once per connection, and again when the page opens or the puck rewrote a profile itself; after an unanswered
// read the next try waits 5 s, as in profset.js psRefresh
async function load(force){
  if(!impCapable() || (S.mapKind | 0) !== PS_XBSX || loading) return;
  if(!force && (S.impTones || Date.now() - failedAt < 5000)) return;
  loading = true;
  try{ failedAt = await impOp([0x4C]) ? 0 : Date.now(); } finally{ loading = false; }
  impRender();
}
export function initImpTone(){
  document.addEventListener("profctx", () => load(false));
  document.addEventListener("profrewrite", () => load(true));
  document.addEventListener("pagechange", ev => { if(ev.detail === "pgMap") load(true); });
}
