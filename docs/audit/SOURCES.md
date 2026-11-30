# 소스 인벤토리 (Phase 0 — SOURCES.md)

- 프로젝트: OpenPuck-Neo (계획서 명칭 OpenPuck Ultimate)
- 기준일: 2026-12-01 (KST) / 2026-11-30 17:22 UTC fetch
- 수집 방법: `git clone` 후 리모트 7개 fetch, PR head refs `refs/audit/pr/<N>` 확보, GitHub REST API로 PR 상태·포크 목록 확인, 활성 포크 19개 main 브랜치 스캔
- 계획서 원문: `docs/plan/INTEGRATION_PLAN.md` (스냅샷 2026-11-27)
- 기계 판 고정 파일: `sources.lock.json`

## 1. 라이선스

| 소스 | 라이선스 | 비고 |
|---|---|---|
| safijari/openpuck 및 모든 포크 | AGPL-3.0 | 통합 펌웨어 전체에 AGPL-3.0 적용. 각 기여자 저작권 고지 유지 필요 |
| bmmund/libjoycon2 | MIT | AGPL-3.0 프로젝트에 vendor 가능. 저작권/라이선스 고지 파일 유지 필요 |

## 2. 기준 ref (고정 SHA)

| ref | SHA | 마지막 커밋 | upstream 대비 (up-only / fork-only) | diff 파일 수 | 비고 |
|---|---|---|---|---|---|
| `upstream/main` | `512a406e4749ee31b8887f57ad2f9160d89e9e80` | 2026-11-20 | — | — | 공식. 베이스 후보 A |
| `ripps/main` | `ea8cf8bd0958019ebcbdd16d02e0d4d95217af8d` | 2026-11-13 | 9 / 239 | 168 | 베이스 후보 B. `panel/` 신규, 햅틱 스택 대규모 |
| `bmmund/main` | `512a406e...` (= upstream) | 2026-11-20 | 0 / 0 | 0 | **upstream 미러** — 감사 불필요 |
| `bmmund/feat/joycon2-ble` | `c341e20deaef8fd77a6d85d9a315c2e0fe9c78aa` | 2026-11-21 | 0 / 2 | 38 | PR #343 head. Joy-Con 2 전체 |
| `caden/main` | `7c46c70a725600434dd7962bdc695471ed82c0db` | 2026-11-09 | 1 / 10 | 25 | paddle profiles 등 (PR #309/#333 계보) |
| `koutasora/main` | `b7f0de71ba81b21863b22dccb5dd251f88fc87f8` | 2026-11-23 | 0 / 136 | 67 | **merge-base = upstream tip `512a406` — 최신 베이스 위의 136커밋 분기** (감사 D 정정: 오래된 베이스 아님) |
| `silevence/main` | `c08b365f8831a4a70d9c89a29bc3b7299822ac78` | 2026-11-17 | 1 / 10 | 10 | Lizard 자이로/입력 감쇠 |
| `libjoycon2/main` | `aef70cb3a4ff42c65b887a62afebdc56895eeea9` | 2026-11-21 | (별개 저장소) | — | C99, v0.1.0, PR #343이 third_party로 vendor |
| `auditforks/StonedModder` | `5028c691df26a1dc5b7d4ebe0588d936cb33ad01` | 2026-11-26 | 92 / 2 | 453 | 계획서 밖 발견. `OpenPuck-Flasher/` Python GUI 포함. 베이스가 오래됨 |
| `auditforks/crazynoob458` | `3f07eb6f19a1a4240e3d9795a529a39c03c09488` | 2026-10-17 | 1 / 54 | 44 | 계획서 밖 발견. **Switch 2 대체 구현**(haptics, motion/calibration, grip pin) |

upstream WIP 브랜치: `ble-test` (2026-07-05), `HID-and-Sinput` (2026-08-21), `controller-emu` (2026-06-24), `bugfixes-mid-june-2026` (2026-06-14, QAM remapping).

## 3. PR 상태 (2026-11-30 기준, 전부 `state=open`, 병합 없음)

| PR | 제목 (실제) | 작성자 | 커밋 | 파일 | head SHA |
|---|---|---|---|---|---|
| #217 | Enable MakerDiary ConnectKit (and possibly other nosd boards) | Cameron Mehl | 5 | 11 | `9c79f53` |
| #219 | Support for XIAO nrf52840 Board | N1GHT | 10 | 21 | `42af0ca` |
| #235 | Add MODE_WAKE: smart-power-on wake personality (Lenovo Alt+P) | Noah Saffer | 7 | 15 | `7e703b5` |
| #236 | RGB mode LED display for XIAO nrf52840 | KabanFriends | 1 | 7 | `2c44f1b` |
| #238 | feat: DualSense audio haptics, Switch Pro HD rumble and full-rate PCM haptics | ripps818 | 29 | 32 | `3e2e07e` |
| #245 | Add per-section reset-to-defaults buttons in WebUSB panel | Jari | 2 | 1 | `714d3e4` |
| #257 | Split panel into ES modules | Nebez Kassem | 1 | 16 | `de88a59` |
| #260 | Redesign the web panel as a Svelte + Skeleton dashboard | Adam Post | 23 | 99 | `c14e4a7` |
| #267 | Improvements to Steam puck runtime, reliability and transport | ixelyth | 1 | 17 | `8579087` |
| #268 | Add Makerdiary MDK USB Dongle support | Edgar | 1 | 15 | `0d1b378` |
| #290 | feat: configurable status LEDs (modes & roles) with Web UI controls | ripps818 | 4 | 10 | `1c92d03` |
| #303 | Add optional Switch Pro profiles, trackpad D-pad and HD Rumble Emulation | Codex | 1 | 31 | `6fdd6eb` |
| #309 | Add on-controller paddle profiles and paddle-assign mode | Claude | 1 | 13 | `698d91b` |
| #310 | Add support for the Nordic nRF52840 Dongle (PCA10059) | tmwebste | 1 | 6 | `76833c4` |
| #316 | Prevent repeated Steam connection reports | copilot-swe-agent[bot] | 2 | 1 | `385142d` |
| #325 | ReversePuck firmware: show as a Steam Controller through a puck | MisterAnderson91 | 2 | 4 | `c8db85b` |
| #326 | ReversePuck: pairing commands to read, write and erase each slot over USB | MisterAnderson91 | 1 | 2 | `7c1572c` |
| #327 | ReversePuck Deck app | MisterAnderson91 | 2 | 12 | `0ad3c45` |
| #332 | Stutter-aware channel moves and a connection-quality readout | Claude | 1 | 11 | `5d0d3b2` |
| #333 | Trackpad-as-D-pad mapping and a controller layout-flip gesture | Claude | 2 | 15 | `0c5db05` |
| #336 | Add optional tabbed layout to the panel | Nebez Kassem | 1 | 1 | `c5ba7ae` |
| #343 | Add mode 14: Nintendo Switch 2 Joy-Con 2 BLE & optical mouse | Braden Mund | 2 | 38 | `c341e20` |
| #346 | Relay 63-byte 0x88 grip PCM haptic OUTPUT reports over RF | danielarlt | 1 | 3 | `49511cf` |
| #347 | Mode 13: fix input stalls and latency; add hold-to-bootloader chord | Jari | 3 | 5 | `8217333` |

## 4. 계획서(2026-11-27) 대비 라이브 검증 결과 — 정정 사항

1. **계획서 수치 재확인**: ripps818 `main` up-only 9 / fork-only 239 / 168 파일 — 계획서 스냅샷과 동일. bmmund `feat/joycon2-ble` 2커밋/38파일, caden 10커밋/25파일도 동일.
2. **bmmund/main은 upstream 미러**. 계획서 표의 "2 ahead / 0 behind"는 실제로는 feat 브랜치 기준. Joy-Con 2 작업은 전부 `feat/joycon2-ble`에 있음.
3. **계획서에 없는 open PR 4개**: #217(MakerDiary ConnectKit), #235(MODE_WAKE), #236(XIAO RGB LED), #336(패널 탭 레이아웃) — 감사 배정함.
4. **#347 실제 내용**: "Mode 13: fix input stalls and latency; add hold-to-bootloader chord". 계획서의 "PS5 인증 모드 개선 후보" 요약과 달리 **mode 13(PS5 auth)의 입력 스톨/지연 수정 + hold-to-bootloader** 이며 core 품질에 직결됨.
5. **계획서에 없는 유의미 포크 2개**: StonedModder(2026-11-26 활동, OpenPuck-Flasher GUI 도구 + fw changes, 베이스 92-behind), crazynoob458(Switch 2 지원/haptics/motion/calibration/grip pin, fork-only 54커밋 — bmmund #343과 경쟁하는 Switch 2 구현).
6. **upstream은 계획서 작성 이후에도 활발**: 최근 병합 PR에 RF recovery(#273), DualSense framing fix(#295), Xbox360(#296), raw IMU gyro(#308), clone pairings(#311), fading-slot poll fix(#313), Lizard 보수(#314, #270), mode 13 PS5 auth(#342) 포함. **열린 PR(#267, #332 등)이 이미 병합된 upstream 기능과 부분 중복일 수 있음** — 감사 시 `already-upstream` 분류 필수.
7. **다수 PR이 AI 도구 작성**: #303(Codex), #309/#332/#333(Claude), #316(copilot-swe-agent). PR 설명 신뢰 금지, 실제 diff 검증 필수.
8. **ripps818은 upstream에도 직접 기여**: upstream log에 ripps 계열 기능(#311, #313 등)이 병합됨. `ripps/port/upstream-oct13` 브랜치로 포크 쪽 동기화도 수행. ripps/main은 9-behind로 거의 최신.
9. 나머지 활성 포크 19개 스캔 결과 대부분 upstream 미러(0 fork-only) — `sources.lock.json` 참조.

## 5. 저장소 구조 및 빌드 체계 (upstream 기준)

- 펌웨어: `OpenPuck/` (`.ino` + `mode_*.cpp` 구조, `rf_link.cpp`, `haptics.cpp`, `puck_hid`는 `OpenPuck.ino`/`controllers.cpp` 내부로 추정 — 감사로 확정). `docs/PROTOCOL.md`, `docs/BUILD_AND_DEPLOY.md` 존재.
- 보조 도구: `ReversePuck/`, `ReversePuckFirmware/`, `pairtui/`, `puck_sniffer/`, `tools/`, `tests/`.
- CI: `.github/workflows/{build,format,release}.yml` — 모든 PR head를 빌드하고 UF2 아티팩트 생성.
- 빌드: `make build` (arduino-cli, FQBN `adafruit:nrf52:feather52840`, TinyUSB 오버라이드 `CFG_TUD_HID=6` 등이 Makefile에 내장). 무하드웨어 컴파일 검증 가능.
- 스타일: Linux kernel style, clang-format 18 고정, `make check`가 CI 게이트.

## 6. 감사 배정

| 워커 | 보고서 | 범위 |
|---|---|---|
| A | `docs/audit/rf-usb.md` | PR #267, #332, #316, #347, 포크 RF/USB 커밋, jc2 RF 디코딩 중복 |
| B | `docs/audit/haptics.md` | ripps 햅틱 스택, PR #238, #346, #303, PCM 큐 설계 |
| C | `docs/audit/joycon2-ble.md` | PR #343, libjoycon2, BLE/ESB 공존, crazynoob458 Switch 2 |
| D | `docs/audit/mapping-config.md` | PR #309, #333, Koutasora, silevence, config/storage 스키마 |
| E | `docs/audit/ui-boards-misc.md` | WebUI PR #257/#260/#336/#245, 보드 PR #219/#217/#268/#310/#236, #290, #235, ReversePuck #325-327, StonedModder Flasher |

## 7. 수집 한계 (미검증 항목)

- GitHub API 비인증 호출 — 일시적 rate limit 시 일부 메타데이터 누락 가능 (PR page 3 확보 실패, #200 이전 구 PR 상태는 미수집).
- 실기 하드웨어 없음 — 모든 동작 검증은 미검증. 감사 후 사용자 검증 절차 제공 예정.
- pulls 3페이지(구 PR) 미확보 — 계획서 대상 PR은 전부 page 1-2에서 확보했으므로 영향 없음.

## 8. 감사 중 정정 (워커 피드백 반영)

- Koutasora/main: 0 up-only는 "오래된 베이스"가 아니라 **upstream 최신 커밋 전체를 포함**한다는 뜻 (merge-base = `512a406` = upstream tip). 136 fork-only 커밋은 최신 main 위의 작업이다. — 감사 D 확인
