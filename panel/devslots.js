import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $, log } from './util.js';
import { readBlob, readFrame, send, waitIdle } from './protocol.js';
import { slotName } from './slots.js';

// ---- Device page: the puck's four controller slots, which hold a pairing and which is connected now ----
// The bond frame (op 0x09 -> 0xA7: [ver][usedMask][4 x {8 uuid, 16 serial}]) says which slots are paired; the
// status blob (S.g_slotData) says which are connected. Read when the page opens, then every few seconds.
const waitMs = ms => new Promise(r => setTimeout(r, ms));
// The paired slots come from the status blob's bond mask where the firmware sends it (S.bondMask), so they are
// right from the first poll after a reconnect; the bond frame adds the serials. Both belong to one puck: a new
// device (another puck, or this one back after its reboot) starts from nothing instead of the last one's slots.
let bondMask = null, bondSerials = [], bondDev = null, devShown = false, devTimer = 0;
const forgetBonds = () => { bondMask = null; bondSerials = []; };

async function readBonds(){
  if(!S.dev || S.isDongle || S.backupBusy) return;
  for(let i = 0; i < 60 && (S.inflight || S.rfBusy || S.fieldBusy); i++) await waitMs(5);
  if(S.fieldBusy) return;
  S.fieldBusy = true;
  try{
    // older firmware dropped the reply when the status blob still filled the pipe: ask again rather than wait
    let p = null;
    for(let a = 0; a < 3 && !p; a++){
      await send([0x09]);
      for(let t = 0; t < 3 && !p; t++) p = await readFrame(0xA7, 2 + 4 * 24, 384, 600);
    }
    if(p && p[0] === 1){
      bondDev = S.dev;
      bondMask = p[1];
      bondSerials = [0, 1, 2, 3].map(s => {
        const b = p.slice(2 + s * 24 + 8, 2 + s * 24 + 24), n = b.indexOf(0);
        const t = String.fromCharCode(...(n < 0 ? b : b.slice(0, n)));
        return /^[\x20-\x7e]{4,}$/.test(t) ? t.trim() : "";
      });
    }
  }finally{ S.fieldBusy = false; }
  drawSlots();
}

export function renderDevSlots(){ drawSlots(); }
function drawSlots(){
  const host = $("#devSlots");
  if(!host) return;
  if(bondDev && bondDev !== S.dev){ forgetBonds(); bondDev = null; }
  host.textContent = "";
  const mask = S.bondMask !== null && S.bondMask !== undefined ? S.bondMask : bondMask;
  for(let s = 0; s < 4; s++){
    const d = S.g_slotData && S.g_slotData[s], paired = mask !== null ? !!(mask & (1 << s)) : !!d, up = !!(d && d.up);
    const el = document.createElement("div");
    el.className = "dslot " + (up ? "up" : paired ? "paired" : "empty");
    const h = document.createElement("div"); h.className = "dslot-name"; h.textContent = slotName(s);
    const st = document.createElement("div"); st.className = "dslot-state";
    st.innerHTML = '<span class="dot"></span>';
    st.append(up ? "Connected" : paired ? "Paired, not connected" : "Empty");
    el.append(h, st);
    if(paired && bondSerials[s]){ const sn = document.createElement("div"); sn.className = "dslot-sn"; sn.dataset.i18nSkip = ""; sn.textContent = bondSerials[s]; el.appendChild(sn); }
    if(paired && d && d.battery){ const b = document.createElement("div"); b.className = "dslot-sn"; b.textContent = d.battery + "%" + (up ? "" : " (saved)"); el.appendChild(b); }
    host.appendChild(el);
  }
  const n = mask === null ? null : [0, 1, 2, 3].filter(s => mask & (1 << s)).length;
  $("#devSlotsSum").textContent = n === null ? "" : n + " / 4";
}

// ---- pairing without Steam: a controller plugged in over USB, and moving pairings between slots ----
// What Steam does when a docked controller is paired, done from the page (tools/pairtui pair_full): a fresh
// 8-byte UUID pair goes into the puck slot ([uuids][controller serial], op 0x0D) and into the controller's
// "esb/bond" setting ([uuids][puck serial], feature report 2 cmd 0xEE, then 0xEF to commit), and 0x95 restarts
// the controller wireless. The controller connects to any puck beaconing its bonded UUIDs, so the slot it sits in
// only picks the player number: a move is the records rewritten in another order. Both end with the 0x0E commit,
// which saves the slots and restarts the puck so its radio addresses follow the new bonds.
const STEAM_CTRL_HID = [0x1301, 0x1302, 0x1303, 0x1205].map(productId => ({vendorId:0x28DE, productId, usagePage:0xFF00}));
const BOND_KEY = [..."esb/bond"].map(c => c.charCodeAt(0)).concat(0);
const ser16 = s => { const b = [...s].slice(0, 16).map(c => c.charCodeAt(0) & 0x7f); while(b.length < 16) b.push(0); return b; };
// feature report 2: [cmd][len][payload], 63 bytes after the report id
async function ctrlCmd(d, cmd, payload, answer){
  const q = new Uint8Array(63);
  q[0] = cmd; q[1] = payload.length; q.set(payload, 2);
  await d.sendFeatureReport(2, q);
  if(!answer) return null;
  const v = await d.receiveFeatureReport(2);
  const b = new Uint8Array(v.buffer, v.byteOffset, v.byteLength);
  // Chrome may or may not keep the report-id byte at the front
  const o = b[0] === cmd ? 0 : (b[1] === cmd ? 1 : -1);
  return o < 0 ? null : b.slice(o);
}
// the controller's unit serial (setting 0xAE index 1), "FX..." like the one the puck keeps per slot
async function ctrlSerial(d){
  const b = await ctrlCmd(d, 0xAE, [1], true);
  const m = b && String.fromCharCode(...b.slice(2).map(x => x >= 0x20 && x < 0x7f ? x : 0x20)).match(/FX[A-Z0-9]{6,}/);
  return m ? m[0] : "";
}
// the puck's own unit serial: the USB serial outside Steam mode carries a one-letter suffix
const puckSerial = () => ((S.dev && S.dev.serialNumber) || "").slice(0, 13);
async function puckSlots(){
  await send([0x09]);
  let p = null;
  for(let t = 0; t < 8 && !p; t++) p = await readFrame(0xA7, 2 + 4 * 24);
  if(!p || p[0] !== 1) return null;
  return [0, 1, 2, 3].map(s => ((p[1] >> s) & 1) ? Array.from(p.slice(2 + s * 24, 2 + s * 24 + 24)) : null);
}
async function holdPipe(fn){
  if(!S.dev || S.isDongle || S.backupBusy) return;
  S.backupBusy = true; await waitIdle();
  try{ await fn(); }
  catch(e){ log("pairing: " + e.message, {level:"error"}); }
  finally{ window._lastBlobTs = Date.now(); S.backupBusy = false; }
}

export async function pairOverUsb(){
  if(!navigator.hid){ log("pairing: this browser has no WebHID — use Chrome or Edge", {level:"error"}); return; }
  const slot = +$("#devPairSlot").value, ps = puckSerial();
  if(!/^FX[A-Z0-9]{8,}$/.test(ps)){ log("pairing: this puck reports no unit serial, so a controller cannot be bonded to it", {level:"error"}); return; }
  let picked;
  try{ picked = await navigator.hid.requestDevice({filters: STEAM_CTRL_HID}); }
  catch(e){ if(e.name !== "NotFoundError") log("pairing: " + e.message, {level:"error"}); return; }
  if(!picked.length) return;
  await holdPipe(async () => {
    const slots = await puckSlots();
    if(!slots){ log("pairing: this puck's firmware cannot write pairings; update it first", {level:"error"}); return; }
    let dev = null, cs = "";
    for(const d of picked){
      if(!d.collections.some(c => c.usagePage === 0xFF00)) continue;
      try{
        if(!d.opened) await d.open();
        cs = await ctrlSerial(d);
        if(cs){ dev = d; break; }
      }catch(e){ /* an interface without the settings commands */ }
      try{ if(d.opened) await d.close(); }catch(e){}
    }
    if(!dev){ log("pairing: the controller did not answer — plug it in with a USB cable and close Steam", {level:"error"}); return; }
    try{
      if(!confirm(i18nDialog("Pair controller " + cs + " into slot " + (slot + 1) + " of this puck?"
        + (slots[slot] ? "\n\nThe controller in that slot now loses its pairing." : "")
        + "\n\nThe controller restarts wireless and the puck reboots."))) return;
      const uuids = Array.from(crypto.getRandomValues(new Uint8Array(8)));
      // the puck side first: a controller bonded to a slot the puck never saved would beacon for nothing
      await send([0x0D, slot, 1, ...uuids, ...ser16(cs)]); await readBlob();
      await ctrlCmd(dev, 0xEE, [...BOND_KEY, ...uuids, ...ser16(ps)]);
      await ctrlCmd(dev, 0xEF, BOND_KEY);
      // 52 AF 27 A4: the restart-to-wireless key; the controller drops off USB, so no answer
      try{ await ctrlCmd(dev, 0x95, [0x52, 0xAF, 0x27, 0xA4]); }catch(e){ /* it already went */ }
      log("paired " + cs + " into slot " + (slot + 1) + " — the puck is rebooting. Unplug the controller and it connects here.");
      shownAfter(slots.map((r, s) => s === slot ? [...uuids, ...ser16(cs)] : r));
      await send([0x0E, 0xFF]);
    } finally { try{ if(dev.opened) await dev.close(); }catch(e){} }
  });
}

export async function swapSlots(){
  const a = +$("#devSwapA").value, b = +$("#devSwapB").value;
  if(a === b) return;
  await holdPipe(async () => {
    const slots = await puckSlots();
    if(!slots){ log("pairing: this puck's firmware cannot write pairings; update it first", {level:"error"}); return; }
    if(!slots[a] && !slots[b]){ log("pairing: both slots are empty — nothing to move"); return; }
    if(!confirm(i18nDialog("Swap the pairings of slot " + (a + 1) + " and slot " + (b + 1) + "? The puck reboots afterwards."))) return;
    const put = (s, rec) => send([0x0D, s, rec ? 1 : 0, ...(rec || new Array(24).fill(0))]).then(readBlob);
    await put(a, slots[b]);
    await put(b, slots[a]);
    log("swapped slot " + (a + 1) + " and slot " + (b + 1) + " — the puck is rebooting");
    shownAfter(slots.map((r, s) => s === a ? slots[b] : s === b ? slots[a] : r));
    await send([0x0E, 0xFF]);
  });
}

// Delete one pairing: the slot is emptied on the puck and saved, so it stops beaconing that controller's
// addresses and the controller can no longer connect to it. The controller keeps its own copy until it is paired
// again (to this puck or another one), which overwrites it.
export async function deletePairing(){
  const s = +$("#devDelSlot").value;
  await holdPipe(async () => {
    const slots = await puckSlots();
    if(!slots){ log("pairing: this puck's firmware cannot write pairings; update it first", {level:"error"}); return; }
    if(!slots[s]){ log("pairing: slot " + (s + 1) + " is already empty"); return; }
    if(!confirm(i18nDialog("Delete the pairing in slot " + (s + 1) + "?"
      + "\n\nThat controller can no longer connect to this puck until it is paired again. The puck reboots afterwards."))) return;
    await send([0x0D, s, 0, ...new Array(24).fill(0)]); await readBlob();
    log("deleted the pairing in slot " + (s + 1) + " — the puck is rebooting");
    shownAfter(slots.map((r, i) => i === s ? null : r));
    await send([0x0E, 0xFF]);
  });
}

// what the slots hold once the commit reboots the puck, shown at once instead of the old layout until it is back
function shownAfter(slots){
  bondMask = slots.reduce((m, r, s) => r ? m | (1 << s) : m, 0);
  bondSerials = slots.map(r => {
    if(!r) return "";
    const b = r.slice(8, 24), n = b.indexOf(0), t = String.fromCharCode(...(n < 0 ? b : b.slice(0, n)));
    return /^[\x20-\x7e]{4,}$/.test(t) ? t.trim() : "";
  });
  bondDev = null; // the reboot brings a new device object: keep these until its first read replaces them
  S.bondMask = null;
  drawSlots();
}

export function initDevSlots(){
  drawSlots();
  $("#devPair").onclick = pairOverUsb;
  $("#devSwap").onclick = swapSlots;
  $("#devDel").onclick = deletePairing;
  $("#devPairBlock").classList.toggle("hide", !navigator.hid);
  document.addEventListener("pagechange", ev => {
    devShown = ev.detail === "pgDevice";
    clearInterval(devTimer);
    // the link state comes with every status poll: redraw each second, re-read the pairings every 8 s
    // a puck that just came back (another device object) is read at once rather than at the next 8 s turn
    if(devShown){ readBonds(); let n = 0, seen = S.dev; devTimer = setInterval(() => {
      if(!devShown) return;
      const fresh = S.dev && S.dev !== seen && !S.inflight; if(fresh) seen = S.dev;
      if(fresh || ++n % 8 === 0) readBonds(); else drawSlots();
    }, 1000); }
  });
}
