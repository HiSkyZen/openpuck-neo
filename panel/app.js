import { initI18n, i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $, DEBUG_UI, fmtSlider, log } from './util.js';
import { autoConnect, connect, initProtocol, command, refresh, setField } from './protocol.js';
import { CHORD_DPAD_FIELD, CHORD_FIELD, MODE_MAINLINES, MODE_NAMES, NO_WEBUSB, SC_BITS, applyBlob, mainlineForMode, modeAvailable, onModePickerSync, showModeDesc } from './status.js';
import { changeRfChannelSet, clearJournalRf, disablePoorRfChannels, initRfHelp, manualJournalBuilderRf, manualSurveyRf } from './rf.js';
import { cloneForget, cloneRead, cloneRender, cloneWrite, exportBackup, importBackup } from './backup.js';
import { downloadCap, startCapture, stopCapture } from './capture.js';
import { initDiag, loadFlightTrail, renderHangLog, trailAdd, updateStabUI } from './diag.js';
import { lzV2Add, lzV2Reload, lzV2Reset, lzV2Save } from './lizard.js';
import { initFirmware, updateFwGate, updateUf2UI } from './firmware.js';
import { initNav, panelShow } from './nav.js';
import { initMotion } from './motion.js';
import { currentType, initTypes, resetTypeDefaults } from './types.js';
import { initIcons } from './icons.js';
import { buildLizardProfiles } from './profiles.js';
import { initAdvanced } from './advanced.js';
import { initDinput } from './dinput.js';
import { initSw2 } from './sw2ble.js';
import { initSniffer } from './sniffer.js';
import { initGattProbe } from './gattprobe.js';
import { initPwa } from './pwa.js';
import { initLangMenu } from './langmenu.js';
import { initLogView } from './logview.js';
import { initDevSlots } from './devslots.js';
import { renderSlotTabs } from './slots.js';
import { initImpTone } from './imptone.js';
import { PSF, initProfset, onProfset, psCtx, psCtxRec, psDimDigTrig, psSet, psSetDigTrig, psWriteField } from './profset.js';
import { initProfNav } from './profnav.js';
import { makeOnOff } from './onoff.js';

initDiag();
initIcons();
if(!DEBUG_UI) for(const el of document.querySelectorAll(".debugonly")) el.style.display="none";
// debug: made-up controllers / last reset on the Status page (applyBlob lays them over the real blob)
for(const [id,key] of [["fakeCtl","controllers"],["fakeReset","reset"]]) $("#"+id).onchange=()=>{
  S.fake[key]=key==="controllers"?+$("#"+id).value:$("#"+id).value; if(S.realP) applyBlob(S.realP); };
initTypes();
buildLizardProfiles();
initRfHelp();
initNav();
initProtocol();
initMotion();
initAdvanced();
initDinput();
initSw2();
initSniffer();
initGattProbe();
initProfset();
initImpTone();
initProfNav();

// UI wiring
$("#connectBtn").onclick=connect;
initFirmware();

$("#backupExport").onclick=exportBackup;
$("#backupImport").onclick=()=>$("#backupFile").click();
$("#backupFile").onchange=async(e)=>{ const f=e.target.files[0]; if(f) await importBackup(f); e.target.value=""; };
$("#cloneRead").onclick=cloneRead;
$("#cloneWrite").onclick=cloneWrite;
$("#cloneForget").onclick=cloneForget;
cloneRender();
$("#capDl").onclick=downloadCap;
$("#capStart").onclick=startCapture;
$("#capStop").onclick=stopCapture;
$("#lzAdd").onclick=lzV2Add;
$("#lzSave").onclick=lzV2Save;
$("#lzReload").onclick=lzV2Reload;
$("#lzReset").onclick=lzV2Reset;
$("#mapReset").onclick=()=>resetTypeDefaults(currentType());
$("#lzGoMode").onclick=()=>requestModeSwitch(3); // confirms, then the puck reboots into Lizard
$("#stabBtn").onclick=async()=>{
  if(!S.dev){ log("connect first", {level:"warn"}); return; }
  S.stabArmed=!S.stabArmed;
  if(S.stabArmed){ await command([0x0F,1]); S.stabStart=Date.now(); S.stabLastRun=null; log("stability test STARTED — buzzing every 10s, timing uptime until reset"); trailAdd("stability test started (buzz every 10s)"); }
  else { await command([0x0F,0]); S.stabStart=0; log("stability test stopped"); trailAdd("stability test stopped"); }
  updateStabUI();
};
$("#hangClear").onclick=()=>{ S.hangLog=[]; renderHangLog(); };
$("#flightLoad").onclick=loadFlightTrail;
$("#hangCsv").onclick=()=>{
  const rows=[["time","uptime_s","reason","stage","pc","lr","usbd_free_words"]].concat(
    S.hangLog.map(e=>[e.time, e.uptime!=null?Math.round(e.uptime):"", e.reason, e.stage, e.pc, e.lr, e.usbd]));
  const csv=rows.map(r=>r.map(x=>'"'+String(x).replace(/"/g,'""')+'"').join(",")).join("\n");
  const a=document.createElement("a"); a.href=URL.createObjectURL(new Blob([csv],{type:"text/csv"}));
  a.download="openpuck-hanglog.csv"; a.click();
};
$("#hapClear").onclick=async()=>{ if(S.dev){ await command([0x07]); log("haptic re-init sent (clear stuck buzz)"); } };
$("#ctlrOff").onclick=async()=>{ if(S.dev){ await command([0x08]); log("controller power-off attempt sent — watch link status");
  trailAdd("power-off sent to controller (panel button) — stress action, correlate with what follows"); } };
$("#debugCdc").onclick=async()=>{
  if(!S.dev){ log("not connected", {level:"warn"}); return; }
  if(!confirm(i18nDialog("Reboot with the CDC serial console enabled?\n\nThe puck reboots and comes back with a serial port (115200 baud) instead of WebUSB — this panel will disconnect and NOT reconnect until the next reboot.\n\nConnect a serial monitor to capture logs, then replug (or reboot) to return to normal WebUSB mode. The debug console auto-reverts after one boot."))) return;
  await command([0x02,20,1]); log("debug-CDC reboot sent — device disconnecting; reconnect a serial monitor at 115200 baud");
};
$("#dfuSerial").onclick=async()=>{
  if(!S.dev){ log("not connected", {level:"warn"}); return; }
  if(!confirm(i18nDialog("Reboot into serial DFU?\n\nThe puck will disconnect immediately. Flash with adafruit-nrfutil, then replug."))) return;
  await command([0x0B]); log("serial DFU reboot sent — device disconnecting");
};
$("#dfuUf2").onclick=async()=>{
  if(!S.dev){ log("not connected", {level:"warn"}); return; }
  if(!confirm(i18nDialog("Reboot into UF2 bootloader?\n\nThe puck will disconnect and mount as a USB drive. Drag the .uf2 file onto it to flash."))) return;
  await command([0x0C]); log("UF2 bootloader reboot sent — device disconnecting");
};
$("#factoryErase").onclick=async()=>{
  if(!S.dev){ log("not connected", {level:"warn"}); return; }
  if(!confirm(i18nDialog("Factory erase?\n\nThis reformats the settings storage on the copycat:\n  • the paired-controller bond (you'll have to re-pair)\n  • every saved setting (mode, chords, back paddles, mapping profiles, sensitivity)\n\nThe firmware and the RF channel journal are kept. The copycat reboots to factory defaults. This CANNOT be undone.\n\nIf pairings or settings still won't save afterwards, use Wipe board instead."))) return;
  if(!confirm(i18nDialog("Are you absolutely sure?\n\nThere is no recovery. The controller bond and all settings will be gone."))) return;
  const typed=prompt(i18nDialog('Final confirmation — type  ERASE  (all caps) to wipe everything:'));
  if(typed!=="ERASE"){ log("factory erase cancelled (confirmation text did not match)", {level:"info"}); return; }
  await command([0x0A,0x45,0x52,0x53]);
  log("FACTORY ERASE sent — copycat is reformatting and rebooting to defaults. Re-pair the controller, then reconnect.");
};
// Full board wipe: erases the flash itself -- the firmware, the settings storage and the RF channel journal -- so
// nothing a factory erase leaves behind survives. The board is left app-less and mounts as the UF2 bootloader drive
// on every boot until OpenPuck is flashed again. Sends 0x25 + "WIPE".
$("#wipeBoard").onclick=async()=>{
  if(!S.dev){ log("not connected", {level:"warn"}); return; }
  if(!confirm(i18nDialog("WIPE THE ENTIRE BOARD?\n\nThis is NOT a factory reset. It erases:\n  • the OpenPuck FIRMWARE itself\n  • every setting (mode, chords, back paddles, mapping profiles, sensitivity)\n  • the paired-controller bond\n  • the RF channel journal\n\nThe board reboots with NO firmware and mounts as the UF2 bootloader drive. It will do so on EVERY boot until you flash OpenPuck (a .uf2) back onto it. This panel will disconnect and NOT reconnect until then.\n\nThis CANNOT be undone from software."))) return;
  if(!confirm(i18nDialog("Are you absolutely sure?\n\nThe board will be blank. The ONLY way back is to drag a .uf2 firmware file onto the UF2 drive it mounts as."))) return;
  const typed=prompt(i18nDialog('Final confirmation — type  WIPE  (all caps) to erase the whole board:'));
  if(typed!=="WIPE"){ log("board wipe cancelled (confirmation text did not match)", {level:"info"}); return; }
  await command([0x25,0x57,0x49,0x50,0x45]);
  log("FULL BOARD WIPE sent — the board is erasing firmware + all data (~15–20 s), then reboots as a blank UF2 drive. Flash OpenPuck (.uf2) to restore it.");
};
$("#persistMode").onclick=()=>{ const on=$("#persistMode").classList.contains("active"); setField(16, on?0:1); };
$("#isMachineInternal").onclick=async()=>{
  const on=$("#isMachineInternal").classList.contains("active");
  await setField(29, on?0:0xEE);
  log("Steam Machine receiver emulation "+(on?"disabled":"enabled")+" — takes effect on next reconnect/reboot");
};
// Connection tuning: post-connect haptic block on (field 27) + seconds (field 28). (poll RX window is fixed.)
for(const id of ["mDiv","mFric"]){
  const field={mDiv:1,mFric:2}[id];
  $("#"+id).addEventListener("input", ()=>{ $("#"+id+"V").textContent=fmtSlider(id,$("#"+id).value); });
  $("#"+id).addEventListener("change", ()=>psWriteField(field, +$("#"+id).value, setField));
}
// the Xbox profile's left-trackpad scroll wheel (firmware whose records carry PSF.X_SCROLL)
function renderPadScroll(){
  const c=psCtx(), r=psCtxRec(), ok=c.kind===0 && !!r && r.length>PSF.X_SCROLL, on=ok && !!r[PSF.X_SCROLL];
  $("#mScrollRow").classList.toggle("hide",!ok);
  $("#mScroll").textContent=on?"on":"off"; $("#mScroll").classList.toggle("active",on);
}
$("#mScroll").onclick=()=>{ const c=psCtx(), r=psCtxRec(); if(c.kind===0 && r) psSet(0,c.prof,PSF.X_SCROLL,r[PSF.X_SCROLL]?0:1); };
onProfset(renderPadScroll);
document.addEventListener("profctx", renderPadScroll);
// per-type back/QAM/A-B-swap/haptics handlers are wired in buildTypeCfgs()
$("#rumbleTest").onclick=async()=>{ if(S.dev){ await command([0x16]); log("test rumble sent"); } };
$("#rumbleHdTest").onclick=async()=>{ if(S.dev){ await command([0x36]); log("HD pan test sent"); } };
for(const [id,bit] of SC_BITS){ const el=$('#'+id); if(el) el.onclick=()=>{if(S.lastSw)setField(240,S.lastSw[46]^bit);}; }
$("#hdPadScale").addEventListener("change",()=>psWriteField(231,+$("#hdPadScale").value/2,setField));
// the Triggers card: the shown profile's record on firmware that keeps one per profile (profset.js)
// the on/off settings written in the page itself (the rest are made where they are built)
for(const id of ["digTrigOn","swDigTrigClick","swClickFeedback"]) makeOnOff($("#"+id));
$("#swDigTrigClick").addEventListener("change",()=>psWriteField(190,+$("#swDigTrigClick").value,setField));
$("#swDigTrigPct").addEventListener("change",()=>psWriteField(191,+$("#swDigTrigPct").value,setField));
$("#digTrigOn").addEventListener("change",()=>{ psDimDigTrig(!+$("#digTrigOn").value); psSetDigTrig(+$("#digTrigOn").value); });
$("#trigInner").addEventListener("change", ()=>psWriteField(102, +$("#trigInner").value, setField));
$("#trigOuter").addEventListener("change", ()=>psWriteField(103, +$("#trigOuter").value, setField));
$("#swGyroMap").addEventListener("change", ()=>psWriteField(38, +$("#swGyroMap").value, setField));
$("#ledMode").addEventListener("change", ()=>{
  const v = +$("#ledMode").value;
  setField(32, v);
  const ma = $("#ledModeA"); if(ma) ma.value = v;
});
const ma = $("#ledModeA");
if(ma) ma.addEventListener("change", ()=>{
  const v = +ma.value;
  setField(32, v);
  $("#ledMode").value = v;
});
const mb = $("#ledModeB");
if(mb) mb.addEventListener("change", ()=>setField(93, +mb.value));
const pa = $("#ledPolarityA");
if(pa) pa.addEventListener("change", ()=>setField(91, +pa.value));
const pb = $("#ledPolarityB");
if(pb) pb.addEventListener("change", ()=>setField(94, +pb.value));
$("#ledPreset").addEventListener("change", ()=>{
  const v = $("#ledPreset").value;
  const isCustom = (v === "custom");
  $("#ledCustomPins").classList.toggle("hide", !isCustom);
  if($("#ledModeRow")) $("#ledModeRow").classList.toggle("hide", isCustom);
  if(v === "supermini"){
    setField(33, 24);
    setField(90, 255);
    setField(91, 1);
    const pa = $("#ledPolarityA"); if(pa) pa.value = 1;
  } else if(v === "nordic_dongle"){
    setField(33, 11);
    setField(90, 255);
    setField(91, 0);
    const pa = $("#ledPolarityA"); if(pa) pa.value = 0;
  } else if(v === "feather"){
    setField(33, 3);
    setField(90, 255);
    setField(91, 1);
    const pa = $("#ledPolarityA"); if(pa) pa.value = 1;
  } else if(v === "feather_conn"){
    setField(33, 4);
    setField(90, 255);
    setField(91, 1);
    const pa = $("#ledPolarityA"); if(pa) pa.value = 1;
  }
});
$("#ledPinA").addEventListener("change", ()=>setField(33, +$("#ledPinA").value));
$("#ledPinB").addEventListener("change", ()=>setField(90, +$("#ledPinB").value));
for(const id of ["ledPinA", "ledPinB"]){
  const el = $("#"+id);
  if(el) el.addEventListener("keydown", e => { if(e.key === "Enter") el.blur(); });
}
$("#ledTest").onclick=async()=>{ if(S.dev){ await setField(92, 1); log("LED test flash triggered (2s)"); } };
$("#rfSurvey").onclick=()=>manualSurveyRf();
$("#rfBuilder").onclick=()=>manualJournalBuilderRf();
$("#rfJournalClear").onclick=()=>clearJournalRf();
$("#rfChannelSet").onchange=e=>changeRfChannelSet(e.target.value);
$("#rfDisablePoor").onclick=()=>disablePoorRfChannels();
for(const sel of document.querySelectorAll("select.chord")){
  sel.addEventListener("change", ()=>setField(CHORD_FIELD[+sel.dataset.i], +sel.value));
}
for(const sel of document.querySelectorAll("select.chordD")){
  sel.addEventListener("change", ()=>setField(CHORD_DPAD_FIELD[+sel.dataset.i], +sel.value));
}
// Two-step Mode picker: select a mainline first, then pick a variant when the mainline has multiple.
// Flat mode IDs stay unchanged on the wire (op 0x03) and in mode shortcuts so any variant can still be bound directly.
const WU_YES='<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 22v-5"/><path d="M9 8V2"/><path d="M15 8V2"/><path d="M18 8v5a4 4 0 0 1-4 4h-4a4 4 0 0 1-4-4V8Z"/></svg>';
const WU_NO='<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m19 5 3-3"/><path d="m2 22 3-3"/><path d="M6.3 20.3a2.4 2.4 0 0 0 3.4 0L12 18l-6-6-2.3 2.3a2.4 2.4 0 0 0 0 3.4Z"/><path d="M7.5 13.5 10 11"/><path d="M10.5 16.5 13 14"/><path d="m12 6 6 6 2.3-2.3a2.4 2.4 0 0 0 0-3.4l-2.6-2.6a2.4 2.4 0 0 0-3.4 0Z"/></svg>';
for(const w of document.querySelectorAll(".mode-legend .wu")) w.innerHTML=w.classList.contains("yes")?WU_YES:WU_NO;

document.addEventListener("requestmode",e=>requestModeSwitch(e.detail));
async function requestModeSwitch(m){
  const clean=NO_WEBUSB.has(m);
  const persistOn=!!(S.lastP && S.lastP.length>22 && S.lastP[22]);
  const shortcutsOff=!!(S.lastSw && S.lastSw.length>46 && !(S.lastSw[46]&32));
  const lockoutRisk=clean && persistOn && shortcutsOff;
  // Firmware with blob p[254] bit 7 (JS [252]) runs the same lockout rule itself at every write path and at boot
  // (config.h persistLocksOut), so the panel only warns and reads the result back; older firmware gets field 16 here.
  const fwGuard=!!(S.lastP && S.lastP.length>252 && (S.lastP[252]&0x80));
  const modName=S.lastSw && (S.lastSw[46]&1)?"Quick Access":"all four back paddles";
  let msg="Switch to "+MODE_NAMES[m]+"? The copycat will reboot.";
  if(clean){
    msg+="\n\nNote: Single-HID and console modes drop WebUSB + host-wake, so this panel will disconnect and can't reach the device while it's in this mode. To get back, chord on the controller: hold "+modName+" + A to return to Steam mode.";
  }
  if(lockoutRisk){
    msg+='\n\nWarning: Mode shortcuts are off and "Remember last mode" is on. Switching to a mode without WebUSB would leave no way back to this panel, so "Remember last mode" will be turned off automatically (replug the puck to return to Steam mode).';
  }
  // Right after a flash or a mode switch the panel reconnects before the puck has settled, and a command sent
  // then can be lost; the first status blob shows it is ready. A switch that lands reboots the puck within a
  // second, so a link still up after a few seconds means it did not.
  if(!S.dev || !S.blobSeen){ alert(i18nDialog("The puck is still starting up. Try again once the panel shows its status.")); return; }
  if(!confirm(i18nDialog(msg))) return;
  if(lockoutRisk && !fwGuard){
    await setField(16, 0);
    log("Remember last mode disabled automatically before switching to a no-WebUSB mode");
  }
  const dev=S.dev;
  S.leftPanel=clean;
  const ok=await command([0x03, m]);
  if(!ok){ S.leftPanel=false; alert(i18nDialog("The mode switch didn't reach the puck. Try again.")); return; }
  log("mode switch requested — device will reboot");
  setTimeout(()=>{ if(S.dev===dev){ log("mode switch: the puck did not reboot", {level:"error"}); alert(i18nDialog("The puck didn't switch modes. Try again.")); } }, 4000);
}

function makeWuIcon(web){
  const wu=document.createElement("span");
  wu.className="wu "+(web?"yes":"no");
  wu.innerHTML=web?WU_YES:WU_NO;
  wu.title=web?"WebUSB: the panel stays connected":"No WebUSB: the panel disconnects in this mode";
  return wu;
}

function decorateModeBtn(b, m, label){
  b.textContent="";
  const lbl=document.createElement("span"); lbl.className="mlabel"; lbl.textContent=label;
  b.append(lbl, makeWuIcon(!NO_WEBUSB.has(m)));
}

function initModePicker(){
  const groupsHost=$("#modeGroups"), varHost=$("#modeVariants");
  if(!groupsHost || !varHost) return;
  groupsHost.textContent="";
  const familyGroups=new Map();
  const familyBoxes=new Map();
  const mlButtons=new Map();
  let lastVarKey="";
  const defaultDescMode=()=>{
    const active=S.lastP ? S.lastP[1] : 0;
    if(S.selectedMainline){
      const ml=MODE_MAINLINES.find(x=>x.id===S.selectedMainline);
      if(ml){
        const avail=ml.modes.filter(modeAvailable);
        if(avail.length) return avail.includes(active) ? active : avail[0];
      }
    }
    return active;
  };
  const previewMode=m=>{ S.hoveredMode=m; showModeDesc(m); };
  // Restore description only when the pointer leaves the whole mode picker area,
  // avoiding flicker while crossing the gap between mainline and variant buttons.
  groupsHost.addEventListener("mouseleave", ()=>{ S.hoveredMode=null; showModeDesc(defaultDescMode()); });
  groupsHost.addEventListener("focusout", e=>{
    if(!groupsHost.contains(e.relatedTarget)){ S.hoveredMode=null; showModeDesc(defaultDescMode()); }
  });

  for(const ml of MODE_MAINLINES){
    let box=familyBoxes.get(ml.family);
    if(!box){
      const grp=document.createElement("div"); grp.className="mode-group";
      const h=document.createElement("div"); h.className="colhead"; h.textContent=ml.family;
      box=document.createElement("div"); box.className="modes";
      grp.append(h, box);
      groupsHost.appendChild(grp);
      familyGroups.set(ml.family, grp);
      familyBoxes.set(ml.family, box);
    }
    const b=document.createElement("button");
    b.className="modebtn";
    b.dataset.mainline=ml.id;
    b.dataset.mode=ml.modes[0];
    b.onclick=()=>{
      const avail=ml.modes.filter(modeAvailable);
      if(avail.length<=1){
        S.selectedMainline=null;
        requestModeSwitch(avail[0] ?? ml.modes[0]);
      } else {
        S.selectedMainline=(S.selectedMainline===ml.id) ? null : ml.id;
        syncModePicker(S.lastP ? S.lastP[1] : 0);
        showModeDesc(defaultDescMode());
      }
    };
    b.onmouseenter=b.onfocus=()=>{
      const cur=S.lastP ? S.lastP[1] : -1;
      previewMode(ml.modes.includes(cur) ? cur : ml.modes[0]);
    };
    box.appendChild(b);
    mlButtons.set(ml.id, b);
  }

  function syncModePicker(activeMode){
    const activeMl=mainlineForMode(activeMode);
    if(S.selectedMainline){
      const sel=MODE_MAINLINES.find(x=>x.id===S.selectedMainline);
      if(!sel || sel.modes.filter(modeAvailable).length<=1) S.selectedMainline=null;
    }
    const openId=S.selectedMainline || (activeMl && activeMl.modes.filter(modeAvailable).length>1 ? activeMl.id : null);

    for(const ml of MODE_MAINLINES){
      const b=mlButtons.get(ml.id);
      const avail=ml.modes.filter(modeAvailable);
      b.classList.toggle("hide", avail.length===0);
      const isActive=ml.modes.includes(activeMode);
      const isOpen=ml.id===openId && avail.length>1;
      b.classList.toggle("active", isActive);
      b.classList.toggle("selected", isOpen);
      const btnKey=avail.length<=1 ? "1:"+avail[0] : "m:"+avail.length+":"+(isActive?activeMode:-1)+":"+(isOpen?1:0);
      if(b.dataset.renderKey===btnKey) continue;
      b.dataset.renderKey=btnKey;
      if(avail.length<=1){
        const m=avail[0] ?? ml.modes[0];
        b.dataset.mode=m;
        decorateModeBtn(b, m, ml.name);
      } else {
        b.dataset.mode=isActive ? activeMode : avail[0];
        b.textContent="";
        const lbl=document.createElement("span"); lbl.className="mlabel"; lbl.textContent=ml.name;
        const badge=document.createElement("span"); badge.className="mvar";
        if(isActive && ml.variantLabels && ml.variantLabels[activeMode]) badge.textContent=ml.variantLabels[activeMode];
        else { badge.textContent=(isOpen ? "▾ " : "▸ ") + avail.length; badge.dataset.i18nSkip=""; }
        b.append(lbl, badge);
      }
    }

    const openMl=openId ? MODE_MAINLINES.find(x=>x.id===openId) : null;
    const openAvail=openMl ? openMl.modes.filter(modeAvailable) : [];
    const varKey=(openMl ? openMl.id : "") + ":" + activeMode + ":" + openAvail.join(",");
    // Skip rebuilding #modeVariants on routine 500 ms status polls when nothing changed,
    // so hovering a variant button never loses hover or flickers.
    if(varKey===lastVarKey) return;
    lastVarKey=varKey;

    varHost.classList.toggle("hide", openAvail.length<=1);
    varHost.textContent="";
    if(openAvail.length>1){
      // Mount the variant picker directly inside the chosen mainline's family group.
      const hostGrp=familyGroups.get(openMl.family);
      if(hostGrp && varHost.parentElement!==hostGrp) hostGrp.appendChild(varHost);
      const head=document.createElement("div"); head.className="mode-variants-head";
      const title=document.createElement("span"); title.className="colhead"; title.textContent=openMl.name;
      const hint=document.createElement("span"); hint.className="note"; hint.style.margin="0"; hint.textContent="Select a variant to switch";
      head.append(title, hint);
      const row=document.createElement("div"); row.className="modes";
      for(const m of openAvail){
        const vb=document.createElement("button");
        vb.className="modebtn"+(m===activeMode ? " active" : "");
        vb.dataset.mode=m;
        const vlabel=(openMl.variantLabels && openMl.variantLabels[m]) || MODE_NAMES[m];
        decorateModeBtn(vb, m, vlabel);
        vb.onclick=()=>requestModeSwitch(m);
        vb.onmouseenter=vb.onfocus=()=>previewMode(m);
        row.appendChild(vb);
      }
      varHost.append(head, row);
    }
  }

  onModePickerSync(syncModePicker);
  syncModePicker(0);
}
initModePicker();
updateUf2UI();
updateFwGate(); // start gated: stays inert until the first status blob proves the firmware speaks v15+
window.addEventListener("visibilitychange", ()=>{ if(document.visibilityState==="visible" && S.dev) refresh(); });
window.addEventListener("focus", ()=>{ if(S.dev) refresh(); });
initLogView();
initDevSlots();
initI18n();
initLangMenu();
initPwa();
panelShow();
if(!("usb" in navigator)) $("#connectBtn").outerHTML='<b style="color:var(--bad)">WebUSB not supported — use Chrome or Edge.</b>';
else autoConnect(); // reopen an already-authorized puck on load, no picker (first-ever connect still needs the button)
// ?preview: layout checks without a puck (screenshots); exposes the state, nothing is sent
if(new URLSearchParams(location.search).has("preview")) window.__opk = { S, applyBlob, renderSlotTabs, log };
