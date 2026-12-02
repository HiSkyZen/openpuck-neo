import { i18nEn } from './i18n-en.js';
import { i18nKo } from './i18n-ko.js';
import { i18nJa } from './i18n-ja.js';
import { i18nZhHans } from './i18n-zh-Hans.js';
import { i18nEs } from './i18n-es.js';
import { i18nDe } from './i18n-de.js';
import { i18nFr } from './i18n-fr.js';
import { i18nPtBR } from './i18n-pt-BR.js';

const i18nTables = { en: i18nEn, ko: i18nKo, ja: i18nJa,
  'zh-Hans': i18nZhHans, es: i18nEs, de: i18nDe, fr: i18nFr,
  'pt-BR': i18nPtBR };
const i18nNames = { en: 'English', ko: '한국어', ja: '日本語',
  'zh-Hans': '简体中文', es: 'Español', de: 'Deutsch', fr: 'Français',
  'pt-BR': 'Português (Brasil)' };
const i18nStorageKey = 'openpuck.language';
const i18nSources = new WeakMap();
const i18nAttributes = ['title', 'placeholder', 'aria-label', 'alt'];
const i18nNormalize = s => s.replace(/\s+/g, ' ').trim();
const i18nEscape = s => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
let i18nLanguage = 'en';
let i18nObserver = null;
let i18nRoot = null;

// Keep source text separate from rendered text: polling may overwrite a node,
// and a language change must also update nodes that polling never visits again.
const i18nPatterns = Object.keys(i18nEn).filter(k => /\{\d+\}/.test(k)
  && k.replace(/\{\d+\}/g, '').replace(/[^a-z]/gi, '').length >= 4)
  .sort((a, b) => b.replace(/\{\d+\}/g, '').length
    - a.replace(/\{\d+\}/g, '').length)
  .map(key => {
    const slots = [];
    const parts = key.split(/(\{\d+\})/).map(part => {
      if (/^\{\d+\}$/.test(part)) { slots.push(part); return '(.*?)'; }
      return i18nEscape(part);
    });
    return { key, slots, re: new RegExp('^' + parts.join('') + '$') };
  });
const i18nPhrases = Object.keys(i18nEn).filter(k => !/\{\d+\}/.test(k))
  .sort((a, b) => b.length - a.length);
const i18nCache = new Map();
const i18nReverse = new Map();
for (const table of Object.values(i18nTables)) for (const key of i18nPhrases) {
  if (table[key] !== key && !i18nReverse.has(table[key]))
    i18nReverse.set(table[key], key);
}

export function i18nMatchLanguage(value) {
  const code = String(value || '').toLowerCase();
  if (/^zh-(cn|sg|hans)(-|$)/.test(code)) return 'zh-Hans';
  if (/^pt(-|$)/.test(code)) return 'pt-BR';
  const base = code.split('-')[0];
  return Object.hasOwn(i18nTables, base) ? base : null;
}

function i18nRender(source, depth = 0) {
  if (i18nLanguage === 'en') return source;
  if (/^[\w.-]+\.(?:uf2|hex|bin|json|txt|csv|zip)$/i.test(source)) return source;
  const table = i18nTables[i18nLanguage];
  if (Object.hasOwn(table, source)) return table[source];
  if (depth < 4) for (const entry of i18nPatterns) {
    const match = source.match(entry.re);
    if (!match) continue;
    const values = new Map(entry.slots.map((slot, i) =>
      [slot, i18nRender(match[i + 1], depth + 1)]));
    return table[entry.key].replace(/\{\d+\}/g, slot => values.get(slot));
  }
  if (/^[^<>\r\n]*\.(?:uf2|hex|bin|json|txt|csv|zip)$/i.test(source)) return source;
  // Markup and concatenation can split a sentence into text nodes. Translate
  // the known source fragments without touching its tags, ids or form values.
  let rest = source, result = '';
  while (rest) {
    let best = null, at = rest.length;
    for (const key of i18nPhrases) {
      const index = rest.indexOf(key);
      if (index < 0 || index > at) continue;
      if (/\w/.test(key[0]) && index && /\w/.test(rest[index - 1])) continue;
      if (/\w/.test(key.at(-1)) && /\w/.test(rest[index + key.length] || '')) continue;
      if (index < at || !best || key.length > best.length) { at = index; best = key; }
    }
    if (!best) return result + rest;
    result += rest.slice(0, at) + table[best];
    rest = rest.slice(at + best.length);
  }
  return result;
}

export function i18nText(source) {
  const raw = String(source);
  const normalized = i18nNormalize(raw);
  const key = Object.hasOwn(i18nEn, normalized) ? normalized
    : (i18nReverse.get(normalized) || normalized);
  if (i18nLanguage === 'en') return key === normalized ? raw : key;
  let rendered = i18nCache.get(key);
  if (rendered === undefined) {
    // live status text re-renders often; the fragment scan below is the slow path
    if (i18nCache.size > 4000) i18nCache.clear();
    rendered = /^[\d\s.,:%+\-/()x°]*$/.test(key) ? key : i18nRender(key);
    i18nCache.set(key, rendered);
  }
  return raw.match(/^\s*/)[0] + rendered + raw.match(/\s*$/)[0];
}

export function i18nDialog(source) {
  return String(source).split(/(\r?\n)/)
    .map(line => /^\r?\n$/.test(line) ? line : i18nText(line)).join('');
}

function i18nSkip(node) {
  const el = node.nodeType === 1 ? node : node.parentElement;
  return !el || !!el.closest('script, style, code, pre, textarea, #log, '
    + '#languageSelect option, .rel-notes .body, .rel-item .ver, '
    + '#hdrFw, #stVersionBuild, [data-i18n-skip]');
}

function i18nUpdate(node, attribute = null) {
  if (i18nSkip(node)) return;
  const raw = attribute ? node.getAttribute(attribute) : node.data;
  if (!raw || !raw.trim()) return;
  let record = i18nSources.get(node);
  if (!record) { record = new Map(); i18nSources.set(node, record); }
  const previous = record.get(attribute);
  const source = previous && raw === previous.output ? previous.source : raw;
  const output = i18nText(source);
  record.set(attribute, { source, output });
  if (raw !== output) {
    if (attribute) node.setAttribute(attribute, output); else node.data = output;
  }
}

function i18nVisit(root) {
  if (root.nodeType === 3) { i18nUpdate(root); return; }
  if (root.nodeType !== 1 && root.nodeType !== 9) return;
  if (root.nodeType === 1) for (const attr of i18nAttributes)
    if (root.hasAttribute(attr)) i18nUpdate(root, attr);
  const walker = document.createTreeWalker(root, 5);
  let node;
  while ((node = walker.nextNode())) {
    if (node.nodeType === 3) i18nUpdate(node);
    else for (const attr of i18nAttributes)
      if (node.hasAttribute(attr)) i18nUpdate(node, attr);
  }
}

function i18nObserve() {
  i18nObserver.observe(i18nRoot, { subtree: true, childList: true,
    characterData: true, attributes: true, attributeFilter: i18nAttributes });
}

function i18nMutations(records) {
  i18nObserver.disconnect();
  for (const record of records) {
    if (record.type === 'attributes') i18nUpdate(record.target, record.attributeName);
    else if (record.type === 'characterData') i18nUpdate(record.target);
    else for (const node of record.addedNodes) i18nVisit(node);
  }
  i18nObserve();
}

export function i18nSetLanguage(language, remember = true) {
  if (!Object.hasOwn(i18nTables, language)) return;
  if (i18nObserver) i18nMutations(i18nObserver.takeRecords());
  i18nLanguage = language;
  i18nCache.clear();
  if (remember) { try { localStorage.setItem(i18nStorageKey, language); } catch {} }
  document.documentElement.lang = language;
  const select = document.getElementById('languageSelect');
  if (select) select.value = language;
  if (i18nObserver) i18nObserver.disconnect();
  i18nVisit(i18nRoot || document.documentElement);
  if (i18nObserver) i18nObserve();
  document.dispatchEvent(new document.defaultView.CustomEvent('languagechange', { detail: language }));
}

export function initI18n() {
  i18nRoot = document.documentElement;
  const select = document.getElementById('languageSelect');
  for (const [value, name] of Object.entries(i18nNames)) {
    const option = document.createElement('option');
    option.value = value; option.textContent = name; select.append(option);
  }
  let saved = null;
  try { saved = localStorage.getItem(i18nStorageKey); } catch {}
  const preferred = (navigator.languages || [navigator.language])
    .map(i18nMatchLanguage).find(Boolean) || 'en';
  i18nSetLanguage(Object.hasOwn(i18nTables, saved) ? saved : preferred, false);
  select.addEventListener('change', () => i18nSetLanguage(select.value));
  i18nObserver = new document.defaultView.MutationObserver(i18nMutations);
  i18nObserve();
}
