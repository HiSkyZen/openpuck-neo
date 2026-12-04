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
// A line's level and kind come from its words unless the call gives them: log(msg), log(msg, kind) or
// log(msg, {level, kind}). Levels: error = something failed or the puck hung, warn = an oddity it recovered
// from or an action that needs another try, info = everything expected, including flash saves that pause the
// loop by design. Lines whose wording would mislead the guess pass their level.
const LOG_ERR=/\b(err(or)?|fail(ed|s|ure)?|refused|couldn't|could not|didn't|did not|cannot|can't|no answer|timed? ?out|bad|invalid|rejected|abort(ed)?|corrupt|crash)\b/i;
const LOG_WARN=/\b(warn(ing)?|retry(ing)?|again|stale|too old|predates|not supported|unsupported|skipp(ed|ing)|ignored|lost|dropped|unsaved|missing|stall(ed)?)\b/i;
const LOG_KIND=[["backup",/\b(backup|export|import|clone|restore|bond)/i],["firmware",/\b(flash|firmware|update|uf2|release|dfu|bootloader|image|fwup)/i],
  ["profile",/\b(profile|bind|macro|mapping|map|lizard|paddle|remap|gesture)/i],["rf",/\b(rf|channel|journal|survey|hitch|radio|ambient|handoff)\b/i],
  ["mode",/\bmode\b/i],["conn",/\b(connect|disconnect|reconnect|webusb|serial|usb|device|picker|interface|claim)/i],
  ["device",/\b(led|reset|erase|wipe|reboot|imu|rumble|haptic|controller|battery)/i]];
// the same line again within this long is counted on the last entry instead of added (a repeating poll error)
const LOG_REPEAT_MS=10000;
export function log(m, opt){
  const o=typeof opt==="string" ? {kind:opt} : (opt||{});
  const msg=String(m), level=o.level||(LOG_ERR.test(msg)?"error":LOG_WARN.test(msg)?"warn":"info");
  const cat=o.kind||(LOG_KIND.find(([,re])=>re.test(msg))||["other"])[0];
  const last=LOG.entries[LOG.entries.length-1], now=new Date();
  if(last && last.msg===msg && last.level===level && now-last.t<LOG_REPEAT_MS){
    last.count=(last.count||1)+1; last.t=now;
    if(LOG.onAdd) LOG.onAdd(last, true);
    return;
  }
  const e={t:now, level, cat, msg};
  LOG.entries.push(e); if(LOG.entries.length>1000) LOG.entries.splice(0, LOG.entries.length-1000);
  if(LOG.onAdd) LOG.onAdd(e, false);
}
export function fmtSlider(id,v){ return id==="hapBlockS" ? v+" s" : ""+v; }
export function setSlider(id,v){ const el=$("#"+id); if(document.activeElement!==el){ el.value=v; } $("#"+id+"V").textContent=fmtSlider(id,el.value); }

// A note as the text audit shapes it: a lead sentence, its points as a list, and the rest behind "Details".
// N() builds one; setNote() fills an element with one (or with a plain string), after an optional bold name.
export const N = (lead, items, more) => ({lead, items: items || [], more: more || ""});
export function setNote(el, v, name){
  el.textContent = "";
  if(name){ const b = document.createElement("b"); b.textContent = name; el.append(b, ": "); }
  if(!v || typeof v === "string"){ el.append(v || ""); return el; }
  const lead = document.createElement("span"); lead.className = "note-lead"; lead.textContent = v.lead; el.appendChild(lead);
  if(v.items.length){
    const ul = document.createElement("ul"); ul.className = "note-list";
    for(const t of v.items){ const li = document.createElement("li"); li.textContent = t; ul.appendChild(li); }
    el.appendChild(ul);
  }
  if(v.more){
    const d = document.createElement("details"); d.className = "note-more";
    const sm = document.createElement("summary"); sm.textContent = "Details"; const t = document.createElement("span"); t.textContent = v.more;
    d.append(sm, t); el.appendChild(d);
  }
  return el;
}
