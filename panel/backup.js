import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $, log } from './util.js';
import { readBlob, readFrame, send } from './protocol.js';
import { STALE, transact } from './pipe.js';
import { CHORD_DPAD_FIELD } from './status.js';
import { DI_PAD_FIELD0, diPadFlags } from './dinput.js';
import { WAKE_FIELD, sw2Capable, sw2ReadAll, sw2Restore, wakeOn } from './sw2ble.js';
import { HAP_KEYS, PAD_STICK_FIELD0, TYPE_DEFS, hapField, hapValue, lizardHapticsValues } from './types.js';
import { LZ_MAX, lizardCapable, lzReadProfile, lzWriteProfile, readLizard } from './lizard.js';
import { modalDone, modalOpen, modalStage } from './firmware.js';
import { rfBackupSnapshot, rfRestoreEnabled } from './rf.js';
import { jc2SetBackup, jc2SetCapable, jc2SetFieldOk, jc2SetLoad } from './jc2set.js';
import { PSF, PS_XBSX, psReadAll, psRestore } from './profset.js';
import { impCapable, impReadAll, impRestore } from './imptone.js';
import { IMP_PROFILES, impFromGain, impValid } from './impcfg.js';
import { GC_TYPE, JC2_TYPE, LZ_TYPE, QAM_SELECT_FIELD0, QAM_SELECT_INDEX0, XBSX_TYPE, gcProfilesCapable, jc2ProfilesCapable, profilesCapable, profilesLoad, xbsxProfilesCapable } from './profiles.js';

// ---- Backup / clone ----
// A backup file is { magic, version, bonds[4], config{} }. bonds come from the 0x09 export (0xA7 frame); the
// config fields come from the status blob the panel already reads. Restoring replays every setting via the
// normal 0x02 setters, then sends the 0x0D bond-import which writes the pairings, applies the mode and reboots.
function hexEnc(arr){ return [...arr].map(x=>x.toString(16).padStart(2,"0")).join(""); }
function hexDec(h){ const a=[]; if(!h) return a; for(let i=0;i+1<h.length;i+=2) a.push(parseInt(h.substr(i,2),16)); return a; }
export function buildBackup(p, bp){
  const mask=bp[1], bonds=[];
  for(let s=0;s<4;s++){ const rec=bp.slice(2+s*24, 2+s*24+24);
    bonds.push({slot:s, used:!!((mask>>s)&1), rec:hexEnc(rec)}); }
  const types=[];
  for(let et=0; et<TYPE_DEFS.length; et++){ const q=73+et*9;
    const t={back:[p[q],p[q+1],p[q+2],p[q+3]], qam:p[q+4], abSwap:p[q+5], pad:p[q+6], led:p[q+7], rumble:p[q+8]};
    // pad->stick mapping only exists from protocol v20; omit on older pucks so a restore can't replay defaults
    if(p[0]>=21 && p.length>192) t.padStick=[p[185+et*2],p[186+et*2]];
    if(p[0]>=25 && p.length>213) t.rumbleScale=p[210+et]*2;
    if(p[0]>=30) HAP_KEYS.forEach(([key],k)=>{ t[key]=hapValue(p,k,et); });
    if(p.length>QAM_SELECT_INDEX0+et) t.qamSelect=p[QAM_SELECT_INDEX0+et];
    types.push(t); }
  const cfg={ mode:p[1], mDiv:p[2], mFric:p[3], persistMode:p[22], chord:[p[23],p[24],p[25]], types };
  // D-pad chords only exist from protocol v18, the Switch gyro mapping from v19; omit the keys entirely on
  // older pucks so a restore doesn't replay defaults over a newer puck's real settings. (Backups from before
  // those settings existed carry rumble/swProRate/swGyro10 keys instead — now-removed settings, ignored.)
  if(p[0]>=18 && p.length>183) cfg.chordD=[p[180],p[181],p[182],p[183]];
  if(p[0]>=19 && p.length>184) cfg.swGyroLegacy=p[184];
  if(p.length>179) cfg.emulateSteamMachine=((p[179]===0xEE || (p.length>197 && p[197]===0xEE))?0xEE:0);
  if(p.length>=201){
    cfg.ledMode=p[197]; cfg.ledPinA=p[198]; cfg.ledPinB=p[199]; cfg.ledPolarity=p[200];
    if(p.length>=202) cfg.ledModeB=p[201];
    if(p.length>=203) cfg.ledPolarityB=p[202];
  }
  if(p[0]>=21 && p.length>=194) cfg.rumbleScale=p[51]*2;
  if(S.lastSw){
    cfg.swDpadHaptics=S.lastSw[38]; cfg.hdPadScale=S.lastSw[40]*2;
    cfg.swQamSelect=S.lastSw[45]; cfg.shortcutFlags=S.lastSw[46];
    // the Switch type's digital ZL/ZR: [click, point %], on firmware that has them
    if(S.lastSw[1]) cfg.swDigTrig=[S.lastSw[1]-1, S.lastSw[2]];
  }
  // DirectInput trackpad centering [on lift, on click], on firmware that has it (blob p[255], fields 234/235)
  const dip=diPadFlags(p); if(dip!==null) cfg.dinputPads=[dip&1, dip>>1];
  // the Switch 2 console wake (field 236), and the Switch 2 pairings: they only fit this same puck
  const wk=wakeOn(p); if(wk!==null) cfg.ns2Wake=wk;
  if(S.sw2Backup && S.sw2Backup.length) cfg.sw2Pairings=S.sw2Backup;
  // Lizard trackpad haptics: Trackpad haptics, click strength, tick spacing, tick strength (fields 156..159)
  const lzh=lizardHapticsValues(S.lastSw); if(lzh) cfg.lizardHaptics=lzh;
  // version 2: include the lizard map so it survives a backup/restore cycle.
  // Guard on !lizardBusy to avoid a race with the one-shot lazy load (lizardExchange sets
  // lizardBusy while the initial 0x11 fetch is in flight); if the load is still pending the
  // map snapshot would be empty, which would incorrectly clear bindings on restore.
  if(S.lizardLoaded && lizardCapable() && !S.lizardBusy)
    cfg.lizardMap=S.lizardBindings.map(b=>({outType:b.outType,od:b.od.slice(),trig:b.trig>>>0,hold:b.hold>>>0}));
  // version 3: the mapping profiles (status v30+), read by exportBackup just before. The per-type back / qam /
  // abSwap / padStick keys above still describe the active profile, for a panel or puck without profiles.
  if(p[0]>=30 && S.profiles.slice(0,TYPE_DEFS.length).every(Boolean) && S.gesture){
    cfg.profiles=S.profiles.slice(0,TYPE_DEFS.length).map(t=>({active:t.active, maps:t.maps.map(m=>m.slice()), pads:t.pads.map(x=>x.slice())}));
    cfg.profileGesture={...S.gesture};
    // Joy-Con 2 and Xbox Series X own profiles, on firmware that has them
    const j=S.profiles[JC2_TYPE];
    if(jc2ProfilesCapable() && j) cfg.jc2Profiles={active:j.active, maps:j.maps.map(m=>m.slice()), pads:j.pads.map(x=>x.slice())};
    const x=S.profiles[XBSX_TYPE];
    if(xbsxProfilesCapable() && x) cfg.xbsxProfiles={active:x.active, maps:x.maps.map(m=>m.slice()), pads:x.pads.map(x=>x.slice())};
    const g=S.profiles[GC_TYPE];
    if(gcProfilesCapable() && g) cfg.gcProfiles={active:g.active, maps:g.maps.map(m=>m.slice()), pads:g.pads.map(x=>x.slice())};
  }
  // Joy-Con 2 mode's own haptics, gyro and other settings, as [Switch field, value] pairs (read by exportBackup)
  const j2=jc2SetBackup();
  if(j2) cfg.jc2Settings=j2;
  // the three Lizard profiles' bindings, read by exportBackup; lizardMap above then stands for the one in use
  const lzp=S.profiles[LZ_TYPE];
  if(p[0]>=30 && lzp && Array.isArray(S.lizardProfileMaps) && S.lizardProfileMaps.length===lzp.count){
    const copy=m=>m.map(b=>({outType:b.outType,od:b.od.slice(),trig:b.trig,hold:b.hold}));
    cfg.lizardProfiles={active:lzp.active, maps:S.lizardProfileMaps.map(copy)};
    cfg.lizardMap=copy(S.lizardProfileMaps[lzp.active]).map(b=>({...b,trig:b.trig>>>0,hold:b.hold>>>0}));
  }
  // RF channel data (v2 RF status only); older files simply lack the key
  const rf=rfBackupSnapshot(); if(rf) cfg.rf=rf;
  // per-profile settings (profset.js): [kind][profile][field], read by exportBackup
  if(Array.isArray(S.profsetBackup)) cfg.profileSettings=S.profsetBackup;
  if(Array.isArray(S.impTonesBackup)) cfg.impulseTones=S.impTonesBackup;
  return { magic:"openpuck-backup", version:(cfg.profiles?3:cfg.lizardMap?2:1), bonds, config:cfg };
}
function downloadBackup(obj){
  const ts=new Date().toISOString().slice(0,19).replace(/[:T]/g,"-");
  const a=document.createElement("a");
  a.href=URL.createObjectURL(new Blob([JSON.stringify(obj,null,2)],{type:"application/json"}));
  a.download="openpuck-backup-"+ts+".json"; a.click();
}
export async function exportBackup(){
  if(!S.dev){ log("not connected", {level:"warn"}); return; }
  S.backupBusy=true;
  try{ await transact(async()=>{
    // grab a fresh config snapshot, then the bond dump
    await send([0x01]); const cfg=await readBlob(); if(cfg) S.lastP=cfg;
    if(!S.lastP){ log("export: no config snapshot yet — wait a second and retry"); return; }
    await send([0x09]);
    let bp=null;
    for(let t=0; t<8 && !bp; t++) bp=await readFrame(0xA7, 2+4*24);
    if(!bp){ log("export: no bond data (firmware too old for 0x09 export — reflash)"); return; }
    S.lizardProfileMaps=null; S.profsetBackup=null; S.impTonesBackup=null; S.sw2Backup=null;
    if(sw2Capable() && !(S.sw2Backup=await sw2ReadAll())){ log("export: could not read the Switch 2 pairings — retry"); return; }
    if(profilesCapable()){
      S.profsetBackup=await psReadAll();
      if(impCapable() && !(S.impTonesBackup=await impReadAll())){ log("export: could not read the impulse trigger settings — retry"); return; }
      for(let et=0;et<=LZ_TYPE;et++) if(!await profilesLoad(et,true)){ log("export: could not read the mapping profiles — retry"); return; }
      if(jc2ProfilesCapable() && !await profilesLoad(JC2_TYPE,true)){ log("export: could not read the mapping profiles — retry"); return; }
      if(xbsxProfilesCapable() && !await profilesLoad(XBSX_TYPE,true)){ log("export: could not read the mapping profiles — retry"); return; }
      if(gcProfilesCapable() && !await profilesLoad(GC_TYPE,true)){ log("export: could not read the mapping profiles — retry"); return; }
      if(jc2SetCapable() && !await jc2SetLoad(true)){ log("export: could not read the Joy-Con 2 settings — retry"); return; }
      if(lizardCapable()){
        const maps=[];
        try{ for(let i=0;i<S.profiles[LZ_TYPE].count;i++) maps.push(await lzReadProfile(i)); S.lizardProfileMaps=maps; }
        catch(e){ log("export: could not read the Lizard profiles — retry ("+e.message+")"); return; }
        finally{ await profilesLoad(LZ_TYPE,true); }
      }
    }
    const backup=buildBackup(S.lastP, bp);
    downloadBackup(backup);
    const n=backup.bonds.filter(b=>b.used).length;
    log("exported backup — "+n+" bonded controller slot(s) + all settings");
  }); } finally { S.backupBusy=false; }
}
export async function importBackup(file){
  if(!S.dev){ log("not connected", {level:"warn"}); return; }
  let obj; try{ obj=JSON.parse(await file.text()); }
  catch(e){ log("import: not valid JSON", {level:"error"}); return; }
  if(obj.magic!=="openpuck-backup" || !obj.bonds || !obj.config){ log("import: unrecognized backup file", {level:"error"}); return; }
  const hc=obj.config;
  // swProfiles (removed feature) in older backups is ignored
  // rumbleStyle / rumblePresets / strengthSteps / rumbleSlot / strengthSlots (removed settings) in older
  // backups are ignored
  const swKeys=["swDpadHaptics","hdPadScale","swQamSelect","shortcutFlags"];
  if((swKeys.some(k=>hc[k]!==undefined) || (Array.isArray(hc.types) && hc.types.some(t=>Array.isArray(t.padStick) && t.padStick.some(v=>v===3||v===4)))) && !S.lastSw){
    log("import: Switch Pro trackpad D-pad / HD rumble / shortcut settings require firmware with blob v23+", {level:"error"});return;
  }
  const isInt=(v,lo,hi)=>Number.isInteger(v) && v>=lo && v<=hi;
  if(hc.rumbleScale!==undefined && (!isInt(hc.rumbleScale,10,500) || !S.lastP || S.lastP[0]<21)){ log("import: invalid or unsupported rumble strength");return; }
  if(Array.isArray(hc.types) && hc.types.some(t=>t && t.rumbleScale!==undefined && (!isInt(t.rumbleScale,10,500) || t.rumbleScale%2))){ log("import: invalid per-type rumble strength");return; }
  if(Array.isArray(hc.types) && hc.types.some(t=>t && HAP_KEYS.some(([key,lo,hi])=>t[key]!==undefined && !isInt(t[key],lo,hi)))){ log("import: invalid per-type haptic setting");return; }
  if(Array.isArray(hc.types) && hc.types.some(t=>t && t.qamSelect!==undefined && !isInt(t.qamSelect,0,20))){ log("import: invalid Quick Access + Select target");return; }
  if((hc.swDpadHaptics!==undefined && !isInt(hc.swDpadHaptics,0,1)) ||
     (hc.hdPadScale!==undefined && (!isInt(hc.hdPadScale,0,500) || hc.hdPadScale%2)) ||
     (hc.swQamSelect!==undefined && !isInt(hc.swQamSelect,0,20)) ||
     (hc.shortcutFlags!==undefined && !isInt(hc.shortcutFlags,0,127)) ||
     (hc.swDigTrig!==undefined && !(Array.isArray(hc.swDigTrig) && hc.swDigTrig.length===2 && isInt(hc.swDigTrig[0],0,1) && isInt(hc.swDigTrig[1],5,95)))){
    log("import: invalid Switch Pro / HD rumble / shortcut settings");return;
  }
  const byte=v=>isInt(v,0,255);
  const profOk=t=>t && isInt(t.active,0,2) &&
       Array.isArray(t.maps) && t.maps.length===3 && t.maps.every(m=>Array.isArray(m) && m.every(byte)) &&
       Array.isArray(t.pads) && t.pads.length===3 && t.pads.every(x=>Array.isArray(x) && x.length===2 && x.every(byte));
  if(hc.profiles!==undefined && !(Array.isArray(hc.profiles) && hc.profiles.length<=TYPE_DEFS.length && hc.profiles.every(profOk)) ||
     (hc.jc2Profiles!==undefined && !profOk(hc.jc2Profiles)) ||
     (hc.xbsxProfiles!==undefined && !profOk(hc.xbsxProfiles)) ||
     (hc.gcProfiles!==undefined && !profOk(hc.gcProfiles)) ||
     (hc.profileSettings!==undefined && !(Array.isArray(hc.profileSettings) && hc.profileSettings.length<=8 &&
       hc.profileSettings.every(k=>Array.isArray(k) && k.length<=3 && k.every(r=>Array.isArray(r) && r.length<=255 && r.every(byte))))) ||
     (hc.impulseTones!==undefined && !(Array.isArray(hc.impulseTones) && hc.impulseTones.length===IMP_PROFILES && hc.impulseTones.every(impValid))) ||
     (hc.jc2Settings!==undefined && !(Array.isArray(hc.jc2Settings) && hc.jc2Settings.every(x=>Array.isArray(x) && x.length===2 && x.every(byte)))) ||
     (hc.profileGesture!==undefined && !(hc.profileGesture && [hc.profileGesture.enabled,hc.profileGesture.prev,hc.profileGesture.next].every(byte))) ||
     (hc.lizardProfiles!==undefined && !(hc.lizardProfiles && isInt(hc.lizardProfiles.active,0,2) && Array.isArray(hc.lizardProfiles.maps) &&
       hc.lizardProfiles.maps.length===3 && hc.lizardProfiles.maps.every(m=>Array.isArray(m) && m.length<=LZ_MAX &&
       m.every(b=>b && isInt(b.outType,0,255) && Array.isArray(b.od) && b.od.length<=7 && b.od.every(byte) && isInt(b.trig,0,2**40-1) && isInt(b.hold,0,2**40-1)))))){
    log("import: invalid mapping profiles");return;
  }
  const LZH_RANGE=[2,31,4,31];
  if(hc.lizardHaptics!==undefined && !(Array.isArray(hc.lizardHaptics) && hc.lizardHaptics.length===4 && hc.lizardHaptics.every((v,k)=>isInt(v,0,LZH_RANGE[k])))){
    log("import: invalid Lizard trackpad haptics");return;
  }
  if(hc.rf!==undefined && !(hc.rf && Array.isArray(hc.rf.enabled) && hc.rf.enabled.length===5 && hc.rf.enabled.every(v=>isInt(v,0,255)))){
    log("import: invalid RF channel data");return;
  }
  const bondedN=obj.bonds.filter(b=>b.used).length;
  if(!confirm(i18nDialog("Restore this backup onto the CONNECTED puck (serial "+(S.dev.serialNumber||"?")+")?\n\nMake sure this is the TARGET puck, not the one you exported from — the panel only talks to the puck you last connected.\n\nThis OVERWRITES its "+bondedN+" controller pairing(s) and ALL settings, then reboots it.\n\nResult: any controller paired to the original puck will connect to this one with no re-pairing."))) return;
  log("importing onto puck "+(S.dev.serialNumber||"?"));
  S.backupBusy=true;
  // Blocking progress modal (same surface the firmware updater uses): covers the page so nothing else can be
  // driven while the import replays every setting onto the puck, then closes on Done / on error.
  modalOpen("Restore backup");
  const c=obj.config;
  // Pre-count every write so the bar tracks real progress: settings (6 base fields, + 4 D-pad chords and the
  // Switch gyro mapping when the backup carries them), per-type config (9 each), the lizard bindings, 4 bond
  // slots, and the final commit.
  const typeN=Array.isArray(c.types)?Math.min(c.types.length,4):0;
  // with profiles on both sides every Lizard profile is restored, else the one map older backups carry
  const lzProfiles=!!(c.lizardProfiles && profilesCapable() && lizardCapable());
  const lizardN=lzProfiles?c.lizardProfiles.maps.reduce((n,m)=>n+Math.min(m.length,LZ_MAX),0)+1
    :(Array.isArray(c.lizardMap) && lizardCapable())?Math.min(c.lizardMap.length,LZ_MAX):0;
  const ledN=(c.ledMode!==undefined?1:0)+(c.ledPinA!==undefined?1:0)+(c.ledPinB!==undefined?1:0)+(c.ledPolarity!==undefined?1:0);
  const baseN=6 + (Array.isArray(c.chordD)?4:0) + (c.swGyroLegacy!==undefined?1:0) + (c.emulateSteamMachine!==undefined?1:0) + ledN;
  const padStickN=Array.isArray(c.types)?c.types.slice(0,typeN).filter(t=>Array.isArray(t.padStick)).length*2:0;
  // mapping profiles go through their own ops when both the backup and this puck have them; the per-type
  // mapping fields would only reach the active profile, so they are skipped then
  const profN=(Array.isArray(c.profiles) && profilesCapable())?c.profiles.length:0;
  // [type, profiles] to restore: the controller types, then Joy-Con 2's where both sides have them
  const profList=profN?c.profiles.map((t,et)=>[et,t]):[];
  if(profN && c.jc2Profiles && jc2ProfilesCapable()) profList.push([JC2_TYPE,c.jc2Profiles]);
  if(profN && c.xbsxProfiles && xbsxProfilesCapable()) profList.push([XBSX_TYPE,c.xbsxProfiles]);
  if(profN && c.gcProfiles && gcProfilesCapable()) profList.push([GC_TYPE,c.gcProfiles]);
  const hapN=(S.lastP && S.lastP[0]>=30 && Array.isArray(c.types))?c.types.slice(0,typeN).reduce((n,t)=>n+HAP_KEYS.filter(([key])=>t && t[key]!==undefined).length,0):0;
  const qamN=(S.lastP && S.lastP.length>QAM_SELECT_INDEX0 && Array.isArray(c.types))?c.types.slice(0,typeN).filter((t,et)=>t && t.qamSelect!==undefined && S.lastP.length>QAM_SELECT_INDEX0+et).length:0;
  // a puck without the Lizard trackpad haptics skips them, like the other settings it doesn't have
  const lzhN=(c.lizardHaptics && lizardHapticsValues(S.lastSw))?4:0;
  // the Switch type's digital ZL/ZR, where this puck has them (a backup from before has none)
  const digTrigN=(Array.isArray(c.swDigTrig) && S.lastSw && S.lastSw[1])?2:0;
  // DirectInput trackpad centering, where this puck has it
  const wakeN=(c.ns2Wake!==undefined && S.lastP && wakeOn(S.lastP)!==null)?1:0;
  const dipN=(Array.isArray(c.dinputPads) && S.lastP && diPadFlags(S.lastP)!==null)?2:0;
  // Joy-Con 2 mode's own settings where both sides have them; a field this puck doesn't know is skipped
  const jc2SetList=(Array.isArray(c.jc2Settings) && jc2SetCapable())?c.jc2Settings.filter(([f])=>jc2SetFieldOk(f)):[];
  const total=jc2SetList.length + wakeN + dipN + digTrigN + lzhN + baseN + typeN*9 + padStickN + hapN + qamN + profList.length*4 + (profN && c.profileGesture?1:0) + lizardN + 4 + 1 + (c.swDpadHaptics!==undefined?1:0) + (c.rumbleScale!==undefined?1:0) + (c.hdPadScale!==undefined?1:0) + (c.swQamSelect!==undefined?1:0) + (c.shortcutFlags!==undefined?1:0);
  let step=0, stage="";
  const tick=()=>modalStage(stage, Math.min(99,Math.floor(step*100/total)));
  try{ const ran=await transact(async()=>{
    // Capability probe: the connected puck MUST run firmware new enough to answer 0x09 with a 0xA7 frame,
    // otherwise it will silently ignore the 0x0D bond-import below. This is the #1 import failure: the panel
    // is connected to a puck still on old firmware. Catch it loudly instead of "nothing happened".
    modalStage("Checking puck firmware", null);
    await send([0x09]);
    let probe=null; for(let t=0;t<8 && !probe;t++) probe=await readFrame(0xA7, 2+4*24);
    if(!probe){
      log("import ABORTED — the connected puck does not support import (old firmware).");
      modalDone(false, "This puck's firmware is too old to import a backup. Flash it with the latest "
        +"OpenPuck build (the same one that produced the export), reconnect, then import again.", "Import failed");
      return;
    }
    // Every step is a write-then-read transaction (same shape as the proven 0x02 sliders): the firmware acks
    // each with a status blob, which we read back to keep the OUT pipe flowing and naturally pace the writes.
    const w=async(bytes)=>{ await send(bytes); await readBlob(); step++; tick(); };
    const sf=async(f,v)=>{ await w([0x02, f, (v|0)&0xff]); };
    // replay every setting (each persists; none reboot). mode is applied by the 0x0E commit below.
    stage="Restoring settings"; tick();
    await sf(1,c.mDiv); await sf(2,c.mFric); await sf(16,c.persistMode?1:0);
    await sf(17,c.chord[0]); await sf(18,c.chord[1]); await sf(19,c.chord[2]);
    // absent in backups taken before the D-pad chords existed (or from a pre-v18 puck) -- skip, don't default
    if(Array.isArray(c.chordD)) for(let i=0;i<4;i++) await sf(CHORD_DPAD_FIELD[i], c.chordD[i]);
    // Switch Pro gyro mapping (v19+ backups only). Backups also carry rumble/swProRate/swGyro10 from the
    // removed settings; those fields no longer exist on the puck, so they are not replayed.
    if(c.swGyroLegacy!==undefined) await sf(38, c.swGyroLegacy?1:0);
    if(c.emulateSteamMachine!==undefined) await sf(29, c.emulateSteamMachine==0xEE?0xEE:0);
    if(c.ledMode!==undefined) await sf(32, c.ledMode);
    if(c.ledPinA!==undefined) await sf(33, c.ledPinA);
    if(c.ledPinB!==undefined) await sf(90, c.ledPinB);
    if(c.ledPolarity!==undefined) await sf(91, c.ledPolarity);
    if(c.ledModeB!==undefined) await sf(93, c.ledModeB);
    if(c.ledPolarityB!==undefined) await sf(94, c.ledPolarityB);
    // per-type rumble (protocol v25) when both the backup and this puck have it
    const typeRumble=S.lastP && S.lastP[0]>=25, typeRumbleDone=typeRumble && typeN>0 && c.types.some(t=>t && t.rumbleScale!==undefined);
    // c.types is absent in some very old backups created before per-type paddle/haptic config
    // was added to the panel export; guard so a missing field never crashes the import mid-flight.
    if(typeN){
      for(let et=0; et<typeN; et++){ const t=c.types[et], mapped=et<profN;
        if(mapped) step+=6+(Array.isArray(t.padStick)?2:0);
        else{
          for(let k=0;k<4;k++) await sf(40+et*9+k, t.back[k]);
          await sf(40+et*9+4, t.qam); await sf(40+et*9+5, t.abSwap?1:0);
        }
        await sf(40+et*9+6, t.pad===2?2:(t.pad?1:0)); await sf(40+et*9+7, t.led);
        await sf(40+et*9+8, t.rumble!==undefined?t.rumble:1);
        if(!mapped && Array.isArray(t.padStick)){ await sf(PAD_STICK_FIELD0+et*2, t.padStick[0]); await sf(PAD_STICK_FIELD0+et*2+1, t.padStick[1]); }
        if(typeRumble && t.rumbleScale!==undefined) await sf(108+et, t.rumbleScale/2);
        if(S.lastP && S.lastP[0]>=30) for(let k=0; k<HAP_KEYS.length; k++){ const v=t[HAP_KEYS[k][0]]; if(v!==undefined) await sf(hapField(k,et), v); }
        if(t.qamSelect!==undefined && S.lastP && S.lastP.length>QAM_SELECT_INDEX0+et) await sf(QAM_SELECT_FIELD0+et, t.qamSelect); }
      log("settings replayed ("+(baseN+typeN*9)+" fields)");
    } else { log("settings replayed ("+baseN+" fields — no per-type config in this backup)"); }
    if(c.swDpadHaptics!==undefined) await sf(230,c.swDpadHaptics);
    // per-type strengths (v25) already restored the active type's; the legacy global one would overwrite it
    if(!typeRumbleDone && c.rumbleScale!==undefined) await sf(22,Math.round(c.rumbleScale/2));
    if(c.hdPadScale!==undefined) await sf(231,c.hdPadScale/2);
    if(c.swQamSelect!==undefined)await sf(239,c.swQamSelect);
    if(c.shortcutFlags!==undefined)await sf(240,c.shortcutFlags);
    if(digTrigN){ await sf(190,c.swDigTrig[0]); await sf(191,c.swDigTrig[1]); }
    if(wakeN) await sf(WAKE_FIELD, c.ns2Wake?1:0);
    if(dipN) for(let k=0;k<2;k++) await sf(DI_PAD_FIELD0+k, c.dinputPads[k]?1:0);
    if(lzhN) for(let k=0;k<4;k++) await sf(156+k, c.lizardHaptics[k]);
    for(const [f,v] of jc2SetList){ await send([0x46, f, v]); await readFrame(0xBD, 2, 384); step++; tick(); }
    if(profN){
      stage="Restoring mapping profiles"; tick();
      // Each op answers with the type's 0xB0 frame. Only what differs from the puck is sent: a full restore is
      // 3 x 24 entries per type, one round trip each.
      const op=async bytes=>{ await send(bytes); return readFrame(0xB0, 5, 384); };
      let n=0;
      for(const [et,t] of profList){
        const cur=await op([0x2C, et]);
        if(!cur || cur[3]!==3){ throw new Error("the puck did not send its mapping profiles"); }
        const ns=cur[4], per=ns+2;
        for(let i=0;i<3;i++){
          const b=5+i*per;
          for(let src=0; src<Math.min(ns,t.maps[i].length); src++) if(cur[b+src]!==t.maps[i][src]){ await op([0x2D, et, i, src, t.maps[i][src]]); n++; }
          for(let pad=0;pad<2;pad++) if(cur[b+ns+pad]!==t.pads[i][pad]){ await op([0x31, et, i, pad, t.pads[i][pad]]); n++; }
          step++; tick();
        }
        if(cur[2]!==t.active){ await op([0x30, et, t.active]); n++; }
        step++; tick();
      }
      if(c.profileGesture){ const g=c.profileGesture; await op([0x33, 0, g.enabled?1:0, g.prev, g.next]); n++; step++; tick(); }
      log("mapping profiles restored ("+profList.length+" controller types, "+n+" changes)");
    }
    // restore the lizard map if the backup includes it (version 2+) and the puck speaks v16+.
    // pre-lizard-map backups simply lack c.lizardMap; skip silently so they still import cleanly.
    if(lzProfiles){
      stage="Restoring Lizard profiles"; tick();
      const lp=c.lizardProfiles;
      for(let i=0;i<lp.maps.length;i++){
        const got=await lzWriteProfile(i, lp.maps[i].slice(0,LZ_MAX));
        step+=Math.min(lp.maps[i].length,LZ_MAX); tick();
        if(got.length!==Math.min(lp.maps[i].length,LZ_MAX)) throw new Error("Lizard profile "+(i+1)+" did not save");
      }
      await send([0x30, LZ_TYPE, lp.active]); await readFrame(0xB0, 5, 384); step++; tick();
      log("Lizard profiles restored");
    } else if(lizardN){
      stage="Restoring button map"; tick();
      const map=c.lizardMap.slice(0,LZ_MAX);
      await send([0x13, map.length&0xff]); // begin edit (set count)
      for(let i=0;i<map.length;i++){
        const b=map[i], od=(b.od||[]).slice(0,7); while(od.length<7) od.push(0);
        const t=(b.trig||0)>>>0, h=(b.hold||0)>>>0;
        await send([0x12, i, (b.outType||0)&0xff, ...od.map(x=>(x||0)&0xff),
          t&0xff,(t>>>8)&0xff,(t>>>16)&0xff,(t>>>24)&0xff,
          h&0xff,(h>>>8)&0xff,(h>>>16)&0xff,(h>>>24)&0xff]);
        step++; tick();
      }
      await send([0x14]); // commit + persist to flash
      await readLizard(); // drain the 0xAA echo so the pipe is clean for bond writes
      log("Lizard map restored — "+map.length+" bindings");
    }
    // per-profile settings last: the older fields above land in the active profile's record, which this sets
    if(Array.isArray(c.profileSettings)){
      stage="Restoring profile settings"; tick();
      const r=await psRestore(c.profileSettings, tick);
      if(r) log("profile settings restored — "+r[0]+" changed"+(r[1]?", "+r[1]+" not used by this firmware":""));
      else log("profile settings not restored (this firmware keeps one set for every profile)");
    }
    // a backup from before the tones carries one impulse strength for both actuators: the trackpads take its level
    const xbsxRecs=Array.isArray(c.profileSettings) && c.profileSettings[PS_XBSX];
    const tones=c.impulseTones || (xbsxRecs && xbsxRecs.length ? xbsxRecs.map(r=>impFromGain(r[PSF.IMP_GAIN])) : null);
    if(tones && impCapable()){
      const n=await impRestore(tones);
      if(n===null) throw new Error("the impulse trigger settings did not save");
      log("impulse trigger settings restored — "+n+" changed");
    }
    if(Array.isArray(c.sw2Pairings) && sw2Capable()){
      const [n,no]=await sw2Restore(c.sw2Pairings);
      if(n) log("Switch 2 pairings restored — "+n);
      if(no) log("Switch 2 pairings not restored — "+no+" (made on another puck: pair again)", {level:"warn"});
    }
    if(c.rf){
      stage="Restoring RF channel set"; tick();
      if(await rfRestoreEnabled(c.rf.enabled)) log("RF enabled channels restored");
      else log("RF enabled channels not restored (puck lacks RF channel sets, or the journal builder is running)", {level:"warn"});
    }
    // write each bond slot with its own small command [0x0D][slot][used][24-byte rec]
    stage="Restoring controller pairings"; tick();
    let n=0;
    for(let s=0;s<4;s++){
      const b=obj.bonds.find(x=>x.slot===s) || {used:false, rec:""};
      const rec=hexDec(b.rec), r24=new Array(24).fill(0);
      for(let i=0;i<24 && i<rec.length;i++) r24[i]=rec[i];
      const used=(b.used && rec.length===24)?1:0; if(used) n++;
      await w([0x0D, s, used, ...r24]);
    }
    log("wrote "+n+" bond slot(s) — committing + rebooting");
    // commit: persist bonds, apply mode, reboot (no ack — the device reboots)
    stage="Committing + rebooting"; step++; tick();
    await send([0x0E, (c.mode!==undefined?c.mode:0xFF)&0xff]);
    log("import sent — puck is cloning and rebooting. Reconnect after it returns.");
    modalDone(true, "Backup restored — the puck is cloning and rebooting. Reconnect after it returns.");
    return true;
  });
    if(ran===null) throw new Error(STALE);
  } catch(e){
    log("import FAILED — "+e.message);
    modalDone(false, e.message+" — the import stopped partway; reconnect and retry.", "Import failed");
  } finally { S.backupBusy=false; }
}

// ---- Clone from an official Valve puck ----
// The Valve puck answers the bond read Steam itself uses: SET feature report 2 [0xA3], then GET report 2 ->
// [0xA3][0x18][24-byte rec] for that interface's slot (one vendor interface per slot, plus one non-slot
// interface that reads back empty). Only the 8 UUID bytes matter on-air -- the controller connects to any puck
// beaconing its bonded UUID pair -- so the copied record makes this OpenPuck a drop-in for the Valve one.
// The Valve puck is a plain HID device, so it is reached over WebHID: WebUSB cannot claim HID interfaces.
const VALVE_PUCK_HID={vendorId:0x28DE, productId:0x1304, usagePage:0xFF00};
async function readOfficialBonds(){
  // the chooser grants every interface of the picked puck at once, one HIDDevice per interface
  const picked=await navigator.hid.requestDevice({filters:[VALVE_PUCK_HID]});
  if(!picked.length) return null;
  const recs=[];
  for(const d of picked){
    if(!d.collections.some(c=>c.usagePage===0xFF00)) continue;
    try{
      if(!d.opened) await d.open();
      const q=new Uint8Array(63); q[0]=0xA3;
      await d.sendFeatureReport(2, q);
      const v=await d.receiveFeatureReport(2);
      const b=new Uint8Array(v.buffer, v.byteOffset, v.byteLength);
      // Chrome may or may not keep the report-id byte at the front of a feature report
      const o=(b[0]===0xA3) ? 0 : (b[1]===0xA3 ? 1 : -1);
      if(o<0 || b[o+1]!==0x18 || b.length<o+26) continue;
      const rec=Array.from(b.slice(o+2, o+26));
      if(rec.slice(0,8).every(x=>x===0)) continue;
      if(!recs.some(r=>sameBondKey(r,rec))) recs.push(rec);
    }catch(e){ /* an interface without the bond command; the slot interfaces still answer */ }
    finally{ try{ if(d.opened) await d.close(); }catch(e){} }
  }
  return recs;
}
// Read pairings are held in localStorage between the two steps: with one USB port the official puck is
// unplugged before the OpenPuck goes in, and a page reload in between must not lose them.
const CLONE_KEY="opk-clone-recs";
function cloneLoad(){
  try{ const a=JSON.parse(localStorage.getItem(CLONE_KEY)||"[]"); return a.map(hexDec).filter(r=>r.length===24); }
  catch(e){ return []; }
}
function cloneStore(recs){
  try{ if(recs) localStorage.setItem(CLONE_KEY, JSON.stringify(recs.map(hexEnc))); else localStorage.removeItem(CLONE_KEY); }
  catch(e){ log("clone: this browser blocks site storage, so the read pairings can't be kept — allow it and read again"); }
}
export function cloneRender(){
  // Inside the Backup & clone card while an OpenPuck is connected; standalone above the (hidden) panel otherwise,
  // so step 1 still works with only the official puck plugged in.
  const home=S.dev ? $("#backupCard") : $("#cloneHome"), sec=$("#cloneSec");
  if(sec.parentNode!==home) home.appendChild(sec);
  $("#cloneHome").classList.toggle("hide", !!S.dev);
  const recs=cloneLoad(), st=$("#cloneStatus");
  $("#cloneWrite").disabled = !recs.length || !S.dev || S.isDongle;
  $("#cloneForget").classList.toggle("hide", !recs.length);
  if(!recs.length) st.textContent="Nothing read yet.";
  else if(!S.dev) st.textContent="Holding "+recs.length+" pairing(s) from the official puck. Unplug it, plug in the OpenPuck and click Connect.";
  else if(S.isDongle) st.textContent="Holding "+recs.length+" pairing(s) — connect an OpenPuck (not a ReversePuck dongle) to write them.";
  else st.textContent="Holding "+recs.length+" pairing(s) — ready to write to OpenPuck "+(S.dev.serialNumber||"?")+".";
}
export function cloneForget(){ cloneStore(null); cloneRender(); }
// This OpenPuck's slots via the 0x09 bond dump (null = firmware too old to export, so too old to import too).
// Caller holds the pipe.
async function openPuckSlots(){
  await send([0x09]);
  let bp=null; for(let t=0;t<8 && !bp;t++) bp=await readFrame(0xA7, 2+4*24);
  if(!bp) return null;
  const slots=[];
  for(let s=0;s<4;s++) slots.push(((bp[1]>>s)&1) ? Array.from(bp.slice(2+s*24, 2+s*24+24)) : null);
  return slots;
}
const sameBondKey=(a,b)=>a.slice(0,8).every((x,i)=>x===b[i]);
const PICK_HINT=" — with both pucks plugged in the picker lists two identical \"Steam Controller Puck\" entries; read again and pick the other one.";
export async function cloneRead(){
  if(!navigator.hid){ log("clone: this browser has no WebHID — use Chrome or Edge", {level:"error"}); return; }
  let recs;
  try{ recs=await readOfficialBonds(); }
  catch(e){ if(e.name!=="NotFoundError") log("clone: couldn't read the official puck — "+e.message); return; }
  if(!recs) return;
  if(!recs.length){
    log("clone: no controller pairings found on the selected puck"+(S.dev && !S.isDongle ? PICK_HINT : ""), {level:"warn"});
    return;
  }
  // Both pucks share VID/PID and name, so the picker can't tell them apart: catch picking the connected OpenPuck.
  if(S.dev && !S.isDongle){
    S.backupBusy=true;
    let slots=null;
    try{ slots=await transact(openPuckSlots); } finally { S.backupBusy=false; }
    if(slots && recs.every(r=>slots.some(x=>x && sameBondKey(x,r)))){
      log("clone: those are this OpenPuck's own pairings (or they're already cloned)"+PICK_HINT, {level:"warn"});
      return;
    }
  }
  cloneStore(recs);
  log("clone: read "+recs.length+" pairing(s) from the official puck");
  cloneRender();
}
export async function cloneWrite(){
  const recs=cloneLoad();
  if(!S.dev || !recs.length) return;
  S.backupBusy=true;
  try{ await transact(async()=>{
    // the 0x09 bond dump doubles as the capability probe: firmware that can't export can't import (0x0D) either
    const slots=await openPuckSlots();
    if(!slots){ log("clone ABORTED — this OpenPuck's firmware is too old for bond import; update it first"); return; }
    // also what happens when step 1 read this OpenPuck itself (same VID/PID as the Valve puck)
    const todo=recs.filter(r=>!slots.some(x=>x && sameBondKey(x,r)));
    if(!todo.length){
      log("clone: those pairings are already on this OpenPuck — nothing to do");
      cloneStore(null); return;
    }
    const free=[0,1,2,3].filter(s=>!slots[s]);
    if(todo.length>free.length){
      log("clone: needs "+todo.length+" free slot(s) but this OpenPuck has "+free.length+" — remove a pairing first", {level:"error"});
      return;
    }
    if(!confirm(i18nDialog("Copy "+todo.length+" controller pairing(s) onto the CONNECTED OpenPuck (serial "+(S.dev.serialNumber||"?")
      +")?\n\nExisting pairings and settings are kept. The OpenPuck reboots afterwards.\n\n"
      +"Keep the official puck unplugged while using this one: with both powered, they compete for the same controller."))) return;
    modalOpen("Clone from official puck");
    try{
      for(let i=0;i<todo.length;i++){
        modalStage("Writing pairing "+(i+1)+" of "+todo.length, Math.floor(i*100/(todo.length+1)));
        await send([0x0D, free[i], 1, ...todo[i]]); await readBlob();
      }
      modalStage("Committing + rebooting", 99);
      // 0xFF = keep the current mode; the reboot regenerates the session addresses from the new bonds
      await send([0x0E, 0xFF]);
      cloneStore(null);
      log("cloned "+todo.length+" pairing(s) into slot(s) "+free.slice(0,todo.length).join(",")+" — rebooting");
      modalDone(true, "Pairings copied — the OpenPuck is rebooting. Turn the controller on and it connects here.");
    }catch(e){
      log("clone FAILED — "+e.message);
      modalDone(false, e.message+" — reconnect and retry.", "Clone failed");
    }
  }); } finally {
    // polling was paused across the confirm dialog; restart the heartbeat clock so the pause doesn't read as a wedge
    window._lastBlobTs=Date.now();
    S.backupBusy=false; cloneRender();
  }
}
