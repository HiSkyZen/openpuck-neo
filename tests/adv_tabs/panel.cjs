// The Advanced page's tabs under jsdom: the six tabs in order, every card in one of them, all there in every mode and
// without a puck, the hash the old tool addresses redirect to, and both tools driven through a fake board while the
// panel is connected to a puck.
//   NODE_PATH=<jsdom's node_modules> node tests/adv_tabs/panel.cjs
const fs=require('fs'),path=require('path'),assert=require('assert'),{pathToFileURL}=require('url');
const {JSDOM}=require('jsdom');
const js=path.join(__dirname,'../../panel');
// the style sheet is not needed here, and jsdom's cascade over it is most of a run's time
const html=fs.readFileSync(path.join(js,'index.html'),'utf8').replace(/<style>[\s\S]*?<\/style>/,'<style>.hide{display:none}</style>');
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
(async()=>{
const dom=new JSDOM(html,{url:'http://localhost/#adv-sniffer',pretendToBeVisual:true}),w=dom.window;
for(const k of ['window','document','navigator','location','localStorage','history','getComputedStyle','prompt','CustomEvent','Event','MutationObserver','NodeFilter','Node','HTMLElement','HTMLInputElement','HTMLSelectElement','requestAnimationFrame'])
  Object.defineProperty(globalThis,k,{value:k==='window'?w:(typeof w[k]==='function'&&!/^[A-Z]/.test(k)?w[k].bind(w):w[k]),configurable:true,writable:true});
globalThis.addEventListener=w.addEventListener.bind(w);globalThis.confirm=()=>true;globalThis.fetch=async()=>({ok:false,json:async()=>[]});
const mod=f=>import(pathToFileURL(path.join(js,f)).href);
{ await mod('onoff.js');
  const proto=w.HTMLSelectElement.prototype,base=Object.getOwnPropertyDescriptor(proto,'value'),own=new WeakMap(),define=Object.defineProperty;
  define(proto,'value',{configurable:true,get(){return (own.get(this)||base).get.call(this);},set(v){(own.get(this)||base).set.call(this,v);}});
  Object.defineProperty=(o,k,d)=>o instanceof w.HTMLSelectElement&&k==='value'?(own.set(o,d),o):define(o,k,d); }
let pick=null;
Object.defineProperty(w.navigator,'usb',{value:{addEventListener(){},getDevices:async()=>[],requestDevice:async()=>pick}});
await mod('app.js');
const {S}=await mod('state.js'),{panelShow}=await mod('nav.js'),{applyBlob}=await mod('status.js');
const $=q=>document.querySelector(q),$$=q=>[...document.querySelectorAll(q)];
const hidden=el=>el.classList.contains('hide')||el.classList.contains('cat-off');
const open=()=>$$('#pgAdv [data-adv]').filter(p=>!hidden(p)).map(p=>p.dataset.adv);

// ---- the tabs ----
assert.deepEqual($$('#advTabs .slot-tab').map(b=>b.textContent),['RF channels','RF Sniffer','Switch 2 BLE','Switch 2 GATT','PC & DirectInput','Feedback & gyro']);
assert.equal($$('#pgAdv .card').filter(c=>!c.closest('[data-adv]')).length,0,'a card outside the tabs');
const home={rfRecoveryCard:'rf',advHitchCard:'rf',advHostCard:'pc',advDiCard:'pc',rumbleTest:'feel',rumbleHdTest:'feel',imuView:'feel',stImu:'feel',sw2PairCard:'sw2ble',sw2LinkCard:'sw2ble',sw2WakeCard:'sw2ble',snfConnect:'sniffer',gpConnect:'gatt'};
for(const [id,t] of Object.entries(home)) assert.equal($('#'+id).closest('[data-adv]').dataset.adv,t,id);

// ---- no puck: the address of the old sniffer page opens the tool ----
assert(!hidden($('#panel'))&&!hidden($('#pgAdv')));assert.deepEqual(open(),['sniffer']);
for(const b of $$('#advTabs .slot-tab')){ b.onclick(); assert.deepEqual(open(),[b.dataset.tab]); assert.equal(w.location.hash,'#adv-'+b.dataset.tab); }
const need=t=>$('[data-adv="'+t+'"] .adv-need');
for(const t of ['rf','sw2ble','pc','feel']) if(need(t)) assert(!hidden(need(t))&&/^Connect a puck/.test(need(t).textContent),t);
$('#toolsClose').onclick();assert(hidden($('#panel')));
$('#toolsHome button[data-tab="gatt"]').onclick();assert(!hidden($('#panel')));assert.deepEqual(open(),['gatt']);

// ---- a puck: every tab in every mode ----
const mode=m=>{const p=Array(260).fill(0);p[0]=31;p[1]=m;return new Uint8Array(p);};
S.dev={serialNumber:'x'};panelShow();
for(const m of [0,5,14,15,17,22,27]){ applyBlob(mode(m)); assert.equal($$('#advTabs .slot-tab').filter(b=>!hidden(b)).length,6,'mode '+m); }
assert(/firmware/.test(need('pc').textContent)&&!hidden(need('pc')));assert(hidden(need('feel')));
assert.deepEqual(open(),['gatt'],'a status blob moved the tab');

// ---- the tools next to the puck connection ----
function board(productId,productName){
  const ep=[{type:'bulk',direction:'in',endpointNumber:1},{type:'bulk',direction:'out',endpointNumber:2}];
  let give;const q=[],d={vendorId:0x28DE,productId,productName,out:[],opened:false,configuration:{interfaces:[{interfaceNumber:0,alternate:{interfaceClass:255,interfaceSubClass:0,endpoints:ep}}]},
    open:async()=>{d.opened=true;},close:async()=>{d.opened=false;},claimInterface:async()=>{},controlTransferOut:async()=>{},
    transferOut:async(e,b)=>{d.out.push([...b]);},
    transferIn:()=>new Promise(r=>{give=r;if(q.length)give(q.shift());}),
    feed(a){const u=new Uint8Array(a),r={status:'ok',data:new DataView(u.buffer)};give?give(r):q.push(r);}};
  return d;
}
const sn=board(0x534E,'OpenPuck Sniffer');pick=sn;
await $('#snfConnect').onclick();assert.equal($('#snfState').textContent,'connected');
await $('#snfCap').onclick();assert.deepEqual(sn.out,[[1]]);assert.equal($('#snfCap').textContent,'End capture');
const pkt=(t,raw)=>[0xC0,0xDE,raw.length,t&255,t>>8,0,0,44,1,60,1,...raw];
const st=[0xC1,0xDE,1,44,1,2,3,4,0x5a,0,0,0,2,9,8,7,6,0x5b,1,3,0,0x92];
Object.defineProperty($('#snfTbl'),'offsetParent',{get:()=>document.body});
const stream=[...st,...pkt(1000,[4,0,0xE3,1,2]),...pkt(2000,[49,0,0xF1,0x45,0])];
sn.feed(stream.slice(0,30));await sleep(5);sn.feed(stream.slice(30));await sleep(60); // a frame split across two transfers
assert.equal($('#snfRec').textContent,'2');assert.equal($('#snfDrop').textContent,'3');assert.equal($('#snfAcq').textContent,'Capturing (known controller)');
assert.deepEqual($$('#snfRows tr').map(r=>r.children[2].textContent),['P→C','C→P']);
$('#snfHide').checked=true;$('#snfHide').dispatchEvent(new w.Event('input'));
assert.deepEqual($$('#snfRows tr').map(r=>r.children[5].textContent),['e3']);
$('#snfSess6').value='01 02 03 04 5a 44';$('#snfSetSess').onclick();assert.deepEqual(sn.out.at(-1),[5,1,2,3,4,0x5a,44]);
$('#snfIbex').value='EF7171B4';$('#snfLock').onclick();assert.deepEqual(sn.out.at(-1),[7,0xB4,0x71,0x71,0xEF]);

const gp=board(0x8029,'OpenPuck NS2 GATT Probe');pick=gp;
await $('#gpConnect').onclick();assert(!$('#gpGc').disabled&&hidden($('#gpOther')));
$('#gpGc').onclick();$('#gpProPair').onclick();assert.deepEqual(gp.out,[[0x73],[0x6B]]);
gp.feed([...Buffer.from('noise\nRESULT 0007 val')]);await sleep(5);gp.feed([...Buffer.from('ue=<b>AA\n')]);await sleep(5);
assert.equal($('#gpRes').textContent,'RESULT 0007 value=<b>AA');assert($('#gpRes .hit'));assert(/noise/.test($('#gpLog').textContent));
// the panel's own puck is refused, and the board stays
pick=S.dev;await $('#gpConnect').onclick();assert(/Pick another board/.test($('#gpLog').textContent));assert.equal($('#gpState').textContent,'connected');
// a board that still runs OpenPuck: only its bootloader
const spare=board(0x1304,'Steam Controller Puck');pick=spare;
await $('#gpConnect').onclick();assert(!gp.opened&&$('#gpGc').disabled&&!hidden($('#gpOther')));
await $('#gpBoot').onclick();assert.deepEqual(spare.out,[[0x0C]]);

// ---- the puck reboots while a tool is open: the page stays ----
S.dev=null;panelShow();assert(!hidden($('#panel')));assert.equal($('#snfState').textContent,'connected');
console.log('advanced tabs panel: ok');process.exit(0);
})().catch(e=>{console.error(e);process.exit(1);});
