import { S } from './state.js';
import { $, fmtDur, log } from './util.js';
import { applyBlob, applySw } from './status.js';
import { applyDeviceProfile, applyDongleStatus } from './dongle.js';
import { loadFlightTrail, onWedge, renderHangLog, trailAdd, updateStabUI } from './diag.js';
import { checkUpdateNotice, loadReleases } from './firmware.js';
import { lzV2Load } from './lizard.js';
import { profilesDrain } from './profiles.js';
import { jc2SetLoad } from './jc2set.js';
import { cloneRender } from './backup.js';
import { STALE, pipeBusy, pipeReset, pipeStale, transact } from './pipe.js';
import { SNIFFER_ID, isToolBoard, toolHolds, toolRelease } from './tooldev.js';
import { panelShow } from './nav.js';

// Every VID an OpenPuck can enumerate under — the picker/auto-reconnect can only see a device whose VID is
// listed here, so a new mode with a new identity MUST be added (1209 = DirectInput, 2E8A = SInput).
export const USB_FILTERS=[{vendorId:0x28DE},{vendorId:0x045E},{vendorId:0x057E},{vendorId:0x0F0D},{vendorId:0x054C},{vendorId:0x1209},{vendorId:0x2E8A}];
// The panel's bulk interface, or null. Readable before open(), so a device that has none (a genuine Valve puck or a
// real gamepad this site was once allowed to use) is passed over without touching it.
function panelInterface(d){
  const cfg=d.configuration || (d.configurations && d.configurations[0]);
  for(const itf of cfg ? cfg.interfaces : []){
    const a=itf.alternate;
    if(a.interfaceClass!==0xFF) continue;
    if(a.interfaceSubClass===0x5D) continue;
    let bin=0,bout=0;
    for(const e of a.endpoints){ if(e.type==="bulk"){ if(e.direction==="in")bin=e.endpointNumber; else bout=e.endpointNumber; } }
    if(bin&&bout) return {ifNum:itf.interfaceNumber, epIn:bin, epOut:bout};
  }
  return null;
}
// The puck's own serial without the per-mode suffix (identity.cpp: "FXB99602" + 5 digits)
const unitOf = d => (d.serialNumber||"").slice(0,13);
const OPEN_TIMEOUT_MS = 8000;
// Open + claim, bounded. On Windows a claim waits for the interface's driver after a reboot and can still fail; a
// device left open by a failed try is closed, so the next try starts clean.
async function claimDevice(d, found){
  let timer;
  const late=new Promise((_,rej)=>{ timer=setTimeout(()=>rej(new Error("timed out")), OPEN_TIMEOUT_MS); });
  const setup=async()=>{
    await d.open();
    if(d.configuration===null) await d.selectConfiguration(1);
    await d.claimInterface(found.ifNum);
    await d.controlTransferOut({requestType:"class", recipient:"interface", request:0x22, value:0x01, index:found.ifNum});
  };
  try{ await Promise.race([setup(), late]); }
  catch(e){ if(d.opened) Promise.resolve(d.close()).catch(()=>{}); throw e; }
  finally{ clearTimeout(timer); }
}
let opening=null; // the one attempt in flight: S.dev is set only when it succeeds, so nothing mistakes it for a connection
let lastError=""; // why the last attempt failed
// Connect to an already-chosen USBDevice (shared by the manual picker and the no-picker auto-reconnect).
async function openDevice(d, auto){
  while(opening) await opening;
  if(S.dev){ if(auto) return true; await dropDevice(); }
  const run=doOpen(d);
  opening=run;
  try{ return await run; } finally{ if(opening===run) opening=null; }
}
// a manual connect starts over, on this device or another: let go of the current one
async function dropDevice(){
  const d=S.dev;
  onGone(false);
  try{ await d.close(); }catch(e){}
}
async function doOpen(d){
  try{
    const found=panelInterface(d);
    if(!found){ lastError="no WebUSB interface"; log("no WebUSB bulk vendor interface — reflash firmware with WebUSB enabled, or another app may be holding the device", {level:"error"}); return false; }
    await claimDevice(d, found);
    stopSeeking();
    S.dev=d;
    S.blobSeen=false;
    pendingInRead=null;
    pipeReset(); // whatever was queued for an earlier connection does not run on this one
    S.epIn=found.epIn; S.epOut=found.epOut;
    lastUnit=unitOf(d); lostAt=0; S.leftPanel=false; lastError=""; connHint("");
    S.isDongle = (S.dev.productId === 0x1302); // ReversePuck controller dongle vs a puck (0x1304 / real)
    const kind = S.isDongle ? "ReversePuck" : "puck";
    $("#connState").textContent="connected"; $("#connState").className="pill up";
    $("#connState").title = S.dev.serialNumber ? (kind+" serial "+S.dev.serialNumber) : "";
    $("#connectBtn").textContent="Reconnect";
    $("#hdrInfo").classList.remove("hide"); panelShow();
    applyDeviceProfile(); // show the controller UI + hide puck-only cards (or vice-versa)
    cloneRender();
    log(`connected — ${kind} ${S.dev.serialNumber||"?"} (VID ${S.dev.vendorId.toString(16)} PID ${S.dev.productId.toString(16)} iface ${found.ifNum})`);
    // resume a stability test across the reset: re-arm the firmware buzz and start timing the next run
    // (puck-only: the dongle has no stability-test / haptic path)
    if(S.stabArmed && !S.isDongle){ await command([0x0F,1]); S.stabStart=Date.now(); log("stability test resumed — timing next run"); }
    updateStabUI();
    // The lizard-map dump (0x11 -> 0xAA) is loaded LAZILY, gated on the firmware advertising v16+ (see
    // applyBlob). Older firmware (every pre-lizard build, including the v15 updater builds) silently drops
    // 0x11, and readLizard()'s blocking transferIn would then hang forever -- wedging the status poll the
    // firmware-update gate depends on. So we never send 0x11 until a status blob proves the puck speaks v16.
    S.lizardLoaded=false; S.lizardLoadDue=false;
    startPolling();
    // GitHub releases are PUCK firmware; skip the fetch for a dongle (it flashes via the local-file card).
    if(!S.isDongle) loadReleases(false); // background, cached: feeds the update-available notice + pre-warms the update tab
    return true;
  }catch(e){
    if(e.message!==lastError) log("connect failed: "+e.message); // once per reason, not once per retry
    lastError=e.message;
    if(S.dev===d){ S.dev=null; Promise.resolve(d.close()).catch(()=>{}); }
    return false;
  }
}
// One line under the header, only for a connection the panel could not make by itself
function connHint(text){
  const h=$("#connHint");
  h.textContent=text; h.title=text ? lastError : "";
  h.classList.toggle("hide", !text);
}
const HINT_BUSY="Couldn't open the puck. Close other tabs or apps using it.";
const HINT_PICK="Puck not found. Click Connect and select it.";
// Manual connect: shows the Chrome device picker (needed once, to authorize the device).
export async function connect(){
  let d;
  try{ d=await navigator.usb.requestDevice({filters:USB_FILTERS, exclusionFilters:[SNIFFER_ID]}); }
  catch(e){ if(e.name!=="NotFoundError"){ lastError=e.message; log("connect failed: "+e.message); } return; } // NotFoundError: picker closed
  if(isToolBoard(d)){ log("that is a tool board: connect it on the Advanced page", {level:"warn"}); return; } // browsers without exclusionFilters
  await toolRelease(d);
  if(!await openDevice(d)){ connHint(HINT_BUSY); if(panelInterface(d)) seek(); }
}
// The pucks this browser may open without the picker, best first. getDevices() has no useful order and also lists
// every other permitted device under these VIDs. After a reboot the same puck gets the first SAME_UNIT_MS (a firmware
// update writes flash for ~10 s first).
const SAME_UNIT_MS=25000;
let lastUnit="", lostAt=0;
export async function permittedPucks(){
  const ds=(await navigator.usb.getDevices()).filter(d=>USB_FILTERS.some(f=>f.vendorId===d.vendorId) && !isToolBoard(d) && !toolHolds(d) && panelInterface(d));
  if(!lastUnit) return ds;
  const same=ds.filter(d=>unitOf(d)===lastUnit);
  return lostAt && Date.now()-lostAt<SAME_UNIT_MS ? same : same.concat(ds.filter(d=>!same.includes(d)));
}
// One no-picker try over the permitted pucks: true once connected, false if one is there but would not open, null
// if none is there.
async function tryPermitted(){
  if(opening) await opening;
  if(S.dev) return true;
  let there=null;
  for(const d of await permittedPucks().catch(()=>[])){
    if(await openDevice(d, true)) return true;
    there=false;
  }
  return there;
}
// Keep trying until connected. A puck that is there but does not open (its driver still loading, another tab holding
// it) is retried for as long as it stays; without one this stops after SEEK_MS, and the "connect" event starts it again.
const SEEK_MS=40000, HINT_MS=10000;
let seekId=0, seeking=false, wake=()=>{};
function stopSeeking(){ seekId++; seeking=false; }
async function seek(){
  if(S.dev) return;
  if(seeking){ wake(); return; } // try now, not at the next tick
  seeking=true;
  const id=++seekId, t0=Date.now();
  let failedAt=0;
  while(id===seekId){
    const r=await tryPermitted();
    if(id!==seekId) return;
    if(r) break;
    const now=Date.now();
    if(r===null){ // none there
      failedAt=0;
      // back in a mode this site has no permission for yet, or unplugged
      if(lostAt && !S.leftPanel && now-lostAt>SAME_UNIT_MS) connHint(HINT_PICK);
      if(now-(lostAt||t0)>SEEK_MS){ $("#connState").textContent="disconnected"; break; }
    }else{
      failedAt=failedAt||now;
      if(now-failedAt>HINT_MS) connHint(HINT_BUSY);
    }
    await new Promise(res=>{ wake=res; setTimeout(res, now-t0<SEEK_MS ? 500 : 3000); });
  }
  if(id===seekId) seeking=false;
}
// Reopen a device already authorized in this browser (page load). Returns true if it connected at once; a puck that
// is there but not ready yet is retried in the background.
export async function autoConnect(){
  const r=await tryPermitted();
  if(r===false) seek();
  return !!r;
}
// reboot: the puck went away by itself and is looked for again
function onGone(reboot=true){
  // if a stability test is running, this disconnect is the reset that ended the run -- record its uptime
  // (kept in-page so it survives the reset + reconnect, shown next to Last reset).
  let up=null;
  if(S.stabArmed && S.stabStart){ up=(Date.now()-S.stabStart)/1000; S.stabLastRun={secs:up}; log("⏱ stability: stayed up "+fmtDur(up)+", then reset"); S.stabStart=0; }
  // if the PREVIOUS reset was never classified (no full blob landed between two resets), flush it as
  // "unclassified" instead of silently overwriting it -- every reset must leave a row.
  if(reboot && S.pendingHang){
    S.hangLog.unshift({ time:new Date(S.pendingHang.t).toLocaleTimeString(), uptime:S.pendingHang.uptimeSecs,
      reason:"unclassified", stage:"", pc:"", lr:"", usbd:null });
    renderHangLog();
    trailAdd("note: the previous reset was never classified — no full status blob arrived before this disconnect");
  }
  // queue a hang-log entry; the reason/PC/stack are filled from the first blob after reconnect
  if(reboot) S.pendingHang = { t: Date.now(), uptimeSecs: up };
  if(reboot) trailAdd("device disconnected"+(up!=null?(" after "+fmtDur(up)+" up"):"")+" — reset or replug; reason logged on reconnect");
  window._flightAuto=false; // re-arm the one-shot flight-trail auto-load for the next reconnect
  window._wedgeEp=false; window._wedgePeak=0; // re-arm the live wedge logger for the next wedge episode
  window._lastBlobTs=0; window._hbLostEp=false; // re-arm the heartbeat watchdog (don't fire on a stale pre-reset timestamp)
  S.polling=false; S.dev=null; S.blobSeen=false; S.tabInited=false; S.selectedMainline=null; S.cap=0; S.cap2=0; S.cap3=0; S.cap4=0; pendingInRead=null; pipeReset(); // re-default the config tab to the mode on next connect
  // the next device may be a different puck: its profiles are read afresh
  S.profiles=S.profiles.map(()=>null); S.profileSel=[]; S.profileLoadDue.clear(); S.gesture=null; S.jc2Set=null; S.jc2SetDue=false;
  const preSel=$("#ledPreset"); if(preSel) preSel.value="default";
  cloneRender();
  checkUpdateNotice(); // no device = no notice
  $("#connState").textContent=reboot ? "reconnecting…" : "disconnected"; $("#connState").className="pill dn";
  $("#hdrInfo").classList.add("hide"); panelShow();
  lostAt=reboot ? Date.now() : 0;
  if(!reboot) return;
  log("device disconnected (mode-switch / watchdog reboot) — auto-reconnecting when it returns");
  // The puck re-enumerates after a reboot; look for it without the picker. The "connect" event does the same.
  seek();
}
// true once the bytes reached the puck. Call it inside a transaction (pipe.js); command() is the one-shot form.
const OUT_TIMEOUT_MS = 5000;
export async function send(bytes){
  if(pipeStale()) throw new Error(STALE);
  if(!S.dev) return false;
  let timer;
  try{
    await Promise.race([S.dev.transferOut(S.epOut, new Uint8Array(bytes)),
      new Promise((_, rej)=>{ timer=setTimeout(()=>rej(new Error("timed out")), OUT_TIMEOUT_MS); })]);
    return true;
  }catch(e){ log("write err: "+e.message); return false; }
  finally{ clearTimeout(timer); }
}
// one write that reads no reply (or leaves it to be skipped), queued like every exchange
export async function command(bytes){ return !!(await transact(()=>send(bytes))); }
let pendingInRead = null;
// One transferIn at a time, shared by every reader of the IN pipe: a read that times out stays pending and is
// handed to the next caller, so the reply it eventually gets is never lost to an orphaned transfer. Returns the
// bytes, or null on timeout; throws on a USB error. The default read length covers a whole v31 status blob
// (262 B), so a pending read can never split it across transfers.
export async function readIn(readLen, timeoutMs){
  if(pipeStale()) throw new Error(STALE);
  // Ask for more than the puck's whole 512 B TX FIFO can hold: frames queued back to back (a late status blob and
  // the reply being waited for) arrive as one transfer, and a shorter read split it, dropping the tail frame (the
  // 130 B profile settings frame behind a 262 B blob overran the old 384 B read). The puck ends every transfer
  // with a short packet or a ZLP, so a long read returns as soon as it has the data.
  if(!pendingInRead) pendingInRead = S.dev.transferIn(S.epIn, Math.max(readLen || 0, 1024));
  const pr = pendingInRead;
  let timer;
  try{
    const r = await Promise.race([pr, new Promise(res=>{ timer=setTimeout(()=>res(null), timeoutMs); })]);
    if(r===null) return null;
    if(pendingInRead===pr) pendingInRead = null;
    return r.status==="ok" ? new Uint8Array(r.data.buffer) : new Uint8Array(0);
  }catch(e){
    if(pendingInRead===pr) pendingInRead = null;
    throw e;
  }finally{ clearTimeout(timer); }
}
// Read one framed reply and return its payload (with the 2-byte [marker][len] header stripped). The blob and
// the bond-export dump share the same framing, distinguished by the marker byte (0xA5 status, 0xA7 bonds).
export async function readFrame(marker, minLen, readLen=384, timeoutMs=1500){
  // A frame for a different marker is a late reply to an earlier request that timed out: skip it and keep reading
  // until the deadline. Returning on it instead left every later read one reply behind -- the status poll reading
  // motion frames while the motion poll read status blobs -- for as long as both kept polling.
  const deadline=Date.now()+timeoutMs;
  try{
    for(;;){
      const left=deadline-Date.now();
      if(left<=0) return null;
      // largest frame (status blob) spans multiple USB-FS packets; read generously to capture it in one call.
      // readLen is overridable: the dongle's 0xAC paired-pucks list reaches 213 B (8 pucks) and needs 256.
      const d = await readIn(readLen, left);
      if(!d) return null;
      if(d.length<2) return null;
      // Live wedge reporter (0xA9): emitted from the firmware's SOF callback (usbd task) while loop() is stalled --
      // the ONLY signal that survives a loop wedge on boards that wipe retained RAM across the reset. Scan for it
      // in every read so it surfaces regardless of which frame we were after. Payload: [stage][stallMs u16].
      for(let w=0; w+4<d.length; w++){
        if(d[w]===0xA9 && d[w+1]===3){ onWedge(d[w+2], d[w+3]|(d[w+4]<<8)); break; }
      }
      // Step frame by frame first ([marker][len], the v31 blob's length as below): a read can hold a late frame
      // ahead of ours, and scanning its payload byte by byte could take a data byte for our marker. A transfer
      // that does not start on a frame (the tail of a split one) falls back to the scan.
      let i=0;
      for(let j=0; j+1<d.length; ){
        if(d[j]===marker){ i=j; break; }
        const l = d[j]===0xA5 && j+2<d.length && d[j+2]>=31 ? 260 : d[j+1];
        j += 2 + l;
        if(j>=d.length){ i=-1; break; }
      }
      if(i<0 || d[i]!==marker){ i=0; while(i<d.length && d[i]!==marker) i++; }
      if(i+2>d.length) continue;
      // The 0xA5 length byte is 8-bit, so a v31 blob (260-byte payload) outgrew it: from version 31 the
      // firmware keeps reporting the v30 length (250) in the byte and the true payload length is implied
      // by the version byte (payload[0] = 31 -> 260). Older firmware: the byte is the length, as before.
      let len=d[i+1];
      if(marker===0xA5 && d[i+2]>=31) len=260;
      // truncated read (transfer ended mid-frame): applying a half blob silently skips every late field --
      // reset cause, pendingHang classification, stack stats -- so drop the whole frame and retry next poll.
      if(i+2+len>d.length) return null;
      const p=d.slice(i+2, i+2+len);
      return p.length>=(minLen||0) ? p : null;
    }
  }catch(e){
    if(S.dev) log("read err: "+e.message);
    return null;
  }
}
// The status blob. v31 firmware sends a 262-byte frame (260-byte payload); read in one transfer so it
// never splits across reads (384 = 6 USB-FS packets). Older firmware sends a shorter frame and the
// transfer ends on its short packet, so the same read length serves every version.
export async function readBlob(){ return readFrame(0xA5, 12, 384); }

// ---- v31 capability negotiation (docs/PROTOCOL.md section 10.2) ----
// Firmware blob p[252]/p[253] (WB_CAP/WB_CAP2) arrive as payload p[250]/p[251], and only exist when the
// version byte p[0] >= 31: older firmware sends a shorter blob and those indices are past its end, so
// every cap reads 0 and all v31 features stay hidden -- a v30 puck shows exactly what it showed before.
export const V31_MIN_VER = 31;
export const BLOB_PAYLEN_V31 = 260;
export function capsV31(){
  const p=S.lastP;
  if(!p || p[0]<V31_MIN_VER || p.length<252) return {cap:0, cap2:0};
  return {cap:p[250], cap2:p[251]};
}
// WB_CAP bit for a consolidated mode ID: mode 13 -> bit4 ... mode 15 -> bit6
export const modeCapBit = m => 1<<(m-9);
export const CAP2_JC2 = 0x01;    // Joy-Con 2 USB interface (ops 0x40/0x41 live)
export const CAP2_HITCH = 0x08;  // hitch / quality readout (RF recovery port wires it in)
export function modeCapable(m){ return !!(capsV31().cap & modeCapBit(m)); }
export function jc2Capable(){ return !!(capsV31().cap2 & CAP2_JC2); }
// op 0x40 <cmd>: JC2 pairing command (1 = start pairing, 2 = grip pulse). Sent only when WB_CAP2 bit0
// is set, so an older firmware that would silently drop the op is never sent it.
export async function jc2PairingTrigger(cmd){ if(!jc2Capable()) return false; return command([0x40, cmd&0xff]); }
// op 0x41: request the JC2 status detail; the puck answers with one 0xBA frame (9-byte payload).
export async function readJc2Status(){ if(!jc2Capable()) return null; return transact(async()=>{ await send([0x41]); return readFrame(0xBA, 9, 384); }); }
export function hitchCapable(){ return !!(capsV31().cap2 & CAP2_HITCH); }
// Blob payload byte 256 (firmware frame p[258]): channel moves since the last 0x44 reset, low byte.
// The UI re-requests readHitchQuality() whenever it changes between polls.
export function hitchMoveMarker(){ return S.lastP && S.lastP.length>256 && S.lastP[0]>=V31_MIN_VER ? S.lastP[256] : -1; }
// op 0x43: request the hitch/connection-quality detail; the puck answers with one 0xBB frame
// (198-byte payload: policy state, per-slot stutter/freeze/delivery numbers, the move log).
export async function readHitchQuality(){ if(!hitchCapable()) return null; return transact(async()=>{ await send([0x43]); return readFrame(0xBB, 198, 384); }); }
// op 0x44: reset the quality counters and the move log (the panel's Reset button).
export async function resetHitchStats(){ if(!hitchCapable()) return false; return command([0x44]); }
// v23+: the Switch Pro / HD rumble / shortcut settings ride a separate 0xAE frame (op 0x27) because
// the status blob is already at the 255-byte frame limit. Call after applyBlob so lastP is current.
async function readSw(){
  if(!S.lastP || S.lastP[0]<23){ applySw(null); return; }
  await send([0x27]);
  const s=await readFrame(0xAE, 55);
  if(s) applySw(s);
}
export async function refresh(){
  // the poll yields: anything queued or running goes first, and a capture keeps the pipe to itself between drains
  if(!S.dev||S.capturing||pipeBusy()) return;
  try{
    await transact(async()=>{
      if(S.isDongle){ await send([0x01]); const p=await readFrame(0xAC, 3, 384); if(p) applyDongleStatus(p); }
      else { await send([0x01]); const p=await readBlob(); if(p){ applyBlob(p); await readSw(); } }
    });
  }
  catch(e){ log("refresh err: "+e.message); }
}
export async function setField(field,value){
  if(!S.dev) return;
  try{
    await transact(async()=>{
      await send([0x02, field, value&0xff]);
      const p=await readBlob();
      if(p){ applyBlob(p); await readSw(); }
    });
  }catch(e){
    log("setField err: "+e.message);
  }
}
let pollId=0; // one loop at a time: a newer one (reconnect, a failed update) ends the older
export async function startPolling(){
  const id=++pollId;
  S.polling=true; await refresh();
  while(S.polling && S.dev && id===pollId){
    if(S.profileLoadDue.size) await profilesDrain();
    if(S.jc2SetDue){ S.jc2SetDue=false; await jc2SetLoad(); }
    await new Promise(r=>setTimeout(r,600)); await refresh();
    if(S.lizardLoadDue){ S.lizardLoadDue=false; await lzV2Load(); }
    if(window._autoFlight){ window._autoFlight=false; await loadFlightTrail(); }
  }
}

export function initProtocol(){
  // Auto-reconnect when an authorized puck (re)appears — no button, no picker.
  navigator.usb && navigator.usb.addEventListener("connect", ()=>{ if(!S.dev) seek(); });
  navigator.usb && navigator.usb.addEventListener("disconnect", e=>{ if(e.device===S.dev) onGone(); });
  // a hidden tab's timers are throttled: look again as soon as it is shown
  document.addEventListener("visibilitychange", ()=>{ if(document.visibilityState==="visible" && !S.dev && lostAt) seek(); });
}
