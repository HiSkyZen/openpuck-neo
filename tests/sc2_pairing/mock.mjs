// A wired Steam Controller 2 (28DE:1302) behind WebHID, as the live one answers (2026-12-10): report id 2 stalls,
// report id 1 takes [cmd][len][payload] and answers with [1][cmd][len][value]. Run by tests/sc2_pairing/run.py.
import assert from 'assert';
import { pathToFileURL } from 'url';
const mod = await import(pathToFileURL(process.argv[2]).href);
const { sc2Serial, sc2Bonds, sc2PickSlot, sc2Bond, SC2_RID } = mod;

const keyOf = p => { const n = p.indexOf(0); return String.fromCharCode(...p.slice(0, n)); };
function controller(settings){
  const log = [], store = new Map(Object.entries(settings));
  let reply = null, wireless = false;
  return { log, store, get wireless(){ return wireless; },
    async sendFeatureReport(rid, data){
      if(rid !== 1) throw new DOMException('Failed to write the feature report.', 'NotAllowedError');
      assert.equal(data.length, 63, 'a feature report is 63 bytes after the report id');
      const cmd = data[0], len = data[1], p = Array.from(data.slice(2, 2 + len));
      log.push([cmd, p]);
      if(cmd === 0xAE){ const s = [...'FXA9961302F3B'].map(c => c.charCodeAt(0)); reply = [cmd, 2 + s.length, p[0], ...s]; }
      else if(cmd === 0xED){ const v = store.get(keyOf(p)) || []; reply = [cmd, v.length, ...v]; }
      else if(cmd === 0xEE){ const k = keyOf(p); store.set('pending:' + k, p.slice(k.length + 1)); reply = null; }
      else if(cmd === 0xEF){ const k = keyOf(p); store.set(k, store.get('pending:' + k)); store.delete('pending:' + k); reply = null; }
      else if(cmd === 0x95){ assert.deepEqual(p, [0x52, 0xAF, 0x27, 0xA4]); wireless = true; }
    },
    async receiveFeatureReport(rid){
      if(rid !== 1) throw new DOMException('Failed to receive the feature report.', 'NotAllowedError');
      const b = new Uint8Array(64); b[0] = 1; if(reply) b.set(reply, 1);
      return new DataView(b.buffer);
    } };
}
const name = s => [...s].map(c => c.charCodeAt(0));
const bond = (k, s) => [...k, ...name(s), ...new Array(16 - s.length).fill(0)];
assert.equal(SC2_RID, 1);

// the controller seen on the owner's PC: slot 0 empty, slot 1 = this OpenPuck, transport 3 (dialling slot 1)
const k1 = [0x8a, 0xd3, 0xf9, 0x7a, 0x03, 0x7f, 0x83, 0x4b];
let c = controller({'user/wireless_transport': [3], 'esb/bond': [], 'esb/bond_2': bond(k1, 'FXB996020F511')});
assert.equal(await sc2Serial(c), 'FXA9961302F3B');
let st = await sc2Bonds(c);
assert.equal(st.transport, 3); assert.equal(st.active, 1);
assert.equal(st.bonds[0], null); assert.equal(st.bonds[1].name, 'FXB996020F511');
// a re-pair to the same puck reuses its slot and keeps the transport
assert.equal(sc2PickSlot(st, 'FXB996020F511'), 1);
const u = [1, 2, 3, 4, 5, 6, 7, 8];
await sc2Bond(c, 1, u, 'FXB996020F511', st);
assert.deepEqual(c.store.get('esb/bond_2'), bond(u, 'FXB996020F511'));
assert.ok(!c.log.some(([cmd, p]) => cmd === 0xEE && keyOf(p) === 'user/wireless_transport'), 'transport already right');
assert.ok(c.wireless);

// a new puck: the empty slot 0 takes it and the transport moves to it (2); the bond to the other puck stays
c = controller({'user/wireless_transport': [3], 'esb/bond': [], 'esb/bond_2': bond(k1, 'FXB9961303621')});
st = await sc2Bonds(c);
assert.equal(sc2PickSlot(st, 'FXB996020F511'), 0);
await sc2Bond(c, 0, u, 'FXB996020F511', st);
assert.deepEqual(c.store.get('esb/bond'), bond(u, 'FXB996020F511'));
assert.deepEqual(c.store.get('user/wireless_transport'), [2]);
assert.deepEqual(c.store.get('esb/bond_2'), bond(k1, 'FXB9961303621'));
// order: bond write + commit, transport write + commit, then the restart
assert.deepEqual(c.log.slice(-5).map(([cmd]) => cmd), [0xEE, 0xEF, 0xEE, 0xEF, 0x95]);

// both slots used by other pucks: the one the controller is not dialling is replaced
c = controller({'user/wireless_transport': [2], 'esb/bond': bond(k1, 'FXB0000000001'), 'esb/bond_2': bond(k1, 'FXB0000000002')});
st = await sc2Bonds(c);
assert.equal(sc2PickSlot(st, 'FXB996020F511'), 1);
// no transport setting at all (older controller firmware): slot 0, transport written
c = controller({});
st = await sc2Bonds(c);
assert.equal(st.active, -1); assert.equal(sc2PickSlot(st, 'FXB996020F511'), 0);
await sc2Bond(c, 0, u, 'FXB996020F511', st);
assert.deepEqual(c.store.get('user/wireless_transport'), [2]);

// a reply for another request (Steam talking to it too) is asked again rather than read as this one
c = controller({'user/wireless_transport': [3]});
const real = c.receiveFeatureReport.bind(c); let n = 0;
c.receiveFeatureReport = async rid => { if(n++ === 0){ const b = new Uint8Array(64); b[0] = 1; b[1] = 0x83; return new DataView(b.buffer); } return real(rid); };
assert.equal((await sc2Bonds(c)).transport, 3);
console.log('sc2_pairing: ok');
