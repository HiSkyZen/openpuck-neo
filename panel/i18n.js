// The catalogs (panel/i18n-<lang>.js, English text is the key) are loaded one at a time, when the language is picked:
// startup fetches only the language in use (English needs none: the page is written in it), a switch fetches the new
// one, and a catalog already fetched is kept. A catalog that fails to load (offline, a deploy in between) leaves the
// page in English and is asked for again on the next switch: nothing else waits on a catalog, so the device,
// bootloader and mode-recovery functions work without one.
const i18nFiles = { ko: './i18n-ko.js', ja: './i18n-ja.js', 'zh-Hans': './i18n-zh-Hans.js', es: './i18n-es.js',
  de: './i18n-de.js', fr: './i18n-fr.js', 'pt-BR': './i18n-pt-BR.js' };
const i18nTables = { en: null };
const i18nLoading = new Map();
const i18nNames = { en: 'English', ko: '한국어', ja: '日本語',
  'zh-Hans': '简体中文', es: 'Español', de: 'Deutsch', fr: 'Français',
  'pt-BR': 'Português (Brasil)' };
const i18nStorageKey = 'openpuck.language';
const i18nSources = new WeakMap();
const i18nAttributes = ['title', 'placeholder', 'aria-label', 'alt'];
const i18nNormalize = s => s.replace(/\s+/g, ' ').trim();
const i18nEscape = s => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
let i18nLanguage = 'en';
let i18nWanted = 'en';
let i18nObserver = null;
let i18nRoot = null;

// Keep source text separate from rendered text: polling may overwrite a node,
// and a language change must also update nodes that polling never visits again.
// The keys are the same in every catalog: the first one loaded gives the patterns and phrases.
let i18nPatterns = [];
let i18nPhrases = [];
const i18nCache = new Map();
const i18nReverse = new Map(); // language -> (text shown in it -> English key)
let i18nShown = []; // languages the page has been shown in, the latest first
const i18nKeys = new Set(); // every English key (the same in every catalog)
function i18nIndex(language, table) {
  const keys = Object.keys(table);
  if (!i18nPhrases.length) {
    i18nPatterns = keys.filter(k => /\{\d+\}/.test(k)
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
    i18nPhrases = keys.filter(k => !/\{\d+\}/.test(k)).sort((a, b) => b.length - a.length);
  }
  for (const key of keys) i18nKeys.add(key);
  // Text already shown in this language maps back to its English key (a node copied from a translated one). A
  // translation that is itself an English key is not reverse-mapped: de "steam" -> "Steam" must not turn the English
  // label "Steam" back into "steam". Two keys with the same translation ("Controller" / "controllers") keep the one
  // whose first letter has the translation's case, or for scripts without case the capitalized one (labels over
  // fragments); tools/i18n_check.py runs tools/i18n_roundtrip.mjs to hold all of this for every catalog.
  // Keyed by normalized text, as i18nText looks it up (fr writes a no-break space before ':' and '?').
  const reverse = new Map();
  for (const key of i18nPhrases) {
    const value = i18nNormalize(table[key]);
    if (value === key || i18nKeys.has(value)) continue;
    const held = reverse.get(value);
    if (held === undefined || i18nCaseRank(key, value) > i18nCaseRank(held, value)) reverse.set(value, key);
  }
  i18nReverse.set(language, reverse);
}
// The English key for text shown in another language: the language it is most likely in first.
function i18nReverseKey(text) {
  for (const language of [i18nLanguage, ...i18nShown]) {
    const key = i18nReverse.get(language)?.get(text);
    if (key !== undefined) return key;
  }
  return undefined;
}
function i18nCaseRank(key, value) {
  const k = key[0], v = value[0];
  const upper = c => c !== c.toLowerCase() && c === c.toUpperCase();
  const cased = c => c.toLowerCase() !== c.toUpperCase();
  return cased(v) ? (upper(k) === upper(v) ? 2 : 0) : (upper(k) ? 1 : 0);
}

// Fetch a language's catalog once. Resolves true when it is ready, false when it could not be loaded.
function i18nLoad(language) {
  if (language === 'en' || i18nTables[language]) return Promise.resolve(true);
  if (!Object.hasOwn(i18nFiles, language)) return Promise.resolve(false);
  if (i18nLoading.has(language)) return i18nLoading.get(language);
  const p = import(i18nFiles[language]).then(mod => {
    const table = Object.values(mod).find(v => v && typeof v === 'object');
    if (!table) throw new Error('empty catalog');
    i18nTables[language] = table;
    i18nIndex(language, table);
    return true;
  }).catch(e => {
    console.warn('i18n: ' + language + ' could not be loaded, staying in English', e);
    return false;
  }).finally(() => i18nLoading.delete(language));
  i18nLoading.set(language, p);
  return p;
}

export function i18nMatchLanguage(value) {
  const code = String(value || '').toLowerCase();
  if (/^zh-(cn|sg|hans)(-|$)/.test(code)) return 'zh-Hans';
  if (/^pt(-|$)/.test(code)) return 'pt-BR';
  const base = code.split('-')[0];
  return Object.hasOwn(i18nNames, base) ? base : null;
}

function i18nRender(source, depth = 0) {
  if (i18nLanguage === 'en') return source;
  if (/^[\w.-]+\.(?:uf2|hex|bin|json|txt|csv|zip)$/i.test(source)) return source;
  const table = i18nTables[i18nLanguage];
  if (!table) return source;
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
  const table = i18nTables[i18nLanguage];
  // English source text is never reverse-mapped, only text shown in another language is
  const key = (i18nKeys.has(normalized) || (table && Object.hasOwn(table, normalized))) ? normalized
    : (i18nReverseKey(normalized) || normalized);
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
  return !el || !!el.closest('script, style, code, pre, textarea, '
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

// Show the page in a language: its catalog is fetched first (once); until it arrives the page stays as it is, and
// if it cannot be loaded the page stays (or goes back to) English. The choice is remembered either way, so the next
// load asks for it again.
export async function i18nSetLanguage(language, remember = true) {
  if (!Object.hasOwn(i18nNames, language)) return;
  i18nWanted = language;
  if (remember) { try { localStorage.setItem(i18nStorageKey, language); } catch {} }
  const select = document.getElementById('languageSelect');
  if (select) select.value = language;
  const ok = await i18nLoad(language);
  if (i18nWanted !== language) return; // a later pick won
  if (!ok && select) select.value = 'en';
  i18nApply(ok ? language : 'en');
}

function i18nApply(language) {
  if (i18nObserver) i18nMutations(i18nObserver.takeRecords());
  i18nLanguage = language;
  if (language !== 'en') i18nShown = [language, ...i18nShown.filter(l => l !== language)];
  i18nCache.clear();
  document.documentElement.lang = language;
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
  select.value = 'en';
  select.addEventListener('change', () => i18nSetLanguage(select.value));
  i18nObserver = new document.defaultView.MutationObserver(i18nMutations);
  i18nObserve();
  i18nSetLanguage(Object.hasOwn(i18nNames, saved) ? saved : preferred, false);
}
