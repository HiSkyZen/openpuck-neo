#!/usr/bin/env python3
"""Write the firmware mirror's index files (manifest.json, releases.json) for the config panel.

The `firmware` branch holds the puck .uf2 files of every release plus the current nightly
(.github/workflows/firmware-release.yml). The panel reads both index files from raw.githubusercontent.com,
so listing releases costs no GitHub REST API call (the unauthenticated limit is 60 per hour per IP,
and a page that hit it showed "GitHub API 403" instead of the release list).

  manifest.json  asset name -> {"panelUpdate": bool}: the image embeds the FWUP_TAG capability string
                 (fw_update.cpp), i.e. a puck running it can be updated from the panel. Same format as
                 upstream's mirror.
  releases.json  {"repo", "generated", "releases": [...]}: GitHub's release records (newest first, the
                 fields the panel uses) trimmed to the OpenPuck .uf2 assets present on the branch.

usage: firmware_mirror.py MIRROR_DIR RELEASES_JSON [EXTRA_RELEASE_JSON ...]
  RELEASES_JSON       output of `gh api repos/<repo>/releases?per_page=100` (a JSON array)
  EXTRA_RELEASE_JSON  single release records (`gh api repos/<repo>/releases/tags/<tag>`), added when the
                      list leaves them out (GitHub's list can lag a release created a moment ago)
"""
import datetime
import glob
import json
import os
import sys

FWUP_TAG = b"OPK-FWUP-v1"


def load(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    mirror = sys.argv[1]
    rels = load(sys.argv[2])
    if not isinstance(rels, list):
        sys.exit("releases list unreadable: " + sys.argv[2])
    for extra in sys.argv[3:]:
        r = load(extra)
        if isinstance(r, dict) and "id" in r and not any(x.get("id") == r["id"] for x in rels):
            rels.append(r)

    files = sorted(os.path.basename(p) for p in glob.glob(os.path.join(mirror, "OpenPuck-*.uf2")))
    manifest = {}
    for name in files:
        with open(os.path.join(mirror, name), "rb") as f:
            manifest[name] = {"panelUpdate": FWUP_TAG in f.read()}
    with open(os.path.join(mirror, "manifest.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
        f.write("\n")

    present = set(files)
    out = []
    for r in rels:
        if r.get("draft"):
            continue
        assets = [{"name": a["name"], "size": a.get("size", 0),
                   "browser_download_url": a.get("browser_download_url", "")}
                  for a in r.get("assets", []) if a.get("name") in present]
        if not assets:
            continue
        out.append({k: r.get(k) for k in ("id", "tag_name", "name", "published_at", "prerelease", "body",
                                          "html_url")} | {"assets": assets})
    # newest first; the rolling nightly keeps its first publish date when it is updated in place, so it leads
    out.sort(key=lambda r: (r.get("tag_name") == "nightly", r.get("published_at") or ""), reverse=True)
    repo = os.environ.get("GITHUB_REPOSITORY", "")
    doc = {"repo": repo,
           "generated": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
           "releases": out}
    with open(os.path.join(mirror, "releases.json"), "w", encoding="utf-8") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")
    print("mirror index: %d files, %d releases (%s)"
          % (len(files), len(out), ", ".join(r["tag_name"] for r in out)))


if __name__ == "__main__":
    main()
