# The configurator (WebUSB panel)

The configurator is one self-contained page, `panel/index.html`, published at
https://hiskyzen.github.io/openpuck-neo/ by `.github/workflows/pages-deploy.yml`. It talks to the puck over
WebUSB (Chrome or Edge). Protocol: [PROTOCOL.md](PROTOCOL.md) section 10.

## Source and build

- Source: `panel/*.js` (ES modules). `python tools/build_panel.py` inlines them into `panel/index.html`;
  `--check` fails when the page is stale. CI checks this in `tests.yml` and again before Pages publishes.
- Installable app: `panel/pwa/` (icons, per-language manifests, written by `build_panel.py` and
  `tools/build_pwa_icons.py`) and `panel/sw.js`, which the Pages workflow stamps with the commit so every deploy gets
  a fresh cache. The workflow copies `index.html`, `sw.js` and `pwa/` to the site root unchanged, so the public URL,
  the service worker's scope and the manifests' `start_url` (`../` from `pwa/`) stay what they were.
- `tools/puck_sniffer/sniffer.html` is the RF sniffer's page ([puck_sniffer](../tools/puck_sniffer/README.md)); it is published
  next to the panel.
- `tools/ns2_gatt_probe/gatt_probe.html` is the Switch 2 controller GATT probe's page ([ns2_gatt_probe](../tools/ns2_gatt_probe/README.md)),
  published at `/gatt_probe.html` the same way.
- Run it locally: [BUILD_AND_DEPLOY.md](BUILD_AND_DEPLOY.md) section 8.

## Languages

English, Korean, Japanese, Simplified Chinese, Spanish, German, French and Brazilian Portuguese
(`panel/i18n-<lang>.js`, English text is the key). `python tools/i18n_check.py --report` must pass. How to add a
string or a language: [BUILD_AND_DEPLOY.md](BUILD_AND_DEPLOY.md) section 11.

## Log levels

Every panel message goes through `log()` in `panel/util.js` and shows on the Log page, filterable by level
(error, warning, info) and kind (connection, mode, profiles, RF, firmware, backup, device, other).

- A call can set the level and kind explicitly: `log(msg, {level, kind})`. Without them the level is guessed from
  the wording; messages whose wording would mislead the guess pass their level.
- **info:** expected events, including a loop stall during a settings save (the "save" stage) and the `0xA9`
  wedge report, which are by design ([SETTINGS_STORAGE.md](SETTINGS_STORAGE.md)).
- **warn:** an oddity the puck recovered from, such as a loop stall in any other stage.
- **error:** only after a real fault reset or a lost heartbeat (no status blob, a hard wedge).

## Firmware update page

The release list comes from `releases.json` on this repository's `firmware` branch, fetched from
`raw.githubusercontent.com` (no GitHub REST API call, so no 60-per-hour limit); the API is only a fallback when a
repository has no `releases.json`. The panel uses the repository whose Pages site serves it, or
`HiSkyZen/openpuck-neo` elsewhere. Details: [RELEASES.md](RELEASES.md).

Firmware updates from the panel work only in **Steam mode** (a transfer in PS5 mode stalled); if the puck is in
another mode, the panel asks you to switch to Steam first.

Modes without WebUSB (7, 8, 9, 13, 15, 16, 20, 21, 23, 24, 25) cannot reach the panel; return to Steam mode with
the shortcut modifier + A first. If the firmware's lockout guard turns **Remember last mode** off to keep a sealed
puck reachable, the panel shows the reason under that toggle (see [RECOVERY.md](RECOVERY.md)).

## Pairing a controller without Steam (Device page)

"Pair a controller" bonds a Steam Controller 2 plugged in over USB to this puck, the way Steam does
(`panel/devslots.js`, controller side in `panel/sc2hid.js`):

1. The puck slot gets a fresh 8-byte key and the controller serial: op `0x0D [slot][1][key][serial 16]`.
2. The controller (WebHID, vendor collection `0xFF00`) gets the same key and the puck serial in one of its two
   ESB bonds, `esb/bond` or `esb/bond_2` (`0xEE [key\0][value]`, then `0xEF [key\0]` to commit). It dials the bond
   that `user/wireless_transport` names (2 = `esb/bond`, 3 = `esb/bond_2`). "Controller bond" picks the bond: Bond 1,
   Bond 2, or Auto (the default: the bond that already names this puck, else an empty one, else the one not in use).
   The panel sets the transport to the bond it wrote, and the confirm dialog names the puck that bond loses.
3. `0x95 52 AF 27 A4` restarts the controller into wireless, and op `0x0E FF` saves the puck slots and reboots it.

All controller commands are feature reports on **report id 1** (`[cmd][len][payload]`, 63 bytes; replies are read
back with a GET of report 1, `0xED [key\0]` reads a setting). A wired `28DE:1302` stalls report id 2, which only
the puck's slot interfaces use. `tests/sc2_pairing` checks this against a mock built from a live controller.

## Tests

`tests/*/panel.cjs` run the panel modules under jsdom (Node). They need a Node version that exposes jsdom's
`HTMLInputElement`; CI runs them on Linux.
