# Firmware releases and the `firmware` branch

`.github/workflows/firmware-release.yml` (**Firmware releases**) builds and publishes the mainline nRF52840 puck firmware. `tools/ci_build_firmware.sh` does the building and runs the same locally (`arduino-cli`, Adafruit nRF52 core **1.7.0**, pinned).

## Versioning (CalVer)

Versioned releases use CalVer `YY.M.N`:

- `26.12.0` is the first release of December 2026, followed by `26.12.1`.
- A new month restarts `N` at `0` (for example `27.1.0`).
- Versioned releases are published as normal releases, not pre-releases. Because they compare as three numbers, they sort above the upstream `0.9.x` tags still present in the repository.

## Channels

| Channel | Trigger | Firmware version | GitHub release |
|---|---|---|---|
| nightly | A push to `main` that touches `OpenPuck/**`, the Makefile, `gen_*.sh`, the build script, `tools/firmware_mirror.py`, or the workflow; or a manual run with `channel=nightly` | `neo-<8 hex>` (commit) | The single pre-release tagged `nightly`, deleted and created again on every build so its date is the build date |
| release | A pushed `YY.M.N` tag, or a manual run with `channel=release` and `version=YY.M.N` (optional notes) | `YY.M.N` | A normal release with that tag; refused if it already exists |

A nightly is experimental and makes no claim of hardware validation. A release is a fresh build of the chosen commit, not a promotion of an earlier nightly image. Documentation-only pushes build nothing.

## Assets

| File | What |
|---|---|
| `OpenPuck-<version>-standard.uf2` / `.hex` | Adafruit Feather nRF52840 class boards (Adafruit UF2 bootloader): normal firmware |
| `OpenPuck-<version>-factory-reset.uf2` / `.hex` | Same board, wipes settings and pairing once on first boot |
| `OpenPuck-<version>-debug.uf2` / `.hex` | Same board, diagnostics for bug reports (`make build-debug`) |
| `SHA256SUMS.txt` | Hashes of every asset |
| `BUILDINFO.txt` | Commit, upstream base (best effort), dirty state, toolchain, file list |

The panel's updater looks for these `-standard`, `-factory-reset`, and `-debug` names. ReversePuck and Raytac MDBT50Q-CX-40 images are not published from `main` (see [BRANCHES.md](BRANCHES.md)).

## The `firmware` branch

The browser updater cannot download release assets directly (GitHub's release-asset CDN sends no CORS headers), and the REST API allows a browser 60 unauthenticated calls an hour. Every publish mirrors the puck `.uf2` files onto the `firmware` branch, which the panel reads from `raw.githubusercontent.com`:

- **History:** one `release: YY.M.N` commit per release, adding that release's `.uf2` files and never rewritten, plus at most one `nightly: neo-<hex>` commit on top. A nightly drops the previous nightly commit and adds its own (push with `--force-with-lease`), so the branch does not grow with every push. A release appends its commit and puts the current nightly back on top.
- **`releases.json`:** `{"repo", "generated", "releases": [...]}`, GitHub's release records (newest first, the fields the panel uses) trimmed to the `.uf2` files present on the branch. The panel lists releases from it and falls back to the REST API only when it is missing.
- **`manifest.json`:** asset name to `{"panelUpdate": bool}`, whether the image carries the `OPK-FWUP-v1` capability string (can be updated from the panel).
- Both are written by `tools/firmware_mirror.py`. Do not edit the branch by hand, and never delete it: it is what the published configurator downloads from.

## Cutting a release

```sh
git tag 26.12.0 <commit>
git push origin 26.12.0
```

Or run **Actions > Firmware releases > Run workflow** with `channel=release` and `version=26.12.0`. The version must be `YY.M.N` and at most 12 characters (what the panel shows).
