import { S } from './state.js';
import { $ } from './util.js';
import { SNIFFER_ID, ToolLink, saveText } from './tooldev.js';

// ---- Advanced > RF Sniffer: the app of the sniffer board (tools/puck_sniffer) ----
// The board streams two frames: C1 DE = status (22 bytes), C0 DE = one captured packet.
const MAXROWS = 600, FRAMEBUF = 8000; // rows on screen / frames kept for the filters; the capture itself is not cut
const hex = b => Array.from(b, x => x.toString(16).padStart(2, "0")).join(" ");
const CONTROLS = ["snfCap", "snfClear", "snfJson", "snfTxt", "snfReacq", "snfSurvey", "snfForget", "snfLock", "snfSetCh", "snfSetSess"];

let link = null, capturing = false, surveying = false, gotData = false, rxBytes = 0;
let rec = [], all = [], seq = 0, nShown = 0, lastShown = 0, dirty = false;
let nPC = 0, nCP = 0, nBad = 0;
let acc = new Uint8Array(0);

function log(m){ const l = $("#snfLog"); l.textContent = (new Date().toLocaleTimeString() + "  " + m + "\n" + l.textContent).slice(0, 4000); }
const cmd = (...b) => link.send(...b);

function onState(on){
  $("#snfState").textContent = on ? "connected" : "disconnected"; $("#snfState").className = "pill " + (on ? "up" : "dn");
  $("#snfConnect").textContent = on ? "Reconnect" : "Connect sniffer";
  // what was captured stays downloadable after the board is gone
  for(const id of CONTROLS) $("#" + id).disabled = !on && !["snfClear", "snfJson", "snfTxt"].includes(id);
  acc = new Uint8Array(0);
  if(!on){ setCapturing(false); surveying = false; $("#snfSurvey").classList.remove("active"); return; }
  rxBytes = 0; gotData = false;
  const l = link.dev;
  setTimeout(() => { if(link.dev === l && !gotData) log("no data from the sniffer in 2 s: flash the current sniffer firmware"); }, 2000);
  requestAnimationFrame(tick);
}
function onData(u){
  if(!gotData){ gotData = true; log("receiving"); }
  rxBytes += u.length;
  const m = new Uint8Array(acc.length + u.length); m.set(acc); m.set(u, acc.length); acc = m;
  parse();
}
function onStatus(a){
  const ch = a[3], b = a.subarray(4, 8), advCh = a[12], drops = a[19] | (a[20] << 8);
  const camped = !!(a[21] & 0x80), bonds = (a[21] >> 4) & 7, chans = a[21] & 15, pfx = x => x.toString(16).padStart(2, "0");
  $("#snfAcq").textContent = a[2] === 1 ? (camped ? "Capturing (known controller)" : "Capturing (session locked)") : "Searching (channel 2)";
  $("#snfSess").textContent = `ch ${ch} ${hex(b)}/${pfx(a[8])} p${a[18]}`;
  $("#snfAdv").textContent = advCh ? `ch ${advCh} ${hex(a.subarray(13, 17))}/${pfx(a[17])}` : "—";
  $("#snfDrop").textContent = drops;
  $("#snfBond").textContent = bonds ? bonds + (camped ? ` (${chans} ch)` : "") : "—";
}
function parse(){
  let i = 0;
  while(i + 2 <= acc.length){
    if(acc[i] === 0xC1 && acc[i + 1] === 0xDE){
      if(i + 22 > acc.length) break;
      onStatus(acc.subarray(i, i + 22)); i += 22; continue;
    }
    if(acc[i] === 0xC0 && acc[i + 1] === 0xDE){
      if(i + 3 > acc.length) break;
      const n = acc[i + 2]; if(n > 98){ i++; continue; }
      if(i + 11 + n > acc.length) break;
      const t = acc[i + 3] | (acc[i + 4] << 8) | (acc[i + 5] << 16) | (acc[i + 6] * 16777216);
      onPacket(t, acc[i + 7], acc[i + 8] & 1, acc[i + 9], acc[i + 10], acc.slice(i + 11, i + 11 + n));
      i += 11 + n; continue;
    }
    i++;
  }
  acc = acc.slice(i);
}
// Runs per frame inside the USB read loop: a slow handler backs up the board's FIFO and it drops packets. So the raw
// bytes are kept, and hex strings and rows are made later, only for frames shown or saved.
function onPacket(us, ch, crc, rssi, pipe, raw){
  const op = raw.length > 2 ? raw[2] : 0, hi = op & 0xF0; // raw = [LENGTH, S1, payload...]
  const dir = hi === 0xE0 ? "P→C" : hi === 0xF0 ? "C→P" : "?";
  if(dir === "P→C") nPC++; else if(dir === "C→P") nCP++;
  if(!crc) nBad++;
  const e = { seq: ++seq, t_us: us, ms: us / 1000, ch, pipe, dir, op: op.toString(16).padStart(2, "0"), crc, rssi: -rssi, len: raw.length ? raw[0] : 0, bytes: raw };
  if(capturing) rec.push(e);
  all.push(e);
  if(all.length > FRAMEBUF * 2) all.splice(0, all.length - FRAMEBUF);
  dirty = true;
}
function withHex(e){ if(e.raw === undefined){ e.raw = hex(e.bytes); e.payload = hex(e.bytes.subarray(2)); } return e; }

const visible = () => $("#snfTbl").offsetParent !== null;
function counters(){
  $("#snfRx").textContent = rxBytes < 1024 ? rxBytes + " B" : (rxBytes / 1024).toFixed(1) + " KB";
  $("#snfPC").textContent = nPC; $("#snfCP").textContent = nCP; $("#snfBad").textContent = nBad;
  $("#snfRec").textContent = rec.length; $("#snfShown").textContent = nShown;
}
// new rows once per screen refresh, and only while the tab is on screen
function tick(){
  if(dirty && visible()){
    dirty = false;
    let i = all.length - 1; const fresh = [];
    while(i >= 0 && all[i].seq > lastShown && fresh.length < MAXROWS) fresh.push(all[i--]);
    const box = $("#snfTbl"), follow = box.scrollTop + box.clientHeight >= box.scrollHeight - 40;
    for(const e of fresh.reverse()) if(passes(e)) addRow(e);
    if(all.length) lastShown = all[all.length - 1].seq;
    if(follow) box.scrollTop = box.scrollHeight;
    counters();
  }
  if(link.dev || dirty && visible()) requestAnimationFrame(tick);
}
function passes(e){
  // the bulk of the traffic: input reports (0x45 / 0x42) and bare polls
  if($("#snfHide").checked && ((e.dir === "C→P" && e.op === "f1" && (e.len === 49 || e.len === 57)) || (e.dir === "P→C" && e.op === "e3" && e.len <= 1))) return false;
  const d = $("#snfDir").value; if(d && e.dir !== d) return false;
  const op = $("#snfOp").value.trim().toLowerCase(); if(op && e.op !== op) return false;
  const lf = $("#snfLen").value;
  if((lf === "ne49" && e.len === 49) || (lf === "gt49" && e.len <= 49) || (lf === "gt1" && e.len <= 1)) return false;
  const h = $("#snfHex").value.toLowerCase().replace(/\s/g, "");
  return !h || withHex(e).payload.replace(/ /g, "").includes(h);
}
function addRow(e){
  withHex(e);
  const tr = document.createElement("tr"); tr.className = (e.dir === "P→C" ? "pc" : e.dir === "C→P" ? "cp" : "") + (e.crc ? "" : " bad");
  for(const v of [e.seq, e.ms.toFixed(1), e.dir, e.ch, e.pipe, e.op, e.crc ? "ok" : "BAD", e.rssi, e.len, e.payload]){ const td = document.createElement("td"); td.textContent = v; tr.appendChild(td); }
  const rows = $("#snfRows");
  rows.appendChild(tr); nShown++;
  while(rows.childElementCount > MAXROWS) rows.removeChild(rows.firstChild);
}
function refilter(){
  $("#snfRows").textContent = ""; nShown = 0;
  for(const e of all.slice(-MAXROWS)) if(passes(e)) addRow(e);
  lastShown = all.length ? all[all.length - 1].seq : 0;
  counters();
}
function setCapturing(on){
  capturing = on;
  $("#snfCap").textContent = on ? "End capture" : "Start capture"; $("#snfCap").classList.toggle("active", on);
}
function pinSession(){
  const v = $("#snfSess6").value.trim().split(/[\s,]+/).filter(Boolean);
  const b = v.slice(0, 5).map(x => parseInt(x, 16)), ch = v.length === 6 ? parseInt(v[5], /^0x/i.test(v[5]) ? 16 : 10) : NaN;
  if(v.length !== 6 || b.some(x => !(x >= 0 && x <= 255)) || !(ch >= 1 && ch <= 80)){ log("session: b0 b1 b2 b3 prefix (hex), then the channel 1..80"); return; }
  cmd(0x05, ...b, ch); log(`session ${v.slice(0, 4).join(" ")}/${v[4]} ch ${ch} pinned`);
}

export function initSniffer(){
  link = new ToolLink({ log, onData, onState });
  $("#snfConnect").onclick = () => link.connect([SNIFFER_ID], d => d === S.dev);
  $("#snfCap").onclick = async () => {
    setCapturing(!capturing);
    if(capturing){ rec = []; await cmd(0x01); log("capture started"); }
    else{ await cmd(0x02); log(`capture ended: ${rec.length} packets`); }
    counters();
  };
  $("#snfClear").onclick = () => { rec = []; all = []; seq = lastShown = nPC = nCP = nBad = 0; dirty = false; refilter(); };
  $("#snfReacq").onclick = () => { $("#snfCh").value = ""; cmd(0x03); log("searching again"); };
  $("#snfForget").onclick = () => { cmd(0x08); log("learned controllers forgotten"); };
  $("#snfSurvey").onclick = () => { surveying = !surveying; $("#snfSurvey").classList.toggle("active", surveying); cmd(0x06); log(surveying ? "survey on: every E1 beacon on channel 2" : "survey off"); };
  $("#snfLock").onclick = () => {
    const v = $("#snfIbex").value.trim().replace(/^0x/i, "");
    if(!/^[0-9a-f]{8}$/i.test(v)){ log("ibex_uuid: 8 hex digits, from pairtui"); return; }
    const u = parseInt(v, 16);
    cmd(0x07, u & 0xff, (u >> 8) & 0xff, (u >> 16) & 0xff, (u >> 24) & 0xff); log("locked to ibex_uuid 0x" + v.toUpperCase());
  };
  $("#snfSetCh").onclick = () => { const c = parseInt($("#snfCh").value); if(c >= 1 && c <= 80){ cmd(0x04, c); log("channel " + c + " pinned"); } };
  $("#snfSetSess").onclick = pinSession;
  $("#snfJson").onclick = () => saveText("sniff-" + Date.now() + ".json", JSON.stringify(rec.map(e => { const { bytes, ...r } = withHex(e); return r; }), null, 1), "application/json");
  $("#snfTxt").onclick = () => saveText("sniff-" + Date.now() + ".txt", rec.map(e => `${e.ms.toFixed(1)}ms ch${e.ch} ${e.dir} ${e.crc ? "" : "BAD "}rssi${e.rssi} op=${e.op} | ${withHex(e).payload}`).join("\n"));
  for(const id of ["snfHide", "snfDir", "snfOp", "snfLen", "snfHex"]) $("#" + id).addEventListener("input", refilter);
  for(const id of CONTROLS) $("#" + id).disabled = true;
}
