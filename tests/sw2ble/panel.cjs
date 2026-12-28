// The Switch 2 BLE tab and the wake card on the Mode page under jsdom, driven through a fake puck: what each state
// shows, which op each button sends, the poll only while the tab is on screen, the wake setting, and the pairings in
// a backup.
//   NODE_PATH=<jsdom's node_modules> node tests/sw2ble/panel.cjs
const fs=require('fs'),path=require('path'),assert=require('assert'),{pathToFileURL}=require('url');
const {JSDOM}=require('jsdom');
const js=path.join(__dirname,'../../panel');
// the style sheet is not needed here, and jsdom's cascade over it is most of a run's time
const html=fs.readFileSync(path.join(js,'index.html'),'utf8').replace(/<style>[\s\S]*?<\/style>/,'<style>.hide{display:none}</style>');
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
let yes=true;
(async()=>{
const dom=new JSDOM(html,{url:'http://localhost/#adv-sw2ble',pretendToBeVisual:true}),w=dom.window;
for(const k of ['window','document','navigator','location','localStorage','history','getComputedStyle','prompt','CustomEvent','Event','MutationObserver','NodeFilter','Node','HTMLElement','HTMLInputElement','HTMLSelectElement','requestAnimationFrame'])
  Object.defineProperty(globalThis,k,{value:k==='window'?w:(typeof w[k]==='function'&&!/^[A-Z]/.test(k)?w[k].bind(w):w[k]),configurable:true,writable:true});
globalThis.addEventListener=w.addEventListener.bind(w);globalThis.confirm=()=>yes;globalThis.fetch=async()=>({ok:false,json:async()=>[]});
const mod=f=>import(pathToFileURL(path.join(js,f)).href);
{ await mod('onoff.js');
  const proto=w.HTMLSelectElement.prototype,base=Object.getOwnPropertyDescriptor(proto,'value'),own=new WeakMap(),define=Object.defineProperty;
  define(proto,'value',{configurable:true,get(){return (own.get(this)||base).get.call(this);},set(v){(own.get(this)||base).set.call(this,v);}});
  Object.defineProperty=(o,k,d)=>o instanceof w.HTMLSelectElement&&k==='value'?(own.set(o,d),o):define(o,k,d); }

Object.defineProperty(w.navigator,'usb',{value:{addEventListener(){},getDevices:async()=>[],requestDevice:async()=>null}});
await mod('app.js');
const {S}=await mod('state.js'),{panelShow}=await mod('nav.js'),{applyBlob}=await mod('status.js'),{advTabShow}=await mod('advtabs.js');
const {sw2ReadAll,sw2Restore}=await mod('sw2ble.js'),{transact}=await mod('pipe.js');
const $=q=>document.querySelector(q),hidden=el=>el.classList.contains('hide');

// the puck: frame 0xC0 from its state, 0xC1 per kind, and every op it got
const base=k=>[2,0,0,0,0,k],bond=k=>Array.from({length:48},(_,i)=>(k*50+i)&255);
const puck={mode:0,flags:0x08,live:3,wake:0,left:0,links:[[0,0,0,0],[0,0,0,0]],kinds:[[7,0xAB,0xCD,0],[0,0,0,0],[5,1,2,0]],ops:[],keep:[bond(0),null,bond(2)]};
const q=[];
const status=()=>[0xC0,26,1,puck.live,puck.flags,puck.wake,puck.left&255,puck.left>>8,...puck.links.flat(),...puck.kinds.flat()];
const dev={serialNumber:'x',opened:true,transferOut:async(e,b)=>{
    const o=[...new Uint8Array(b.buffer||b)];
    if(o[0]===0x4E||o[0]===0x4F) puck.ops.push(o); else { if(o[0]===2) puck.ops.push(o); return {status:'ok'}; }
    if(o[0]===0x4F&&o[2]===2&&o[7]===o[1]) puck.keep[o[1]]=o.slice(8);
    if(o[0]===0x4E&&o[1]===6){const k=puck.keep[o[2]];q.push([0xC1,56,o[2],k?1:0,...(k?base(o[2]):Array(6).fill(0)),...(k||Array(48).fill(0))]);}
    else q.push(status());
    return {status:'ok'};},
  transferIn:async()=>{ while(!q.length) await sleep(2); return {status:'ok',data:new DataView(new Uint8Array(q.shift()).buffer)}; }};
const blob=(cap4=0x7F,wake=1)=>{const p=new Uint8Array(260);p[0]=31;p[1]=puck.mode;p[252]=0x80|wake<<2;p[255]=cap4;return p;};
const apply=(...a)=>applyBlob(blob(...a));
// other polls of the panel may hold the pipe for a moment: wait for the next answer that is ours
const got=async(n,ms=4000)=>{for(const end=Date.now()+ms;puck.ops.length<n&&Date.now()<end;) await sleep(5);await sleep(15);};
const seen=async()=>{puck.ops.length=0;advTabShow('rf');advTabShow('sw2ble');await got(1);};
const until=async a=>{for(const end=Date.now()+4000;!puck.ops.some(o=>o[1]===a)&&Date.now()<end;) await sleep(5);await sleep(15);};
const row=i=>{const r=$('#sw2Pairs').children[i],b=[...r.querySelectorAll('button')];return {name:r.children[0].textContent,state:r.children[1].textContent,host:r.children[2].textContent,
  show:b.filter(x=>!hidden(x)&&!x.disabled).map(x=>x.textContent),press:t=>b.find(x=>x.textContent===t).onclick()};};

// ---- older firmware: the tab says so, no card, no op ----
S.dev=dev;panelShow();apply(0x3F);advTabShow('sw2ble');await sleep(60);
for(const id of ['sw2PairCard','sw2LinkCard','sw2WakeCard','ns2WakeCard']) assert(hidden($('#'+id)),id);
assert(/firmware/.test($('[data-adv="sw2ble"] .adv-need').textContent));assert.equal(puck.ops.length,0);

// ---- a mode without Bluetooth: what is saved, nothing live ----
apply();await seen();
for(const id of ['sw2PairCard','sw2LinkCard','sw2WakeCard','ns2WakeCard']) assert(!hidden($('#'+id)),id);
assert.deepEqual(puck.ops[0],[0x4E,0,0]);
assert.deepEqual([0,1,2].map(i=>[row(i).name,row(i).state,row(i).host]),[['Joy-Con 2','saved','console AB:CD'],['Pro Controller 2','not paired',''],['NSO GameCube','saved','console 01:02']]);
assert.deepEqual(row(0).show,['Switch to this mode','Delete']);assert.deepEqual(row(1).show,['Switch to this mode']);
assert.equal($('#sw2Now').textContent,'Bluetooth is off in this mode.');assert.equal($('#sw2Links').children.length,0);
assert($('#sw2Grip').disabled&&$('#sw2WakeNow').disabled);assert.equal($('#sw2WakeState').textContent,'not in this mode');

// ---- deleting asks first, and works in this mode ----
yes=false;puck.ops.length=0;row(2).press('Delete');await sleep(20);assert(!puck.ops.some(o=>o[1]===3));
yes=true;puck.ops.length=0;puck.kinds[2]=[0,0,0,1];row(2).press('Delete');await until(3);assert.deepEqual(puck.ops.find(o=>o[1]===3),[0x4E,3,2]);assert.equal(row(2).state,'not paired');

// ---- a USB Switch mode: the wake is ready ----
puck.mode=4;puck.flags=0x18;apply();await seen();assert.equal($('#sw2WakeState').textContent,'ready');
puck.wake=1;puck.ops.length=0;$('#sw2WakeNow').onclick();await until(5);assert.deepEqual(puck.ops.find(o=>o[1]===5),[0x4E,5,0]);
assert.equal($('#sw2WakeState').textContent,'calling the console');assert($('#sw2WakeNow').disabled);puck.wake=0;
puck.flags=0x08;puck.kinds[0]=[0,0,0,0];await seen();assert.equal($('#sw2WakeState').textContent,'no saved pairing');
puck.flags=0;await seen();assert.equal($('#sw2WakeState').textContent,'off');

// ---- Joy-Con 2 mode: connected, then pairing anew and back ----
puck.mode=14;puck.flags=0x4C;puck.live=0;puck.kinds[0]=[7,0xAB,0xCD,0];puck.links=[[7,4,0,0],[1,12,8,3]];apply();await seen();
assert.equal(row(0).state,'connected');assert.deepEqual(row(0).show,['Pair anew','Delete']);
const links=[...$('#sw2Links').children].map(r=>[...r.children].filter(e=>!hidden(e)).map(e=>e.textContent));
assert.deepEqual(links,[['Left','connected','15.00 ms','disconnects: 3, last: signal lost'],['Right','connected','encrypted','sending input','5.00 ms']]);
assert.equal($('#sw2Now').textContent,'Connected to the console.');assert.equal($('#sw2WakeState').textContent,'console connected');
puck.ops.length=0;$('#sw2Grip').onclick();await until(4);assert.deepEqual(puck.ops.find(o=>o[1]===4),[0x4E,4,0]);
puck.ops.length=0;puck.flags=0x6B;puck.left=300;puck.links=[[0,0,0,0],[0,0,0,0]];row(0).press('Pair anew');await sleep(20);
assert.deepEqual(puck.ops.find(o=>o[1]===1),[0x4E,1,0]);assert.equal(row(0).state,'pairing');assert.deepEqual(row(0).show,['Cancel pairing','Delete']);
assert(/^Pairing: open Controllers/.test($('#sw2Now').textContent)&&/ 300 s /.test($('#sw2Left').textContent)&&!hidden($('#sw2Left')));
puck.ops.length=0;puck.flags=0x59;puck.left=0;row(0).press('Cancel pairing');await until(2);assert.deepEqual(puck.ops.find(o=>o[1]===2),[0x4E,2,0]);
assert.equal(row(0).state,'saved');assert(hidden($('#sw2Left')));assert.equal($('#sw2Now').textContent,'Waiting for the paired console.');
puck.kinds[0]=[5,0xAB,0xCD,0];await seen();assert.equal(row(0).host,'right only, console AB:CD');
// one link for the single controllers
puck.mode=17;puck.live=1;puck.kinds[1]=[5,9,9,0];puck.links=[[7,4,0,0],[0,0,0,0]];apply();await seen();
assert.equal($('#sw2Links').children.length,1);assert.equal($('#sw2Links').firstChild.firstChild.textContent,'Link');

// ---- the poll runs only while the tab is on screen ----
puck.ops.length=0;await sleep(2200);assert(puck.ops.length>=1);
advTabShow('rf');await sleep(40);puck.ops.length=0;await sleep(1300);assert.equal(puck.ops.length,0);

// ---- the switch on the Mode page ----
assert.equal(+$('#ns2Wake').value,1);apply(0x7F,0);assert.equal(+$('#ns2Wake').value,0);
puck.ops.length=0;$('#ns2Wake').value=1;$('#ns2Wake').onchange();await got(1);assert.deepEqual(puck.ops[0],[2,236,1]);
assert(/Pro Controller/.test($('#sw2WakeModes').textContent)&&!/undefined/.test($('#sw2WakeModes').textContent));

// ---- backup: out, back in, another puck's refused ----
const all=await transact(sw2ReadAll);assert.deepEqual(all.map(r=>r.kind),[0,2]);assert(all.every(r=>r.rec.length===108));
puck.keep=[null,null,null];assert.deepEqual(await transact(sw2ReadAll),[]);
assert.deepEqual(await transact(()=>sw2Restore(all)),[2,0]);assert.deepEqual(puck.keep,[bond(0),null,bond(2)]);
puck.keep=[null,null,null];
assert.deepEqual(await transact(()=>sw2Restore([{kind:0,rec:'04'+all[0].rec.slice(2)},{kind:7,rec:all[0].rec},{kind:0,rec:'zz'}])),[0,3]);
console.log('Switch 2 BLE panel: ok');process.exit(0);
})().catch(e=>{console.error(e);process.exit(1);});
