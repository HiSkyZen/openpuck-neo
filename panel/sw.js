// Service worker for the installed panel (OpenPuck-Neo Config). The Pages workflow replaces __BUILD__ with the
// commit SHA, so every deploy gets a new cache and the old one is deleted on activate.
//
// The page itself is network-first: online, a deploy shows up on the next load, never a stale panel from the
// cache; offline, the last panel that loaded opens (WebUSB needs no network). Icons and manifests are cache-first.
// Requests to other origins (GitHub releases, the firmware mirror) are not intercepted.
const CACHE = "openpuck-neo-config-__BUILD__";
const LANGS = ["en", "ko", "ja", "zh-Hans", "es", "de", "fr", "pt-BR"];
const ASSETS = ["./", "./pwa/icon-192.png", "./pwa/icon-512.png", "./pwa/icon-maskable-512.png",
  "./pwa/apple-touch-icon.png", "./pwa/favicon-32.png", ...LANGS.map(l => `./pwa/manifest-${l}.webmanifest`)];

self.addEventListener("install", e => {
  e.waitUntil(caches.open(CACHE).then(c => c.addAll(ASSETS)).then(() => self.skipWaiting()));
});

self.addEventListener("activate", e => {
  e.waitUntil(caches.keys()
    .then(keys => Promise.all(keys.filter(k => k.startsWith("openpuck-neo-config-") && k !== CACHE)
      .map(k => caches.delete(k))))
    .then(() => self.clients.claim()));
});

self.addEventListener("fetch", e => {
  const req = e.request;
  if (req.method !== "GET" || new URL(req.url).origin !== self.location.origin) return;
  if (req.mode === "navigate") {
    e.respondWith(fetch(req, { cache: "no-store" })
      .then(res => {
        if (res.ok) { const copy = res.clone(); caches.open(CACHE).then(c => c.put(req, copy)); }
        return res;
      })
      .catch(() => caches.match(req, { ignoreSearch: true }).then(hit => hit || caches.match("./"))));
    return;
  }
  e.respondWith(caches.match(req).then(hit => hit || fetch(req)));
});
