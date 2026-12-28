import { S } from './state.js';
import { $ } from './util.js';

// ---- Advanced page: its tabs ----
// Every tab is always there. One whose settings the puck does not have (or with no puck connected) says what it
// needs instead of showing nothing. The tab is part of the URL hash (#adv-sniffer), which the old addresses of the
// two tools point at.
const TABS = [["rf", "RF channels"], ["sniffer", "RF Sniffer"], ["sw2ble", "Switch 2 BLE"], ["gatt", "Switch 2 GATT"],
  ["pc", "PC & DirectInput"], ["feel", "Feedback & gyro"]];
const KEY = "opk.advTab";
let cur = "rf";
try{ cur = localStorage.getItem(KEY) || cur; }catch(e){ /* storage blocked: the first tab */ }
if(!TABS.some(t => t[0] === cur)) cur = "rf";

const pane = id => $('#pgAdv [data-adv="' + id + '"]');
export const advTab = () => cur;
export const isAdvTab = id => TABS.some(t => t[0] === id);
export function advTabShow(id){
  if(!isAdvTab(id)) return;
  cur = id;
  try{ localStorage.setItem(KEY, id); }catch(e){ /* not remembered */ }
  for(const [t] of TABS) pane(t).classList.toggle("cat-off", t !== id);
  for(const b of document.querySelectorAll("#advTabs .slot-tab")){ b.classList.toggle("active", b.dataset.tab === id); b.setAttribute("aria-selected", b.dataset.tab === id); }
  document.dispatchEvent(new CustomEvent("advtab", { detail: id }));
}
// after anything that shows or hides cards (nav.js syncNav)
export function advTabsSync(){
  for(const [t] of TABS){
    const p = pane(t), need = p.querySelector(".adv-need"); if(!need) continue;
    const any = [...p.querySelectorAll(".card")].some(c => c !== need && !c.classList.contains("hide") && (S.dev || c.classList.contains("tool-ok")));
    need.classList.toggle("hide", any);
    if(!any) need.firstElementChild.textContent = S.dev ? "This puck's firmware doesn't have these settings. Update it." : "Connect a puck to use this tab.";
  }
}
export function initAdvTabs(onPick){
  const bar = $("#advTabs");
  for(const [id, name] of TABS){
    const b = document.createElement("button"); b.className = "slot-tab"; b.dataset.tab = id; b.setAttribute("role", "tab"); b.textContent = name;
    b.onclick = () => { advTabShow(id); onPick(); };
    bar.appendChild(b);
  }
  advTabShow(cur);
}
