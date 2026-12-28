import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $, log } from './util.js';
import { readFrame, send, setField } from './protocol.js';
import { pipeBusy, transact } from './pipe.js';
import { advTab } from './advtabs.js';
import { makeOnOff } from './onoff.js';
import { MODE_NAMES } from './status.js';

// ---- Switch 2 over Bluetooth: the Advanced page's tab and the wake card on the Mode page ----
// Firmware with WB_CAP4 bit 6: op 0x4E [action][kind] and 0x4F (a pairing out of a backup) answer with frame 0xC0,
// the export action with 0xC1; field 236 is the wake setting, blob p[254] bit 2 reads it back.
const READ = 0, PAIR = 1, CANCEL = 2, DELETE = 3, GRIP = 4, WAKE = 5, EXPORT = 6;
export const WAKE_FIELD = 236;
const POLL_MS = 1000;
// the saved pairings, in the firmware's order (ns2_bonds.h), and the Bluetooth mode that uses each
const KINDS = [["Joy-Con 2", 14], ["Pro Controller 2", 17], ["NSO GameCube", 27]];
const WAKE_MODES = new Set([4, 14, 17, 18, 26, 27]);
const WAKE_STATE = ["", "calling the console", "unlocking the console", "hanging up"];

export const sw2Capable = () => !!(S.cap4 & 0x40);
export const wakeOn = p => (sw2Capable() && p.length > 252) ? (p[252] >> 2) & 1 : null;

// raw: the caller already holds the pipe (a backup)
async function sw2Op(bytes, marker, len, raw){
  if(!S.dev || !sw2Capable()) return null;
  const run = async () => { await send(bytes); return readFrame(marker, len, 384); };
  try{ return await (raw ? run() : transact(run)) || null; }
  catch(e){ log("Switch 2 BLE err: " + e.message); return null; }
}
function parse(p){
  if(!p || p[0] !== 1) return null;
  const f = p[2];
  return { live: p[1], advertising: !!(f & 1), pairing: !!(f & 2), wakeOn: !!(f & 8), wakeReady: !!(f & 16), kept: !!(f & 32), ble: !!(f & 64),
    wake: p[3], left: p[4] | p[5] << 8,
    link: [0, 1].map(s => { const q = 6 + 4 * s; return { up: !!(p[q] & 1), enc: !!(p[q] & 2), input: !!(p[q] & 4), ci: p[q + 1], why: p[q + 2], drops: p[q + 3] }; }),
    kind: KINDS.map((k, i) => { const q = 14 + 4 * i, n = p[q]; return { right: !!(n & 1), left: !!(n & 2), saved: !!(n & 4) && !!(n & 3),
      host: [p[q + 1], p[q + 2]].map(b => b.toString(16).padStart(2, "0").toUpperCase()).join(":") }; }) };
}

// ---- the tab ----
let st = null, rows = null;
const mk = (tag, cls, text) => { const e = document.createElement(tag); if(cls) e.className = cls; if(text) e.textContent = text; return e; };
const setText = (e, t) => { if(e.textContent !== t) e.textContent = t; };
const pill = (e, cls, t) => { if(e.className !== "pill " + cls) e.className = "pill " + cls; setText(e, t); };
const show = (e, on) => e.classList.toggle("hide", !on);
// how a link ended (Bluetooth error codes)
const WHY = { 0x08: "signal lost", 0x13: "ended normally", 0x16: "ended normally", 0x3D: "encryption failed", 0x3E: "never answered" };

async function act(action, kind = 0){ st = parse(await sw2Op([0x4E, action, kind], 0xC0, 26)) || st; render(); }

function build(){
  rows = KINDS.map(([name, mode], i) => {
    const r = mk("div", "row"), state = mk("span", "pill dn"), host = mk("span", "note"), gap = mk("span");
    host.style.margin = "0"; gap.style.flex = "1";
    const pair = mk("button", "", "Pair anew"), cancel = mk("button", "", "Cancel pairing"), go = mk("button", "", "Switch to this mode"), del = mk("button", "danger", "Delete");
    pair.onclick = () => act(PAIR, i);
    cancel.onclick = () => act(CANCEL, i);
    go.onclick = () => document.dispatchEvent(new CustomEvent("requestmode", { detail: mode }));
    del.onclick = () => { if(confirm(i18nDialog("Delete this Switch 2 pairing?\n\nTo use it again, pair once more on the console."))) act(DELETE, i); };
    r.append(mk("label", "", name), state, host, gap, pair, cancel, go, del);
    $("#sw2Pairs").appendChild(r);
    return { state, host, pair, cancel, go, del };
  });
}

function renderLinks(){
  const box = $("#sw2Links"), n = !st.ble || st.live > 2 ? 0 : st.live === 0 ? 2 : 1;
  while(box.children.length > n) box.lastChild.remove();
  while(box.children.length < n){ const r = mk("div", "row"); r.append(mk("label"), mk("span"), mk("span", "pill up"), mk("span", "pill up"), mk("span", "note"), mk("span", "note")); for(const e of [r.children[4], r.children[5]]) e.style.margin = "0"; box.appendChild(r); }
  for(let i = 0; i < n; i++){
    const l = st.link[n === 2 ? 1 - i : 0], [name, up, enc, input, ci, end] = box.children[i].children; // left first
    setText(name, n === 1 ? "Link" : i ? "Right" : "Left");
    pill(up, l.up ? "up" : "dn", l.up ? "connected" : "not connected");
    setText(enc, "encrypted"); show(enc, l.up && l.enc);
    setText(input, "sending input"); show(input, l.up && l.input);
    setText(ci, (l.ci * 1.25).toFixed(2) + " ms"); show(ci, l.up);
    setText(end, l.drops ? `disconnects: ${l.drops}, last: ${WHY[l.why] || "0x" + l.why.toString(16)}` : ""); show(end, !!l.drops);
  }
}

function render(){
  if(!st) return;
  st.kind.forEach((k, i) => {
    const r = rows[i], live = st.ble && st.live === i, up = live && st.link.some(l => l.up);
    pill(r.state, up || k.saved ? "up" : "dn", up ? "connected" : k.saved ? "saved" : "not paired");
    if(live && st.pairing) pill(r.state, "pre", "pairing");
    setText(r.host, !k.saved ? "" : i === 0 && !(k.left && k.right) ? `${k.right ? "right only" : "left only"}, console ${k.host}` : `console ${k.host}`);
    show(r.pair, live && !st.kept);
    show(r.cancel, live && st.kept);
    show(r.go, !(st.ble && S.lastP && S.lastP[1] === KINDS[i][1]));
    r.del.disabled = !k.saved;
  });
  const anyUp = st.link.some(l => l.up);
  setText($("#sw2Now"), !st.ble ? "Bluetooth is off in this mode."
    : st.live > 2 ? "Bluetooth is starting."
    : st.pairing ? "Pairing: open Controllers > Change Grip/Order on the Switch 2."
    : anyUp ? "Connected to the console." : "Waiting for the paired console.");
  setText($("#sw2Left"), st.kept ? `The saved pairing returns in ${st.left} s unless a console pairs.` : "");
  show($("#sw2Left"), st.kept);
  renderLinks();
  $("#sw2Grip").disabled = !(st.ble && anyUp);
  const mode = S.lastP ? S.lastP[1] : -1;
  const why = st.wake ? WAKE_STATE[st.wake] || "" : !st.wakeOn ? "off" : !WAKE_MODES.has(mode) ? "not in this mode"
    : st.wakeReady ? "ready" : st.ble && anyUp ? "console connected" : "no saved pairing";
  pill($("#sw2WakeState"), st.wake ? "pre" : st.wakeReady ? "up" : "dn", why);
  $("#sw2WakeNow").disabled = !st.wakeReady || !!st.wake;
}

const visible = () => S.dev && sw2Capable() && advTab() === "sw2ble" && !$("#pgAdv").classList.contains("hide") && document.visibilityState === "visible";
let reading = false;
async function tick(){
  if(reading || !visible() || S.capturing || S.backupBusy || pipeBusy()) return;
  reading = true;
  try{ await act(READ); } finally{ reading = false; }
}

// after every status blob
export function sw2Apply(p){
  const on = wakeOn(p);
  for(const id of ["sw2PairCard", "sw2LinkCard", "sw2WakeCard", "ns2WakeCard"]) show($("#" + id), on !== null);
  if(on !== null) $("#ns2Wake").value = on;
}

// ---- backup ----
const hex = a => Array.from(a, b => b.toString(16).padStart(2, "0")).join("");
// the saved pairings (the caller holds the pipe); null when the puck did not answer
export async function sw2ReadAll(){
  const out = [];
  for(let k = 0; k < KINDS.length; k++){
    const p = await sw2Op([0x4E, EXPORT, k], 0xC1, 56, true);
    if(!p || p[0] !== k) return null;
    if(p[1]) out.push({ kind: k, rec: hex(p.slice(2, 56)) });
  }
  return out;
}
// back onto the same puck (the caller holds the pipe): [restored, refused]
export async function sw2Restore(list){
  let n = 0, no = 0;
  for(const { kind, rec } of list){
    if(!KINDS[kind] || !/^[0-9a-f]{108}$/i.test(rec || "")){ no++; continue; }
    const bytes = rec.match(/../g).map(h => parseInt(h, 16));
    await sw2Op([0x4F, kind, ...bytes], 0xC0, 26, true);
    const back = await sw2Op([0x4E, EXPORT, kind], 0xC1, 56, true);
    if(back && back[1] && hex(back.slice(2, 56)) === rec.toLowerCase()) n++; else no++;
  }
  return [n, no];
}

export function initSw2(){
  build();
  const w = $("#ns2Wake"); makeOnOff(w); w.onchange = () => setField(WAKE_FIELD, +w.value);
  $("#sw2WakeModes").textContent = [...WAKE_MODES].map(m => MODE_NAMES[m]).join(", ");
  $("#sw2Grip").onclick = () => act(GRIP, st ? st.live : 0);
  $("#sw2WakeNow").onclick = () => act(WAKE);
  document.addEventListener("advtab", tick);
  document.addEventListener("pagechange", tick);
  setInterval(tick, POLL_MS);
}
