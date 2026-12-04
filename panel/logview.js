import { $ } from './util.js';
import { LOG } from './state.js';

// ---- the Log page: every log() line, filterable by level and kind, searchable ----
// log() (util.js) records {t, level, cat, msg} into LOG.entries and calls LOG.onAdd; this module draws them.
export const LOG_LEVELS = [["all","All levels"],["error","Errors"],["warn","Warnings"],["info","Info"]];
export const LOG_CATS = [["conn","Connection"],["mode","Mode"],["profile","Profiles"],["rf","RF"],["firmware","Firmware"],["backup","Backup"],["device","Device"],["other","Other"]];
const catName = Object.fromEntries(LOG_CATS);
const levelName = {error:"Error", warn:"Warning", info:"Info"};
const lf = { level: "all", cats: new Set(LOG_CATS.map(c => c[0])), q: "" };
let shown = false, unseen = 0;

const pad2 = n => String(n).padStart(2, "0");
const stamp = t => pad2(t.getHours()) + ":" + pad2(t.getMinutes()) + ":" + pad2(t.getSeconds());
const match = e => (lf.level === "all" || e.level === lf.level) && lf.cats.has(e.cat) && (!lf.q || e.msg.toLowerCase().includes(lf.q));

function row(e){
  const r = document.createElement("div"); r.className = "log-row lv-" + e.level;
  const t = document.createElement("span"); t.className = "log-t"; t.textContent = stamp(e.t);
  const lv = document.createElement("span"); lv.className = "log-lv"; lv.textContent = levelName[e.level];
  const c = document.createElement("span"); c.className = "log-cat"; c.textContent = catName[e.cat];
  const m = document.createElement("span"); m.className = "log-msg"; m.textContent = e.msg + (e.count > 1 ? "  (×" + e.count + ")" : ""); m.dataset.i18nSkip = "";
  r.append(t, lv, c, m);
  return r;
}
function render(){
  const list = $("#logList"), rows = LOG.entries.filter(match);
  list.replaceChildren(...rows.slice(-500).reverse().map(row));
  $("#logEmpty").classList.toggle("hide", rows.length > 0);
  $("#logCount").textContent = rows.length + " / " + LOG.entries.length;
}
function badge(){
  const b = $("#navLogBadge");
  b.textContent = unseen > 99 ? "99+" : unseen;
  b.classList.toggle("hide", !unseen);
}

export function initLogView(){
  const lv = $("#logLevel");
  for(const [v, n] of LOG_LEVELS){
    const b = document.createElement("button"); b.type = "button"; b.className = "seg"; b.dataset.v = v; b.textContent = n;
    b.onclick = () => { lf.level = v; for(const x of lv.children) x.classList.toggle("active", x === b); render(); };
    if(v === "all") b.classList.add("active");
    lv.appendChild(b);
  }
  const cats = $("#logCats");
  for(const [v, n] of LOG_CATS){
    const l = document.createElement("label"); l.className = "chip";
    const i = document.createElement("input"); i.type = "checkbox"; i.checked = true;
    i.onchange = () => { i.checked ? lf.cats.add(v) : lf.cats.delete(v); render(); };
    l.append(i, " " + n); cats.appendChild(l);
  }
  $("#logSearch").addEventListener("input", e => { lf.q = e.target.value.trim().toLowerCase(); render(); });
  $("#logClear").onclick = () => { LOG.entries.length = 0; render(); };
  $("#logSave").onclick = () => {
    const txt = LOG.entries.filter(match).map(e => stamp(e.t) + "  " + e.level.toUpperCase().padEnd(5) + "  " + e.cat.padEnd(8) + "  " + e.msg + (e.count > 1 ? "  (x" + e.count + ")" : "")).join("\n");
    const a = document.createElement("a"); a.href = URL.createObjectURL(new Blob([txt + "\n"], {type: "text/plain"}));
    a.download = "openpuck-log.txt"; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  };
  LOG.onAdd = (e, repeat) => {
    if(shown){ if(match(e)) render(); }
    else if(e.level !== "info" && !repeat){ unseen++; badge(); }
  };
  document.addEventListener("pagechange", ev => { shown = ev.detail === "pgLog"; if(shown){ unseen = 0; badge(); render(); } });
  render();
}
