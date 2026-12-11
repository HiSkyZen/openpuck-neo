import { S } from './state.js';
import { $ } from './util.js';
import { onProfset, psCapable, psDigTrigCapable, psExtCapable } from './profset.js';
import { octCapable } from './octagon.js';

// ---- Profiles page, third level: category tabs ----
// Type tabs (#mapTabs) pick the kind, the profile bar the profile, and these the part of it on screen. Every card
// of the page carries data-cat (its category) and, when only some kinds have it, data-kinds. Every setting here is
// the shown profile's (profset.js), so no card says otherwise.
const CATS = [["map", "Buttons"], ["pads", "Trackpads"], ["trig", "Triggers"], ["sticks", "Sticks"], ["gyro", "Gyro"],
  ["press", "Analog pressure"], ["binds", "Binds & macros"], ["feel", "Feedback"],
  ["edge", "DualSense Edge"], ["elite2", "Elite Series 2"], ["pro2", "Pro Controller 2"], ["octo", "Octagonal Gate"]];
// per kind (0 Xbox, 1 Switch, 2 DS4, 3 DS5, 4 Lizard, 5 Switch 2, 6 Xbox Series X, 7 GameCube): the categories it has
const KIND_CATS = {
  // no Xbox mode reports gyro
  0: ["map", "pads", "trig", "sticks", "press", "binds", "feel"],
  1: ["map", "pads", "trig", "sticks", "gyro", "binds", "feel"],
  2: ["map", "pads", "trig", "sticks", "gyro", "press", "binds", "feel"],
  3: ["map", "pads", "trig", "sticks", "gyro", "binds", "feel", "edge"],
  4: ["map", "pads", "gyro"],
  5: ["map", "pads", "trig", "sticks", "gyro", "binds", "feel", "pro2"],
  6: ["map", "pads", "trig", "sticks", "binds", "feel", "elite2"],
  // the GameCube controller has no gyro
  7: ["map", "pads", "trig", "sticks", "binds", "feel", "octo"],
};
// the built cards, by their (English) title: [category, scope]
const TITLE_CAT = {
  "Mapping profile": ["bar"], "Profile switch shortcut": ["map"], "Button map": ["map"],
  "Back buttons": ["map"], "Buttons": ["map"], "Trackpads": ["pads"], "Trackpad feedback": ["pads", "type"],
  "Rumble": ["feel", "type"], "Haptics": ["feel", "type"], "Adaptive triggers": ["feel", "type"],
  "Impulse triggers": ["feel", "type"], "Lights": ["feel", "type"],
  "Switch Pro gyro": ["gyro", "type"], "Triggers": ["trig", "type"], "Gyro": ["gyro", "type"],
  "DualSense Edge": ["edge", "type"], "Elite Series 2": ["elite2", "type"],
  "Pro Controller 2": ["pro2", "type"], "Trigger click": ["trig", "type"],
  "Octagonal Gate": ["octo", "type"],
};
// Joy-Con 2's own Triggers and Gyro cards: on firmware with per-profile settings the shared cards carry them
const PS_DUP = new Set(["Triggers", "Gyro"]);

// tag a card a builder made (types.js, jc2set.js, profiles.js); jc2 = one of the Joy-Con 2 settings cards
export function tagCard(el, title, jc2){
  const t = TITLE_CAT[title]; if(!t) return el;
  el.dataset.cat = t[0];
  if(jc2 && PS_DUP.has(title)) el.classList.add("ps-dup");
  return el;
}

const KEY = "opk.profCat";
let cur = null;
try{ cur = localStorage.getItem(KEY); }catch(e){ /* storage blocked: the first category */ }
let bar = null, lzBar = null;

const visibleSec = () => [...document.querySelectorAll("#typeCfgs > .mapgrid")].find(s => s.style.display !== "none");
export function profNavApply(){
  if(!bar) return;
  const kind = S.mapKind | 0, lizard = kind === 4;
  const rawCats = KIND_CATS[kind] || KIND_CATS[0];
  // the Pro Controller 2 tab: firmware with the Nintendo modes' settings (WB_CAP4 bit 2); the GameCube Octagonal Gate
  // tab: firmware with the virtual gate (WB_CAP4 bit 3)
  const cats = rawCats.filter(id => ((id !== "edge" && id !== "elite2") || psExtCapable()) && (id !== "pro2" || !!(S.cap4 & 0x04)) && (id !== "octo" || octCapable()));
  const cat = cats.includes(cur) ? cur : cats[0];
  // the tabs
  bar.textContent = "";
  for(const [id, name] of CATS){
    if(!cats.includes(id)) continue;
    const b = document.createElement("button"); b.className = "slot-tab" + (id === cat ? " active" : ""); b.dataset.cat = id;
    b.textContent = name;
    b.onclick = () => { cur = id; try{ localStorage.setItem(KEY, id); }catch(e){ /* not remembered */ } profNavApply(); };
    bar.appendChild(b);
  }
  // right below the profile bar of what is shown
  const sec = lizard ? null : visibleSec();
  if(lizard){ if(lzBar.nextSibling !== bar) lzBar.after(bar); }
  else if(sec){ const pb = sec.querySelector('[data-cat="bar"]'); if(pb){ if(pb.nextSibling !== bar) pb.after(bar); } else if(sec.firstChild !== bar) sec.prepend(bar); }
  // the Switch digital ZL/ZR: Joy-Con 2's too when its record carries them, and the Xbox and PlayStation
  // types' digital triggers on firmware that has them
  const dig = $("#swDigTrigBlock"); if(dig) dig.dataset.kinds = !psCapable() ? "1" : psDigTrigCapable() ? "0,1,2,3,5,6" : "1,5";
  const per = psCapable();
  for(const host of [sec, lizard ? $("#mapLizardPane") : null, $("#profShared")]){
    if(!host) continue;
    for(const el of host.querySelectorAll("[data-cat]")){
      if(el.parentElement === bar) continue;
      const c = el.dataset.cat;
      el.classList.toggle("cat-off", c !== "bar" && c !== cat);
    }
    for(const el of host.querySelectorAll("[data-kinds]")) el.classList.toggle("kind-off", !el.dataset.kinds.split(",").includes(String(kind)));
    for(const el of host.querySelectorAll(".ps-dup")) el.classList.toggle("kind-off", per);
  }
  // Lizard has no gyro gate: its card holds only the dampening of the Lizard gyro mouse
  const gt = $("#advGyroTitle"); if(gt) gt.textContent = lizard ? "Gyro dampening" : "Gyro activation & dampening";
}

export function initProfNav(){
  bar = document.createElement("div"); bar.id = "profCats"; bar.className = "slot-tabs cat-tabs";
  // Lizard: its profile strip becomes the bar above the categories
  lzBar = document.createElement("div"); lzBar.className = "card wide"; lzBar.id = "lzProfBar"; lzBar.dataset.cat = "bar";
  const h = document.createElement("h2"); h.textContent = "Mapping profile"; lzBar.appendChild(h);
  const lzBox = document.querySelector("#lizardCard .prof-lz"); if(lzBox) lzBar.appendChild(lzBox);
  $("#mapLizardPane").prepend(lzBar);
  document.addEventListener("profctx", profNavApply);
  onProfset(profNavApply);
  document.addEventListener("pagechange", ev => { if(ev.detail === "pgMap") profNavApply(); });
  profNavApply();
}
// firmware capabilities changed (profiles, per-profile settings): the pills and duplicates follow
export const profNavSync = () => profNavApply();
