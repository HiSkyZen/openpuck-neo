# Branches

## Branch model

| Branch | Purpose |
|---|---|
| `main` | Mainline nRF52840 puck firmware (`OpenPuck/`), the WebUSB configurator (`panel/`, `docs/index.html`), host tests, docs. The only branch CI builds and publishes from. |
| `firmware` | Release/nightly `.uf2` mirror with `releases.json`, written only by `firmware-release.yml` ([RELEASES.md](RELEASES.md)). Never delete or edit by hand. |
| `side/reversepuck` | ReversePuck: the controller-side dongle firmware (`ReversePuckFirmware/`, 28DE:1302) and the Steam Deck app (`ReversePuck/`), as they were on `main` before the 2026-12-06 reorganization. |
| `side/raytac-mdbt50q` | The Raytac MDBT50Q-CX-40 build (`make build-raytac` / `package-raytac` / `flash-raytac`, Nordic Open DFU), same snapshot. |
| `neo/*` | Neo work branches, kept. `neo/gip-webusb-composite` holds the GIP + WebUSB composite variant that is deliberately not on `main` ([XBOX_GIP.md](XBOX_GIP.md)). |

Both `side/*` branches point at `117c2f5eb8803a186fce73defc7b5e17591d5f69`, the last `main` commit that still built ReversePuck and Raytac
images; build them with that commit's Makefile and docs. Neither is built by CI. A future board port or
ReversePuck work goes on a `side/<name>` branch, not on `main`.

Pages deploys from the `pages-deploy.yml` workflow (Settings → Pages → Source: GitHub Actions); there is no
`gh-pages` branch.

## Cleanup record, 2026-12-06

Branches deleted in the reorganization, with the commit each pointed at, so any of them can be restored:

```sh
git fetch https://github.com/safijari/openpuck.git <sha>   # or bmmund/openpuck, per the table
git push origin <sha>:refs/heads/<branch>
```

### On GitHub (`origin`)

All but `xbox_gip_dualsense_architecture` (merged into `main`) were inherited from upstream when the fork was made. "In main" = its tip is an ancestor of
`main`. The last column names a repository that still has the commit (checked 2026-12-06 by fetching those
remotes and testing containment), so nothing here exists only in this fork.

| branch | sha | in main | also reachable from |
|---|---|---|---|
| `HID-and-Sinput` | `388e728480ef8a1b135254c8ad1a696cea6b7c43` | no | safijari/openpuck HID-and-Sinput |
| `attempt-at-fixing-connects` | `1a968ef48b3949bc3946ba47e27570818cffaa20` | no | safijari/openpuck attempt-at-fixing-connects |
| `ble-test` | `56819086f2898fcc3bedf3c199bef46d768f7d9c` | no | safijari/openpuck ble-test |
| `bmac` | `6bb029e7f787c7636ebfc136c1b42ced2f75e0f7` | no | safijari/openpuck bmac |
| `bugfixes-mid-june-2026` | `817f348e795933bdcdafb55f4ea2aa303eda8ed6` | no | safijari/openpuck bugfixes-mid-june-2026 |
| `controller-emu` | `b2d3b73aae910fb94859e02a76eb22001680da29` | no | safijari/openpuck controller-emu |
| `copilot/11` | `0a65010cd1b39b34787f1879f0e3636e4428a0d1` | yes | bmmund |
| `copilot/114-fortnite-ds5-controller-issue` | `4bfc834a661592b514d327f7c91e2e1501a0bb7c` | no | safijari/openpuck copilot/114-fortnite-ds5-controller-issue |
| `copilot/17` | `1d433286089f78cba06be982ad54bee202933c20` | no | safijari/openpuck copilot/17 |
| `copilot/170-add-controller-mapping` | `57dbc854ad1c0967e0dd1fcc7fd544e166c95604` | no | safijari/openpuck copilot/170-add-controller-mapping |
| `copilot/20` | `e26c19c5a777720aa5cda84d6f65959eb0d32f7b` | no | safijari/openpuck copilot/20 |
| `copilot/246-feature-update` | `01a83e39fda048237c3c74db1f9c6546086dcb83` | no | safijari/openpuck copilot/246-feature-update |
| `copilot/291` | `ba348f81e8c04a47b35875bf952b3e4cfff2297d` | no | safijari/openpuck copilot/291 |
| `copilot/292` | `99c874ecd4cfeda9d754987cad81796652c5dd1b` | no | bmmund |
| `copilot/304` | `385142db7f0ef19b4bc96d162822f9db22d3d2ea` | no | safijari/openpuck copilot/304 |
| `copilot/43` | `66ce6a1e237dc257730bf5bab6ef6047658b91c4` | no | safijari/openpuck copilot/43 |
| `copilot/add-disable-rumble-option` | `5e1d221a75ec5c4e0663025f6fa18fe076e326bf` | no | safijari/openpuck copilot/add-disable-rumble-option |
| `copilot/add-power-off-controller-when-charging` | `4ca9079e0a7c611bd58b1c372bc8e92c8e9ee9a3` | no | safijari/openpuck copilot/add-power-off-controller-when-charging |
| `copilot/add-ps3-mode-gyro-haptics` | `97fe35b27af50b9f8178c54c0d69bf0c07cf011f` | no | safijari/openpuck copilot/add-ps3-mode-gyro-haptics |
| `copilot/add-remap-pure-lizard-mode-shortcuts` | `3b37d8e1d7e8cacd294276332fcb545d425cd520` | no | safijari/openpuck copilot/add-remap-pure-lizard-mode-shortcuts |
| `copilot/add-slider-for-controller-mode` | `72f526e9e9b2a9176288bd817c1fdd20e12b4f36` | no | safijari/openpuck copilot/add-slider-for-controller-mode |
| `copilot/attach-hid-mouse-for-switch-pro-mode` | `7fa1b3b66d0e2bb0cfba3b75ecc2233dcea8cfcc` | no | safijari/openpuck copilot/attach-hid-mouse-for-switch-pro-mode |
| `copilot/compare-main-commit-bf4c099` | `70a80f707ddc026045fc7b86a3c6c3f79e29f559` | yes | bmmund |
| `copilot/compile-uf2-files` | `6d3fbe73e9353673443509c4a30a88b9d8b08e0f` | no | safijari/openpuck copilot/compile-uf2-files |
| `copilot/discussion-72-reasons-solutions` | `c6d852ba63472d53bb16c554a2e1c0cdca965c85` | yes | bmmund |
| `copilot/feature78-ab-swap-nintendo-switch` | `01fca8897b83bb855f4d494345475ecab5347625` | no | safijari/openpuck copilot/feature78-ab-swap-nintendo-switch |
| `copilot/fix-ci-uf2-upload` | `04e182aa7ca610d52efbf97bb32c6832749dc7fc` | no | safijari/openpuck copilot/fix-ci-uf2-upload |
| `copilot/fix-controller-disconnection-issue` | `d5cc291d65631ea4f1f3375ca07675ebcf7462a6` | no | safijari/openpuck copilot/fix-controller-disconnection-issue |
| `copilot/fix-mouse-smoothness-openpuck` | `1cf203a6dc11f2e0ebe21ad86d4f1f34844c9fc6` | yes | bmmund |
| `copilot/fix-restoring-config-failure` | `7a981b9cebcce96cea7e8ce7c69c1b1c9d6e154d` | no | safijari/openpuck copilot/fix-restoring-config-failure |
| `copilot/fix-steam-battery-display-issue` | `45380d5ced930598e8862cf15b87c9185c6b568a` | no | safijari/openpuck copilot/fix-steam-battery-display-issue |
| `copilot/flash-uf2-from-webusb` | `d7bde514e207bb8a1ca4e29b5de901d0f4257da3` | no | safijari/openpuck copilot/flash-uf2-from-webusb |
| `copilot/gate-firmware-update-tab` | `2e6ee7fea7ebf3a0178b06be2f7f7bb9fb5a7370` | no | safijari/openpuck copilot/gate-firmware-update-tab |
| `copilot/handle-puck-reconnection` | `536724982c5f346dd60ce0b845172760bff4d552` | no | safijari/openpuck copilot/handle-puck-reconnection |
| `copilot/mouse-smoothness-issue` | `ed55ee84bdd125954fa827347a42b73e5baa47d7` | no | safijari/openpuck copilot/mouse-smoothness-issue |
| `copilot/resetreas-hex-value` | `dc50093400e9ade7e93e9da1667373c5927cd2be` | yes | bmmund |
| `copilot/review-119` | `dc50093400e9ade7e93e9da1667373c5927cd2be` | yes | bmmund |
| `copilot/review-125` | `780488a4bfac2d29887f197c84514c68d9489bfe` | yes | bmmund |
| `copilot/save-hex-files-as-artifacts` | `25fdb1117c68ea803016134a195364555f609175` | no | safijari/openpuck copilot/save-hex-files-as-artifacts |
| `copilot/tag-version-091` | `ce1c485185b73ef2d70f140f39b6b44d88812fca` | no | safijari/openpuck copilot/tag-version-091 |
| `copilot/update-cfg-tud-hid-to-6` | `53887810fb6254141cba3914f5d8af971ea3299b` | no | safijari/openpuck copilot/update-cfg-tud-hid-to-6 |
| `copilot/update-switch-pro-mode` | `75d9ec1eda60d2f87862b04bf4870f41444892b3` | no | safijari/openpuck copilot/update-switch-pro-mode |
| `cull-comments` | `8b7c73cbc6aa0cef7ef7eac83909caf7d206faf4` | no | safijari/openpuck cull-comments |
| `disabling-haptics-in-emulated-modes` | `0d05b655c53ef8d688cc3d1e86ffd004031bea81` | no | safijari/openpuck disabling-haptics-in-emulated-modes |
| `ds4-5-fixes-qam-mappings` | `05ea971e3604a8d32b0d446c0b0bd3c3ed483ad6` | no | safijari/openpuck ds4-5-fixes-qam-mappings |
| `easier-dfu` | `bf32e87d8450285599ff5869abda3106b25218b6` | no | safijari/openpuck easier-dfu |
| `fix-firmware-patcher` | `ab5bbfc50ae5ff9317bcdfaff7a4b2576b92cdaf` | no | safijari/openpuck fix-firmware-patcher |
| `fix-haptic-pulse-0x81` | `84ebce8957d1e3b5388f1889fdbfb46d9b44949b` | no | safijari/openpuck fix-haptic-pulse-0x81 |
| `fix-haptics-regression` | `e162d74e777a56cba1feaf05d357df55006e5c7d` | no | safijari/openpuck fix-haptics-regression |
| `fix-lizard-dropped-reports` | `a170b47a7034af98c3a4de56edb5776e76fb4560` | no | safijari/openpuck fix-lizard-dropped-reports |
| `fix-lizard-mode-grip-issue` | `ba03d6dd4083c976ff5e342567221ce3ef2c68f2` | no | safijari/openpuck fix-lizard-mode-grip-issue |
| `fix-playstation-modes` | `ee6f14867e59e429fd839fca6bcc6bf30057b0b2` | no | safijari/openpuck fix-playstation-modes |
| `fix-stuck-input-when-changing-modes` | `828df74b6f6260d15d7578bde914ee6464f77c07` | no | safijari/openpuck fix-stuck-input-when-changing-modes |
| `fix-switch-rumble-decode` | `dadac18999982babbb876cb090464c8d094268b3` | no | safijari/openpuck fix-switch-rumble-decode |
| `fix/buzz-link-stability` | `ecdd8fa48b0d7d3ffe1aa10e0e386bafc27a0fd8` | no | safijari/openpuck fix/buzz-link-stability |
| `fix/lizard-multi-controller` | `af18866d3b49dc1d520603ca4722b49416dccc46` | no | safijari/openpuck fix/lizard-multi-controller |
| `formatter` | `8a8903377d95143407375405315c78bbbf6dd1e8` | no | safijari/openpuck formatter |
| `full-wipe-mode` | `c6d256cac019c60775e11a65d02e62d0d0aa1387` | no | safijari/openpuck full-wipe-mode |
| `initial_commit` | `ca41253ea985ce594301c5fc5a86d30cd9c2f7e4` | yes | bmmund |
| `july-1-beta-update-compat` | `49942765bed02a29f1bb22e0dc0fbd0ece424f01` | no | safijari/openpuck july-1-beta-update-compat |
| `led-poweroff-battery` | `dafcb50fa109cba8e21762d793f19edb672a9df7` | no | safijari/openpuck led-poweroff-battery |
| `lizard-maps-qam-maps-gyro-fix` | `9fe0fe8e13c52c6cb6507bd0c0bb607d64e14cf7` | no | safijari/openpuck lizard-maps-qam-maps-gyro-fix |
| `low-signal-polling` | `f88e17377580e1e3879ad4e7934e26815db87cca` | no | safijari/openpuck low-signal-polling |
| `mode-announce` | `6bf37f58d9317c706dda0af6b8b5f3c68722c831` | no | safijari/openpuck mode-announce |
| `modern-standby-wake-fix` | `4e46da441c3e1c3027ed5c653f26c676f7c62d11` | no | safijari/openpuck modern-standby-wake-fix |
| `more-buzz-and-quit` | `7faf817d3b188162b7ff900fb0e75c2657de318d` | no | safijari/openpuck more-buzz-and-quit |
| `more-closely-match-real-puck-comms` | `8c930d360232fb522cf7a7701251039ce5e1190e` | no | safijari/openpuck more-closely-match-real-puck-comms |
| `multiple-controllers` | `184a5796dfac3949c3939f88c4bd28e1e6b0178f` | no | safijari/openpuck multiple-controllers |
| `new-controllers` | `0310fbb3553a6daa42086fb08bca15d517f71d43` | yes | bmmund |
| `picopuck` | `47cfa90f073f58cf600f1039556ac30905ace4fe` | no | safijari/openpuck picopuck |
| `pr-247-fixes` | `8f99dc10540c78b02f67c49cb448f9ffe44a29bb` | no | safijari/openpuck pr-247-fixes |
| `ps3` | `b19d65c64d79e5da92b22973bc3116cd02949331` | no | safijari/openpuck ps3 |
| `ps5-auth-adapter` | `13fa363fc6e8d94ea2996d50e6430783e7ab66da` | no | safijari/openpuck ps5-auth-adapter |
| `ps5-latency-dfu-chord` | `821733324afafc4651d6260d0135d009e4076350` | no | safijari/openpuck ps5-latency-dfu-chord |
| `ps5-ps4-fixes` | `d8194f436543495a2d4f4da11d8fa962b98a4348` | no | safijari/openpuck ps5-ps4-fixes |
| `rearchitecture` | `290a39e16d643842af85028b8d6c987866102e26` | yes | bmmund |
| `reconnect-issue-regression-fix` | `8d33d539df6ea1449d8ceed53d06a5d0edaef615` | no | safijari/openpuck reconnect-issue-regression-fix |
| `rumble` | `3bde06c8ae3e6075d4cf71573d63d6cac3b6e7f6` | no | safijari/openpuck rumble |
| `rumble-scale` | `d30e2f2b029829cd7675d9a060ef6aa75a11400d` | no | safijari/openpuck rumble-scale |
| `separate-configs-haptics-toggle-etc` | `92bfb0ea79e24a8bc83e7ffbc85a709bad95ebc2` | no | safijari/openpuck separate-configs-haptics-toggle-etc |
| `stability-fix` | `d2afc7cd238c9f02f9bb3a02aff21a64c38ffbb9` | no | safijari/openpuck ps3 |
| `stability-fix-refactor` | `3dc5d9599804edfc2defd49fa07e7645094c5490` | no | safijari/openpuck stability-fix-refactor |
| `steam-battery-fix` | `afd4a9f88c92edee57a6b12906d81798eee67d48` | no | safijari/openpuck steam-battery-fix |
| `steam-y-shutdown-global` | `9a81426719b58a069e87493439a1d617d3a09e32` | no | safijari/openpuck steam-y-shutdown-global |
| `stuck-haptics-another-attempt` | `1c29ea1584cf8aed2c5d2a1efe1fe7a92b7ee109` | no | safijari/openpuck stuck-haptics-another-attempt |
| `switch-2-mouse-mode` | `95754f26435c58c3d56ea19a75210f21a75ccff1` | no | safijari/openpuck switch-2-mouse-mode |
| `switch-gyro-config` | `da8cd66fec11b557c6c8b0afdb214138a5126c04` | no | safijari/openpuck switch-gyro-config |
| `switch-pro-mode-real-console` | `242623f8643f073fe62687fabedecac8901c92d6` | no | safijari/openpuck switch-pro-mode-real-console |
| `switch2pro` | `4feca1857d4f648e6d70588dd0c236d4c603324c` | no | safijari/openpuck switch2pro |
| `update-sniffer` | `5030bed49324c5171d15b0681e820a558a24b4e6` | no | safijari/openpuck update-sniffer |
| `updated-docs` | `3ebd117c9ca4af8caf552de7ff97ca63beeeea5d` | no | safijari/openpuck updated-docs |
| `weird-haptics-fix` | `9bc30ee6292fca4d4ea9f384173bdbcea1288e5a` | yes | bmmund |
| `xbox_gip_dualsense_architecture` | `c08275032c157c4609ece9852a0acf456b6565d6` | yes | `main` of this repository |
| `zephyr-migration` | `1ff22ec6de4d3ee026abccc2e203499e0cb2eaa1` | no | safijari/openpuck zephyr-migration |

### Local only (the maintainer's clone)

All of these were merged into `main`. Their clean worktrees under `.vibe/worktrees` and `.gemini/antigravity`
were removed with them.

| branch | sha | in main | worktree removed |
|---|---|---|---|
| `feat/caden-paddles` | `6b86689b5113e008c5ba44c5824a65300d319a7e` | yes | yes |
| `feat/hitch-external-move` | `c5c668f827f71192674b2c1b0eb89e049d725a18` | yes | yes |
| `feat/koutasora-binds` | `ae0935f8393b780fb3a997ddb20c7bd784998c72` | yes | yes |
| `feat/mode-table` | `fbba213a8d99ad2761e2dcebfd80ce1fce2d7b3c` | yes | yes |
| `feat/mode13-ps5auth` | `d2a86edfd3c58c25d8bb5b9ca2cfdeef86593188` | yes | yes |
| `feat/mode14-joycon2` | `524c33eb156a5171c1bf8aa7862280a38c4bb942` | yes | yes |
| `feat/mode15-xbox360` | `a11dde69292499c281bcce1e480e958cac97360b` | yes | yes |
| `feat/rf-hitch` | `859cd7cdf7edc551b54f509946f132eb55e827d3` | yes | - |
| `feat/silevence-gyro` | `53fb165675a79f0e49bca5df324d3faf22fbe898` | yes | yes |
| `feat/webusb-v31` | `4222ed2531739c709ac2b59d879e6f6359ae7a42` | yes | yes |
| `integration` | `64cfaed383306cf09c32aa95f8d43306abcb1a94` | yes | - |
| `vibe/mode-table-consolidation` | `301552084ef40929754b990e68595db07bc7f1c6` | yes | - |
| `vibe/port-caden-paddle-profile` | `fa0cdfd011e2f9094b2fdd72a13f817c7d6acc3f` | yes | - |
| `vibe/port-joycon2-ble-mode` | `53c3bfe3e9875e2b034fdc4a383e21662ceeccc9` | yes | - |
| `vibe/port-koutasora-binds-engine` | `fa0cdfd011e2f9094b2fdd72a13f817c7d6acc3f` | yes | - |
| `vibe/port-mode15-xbox360` | `53c3bfe3e9875e2b034fdc4a383e21662ceeccc9` | yes | - |
| `vibe/port-ps5-auth-mode` | `53c3bfe3e9875e2b034fdc4a383e21662ceeccc9` | yes | - |
| `vibe/rf-hitch-policy-port` | `301552084ef40929754b990e68595db07bc7f1c6` | yes | - |
| `vibe/silevence-gyro-port` | `301552084ef40929754b990e68595db07bc7f1c6` | yes | - |
| `vibe/you-are-agent-v31` | `a189143dec46b973e54ad881f5dcdaaf0a62526c` | yes | - |
| `xbox_gip_dualsense_architecture` | `c08275032c157c4609ece9852a0acf456b6565d6` | yes | yes |

Kept locally: `controller_mainline_variants_architecture` (`512a406e4749`, not merged) and `neo/xi-leadslots-failed`
(`e0515321360b`, not merged).
