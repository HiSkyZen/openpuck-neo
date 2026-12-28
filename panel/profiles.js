import { i18nDialog } from './i18n.js';
import { S } from './state.js';
import { held, log, N, setNote } from './util.js';
import { readFrame, send, setField } from './protocol.js';
import { transact } from './pipe.js';
import { BTN_GLYPH, TYPE_DEFS, gcEl, jc2El, typeEls, xbsxEl } from './types.js';
import { fillIcon, iconEl } from './icons.js';
import { glyphSelect, repaintGlyphSelects } from './glyphselect.js';
import { lzIsDirty, lzV2Load } from './lizard.js';
import { JC2_QAM_FIELD, jc2SetSend } from './jc2set.js';
import { tagCard } from './profnav.js';
import { renderOct } from './octagon.js';

// ---- Mapping profiles (firmware status v30+: ops 0x2C..0x33, frame 0xB0) ----
// Each emulated type keeps three profiles; one is active. A profile gives every button (a "source") the button it
// acts as (a "target"), plus the two trackpad -> stick settings. This page edits the SELECTED profile, which is
// not necessarily the active one. Older firmware has no profiles: the cards built here stay hidden and the
// per-type controls of panel/types.js keep driving the single mapping through the older fields.
export const PROFILES_MIN_VER = 30;
export const profilesCapable = () => !!(S.dev && S.lastP && S.lastP[0] >= PROFILES_MIN_VER);
// Lizard mode's profiles are type 4 in the same ops. Their bindings go through the lizard ops (panel/lizard.js),
// which edit the profile chosen with op 0x34; the 0xB0 frame for it has no sources.
export const LZ_TYPE = 4;
// Joy-Con 2 (mode 14) has profiles of its own, type 5 in the same ops (firmware BM_JC2), on firmware with WB_CAP2
// bit 2. They hold its button map, with the rail SL/SR and GameChat as targets, and its two trackpads, where Mouse
// is the Joy-Con 2 mouse. Its haptics, gyro and other settings are its own too, on firmware with WB_CAP2 bit 4 (jc2set.js).
export const JC2_TYPE = 5;
const CAP2_JC2_MAP = 0x04;
export const jc2ProfilesCapable = () => profilesCapable() && !!(S.cap2 & CAP2_JC2_MAP);
// Xbox Series X / Elite Series 2 profiles (firmware BM_XBSX = 6), gated on WB_CAP3 bit 6.
export const XBSX_TYPE = 6;
const CAP3_XBSX_MAP = 0x40;
export const xbsxProfilesCapable = () => profilesCapable() && !!(S.cap3 & CAP3_XBSX_MAP);
// GameCube profiles (firmware BM_GC = 7), for modes 19 / 26 / 27, gated on WB_CAP4 bit 1.
export const GC_TYPE = 7;
const CAP4_GC_MAP = 0x02;
export const gcProfilesCapable = () => profilesCapable() && !!(S.cap4 & CAP4_GC_MAP);
const padEls = et => et === JC2_TYPE ? jc2El : et === XBSX_TYPE ? xbsxEl : et === GC_TYPE ? gcEl : typeEls[et];

// The firmware's RemapSource order. own = the target code a source acts as by default (the type's label for it
// names the button); the paddles, QAM and trackpad clicks have names of their own. The trackpad clicks (20, 21)
// are not in the button map: each sits beside its pad in the type's Trackpads card (buildPadClick).
const SOURCES = [
  {own:1}, {own:2}, {own:3}, {own:4}, {own:5}, {own:6}, {own:7}, {own:8}, {own:9}, {own:10}, {own:11},
  {own:12}, {own:13}, {own:14}, {own:15},
  {name:"L4", glyph:"L4"}, {name:"R4", glyph:"R4"}, {name:"L5", glyph:"L5"}, {name:"R5", glyph:"R5"},
  {name:"QAM", glyph:"qam"}, {name:"Left trackpad click", glyph:"padClickL"}, {name:"Right trackpad click", glyph:"padClickR"},
  {own:19, suffix:" (full pull)"}, {own:20, suffix:" (full pull)"},
];
const GROUPS = [
  ["Face buttons", [0,1,2,3]], ["Shoulders and triggers", [4,5,22,23]], ["Sticks", [6,7]],
  ["Menu buttons", [8,9,10]], ["D-pad", [11,12,13,14]], ["Back buttons", [15,16,17,18]], ["Quick Access", [19]],
];
// the trackpad click targets (21/22) are in a type's list only where its mode does something with them: the
// touchpad click on the PlayStation types, the mouse buttons on Xbox (TYPE_DEFS padTargets). "none" is 0.
const SRC_SELECT = 8, SRC_PADC = 20, CODE_TOUCHPAD = 16;
// the buttons the profile switch may use: no shortcut or chord uses them (LB, RB, L3, R3, Select-side, Start-side)
const GESTURE_SOURCES = [4,5,6,7,8,9];

// the four face buttons exchanged in pairs (A<->B, X<->Y), the Nintendo layout
const isSwapped = map => [2, 1, 4, 3].every((c, i) => map[i] === c);
// A source is a button on the Steam Controller, so it is named and drawn as the Steam Controller's own button
// whatever the type; only the targets (the right-hand lists) use the type's names.
const SC_LABEL = {1:"A",2:"B",3:"X",4:"Y",5:"LB",6:"RB",7:"L3",8:"R3",9:"View",10:"Menu",11:"Steam",
  12:"D-pad Up",13:"D-pad Down",14:"D-pad Left",15:"D-pad Right",19:"LT",20:"RT"};
const SC_GLYPH = {View:"view", Menu:"menu", Steam:"steam"};
const nameOf = (def, i) => { const s = SOURCES[i]; return s.name || (SC_LABEL[s.own] + (s.suffix || "")); };
const glyphOf = (def, i) => { const s = SOURCES[i]; const n = SC_LABEL[s.own]; return s.glyph || SC_GLYPH[n] || BTN_GLYPH[n]; };
const sel0 = et => (S.profileSel[et] | 0);

function targetOptions(def){
  const opts = [[0, "— none —", null]];
  for(const c of Object.keys(def.labels).map(Number).sort((a, b) => a - b)) opts.push([c, def.labels[c], BTN_GLYPH[def.labels[c]]]);
  for(const c of [21, 22]) if(def.padTargets[c]) opts.push([c, def.padTargets[c][0], def.padTargets[c][1]]);
  return opts;
}
function fillTargets(sel, def){
  sel.textContent = "";
  for(const [v, lbl, glyph] of targetOptions(def)){ const o = document.createElement("option"); o.value = v; o.textContent = lbl; if(glyph) o.dataset.glyph = glyph; sel.appendChild(o); }
}
// a stored code this type has no name for (a reserved or macro code written by newer software) stays visible
function showValue(sel, v){
  // a trackpad click target this type has no use for (Switch) is kept but does nothing: it reads as none
  if((v === 21 || v === 22) && ![...sel.options].some(x => +x.value === v)) v = 0;
  let o = [...sel.options].find(x => +x.value === v);
  if(!o){ o = document.createElement("option"); o.value = v; o.textContent = "Other (" + v + ")"; o.dataset.extra = "1"; sel.appendChild(o); }
  sel.value = v;
}
const dropExtras = sel => { for(const o of [...sel.options]) if(o.dataset.extra) o.remove(); };

// Quick Access as the shortcut modifier is hidden from the host (and so cannot act as anything) while the Mode
// shortcuts are on, so its row says so rather than offering a choice that does nothing. The firmware's
// shortcutHostButtons() applies the same rule: the SHORTCUT_QAM and SHORTCUT_ENABLED flags (bits 0 and 5).
const SRC_QAM = 19;
const qamReserved = () => !!(S.lastSw && S.lastSw[46] !== undefined && (S.lastSw[46] & 33) === 33);
let wasReserved = null;
// the stored target is kept, so the row comes back as it was when the modifier changes
function qamRow(sel, stored, def){
  const row = sel.closest(".row"), res = [...sel.options].some(o => o.dataset.reserved);
  if(qamReserved()){
    // the one entry left says why; the other targets come back with fillTargets
    if(!res){
      sel.textContent = "";
      const o = document.createElement("option"); o.value = "-1"; o.textContent = "Shortcut modifier"; o.dataset.reserved = "1"; sel.appendChild(o);
    }
    sel.value = "-1"; sel.disabled = true;
    row.title = "Quick Access is the shortcut modifier, so it can't be mapped. Choose another modifier in Mode shortcuts to map it.";
    return;
  }
  if(res) fillTargets(sel, def);
  sel.disabled = false; row.removeAttribute("title");
  if(stored !== undefined){ dropExtras(sel); showValue(sel, stored); }
}
// the Mode shortcuts settings arrive in the 0xAE frame: redraw the QAM rows when they change who owns it
export function syncReservedQam(){
  const now = qamReserved();
  if(now === wasReserved) return;
  wasReserved = now;
  S.profiles.forEach((st, et) => { if(st && st.maps) renderProfiles(et); });
}

// ---- the exchange: one op, answered with the type's 0xB0 frame ----
// A frame is [1][type][active][profiles][sources], then each profile's targets and its two pad settings, then
// (when present) the gesture [enabled][prev][next], then (WB_CAP2 bit7) its [modifier][pulse]. The counts come
// from the frame, so a firmware that grows either one still reads.
const gestureOf = (p, g) => ({enabled: p[g], prev: p[g + 1], next: p[g + 2],
  ...(p.length >= g + 5 ? {mod: p[g + 3], pulse: p[g + 4]} : {})});
function applyFrame(p){
  if(p.length < 5 || p[0] !== 1 || p[1] > GC_TYPE) return false;
  if(p[1] === LZ_TYPE){
    if(!p[3]) return false;
    S.profiles[LZ_TYPE] = {active: p[2], count: p[3]};
    if(p.length >= 8) S.gesture = gestureOf(p, 5);
    if(S.profileSel[LZ_TYPE] === undefined || S.profileSel[LZ_TYPE] >= p[3]){ S.profileSel[LZ_TYPE] = p[2]; document.dispatchEvent(new CustomEvent("profctx")); }
    renderLizardProfiles(); renderGesture();
    return true;
  }
  const et = p[1], np = p[3], ns = p[4], per = ns + 2;
  if(!np || !ns || p.length < 5 + np * per) return false;
  const maps = [], pads = [];
  for(let i = 0; i < np; i++){ const b = 5 + i * per; maps.push(Array.from(p.slice(b, b + ns))); pads.push([p[b + ns], p[b + ns + 1]]); }
  S.profiles[et] = {active: p[2], maps, pads};
  if(p.length >= 5 + np * per + 3) S.gesture = gestureOf(p, 5 + np * per);
  const first = S.profileSel[et] === undefined || S.profileSel[et] >= np;
  if(first) S.profileSel[et] = p[2];
  renderProfiles(et);
  if(first) document.dispatchEvent(new CustomEvent("profctx"));
  return true;
}
// Send one op and take the frame it answers with. raw: the caller already holds the pipe (a backup export).
export async function profileOp(bytes, raw){
  if(!profilesCapable()) return false;
  const run = async () => {
    await send(bytes);
    let p = await readFrame(0xB0, 5, 384);
    // a frame that never came leaves the page showing the old mapping: ask for the type's profiles again
    if(!p && bytes[0] !== 0x2C){ log("profile op 0x" + bytes[0].toString(16) + ": no answer, reading the profiles again", {level:"warn"}); await send([0x2C, bytes[0] === 0x34 ? 4 : bytes[1]]); p = await readFrame(0xB0, 5, 384); }
    if(!p){ log("profile op 0x" + bytes[0].toString(16) + ": the puck did not answer"); return false; }
    return applyFrame(p);
  };
  try{
    const ok = await (raw ? run() : transact(run));
    // a reset or a copy also rewrote the profile's settings, which the answer does not carry
    if(ok && !raw && (bytes[0] === 0x2F || bytes[0] === 0x32)) document.dispatchEvent(new CustomEvent("profrewrite"));
    return ok;
  }catch(e){ log("profile op err: " + e.message); return false; }
}
export async function profilesLoad(et, raw){
  if(et !== LZ_TYPE) return profileOp([0x2C, et], raw);
  // the puck keeps the profile its lizard ops edit until it reboots, so a reloaded page says which one it shows
  return await profileOp([0x2C, et], raw) && profileOp([0x34, sel0(LZ_TYPE)], raw);
}

// The status blob carries each type's active profile (JS p[209], two bits each). The first blob that shows
// profile support queues every type; after that only a type whose active profile changed on the controller.
export function profilesNoteBlob(p){
  if(!profilesCapable() || p.length <= 209) return;
  for(let et = 0; et < TYPE_DEFS.length; et++){
    const have = S.profiles[et];
    if(!have || have.active !== ((p[209] >> (2 * et)) & 3)) S.profileLoadDue.add(et);
  }
  // the blob has no room for the Joy-Con 2 or Xbox Series X profile in use: read once, and again when their tab opens
  if(jc2ProfilesCapable() && !S.profiles[JC2_TYPE]) S.profileLoadDue.add(JC2_TYPE);
  if(xbsxProfilesCapable() && !S.profiles[XBSX_TYPE]) S.profileLoadDue.add(XBSX_TYPE);
  if(gcProfilesCapable() && !S.profiles[GC_TYPE]) S.profileLoadDue.add(GC_TYPE);
}
// The Lizard profile in use rides the 0xAE frame (byte 47 of its payload), which is read on every poll too.
export function profilesNoteSw(s){
  if(!profilesCapable()) return;
  syncReservedQam();
  if(!s || s.length <= 47) return;
  const have = S.profiles[LZ_TYPE];
  if(!have || have.active !== s[47]) S.profileLoadDue.add(LZ_TYPE);
}
export async function profilesDrain(){
  for(const et of [...S.profileLoadDue]){ S.profileLoadDue.delete(et); await profilesLoad(et); }
}

// ---- the UI: three cards per type, built by buildProfileCards (types.js) ----
const recs = []; // by type: {strip, use, copy, reset, nintendo, title, sources[], gesture{...}, cards[]}

// "Copy this profile": opens a visually distinct nested block below the action row listing the other profiles;
// picking one overwrites it with a copy of the profile on screen (op 0x32 [type, from, to]).
function copyButton(acts, et, count, confirmText, after){
  const b = document.createElement("button"); b.textContent = "Copy this profile";
  b.title = "Overwrite another profile of this controller type with a copy of this one";
  const pick = document.createElement("div"); pick.className = "prof-copy-panel hide";
  const close = () => { pick.classList.add("hide"); b.classList.remove("selected"); };
  b.onclick = () => {
    const open = pick.classList.contains("hide");
    pick.textContent = "";
    if(open){
      const from = sel0(et);
      const lab = document.createElement("div"); lab.className = "colhead";
      lab.textContent = "Copy profile " + (from + 1) + " to:";
      const btns = document.createElement("div"); btns.className = "prof-copy-btns";
      for(let to = 0; to < count(); to++){
        if(to === from) continue;
        const t = document.createElement("button"); t.textContent = "Profile " + (to + 1);
        t.onclick = async () => {
          if(!confirm(i18nDialog(confirmText(from, to)))) return;
          close();
          if(await profileOp([0x32, et, from, to]) && after) await after();
        };
        btns.appendChild(t);
      }
      const c = document.createElement("button"); c.textContent = "Cancel"; c.onclick = close;
      btns.appendChild(c);
      pick.append(lab, btns);
    }
    pick.classList.toggle("hide", !open);
    b.classList.toggle("selected", open);
  };
  acts.appendChild(b);
  acts.after(pick);
  return {b, pick, close};
}

// Quick Access + Select (the Select button held with Quick Access): what the game sees instead of either. One
// setting per controller type, not part of a profile; the Switch's starts as Take screenshot. Firmware without
// it sends a shorter status blob, which hides the row (status.js).
export const QAM_SELECT_FIELD0 = 152, QAM_SELECT_INDEX0 = 246;
function qamSelectRow(et, def, rec){
  const r = document.createElement("div"); r.className = "row hide";
  r.title = "While Quick Access and Select are held together the game sees this button instead of either.";
  const l = document.createElement("label");
  const plus = document.createElement("span"); plus.className = "ic-plus"; plus.textContent = "+";
  l.append(iconEl("qam"), plus, iconEl("view"));
  const s = document.createElement("select");
  // Joy-Con 2 mode can also press a button only a Joy-Con 2 has (GameChat, a rail button)
  for(const [v, lbl, glyph] of targetOptions(def)){
    if(v > 20 && !(et === JC2_TYPE && v >= 23)) continue;
    const o = document.createElement("option"); o.value = v;
    o.textContent = v === 18 && def.nintendo ? "Take screenshot" : lbl;
    if(glyph) o.dataset.glyph = glyph;
    s.appendChild(o);
  }
  r.append(l, glyphSelect(s));
  // Joy-Con 2 mode's is one of its own settings (jc2set.js)
  s.addEventListener("change", () => et === JC2_TYPE ? jc2SetSend(JC2_QAM_FIELD, +s.value) : setField(QAM_SELECT_FIELD0 + et, +s.value));
  rec.qamSelect = s;
  return r;
}
export function buildProfileCards(sec, et, def){
  const card = cls => { const c = document.createElement("div"); c.className = "card prof-card " + (cls || ""); sec.appendChild(c); return c; };
  const head = (c, text) => { const h = document.createElement("div"); h.className = "card-head"; const t = document.createElement("h2"); t.textContent = text; h.appendChild(t); c.appendChild(h); tagCard(c, text); return t; };
  const ps = def.key === "DS4" || def.key === "DS5";
  const rec = {sources: [], cards: [], def};

  // the three profiles: which one is edited, and which one the puck is using
  const cA = card("span hide"); rec.cards.push(cA);
  head(cA, "Mapping profile");
  const strip = document.createElement("div"); strip.className = "slot-tabs prof-strip"; cA.appendChild(strip);
  rec.tabs = [0, 1, 2].map(i => {
    const b = document.createElement("button"); b.className = "slot-tab"; b.dataset.profile = i;
    b.innerHTML = '<span>Profile ' + (i + 1) + '</span><span class="active-dot" style="display:none" title="In use">●</span>';
    b.onclick = () => { S.profileSel[et] = i; renderProfiles(et); document.dispatchEvent(new CustomEvent("profctx")); };
    strip.appendChild(b); return b;
  });
  const acts = document.createElement("div"); acts.className = "row prof-acts"; cA.appendChild(acts);
  const btn = (txt, title, fn) => { const b = document.createElement("button"); b.textContent = txt; b.title = title; b.onclick = fn; acts.appendChild(b); return b; };
  rec.use = btn("Use this profile", "Make this the profile the controller uses now", () => profileOp([0x30, et, sel0(et)]));
  rec.copy = copyButton(acts, et, () => S.profiles[et] ? S.profiles[et].maps.length : 3,
    (from, to) => "Replace profile " + (to + 1) + " with a copy of profile " + (from + 1) + "?");
  // Reverting writes the four entries rather than sending op 0x2E again, which only reverts on firmware that
  // toggles: the entries work on every protocol-30 build.
  rec.nintendo = btn("Apply Nintendo layout", "", async () => {
    const sel = sel0(et), st = S.profiles[et];
    if(!st || !isSwapped(st.maps[sel])) return profileOp([0x2E, et, sel]);
    for(let i = 0; i < 4; i++) if(!await profileOp([0x2D, et, sel, i, i + 1])) return false;
    return true;
  });
  rec.ps = ps;
  // PlayStation types: Create pressing the touchpad, an on/off row of the Trackpads card (types.js places it).
  // It writes the Create entry of this profile: the touchpad click, or Create itself.
  if(def.labels[CODE_TOUCHPAD]){
    rec.create = document.createElement("button");
    rec.create.onclick = () => {
      const st = S.profiles[et], on = st && st.maps[sel0(et)][SRC_SELECT] === CODE_TOUCHPAD;
      return profileOp([0x2D, et, sel0(et), SRC_SELECT, on ? 9 : CODE_TOUCHPAD]);
    };
  }
  rec.reset = btn("Reset this profile", "Put this profile's mapping back to the factory one", () => {
    if(!confirm(i18nDialog("Reset profile " + (sel0(et) + 1) + " of the " + def.name + " controller type to its factory settings?\n\nIts button map and every setting on these tabs go back to their factory values. The other profiles stay as they are."))) return;
    return profileOp([0x2F, et, sel0(et)]);
  });

  // the switch buttons: one setting for the whole puck, shown on every type
  const cC = card("span hide"); rec.cards.push(cC);
  head(cC, "Profile switch shortcut");
  const g = rec.gesture = {};
  const togGrid = document.createElement("div"); togGrid.className = "toggle-grid"; cC.appendChild(togGrid);
  const onoff = document.createElement("button"); onoff.textContent = "on";
  const rOn = document.createElement("div"); rOn.className = "row"; const lOn = document.createElement("label"); lOn.textContent = "Profile switch";
  rOn.append(lOn, onoff); togGrid.appendChild(rOn);
  // its own modifier and pulse (op 0x4B), on firmware whose 0xB0 frame carries them; like the Mode shortcuts card,
  // the modifier button shows its glyph and toggles between the four back buttons and Quick Access
  const tog = (label, el) => { const r = document.createElement("div"); r.className = "row hide"; const l = document.createElement("label"); l.textContent = label; r.append(l, el); togGrid.appendChild(r); return r; };
  g.mod = document.createElement("button"); g.mod.title = "All four back buttons, or Quick Access (QAM)";
  g.modIc = document.createElement("span"); g.modIc.className = "ic-gmod"; g.mod.appendChild(g.modIc);
  g.modRow = tog("Shortcut modifier", g.mod);
  g.pulse = document.createElement("button"); g.pulseRow = tog("Confirmation pulse", g.pulse);
  const sendMod = (mod, pulse) => profileOp([0x4B, et, mod, pulse]);
  g.mod.onclick = () => S.gesture && S.gesture.mod !== undefined && sendMod(S.gesture.mod ? 0 : 1, S.gesture.pulse);
  g.pulse.onclick = () => S.gesture && S.gesture.mod !== undefined && sendMod(S.gesture.mod, S.gesture.pulse ? 0 : 1);
  // previous and next side by side, in the columns the Trackpads card uses
  const pair = document.createElement("div"); pair.className = "mapsrc"; cC.appendChild(pair);
  const mk = text => {
    const s = document.createElement("select");
    for(const i of GESTURE_SOURCES){ const o = document.createElement("option"); o.value = i; o.textContent = nameOf(def, i); const gl = glyphOf(def, i); if(gl) o.dataset.glyph = gl; s.appendChild(o); }
    const g = document.createElement("div"); g.className = "mapsrc-group"; pair.appendChild(g);
    const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label"); l.textContent = text;
    r.append(l, glyphSelect(s)); g.appendChild(r); return s;
  };
  g.onoff = onoff; g.prev = mk("Previous profile"); g.next = mk("Next profile");
  const send3 = (en, pv, nx) => profileOp([0x33, et, en, pv, nx]);
  onoff.onclick = () => send3(S.gesture && S.gesture.enabled ? 0 : 1, +g.prev.value, +g.next.value);
  g.prev.addEventListener("change", () => send3(S.gesture && S.gesture.enabled ? 1 : 0, +g.prev.value, +g.next.value));
  g.next.addEventListener("change", () => send3(S.gesture && S.gesture.enabled ? 1 : 0, +g.prev.value, +g.next.value));
  const n2 = document.createElement("p"); n2.className = "note";
  setNote(n2, N("Hold the modifier and press one of these buttons to switch to the previous or next profile of the controller type in use.",
    ["With the confirmation pulse on, the controller buzzes the new profile's number (1 to 3).",
      "Both buttons are hidden from the game while the modifier is held.",
      "Works whether or not Mode shortcuts are on. In Lizard mode it switches the Lizard profile."],
    "One setting for the whole puck, shown on every controller type. Older firmware has no modifier or pulse setting here: it uses the Mode shortcuts' modifier and always buzzes."));
  cC.appendChild(n2);

  // every button and what it acts as
  const cB = card("span hide"); rec.cards.push(cB);
  rec.title = head(cB, "Button map");
  // which side is which: the Steam Controller's buttons on the left, what each sends as this type on the right
  const legend = document.createElement("div"); legend.className = "mapsrc-legend";
  const lSrc = document.createElement("span"); lSrc.textContent = "Steam Controller button";
  const lDst = document.createElement("span"); lDst.textContent = "Sends as";
  const lType = document.createElement("b"); lType.textContent = def.name; lType.dataset.i18nSkip = "";
  lDst.append(" ", lType);
  legend.append(lSrc, Object.assign(document.createElement("span"), {className: "arrow", textContent: "→"}), lDst);
  cB.appendChild(legend);
  const grid = document.createElement("div"); grid.className = "mapsrc"; cB.appendChild(grid);
  for(const [title, ids] of GROUPS){
    const g = document.createElement("div"); g.className = "mapsrc-group";
    const h = document.createElement("h3"); h.textContent = title; g.appendChild(h);
    for(const i of ids){
      const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label");
      const gl = glyphOf(def, i); if(gl) l.append(iconEl(gl), " "); l.append(nameOf(def, i));
      const s = document.createElement("select"); fillTargets(s, def);
      const ar = document.createElement("span"); ar.className = "map-arrow"; ar.textContent = "→"; ar.setAttribute("aria-hidden", "true");
      r.append(l, ar, glyphSelect(s)); g.appendChild(r);
      s.addEventListener("change", () => profileOp([0x2D, et, sel0(et), i, +s.value]));
      rec.sources[i] = s;
      if(i === SRC_QAM) g.appendChild(qamSelectRow(et, def, rec));
    }
    grid.appendChild(g);
  }

  recs[et] = rec;
  return rec;
}

// A trackpad's click is a source like the buttons of the map, with its row in the type's Trackpads card beside what
// touching the pad does. The row only works with profiles, so it hides with the other profile cards.
export function buildPadClick(et, pad, col){
  const rec = recs[et], i = SRC_PADC + pad;
  const r = document.createElement("div"); r.className = "row"; const l = document.createElement("label"); l.textContent = "Click";
  const s = document.createElement("select"); fillTargets(s, rec.def);
  r.append(l, glyphSelect(s)); col.appendChild(r);
  s.addEventListener("change", () => profileOp([0x2D, et, sel0(et), i, +s.value]));
  rec.sources[i] = s; rec.cards.push(r);
  return r;
}

// ---- the Lizard tab: a profile strip above its bindings editor ----
let lz = null;
export function buildLizardProfiles(){
  const card = document.getElementById("lizardCard"), editor = document.getElementById("lzEditor");
  const box = document.createElement("div"); box.className = "prof-lz hide";
  const strip = document.createElement("div"); strip.className = "slot-tabs prof-strip"; box.appendChild(strip);
  lz = {box};
  lz.tabs = [0, 1, 2].map(i => {
    const b = document.createElement("button"); b.className = "slot-tab"; b.dataset.profile = i;
    b.innerHTML = '<span>Profile ' + (i + 1) + '</span><span class="active-dot" style="display:none" title="In use">●</span>';
    b.onclick = () => lzOpen(i);
    strip.appendChild(b); return b;
  });
  const acts = document.createElement("div"); acts.className = "row prof-acts"; box.appendChild(acts);
  const btn = (txt, title, fn) => { const b = document.createElement("button"); b.textContent = txt; b.title = title; b.onclick = fn; acts.appendChild(b); return b; };
  lz.use = btn("Use this profile", "Make this the profile Lizard mode uses", () => profileOp([0x30, LZ_TYPE, sel0(LZ_TYPE)]));
  // the copy is of the saved bindings: unsaved edits on screen stay on screen and are not copied
  lz.copy = copyButton(acts, LZ_TYPE, () => S.profiles[LZ_TYPE] ? S.profiles[LZ_TYPE].count : 3,
    (from, to) => "Replace Lizard profile " + (to + 1) + " with a copy of profile " + (from + 1) + "?" +
      (lzIsDirty() ? "\n\nUnsaved changes on screen are not copied. Save them first to include them." : ""));
  lz.title = document.createElement("p"); lz.title.className = "note"; box.appendChild(lz.title);
  card.insertBefore(box, editor);
}
// show another profile's bindings: point the puck's lizard editor at it, then read them
async function lzOpen(i){
  if(i === sel0(LZ_TYPE)) return;
  if(lzIsDirty() && !confirm(i18nDialog("Discard your unsaved changes to Lizard profile " + (sel0(LZ_TYPE) + 1) + "?"))) return;
  const prev = sel0(LZ_TYPE);
  S.profileSel[LZ_TYPE] = i;
  if(await profileOp([0x34, i])) { await lzV2Load(); document.dispatchEvent(new CustomEvent("profctx")); }
  else { S.profileSel[LZ_TYPE] = prev; renderLizardProfiles(); }
}
export function lizardProfileSel(){ return profilesCapable() && S.profiles[LZ_TYPE] ? sel0(LZ_TYPE) : null; }
function renderLizardProfiles(){
  const st = S.profiles[LZ_TYPE];
  if(!lz || !st) return;
  const sel = sel0(LZ_TYPE);
  lz.tabs.forEach((b, i) => {
    b.classList.toggle("hide", i >= st.count);
    b.classList.toggle("active", i === sel);
    b.querySelector(".active-dot").style.display = i === st.active ? "" : "none";
  });
  lz.use.disabled = sel === st.active;
  if(lz.copy.pick.dataset.sel !== String(sel)){ lz.copy.close(); lz.copy.pick.dataset.sel = sel; }
  lz.title.textContent = "Editing profile " + (sel + 1) + (sel === st.active ? ", the one Lizard mode uses." : ". Lizard mode uses profile " + (st.active + 1) + ".") +
    " Switch between them on the controller with the profile switch shortcut (set on any controller type's Buttons tab).";
}

// the cards this firmware can use, and the older controls it cannot
export function syncProfileVisibility(){
  const on = profilesCapable();
  if(lz) lz.box.classList.toggle("hide", !on);
  recs.forEach((rec, et) => rec && rec.cards.forEach(c => c.classList.toggle("hide", !(et === JC2_TYPE ? jc2ProfilesCapable() : et === XBSX_TYPE ? xbsxProfilesCapable() : et === GC_TYPE ? gcProfilesCapable() : on))));
  // its own class, not .hide: the QAM row is also hidden while QAM is the shortcut modifier
  for(const el of document.querySelectorAll(".prof-legacy")) el.classList.toggle("prof-off", on);
}

export function renderProfiles(et){
  const rec = recs[et], st = S.profiles[et];
  if(!rec || !st) return;
  const sel = Math.min(sel0(et), st.maps.length - 1);
  S.profileSel[et] = sel;
  rec.tabs.forEach((b, i) => {
    b.classList.toggle("active", i === sel);
    b.querySelector(".active-dot").style.display = i === st.active ? "" : "none";
  });
  rec.use.disabled = sel === st.active;
  rec.use.classList.toggle("active", false);
  // the copy targets were listed for the profile then on screen
  if(rec.copy.pick.dataset.sel !== String(sel)){ rec.copy.close(); rec.copy.pick.dataset.sel = sel; }
  const map = st.maps[sel];
  // one op does both: it reverts when the four face buttons are already exchanged
  const swapped = isSwapped(map);
  // the Nintendo-layout types (TYPE_DEFS / JC2_DEF / GC_DEF nintendo: Switch, Switch 2, GameCube) start swapped:
  // undoing the swap puts the buttons where an Xbox controller has them
  const nin = !!rec.def.nintendo;
  rec.nintendo.textContent = swapped ? (nin ? "Apply Xbox layout" : "Revert Nintendo layout") : "Apply Nintendo layout";
  const faces = rec.ps ? "Cross and Circle, and Square and Triangle (A and B, X and Y trade places)" : "A and B, and X and Y";
  rec.nintendo.title = swapped ? (nin ?
    "Swap A and B, and X and Y back, as on an Xbox controller. Only the four face-button entries of this profile change." :
    "Put the four face buttons back as themselves. Only their four entries in this profile change.") :
    "Swap " + faces + ", as on a Nintendo controller. Only the four face-button entries of this profile change; press it again to revert.";
  if(rec.create){
    const on = map[SRC_SELECT] === CODE_TOUCHPAD;
    rec.create.textContent = on ? "On" : "Off";
    rec.create.classList.toggle("active", on);
  }
  rec.title.textContent = "Button map · profile " + (sel + 1) + (sel === st.active ? " (in use)" : "");
  rec.sources.forEach((s, i) => {
    if(!s || held(s)) return;
    if(i === SRC_QAM){ qamRow(s, i < map.length ? map[i] : undefined, rec.def); return; }
    dropExtras(s);
    if(i < map.length) showValue(s, map[i]);
  });
  // the trackpad -> stick selects of this type's Trackpads card show the selected profile's
  const pads = padEls(et);
  if(pads && pads.padStick) pads.padStick.forEach((s, pad) => { if(!held(s)) s.value = st.pads[sel][pad]; });
  if(et === GC_TYPE) renderOct();
  padClickLock(et);
  renderGesture();
}
// A pad on one of the D-pad modes (3 touch, 4 click) spends its click on the D-pad, so the pad's Click target
// has nothing left to do; grey it out rather than let it look like it would still apply.
export function padClickLock(et){
  const rec = recs[et], pads = padEls(et);
  if(!rec || !pads || !pads.padStick) return;
  pads.padStick.forEach((s, pad) => {
    const c = rec.sources[SRC_PADC + pad];
    if(!c) return;
    const lock = s.value === "3" || s.value === "4", row = c.closest(".row");
    c.disabled = lock;
    if(lock) row.title = "This trackpad is a D-pad, so its click presses the D-pad. Change Touch to use the click for something else.";
    else row.removeAttribute("title");
  });
}
// the switch buttons are puck-wide: every type's card shows them
function renderGesture(){
  if(S.gesture) recs.forEach(r => {
    if(!r) return;
    const g = r.gesture;
    g.onoff.textContent = S.gesture.enabled ? "on" : "off"; g.onoff.classList.toggle("active", !!S.gesture.enabled);
    if(!held(g.prev)) g.prev.value = S.gesture.prev;
    if(!held(g.next)) g.next.value = S.gesture.next;
    const own = S.gesture.mod !== undefined;
    g.modRow.classList.toggle("hide", !own); g.pulseRow.classList.toggle("hide", !own);
    if(own){
      fillIcon(g.modIc, S.gesture.mod ? "qam" : "back4");
      g.pulse.textContent = S.gesture.pulse ? "on" : "off"; g.pulse.classList.toggle("active", !!S.gesture.pulse);
    }
  });
  repaintGlyphSelects();
}

// The Trackpads card of a type writes through here, so it follows the profile being edited.
export async function setPadStick(et, pad, value, field){
  if(profilesCapable() && S.profiles[et]) return profileOp([0x31, et, sel0(et), pad, value]);
  return setField(field, value);
}
