import assert from 'assert';
import path from 'path';
import { pathToFileURL } from 'url';

const sleep = ms => new Promise(r => setTimeout(r, ms));
const S = { profileLoadDue: new Set(), profiles: [], hangLog: [] };
const logs = [], applied = [], usb = {};
const el = () => ({ classList: { add(){}, remove(){}, toggle(){} }, value: '', textContent: '' });
const stubs = { S, $: () => el(), fmtDur: String, log: m => logs.push(String(m)), applyBlob: p => applied.push(p[1]) };
globalThis.stub = n => stubs[n] || (() => {});
globalThis.window = globalThis;
globalThis.document = { visibilityState: 'visible', addEventListener(){} };
Object.defineProperty(globalThis, 'navigator', { configurable: true, value: { usb: {
  addEventListener: (t, f) => { usb[t] = f; }, getDevices: async () => [], requestDevice: async () => usb.next,
} } });

const load = f => import(pathToFileURL(path.join(process.argv[2], f)).href);
const P = await load('protocol.js'), Q = await load('pipe.js');
P.initProtocol();

// A puck: each OUT transfer is logged; the opcodes below queue a reply `delay` ms later.
function puck(){
  const d = { wire: [], ready: [], waiting: null, delay: 20, mute: false, hang: false, reboot: null, seq: 0 };
  d.push = bytes => {
    const r = { status: 'ok', data: new DataView(new Uint8Array(bytes).buffer) };
    if(d.waiting){ const w = d.waiting; d.waiting = null; w.res(r); } else d.ready.push(r);
  };
  d.blob = tag => { const p = new Array(40).fill(0); p[0] = 22; p[1] = tag; return [0xA5, p.length, ...p]; };
  d.transferOut = (ep, b) => {
    const a = Array.from(b);
    d.wire.push('>' + a.join(','));
    if(d.hang) return new Promise(() => {});
    if(d.reboot && d.reboot(a)){ usb.disconnect({ device: d }); if(d.waiting) d.waiting.rej(new Error('gone')); return Promise.resolve(); }
    if(!d.mute && (a[0] === 0x01 || a[0] === 0x02)){
      const tag = a[0] === 0x02 ? a[2] : 0;
      setTimeout(() => { d.wire.push('<' + tag); d.push(d.blob(tag)); }, d.delay);
    }
    return Promise.resolve({ status: 'ok' });
  };
  d.transferIn = () => d.ready.length ? Promise.resolve(d.ready.shift())
    : new Promise((res, rej) => { d.waiting = { res, rej }; });
  Object.assign(d, { vendorId: 0x28DE, productId: 0x1304, serialNumber: 'mock', open: async () => {}, close: async () => {}, configuration: {
    interfaces: [{ interfaceNumber: 2, alternate: { interfaceClass: 0xFF, interfaceSubClass: 0,
      endpoints: [{ type: 'bulk', direction: 'in', endpointNumber: 1 }, { type: 'bulk', direction: 'out', endpointNumber: 1 }] } }] },
    claimInterface: async () => {}, controlTransferOut: async () => {} });
  return d;
}
const use = d => { S.dev = d; S.epIn = S.epOut = 1; S.capturing = false; Q.pipeReset(); return d; };

// two changes and a write at once, replies slower than the old 300 ms: one exchange at a time, in order
let d = use(puck());
d.delay = 400;
await Promise.all([P.setField(5, 11), P.setField(6, 22), P.command([0x0D])]);
assert.deepEqual(d.wire, ['>2,5,11', '<11', '>2,6,22', '<22', '>13']);
assert.deepEqual(applied.splice(0), [11, 22]);

// the status poll yields to anything queued instead of adding to the queue
d = use(puck());
const busy = P.setField(5, 1);
await P.refresh();
await busy;
assert.deepEqual(d.wire, ['>2,5,1', '<1']);
applied.length = 0;

// a lost reply ends that exchange, not the queue; the read left pending takes the next reply
d = use(puck());
d.mute = true;
const lost = P.setField(5, 1);
const next = lost.then(() => { d.mute = false; });
await next;
await P.setField(5, 33);
assert.deepEqual(applied.splice(0), [33]);
assert(!Q.pipeBusy());

// a write that never completes is given up on
d = use(puck());
d.hang = true;
assert.equal(await P.command([0x0D]), false);
assert(logs.some(m => /write err: timed out/.test(m)));
d.hang = false;
await P.setField(5, 44);
assert.deepEqual(applied.splice(0), [44]);

// unplugged with work queued: the running exchange ends quietly and nothing queued runs, then or later
d = use(puck());
d.mute = true;
const running = P.setField(5, 1), queued = P.setField(6, 2), oneShot = P.command([0x0D]);
await sleep(50);
usb.disconnect({ device: d });
d.waiting.rej(new Error('gone'));
const d2 = puck();
usb.next = d2;
await P.connect();
await Promise.all([running, queued]);
assert.equal(await oneShot, false);
assert.deepEqual(d.wire, ['>2,5,1']);
await P.setField(7, 55);
assert(!d2.wire.some(x => x === '>2,6,2' || x === '>13'), d2.wire.join(' '));
assert(d2.wire.includes('>2,7,55'));
S.polling = false;
await sleep(700);
applied.length = 0;

// a mode switch reboots the puck from inside its own write
d = use(puck());
d.reboot = a => a[0] === 0x02 && a[1] === 1;
const behind = P.command([0x0D]);
await Promise.all([behind, P.setField(1, 0), P.setField(5, 9)]);
assert.deepEqual(d.wire, ['>13', '>2,1,0']);
assert.equal(S.dev, null);
assert(!Q.pipeBusy());
d = use(puck());
await P.setField(5, 66);
assert.deepEqual(applied.splice(0), [66]);

// an exchange that outlives its connection cannot write to the next puck
d = use(puck());
let release;
const gate = new Promise(r => { release = r; });
const slow = Q.transact(async () => { await gate; await P.send([0x20]); return 'ran'; });
await sleep(10);
d = use(puck());
release();
assert.equal(await slow, null);
assert.deepEqual(d.wire, []);

console.log('panel_pipe: ok');
process.exit(0);
