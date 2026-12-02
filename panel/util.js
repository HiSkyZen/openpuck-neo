import { LOG } from './state.js';

export function fmtDur(s){ s=Math.round(s); return s>=60 ? (Math.floor(s/60)+"m "+(s%60)+"s") : (s+"s"); }
export const $ = s=>document.querySelector(s);
// true while the user is on this control, so the status poll leaves its value alone; a glyph dropdown (panel/
// glyphselect.js) hides its <select>, so it is the dropdown's button that holds the focus
// a control the user is busy with: focused, inside a glyph dropdown that is, or a number box (stepper.js) with a
// press not yet sent
export const held = el=>document.activeElement===el || (!!el.dataset && el.dataset.pending==="1") || (!!el.parentElement && (el.parentElement.classList.contains("gsel") || el.parentElement.classList.contains("stepper")) && el.parentElement.contains(document.activeElement));
// Debug UI gate: developer/diagnostic controls (stability test, clear-stuck-buzz, land-all-0x87) and the
// forensic cards (Hang log, Loop-state trail, Flight recorder) only show with ?debug=true in the URL.
// Everything still RUNS regardless (the trail keeps recording to localStorage, stability auto-resume works)
// -- only the UI is hidden, so adding ?debug=true after an unattended incident still shows the history.
export const DEBUG_UI = new URLSearchParams(location.search).get("debug")==="true";
// Firmware updates are beta: the Firmware update page stays locked until the user accepts the risks there, and
// the choice is kept in this browser. ?beta=true (the old beta-mode link) also unlocks it.
const FWUP_KEY="opk_fwup_enabled";
export function fwupEnabled(){
  if(new URLSearchParams(location.search).get("beta")==="true") return true;
  try{ return localStorage.getItem(FWUP_KEY)==="1"; }catch(e){ return false; }
}
export function setFwupEnabled(on){
  try{ if(on) localStorage.setItem(FWUP_KEY,"1"); else localStorage.removeItem(FWUP_KEY); }catch(e){}
  if(!on){ const u=new URL(location.href); if(u.searchParams.has("beta")){ u.searchParams.delete("beta"); history.replaceState(null,"",u); } }
}
// The level and kind of a line come from its words (or are given): call sites stay one-argument log(msg).
const LOG_ERR=/\b(err(or)?|fail(ed|s|ure)?|refused|couldn't|could not|didn't|did not|cannot|can't|no answer|timed? ?out|bad|invalid|rejected|abort(ed)?|corrupt|crash|hang|wedge)\b|⚠/i;
const LOG_WARN=/\b(warn(ing)?|retry(ing)?|again|stale|too old|predates|not supported|unsupported|skipp(ed|ing)|ignored|lost|dropped|unsaved|missing|stall(ed)?)\b/i;
const LOG_KIND=[["backup",/\b(backup|export|import|clone|restore|bond)/i],["firmware",/\b(flash|firmware|update|uf2|release|dfu|bootloader|image|fwup)/i],
  ["profile",/\b(profile|bind|macro|mapping|map|lizard|paddle|remap|gesture)/i],["rf",/\b(rf|channel|journal|survey|hitch|radio|ambient|handoff)\b/i],
  ["mode",/\bmode\b/i],["conn",/\b(connect|disconnect|reconnect|webusb|serial|usb|device|picker|interface|claim)/i],
  ["device",/\b(led|reset|erase|wipe|reboot|imu|rumble|haptic|controller|battery)/i]];
export function log(m, kind){
  const msg=String(m), level=LOG_ERR.test(msg)?"error":LOG_WARN.test(msg)?"warn":"info";
  const cat=kind||(LOG_KIND.find(([,re])=>re.test(msg))||["other"])[0];
  const e={t:new Date(), level, cat, msg};
  LOG.entries.push(e); if(LOG.entries.length>1000) LOG.entries.splice(0, LOG.entries.length-1000);
  if(LOG.onAdd) LOG.onAdd(e);
}
export function fmtSlider(id,v){ return id==="hapBlockS" ? v+" s" : ""+v; }
export function setSlider(id,v){ const el=$("#"+id); if(document.activeElement!==el){ el.value=v; } $("#"+id+"V").textContent=fmtSlider(id,el.value); }
