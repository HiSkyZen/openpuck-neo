# 기능별 채택 매트릭스 (Phase 0 — FEATURE_MATRIX.md)

- 기준일: 2026-12-01 (KST)
- 근거: 5개 영역 감사 보고서 (`docs/audit/{rf-usb,haptics,joycon2-ble,mapping-config,ui-boards-misc}.md`), 라이브 인벤토리(SOURCES.md), 베이스라인 빌드(BASELINE.md)
- 분류: `adopt` / `partial-port` / `already-upstream` / `duplicate` / `defer` / `reject`
- 우선순위는 계획서 마일스톤(M1: Steam PCM relay → M2: DualSense Audio/HD Rumble → M3: Joy-Con 2 → M4: 매핑/보드) 기준

## 1. 햅틱 (M1/M2 — 감사 B)

| 기능 | 소스 (고정 SHA) | 결정 | 비고 |
|---|---|---|---|
| Steam 0x88 PCM full-rate relay + backlog 2nd flush | ripps/main `ea8cf8bd` | **adopt** | M1 핵심. 8kHz/258fps > 250Hz poll을 backlog로 커버 |
| DualSense 4ch USB Audio (UAC1) | ripps/main | **adopt** | M2 핵심. mode_ps5_audio.cpp |
| Switch Pro HD Rumble + grip limiter + onset phase | ripps/main | **adopt** | ripps 햅틱 브랜치 10개 전부 main 반영 확인 |
| ripps 햅틱 스택 전체 (haptics.cpp 1902줄) | ripps/main | **adopt** | 단일 햅틱 엔진의 기준 구현 |
| PR #238 (ripps818의 upstream PR) `3e2e07e` | — | **duplicate** | ripps/main이 진화형 상위집합 (PR-only 심볼 0개, cherry 27+/2-) |
| PR #346 (danielarlt) `49511cf` | — | **partial-port** | 구조적 결함: 단일 flush로 8kHz에서 underrun. 반영분 = PROTOCOL.md의 0x88=PCM 표 정정만 |
| PR #303 (Codex) `6fdd6eb` | — | **duplicate/reject**(햅틱) | ripps 구버전의 열등한 복제. 트랙패드 D-pad/프로필 부분은 매핑(4장) 참조 |
| 정지/제어 명령이 PCM ring(32) oldest-evict에 밀리는 문제 | — | **실기 검증 필수** | 10분 8kHz 스트림 + stop 응답 시험 (미검증) |
| usbd 태스크(800B 스택) 내 오디오 처리 | — | **실기 검증 필수** | 회귀 시 RR_LOCKUP급 hang 가능. xTaskCreate wrap으로 스택 증설된 상태 재확인 |

## 2. RF/USB 전송 (Core/Phase 1 — 감사 A)

| 기능 | 소스 | 결정 | 비고 |
|---|---|---|---|
| Hitch-aware 채널 이동 + 연결 품질 지표 + 호스트 시뮬레이터 | PR #332 `5d0d3b2` | **adopt** (펌웨어만) | #273 위에 얹는 보완 관계. BLE 무충돌(coex가 rfLinkTask 스킵) |
| PR #267 잔여: rf_timing, feature generation 트랜잭션, 0x9F 중복 relay 수정, WDT feed, wake nudge, puck_hid_driver | PR #267 `8579087` | **partial-port** | wake_hid/steam_commands/채널복구는 #273으로 already-upstream. 햅틱 1624줄은 ripps와 중복 → 기각 |
| PR #316 (copilot) `385142d` | — | **duplicate** | ripps `b8e4f2a`(main 반영)와 동일 1줄 |
| PR #347 `8217333` (mode 13 스톨 수정 + hold-to-bootloader) | — | **defer** (mode 13은 experimental) | chord가 back4 모드전환 전역 억제 부수효과 |
| ripps/auto-channel `64a2001` | — | **reject as-is** | radio.cpp 잡음측정 헬퍼만 salvage |
| ripps fix/* 3종 | `5fa2ea1`(startup 채널 cfg), `b8e4f2a`(conn-spam) / `76e24f2`(wake-mouse) | 전자 2개 **already-in-ripps** / 후자 **reject** | `76e24f2`는 Windows 회귀(issue #31)로 ripps `e7fb3d5`에서 revert됨 |
| crazynoob458 rf_link `3f07eb6` | — | **duplicate** | #267 포함 + 스타일 전용 커밋 |
| 채널 복구 이중 구현 수렴 | ripps `1db59dd`/`8326070`/`a752b06` vs upstream #273 `d2f7581` | **Phase 1 최우선 과제** | 단일 채널 정책 필수. TIMER3/PPI 13-16 단일 소유권 확인 |

## 3. Joy-Con 2 BLE (M3 — 감사 C)

| 기능 | 소스 | 결정 | 비고 |
|---|---|---|---|
| Joy-Con 2 L/R BLE 에뮬레이션 + 광마우스 + BLE/ESB 공존 | PR #343 `c341e20` | **adopt** (독립 모드) | mode 14, upstream tip 위 0-behind/2-ahead. ripps 중복 0건 |
| libjoycon2 v0.1.0 vendor | `aef70cb` (MIT) | **adopt** | LICENSE+NOTICE 유지, 17파일 무수정 vendor 확인 |
| Joy-Con 2 ↔ SC2 진동(HD Rumble 역전송) | — | **미지원 명시** | 라이브러리는 rumble 수신·파싱까지만 (`dispatch_rumble`), `on_rumble` 미등록 |
| NFC | — | **미지원** | 코드 전무 |
| RF 디코딩 공용화 | jc2_esb_coex.cpp `decode_esb_reply()` | **partial-port** (후순위) | 릴레이 인코딩은 이미 공용(`hapticPopRelayPayload`). report-body 디코딩만 추후 공용화. 라디오 프리미티브·스케줄은 분리 유지 |
| 본딩 저장 중 LittleFS erase(최대 85ms) → supervision 끊김 | `save_bond_fs` | **실기 전 수정 권고** | 연결 중 erase 회피 계약 위반. 수정 후 재검증 |
| priority-0 RADIO/TIMER0 ISR + WDT 강등(2) + RAM VTOR | mode 14 | **실기 검증 필수** | watchdog 복구 약화, fw-update 인터락 부재 |
| #343 호스트 테스트(tests/joycon2/, test-joycon2.py) | — | **adopt** (CI 투입) | PR은 workflow 미변경 — CI 연결은 우리가 추가 |
| upstream/ble-test `5681908` | — | **defer** (참고) | SoftDevice central 방향(ci≥7.5ms), Joy-Con 2 5ms 불가. fw-update 인터락 패턴만 참고 |
| crazynoob458 "Switch 2" `3f07eb6` | — | **defer** (M4 partial-port 후보) | USB Switch 2 Pro(057E:2069) 에뮬레이션 — #343의 보완재. `MODE_SW_PRO2 13`은 MODE_PS5_AUTH 13과 충돌 → 15로 재번호화 |

## 4. 매핑/프로필/설정 (M4 — 감사 D)

| 기능 | 소스 | 결정 | 비고 |
|---|---|---|---|
| 단일 remap/btnmap 엔진 + 3프로필 + Lizard 프로필 + 원자적 저장 | ripps/main | **adopt** (엔진 기준) | 테스트 다수 포함 |
| 온컨트롤러 paddle-assign 학습 모드 | PR #333 `0c5db05` / caden | **partial-port** | pad D-pad·layout flip은 ripps `PS_DPAD_CLICK`/`btnmapToggleNintendo`와 중복. release-first 결함 수정 동반 |
| PR #309 `698d91b` | — | **reject** (duplicate) | #333 head `0c5db05`의 직계 부모 |
| 매크로/키보드·마우스 액션, kbm_fw/host_detect, pressure, CHORD_NONE | Koutasora/main `b7f0de7` | **partial-port** | **최신 upstream tip 베이스**(merge-base=`512a406`) — 포팅 용이. sounds는 defer |
| Lizard 자이로 grip gate + 버튼 감쇠 | silevence/main `c08b365` | **adopt** (partial-port) | #270/#314와 보완적(중복 아님) |
| QAM 리맵 (upstream bugfixes-mid-june-2026) | — | **already-upstream** | #38 `c9c1435`로 main 반영 |
| back4 홀드 중 패들 release-first | Koutasora parking 패턴 | **adopt** (통합 엔진에 이식) | caden #333 결함의 해법 |

## 5. UI/보드/배포 (Phase 4/5 — 감사 E)

| 기능 | 소스 | 결정 | 비고 |
|---|---|---|---|
| 단일 WebUSB 패널 (18 ES 모듈 + 번들 게이트) | ripps `panel/` + `tools/build_panel.py` | **adopt** (단일 UI) | blob v30 기준 |
| Nightly/Pages 2채널 배포 CI | ripps CI | **adopt** | 계획서 Phase 5와 일치 |
| 섹션별 reset-to-defaults | PR #245 `714d3e4` | **adopt** | ripps `resetTypeDefaults`와 병합 |
| ES modules / 탭 레이아웃 | PR #257 `de88a59` / #336 `c5ba7ae` | **duplicate** | ripps `refactor/panel-es-modules`, `nav.js`가 상위 |
| Svelte+Skeleton 대시보드 | PR #260 `c14e4a7` (99파일) | **reject** | "단일 UI" 정책 위배. PWA·legacy UX 아이디어만 partial 참고 |
| Nordic PCA10059 동글 | PR #310 `76833c4` | **adopt** (보드 최우선) | Open DFU 유지 + InternalFS shadow, 비가역 변경 없음 |
| Seeed XIAO nRF52840 | PR #219 `42af0ca` | **partial-port** | 벤더 플랫폼·CI 채택, **blob p[195] 재조정 필수** |
| XIAO RGB LED | PR #236 `2c44f1b` | **duplicate** | #219가 상위 구현 |
| Makerdiary MDK 동글 | PR #268 `0d1b378` | **defer** | 커스텀 부트로더 직접 빌드 = 비가역 플래시 변경 |
| Makerdiary ConnectKit nosd | PR #217 `9c79f53` | **defer** | 전역 `-include nosd.h` 전 보드 회귀 위험 |
| MODE_WAKE (Lenovo Alt+P wake) | PR #235 `7e703b5` | **partial-port(재번호) 또는 defer** | MODE_WAKE 10 = upstream MODE_XBOX_OG 10 충돌 |
| 상태 LED 설정 | PR #290 `1c92d03` | **defer** | blob v22 충돌 + 기본 LED 동작 변경 |
| ReversePuck (#325/#326/#327) | `c8db85b` 외 | **defer** (Phase 6) | 단, `ctrl_link.cpp` framing 버그(rfrx[6]→[7]) 수정만 partial-port |
| OpenPuck-Flasher GUI (Python) | StonedModder `5028c691` | **partial-port** (도구) | Windows-centric(pywinusb), requirements 정리 후 별도 도구로 |

## 6. upstream 누락 9커밋의 ripps 베이스 포팅 목록 (Phase 1)

**2026-12-01 실측 갱신**: 내용 존재 선검사(심볼/주석 대조) 결과, patch-id "MISSING"의 9커밋 중 5개는 이미 ripps에 존재(문맥 차이로 patch-id만 상이). 실제 작업은 #314(완료)·#273·#342·#296(방식 변경)으로 축소됐다 — ADR 근거 5(비용 비대칭)는 실측으로 강화됨.

| upstream 커밋 | 내용 | 판정 | 실측 결과 (2026-12-01) |
|---|---|---|---|
| `512a406` #342 | mode 13 PS5 auth | **보류 — 모드 통합 단계** | ripps MODE_MAX=12로 미포함 확인. #342(13) + #343(14) + Xbox360(15) + MODE_WAKE 재번호를 하나의 모드 체계 정비로 수행 |
| `d2f7581` #273 | RF recovery reconcile | **기각 — 동일 계보, delta 없음 (0001 분석 확정)** | rf_link.h·rf_journal_layout.h가 ripps `1db59dd`와 바이트 동일, rf_link.cpp 4347줄 중 42줄(비복구 기능)만 차이. ripps (B)가 상위집합(마스크/format 4/저널 클리어/패널/테스트). #273 전체 포팅 = 10파일 106헝크 비용 + (B) 고유기능 퇴행. 대신 **#332만 (B) 위 리베이스** (적응 4종: 4헝크 재배치, op 0x43/0x44·프레임 0xBB·p[258] 재할당, 마스크 정책 존중) — docs/analysis/0001 |
| `165c62d` #313 | fading-slot full poll | **SKIP — 이미 존재** | ripps rf_link.cpp 558행(`g_slotPoweredOff`), 4386-4388행 주석까지 동일 |
| `1585b75` #311 | clone pairings | **SKIP — 이미 존재** | webusb_config.cpp 456 + panel/backup.js의 clone 페어링 UI |
| `99c874e` #308 | raw IMU 전 모드 일반화 | **SKIP — 이미 존재** | haptics.cpp 1558-1577 `imuForceRaw`/`modeWantsImu` + 1855 주기 재전송 블록, #308과 동일 |
| `9f67d7f` #314 | lizard dropped reports + pure lizard pad haptics | **포팅 완료 `b1d9f52`** | 절반만 결여였음: mode_lizard.cpp(usbTxHid 큐잉)는 이미 존재, haptics.cpp(pureLizard wantAuto 강제)만 병합. ripps CLICK 모드 예외 보존(`wantAuto = ON \|\| (pureLizard && != CLICK)`) — pure lizard+CLICK 실기 확인 필요 |
| `0020aa6` #270 | lizard 매핑 확장(양 패드+양 스틱→마우스) | **SKIP — 이미 존재(진화형)** | mode_lizard.cpp `lpadMouse/rpadMouse/lstickMouse/rstickMouse/lpadScroll` |
| `37444c2` #296 | Xbox360 콘솔 지원 | **방식 변경 — 신규 모드로 이관** | upstream이 ripps의 MODE_XBOX(PC 멀티 XInput)를 콘솔용 단일 패드(xinput_auth + XiState)로 **재작성** — 같은 모드 번호의 상이한 제품. ripps PC XInput 보존 + `MODE_XBOX360=15` 신규 모드로 포팅(모드 통합 단계). tests/xinput·tools/check-xinput-usb.py도 이관 |
| `ebeccd5` #295 | DualSense identity/framing | **SKIP — 이미 존재(진화형)** | mode_ps5.cpp 68행 `PS5_FIRMWARE_INFO` 부분 read 지원까지 진화형 존재 (E3) |

각 포팅 후 `make build` + 기존 host 테스트 통과를 게이트로 한다. (실측 게이트: make build + 논리 테스트 14/16 — BASELINE.md §5)
