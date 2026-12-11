import { S } from './state.js';
import { held } from './util.js';
import { PSF, PS_GC, psCapable, psRec, psSet } from './profset.js';
import { tagCard } from './profnav.js';

// ---- the GameCube kind's Octagonal Gate tab (firmware WB_CAP4 bit 3, profset fields PSF.GO_M / PSF.GO_C) ----
// Main Stick and C-Stick side by side, each its own block of the shown GameCube profile's record (firmware
// gc_octagon.h GcoSettings order). Toggles and sliders only.
const GOF = {GATE:0, SNAP:1, NHAP:2, EHAP:3, XHAP:4, ENTER:5, EXIT:6, RADIUS:7, DIAG:8, EDGE:9, STR:10, DUR:11};
const GO_FIELDS = 12;
export const octCapable = () => psCapable() && !!(S.cap4 & 0x08);
const STICKS = [["Main Stick", PSF.GO_M], ["C-Stick", PSF.GO_C]];
const TOGGLES = [["Octagonal Gate", GOF.GATE], ["Virtual Notches", GOF.SNAP], ["Notch Haptics", GOF.NHAP],
  ["Edge Haptics", GOF.EHAP], ["Exit Haptics", GOF.XHAP]];
const deg = v => "±" + v + "°", pct = v => v + "%", ms = v => v + " ms";
const SLIDERS = [["Notch Snap Angle", GOF.ENTER, 1, 21, deg], ["Notch Release Angle", GOF.EXIT, 2, 22, deg],
  ["Snap Activation Radius", GOF.RADIUS, 50, 100, pct], ["Diagonal Radius", GOF.DIAG, 70, 100, pct],
  ["Edge Contact Point", GOF.EDGE, 80, 100, pct], ["Haptic Strength", GOF.STR, 5, 100, pct],
  ["Haptic Duration", GOF.DUR, 5, 60, ms]];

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

// sec: the GameCube section; padSrc: its Trackpads card's two Touch selects (left, right), mirrored here
export function buildOctCard(sec, padSrc){
  const c = document.createElement("div"); c.className = "card span";
  const h = document.createElement("h2"); h.textContent = "Octagonal Gate"; c.appendChild(h);
  tagCard(c, "Octagonal Gate");
  const cols = document.createElement("div"); cols.className = "mapsrc"; c.appendChild(cols);
  const row = (g, label, ...el) => { const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label"); l.textContent = label; r.append(l, ...el); g.appendChild(r); return r; };
  for(const [name, base] of STICKS){
    const col = document.createElement("div"); col.className = "mapsrc-group"; cols.appendChild(col);
    const h3 = document.createElement("h3"); h3.textContent = name; col.appendChild(h3);
    const st = {base, tog: {}, sl: {}, rows: {}};
    for(const [label, off] of TOGGLES){
      const b = document.createElement("button"); b.textContent = "on";
      b.onclick = () => { const r = psRec(PS_GC, gSel()); if(r) setGo(base, off, r[base + off] ? 0 : 1); };
      st.tog[off] = b; st.rows[off] = row(col, label, b);
    }
    for(const [label, off, min, max, fmt] of SLIDERS){
      const r = document.createElement("input"); r.type = "range"; r.min = min; r.max = max; r.step = 1;
      const v = document.createElement("span"); v.className = "val";
      r.addEventListener("input", () => { v.textContent = fmt(+r.value); });
      r.addEventListener("change", () => setGo(base, off, +r.value));
      st.sl[off] = [r, v, fmt]; st.rows[off] = row(col, label, r, v);
    }
    els.sticks.push(st);
  }
  // which trackpad drives which stick: the Trackpads card's Touch selects, mirrored
  els.padSrc = padSrc;
  const pg = document.createElement("div"); pg.className = "mapsrc"; c.appendChild(pg);
  ["Left trackpad", "Right trackpad"].forEach((label, p) => {
    const col = document.createElement("div"); col.className = "mapsrc-group"; pg.appendChild(col);
    const s = document.createElement("select");
    for(const o of padSrc[p].options){ const n = document.createElement("option"); n.value = o.value; n.textContent = o.textContent; s.appendChild(n); }
    s.addEventListener("change", () => { padSrc[p].value = s.value; padSrc[p].dispatchEvent(new Event("change", {bubbles: true})); });
    padSrc[p].addEventListener("change", () => { if(!held(s)) s.value = padSrc[p].value; });
    row(col, label, s);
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
    const dim = (off, off2) => { const row = st.rows[off]; row.classList.toggle("off", !!off2); for(const e of row.querySelectorAll("input,select,button")) e.disabled = !!off2; };
    const notches = v(GOF.SNAP) || v(GOF.NHAP) || v(GOF.XHAP), haptics = v(GOF.NHAP) || v(GOF.EHAP) || v(GOF.XHAP);
    dim(GOF.ENTER, !notches); dim(GOF.EXIT, !notches); dim(GOF.RADIUS, !notches);
    dim(GOF.DIAG, !v(GOF.GATE)); dim(GOF.EDGE, !v(GOF.EHAP));
    dim(GOF.STR, !haptics); dim(GOF.DUR, !haptics);
  }
}
