import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { $ } from './util.js';
import { ToolLink, saveText } from './tooldev.js';

// ---- Advanced > Switch 2 GATT: the app of the GATT probe board (tools/ns2_gatt_probe) ----
// One-letter commands out, text lines back.
const PAIR_WARN = "The controller may forget its Switch 2 pairing and need syncing to the console again afterwards. Continue?";
const PROBES = [["gpGc", 0x73], ["gpGcPair", 0x70, true], ["gpPro", 0x6F], ["gpProPair", 0x6B, true],
  ["gpJcL", 0x6C], ["gpJcR", 0x6A], ["gpAny", 0x61], ["gpAbort", 0x78], ["gpReplay", 0x72]];
// a spare board: an unflashed or probe one (Adafruit), or one that still runs OpenPuck (to reach its bootloader)
const FILTERS = [{ vendorId: 0x239A }, { vendorId: 0x28DE }, { vendorId: 0x1209 }];
const RESULT = /^(RESULT|PAIR B1|PAIR LTK|ENC|MTU|SEEN|CONNECTED|DISCONNECTED|NOTE|DONE)/;

let link = null, text = "", buf = "", dec = null;

function log(m){ text += m + "\n"; const l = $("#gpLog"); l.textContent = text.slice(-60000); l.scrollTop = l.scrollHeight; }
function line(s){
  log(s);
  if(!RESULT.test(s)) return;
  const r = document.createElement("div"); r.textContent = s; if(/value=/.test(s)) r.className = "hit";
  const box = $("#gpRes"); if(!box.firstElementChild) box.textContent = "";
  box.appendChild(r);
}
function onData(u){
  buf += dec.decode(u, { stream: true });
  let i; while((i = buf.indexOf("\n")) >= 0){ line(buf.slice(0, i).replace(/\r$/, "")); buf = buf.slice(i + 1); }
}
function onState(on){
  const probe = on && /GATT Probe/i.test(link.dev.productName || "");
  $("#gpState").textContent = on ? "connected" : "disconnected"; $("#gpState").className = "pill " + (on ? "up" : "dn");
  $("#gpName").textContent = on ? link.dev.productName || "" : "";
  $("#gpBoot").disabled = !on;
  for(const [id] of PROBES) $("#" + id).disabled = !probe;
  $("#gpOther").classList.toggle("hide", !on || probe);
  buf = ""; dec = new TextDecoder();
}

export function initGattProbe(){
  link = new ToolLink({ log, onData, onState });
  $("#gpConnect").onclick = () => link.connect(FILTERS, d => d === S.dev);
  for(const [id, op, pairs] of PROBES) $("#" + id).onclick = () => { if(!pairs || confirm(i18nDialog(PAIR_WARN))) link.send(op); };
  $("#gpBoot").onclick = async () => { if(await link.send(0x0C)) log("bootloader reboot sent: a UF2 drive appears in a few seconds"); };
  $("#gpDl").onclick = () => saveText("ns2_gatt_probe_" + new Date().toISOString().replace(/[:.]/g, "-") + ".txt", text);
  for(const [id] of PROBES) $("#" + id).disabled = true;
  $("#gpBoot").disabled = true;
}
