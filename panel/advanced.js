import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $, log } from './util.js';
import { CAP2_HITCH, CAP2_JC2, readIn, send } from './protocol.js';
import { applyBlob, syncRfCard } from './status.js';
import { syncNav } from './nav.js';
import { makeOnOff } from './onoff.js';
import { JC2_GATE_FIELD, jc2SetSend } from './jc2set.js';
import { PSF, PS_GC, PS_JC2, PS_XBSX, fieldPsf, onProfset, pressModeOf, psCapable, psCtx, psCtxRec, psSet, psWriteField } from './profset.js';

// ---- Advanced page (firmware v31 with WB_CAP2 bit1; docs/PROTOCOL.md section 10.3) ----
// Settings that had firmware support but no panel control: grip-sense gyro gate, gyro dampening, the Lizard gyro
// mouse, hitch-aware channel moves, the keyboard host setting, the stick deadzones (fields 170..188, read back
// with op 0x45 -> 0xBC),
// analog pressure (fields 164..169), button binds + macros (/binds.bin, ops 0x3B/0x3D/0x3E), Joy-Con 2 pairing
// (ops 0x40/0x41, mode 14 only) and the hitch quality readout (ops 0x43/0x44).
//
// Every exchange here owns the bulk pipe for its whole request/reply sequence (S.fieldBusy pauses the status poll),
// and only accepts a reply whose FIRST byte is the expected marker: a frame for something else is skipped whole,
// never searched for the marker byte, so a payload byte can't pass for a frame header.

const CAP2_ADV = 0x02; // WB_CAP2 bit1: fields 170..184 + op 0x45 (CAP2_JC2 / CAP2_HITCH come from protocol.js)
// the binds tables: the four types, then Joy-Con 2 mode (binds version 4)
export const GATE_NAMES = ["Always on", "While either grip is touched", "While both grips are touched", "While the left grip is touched", "While the right grip is touched"];
const DAMP_GROUPS = [[0x01, "Triggers (past ~8%)"], [0x02, "Bumpers (LB / RB)"], [0x04, "Face buttons (A B X Y)"], [0x08, "Back paddles"], [0x10, "Stick clicks"], [0x20, "D-pad"], [0x40, "Trackpad clicks"]];
// RemapSource order (remap.h RS_*): the physical buttons a bind can sit on
const adv_SOURCES = ["A", "B", "X", "Y", "LB", "RB", "L3", "R3", "Select", "Start", "Steam", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "L4", "R4", "L5", "R5", "Quick Access", "Left pad click", "Right pad click", "L2 click", "R2 click"];
// output button names for combos and macro steps (triton.h TB_*). The four paddles are refused by the firmware:
// they feed the mode chord. The grip-touch bits are inputs only.
const TB = { A: 0x1, B: 0x2, X: 0x4, Y: 0x8, QAM: 0x10, R3: 0x20, SELECT: 0x40, RB: 0x200, DDOWN: 0x400, DRIGHT: 0x800, DLEFT: 0x1000, DUP: 0x2000, START: 0x4000, L3: 0x8000, STEAM: 0x10000, LB: 0x80000, RPADTOUCH: 0x200000, RPAD: 0x400000, R2: 0x800000, LPADTOUCH: 0x2000000, LPAD: 0x4000000, L2: 0x8000000, TOUCHPAD: 0x40000000, MUTE: 0x80000000 };
const PADDLES = 0x20000 | 0x40000 | 0x80 | 0x100;
const MOUSE_NAMES = ["", "Left button", "Right button", "Middle button", "Back button", "Forward button", "Wheel up (one notch)", "Wheel down (one notch)", "Wheel up (repeat while held)", "Wheel down (repeat while held)"];
const MODS = [[0x01, "LCtrl"], [0x02, "LShift"], [0x04, "LAlt"], [0x08, "LWin"], [0x10, "RCtrl"], [0x20, "RShift"], [0x40, "RAlt"], [0x80, "RWin"]];
const PRESS_TARGETS = [["Square", "Triangle", "Circle", "Cross", "L1", "R1", "D-pad up", "D-pad right", "D-pad down", "D-pad left"], ["A", "B", "X", "Y", "White", "Black"]];

// binds blob (binds.h): [0xB1][version][payload len u16 LE][payload][sum16 LE]. Version 4: rule[5][16] (the
// four types, then Joy-Con 2 mode) as {src0, src1 (0xFF = one button), type, arg, mask u32}; version 3 (older
// firmware): act[4][24] as {type, arg, mask u32}, one action per button. The same macro + pressure tail.
const ET_COUNT = 4, RS_COUNT = 24, MACROS = 8, STEPS = 16, RULES = 16, SRC_NONE = 0xFF;
const ACT_BYTES = 6, RULE_BYTES = 8, STEP_BYTES = 6, MACRO_BYTES = 2 + STEPS * STEP_BYTES;
const TAIL = MACROS * MACRO_BYTES + 2 * 3;
const BV = {3:{tables:ET_COUNT, payload:ET_COUNT * RS_COUNT * ACT_BYTES + TAIL}, 4:{tables:ET_COUNT + 1, payload:(ET_COUNT + 1) * RULES * RULE_BYTES + TAIL}, 5:{tables:ET_COUNT + 2, payload:(ET_COUNT + 2) * RULES * RULE_BYTES + TAIL},
  6:{tables:ET_COUNT + 3, payload:(ET_COUNT + 3) * RULES * RULE_BYTES + TAIL}};
const blobLen = v => 4 + BV[v].payload + 2;
const CHUNK = 96, MACRO_BASE = 128;

// {ver, rule[t][]: {src:[s0, s1], type, arg, mask} (used rules only), macro[m]: {count, step[]: {mask,ms}}, pressure[2][3]}
let binds = null;
let bindsType = 0;
let advVals = null;
// wake hotkey keys (HID usage, label): letters, digits, F1..F12, the usual specials
const WAKE_KEYS = [
  ...Array.from({ length: 26 }, (_, i) => [0x04 + i, String.fromCharCode(65 + i)]),
  ...Array.from({ length: 9 }, (_, i) => [0x1E + i, String(i + 1)]), [0x27, "0"],
  [0x28, "Enter"], [0x29, "Esc"], [0x2A, "Backspace"], [0x2B, "Tab"], [0x2C, "Space"],
  ...Array.from({ length: 12 }, (_, i) => [0x3A + i, "F" + (i + 1)]),
  [0x46, "Print Screen"], [0x49, "Insert"], [0x4A, "Home"], [0x4B, "Page Up"], [0x4C, "Delete"], [0x4D, "End"], [0x4E, "Page Down"],
  [0x66, "Power"],
];

const adv_sleep = ms => new Promise(r => setTimeout(r, ms));
const cap2 = () => S.cap2 | 0;
export const advCapable = () => !!(cap2() & CAP2_ADV);

// Run fn with the bulk pipe to ourselves: wait for the poll and any other owner to finish, then hold fieldBusy.
async function withPipe(fn) {
  if (!S.dev) { log("not connected", {level:"warn"}); return null; }
  for (let i = 0; i < 800 && (S.inflight || S.rfBusy || S.fieldBusy || S.lizardBusy || S.backupBusy || S.flightBusy || S.capturing); i++) await adv_sleep(5);
  if (S.fieldBusy) { log("the puck is busy, try again"); return null; }
  S.fieldBusy = true;
  try { return await fn(); }
  catch (e) { log("advanced: " + e.message, {level:"error"}); return null; }
  finally { S.fieldBusy = false; }
}
// One frame that starts with `marker`; other frames are skipped whole. Payload (header stripped) or null.
async function readExact(marker, minLen, timeoutMs = 1500) {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    const left = deadline - Date.now();
    if (left <= 0) return null;
    const d = await readIn(384, left);
    if (!d) return null;
    if (d.length < 2 || d[0] !== marker) continue;
    const len = (marker === 0xA5 && d.length > 2 && d[2] >= 31) ? 260 : d[1];
    if (d.length < 2 + len) continue;
    const p = d.slice(2, 2 + len);
    if (p.length >= minLen) return p;
  }
}
async function fieldRaw(f, v) {
  if (!(await send([0x02, f, v & 0xff]))) return false;
  const p = await readExact(0xA5, 12);
  if (p) applyBlob(p);
  return true;
}
async function readAdvRaw() {
  if (!(await send([0x45]))) return null;
  const p = await readExact(0xBC, 16);
  if (!p || p[0] !== 1) return null;
  // bytes 16/17 (wake hotkey) arrived with mode 16; older firmware sends a 16-byte frame
  const wake = p.length >= 18 ? { mod: p[16], key: p[17] } : null;
  // bytes 18/19: left / right stick deadzone % (fields 187/188); absent on older firmware
  const stickDz = p.length >= 20 ? [p[18], p[19]] : null;
  // bytes 20/21: left / right outer stick deadzone % (fields 232/233)
  const stickDzOuter = p.length >= 22 ? [p[20], p[21]] : null;
  return { gate: [...p.slice(1, 5)], dampBtns: p[5], dampPct: p[6], dampHold: p[7], lzFlags: p[8], lzDots: p[9], lzSens: p[10], lzMix: p[11], lzDz: p[12], lzPrec: p[13], hitch: p[14], host: p[15], wake, stickDz, stickDzOuter };
}

// ---- settings (fields 170..186) ----
async function setAdv(f, v) {
  // on firmware with per-profile settings these are the shown profile's (profset.js)
  if (psCapable() && fieldPsf(f)) { await psWriteField(f, v); return; }
  const r = await withPipe(async () => { await fieldRaw(f, v); return readAdvRaw(); });
  if (r) { advVals = r; renderAdv(); }
  else log("advanced setting: no readback from the puck", {level:"warn"});
}
export async function advLoad() {
  if (!advCapable()) return;
  const r = await withPipe(readAdvRaw);
  if (r) { advVals = r; renderAdv(); }
}
function opt(sel, items) { sel.innerHTML = ""; items.forEach((t, i) => { const o = document.createElement("option"); o.value = i; o.textContent = t; sel.appendChild(o); }); }
function setVal(el, v) { if (document.activeElement !== el) el.value = v; }
// the values the cards show: the puck-wide ones (0xBC), with the shown profile's record over them where it has one
function advView() {
  const r = psCapable() ? psCtxRec() : null;
  if (!r) return advVals;
  const c = psCtx(), base = advVals || { gate: [0, 0, 0, 0], hitch: 0, host: 0, wake: null };
  const gate = base.gate.slice(); if (c.kind < ET_COUNT) gate[c.kind] = r[PSF.GATE];
  return { ...base, gate, dampBtns: r[PSF.DAMP_BTNS], dampPct: r[PSF.DAMP_PCT], dampHold: r[PSF.DAMP_HOLD],
    lzFlags: r[PSF.LZ_FLAGS], lzDots: r[PSF.LZ_DOTS], lzSens: r[PSF.LZ_SENS], lzMix: r[PSF.LZ_MIX], lzDz: r[PSF.LZ_DZ], lzPrec: r[PSF.LZ_PREC],
    stickDz: [r[PSF.DZ_L], r[PSF.DZ_R]], stickDzOuter: [r[PSF.DZO_L], r[PSF.DZO_R]], jc2Gate: r[PSF.GATE] };
}
function renderAdv() {
  const a = advView(); if (!a) return;
  // one profile page shows one gate: its own type's (Joy-Con 2's has its own row)
  const per = psCapable(), k = psCtx().kind;
  for (let et = 0; et < ET_COUNT; et++) $("#advGate" + et).closest(".row").classList.toggle("kind-off", et !== k);
  $("#advGateJc2").closest(".row").classList.toggle("kind-off", k !== PS_JC2);
  if (per && k === PS_JC2) setVal($("#advGateJc2"), a.jc2Gate);
  const gx = $("#advGateXbsx");
  if (gx) {
    gx.closest(".row").classList.toggle("kind-off", k !== PS_XBSX);
    gx.closest(".row").classList.toggle("hide", k !== PS_XBSX);
    if (per && k === PS_XBSX) setVal(gx, a.jc2Gate);
  }
  for (let et = 0; et < ET_COUNT; et++) setVal($("#advGate" + et), a.gate[et]);
  for (const [bit] of DAMP_GROUPS) $("#advDamp" + bit).checked = !!(a.dampBtns & bit);
  setVal($("#advDampPct"), a.dampPct); $("#advDampPctV").textContent = a.dampPct + "%";
  setVal($("#advDampHold"), a.dampHold); $("#advDampHoldV").textContent = (a.dampHold * 10) + " ms";
  setVal($("#advLzStyle"), a.lzFlags & 3);
  $("#advLzInvX").checked = !!(a.lzFlags & 4); $("#advLzInvY").checked = !!(a.lzFlags & 8);
  setVal($("#advLzDots"), a.lzDots); $("#advLzDotsV").textContent = (a.lzDots * 100) + "";
  setVal($("#advLzSens"), a.lzSens); $("#advLzSensV").textContent = (a.lzSens / 10).toFixed(1) + "x";
  setVal($("#advLzMix"), a.lzMix); $("#advLzMixV").textContent = (a.lzMix - 100 > 0 ? "+" : "") + (a.lzMix - 100) + "%";
  setVal($("#advLzDz"), a.lzDz); $("#advLzDzV").textContent = (a.lzDz / 10).toFixed(1) + "°/s";
  setVal($("#advLzPrec"), a.lzPrec); $("#advLzPrecV").textContent = a.lzPrec ? (a.lzPrec / 10).toFixed(1) + "°/s" : "off";
  setVal($("#advHitch"), a.hitch);
  setVal($("#advHost"), a.host);
  $("#advStickCard").classList.toggle("hide", !a.stickDz);
  if (a.stickDz) for (const i of [0, 1]) { setVal($("#advStickDz" + i), a.stickDz[i]); $("#advStickDz" + i + "V").textContent = a.stickDz[i] + "%"; }
  // outer rows only where the firmware has them
  for (const i of [0, 1]) $("#advStickDzO" + i).closest(".row").classList.toggle("hide", !a.stickDzOuter);
  $("#advStickOuterNote").classList.toggle("hide", !a.stickDzOuter);
  if (a.stickDzOuter) for (const i of [0, 1]) { setVal($("#advStickDzO" + i), a.stickDzOuter[i]); $("#advStickDzO" + i + "V").textContent = a.stickDzOuter[i] + "%"; }
  $("#advWakeCard").classList.toggle("hide", !a.wake);
  if (a.wake) {
    for (const [bit] of MODS) $("#advWakeMod" + bit).checked = !!(a.wake.mod & bit);
    const sel = $("#advWakeKey");
    if (!WAKE_KEYS.some(([u]) => u === a.wake.key) && !sel.querySelector('option[value="' + a.wake.key + '"]')) {
      const o = document.createElement("option"); o.value = a.wake.key; o.textContent = "HID 0x" + a.wake.key.toString(16).toUpperCase(); sel.appendChild(o);
    }
    setVal(sel, a.wake.key);
  }
}
function slider(id, f, fmt) {
  const el = $("#" + id);
  el.addEventListener("input", () => { $("#" + id + "V").textContent = fmt(+el.value); });
  el.addEventListener("change", () => setAdv(f, +el.value));
}

// ---- hitch quality readout (ops 0x43 / 0x44, frame 0xBB) ----
const u16 = (p, o) => p[o] | (p[o + 1] << 8);
const u32 = (p, o) => (p[o] | (p[o + 1] << 8) | (p[o + 2] << 16) | (p[o + 3] << 24)) >>> 0;
async function hitchRead() {
  const p = await withPipe(async () => { if (!(await send([0x43]))) return null; return readExact(0xBB, 198); });
  if (!p || p[0] !== 1) { $("#advHitchQ").textContent = "No quality frame from the puck."; return; }
  const fl = p[2], lines = [];
  lines.push(`Channel ${p[1]}  ·  automatic moves ${fl & 8 ? "ON" : "off"}${fl & 1 ? "  ·  judging the link" : ""}${fl & 2 ? "  ·  weak signal, holding" : ""}${fl & 4 ? "  ·  move in flight" : ""}`);
  lines.push(`Hitches in the last 20 s: ${p[4]}  ·  futile-move streak: ${p[3]}  ·  counting for ${u32(p, 5)} s`);
  for (let k = 0; k < 4; k++) {
    const o = 9 + k * 25; if (!(p[o] & 1)) continue;
    const dl = u16(p, o + 9);
    lines.push(`Controller ${k + 1}${p[o] & 2 ? "" : " (not connected)"}: last 60 s ${u16(p, o + 3)} stutters, ${u16(p, o + 5)} freezes, worst gap ${u16(p, o + 7)} ms, delivery ${dl === 0xFFFF ? "—" : (dl / 10).toFixed(1) + "%"}  ·  total ${u32(p, o + 11)} stutters / ${u32(p, o + 15)} freezes in ${u32(p, o + 19)} s connected`);
  }
  const n = p[109];
  for (let i = 0; i < n && i < 8; i++) {
    const o = 110 + i * 11, cause = p[o + 4];
    lines.push(`move ${u16(p, o)} s ago: ch ${p[o + 2]} → ${p[o + 3]} by ${(cause & 0x7f) === 1 ? "hitch policy" : "recovery/manual"}, ${cause & 0x80 ? "landed" : "rolled back"}`);
  }
  $("#advHitchQ").textContent = lines.join("\n");
}

// ---- Joy-Con 2 (ops 0x40 / 0x41, mode 14 only) ----
async function jc2Status() {
  const p = await withPipe(async () => { if (!(await send([0x41]))) return null; return readExact(0xBA, 9); });
  if (!p) { $("#advJc2State").textContent = "No status (Bluetooth not started yet: press Pair first)."; return; }
  const side = (i, n) => `${n}: ${p[1 + i] ? "connected" : "not connected"}${p[3 + i] ? ", encrypted" : ""}${p[5 + i] ? ", bonded" : ""}${p[7 + i] ? `, interval ${(p[7 + i] * 1.25).toFixed(2)} ms` : ""}`;
  $("#advJc2State").textContent = side(0, "Left") + "\n" + side(1, "Right");
}
async function jc2Cmd(cmd) {
  await withPipe(async () => { await send([0x40, cmd]); const b = await readExact(0xA5, 12); if (b) applyBlob(b); return true; });
}

// ---- binds blob ----
function emptyBinds(ver) {
  return {
    ver,
    rule: Array.from({ length: BV[ver].tables }, () => []),
    macro: Array.from({ length: MACROS }, () => ({ count: 0, step: Array.from({ length: STEPS }, () => ({ mask: 0, ms: 0 })) })),
    pressure: [[0, 0, 0], [0, 0, 0]],
  };
}
function parseBinds(b) {
  const ver = b[1];
  if (b[0] !== 0xB1 || !BV[ver] || b.length < blobLen(ver) || u16(b, 2) !== BV[ver].payload) return null;
  b = b.slice(0, blobLen(ver));
  const P = BV[ver].payload;
  let s = 0; for (let i = 4; i < 4 + P; i++) s = (s + b[i]) & 0xffff;
  if (s !== u16(b, 4 + P)) return null;
  const c = emptyBinds(ver); let o = 4;
  if (ver === 3) {
    // one action per button: each bound one is a one-button bind
    for (let e = 0; e < ET_COUNT; e++) for (let k = 0; k < RS_COUNT; k++) { if (b[o]) c.rule[e].push({ src: [k, SRC_NONE], type: b[o], arg: b[o + 1], mask: u32(b, o + 2) }); o += ACT_BYTES; }
  } else {
    for (let e = 0; e < BV[ver].tables; e++) for (let k = 0; k < RULES; k++) { if (b[o + 2]) c.rule[e].push({ src: [b[o], b[o + 1]], type: b[o + 2], arg: b[o + 3], mask: u32(b, o + 4) }); o += RULE_BYTES; }
  }
  for (let m = 0; m < MACROS; m++) {
    c.macro[m].count = b[o + 1]; o += 2;
    for (let k = 0; k < STEPS; k++) { c.macro[m].step[k] = { mask: u32(b, o), ms: u16(b, o + 4) }; o += STEP_BYTES; }
  }
  for (let m = 0; m < 2; m++) for (let k = 0; k < 3; k++) c.pressure[m][k] = b[o++];
  return c;
}
function buildBinds(c) {
  const ver = c.ver, P = BV[ver].payload, b = new Uint8Array(blobLen(ver)); b[0] = 0xB1; b[1] = ver; b[2] = P & 0xff; b[3] = P >> 8;
  let o = 4;
  const p32 = v => { b[o++] = v & 0xff; b[o++] = (v >>> 8) & 0xff; b[o++] = (v >>> 16) & 0xff; b[o++] = (v >>> 24) & 0xff; };
  if (ver === 3) {
    for (let e = 0; e < ET_COUNT; e++) for (let k = 0; k < RS_COUNT; k++) {
      const a = c.rule[e].find(r => r.src[0] === k && r.src[1] === SRC_NONE) || { type: 0, arg: 0, mask: 0 };
      b[o++] = a.type; b[o++] = a.arg; p32(a.mask >>> 0);
    }
  } else {
    for (let e = 0; e < BV[ver].tables; e++) for (let k = 0; k < RULES; k++) {
      const r = c.rule[e][k];
      if (!r) { b[o++] = SRC_NONE; b[o++] = SRC_NONE; o += 6; continue; }
      // a pair is stored with the lower button first (the firmware refuses it otherwise)
      const [s0, s1] = r.src[1] !== SRC_NONE && r.src[1] < r.src[0] ? [r.src[1], r.src[0]] : r.src;
      b[o++] = s0; b[o++] = s1; b[o++] = r.type; b[o++] = r.arg; p32(r.mask >>> 0);
    }
  }
  for (let m = 0; m < MACROS; m++) {
    b[o++] = 0; b[o++] = c.macro[m].count;
    for (let k = 0; k < STEPS; k++) { const st = c.macro[m].step[k]; p32(st.mask >>> 0); b[o++] = st.ms & 0xff; b[o++] = st.ms >> 8; }
  }
  for (let m = 0; m < 2; m++) for (let k = 0; k < 3; k++) b[o++] = c.pressure[m][k];
  let s = 0; for (let i = 4; i < 4 + P; i++) s = (s + b[i]) & 0xffff;
  b[o++] = s & 0xff; b[o++] = s >> 8;
  return b;
}
// firmware with per-profile binds: point the chunk ops at the shown profile's (op 0x4A -> 0xB3 ack)
async function bindsSelectRaw() {
  if (!psCapable()) return true;
  if (!(await send([0x4A, psCtx().prof]))) return false;
  const a = await readExact(0xB3, 3);
  return !!(a && a[0] === 0x4A && a[1]);
}
const bindsCtxKey = () => psCapable() ? psCtx().kind + "/" + psCtx().prof : "";
let bindsKey = "";
// the binds table of the shown kind: a controller type, Joy-Con 2 (table 4), Xbox Series X (table 5 on v5) or
// GameCube (table 6 on v6)
const bindsTableOf = kind => kind < ET_COUNT ? kind : kind === PS_JC2 ? ET_COUNT : kind === PS_XBSX ? (binds && binds.ver >= 5 ? ET_COUNT + 1 : 0) :
  kind === PS_GC ? ET_COUNT + 2 : -1;
async function bindsReadRaw() {
  if (!(await bindsSelectRaw())) return null;
  // chunk 0 carries the version, and with it the length
  let blob = null, len = 0, chunks = 1;
  for (let i = 0; i < chunks; i++) {
    if (!(await send([0x3B, i]))) return null;
    const p = await readExact(0xB2, 2);
    if (!p || p[0] !== i) return null;
    if (i === 0) {
      const ver = p[3];
      if (!BV[ver] || p[1] !== Math.ceil(blobLen(ver) / CHUNK)) return null;
      len = blobLen(ver); chunks = p[1]; blob = new Uint8Array(len);
    } else if (p[1] !== chunks) return null;
    blob.set(p.slice(2, 2 + Math.min(CHUNK, len - i * CHUNK)), i * CHUNK);
  }
  return parseBinds(blob);
}
async function bindsLoad() {
  const c = await withPipe(bindsReadRaw);
  if (!c) { $("#advBindsState").textContent = "Couldn't read the binds from the puck."; return false; }
  binds = c; bindsKey = bindsCtxKey();
  { const t = bindsTableOf(psCtx().kind); if (t >= 0) bindsType = t; }
  renderBinds(); renderPressure();
  $("#advBindsState").textContent = psCapable() ? "Loaded profile " + (psCtx().prof + 1) + " from the puck." : "Loaded from the puck.";
  return true;
}
async function bindsWrite() {
  if (!binds) return;
  const err = collectBinds();
  if (err) { $("#advBindsState").textContent = err; return; }
  const blob = buildBinds(binds), chunks = Math.ceil(blob.length / CHUNK);
  const ok = await withPipe(async () => {
    for (let i = 0; i < chunks; i++) {
      const part = blob.slice(i * CHUNK, Math.min(blob.length, (i + 1) * CHUNK));
      if (!(await send([0x3D, i, part.length, ...part]))) return false;
      const a = await readExact(0xB3, 3);
      if (!a || a[0] !== 0x3D || !a[1]) return false;
    }
    if (!(await send([0x3E]))) return false;
    const a = await readExact(0xB3, 3);
    if (!a || a[0] !== 0x3E || !a[1]) return false;
    const st = await readExact(0xA5, 12, 600); if (st) applyBlob(st);
    // read back what the puck now holds
    const c = await bindsReadRaw(); if (c) binds = c;
    return true;
  });
  renderBinds(); renderPressure();
  $("#advBindsState").textContent = ok ? (psCapable() ? "Saved to profile " + (psCtx().prof + 1) + " and read back." : "Saved to the puck (/binds.bin) and read back.") : "The puck refused the binds (nothing changed). Check the values and try again.";
  log(ok ? "binds saved" : "binds save refused");
}

// "A+LB" <-> TB mask
function maskToText(m) { return Object.entries(TB).filter(([, b]) => (m >>> 0) & b).map(([n]) => n).join("+"); }
function textToMask(t) {
  let m = 0;
  for (const raw of t.split("+").map(x => x.trim().toUpperCase()).filter(Boolean)) {
    if (["L4", "R4", "L5", "R5"].includes(raw)) return PADDLES; // refused by the caller, with its own message
    if (!(raw in TB)) return null;
    m = (m | TB[raw]) >>> 0;
  }
  return m;
}
const KEY_NAMES = (() => {
  const n = {};
  for (let i = 0; i < 26; i++) n[0x04 + i] = String.fromCharCode(65 + i);
  for (let i = 1; i <= 9; i++) n[0x1D + i] = "" + i;
  n[0x27] = "0";
  Object.assign(n, { 0x28: "Enter", 0x29: "Esc", 0x2A: "Backspace", 0x2B: "Tab", 0x2C: "Space", 0x2D: "- _", 0x2E: "= +", 0x2F: "[ {", 0x30: "] }", 0x31: "\\ |", 0x33: "; :", 0x34: "' \"", 0x35: "` ~", 0x36: ", <", 0x37: ". >", 0x38: "/ ?", 0x39: "Caps Lock",
    0x46: "Print Screen", 0x47: "Scroll Lock", 0x48: "Pause", 0x49: "Insert", 0x4A: "Home", 0x4B: "Page Up", 0x4C: "Delete", 0x4D: "End", 0x4E: "Page Down", 0x4F: "Right", 0x50: "Left", 0x51: "Down", 0x52: "Up", 0x53: "Num Lock",
    0x54: "Keypad /", 0x55: "Keypad *", 0x56: "Keypad -", 0x57: "Keypad +", 0x58: "Keypad Enter", 0x63: "Keypad .", 0x65: "Menu",
    0xE0: "Left Ctrl", 0xE1: "Left Shift", 0xE2: "Left Alt", 0xE3: "Left Win", 0xE4: "Right Ctrl", 0xE5: "Right Shift", 0xE6: "Right Alt", 0xE7: "Right Win" });
  for (let i = 0; i < 12; i++) n[0x3A + i] = "F" + (i + 1);
  for (let i = 0; i < 12; i++) n[0x68 + i] = "F" + (i + 13);
  for (let i = 1; i <= 9; i++) n[0x58 + i] = "Keypad " + i;
  n[0x62] = "Keypad 0";
  return n;
})();

// The editor shows the binds of the profile page's controller type; there is no picker of its own. Firmware
// without per-profile settings keeps one table per type, so moving to another type's page switches the table
// here (the edits on screen are kept in `binds` until Save).
function bindsFollowKind() {
  const t = bindsTableOf(psCtx().kind);
  if (t < 0 || t === bindsType) return;
  if (binds) { const e = collectBinds(); if (e) { $("#advBindsState").textContent = e; return; } }
  bindsType = t; renderBinds();
}
const ACT_TYPES = ["Button combo", "Macro", "Keyboard key", "Mouse"]; // BA_COMBO..BA_MOUSE (1..4)
function sourceSelect(cls, v, none) {
  const s = document.createElement("select"); s.className = cls;
  if (none) { const o = document.createElement("option"); o.value = SRC_NONE; o.textContent = "—"; s.appendChild(o); }
  adv_SOURCES.forEach((n, i) => { const o = document.createElement("option"); o.value = i; o.textContent = n; s.appendChild(o); });
  s.value = v; return s;
}
// one bind: a button, or two held together, and what it does
function bindRow(a) {
  const row = document.createElement("div"); row.className = "row adv-bind";
  const s0 = sourceSelect("bs0", a.src[0], false), plus = document.createElement("span"); plus.className = "bplus"; plus.textContent = "+";
  const s1 = sourceSelect("bs1", a.src[1], true);
  // firmware with binds version 3 binds one button only
  s1.disabled = binds.ver < 4; s1.title = s1.disabled ? "This puck's firmware binds one button at a time — update it for two." : "A second button held together with the first (— for one button)";
  const type = document.createElement("select"); type.className = "bt";
  ACT_TYPES.forEach((n, i) => { const o = document.createElement("option"); o.value = i + 1; o.textContent = n; type.appendChild(o); });
  type.value = a.type || 1;
  const arg = document.createElement("span"); arg.className = "barg";
  const del = document.createElement("button"); del.className = "bdel"; del.textContent = "✕"; del.title = "Remove this bind";
  del.onclick = () => row.remove();
  row.append(s0, plus, s1, type, arg, del);
  const draw = () => {
    arg.innerHTML = "";
    const t = +type.value;
    if (t === 1) { const i = document.createElement("input"); i.className = "bmask"; i.placeholder = "e.g. A+LB"; i.value = a.type === 1 ? maskToText(a.mask) : ""; arg.appendChild(i); }
    else if (t === 2) { const m = document.createElement("select"); m.className = "bmac"; opt(m, Array.from({ length: MACROS }, (_, i) => "Macro " + (i + 1))); m.value = a.type === 2 ? a.arg - MACRO_BASE : 0; arg.appendChild(m); }
    else if (t === 3) {
      const k = document.createElement("select"); k.className = "bkey";
      for (let u = 0x04; u <= 0xE7; u++) { const o = document.createElement("option"); o.value = u; o.textContent = KEY_NAMES[u] || ("Usage 0x" + u.toString(16).toUpperCase()); k.appendChild(o); }
      k.value = a.type === 3 ? a.arg : 0x04; arg.appendChild(k);
      for (const [bit, n] of MODS) { const l = document.createElement("label"); l.className = "bmod"; const c = document.createElement("input"); c.type = "checkbox"; c.dataset.bit = bit; c.checked = a.type === 3 && !!(a.mask & bit); l.append(c, " " + n); arg.appendChild(l); }
    } else if (t === 4) { const m = document.createElement("select"); m.className = "bmouse"; opt(m, MOUSE_NAMES); m.remove(0); m.value = a.type === 4 ? a.arg : 1; arg.appendChild(m); }
  };
  type.onchange = draw; draw();
  return row;
}
function renderBinds() {
  const box = $("#advBindsRows"); box.innerHTML = "";
  $("#advBindsAdd").disabled = !binds;
  if (!binds) return;
  // Joy-Con 2 mode has its own table on firmware with binds version 4
  if (bindsType >= BV[binds.ver].tables) {
    $("#advBindsAdd").disabled = true;
    $("#advBindsState").textContent = "This puck's firmware keeps no binds for this controller. Update it to add them.";
  } else for (const a of binds.rule[bindsType]) box.appendChild(bindRow(a));
  bindsEmptyNote();
  binds.macro.forEach((m, i) => {
    const ta = $("#advMacro" + i);
    ta.value = m.step.slice(0, m.count).map(st => (st.mask ? maskToText(st.mask) : "pause") + " " + st.ms).join("\n");
  });
}
function bindsEmptyNote() {
  $("#advBindsNone").classList.toggle("hide", !!document.querySelector("#advBindsRows .adv-bind"));
}
function bindsAdd() {
  if (!binds) return;
  if (document.querySelectorAll("#advBindsRows .adv-bind").length >= RULES) { $("#advBindsState").textContent = `At most ${RULES} binds per controller type.`; return; }
  $("#advBindsRows").appendChild(bindRow({ src: [0, SRC_NONE], type: 1, arg: 0, mask: 0 }));
  bindsEmptyNote();
}
// read the editors back into `binds` (the shown type + all macros); returns an error string or ""
function collectBinds() {
  const rules = [], seen = new Set();
  for (const row of document.querySelectorAll("#advBindsRows .adv-bind")) {
    const s0 = +row.querySelector(".bs0").value, s1 = +row.querySelector(".bs1").value, t = +row.querySelector(".bt").value;
    const name = adv_SOURCES[s0] + (s1 !== SRC_NONE ? " + " + adv_SOURCES[s1] : "");
    if (s1 === s0) return `${name}: pick two different buttons, or — for one`;
    const key = s1 === SRC_NONE ? "" + s0 : Math.min(s0, s1) + "+" + Math.max(s0, s1);
    if (seen.has(key)) return `${name} is bound twice`;
    seen.add(key);
    const src = [s0, s1];
    if (t === 1) {
      const m = textToMask(row.querySelector(".bmask").value);
      if (m === null || !m) return `${name}: write the combo as button names joined with +, from: ${Object.keys(TB).join(" ")}`;
      if (m & PADDLES) return `${name}: the back paddles can't be part of a combo`;
      rules.push({ src, type: 1, arg: 0, mask: m });
    } else if (t === 2) rules.push({ src, type: 2, arg: MACRO_BASE + +row.querySelector(".bmac").value, mask: 0 });
    else if (t === 3) {
      let mods = 0; for (const c of row.querySelectorAll(".bmod input")) if (c.checked) mods |= +c.dataset.bit;
      rules.push({ src, type: 3, arg: +row.querySelector(".bkey").value, mask: mods });
    } else if (t === 4) rules.push({ src, type: 4, arg: +row.querySelector(".bmouse").value, mask: 0 });
  }
  if (rules.length > RULES) return `At most ${RULES} binds per controller type.`;
  binds.rule[bindsType] = rules;
  for (let i = 0; i < MACROS; i++) {
    const lines = $("#advMacro" + i).value.split("\n").map(l => l.trim()).filter(Boolean);
    if (lines.length > STEPS) return `Macro ${i + 1}: at most ${STEPS} steps`;
    const steps = [];
    for (const l of lines) {
      const mm = l.match(/^(.+?)\s+(\d+)$/);
      if (!mm) return `Macro ${i + 1}: each line is "buttons ms", e.g. "A+B 80" or "pause 120"`;
      const ms = +mm[2]; if (ms < 1 || ms > 65535) return `Macro ${i + 1}: step length is 1..65535 ms`;
      const m = mm[1].toLowerCase() === "pause" ? 0 : textToMask(mm[1]);
      if (m === null) return `Macro ${i + 1}: unknown button in "${l}"`;
      if (m & PADDLES) return `Macro ${i + 1}: the back paddles can't be pressed by a macro`;
      steps.push({ mask: m, ms });
    }
    binds.macro[i].count = steps.length;
    for (let k = 0; k < STEPS; k++) binds.macro[i].step[k] = steps[k] || { mask: 0, ms: 0 };
  }
  return "";
}

// ---- pressure (fields 164..169; the values live in /binds.bin, so the readback is the binds blob tail) ----
// firmware with WB_CAP2 bit5 can take the pressure from the trackpads (source 2), cut by an X into the D-pad
// (left pad) and the face buttons (right pad); the target then does not apply
const pressPadsCapable = () => !!(S.cap2 & 0x20);
function renderPressure() {
  for (let m = 0; m < 2; m++) {
    const src = $("#advPress" + m + "src"), pads = src.querySelector('option[value="2"]');
    if (pads) pads.hidden = pads.disabled = !pressPadsCapable();
  }
  // per profile: the shown type's mode only (Xbox: Original Xbox, DS4: PS3), from its record
  const r = psCapable() ? psCtxRec() : null, pm = pressModeOf(psCtx().kind);
  const cols = document.querySelectorAll("#advPressCard .adv-press > div");
  cols.forEach((col, m) => col.classList.toggle("kind-off", !!r && m !== pm));
  const vals = r ? [0, 1].map(m => m === pm ? [r[PSF.PRESS_ON], r[PSF.PRESS_SRC], r[PSF.PRESS_TGT]] : null) : binds ? binds.pressure : null;
  if (!vals) return;
  for (let m = 0; m < 2; m++) {
    if (!vals[m]) continue;
    setVal($("#advPress" + m + "on"), vals[m][0]);
    setVal($("#advPress" + m + "src"), vals[m][1]);
    setVal($("#advPress" + m + "tgt"), vals[m][2]);
    $("#advPress" + m + "tgt").closest(".row").classList.toggle("hide", vals[m][1] === 2);
  }
}
async function setPressure(m, k, v) {
  if (psCapable()) { const c = psCtx(); if (pressModeOf(c.kind) === m) await psSet(c.kind, c.prof, PSF.PRESS_ON + k, v); return; }
  const c = await withPipe(async () => { await fieldRaw(164 + m * 3 + k, v); return bindsReadRaw(); });
  if (c) {
    // keep unsaved bind edits: only the pressure tail comes from the puck
    if (binds) binds.pressure = c.pressure; else binds = c;
    renderPressure();
  }
}

// ---- visibility: called from applyBlob after every status blob ----
let lastCap2 = -1, lastDev = null, showing = false;
export function advApplyCaps() {
  const c2 = cap2();
  if (S.dev !== lastDev) { lastDev = S.dev; lastCap2 = -1; }
  const adv = !!(c2 & CAP2_ADV);
  for (const id of ["advGyroCard", "advLzCard", "advHostCard", "advPressCard", "advBindsCard"]) $("#" + id).classList.toggle("hide", !adv);
  $("#advHitchCard").classList.toggle("hide", !(c2 & (CAP2_ADV | CAP2_HITCH)));
  $("#advHitchSet").classList.toggle("hide", !adv);
  syncRfCard();
  $("#advJc2Card").classList.toggle("hide", !(c2 & CAP2_JC2));
  $("#advOld").classList.toggle("hide", adv || !S.dev);
  if (c2 !== lastCap2) { lastCap2 = c2; advVals = null; binds = null; }
  // the page was opened from the URL (no nav click): load once the puck has said what it supports
  const shown = ["pgAdv", "pgMap"].some(id => $("#" + id) && !$("#" + id).classList.contains("hide"));
  if (adv && shown && (!advVals || !binds)) setTimeout(advOnShow, 0);
}
// first visit of the page on this connection: read everything once
export async function advOnShow() {
  if (!advCapable() || showing) return;
  showing = true;
  try {
    if (!advVals) await advLoad();
    if (!binds) await bindsLoad();
  } finally { showing = false; }
}

export function initAdvanced() {
  for (let et = 0; et < ET_COUNT; et++) { const s = $("#advGate" + et); opt(s, GATE_NAMES); s.onchange = () => setAdv(170 + et, +s.value); }
  // Joy-Con 2 mode's is one of its own settings (jc2set.js), shown on firmware that has them
  { const s = $("#advGateJc2"); opt(s, GATE_NAMES); s.onchange = () => psCapable() ? psSet(PS_JC2, psCtx().prof, PSF.GATE, +s.value) : jc2SetSend(JC2_GATE_FIELD, +s.value); }
  { const s = $("#advGateXbsx"); if (s) { opt(s, GATE_NAMES); s.onchange = () => psSet(PS_XBSX, psCtx().prof, PSF.GATE, +s.value); } }
  const dg = $("#advDampGroups");
  for (const [bit, n] of DAMP_GROUPS) {
    const l = document.createElement("label"); const c = document.createElement("input"); c.type = "checkbox"; c.id = "advDamp" + bit;
    c.onchange = () => { let m = 0; for (const [b] of DAMP_GROUPS) if ($("#advDamp" + b).checked) m |= b; setAdv(174, m); };
    l.append(c, " " + n); dg.appendChild(l);
  }
  slider("advDampPct", 175, v => v + "%");
  slider("advDampHold", 176, v => (v * 10) + " ms");
  opt($("#advLzStyle"), ["Yaw (turn the controller flat)", "Roll (lean left / right)", "Player space (yaw around real-world vertical)"]);
  const lzFlags = () => (+$("#advLzStyle").value) | ($("#advLzInvX").checked ? 4 : 0) | ($("#advLzInvY").checked ? 8 : 0);
  for (const id of ["advLzStyle", "advLzInvX", "advLzInvY"]) $("#" + id).onchange = () => setAdv(177, lzFlags());
  slider("advStickDz0", 187, v => v + "%");
  slider("advStickDz1", 188, v => v + "%");
  slider("advStickDzO0", 232, v => v + "%");
  slider("advStickDzO1", 233, v => v + "%");
  slider("advLzDots", 178, v => (v * 100) + "");
  slider("advLzSens", 179, v => (v / 10).toFixed(1) + "x");
  slider("advLzMix", 180, v => (v - 100 > 0 ? "+" : "") + (v - 100) + "%");
  slider("advLzDz", 181, v => (v / 10).toFixed(1) + "°/s");
  slider("advLzPrec", 182, v => v ? (v / 10).toFixed(1) + "°/s" : "off");
  opt($("#advHitch"), ["Off", "On"]);
  makeOnOff($("#advHitch"));
  $("#advHitch").onchange = () => setAdv(183, +$("#advHitch").value);
  $("#advHitchRead").onclick = hitchRead;
  $("#advHitchReset").onclick = async () => { await withPipe(async () => { await send([0x44]); const b = await readExact(0xA5, 12); if (b) applyBlob(b); return true; }); await hitchRead(); };
  opt($("#advHost"), ["Auto-detect", "Always PC", "Always console"]);
  $("#advHost").onchange = () => setAdv(184, +$("#advHost").value);
  const wm = $("#advWakeMods");
  for (const [bit, n] of MODS) {
    const l = document.createElement("label"); const c = document.createElement("input"); c.type = "checkbox"; c.id = "advWakeMod" + bit;
    c.onchange = () => { let m = 0; for (const [b] of MODS) if ($("#advWakeMod" + b).checked) m |= b; setAdv(185, m); };
    l.append(c, " " + n); wm.appendChild(l);
  }
  const wk = $("#advWakeKey");
  for (const [u, n] of WAKE_KEYS) { const o = document.createElement("option"); o.value = u; o.textContent = n; wk.appendChild(o); }
  wk.onchange = () => setAdv(186, +wk.value);
  $("#advJc2Pair").onclick = () => { if (confirm(i18nDialog("Start a fresh Joy-Con 2 pairing?\n\nThis clears the stored Joy-Con 2 bonds. Put both Joy-Con 2 in pairing mode (hold the sync button) after pressing OK."))) jc2Cmd(1); };
  $("#advJc2Grip").onclick = () => jc2Cmd(2);
  $("#advJc2Read").onclick = jc2Status;
  for (let m = 0; m < 2; m++) {
    opt($("#advPress" + m + "on"), ["Off", "On"]);
    makeOnOff($("#advPress" + m + "on"));
    opt($("#advPress" + m + "src"), ["Left trigger", "Right trigger", "Trackpads"]);
    opt($("#advPress" + m + "tgt"), PRESS_TARGETS[m]);
    [["on", 0], ["src", 1], ["tgt", 2]].forEach(([k, i]) => { const s = $("#advPress" + m + k); s.onchange = () => setPressure(m, i, +s.value); });
  }
  $("#advBindsAdd").onclick = bindsAdd;
  const mb = $("#advMacros");
  for (let i = 0; i < MACROS; i++) {
    const w = document.createElement("div"); w.className = "lz-f";
    const l = document.createElement("span"); l.textContent = "Macro " + (i + 1);
    const ta = document.createElement("textarea"); ta.id = "advMacro" + i; ta.rows = 4; ta.spellcheck = false; ta.placeholder = "A 60\npause 40\nA+B 80";
    w.append(l, ta); mb.appendChild(w);
  }
  $("#advBindsLoad").onclick = bindsLoad;
  $("#advBindsSave").onclick = bindsWrite;
  $("#advReload").onclick = async () => { advVals = null; binds = null; await advOnShow(); };
  $("#advTbNames").textContent = Object.keys(TB).join("  ");
  // the gyro, stick, Lizard gyro mouse, pressure and binds cards live on the Profiles page
  document.addEventListener("pagechange", ev => { if (ev.detail === "pgAdv" || ev.detail === "pgMap") advOnShow(); });
  onProfset(() => { renderAdv(); renderPressure(); });
  // another kind or profile shown: its binds are another file
  document.addEventListener("profctx", () => {
    renderAdv(); renderPressure();
    if (psCapable() && binds && bindsKey !== bindsCtxKey()) { binds = null; renderBinds(); if ($("#pgMap") && !$("#pgMap").classList.contains("hide")) bindsLoad(); }
    else if (!psCapable()) bindsFollowKind();
  });
  advApplyCaps();
  syncNav();
}
