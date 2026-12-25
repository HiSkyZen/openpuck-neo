import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $, log } from './util.js';
import { readBlob, readFrame, send } from './protocol.js';
import { pipeBusy, transact } from './pipe.js';
import { slotName } from './slots.js';
import { sc2Bond, sc2Bonds, sc2PickSlot, sc2Serial, sc2Ser16 } from './sc2hid.js';

// ---- Device page: the puck's four controller slots, which hold a pairing and which is connected now ----
// The bond frame (op 0x09 -> 0xA7: [ver][usedMask][4 x {8 uuid, 16 serial}]) says which slots are paired; the
// status blob (S.g_slotData) says which are connected. Read when the page opens, then every few seconds.
// The paired slots come from the status blob's bond mask where the firmware sends it (S.bondMask), so they are
// right from the first poll after a reconnect; the bond frame adds the serials. Both belong to one puck: a new
// device (another puck, or this one back after its reboot) starts from nothing instead of the last one's slots.
let bondMask = null, bondSerials = [], bondDev = null, devShown = false, devTimer = 0;
const forgetBonds = () => { bondMask = null; bondSerials = []; };

let bondsReading = false; // the 8 s re-read must not queue up behind a long operation
async function readBonds(){
  if(!S.dev || S.isDongle || S.backupBusy || bondsReading) return;
  bondsReading = true;
  try{ await transact(async () => {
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
  }); }catch(e){ log("pairing: " + e.message, {level:"error"}); }
  finally{ bondsReading = false; }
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
// What Steam does when a docked controller is paired, done from the page (ReversePuck/scpair.py pair): a fresh
// 8-byte UUID pair goes into the puck slot ([uuids][controller serial], op 0x0D) and into one of the controller's
// two bond slots ("esb/bond" / "esb/bond_2": [uuids][puck serial]), the controller's wireless transport is pointed
// at that slot, and 0x95 restarts it into wireless (panel/sc2hid.js; the controller answers on report id 1 only).
// The controller connects to any puck beaconing its bonded UUIDs, so the puck slot it sits in only picks the
// player number: a move is the records rewritten in another order. Both end with the 0x0E commit, which saves the
// slots and restarts the puck so its radio addresses follow the new bonds.
const STEAM_CTRL_HID = [0x1302, 0x1301, 0x1303, 0x1205].map(productId => ({vendorId:0x28DE, productId, usagePage:0xFF00}));
const ser16 = sc2Ser16;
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
  S.backupBusy = true;
  try{ await transact(fn); }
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
    let dev = null, cs = "", why = "";
    for(const d of picked){
      if(!d.collections.some(c => c.usagePage === 0xFF00)) continue;
      try{
        if(!d.opened) await d.open();
        cs = await sc2Serial(d);
        if(cs){ dev = d; break; }
        why = "no serial in the answer";
      }catch(e){ why = e.message || String(e); }
      try{ if(d.opened) await d.close(); }catch(e){}
    }
    if(!dev){
      log("pairing: the controller did not answer its settings commands (" + (why || "no answer") + ")."
        + " Plug it in with a USB cable, close Steam and any controller tool that holds it, then try again.", {level:"error"});
      return;
    }
    try{
      const st = await sc2Bonds(dev);
      // the controller's bond slot: the one picked on the page, or Auto (this puck's bond, an empty one, the unused one)
      const want = +(($("#devPairBond") || {}).value ?? -1);
      const cslot = want === 0 || want === 1 ? want : sc2PickSlot(st, ps);
      const lost = st.bonds[cslot] && st.bonds[cslot].name !== ps ? st.bonds[cslot].name : "";
      if(!confirm(i18nDialog("Pair controller " + cs + " into slot " + (slot + 1) + " of this puck?"
        + (slots[slot] ? "\n\nThe controller in that slot now loses its pairing." : "")
        + (lost ? "\n\nThe controller bond " + (cslot + 1) + " forgets its pairing with " + lost + "." : "")
        + "\n\nThe controller restarts wireless and the puck reboots."))) return;
      const uuids = Array.from(crypto.getRandomValues(new Uint8Array(8)));
      // the puck side first: a controller bonded to a slot the puck never saved would beacon for nothing
      await send([0x0D, slot, 1, ...uuids, ...ser16(cs)]); await readBlob();
      // a re-pair: the controller's old record in another slot holds a key it no longer has
      const after = slots.map((r, s) => s === slot ? [...uuids, ...ser16(cs)] : (r && recSerial(r) === cs ? null : r));
      for(let s = 0; s < 4; s++) if(slots[s] && !after[s]){ await send([0x0D, s, 0, ...new Array(24).fill(0)]); await readBlob(); }
      await sc2Bond(dev, cslot, uuids, ps, st);
      log("paired " + cs + " into slot " + (slot + 1) + " (controller bond " + (cslot + 1) + ") — the puck is rebooting. Unplug the controller and it connects here.");
      shownAfter(after);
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

const recSerial = r => { const b = r.slice(8, 24), n = b.indexOf(0); return String.fromCharCode(...(n < 0 ? b : b.slice(0, n))).trim(); };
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
      const fresh = S.dev && S.dev !== seen && !pipeBusy(); if(fresh) seen = S.dev;
      if(fresh || ++n % 8 === 0) readBonds(); else drawSlots();
    }, 1000); }
  });
}
