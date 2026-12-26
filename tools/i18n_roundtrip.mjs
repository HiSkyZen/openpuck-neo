// Runs panel/i18n.js against every catalog and checks what English shows (called by tools/i18n_check.py):
//  1. after any catalog has loaded, English shows every English key unchanged (the "steam" / "Steam" bug: a
//     translation equal to another English key turned the English label back into the lowercase key);
//  2. text shown in another language maps back to an English key with that translation, never to a lowercase
//     key when a capitalized one has the same translation.
//  3. the build numbers after a firmware update are the only untranslated part of its message.
// No DOM: document is a stub, the page itself is not visited. Prints the failures and exits 1 on any.
import { copyFileSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { dirname, join } from 'node:path';

const panel = join(dirname(fileURLToPath(import.meta.url)), '..', 'panel');
globalThis.document = {
  getElementById: () => null,
  documentElement: { nodeType: 0, lang: 'en' },
  dispatchEvent: () => {},
  defaultView: { CustomEvent: class { constructor(type, init) { this.type = type; this.detail = init?.detail; } } },
};
// panel/ has no package.json: run copies under "type": "module", so no Node version has to guess the module kind
const work = mkdtempSync(join(tmpdir(), 'i18n-roundtrip-'));
process.on('exit', () => rmSync(work, { recursive: true, force: true }));
for (const f of readdirSync(panel)) if (/^i18n(-[\w-]+)?\.js$/.test(f)) copyFileSync(join(panel, f), join(work, f));
writeFileSync(join(work, 'package.json'), '{"type": "module"}');
const { i18nSetLanguage, i18nText } = await import(pathToFileURL(join(work, 'i18n.js')).href);

const read = lang => JSON.parse(readFileSync(join(panel, `i18n-${lang}.js`), 'utf8')
  .replace(/^\s*export const \w+ = /, '').replace(/;\s*$/, ''));
const LANGS = ['ko', 'ja', 'zh-Hans', 'es', 'de', 'fr', 'pt-BR'];
const en = read('en');
const keys = Object.keys(en).filter(k => !/\{\d+\}/.test(k));
const upper = c => c !== c.toLowerCase() && c === c.toUpperCase();
const errors = [];

const norm = s => s.replace(/\s+/g, ' ').trim();
for (const lang of LANGS) {
  await i18nSetLanguage(lang, false);
  const done = 'Update applied — the puck is back and running build ';
  for (const [text, key, args] of [[done + 'neo-1', done + '{0}', ['neo-1']],
    [done + 'neo-2 (was neo-1)', done + '{0} (was {1})', ['neo-2', 'neo-1']]]) {
    const want = read(lang)[key].replace(/\{(\d)\}/g, (_, i) => args[i]), shown = i18nText(text);
    if (shown !== want) errors.push(`${lang}: ${JSON.stringify(text)} shows ${JSON.stringify(shown)}`);
  }
  await i18nSetLanguage('en', false);
  for (const key of keys) {
    const shown = i18nText(key);
    if (shown !== key) errors.push(`English shows ${JSON.stringify(shown)} for ${JSON.stringify(key)} (after ${lang})`);
  }
  // reverse mapping: a node copied while the page was in this language, then shown in English
  const table = read(lang);
  const byValue = new Map();
  for (const key of keys) {
    const v = norm(table[key]);
    if (v === key || Object.hasOwn(en, v)) continue;
    if (!byValue.has(v)) byValue.set(v, []);
    byValue.get(v).push(key);
  }
  for (const [value, owners] of byValue) {
    const shown = i18nText(value);
    if (!owners.includes(shown)) {
      errors.push(`${lang}: ${JSON.stringify(value)} shows ${JSON.stringify(shown)} in English, not one of ${JSON.stringify(owners)}`);
      continue;
    }
    const lowerValue = value[0].toLowerCase() !== value[0].toUpperCase() && !upper(value[0]);
    if (!upper(shown[0]) && !lowerValue && owners.some(k => upper(k[0])))
      errors.push(`${lang}: ${JSON.stringify(value)} shows lowercase ${JSON.stringify(shown)} in English, though ${JSON.stringify(owners.filter(k => upper(k[0])))} has the same text`);
  }
}
if (errors.length) { console.error(errors.join('\n')); process.exit(1); }
console.log(`i18n roundtrip: English shows all ${keys.length} keys as written after every catalog; reverse mapping OK`);
