// ---- Steam Controller 2 (Triton, 28DE:1302 wired) command channel over WebHID ----
// The controller takes Valve's settings commands as feature reports on its vendor collection (page 0xFF00):
// [cmd][len][payload], 63 bytes after the report id, and answers them with a GET of the same report.
// A wired controller answers on report id 1 ONLY: report id 2 is the puck's slot channel and the controller
// stalls it (Windows: HidD_SetFeature fails with ERROR_GEN_FAILURE). That is what ReversePuck/scpair.py uses
// (rid 1 for 0xAE/0xED/0xEE/0xEF/0x95) and what a live 28DE:1302 answers (checked 2026-12-10).
//
// Two ESB bond slots live in the controller's settings store, read with 0xED [key\0] and written with 0xEE
// [key\0][value] followed by the 0xEF [key\0] commit:
//   esb/bond    slot 0: [8-byte key (proteus uuid, ibex uuid)][16-byte puck name, NUL padded]
//   esb/bond_2  slot 1: same layout
//   user/wireless_transport: which one the controller dials, 2 = slot 0, 3 = slot 1 (other values: not ESB)
// 0x95 52 AF 27 A4 restarts the controller into wireless (it drops off USB, so no answer).
export const SC2_RID = 1;
export const SC2_BOND_KEYS = ["esb/bond", "esb/bond_2"];
export const SC2_TRANSPORT_KEY = "user/wireless_transport";
const sc2Key = k => [...k].map(c => c.charCodeAt(0) & 0x7f).concat(0);
const sc2Wait = ms => new Promise(r => setTimeout(r, ms));
export const sc2Ser16 = s => { const b = [...(s || "")].slice(0, 16).map(c => c.charCodeAt(0) & 0x7f); while(b.length < 16) b.push(0); return b; };

// one command; with answer, the reply from [cmd] on (its echo checked, a stale reply to another request asked
// again, as scpair does: a controller also talking to Steam can hand back someone else's answer)
export async function sc2Cmd(d, cmd, payload, answer){
  const q = new Uint8Array(63);
  q[0] = cmd; q[1] = payload.length; q.set(payload, 2);
  let lastErr = null;
  for(let a = 0; a < 5; a++){
    try{
      await d.sendFeatureReport(SC2_RID, q);
      if(!answer) return null;
      await sc2Wait(20);
      const v = await d.receiveFeatureReport(SC2_RID);
      const b = new Uint8Array(v.buffer, v.byteOffset, v.byteLength);
      // Chrome keeps the report-id byte in front of a feature report; accept it either way
      const o = b[0] === SC2_RID && b[1] === cmd ? 1 : (b[0] === cmd ? 0 : -1);
      if(o >= 0) return b.slice(o);
    }catch(e){ lastErr = e; }
    await sc2Wait(30);
  }
  if(lastErr) throw lastErr;
  return null;
}

// the controller's unit serial (string attribute 0xAE index 1): reply [AE][len][1]["FX..."]
export async function sc2Serial(d){
  const b = await sc2Cmd(d, 0xAE, [1], true);
  if(!b) return "";
  const m = String.fromCharCode(...b.slice(3).map(x => x >= 0x20 && x < 0x7f ? x : 0x20)).match(/[A-Z]{2}[A-Z0-9]{8,}/);
  return m ? m[0] : "";
}

// a setting's value bytes (0xED reply [ED][len][value...]), [] when unset, null when the controller did not answer
export async function sc2Setting(d, key){
  const b = await sc2Cmd(d, 0xED, sc2Key(key), true);
  if(!b) return null;
  return Array.from(b.slice(2, 2 + Math.min(b[1], b.length - 2)));
}

export async function sc2WriteSetting(d, key, value){
  await sc2Cmd(d, 0xEE, [...sc2Key(key), ...value]);
  await sc2Wait(20);
  await sc2Cmd(d, 0xEF, sc2Key(key));
}

// both bond slots and the transport: {transport, active (0/1/-1), bonds: [{key hex, name}|null, ...]}
export async function sc2Bonds(d){
  const t = await sc2Setting(d, SC2_TRANSPORT_KEY);
  const transport = t && t.length ? t[0] : -1;
  const bonds = [];
  for(const k of SC2_BOND_KEYS){
    const v = await sc2Setting(d, k);
    if(!v || v.length < 8 || !v.slice(0, 8).some(x => x)){ bonds.push(null); continue; }
    const n = v.slice(8, 24), z = n.indexOf(0);
    bonds.push({key: v.slice(0, 8), name: String.fromCharCode(...(z < 0 ? n : n.slice(0, z)))});
  }
  return {transport, active: transport === 2 ? 0 : transport === 3 ? 1 : -1, bonds};
}

// Which controller slot takes a new bond to `puck`: the one already naming this puck (a re-pair), else an empty
// one, else the slot the controller is NOT dialling now, so its current puck stays as the other slot.
export function sc2PickSlot(st, puck){
  const mine = st.bonds.findIndex(b => b && b.name === puck);
  if(mine >= 0) return mine;
  const empty = st.bonds.findIndex(b => !b);
  if(empty >= 0) return empty;
  return st.active === 0 ? 1 : 0;
}

// Write the bond into controller slot `slot`, make it the slot the controller dials, restart into wireless.
export async function sc2Bond(d, slot, uuids, puck, st){
  await sc2WriteSetting(d, SC2_BOND_KEYS[slot], [...uuids, ...sc2Ser16(puck)]);
  if(!st || st.transport !== 2 + slot) await sc2WriteSetting(d, SC2_TRANSPORT_KEY, [2 + slot]);
  await sc2Wait(100);
  // 52 AF 27 A4: the restart-to-wireless key; the controller drops off USB, so the send may fail
  try{ await d.sendFeatureReport(SC2_RID, Uint8Array.from([0x95, 4, 0x52, 0xAF, 0x27, 0xA4, ...new Array(57).fill(0)])); }catch(e){ /* it already went */ }
}
