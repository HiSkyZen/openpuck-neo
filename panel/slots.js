import { S } from './state.js';
import { $ } from './util.js';
import { showPage } from './nav.js';

// ---- the controllers: one card per bonded slot on the Status page, one chip per slot in the header ----
let g_lastKnownBattery = [0, 0, 0, 0];
const lastBatt = s => g_lastKnownBattery[s] ? g_lastKnownBattery[s] + "%" : "—";
export const slotName = s => "Slot " + (s + 1);

// signal strength as 0..4 bars (dBm is negative: -55 and up is excellent)
const barsOf = (up, rssi) => { const dbm = -rssi; return !up || !rssi ? 0 : dbm >= -55 ? 4 : dbm >= -65 ? 3 : dbm >= -75 ? 2 : 1; };
const barsHtml = n => '<span class="bars">' + [3, 5, 7, 10].map((h, i) => '<i style="height:' + h + 'px"' + (i < n ? ' class="on"' : "") + '></i>').join("") + '</span>';

let lastBondedCount = 0, chipsKey = "";

// Header: one chip per bonded controller (link dot, slot, battery, signal); clicking one opens it on the Status
// page. Rebuilt only when something shown changes, so the 600 ms poll never swaps a chip out from under a click.
export function renderCtlrChips(list) {
  for (const c of list) if (c.battery) g_lastKnownBattery[c.slot] = c.battery;
  const key = JSON.stringify(list.map(c => [c.slot, c.up, c.battery, c.rssi, c.slot === S.g_activeSlot]));
  if (key === chipsKey) return;
  chipsKey = key;
  const host = $("#hdrCtlrs");
  host.innerHTML = "";
  if (!list.length) { host.innerHTML = '<span class="note" style="margin:0">no controller paired</span>'; return; }
  for (const c of list) {
    const batt = c.up && c.battery ? c.battery + "%" : lastBatt(c.slot);
    const dbm = -c.rssi;
    const chip = document.createElement("button");
    chip.className = "ctlr-chip" + (c.up ? "" : " off");
    chip.title = slotName(c.slot) + ": " + (c.up ? "connected" : "offline") + " · battery " + batt
      + (c.up ? "" : " (last known)") + " · signal " + (c.up && c.rssi ? dbm + " dBm" : "none");
    chip.innerHTML = '<span class="dot' + (c.up ? " up" : "") + '"></span><span class="slot-name"></span> <span>' + batt + '</span>'
      + barsHtml(barsOf(c.up, c.rssi)) + (c.up && c.rssi ? '<span>' + dbm + ' dBm</span>' : "");
    chip.querySelector(".slot-name").textContent = slotName(c.slot);
    chip.onclick = () => { S.g_activeSlot = c.slot; renderSlotTabs(lastBondedCount); showPage("pgStatus"); };
    host.appendChild(chip);
  }
}

// One card per controller, built once per slot and refreshed in place.
const cards = [];
function cardFor(s) {
  if (cards[s]) return cards[s];
  const el = document.createElement("div");
  el.className = "card ctlr-card";
  el.innerHTML = '<div class="card-head"><h2>Controller</h2><span class="pill slot-pill"><span class="dot"></span><span class="slot-name"></span></span></div>'
    + '<div class="statgrid cols3">'
    + '<div class="stat"><div class="k">RF link</div><div class="v" data-k="link">—</div></div>'
    + '<div class="stat"><div class="k">Battery</div><div class="v" data-k="batt">—</div></div>'
    + '<div class="stat"><div class="k">Signal</div><div class="v" data-k="rssi">—</div></div>'
    + '<div class="stat"><div class="k">Polls/s</div><div class="v" data-k="polls">—</div></div>'
    + '<div class="stat"><div class="k">Delivered</div><div class="v" data-k="f1">—</div></div>'
    + '<div class="stat"><div class="k">Fails/s</div><div class="v" data-k="fail" title="crc · no reply · relay">—</div></div>'
    + '</div>';
  el.querySelector(".slot-name").textContent = slotName(s);
  el.onclick = () => { if (S.g_activeSlot !== s) { S.g_activeSlot = s; renderSlotTabs(lastBondedCount); } };
  cards[s] = el;
  return el;
}
function fillCard(el, s, d) {
  const v = k => el.querySelector('[data-k="' + k + '"]');
  if (d.battery) g_lastKnownBattery[s] = d.battery;
  el.querySelector(".slot-pill .dot").classList.toggle("up", !!d.up);
  el.querySelector(".slot-pill").classList.toggle("up", !!d.up);
  v("link").innerHTML = d.up ? '<span class="pill up">connected</span>' : '<span class="pill dn">idle / asleep</span>';
  v("batt").textContent = d.up ? (d.battery ? d.battery + "%" : lastBatt(s)) : (g_lastKnownBattery[s] ? lastBatt(s) + " (saved)" : "—");
  v("rssi").innerHTML = d.up && d.rssi ? barsHtml(barsOf(true, d.rssi)) + " -" + d.rssi + " dBm" : (d.up ? "—" : "offline");
  // blob v13: this controller's own rates (the Radio card's "All controllers" numbers are the sum)
  if (d.stats) {
    v("polls").textContent = d.stats.polls + " /s";
    v("f1").textContent = d.up ? (d.stats.f1 + " /s (" + d.stats.newps + " new)") : "0 /s (idle)";
    v("fail").textContent = d.stats.crc + " · " + d.stats.norx + " · " + d.stats.relay;
  } else {
    v("polls").textContent = "—"; v("f1").textContent = d.up ? "—" : "0 /s (idle)"; v("fail").textContent = "—";
  }
}

// Draw a card per bonded controller (slot order). With more than one, the selected card (it feeds the motion view)
// is outlined; clicking a card or a header chip selects it.
export function renderSlotTabs(bondedCount) {
  lastBondedCount = bondedCount;
  const chips = [];
  for (let s = 0; s < 4; s++) { const d = S.g_slotData[s]; if (d) chips.push({ slot: s, up: d.up, battery: d.battery, rssi: d.rssi }); }
  renderCtlrChips(chips);
  renderCards(chips.map(c => c.slot));
}
function renderCards(slots) {
  const host = $("#ctlrCards");
  if (!host) return;
  const multi = slots.length > 1;
  const want = slots.map(cardFor);
  if (want.length !== host.children.length || want.some((c, i) => host.children[i] !== c)) host.replaceChildren(...want);
  $("#ctlrNone").classList.toggle("hide", slots.length > 0);
  slots.forEach(s => { fillCard(cards[s], s, S.g_slotData[s]); cards[s].classList.toggle("sel", multi && s === S.g_activeSlot); cards[s].classList.toggle("pick", multi); });
}
// firmware without per-slot data: one controller, slot 1
export function renderSingleCtlr(up, battery, rssi) {
  renderCtlrChips([{ slot: 0, up: !!up, battery, rssi }]);
  S.g_slotData[0] = { up: !!up, battery, rssi };
  renderCards([0]);
}
