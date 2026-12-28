# The configurator (WebUSB panel)

The configurator is `panel/index.html` and its ES modules `panel/*.js`, published at
https://hiskyzen.github.io/openpuck-neo/ by `.github/workflows/pages-deploy.yml`. It talks to the puck over
WebUSB (Chrome or Edge). Protocol: [PROTOCOL.md](PROTOCOL.md) section 10.

## Source and build

- Source: `panel/*.js` (ES modules, entry `app.js`). `panel/index.html` loads `app.js` with one
  `<script type="module">` tag, so `panel/` runs as it is from any local web server (not from disk: browsers refuse
  modules over `file://`).
- Site build: `python tools/build_panel.py --out build/site` (the Pages workflow) copies the modules into
  `js/<build>/`, `<build>` being a hash of the panel's files, and points `index.html` at that folder with a
  `modulepreload` per module. A deploy never reuses a folder name, so a browser holding an earlier `index.html` asks
  for a folder the site no longer has instead of running new modules under old markup; the page's inline boot guard
  then reloads it once from the network (and says so if that fails too). `--check` (CI in `tests.yml` and before
  Pages publishes) runs `node --check` on every module, fails on a module nothing imports, and builds into a
  temporary folder like the deploy.
- Translations load per language: startup fetches only the catalog of the language in use (English needs none),
  a switch fetches the new one, and a fetched catalog is kept. A catalog that does not load leaves the page in
  English; nothing else waits on it, so connecting, mode recovery and the bootloader / firmware update work without
  one.
- Installable app: `panel/pwa/` (icons, per-language manifests, written by `build_panel.py` and
  `tools/build_pwa_icons.py`) and `panel/sw.js`, whose cache `build_panel.py` names after the build and fills with
  the modules (catalogs are cached when first used). The site root keeps `index.html`, `sw.js` and `pwa/` side by
  side, so the public URL, the service worker's scope and the manifests' `start_url` (`../` from `pwa/`) stay what
  they were.
- The Advanced page has six tabs (`panel/advtabs.js`): RF channels, RF Sniffer, Switch 2 BLE, Switch 2 GATT, PC &
  DirectInput, Feedback & gyro. All of them show in every mode; a tab that cannot run says what it needs.
- The RF Sniffer (`panel/sniffer.js`, [puck_sniffer](../tools/puck_sniffer/README.md)) and Switch 2 GATT
  (`panel/gattprobe.js`, [ns2_gatt_probe](../tools/ns2_gatt_probe/README.md)) tabs each talk to a spare board over its
  own USB connection (`panel/tooldev.js`), next to the panel's connection to the puck. They also open without a puck,
  from the start page or at `#adv-sniffer` / `#adv-gatt`, where their old addresses `/sniffer.html` and
  `/gatt_probe.html` lead.
- Run it locally: [BUILD_AND_DEPLOY.md](BUILD_AND_DEPLOY.md) section 8.

## Languages

English, Korean, Japanese, Simplified Chinese, Spanish, German, French and Brazilian Portuguese
(`panel/i18n-<lang>.js`, English text is the key). `python tools/i18n_check.py --report` must pass. How to add a
string or a language: [BUILD_AND_DEPLOY.md](BUILD_AND_DEPLOY.md) section 11.

## Reconnecting

An update, a mode switch, a bond change or a restore reboots the puck, and `panel/protocol.js` looks for it again:

- `getDevices()` lists every device this site was ever allowed to use, in no useful order. The panel skips those
  without its bulk interface and gives the puck it just lost (same serial, mode suffix ignored) 25 s before it takes
  another one.
- `S.dev` is set only after open and claim have both worked. A puck that is there but does not open is retried until
  it does; one that is not there is looked for for 40 s, and the browser's `connect` event starts the search again.
- Chrome remembers a permission by VID, PID and serial. Steam mode's serial never changes; in the other modes the
  serial carries the mode and the pad count, so a new combination has to be picked once with Connect.

Test: `tests/panel_reconnect`.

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

Modes without WebUSB (7, 8, 9, 13, 15, 20, 21, 23, 24, 25) cannot reach the panel; return to Steam mode with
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

## Talking to the puck (`pipe.js`)

Every exchange over the bulk pipe (a command and the replies it reads) runs as one `transact()`, first come
first served. `command()` is the one-shot write; `send()` and `readFrame()` are for code already inside a
transaction. A transaction must not await another one. Writes time out after 5 s and reads at their own
deadline, so a lost reply cannot wedge the queue. A new or lost connection drops what was queued. The status
poll skips its turn while anything is queued. `tests/panel_pipe` covers this against a mock puck.

## Tests

`tests/*/panel.cjs` run the panel modules under jsdom (Node). They need a Node version that exposes jsdom's
`HTMLInputElement`; CI runs them on Linux.
