#!/usr/bin/env python3
"""Build the config panel for GitHub Pages: the page loads its ES modules (panel/*.js) as separate files.

panel/index.html is the page with one entry tag, <script type="module" src="app.js"></script>, so the source tree
itself runs from any local web server. For the site every module is copied into a folder named after the build,
js/<build>/, and index.html points at that folder:

    index.html            the page; its entry tag names js/<build>/app.js, with a modulepreload for each module
    js/<build>/*.js       the modules, unchanged (their imports are relative, so they stay inside the folder)
    js/<build>/i18n-*.js  the translation catalogs, each fetched only when its language is picked (panel/i18n.js)
    sw.js                 the service worker, its cache named after the build, the modules precached
    pwa/                  icons and the per-language web app manifests
    sniffer.html, gatt_probe.html   redirects from the tools' old addresses to their tabs

<build> is a hash of every source file, so a change gives a new folder and nothing is ever served under an old name:
a browser that still holds an earlier index.html asks for that build's folder, which the site no longer has, and the
page reloads itself once from the network (the inline boot guard), instead of running new modules under old markup.

    python3 tools/build_panel.py               write the manifests and build the site into build/panel
    python3 tools/build_panel.py --out DIR     build the site into DIR (the Pages workflow: build/site)
    python3 tools/build_panel.py --check       fail if a manifest is out of date, a module does not parse
                                               (node --check on every file), a module is not imported, or the page
                                               lacks its entry tag; builds into a temporary folder like the deploy

It also writes the web app manifests panel/pwa/manifest-<lang>.webmanifest, one per panel language, with the app
name and description taken from panel/i18n-<lang>.js (panel/pwa.js links the one for the current language).
"""
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "panel"
HTML = SRC / "index.html"
ENTRY = "app.js"
ENTRY_TAG = '<script type="module" src="app.js"></script>'
# every relative module name a module refers to: static imports (one or more lines) and the catalog names i18n.js imports
SPEC = re.compile(r"""(?:\bfrom\s*|\bimport\s*\(\s*|\bimport\s+|:\s*)['"]\./([\w-]+\.js)['"]""")
LAZY = re.compile(r"^i18n-[\w-]+\.js$")
# not page modules: the service worker, and the English catalog (English is the page's own text; the keys of every
# catalog are its keys, tools/i18n_check.py)
NOT_MODULES = {"sw.js", "i18n-en.js"}


def fail(msg):
    sys.exit(f"build_panel: {msg}")


def refs(name):
    return sorted(set(SPEC.findall((SRC / name).read_text(encoding="utf-8"))))


def graph():
    """The modules app.js reaches, in the order a browser evaluates them (depth-first post-order), and the catalogs
    i18n.js loads on demand."""
    order, lazy, seen = [], [], set()

    def visit(name):
        seen.add(name)
        if not (SRC / name).is_file():
            fail(f"panel/{name} not found")
        for dep in refs(name):
            if LAZY.match(dep):
                if dep not in lazy:
                    lazy.append(dep)
                continue
            if dep not in seen:
                visit(dep)
        order.append(name)

    visit(ENTRY)
    for dep in lazy:
        if not (SRC / dep).is_file():
            fail(f"panel/{dep} not found")
    unused = sorted(p.name for p in SRC.glob("*.js")
                    if p.name not in seen and p.name not in lazy and p.name not in NOT_MODULES)
    if unused:
        fail("not imported from app.js: " + ", ".join(unused))
    return order, lazy


def build_id(files):
    h = hashlib.sha256()
    for name in sorted(files) + ["index.html", "sw.js"]:
        h.update(name.encode())
        h.update(b"\0")
        h.update((SRC / name).read_bytes().replace(b"\r\n", b"\n"))
    for p in sorted((SRC / "pwa").glob("*")):
        h.update(p.name.encode())
        h.update(p.read_bytes().replace(b"\r\n", b"\n"))
    return h.hexdigest()[:12]


def syntax_check(paths):
    """`node --check` every module (as an ES module), so a syntax error (say a raw line break inside a string)
    fails the build instead of shipping a page whose modules die on load. Skipped, with a warning, without node."""
    node = shutil.which("node")
    if not node:
        print("build_panel: warning: node not found, module syntax not checked", file=sys.stderr)
        return
    with tempfile.TemporaryDirectory() as d:
        for src in paths:
            mjs = Path(d) / (src.stem + ".mjs")
            mjs.write_text(src.read_text(encoding="utf-8"), encoding="utf-8")
            r = subprocess.run([node, "--check", str(mjs)], capture_output=True, text=True, encoding="utf-8")
            if r.returncode:
                fail(f"panel/{src.name} does not parse:\n" + (r.stderr or r.stdout).strip())


# The boot guard: the entry module (or anything it imports) failed to load. Almost always an index.html the browser
# kept from an earlier deploy, naming a build folder the site no longer has: load the page again from the network,
# once per build. If that does not help (offline with nothing cached), say so instead of leaving a dead page.
BOOT = """<script>
window.opkBootFail = function () {
  var b = "%(build)s", k = "opk.bootReload";
  try {
    if (sessionStorage.getItem(k) !== b) {
      sessionStorage.setItem(k, b);
      var u = new URL(location.href); u.searchParams.set("r", Date.now().toString(36));
      location.replace(u.href);
      return;
    }
  } catch (e) { /* storage blocked: fall through to the message */ }
  var d = document.createElement("div");
  d.setAttribute("style", "position:fixed;inset:auto 0 0 0;padding:12px 16px;background:#5a1d1d;color:#fff;font:14px system-ui;z-index:99999");
  d.textContent = "The panel's scripts could not be loaded (build " + b + "). Check the connection and reload the page.";
  document.body.appendChild(d);
};
</script>"""


def page(build, order):
    html = HTML.read_text(encoding="utf-8")
    if html.count(ENTRY_TAG) != 1:
        fail(f"panel/index.html must hold exactly one {ENTRY_TAG}")
    pre = "\n".join(f'<link rel="modulepreload" href="js/{build}/{m}">' for m in order)
    tag = (f'<meta name="opk-build" content="{build}">\n{pre}\n' + BOOT % {"build": build} +
           f'\n<script type="module" src="js/{build}/{ENTRY}" onerror="opkBootFail()"></script>')
    return html.replace(ENTRY_TAG, tag)


def service_worker(build, order):
    sw = (SRC / "sw.js").read_text(encoding="utf-8")
    if "__BUILD__" not in sw or "/*__MODULES__*/" not in sw:
        fail("panel/sw.js lost its __BUILD__ / /*__MODULES__*/ placeholders")
    mods = ", ".join(json.dumps(f"./js/{build}/{m}") for m in order)
    return sw.replace("__BUILD__", build).replace("/*__MODULES__*/", mods)


def build_site(out):
    order, lazy = graph()
    build = build_id(order + lazy)
    syntax_check([SRC / m for m in order + lazy] + [SRC / "sw.js"])
    out = Path(out)
    if out.exists():
        shutil.rmtree(out)
    js = out / "js" / build
    js.mkdir(parents=True)
    for m in order + lazy:
        shutil.copyfile(SRC / m, js / m)
    (out / "index.html").write_text(page(build, order), encoding="utf-8", newline="\n")
    (out / "sw.js").write_text(service_worker(build, order), encoding="utf-8", newline="\n")
    shutil.copytree(SRC / "pwa", out / "pwa")
    for name, tab in REDIRECTS.items():
        (out / name).write_text(REDIRECT % {"tab": tab}, encoding="utf-8", newline="\n")
    print(f"build_panel: {out} (build {build}, {len(order)} modules, {len(lazy)} catalogs)")
    return build


# The two board tools had pages of their own; they are tabs of the Advanced page now. Their public addresses stay.
REDIRECTS = {"sniffer.html": "adv-sniffer", "gatt_probe.html": "adv-gatt"}
REDIRECT = """<!doctype html>
<html lang="en">
<meta charset="utf-8">
<title>OpenPuck-Neo Config</title>
<meta http-equiv="refresh" content="0; url=./#%(tab)s">
<script>location.replace("./#%(tab)s");</script>
<a href="./#%(tab)s">OpenPuck-Neo Config</a>
</html>
"""

PWA = ROOT / "panel" / "pwa"
PWA_LANGS = ["en", "ko", "ja", "zh-Hans", "es", "de", "fr", "pt-BR"]
PWA_NAME = "OpenPuck-Neo Config"
PWA_DESC = "Settings panel for the OpenPuck-Neo puck firmware, over WebUSB."


def i18n_value(lang, key):
    text = (SRC / f"i18n-{lang}.js").read_text(encoding="utf-8")
    m = re.search(r"\n  " + re.escape(json.dumps(key, ensure_ascii=False)) + r': ("(?:[^"\\]|\\.)*")', text)
    if not m:
        fail(f"panel/i18n-{lang}.js has no {key!r}")
    return json.loads(m.group(1))


def manifests():
    # Paths are relative to the manifest (panel/pwa/), so "../" is the panel. Every language shares one id, so a
    # browser treats them as the same app whichever manifest it saw.
    out = {}
    for lang in PWA_LANGS:
        m = {
            "id": "../",
            "name": i18n_value(lang, PWA_NAME),
            "short_name": "OpenPuck-Neo",
            "description": i18n_value(lang, PWA_DESC),
            "lang": lang,
            "start_url": "../",
            "scope": "../",
            "display": "standalone",
            "background_color": "#11131a",
            "theme_color": "#11131a",
            "icons": [
                {"src": "icon-192.png", "sizes": "192x192", "type": "image/png"},
                {"src": "icon-512.png", "sizes": "512x512", "type": "image/png"},
                {"src": "icon-maskable-512.png", "sizes": "512x512", "type": "image/png", "purpose": "maskable"},
            ],
        }
        out[PWA / f"manifest-{lang}.webmanifest"] = json.dumps(m, ensure_ascii=False, indent=2) + "\n"
    return out


def main():
    args = sys.argv[1:]
    check = "--check" in args
    for path, text in manifests().items():
        if path.is_file() and path.read_text(encoding="utf-8") == text:
            continue
        if check:
            fail(f"{path.relative_to(ROOT)} is out of date -- run `make panel`")
        path.write_text(text, encoding="utf-8", newline="\n")
        print(f"{path.relative_to(ROOT)} written")
    if "GENERATED by tools/build_panel.py" in HTML.read_text(encoding="utf-8"):
        fail("panel/index.html still carries an inline bundle; it loads app.js as a module now")
    if check:
        with tempfile.TemporaryDirectory() as d:
            build_site(Path(d) / "site")
        print("panel: up to date")
        return
    out = ROOT / "build" / "panel"
    if "--out" in args:
        i = args.index("--out")
        if i + 1 >= len(args):
            fail("--out needs a folder")
        out = Path(args[i + 1])
    build_site(out)


if __name__ == "__main__":
    main()
