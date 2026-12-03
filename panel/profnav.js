import { S } from './state.js';
import { $ } from './util.js';
import { onProfset, psCapable, psFeedback } from './profset.js';

// ---- Profiles page, third level: category tabs ----
// Type tabs (#mapTabs) pick the kind, the profile bar the profile, and these the part of it on screen. Every card
// of the page carries data-cat (its category) and, when only some kinds have it, data-kinds; cards that hold one
// setting for every profile of the type carry data-scope="type" and an "All profiles" pill, which firmware that
// keeps the feedback per profile (profset.js psFeedback) has no need of.
const CATS = [["map", "Buttons"], ["pads", "Trackpads"], ["trig", "Triggers"], ["sticks", "Sticks"], ["gyro", "Gyro"],
  ["press", "Analog pressure"], ["binds", "Binds & macros"], ["feel", "Feedback"]];
// per kind (0 Xbox, 1 Switch, 2 DS4, 3 DS5, 4 Lizard, 5 Joy-Con 2): the categories it has
const KIND_CATS = {
  0: ["map", "pads", "trig", "sticks", "gyro", "press", "binds", "feel"],
  1: ["map", "pads", "trig", "sticks", "gyro", "binds", "feel"],
  2: ["map", "pads", "trig", "sticks", "gyro", "press", "binds", "feel"],
  3: ["map", "pads", "trig", "sticks", "gyro", "binds", "feel"],
  4: ["map", "pads", "gyro"],
  5: ["map", "pads", "trig", "sticks", "gyro", "binds", "feel"],
};
// the built cards, by their (English) title: [category, scope]
const TITLE_CAT = {
  "Mapping profile": ["bar"], "Profile switch shortcut": ["map"], "Button map": ["map"],
  "Back buttons": ["map"], "Buttons": ["map"], "Trackpads": ["pads"], "Trackpad feedback": ["pads", "type"],
  "Rumble": ["feel", "type"], "Haptics": ["feel", "type"], "Adaptive triggers": ["feel", "type"], "Lights": ["feel", "type"],
  "Switch Pro gyro": ["gyro", "type"], "Triggers": ["trig", "type"], "Gyro": ["gyro", "type"],
};
// Joy-Con 2's own Triggers and Gyro cards: on firmware with per-profile settings the shared cards carry them
const PS_DUP = new Set(["Triggers", "Gyro"]);

function scopePill(el){
  if(el.querySelector(":scope > .scope-pill, :scope > h2 > .scope-pill, :scope > .card-head .scope-pill")) return;
  const h = el.querySelector("h2"); if(!h) return;
  const p = document.createElement("span"); p.className = "pill scope-pill"; p.textContent = "All profiles";
  p.title = "One setting for every profile of this controller type";
  h.appendChild(p);
}
// tag a card a builder made (types.js, jc2set.js, profiles.js); jc2 = one of the Joy-Con 2 settings cards
export function tagCard(el, title, jc2){
  const t = TITLE_CAT[title]; if(!t) return el;
  el.dataset.cat = t[0];
  if(t[1]) el.dataset.scope = t[1];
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
  const kind = S.mapKind | 0, lizard = kind === 4, cats = KIND_CATS[kind] || KIND_CATS[0];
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
  // the Switch digital ZL/ZR: Joy-Con 2's too when its record carries them
  const dig = $("#swDigTrigBlock"); if(dig) dig.dataset.kinds = psCapable() ? "1,5" : "1";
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
  // "All profiles" only means something where there are profiles, and they share the setting
  const profs = lizard ? !!document.querySelector("#lzProfBar .prof-lz:not(.hide)") : !!(sec && sec.querySelector('[data-cat="bar"]:not(.hide)'));
  for(const p of document.querySelectorAll("#pgMap .scope-pill")) p.classList.toggle("hide", !profs || psFeedback());
}

export function initProfNav(){
  bar = document.createElement("div"); bar.id = "profCats"; bar.className = "slot-tabs cat-tabs";
  // Lizard: its profile strip becomes the bar above the categories
  lzBar = document.createElement("div"); lzBar.className = "card wide"; lzBar.id = "lzProfBar"; lzBar.dataset.cat = "bar";
  const h = document.createElement("h2"); h.textContent = "Mapping profile"; lzBar.appendChild(h);
  const lzBox = document.querySelector("#lizardCard .prof-lz"); if(lzBox) lzBar.appendChild(lzBox);
  $("#mapLizardPane").prepend(lzBar);
  for(const el of document.querySelectorAll('#pgMap [data-scope="type"]')) scopePill(el);
  document.addEventListener("profctx", profNavApply);
  onProfset(profNavApply);
  document.addEventListener("pagechange", ev => { if(ev.detail === "pgMap") profNavApply(); });
  profNavApply();
}
// firmware capabilities changed (profiles, per-profile settings): the pills and duplicates follow
export const profNavSync = () => profNavApply();
