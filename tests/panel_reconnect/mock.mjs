import assert from 'assert';
import path from 'path';
import { pathToFileURL } from 'url';

const sleep = ms => new Promise(r => setTimeout(r, ms));
const S = { profileLoadDue: new Set(), profiles: [], hangLog: [] };
const logs = [], els = {}, on = {};
const el = () => { const c = new Set(); return { textContent: '', value: '', className: '', title: '',
  classList: { add: x => c.add(x), remove: x => c.delete(x), contains: x => c.has(x), toggle: (x, f) => f ? c.add(x) : c.delete(x) } }; };
const stubs = { S, $: s => els[s] ||= el(), fmtDur: String, log: m => logs.push(String(m)) };
globalThis.stub = n => stubs[n] || (() => {});
globalThis.window = globalThis;
globalThis.document = { visibilityState: 'visible', addEventListener(){} };
let bus = [], chosen = null;
Object.defineProperty(globalThis, 'navigator', { configurable: true, value: { usb: {
  addEventListener: (t, f) => { const prev = on[t]; on[t] = prev ? e => { prev(e); f(e); } : f; }, getDevices: async () => bus.slice(), requestDevice: async () => chosen(),
} } });
const load = f => import(pathToFileURL(path.join(process.argv[2], f)).href);
const P = await load('protocol.js');
P.initProtocol();

const T = await load('tooldev.js');

const vendor = { interfaceNumber: 0, alternate: { interfaceClass: 0xFF, interfaceSubClass: 0, endpoints: [
  { type: 'bulk', direction: 'in', endpointNumber: 1 }, { type: 'bulk', direction: 'out', endpointNumber: 1 }] } };
const hid = { interfaceNumber: 2, alternate: { interfaceClass: 3, interfaceSubClass: 0, endpoints: [] } };
// claims: one entry per claim, [ms until it settles, error or null]; the last entry repeats
function device(serialNumber, interfaces, claims = [[5, null]]){
  const cfg = { configurationValue: 1, interfaces };
  const d = { vendorId: 0x28DE, productId: 0x1304, serialNumber, configurations: [cfg], configuration: cfg,
    opened: false, tries: 0, opens: 0, claimed: false, changing: false, gone: false, waits: new Set() };
  const settle = (ms, err) => new Promise((res, rej) => {
    const w = e => { clearTimeout(t); d.waits.delete(w); e ? rej(new Error(e)) : res(); };
    const t = setTimeout(() => w(err), ms);
    d.waits.add(w);
    if(d.gone) w('The device was disconnected.');
  });
  const change = async f => {
    if(d.changing) throw new Error('An operation that changes the device state is in progress.');
    d.changing = true;
    try{ return await f(); } finally{ d.changing = false; }
  };
  d.open = () => change(async () => { if(!d.opened){ await settle(15); d.opened = true; d.opens++; } });
  d.close = () => change(async () => { await settle(1); d.opened = d.claimed = false; });
  d.claimInterface = () => change(async () => {
    if(!d.opened) throw new Error('The device must be opened first.');
    if(d.claimed) return;
    const [ms, err] = claims[Math.min(d.tries++, claims.length - 1)];
    await settle(ms, err);
    d.claimed = true;
  });
  d.controlTransferOut = () => settle(1);
  d.transferOut = () => settle(1).then(() => ({ status: 'ok' }));
  d.transferIn = () => settle(1e6);
  return d;
}
const plug = d => { bus.push(d); on.connect({ device: d }); };
const unplug = d => { bus = bus.filter(x => x !== d); d.gone = true; d.opened = false; on.disconnect({ device: d }); for(const w of [...d.waits]) w('The device was disconnected.'); };
const until = async (what, f, ms) => { const t0 = Date.now(); while(!f()){ assert(Date.now() - t0 < ms, what + '\n' + logs.join('\n')); await sleep(10); } };
const puck = claims => device('FXB9960200001', [vendor, hid], claims);
const fails = [];
async function test(name, f){
  bus = []; logs.length = 0;
  try{ await f(); console.log('ok   ' + name); }catch(e){ fails.push(name); console.log('FAIL ' + name + ': ' + String(e.message).split('\n')[0]); }
  for(const d of bus.slice()) unplug(d);
  S.dev = null; S.polling = false;
  await sleep(700);
}
// connected, then the reboot; the new device object comes back `dark` ms later
async function reboot(next, dark = 700){
  const old = puck();
  plug(old);
  await until('first connect', () => S.dev === old, 5000);
  unplug(old);
  await sleep(dark);
  plug(next);
}

await test('a plain reboot reconnects', async () => {
  const d = puck();
  await reboot(d);
  await until('not reconnected', () => S.dev === d && d.claimed, 1000);
});

await test('another permitted device without the panel interface is passed over', async () => {
  const valve = device('FXB9960000002', [hid]), d = puck();
  bus.push(valve);
  await reboot(d);
  await until('not reconnected', () => S.dev === d && d.claimed, 1500);
  assert.equal(valve.opens, 0, 'the other device was opened');
});

await test('a claim that fails after the driver wait is tried again', async () => {
  const d = puck([[900, 'Unable to claim interface.'], [5, null]]);
  await reboot(d);
  await until('not reconnected', () => S.dev === d && d.claimed, 3000);
});

await test('a page loaded while the driver binds keeps trying', async () => {
  const d = puck([[5, 'Unable to claim interface.'], [5, null]]);
  bus.push(d);
  await P.autoConnect();
  await until('not connected', () => S.dev === d && d.claimed, 1500);
});

await test('a puck that drops while it is being opened does not break the next one', async () => {
  const half = puck([[5000, null]]), d = puck();
  await reboot(half);
  await sleep(150);
  unplug(half);
  await sleep(100);
  plug(d);
  await until('not reconnected', () => S.dev === d && d.claimed, 1000);
  await sleep(700);
  assert.equal(S.dev, d);
});

await test('S.dev is set only once the puck can be used', async () => {
  const d = puck([[600, null]]);
  await reboot(d);
  await sleep(200);
  assert.equal(S.dev, null);
  await until('not connected', () => S.dev === d, 1500);
});

await test('the same puck comes first when two are permitted', async () => {
  const other = device('FXB9960200002', [vendor, hid]), d = puck();
  const old = puck();
  plug(old);
  await until('first connect', () => S.dev === old, 5000);
  bus.unshift(other);
  unplug(old);
  // Windows brings the puck back after the retry has seen only the other one
  await sleep(1200);
  assert.notEqual(S.dev, other, 'took the other puck');
  plug(d);
  await until('not reconnected', () => S.dev === d, 1500);
});

// from here time runs 20 times faster
{ const now = Date.now, t0 = now(), later = setTimeout;
  Date.now = () => t0 + (now() - t0) * 20;
  globalThis.setTimeout = (f, ms, ...a) => later(f, ms / 20, ...a); }
const hint = () => els['#connHint'].textContent;

await test('a puck held by another program: one message, one log line, and it connects once free', async () => {
  const claims = [[5, 'Unable to claim interface.']], d = puck(claims);
  await reboot(d);
  await until('no message', () => /^Couldn't open/.test(hint()), 14000);
  claims[0] = [5, null];
  await until('not connected', () => S.dev === d, 10000);
  assert.equal(hint(), '');
  assert.equal(logs.filter(l => /Unable to claim/.test(l)).length, 1);
});

await test('a puck the browser has no permission for: says so, stops, and still answers a later connect', async () => {
  const old = puck(), d = puck();
  plug(old);
  await until('first connect', () => S.dev === old, 5000);
  unplug(old);
  await sleep(15000);
  assert.equal(hint(), '');
  await until('no message', () => /^Puck not found/.test(hint()), 16000);
  await until('still looking', () => els['#connState'].textContent === 'disconnected', 20000);
  plug(d);
  await until('not reconnected', () => S.dev === d, 5000);
  assert.equal(hint(), '');
});

await test('picking by hand: a closed picker says nothing, a failure says why', async () => {
  chosen = () => { throw Object.assign(new Error('No device selected.'), { name: 'NotFoundError' }); };
  await P.connect();
  assert.equal(hint(), '');
  const d = puck([[5, 'Access denied.'], [5, null]]);
  bus.push(d);
  chosen = () => d;
  await P.connect();
  assert.match(hint(), /^Couldn't open/);
  assert.equal(els['#connHint'].title, 'Access denied.');
  await until('not connected', () => S.dev === d, 5000);
  await P.connect(); // Reconnect on the connected puck starts it over
  assert.equal(S.dev, d);
  assert.equal(d.opens, 3);
});

await test('a tool board, or a device a tool holds, is never taken for the puck', async () => {
  const board = Object.assign(device('SNIFFER0001', [vendor]), T.SNIFFER_ID);
  const spare = device('FXB9960300003', [vendor, hid]), d = puck();
  bus.push(board);
  const said = [], link = new T.ToolLink({ log: m => said.push(m), onData(){}, onState(){} });
  chosen = () => spare;
  bus.push(spare);
  assert(await link.connect([], () => false), said.join());
  await reboot(d);
  await until('not reconnected', () => S.dev === d && d.claimed, 1500);
  assert.equal(board.opens, 0, 'the tool board was opened');
  assert.equal(link.dev, spare, 'the tool lost its device');
  // the tool refuses the puck in use, and lets go of a device the user picks for the panel
  chosen = () => d;
  assert.equal(await link.connect([], x => x === S.dev), false);
  assert.equal(link.dev, spare);
  chosen = () => spare;
  await P.connect();
  assert.equal(link.dev, null);
  assert.equal(S.dev, spare);
  // the exclusion list is newer than WebUSB: a browser without it can hand the board over
  chosen = () => board;
  await P.connect();
  assert.equal(S.dev, spare);
  assert.equal(board.opens, 0);
});

console.log(fails.length ? 'panel_reconnect: ' + fails.length + ' failed' : 'panel_reconnect: ok');
process.exit(fails.length ? 1 : 0);
