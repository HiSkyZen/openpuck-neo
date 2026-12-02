import { S } from './state.js';
import { $ } from './util.js';
import { readFrame, send } from './protocol.js';
import { slotName } from './slots.js';

// ---- Device page: the puck's four controller slots, which hold a pairing and which is connected now ----
// The bond frame (op 0x09 -> 0xA7: [ver][usedMask][4 x {8 uuid, 16 serial}]) says which slots are paired; the
// status blob (S.g_slotData) says which are connected. Read when the page opens, then every few seconds.
const waitMs = ms => new Promise(r => setTimeout(r, ms));
let bondMask = null, bondSerials = [], devShown = false, devTimer = 0;

async function readBonds(){
  if(!S.dev || S.isDongle || S.backupBusy) return;
  for(let i = 0; i < 60 && (S.inflight || S.rfBusy || S.fieldBusy); i++) await waitMs(5);
  if(S.fieldBusy) return;
  S.fieldBusy = true;
  try{
    await send([0x09]);
    let p = null;
    for(let t = 0; t < 6 && !p; t++) p = await readFrame(0xA7, 2 + 4 * 24);
    if(p && p[0] === 1){
      bondMask = p[1];
      bondSerials = [0, 1, 2, 3].map(s => {
        const b = p.slice(2 + s * 24 + 8, 2 + s * 24 + 24), n = b.indexOf(0);
        const t = String.fromCharCode(...(n < 0 ? b : b.slice(0, n)));
        return /^[\x20-\x7e]{4,}$/.test(t) ? t.trim() : "";
      });
    }
  }finally{ S.fieldBusy = false; }
  drawSlots();
}

export function renderDevSlots(){ drawSlots(); }
function drawSlots(){
  const host = $("#devSlots");
  if(!host) return;
  host.textContent = "";
  for(let s = 0; s < 4; s++){
    const d = S.g_slotData && S.g_slotData[s], paired = bondMask !== null ? !!(bondMask & (1 << s)) : !!d, up = !!(d && d.up);
    const el = document.createElement("div");
    el.className = "dslot " + (up ? "up" : paired ? "paired" : "empty");
    const h = document.createElement("div"); h.className = "dslot-name"; h.textContent = slotName(s);
    const st = document.createElement("div"); st.className = "dslot-state";
    st.innerHTML = '<span class="dot"></span>';
    st.append(up ? "Connected" : paired ? "Paired, not connected" : "Empty");
    el.append(h, st);
    if(paired && bondSerials[s]){ const sn = document.createElement("div"); sn.className = "dslot-sn"; sn.dataset.i18nSkip = ""; sn.textContent = bondSerials[s]; el.appendChild(sn); }
    if(paired && d && d.battery){ const b = document.createElement("div"); b.className = "dslot-sn"; b.textContent = d.battery + "%" + (up ? "" : " (saved)"); el.appendChild(b); }
    host.appendChild(el);
  }
  const n = bondMask === null ? null : [0, 1, 2, 3].filter(s => bondMask & (1 << s)).length;
  $("#devSlotsSum").textContent = n === null ? "" : n + " / 4";
}

export function initDevSlots(){
  drawSlots();
  document.addEventListener("pagechange", ev => {
    devShown = ev.detail === "pgDevice";
    clearInterval(devTimer);
    // the link state comes with every status poll: redraw each second, re-read the pairings every 8 s
    if(devShown){ readBonds(); let n = 0; devTimer = setInterval(() => { if(!devShown) return; if(++n % 8 === 0) readBonds(); else drawSlots(); }, 1000); }
  });
}
