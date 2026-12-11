import { S } from './state.js';
import { held } from './util.js';
import { PSF, PS_GC, psCapable, psRec, psSet } from './profset.js';
import { tagCard } from './profnav.js';

// ---- the GameCube kind's Octagonal Gate tab (firmware WB_CAP4 bit 3, profset fields PSF.GO_M / PSF.GO_C) ----
// One grid: each setting is a row with its name and a one-line help, then the Main Stick and C-Stick controls side
// by side, each its own block of the shown GameCube profile's record (firmware gc_octagon.h GcoSettings order).
const GOF = {GATE:0, SNAP:1, NHAP:2, EHAP:3, XHAP:4, ENTER:5, EXIT:6, RADIUS:7, DIAG:8, EDGE:9, STR:10, DUR:11};
const GO_FIELDS = 12;
// gc_octagon.h GCO_DEFAULT_SETTINGS, the recommended values
const GO_DEFAULT = [1, 1, 1, 1, 0, 4, 7, 90, 100, 100, 35, 18];
export const octCapable = () => psCapable() && !!(S.cap4 & 0x08);
const STICKS = [["Main Stick", PSF.GO_M], ["C-Stick", PSF.GO_C]];
const INTRO = "Shapes stick input into a GameCube-style octagon with optional 8-way snapping and haptic feedback. The defaults fit most games, or turn Octagonal Gate off for full round input.";
const TOGGLES = [
  ["Octagonal Gate", GOF.GATE, "Limits stick range to a GameCube-style octagon. Off keeps the full round range."],
  ["Virtual Notches", GOF.SNAP, "Snaps near-edge input onto the 8 main directions. Off disables snapping while keeping haptics."],
  ["Notch Haptics", GOF.NHAP, "Plays a single tick when the stick enters one of the 8 directions (Main: left trackpad, C: right trackpad, or the trackpad you touch)."],
  ["Edge Haptics", GOF.EHAP, "Trackpad only: plays a lighter tick once when your finger reaches the gate edge."],
  ["Exit Haptics", GOF.XHAP, "Plays a faint tick when the stick leaves one of the 8 directions."]];
const deg = v => "±" + v + "°", pct = v => v + "%", ms = v => v + " ms";
const SLIDERS = [
  ["Notch Snap Angle", GOF.ENTER, 1, 21, deg, "Angle range that triggers a notch. Higher = catches easier, harder to hold in-between."],
  ["Notch Release Angle", GOF.EXIT, 2, 22, deg, "Angle needed to leave a notch. Higher = holds the direction longer (stickier)."],
  ["Snap Activation Radius", GOF.RADIUS, 50, 100, pct, "How far out notches activate. Lower = snaps at smaller tilts; higher = edge only."],
  ["Diagonal Radius", GOF.DIAG, 70, 100, pct, "Reach of the four diagonal corners. 100% = regular octagon; lower = shorter diagonals."],
  ["Edge Contact Point", GOF.EDGE, 80, 100, pct, "Where the edge tick triggers on a trackpad. Lower = felt earlier before the edge."],
  ["Haptic Strength", GOF.STR, 5, 100, pct, "Strength of all these ticks. Higher = stronger feedback."],
  ["Haptic Duration", GOF.DUR, 5, 60, ms, "Length of each haptic tick. Lower = crisp click; higher = buzzier feel."]];
const PADS_HELP = "Choose which stick each trackpad controls (synced with the Trackpads tab).";

const els = {card: null, sticks: [], pads: [], padSrc: null};
const gSel = () => S.profileSel[7] | 0;

// one field of a stick's block; the angle pair stays ordered (entry under release), so moving one past the other
// moves the other first
async function setGo(base, off, v){
  const r = psRec(PS_GC, gSel()); if(!r) return;
  if(off === GOF.ENTER && v >= r[base + GOF.EXIT]) await psSet(PS_GC, gSel(), base + GOF.EXIT, Math.min(22, v + 1));
  if(off === GOF.EXIT && v <= r[base + GOF.ENTER]) await psSet(PS_GC, gSel(), base + GOF.ENTER, Math.max(1, v - 1));
  await psSet(PS_GC, gSel(), base + off, v);
}

// both sticks back to the recommended values (entry angle first, so the pair stays ordered on the way)
async function resetOct(){
  for(const [, base] of STICKS) for(let i = 0; i < GO_FIELDS; i++){
    const r = psRec(PS_GC, gSel()); if(!r) return;
    if(r[base + i] !== GO_DEFAULT[i]) await setGo(base, i, GO_DEFAULT[i]);
  }
}

// sec: the GameCube section; padSrc: its Trackpads card's two Touch selects (left, right), mirrored here
export function buildOctCard(sec, padSrc){
  const c = document.createElement("div"); c.className = "card span";
  const h = document.createElement("h2"); h.textContent = "Octagonal Gate"; c.appendChild(h);
  tagCard(c, "Octagonal Gate");
  const top = document.createElement("div"); top.className = "oct-top"; c.appendChild(top);
  const intro = document.createElement("p"); intro.className = "note"; intro.textContent = INTRO;
  const reset = document.createElement("button"); reset.textContent = "Reset to defaults"; reset.onclick = resetOct;
  top.append(intro, reset);
  const grid = document.createElement("div"); grid.className = "oct-grid"; c.appendChild(grid);
  const cell = (cls, ...el) => { const d = document.createElement("div"); d.className = cls; d.append(...el); grid.appendChild(d); return d; };
  const name = (label, help) => {
    const l = document.createElement("label"); l.textContent = label;
    const n = document.createElement("span"); n.className = "note"; n.textContent = help;
    return cell("oct-name", l, n);
  };
  cell("oct-name oct-head");
  for(const [label] of STICKS){ const h3 = document.createElement("h3"); h3.textContent = label; cell("oct-head", h3); }
  const sts = STICKS.map(([, base]) => ({base, tog: {}, sl: {}, rows: {}}));
  for(const [label, off, help] of TOGGLES){
    name(label, help);
    for(const st of sts){
      const b = document.createElement("button"); b.textContent = "on";
      b.onclick = () => { const r = psRec(PS_GC, gSel()); if(r) setGo(st.base, off, r[st.base + off] ? 0 : 1); };
      st.tog[off] = b; st.rows[off] = cell("oct-ctl", b);
    }
  }
  for(const [label, off, min, max, fmt, help] of SLIDERS){
    name(label, help);
    for(const st of sts){
      const r = document.createElement("input"); r.type = "range"; r.min = min; r.max = max; r.step = 1;
      const v = document.createElement("span"); v.className = "val";
      r.addEventListener("input", () => { v.textContent = fmt(+r.value); });
      r.addEventListener("change", () => setGo(st.base, off, +r.value));
      st.sl[off] = [r, v, fmt]; st.rows[off] = cell("oct-ctl", r, v);
    }
  }
  els.sticks.push(...sts);
  // which trackpad drives which stick: the Trackpads card's Touch selects, mirrored
  els.padSrc = padSrc;
  const pg = document.createElement("div"); pg.className = "mapsrc"; c.appendChild(pg);
  const ph = document.createElement("p"); ph.className = "note"; ph.textContent = PADS_HELP; pg.before(ph);
  ["Left trackpad", "Right trackpad"].forEach((label, p) => {
    const col = document.createElement("div"); col.className = "mapsrc-group"; pg.appendChild(col);
    const s = document.createElement("select");
    for(const o of padSrc[p].options){ const n = document.createElement("option"); n.value = o.value; n.textContent = o.textContent; s.appendChild(n); }
    s.addEventListener("change", () => { padSrc[p].value = s.value; padSrc[p].dispatchEvent(new Event("change", {bubbles: true})); });
    padSrc[p].addEventListener("change", () => { if(!held(s)) s.value = padSrc[p].value; });
    const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label"); l.textContent = label; r.append(l, s); col.appendChild(r);
    els.pads.push(s);
  });
  sec.appendChild(c);
  els.card = c;
  return c;
}

export function renderOct(){
  if(!els.card) return;
  const r = psRec(PS_GC, gSel());
  const ok = octCapable() && !!r && r.length >= PSF.GO_C + GO_FIELDS;
  els.card.classList.toggle("hide", !ok);
  els.pads.forEach((s, p) => { if(!held(s) && els.padSrc) s.value = els.padSrc[p].value; });
  if(!ok) return;
  for(const st of els.sticks){
    const v = off => r[st.base + off];
    for(const [, off] of TOGGLES){ const b = st.tog[off], on = !!v(off); b.textContent = on ? "on" : "off"; b.classList.toggle("active", on); }
    for(const [, off] of SLIDERS){ const [el, val, fmt] = st.sl[off]; if(!held(el)){ el.value = v(off); val.textContent = fmt(v(off)); } }
    // grey out what does nothing with the switches as they are
    const dim = (off, off2) => { const cl = st.rows[off]; cl.classList.toggle("off", !!off2); for(const e of cl.querySelectorAll("input,select,button")) e.disabled = !!off2; };
    const notches = v(GOF.SNAP) || v(GOF.NHAP) || v(GOF.XHAP), haptics = v(GOF.NHAP) || v(GOF.EHAP) || v(GOF.XHAP);
    dim(GOF.ENTER, !notches); dim(GOF.EXIT, !notches); dim(GOF.RADIUS, !notches);
    dim(GOF.DIAG, !v(GOF.GATE)); dim(GOF.EDGE, !v(GOF.EHAP));
    dim(GOF.STR, !haptics); dim(GOF.DUR, !haptics);
  }
}
