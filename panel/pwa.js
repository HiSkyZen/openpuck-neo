import { $ } from './util.js';

// Installable app (PWA). The service worker (panel/sw.js) only registers over HTTPS or on localhost: from disk the
// page stays a plain page. The install offer only appears where the panel works, i.e. where the browser has WebUSB
// (Chromium on desktop and Android); those are also the browsers that fire beforeinstallprompt. Safari and Firefox
// have no WebUSB, so an installed panel there could not reach the puck and is not offered.
const pwaDismissKey = 'openpuck.pwaInstallDismissed';
let pwaPrompt = null;

function pwaStandalone() {
  return matchMedia('(display-mode: standalone)').matches || navigator.standalone === true;
}

// One manifest per panel language (built by tools/build_panel.py), so the installed app takes its name in the
// language the panel shows when it is installed. Chromium reads the linked manifest when it offers the install;
// an app already installed keeps the name it got then.
function pwaManifestFor(lang) {
  const link = $('#pwaManifest');
  if (link) link.href = 'pwa/manifest-' + (lang || 'en') + '.webmanifest';
}

function pwaShow() {
  const can = !!pwaPrompt && !pwaStandalone() && 'usb' in navigator;
  let dismissed = false;
  try { dismissed = localStorage.getItem(pwaDismissKey) === '1'; } catch {}
  $('#pwaInstallBtn').classList.toggle('hide', !can);
  $('#pwaBanner').classList.toggle('hide', !can || dismissed);
}

async function pwaInstall() {
  if (!pwaPrompt) return;
  const p = pwaPrompt;
  pwaPrompt = null;
  pwaShow();
  try { await p.prompt(); await p.userChoice; } catch {}
}

export function initPwa() {
  pwaManifestFor(document.documentElement.lang);
  document.addEventListener('languagechange', e => pwaManifestFor(e.detail));
  if ('serviceWorker' in navigator && (location.protocol === 'https:' || location.hostname === 'localhost'
      || location.hostname === '127.0.0.1'))
    navigator.serviceWorker.register('sw.js').catch(() => {});
  addEventListener('beforeinstallprompt', e => { e.preventDefault(); pwaPrompt = e; pwaShow(); });
  addEventListener('appinstalled', () => { pwaPrompt = null; pwaShow(); });
  $('#pwaInstallBtn').onclick = pwaInstall;
  $('#pwaBannerInstall').onclick = pwaInstall;
  $('#pwaBannerClose').onclick = () => {
    try { localStorage.setItem(pwaDismissKey, '1'); } catch {}
    pwaShow();
  };
  pwaShow();
}
