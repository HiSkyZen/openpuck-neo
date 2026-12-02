// Panel translation. The English text in docs/index.html and panel/*.js stays the source; a dictionary per language
// (panel/i18n_*.js) maps that text to its translation, and this module rewrites the page in place:
//   - an element's direct text is looked up as one key, with each child element standing in as {0}, {1}, ...
//     ("Hold {0} for 2 s"), so a translation can move the child elements without recreating them (their ids and
//     event handlers stay intact), then the children are translated the same way;
//   - title / placeholder / aria-label attributes, and the confirm() / alert() / prompt() texts;
//   - a MutationObserver translates whatever the panel code writes later (status lines, lists, dialogs).
// Keys are whitespace-collapsed English; text with numbers in it goes through the dictionary's regex patterns.
// Text that has no entry stays English. Switching back to English restores the stored originals.
import { KO } from './i18n_ko.js';

const I18N_DICTS = { ko: KO };
export const I18N_LANGS = [["en", "English"], ["ko", "한국어"]];
const I18N_KEY = "openpuck.lang";
const I18N_ATTRS = ["title", "placeholder", "aria-label"];
// never translated: code, logs, user input, and anything marked translate="no"
const I18N_SKIP = new Set(["SCRIPT", "STYLE", "CODE", "PRE", "TEXTAREA", "KBD", "SAMP", "svg", "SVG"]);

let i18nLang = "en";
// element -> its original child list ([text string | element node, ...]) while it shows a translation
const i18nOrig = new WeakMap();
// element -> {attr: original value}
const i18nAttrOrig = new WeakMap();

const i18nNorm = s => s.replace(/\s+/g, " ").trim();

// Look a key up in the current language: the exact table first, then the patterns ([regex, replacement]).
export function i18nLookup(key) {
  const d = I18N_DICTS[i18nLang];
  if (!d || !key) return null;
  const v = d.text[key];
  if (v != null) return v;
  for (const [re, rep] of d.patterns) {
    re.lastIndex = 0;
    if (re.test(key)) { re.lastIndex = 0; return key.replace(re, rep); }
  }
  return null;
}

// Translate a string the code builds itself (falls back to the English text).
export function tr(s) {
  if (i18nLang === "en" || s == null) return s;
  const v = i18nLookup(i18nNorm(String(s)));
  return v == null ? s : v;
}

function i18nSkipped(el) {
  for (let e = el; e && e.nodeType === 1; e = e.parentElement)
    if (I18N_SKIP.has(e.tagName) || e.getAttribute("translate") === "no" || e.id === "log") return true;
  return false;
}

// The element's own content as a key: text nodes as they are, element children as {i}.
function i18nParts(el) {
  const parts = [];
  for (const n of el.childNodes) {
    if (n.nodeType === 3) parts.push(n.data);
    else if (n.nodeType === 1) parts.push(n);
  }
  return parts;
}
function i18nKeyOf(parts) {
  let k = "", i = 0, text = false;
  for (const p of parts) {
    if (typeof p === "string") { k += p; if (/\S/.test(p)) text = true; } else k += "{" + (i++) + "}";
  }
  return text ? i18nNorm(k) : null;
}
function i18nSetParts(el, parts) {
  while (el.firstChild) el.removeChild(el.firstChild);
  for (const p of parts) el.appendChild(typeof p === "string" ? document.createTextNode(p) : p);
}

function i18nElement(el) {
  if (el.nodeType !== 1 || i18nSkipped(el)) return;
  for (const a of I18N_ATTRS) {
    if (!el.hasAttribute(a)) continue;
    const store = i18nAttrOrig.get(el) || {};
    const src = a in store ? store[a] : el.getAttribute(a);
    const v = i18nLang === "en" ? null : i18nLookup(i18nNorm(src));
    if (v != null) { store[a] = src; i18nAttrOrig.set(el, store); el.setAttribute(a, v); }
    else if (a in store) { el.setAttribute(a, store[a]); delete store[a]; }
  }
  // the original content (if this element is showing a translation) is what gets looked up
  const orig = i18nOrig.get(el);
  const parts = orig || i18nParts(el);
  const kids = parts.filter(p => typeof p !== "string");
  const key = i18nKeyOf(parts);
  const v = key && i18nLang !== "en" ? i18nLookup(key) : null;
  if (v != null) {
    if (!orig) i18nOrig.set(el, parts);
    const out = [];
    let last = 0;
    v.replace(/\{(\d+)\}/g, (m, i, at) => { out.push(v.slice(last, at)); if (kids[+i]) out.push(kids[+i]); last = at + m.length; return m; });
    out.push(v.slice(last));
    // a child the translation leaves out still has to stay in the page (handlers, ids)
    for (const k of kids) if (!out.includes(k)) out.push(k);
    // keep the original's edge whitespace, so inline text doesn't run into its neighbours
    const lead = /^\s/.test(typeof parts[0] === "string" ? parts[0] : "") ? " " : "";
    const trail = /\s$/.test(typeof parts[parts.length - 1] === "string" ? parts[parts.length - 1] : "") ? " " : "";
    if (lead && typeof out[0] === "string") out[0] = lead + out[0];
    if (trail && typeof out[out.length - 1] === "string") out[out.length - 1] += trail;
    i18nSetParts(el, out.filter(p => p !== ""));
  } else if (orig) {
    i18nOrig.delete(el);
    i18nSetParts(el, orig);
  }
  for (const k of kids) i18nElement(k);
}

function i18nDialogs() {
  for (const name of ["alert", "confirm", "prompt"]) {
    const f = window[name].bind(window);
    window[name] = (msg, ...rest) => {
      if (typeof msg !== "string" || i18nLang === "en") return f(msg, ...rest);
      const v = i18nLookup(i18nNorm(msg));
      return f(v == null ? msg : v, ...rest);
    };
  }
}

let i18nObs = null;
// Page code changed these records' targets: what it wrote is the new original, translate that.
function i18nHandle(muts) {
  const todo = new Set();
  for (const m of muts) {
    if (m.type === "attributes") {
      const store = i18nAttrOrig.get(m.target);
      if (store) delete store[m.attributeName];
      todo.add(m.target);
    } else if (m.type === "characterData") {
      const el = m.target.parentElement;
      if (el) { i18nOrig.delete(el); todo.add(el); }
    } else {
      i18nOrig.delete(m.target);
      todo.add(m.target);
      for (const n of m.addedNodes) if (n.nodeType === 1) todo.add(n);
    }
  }
  for (const el of todo) if (el.nodeType === 1 && el.isConnected) i18nElement(el);
}
// Run fn with the page's pending mutations handled first and this module's own writes dropped afterwards
// (observer callbacks arrive after the writes, so a flag can't tell them apart).
function i18nRun(fn) {
  if (i18nObs) i18nHandle(i18nObs.takeRecords());
  fn();
  if (i18nObs) i18nObs.takeRecords();
}
function i18nObserve() {
  i18nObs = new MutationObserver(muts => i18nRun(() => i18nHandle(muts)));
  i18nObs.observe(document.body, { subtree: true, childList: true, characterData: true, attributes: true, attributeFilter: I18N_ATTRS });
}

export function setLang(lang) {
  i18nLang = I18N_DICTS[lang] ? lang : "en";
  try { localStorage.setItem(I18N_KEY, i18nLang); } catch (e) { /* storage blocked: the choice lasts this visit */ }
  document.documentElement.lang = i18nLang;
  const sel = document.getElementById("langSel");
  if (sel) sel.value = i18nLang;
  i18nRun(() => {
    const t = document.querySelector("title");
    if (t) i18nElement(t);
    i18nElement(document.body);
  });
}

export function initI18n() {
  let lang = null;
  try { lang = localStorage.getItem(I18N_KEY); } catch (e) { /* no storage: fall back to the browser language */ }
  if (!lang) {
    // the first browser language the panel has (en-US, ko-KR -> en; ko, en -> ko)
    const pref = (navigator.languages && navigator.languages.length ? navigator.languages : [navigator.language || "en"])
      .map(l => String(l).toLowerCase().split("-")[0]);
    lang = pref.find(l => I18N_LANGS.some(([c]) => c === l)) || "en";
  }
  const sel = document.getElementById("langSel");
  if (sel) {
    for (const [code, name] of I18N_LANGS) {
      const o = document.createElement("option");
      o.value = code; o.textContent = name;
      sel.appendChild(o);
    }
    sel.onchange = () => setLang(sel.value);
  }
  i18nDialogs();
  setLang(lang);
  i18nObserve();
}
