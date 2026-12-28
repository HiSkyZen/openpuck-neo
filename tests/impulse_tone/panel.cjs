// The impulse trigger tones in the panel, under jsdom against a fake puck: the record logic (impcfg.js) against the
// firmware's own verdicts when a file made by "run.py --vectors" is given, the card's controls and what they send, older
// firmware, profile reset, and the backup.
//   NODE_PATH=<jsdom's node_modules> node tests/impulse_tone/panel.cjs [vectors]
const fs=require('fs'),path=require('path'),assert=require('assert'),{pathToFileURL}=require('url');
const {JSDOM}=require('jsdom');
const js=path.join(__dirname,'../../panel');
const html=fs.readFileSync(path.join(js,'index.html'),'utf8');
let cleanup=()=>{};
(async()=>{
const dom=new JSDOM(html,{url:'http://localhost/'}),w=dom.window;
const timers=[],setIntervalNode=setInterval;globalThis.setInterval=(...a)=>{const t=setIntervalNode(...a);timers.push(t);return t;};
cleanup=()=>{timers.forEach(clearInterval);w.close();};
for(const k of ['window','document','navigator','location','localStorage','history','getComputedStyle','prompt','CustomEvent','Event','MutationObserver','NodeFilter','Node','HTMLElement','HTMLInputElement','HTMLSelectElement','HTMLButtonElement','Element'])
  Object.defineProperty(globalThis,k,{value:k==='window'?w:(typeof w[k]==='function'&&!/^[A-Z]/.test(k)?w[k].bind(w):w[k]),configurable:true,writable:true});
globalThis.addEventListener=w.addEventListener.bind(w);globalThis.confirm=()=>true;globalThis.fetch=async()=>({ok:false,json:async()=>[]});
const mod=f=>import(pathToFileURL(path.join(js,f)).href);
const C=await mod('impcfg.js');

// ---- impcfg.js ----
const D=C.impBytes(C.impDefaults());
assert.deepEqual(D,[9,0,20,40,200,2,160,175,200,220,0,0,0,0,50,0,0]);
assert(C.impValid(D));assert.deepEqual(C.impBytes(C.impParse(D)),D);
for(const bad of [null,[],D.slice(1),[...D,0],D.map(String),D.with?D.with(0,9.5):[9.5,...D.slice(1)]])assert(!C.impValid(bad));
if(process.argv[2]){
  let n=0,good=0;
  for(const l of fs.readFileSync(process.argv[2],'utf8').trim().split('\n')){
    const a=l.trim().split(' ');
    if(a[0]==='gain'){assert.equal(C.impParse(C.impFromGain(+a[1])).level,+a[2],l);continue;}
    const b=a.map(Number),ok=b.pop();
    assert.equal(C.impValid(b),!!ok,l);n++;good+=ok;
    if(ok)assert.deepEqual(C.impBytes(C.impParse(b)),b);
  }
  assert(n>=4000&&good>500&&good<n-500,n+' '+good);
}
// what a record plays at a strength, as impToneHz without the hysteresis
const hz=(c,a)=>{let i=0;while(i<c.splits.length&&a>=c.splits[i])i++;const f=i?c.splits[i-1]:0,t=i<c.splits.length?c.splits[i]:100,[lo,hi]=c.ranges[i];return lo+Math.floor((a-f)*(hi-lo)/(t-f));};
{ const c=C.impDefaults(),was=C.impDefaults();
  assert.equal(C.impAddRange(c),2);assert.deepEqual(c.ranges,[[160,175],[200,210],[210,220]]);assert.deepEqual(c.splits,[50,75]);
  assert.equal(C.impAddRange(c),1);assert.deepEqual(c.splits,[25,50,75]);
  assert.equal(C.impAddRange(c),-1);
  for(let a=1;a<=100;a++)assert(Math.abs(hz(c,a)-hz(was,a))<=1,String(a));
  assert(C.impValid(C.impBytes(c)));
  C.impSetSplit(c,1,99);assert.deepEqual(c.splits,[25,74,75]);C.impSetSplit(c,0,0);assert.equal(c.splits[0],1);C.impSetSplit(c,2,100);assert.equal(c.splits[2],99);
  C.impRemoveRange(c,0);assert.deepEqual(c.splits,[74,99]);C.impRemoveRange(c,1);assert.deepEqual(c.splits,[99]);C.impRemoveRange(c,1);assert.deepEqual(c.splits,[]);
  assert(!C.impRemoveRange(c,0));assert(C.impValid(C.impBytes(c)));
  const p=[100,120];C.impSetEnd(p,0,130);assert.deepEqual(p,[130,130]);C.impSetEnd(p,1,90);assert.deepEqual(p,[90,90]); }
// any run of edits keeps a record the firmware takes
{ let seed=5;const rnd=n=>(seed=seed*1103515245+12345&0x7fffffff)%n;const c=C.impDefaults();
  for(let i=0;i<20000;i++){
    const k=rnd(5);
    if(k===0)C.impAddRange(c);else if(k===1)C.impRemoveRange(c,rnd(c.ranges.length));
    else if(k===2&&c.splits.length)C.impSetSplit(c,rnd(c.splits.length),rnd(100));
    else if(k===3)C.impSetEnd(c.ranges[rnd(c.ranges.length)],rnd(2),40+rnd(211));else C.impSetEnd(c.lfo,rnd(2),rnd(61));
    assert(C.impValid(C.impBytes(c)),JSON.stringify(c));
  } }

// ---- the fake puck ----
// jsdom refuses an accessor on a <select> itself (onoff.js puts one there): keep those beside the prototype's
{ await mod('onoff.js');
  const proto=w.HTMLSelectElement.prototype,base=Object.getOwnPropertyDescriptor(proto,'value'),own=new WeakMap(),define=Object.defineProperty;
  define(proto,'value',{configurable:true,get(){return (own.get(this)||base).get.call(this);},set(v){(own.get(this)||base).set.call(this,v);}});
  Object.defineProperty=(o,k,d)=>o instanceof w.HTMLSelectElement&&k==='value'?(own.set(o,d),o):define(o,k,d); }
await mod('app.js');
const {S,LOG}=await mod('state.js'),{applyBlob}=await mod('status.js'),{typeEls}=await mod('types.js');
const {XBSX_TYPE}=await mod('profiles.js'),{PSF,PS_XBSX,psLoad}=await mod('profset.js'),{buildBackup,importBackup,exportBackup}=await mod('backup.js');
const p=Array(260).fill(0);p[0]=31;p[60]=1;p[51]=100;p[251]=0x40;p[258]=0x41;
for(let et=0;et<4;et++){p[210+et]=100;for(let k=0;k<4;k++)p[214+4*k+et]=[70,3,9,0][k];}
const FIELDS=75,rec=()=>{const r=Array(FIELDS).fill(0);r[PSF.IMP_GAIN]=4;r[PSF.HAP+6]=1;return r;};
let sets,tones,active,refuse;
const boot=cap4=>{sets=[...Array(8)].map(()=>[rec(),rec(),rec()]);tones=[D,D,D].map(t=>t.slice());active=0;refuse=false;p[255]=cap4;};
const writes=[];let last=[0];
const frame=(m,a,len=a.length)=>({status:'ok',data:new DataView(new Uint8Array([m,len,...a]).buffer)});
const map=()=>[...Array(24).fill(1),0,0];
const bonds=Array(98).fill(0);
S.dev={serialNumber:'test',
  transferOut:async(ep,b)=>{const a=Array.from(b);writes.push(a);last=a;const op=a[0];
    if(op===0x49)sets[a[1]][a[2]][a[3]]=a[4];
    if(op===0x4D&&!refuse)tones[a[1]]=a.slice(2);
    if(op===0x2F&&a[1]===XBSX_TYPE)tones[a[2]]=D.slice();
    if(op===0x32&&a[1]===XBSX_TYPE)tones[a[3]]=tones[a[2]].slice();
    return {status:'ok'};},
  transferIn:async()=>{const op=last[0];
    if(op===0x4C||op===0x4D)return frame(0xBF,[1,3,17,active,...tones.flat()]);
    if(op===0x48||op===0x49)return frame(0xBE,[1,last[1],3,FIELDS,0,...sets[last[1]].flat()]);
    if(op===0x34||op>=0x2C&&op<=0x33&&last[1]===4)return frame(0xB0,[1,4,0,3,0,0,4,5]);
    if(op>=0x11&&op<=0x1A)return {status:'ok',data:new DataView(new Uint8Array([0xAA,1,1,...Array(23).fill(0)]).buffer)};
    if(op>=0x2C&&op<=0x33)return frame(0xB0,[1,last[1],0,3,24,...map(),...map(),...map(),0,4,5]);
    if(op===0x09)return frame(0xA7,bonds);
    if(op===0x27)return frame(0xAE,Array(55).fill(0));
    return frame(0xA5,p,250);}};
const settle=async()=>{for(let i=0;i<4;i++)await new Promise(r=>setTimeout(r,8));};
const connect=async cap4=>{boot(cap4);S.profset=null;S.impTones=null;S.cap4=0;S.profiles=S.profiles.map(()=>null);S.profileSel=[];S.profileSel[XBSX_TYPE]=0;S.mapKind=XBSX_TYPE;
  applyBlob(new Uint8Array(p));await settle();await psLoad(PS_XBSX);await settle();};
const card=[...document.querySelectorAll('.card')].find(c=>c.querySelector('h2')&&c.querySelector('h2').textContent==='Impulse triggers');
const box=card.querySelector('.imptone'),shown=e=>{for(;e&&e!==card.parentElement;e=e.parentElement)if(e.classList.contains('hide'))return false;return true;};
const rowOf=label=>[...card.querySelectorAll('.row')].find(r=>r.querySelector('label')&&r.querySelector('label').textContent===label&&shown(r));
const val=label=>rowOf(label).querySelector('.val').textContent;
const btn=t=>[...box.querySelectorAll('button')].find(b=>b.textContent===t);
const fire=(el,t)=>el.dispatchEvent(new w.Event(t,{bubbles:true}));
const sent=async fn=>{const n=writes.length;await fn();await settle();return writes.slice(n).filter(a=>a[0]===0x4D);};
const drag=(el,v)=>{el.value=String(v);fire(el,'input');fire(el,'change');};
const ends=label=>rowOf(label).querySelectorAll('input');

// firmware without the tones: the one strength, and nothing sent
await connect(0x1F);
assert(!shown(box));assert(rowOf('Trigger haptics strength'));assert(!writes.some(a=>a[0]===0x4C));
assert([...card.querySelectorAll('li')].filter(shown).length===4);

await connect(0x3F);
assert.deepEqual(S.impTones,[D,D,D]);assert(shown(box));
assert(!rowOf('Trigger haptics strength')&&!rowOf('Grip strength'));
assert([...card.querySelectorAll('li')].filter(shown).length===3);
assert.equal(val('Trackpad strength'),'+9 dB (default)');assert.equal(val('LFO speed'),'20–40 Hz (default)');assert.equal(val('LFO depth'),'200 (default)');
assert.equal(val('Range 1'),'160–175 Hz');assert.equal(val('Range 2'),'200–220 Hz');assert.equal(val('Range 2 starts at'),'50%');assert(!rowOf('Range 1 starts at')&&!rowOf('Range 3'));
// a drag shows every step and sends on release, the whole record
{ const el=ends('Range 1')[0];
  assert.equal((await sent(()=>{el.value='150';fire(el,'input');})).length,0);assert.equal(val('Range 1'),'150–175 Hz');
  const s=await sent(()=>fire(el,'change'));assert.deepEqual(s,[[0x4D,0,...D.slice(0,6),150,...D.slice(7)]]); }
assert.equal((await sent(()=>drag(ends('Range 1')[0],190))).length,1);assert.equal(val('Range 1'),'190 Hz');
await sent(()=>drag(ends('LFO speed')[1],55));assert.equal(tones[0][3],55);
await sent(()=>drag(rowOf('Trackpad strength').querySelector('input'),-9));assert.equal(tones[0][0],247);assert.equal(val('Trackpad strength'),'-9 dB');
await sent(()=>{const s=rowOf('Weak signals').querySelector('select');s.value='1';fire(s,'change');});assert.equal(tones[0][1],1);
// ranges: add up to four, move a start against its neighbours, remove, back to the defaults
await sent(()=>btn('Add range').click());assert.equal(tones[0][5],3);await sent(()=>btn('Add range').click());assert.equal(tones[0][5],4);assert(btn('Add range').disabled);
await sent(()=>drag(rowOf('Range 2 starts at').querySelector('input'),99));assert(C.impValid(tones[0]));assert.equal(tones[0][14],tones[0][15]-1);
for(let n=3;n>=1;n--){await sent(()=>[...box.querySelectorAll('button')].filter(b=>b.textContent==='Remove'&&shown(b))[0].click());assert.equal(tones[0][5],n);assert(C.impValid(tones[0]));}
assert(![...box.querySelectorAll('button')].some(b=>b.textContent==='Remove'&&shown(b)));
await sent(()=>btn('Reset to defaults').click());assert.deepEqual(tones[0],D);
assert.deepEqual(tones.slice(1),[D,D]);
// quick changes: the latest one lands, none is lost to an answer in between
await sent(()=>{const el=rowOf('LFO depth').querySelector('input');for(const v of [10,20,30,40])drag(el,v);});assert.equal(tones[0][4],40);assert.equal(val('LFO depth'),'40');
// a refused record reads back
refuse=true;await sent(()=>drag(rowOf('LFO depth').querySelector('input'),77));assert.equal(val('LFO depth'),'40');refuse=false;
// another profile has its own record
S.profileSel[XBSX_TYPE]=2;document.dispatchEvent(new CustomEvent('profctx'));await settle();assert.equal(val('LFO depth'),'200 (default)');
await sent(()=>drag(rowOf('LFO depth').querySelector('input'),5));assert.equal(tones[2][4],5);assert.equal(tones[0][4],40);
// a profile reset on the puck shows at once
{ const {profileOp}=await mod('profiles.js');await profileOp([0x2F,XBSX_TYPE,2]);await settle();assert.equal(val('LFO depth'),'200 (default)'); }
// the output: grips only, both, off
for(const [t,pads,grips] of [[2,0,1],[3,1,1],[0,0,0],[1,1,0]]){
  const s=[...card.querySelectorAll('select')][0];s.value=String(t);fire(s,'change');await settle();
  assert.equal(shown(box),!!pads);assert.equal(!!rowOf('Grip strength'),!!grips);
}

// ---- backup ----
tones=[[...D],[...D],[...D]];tones[1][4]=33;tones[2]=[3,1,0,60,255,1,40,250,0,0,0,0,0,0,0,0,0];
let saved=null;w.URL.createObjectURL=()=>'blob:x';w.URL.revokeObjectURL=()=>{};
globalThis.URL.createObjectURL=b=>{saved=b;return 'blob:x';};w.HTMLAnchorElement.prototype.click=()=>{};
await exportBackup();assert(saved,'no backup: '+LOG.entries.slice(-3).map(e=>JSON.stringify(e)).join());
const text=await saved.text(),file=o=>({text:async()=>typeof o==='string'?o:JSON.stringify(o)}),kept=JSON.parse(text);
assert.deepEqual(kept.config.impulseTones,tones);assert.equal(kept.config.profileSettings[PS_XBSX][0].length,FIELDS);
const restore=async o=>{const n=writes.length;await importBackup(file(o));await settle();return writes.slice(n);};
await connect(0x3F);sets[PS_XBSX][1][PSF.IMP_GAIN]=9;
let got=await restore(text);
assert.deepEqual(tones,kept.config.impulseTones);assert.equal(got.filter(a=>a[0]===0x4D).length,2);assert.equal(sets[PS_XBSX][1][PSF.IMP_GAIN],4);assert(got.some(a=>a[0]===0x0E));
// from before the tones: the defaults at the older strength's level
{ const o=JSON.parse(text);delete o.config.impulseTones;o.config.profileSettings[PS_XBSX].forEach((r,i)=>{r[PSF.IMP_GAIN]=[1,4,8][i];r.length=50;});
  await connect(0x3F);await restore(o);assert.deepEqual(tones.map(t=>C.impParse(t).level),[-3,9,9]); }
// a bad record is refused before anything is written; firmware without the tones skips them
{ const o=JSON.parse(text);o.config.impulseTones[0][5]=7;await connect(0x3F);assert.equal((await restore(o)).length,0); }
await connect(0x1F);got=await restore(text);assert(!got.some(a=>a[0]===0x4C||a[0]===0x4D));assert(got.some(a=>a[0]===0x0E));
console.log('impulse trigger tones panel: all checks passed');
})().then(()=>{cleanup();process.exit(0);},e=>{console.error(e);cleanup();process.exit(1);});
