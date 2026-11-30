# RF/USB 전송 계층 감사 보고서 (Phase 0)

- 작성자 워커: A (RF/USB 전송 계층)
- 기준일: 2026-12-01 (KST). 모든 ref/SHA는 `docs/audit/SOURCES.md` 고정 기준.
- 범위: PR #267, #332, #316, #347; ripps/main 누락 upstream 커밋 및 fix/*·auto-channel 브랜치; caden/connection-quality; crazynoob458의 rf_link; bmmund/feat/joycon2-ble의 `jc2_esb_coex.cpp` RF 디코딩 중복; `OpenPuck.ino`/`controllers.cpp` 연결 라이프사이클 포크 간 차이.
- 방법: 읽기 전용 git(log/diff/show/grep/cherry/patch-id/merge-base)만 사용. PR 제목·AI 생성 설명은 맹신하지 않고 diff와 실제 코드를 직접 대조. 하드웨어 실기 없이 모든 동작 검증은 **미검증**.
- 제약: 본 문서는 `docs/audit/rf-usb.md` 하나만 생성. 펌웨어 코드는 전혀 수정하지 않음.

---

## 1. PR #267 — "Steam puck runtime, reliability and transport" (ixelyth)

- **Source**: `refs/audit/pr/267` = `8579087` (1커밋, 17파일, +2675/-282). base = `f963e39` (구 upstream). 동일 커밋이 `auditforks/crazynoob458` 이력에도 포함됨(ancestor 확인).
- **Feature (실제 코드)**:
  - `OpenPuck/rf_timing.{h,cpp}` (신규 200줄): PPI 채널 13-16 + TIMER3(16 MHz)로 RADIO EVENTS_READY/ADDRESS/PAYLOAD/END를 캡처해 feature transaction 응답 윈도우를 하드웨어 바운드로 제한. `rfConnTx()`에 `rfTimingArm()/rfTimingCaptureDecision()/rfTimingBeginCompletionGuard()/rfTimingFinish()` 훅. TIMER3/PPI 점유 시 `g_rfTimingConflict`로 일반 RX 윈도우 fallback.
  - feature-01 트랜잭션 정합성: `bonds.h` Slot에 `pendingQuerySelector/DeadlineMs/Failed`, `queryResponseReady/Cmd/Selector/Generation`, `queryHostGeneration/pendingQueryGeneration/queryConsumedGeneration`, `shutdownStatusOwnerMs` 추가; `rf_link.cpp` type-2(트랜잭션 status)/type-4(응답) 수용 조건에 cmd+selector+generation 매칭과 PRIMASK 보호; `puck_hid.cpp` handleSet/handleGet에 generation 발급·소비.
  - `rf_link.cpp` poll: `pcmAnyActive()` 시 `PCM_ACTIVE_CYCLE_US`(3875 us)로 폴 사이클 단축; feature query는 standalone RF 턴 강제, PCM 스트림 중 relay 유예(`deferRelayForPcm`); `connCooldownDone()` 헬퍼 (기존 `millis()-g_connCooldown > 2500` 인라인 정리).
  - `puck_hid.cpp`: rid 0x9F(TURN_OFF_CONTROLLER) 처리 후 `return` 추가 — **기존에는 hapticSendShutdown 후 generic passthrough로 fall-through 되어 0x9F이 중복 relay됨** (upstream 코드의 "TODO: Why do we spam this?" 주석이 정확히 이 증상). OUTPUT 0x87-0x89(63바이트)를 `pcmEnqueue()`로 PCM 큐에 투입. `g_cmdCapture` 기본값 true→false, `puckCmdLogDrain()` 1루프 1레코드로 제한(snprintf를 usbd 800B 스택이 아닌 loop 컨텍스트에서).
  - `puck_hid_driver.{h,cpp}` (신규): TinyUSB class driver로 puck 모드에서 **비활성 슬롯의 FEATURE report 1을 SETUP 단계에서 거부** (빈 슬롯이 live 컨트롤러로 오인되는 것 방지). `usb_app_drivers.cpp`에 등록.
  - `OpenPuck.ino`: setup()의 "USB mount 최대 3초 대기" 루프 **제거** (RF/컨트롤러 시작을 USB 열거에 블로킹하지 않음); `feedWatchdogIfRunning()` (soft reset 후 WDT margin 복원); loop()에 `wakeHidTask()` 추가.
  - `wake_hid.{h,cpp}`: post-resume "nudge" (net-zero boot-mouse 지글, `wakeHidArmNudge()`, 5 s 만료); `controllers.cpp` `IController::wakeEvent()` 기본 구현을 nudge로.
  - `haptics.cpp` +1624줄: PCM 큐/릴레이 대대적 변경 (Worker B 영역 — 상세는 haptics.md 참조. RF 관점에서 `pcmAnyActive()/pcmRelayPending()/rfConnFlushPcm()` 인터페이스가 폴링과 결합됨).
- **Baseline delta**:
  - upstream/main에 이미 있는 것: `wake_hid.{h,cpp}` 기본형, `steam_commands.h`, 그리고 **#273 `d2f7581` "RF recovery: reconcile with current upstream main"** — PR #267와 동일 작성자(ixelyth)가 co-author로 참여한 reconcile 버전으로, rf_link.cpp +3274줄의 채널 복구/저널/링크품질 로직이 이미 반영됨. `git cherry upstream/main refs/audit/pr/267` = 전부 `+` (패치 단위 중복 없음).
  - upstream/main에 **없는** 것 (심볼 grep으로 확인): `rfTimingArm`, `connCooldownDone`, `pendingQueryGeneration`, `queryHostGeneration`, `pcmAnyActive`, `PCM_ACTIVE_CYCLE_US`, `wakeHidArmNudge`, `feedWatchdogIfRunning`, `rf_timing.*`, `puck_hid_driver.*`. upstream `OpenPuck.ino:267`은 여전히 3초 USB 대기 루프 보유, `puck_hid.cpp:336`은 0x9F 후 `return` 없음.
  - **충돌 주의**: upstream #273의 채널 저널이 TIMER3를 사용(`RF_CHANNEL_JOURNAL_TIMER3_TICKS_PER_US`) — #267의 `rf_timing`도 TIMER3/PPI 13-16을 원함. 코드상 `g_rfTimingConflict` fallback으로 공존은 되지만, 저널 기록과 정밀 타이밍 캡처는 동시에 못 쓸 수 있음.
  - ripps/main에도 위 심볼 전무 (9-behind 상태, #273 미반영). ripps는 자체 PCM 릴레이 스택(4f7616b, 4fbbd9f)을 이미 보유 — #267의 haptics 대변경과 중복.
- **Dependencies**: rf_timing은 TIMER3/PPI 13-16 (충돌 시 fallback). PCM fast-cycle는 #267 haptics의 PCM 큐 구현에 의존 (Worker B). puck_hid_driver는 TinyUSB class driver 등록 구조 변경. wake nudge는 `g_wakeHidPresent` (strict-console 모드 비활성).
- **Evidence**: `git diff 8579087^ 8579087` 전 파일, upstream/main 대상 `git grep` 심볼 대조, `git cherry -v`, `git ls-tree` (rf_timing/puck_hid_driver 부재 확인). 실기/성능 수치 없음 — 모두 미검증.
- **Risks**: (1) 단일 커밋 2675줄 — 통째 cherry-pick 불가, 기능 단위 분해 필수. (2) haptics.cpp는 ripps PCM 스택과 의미상 충돌 — Worker B와 경계 합의 필요. (3) rf_timing의 TIMER3/PPI가 #273 저널·다른 주변기와 경합. (4) setup() 3초 대기 제거는 USB-only 부팅 시 열거 타이밍 변화 야기 가능 (TinyUSB 비동기 열거 전제). (5) 0x9F `return` 추가는 relay 경로에서 0x9F이 전혀 안 가는 것은 아니고 hapticSendShutdown이 RF로 대신 보내므로 동작상 동등+중복 제거.
- **Decision**: **partial-port**. 채택 대상: 0x9F dedup `return`, `g_cmdCapture=false`+bounded drain, setup() USB 비블로킹, `feedWatchdogIfRunning`, wake nudge, puck_hid_driver, feature-transaction generation/selector 정합성, `connCooldownDone`. 보류: rf_timing (TIMER3 경합, 실기 미검증), PCM fast-cycle (haptics 의존). 기각: haptics.cpp 대변경 (ripps 스택과 중복, Worker B).
- **Acceptance**: (미검증 — 사용자 실행 필요) ① Steam에서 feature storm 중에도 GET_FEATURE(rid=1) 응답이 stale 아님 (generation 불일치 시 재시도/실패만) ② 0x9F 전송 시 컨트롤러 1회만 전원-off ③ USB 미연결 부팅 시 RF poll이 3초 지연 없이 시작 (panel/serial 카운터) ④ 빈 슬롯 FEATURE 요청 거부 후에도 live 슬롯 정상 ⑤ WDT soft-reset 후 8초 내 정상 loop heartbeat.

---

## 2. PR #332 — "Stutter-aware channel moves and a connection-quality readout" (Claude)

- **Source**: `refs/audit/pr/332` = `5d0d3b2` (1커밋, 11파일, +2020). base = `0020aa6` (upstream/main 1개 behind). `caden/connection-quality` 브랜치가 **동일 커밋 5d0d3b2** 임을 확인 (caden/main..caden/connection-quality log 대조).
- **Feature (실제 코드)**:
  - 신규 `hitch_policy.{h,cpp}` (521줄): 폴 단위 결과를 먹여 hitch(≥40 ms 입력 공백)를 계수하고, Poisson 통계적 경계(HP_Z=1.5)로 "다른 채널이 확실히 낫다"고 판단될 때만 이동. 단일 컨트롤러 접속 시에만 가동(`hitchSoleSlot`), residency 10 s, 쿨다운 30 s~최대 600 s, futile hop 백오프, weak-signal(-80 dBm) 시 이동 금지. **하드웨어-free 설계** — `tools/hitch-sim/sim.cpp` (701줄) 호스트 시뮬레이터 포함.
  - 신규 `link_stats.{h,cpp}` (314줄): 채널 이동 로그/통계. `rf_link.cpp`에 `hitchTask()`를 `rfLinkTask()`에 추가하고 폴마다 `hitchNotePoll()/linkStatsPoll()` 훅. 이동은 기존 `rfHopTo()` (중립 게이트, 실패 시 롤백되는 핸드오프) 경유.
  - `webusb_config.{h,cpp}` + `docs/index.html`: 패널 connection-quality readout (`rfHitchPolicyState()`).
- **Baseline delta**: upstream/main의 #273이 이미 **평균 전달 기반 복구**(성공률 <55% 3 윈도우 → 복구 이동, `RF_LINK_QUALITY_*`/`g_recoveryTargetChannel`)를 보유. #332는 그 위에 **체감 hitch 기반 이동**을 얹는 보완 관계 (코드 주석도 "average-delivery recovery stays as the total-failure backstop"). 중복 아님. `git cherry upstream/main refs/audit/pr/332` = `+`. ripps/main은 #273 자체가 없어 비교 불가, 단 ripps/auto-channel과는 직접 경합 (아래 5절).
- **Dependencies**: upstream #273의 `rfHopTo`/`g_rfChHandoffState`/`g_rfChGroupActive`/`rfJournalBuilderActive`/`g_ambientSurvey*` 심볼에 의존 — **#273 없는 베이스(ripps)에는 컴파일 불가**. 패널 UI는 Worker E 영역.
- **Evidence**: `git diff 0020aa6 5d0d3b2 -- OpenPuck/rf_link.cpp` (hitchTask 삽입 위치 확인), `hitch_policy.h` 상수 직접 독해, caden 브랜치 동일 SHA 확인. 시뮬레이터는 호스트에서 실행 가능하나 본 감사에서는 미실행.
- **Risks**: (1) 단일 컨트롤러일 때만 동작 — 다중 동시접속 시 hitch 이동 비활성 (설계상 의도, 문서화 필요). (2) BLE 모드(mode 14)와의 양립: bmmund 브랜치 기준 loop()는 `pollRadioCoex()`가 true면 `rfLinkTask()` 자체를 건너뛰므로 hitchTask도 자연히 미동작 — **BLE 모드와 충돌 없음**, 단 mode 14에서는 hitch 보호도 없음. (3) 100 ms tick + 39채널 배열(HP_CH_COUNT) 상태가 RAM 추가 사용 (수 KB 추정, 실측 필요). (4) AI 작성 PR — 정책 수치(HP_HITCH_MS=40 등)는 시뮬레이터+실기로 검증 필요.
- **Decision**: **adopt (partial — 펌웨어 계층만)**: `hitch_policy.*`, `link_stats.*`, `rf_link.cpp` 훅, `rf_link.h` readout. 패널 UI(`webusb_config`, `index.html`)는 Worker E 결정에 따름. ripps 베이스에는 #273 선반영이 전제.
- **Acceptance**: (미검증) ① `tools/hitch-sim`로 정책 단위 테스트 통과 ② Wi-Fi 혼잡 환경에서 hitch 빈도 감소 및 이동 롤백 정상 ③ 다중 컨트롤러 시 hitch 정책 미동작 확인 ④ mode 14에서 hitchTask 미호출 확인 ⑤ 이동 후 30 s JUDGE 구간 내 악화 시 롤백.

---

## 3. PR #316 — "Prevent repeated Steam connection reports" (copilot-swe-agent)

- **Source**: `refs/audit/pr/316` = `385142d` (2커밋, 실질 1파일 1줄). base = `99c874e`.
- **Feature (실제 diff)**: `SteamPuckController::task()` 말미의 edge 리셋 조건을 `!g_slot[s].used || !hid[s].ready()` → `!g_slot[s].used || !USBDevice.mounted()` 로 변경. `hid[s].ready()`는 IN report 전송 중 일시적으로 false → usbConn이 리셋되어 0x79 connect edge가 반복 발사(체감: Steam 연결 리포트 spam)되는 문제 수정.
- **Baseline delta**: upstream/main `puck_hid.cpp:1063`은 여전히 `!hid[s].ready()` — **미반영**. 그러나 ripps/main `puck_hid.cpp:1132`는 이미 `!USBDevice.mounted()` — ripps 커밋 `b8e4f2a` "fix(steam): stop re-sending the 0x79 connect edge while the endpoint is busy" (fix/steam-conn-spam 브랜치, ripps/main에 merge 완료, upstream #304 이슈 참조)가 **동일 수정**. 즉 #316 = ripps에 이미 있는 수정의 duplicate.
- **Dependencies**: 없음 (1줄).
- **Evidence**: `git diff 99c874e 385142d`, ripps/main 해당 라인 대조, `git merge-base --is-ancestor b8e4f2a ripps/main` = YES.
- **Risks**: 최소. 단 endpoint가 영구 wedged 상태에서 mounted()만으로는 edge 리셋이 안 될 수 있으나, USB unmount 시 mounted()=false로 커버됨.
- **Decision**: **duplicate (of ripps `b8e4f2a`)** — 베이스가 upstream이면 `b8e4f2a` cherry-pick으로 adopt, ripps 베이스면 이미 베이스에 있음.
- **Acceptance**: (미검증) Steam 컨트롤러 로그에서 0x79 connect edge가 reconnect당 1회만 발생; USB 트래픽이 많은 상태에서도 spam 없음.

---

## 4. PR #347 — "Mode 13: fix input stalls and latency; add hold-to-bootloader chord" (Jari)

- **Source**: `refs/audit/pr/347` = `8217333` (3커밋: `66964be`, `cdf395e`, `8217333`, 5파일). base = upstream/main tip `512a406` — **upstream 미반영 확실** (`git cherry` 전부 `+`).
- **Feature (실제 diff)**:
  - mode 13 입력 스톨/지연: `mode_ps5_auth.cpp`에서 (a) p5SignStep()을 free-running 4 ms tick에서 **새 입력 도착 즉시 서명**으로 변경하되 `P5_MIN_GAP_US=4000`(250/s) 고정 스케줄로 pacing (콘솔이 DualSense cadence 250/s로 처리하며 surplus가 큐에 쌓여 latency가 누적되던 문제); (b) **플레이 중 flash 쓰기 제거** — p5Capture/p5CapSave/`/p5cap.bin` 저장과 GET 0xD0-0xD8 캡처 리드를 통째 삭제 (LittleFS 쓰기가 입력 경로를 교란); (c) 0xEE diagnostic에 서명 RTT/최대 루프 stall 통계 추가(28바이트).
  - hold-to-bootloader chord: `triton.h`에 `CHORD_DFU = CHORD_BACK4|CHORD_TRIGGERS|TB_A|TB_DDN`, 3 s hold 시 `chordDfuCheck()`가 LED 5회 blink 후 `faultDiagArmIntentionalReset()` + `enterUf2Dfu()`. `rf_link.cpp` F1 디코드 경로 안에서 호출. **부수효과**: 기존 back4 모드전환 chord 조건에 `!(buttons & CHORD_TRIGGERS)`가 추가되어, **양 트리거 full pull 상태에서는 모든 back4 모드전환 chord가 비활성화**됨.
- **Baseline delta**: ripps/main에는 mode 13 자체가 없음 (`MODE_PS5_AUTH` 미존재) — ripps 베이스에는 적용 불가. upstream 베이스에서 `enterUf2Dfu`는 이미 존재 (`webusb_config.cpp:926` 등). `CHORD_DFU` 심볼 upstream 전무.
- **Dependencies**: mode 13은 MAX3421E + P5General auth 어댑터라는 **추가 하드웨어 필수** (계획서 비핵심). chord는 RF link up 상태(F1 수신 중)에서만 동작.
- **Evidence**: `git diff 512a406 8217333` 전량, `cdf395e` 단독 diff, ripps/main grep (mode 13 부재).
- **Risks**: (1) chord의 `delay(150)`x5 = **약 750 ms RF 경로 블로킹** — 리부트 직전이라 실질적 해는 없으나, enterUf2Dfu 실패 시 이 상태에서 복귀 못 할 수 있음 (코드상 WDT feed는 있음). (2) CHORD_TRIGGERS가 back4 모드전환을 전역 억제 — 기존 사용자 단축키와 충돌하는 **행동 변경**. (3) chord는 컨트롤러 미접속 시 절대 발화 안 함 (F1 경로 안) — "panel-less" 의도가 컨트롤러-접속을 전제함. (4) mode 13 pacing 로직은 실기(실제 PS5+어댑터) 없이는 미검증.
- **Decision**: **partial-port / defer**. mode 13 수정은 계획서상 비핵심(추가 하드웨어) → experimental 브랜치로 분리하되 코드 자체는 깨끗하므로 upstream 베이스에서 adopt 가능. chord는 **수정 후 partial-port**: CHORD_TRIGGERS의 전역 back4 억제는 제거하거나 DFU chord 전용으로 한정하고, blink 전 radio disable 명시, 미접속 시 대안(부팅 수 초 내 chord) 검토.
- **Acceptance**: (미검증) ① PS5+어댑터에서 30분 세션 latency drift 없음, 입력 스톨 미발생 ② 플레이 중 flash 쓰기 0회 (저널/카운터) ③ chord 3 s hold 시 LED blink 후 부트로더 진입, hold 없을 시 영향 없음 ④ 트리거 full pull 단독으로 모드전환 안 됨(의도대로) — 다만 이건 행동 변경이므로 사용자 합의 필요.

---

## 5. 포크 RF/USB 커밋 감사

### 5.1 ripps/main이 upstream 대비 누락한 9커밋 (`git log --left-right --cherry-mark upstream/main...ripps/main` `<` 측)

| upstream 커밋 | 내용 | RF/USB 관점 |
|---|---|---|
| `d2f7581` #273 | RF recovery reconcile (rf_link +3274줄, 저널, webusb) | **핵심**. ripps는 자체 복구 구현 보유(아래)라 중복 경합 |
| `165c62d` #313 | fading slot full poll rate + missed poll retry | RF. ripps에 `0e4b912` 동일 의도 존재 (patch-id 비교 결과 불일치 — 동일 의도, 미세 구현차) |
| `1585b75` #311 | WebUSB 패널 "공식 puck 페어링 클론" | USB/bonds |
| `ebeccd5` #295 | DualSense 펌웨어 identity/control output framing 수정 | USB (mode_ps5.cpp) |
| `37444c2` #296 | Xbox360 지원 | USB personality |
| `99c874e` #308 | 모든 gyro 모드 raw IMU | 입력/RF 리포트 |
| `0020aa6` #270, `9f67d7f` #314 | Lizard 매핑/리포트 수정 | 입력 전달 |
| `512a406` #342 | mode 13 PS5 auth | USB host + RF |

`git cherry` `=` (동일 패치) 0건 — 9개 모두 ripps에 진짜 없음.

### 5.2 ripps fix/* 브랜치 — "main 미반영"은 없음

- `fix/startup-channel-cfg-collision` (`5fa2ea1`, merge 완료): `createAsTouch`가 cfgExt[0](저장된 startup RF 채널)과 같은 바이트를 덮어써 부팅 채널이 1로 밀리던 버그 수정 + 복구 풀 바깥의 저장 채널 무시. **RF 관련, ripps/main 반영 완료, upstream 미반영** — 베이스가 upstream이면 별도 포팅 후보 (config.cpp, Worker D와 경계).
- `fix/steam-conn-spam` (`b8e4f2a`, 반영 완료): PR #316과 동일 (3절 참조).
- `fix/wake-mouse-hid-steam` (`76e24f2`): puck 모드 wake mouse에 FF00:0002 vendor collection을 선행시켜 Linux hid-steam 7.3+가 wake mouse를 컨트롤러로 오인(-22 에러)하는 문제 수정 — **그러나 `e7fb3d5`에서 revert됨** (Windows에서 Steam이 puck를 인식 못 하고 페어링 거부, ripps issue #31). 현재 ripps/main은 revert 상태. **Decision: reject** (Windows 실기 리포트상 회귀). 대안은 Worker E/USB 영역에서 재검토.
- `ripps/auto-channel` (`64a2001`, ripps/main +1커밋): `radio.cpp`에 `rfMeasureChannelNoise()`/`rfFindCleanestChannel()` (RSSI 피크 샘플 기반 잡음 측정, 후보 {80,78,76,74,68,52,46,26,22,18}) + `rf_link.cpp`의 구버전 `rfHopTo` 8회 E1 버스트 마이그레이션 + webusb/serial UI. **구현 베이스가 pre-#273 rf_link (blob 60592b0)**라 upstream #273의 핸드오프 기반 rfHopTo 및 #332 hitch policy와 의미상 충돌. **Decision: reject (as-is)**, 단 `radio.cpp`의 잡음 측정 헬퍼는 #273의 ambient survey와 통합 여지가 있어 **partial-port (헬퍼만)**.
- ripps/main 고유 RF 커밋: `1db59dd` (채널 복구+스펙트럼 서베이+저널 빌더 최초 구현), `8326070` (사용자 선택 복구 채널 세트), `5f17c1d` (저널 저장 시 삭제 워드 스킵), `a752b06` (대형 리팩터), `f748fcf` (전원-off 슬롯 0x45/0x43 전송 차단 — upstream에도 `slotPoweringOff` 존재 확인, 동등). 즉 **ripps는 #273 이전 버전의 동일 작업계를 독자 보유** — 베이스로 ripps를 쓰면 #273/#332와 두 벌의 채널 복구가 공존/충돌.

### 5.3 crazynoob458의 rf_link 변경

- fork 고유 커밋 중 rf_link 관련은 **`8579087`(PR #267 그 자체, merge로 포함)** 와 **`550c8b4` "style: clang-format rf_link" (4+/2-, 순수 포맷)** 뿐. 독자 RF 로직 없음. `550c8b4`는 포팅 시 **제거 대상 (스타일 커밋)**.

### 5.4 caden/connection-quality

- `caden/main...caden/connection-quality` = PR #332 head `5d0d3b2`와 동일 커밋. 별도 감사항 없음 (2절과 동일). caden/main의 나머지 10커밋은 paddle profiles 계열 (Worker D).

---

## 6. `jc2_esb_coex.cpp` (bmmund/feat/joycon2-ble = `c341e20`) RF 입력 디코딩 중복 조사

- **Source**: `git show c341e20:OpenPuck/jc2_esb_coex.cpp` (521줄, 신규).
- **사실**: coex 스케줄러는 BLE 유휴 갭에서 ESB 폴을 수행하며 **자체 폴/타이밍**(`bare_poll_once()`, DWT CYCCNT 기반 380 us address-abort + max_wait_us 윈도우, per-slot poll_pid)을 갖는 것은 BLE 갭 제약상 불가피. 그러나 **F1 응답 디코딩은 `rf_link.cpp`와 거의 1:1 중복**:
  - `decode_esb_reply()`가 type-6 TLV walk, 0x43 배터리, 0x45/0x42/0x47(OPK_TRITON_REPORT_STATE_TIMESTAMP) 입력 리포트 추출, `btnsOf`/`s16off`/`trigU8`/`imuFrom45`/`tritonTimestamp47*` 호출, `g_in[slot]` 채움, Steam+Y 전원오프 chord(`hapticSendShutdown`), CHORD_BACK4+A 모드전환(`modeSwitchReboot(MODE_STEAM)`), F2 slot drop 처리(`g_connCooldown` 설정)까지 — `rf_link.cpp`의 동일 블록과 구조 동일.
  - 공통으로 쓰는 것: `g_in`, `g_connReplyMs`, `g_connCooldown`, `g_linkRssi`(RSSI 스무딩 식까지 동일 계수 7/8), `g_connF1`, `g_curSlot`, `rfrx/rftx`, `rfConfig/rfSetAddr`.
- **차이점 (유지해야 할 것)**: coex는 리포트 중복 제거를 `prev_rep_rid/prev_rep_seq`로 하고, 타이밍을 DWT로, 폴 선택을 `pick_esb_slot()`(live RR + 300 ms freshness)으로 함. rf_link는 `g_fwdNewOnly` 컨텐츠 디-dedup과 g_rxWin 윈도우.
- **공통화 가능성**: **디코딩 계층만 공통화 가능** — "F1 프레임 → TLV walk → g_in[slot]/g_battery/전원오프/chord 처리"를 단일 함수(예: `rfDecodeF1(slot, buf, len, ctx)`)로 추출하고, 폴/타이밍/스케줄링은 각자 유지. 단 chord(`modeSwitchReboot`)가 coex 내부에 중복 들어있는 것은 라이프사이클상 위험 — 모드 14에서 back4+A chord가 ESB coex 경로와 rf_link 경로 양쪽에 존재.
- **Decision**: partial-port (공통화는 Worker C와 협업, 동작 검증 후). 현상은 duplicate-by-design.
- **Risks**: 두 디코더의 미세한 drift (예: #267의 `int idx` wrap 수정이 한쪽에만 갈 경우). BLE 갭 안에서 공통 디코더가 실행 시간을 늘리면 BLE 타이밍 악화 가능 — 공통화 시 "디코드만" 범위 엄수.
- **Acceptance**: (미검증) 공통 디코더 사용 후 mode 14와 일반 ESB 모드에서 동일 입력이 동일하게 처리되고, BLE 연결유지 시간 회귀 없음.

---

## 7. `OpenPuck.ino` / `controllers.cpp` 연결 라이프사이클 포크 간 차이

- **upstream/main vs ripps/main (`git diff upstream/main ripps/main -- OpenPuck/OpenPuck.ino controllers.cpp usb_mount.cpp usb_tx.cpp wake_hid.cpp`)**:
  - ripps: `setup()` 초기에 `USBDevice.detach()`로 기본 descriptor 노출 차단; `storageBegin()` 도입; dynamic mount 시 모든 PS 모드에서 wake mouse 제외; `modeSwitchReboot()`에 USB hub debounce 120 ms + `btnmapFlush()/cfgSaveFlush()` 추가; `usbReenumerate()` detach 100 ms; clean-PS 모드 config attribute 0xC0/500 mA; uart 디버그. **공통점: 양쪽 모두 setup()의 3초 USB mount 대기 루프를 유지** (ripps `OpenPuck.ino:319-320`) — PR #267만 이 대기를 제거.
  - `controllers.cpp` 차이는 3줄 (ripps는 wake 관련 소규모).
- **bmmund/feat/joycon2-ble**: `IController::pollRadioCoex()` 가상함수 추가 — mode 14(MODE_SW_JC2)가 NRF_RADIO를 소유하는 동안 loop()가 `rfDiagTask()/rfLinkTask()`를 건너뛰고 coex 스케줄러가 ESB를 대신 수행. `keepCdc`에 mode 14 예외. **이 구조는 #332의 hitchTask, #273 복구 등 모든 rf_link 기반 로직이 mode 14에서 자동 미동작하게 하므로 BLE 양립성의 핵심 메커니즘**.
- **PR #267**: loop()에 `wakeHidTask()` 추가, setup() USB 대기 제거, WDT feed. upstream/ripps와 직교.
- **라이프사이클 결론**: 초기화/종료/재연결/전원 경로는 (a) upstream 최신, (b) ripps의 dynamic-mount·USB 디바운스 개선, (c) #267의 비블로킹 부팅·wake nudge, (d) bmmund의 radio-coex 게이트가 각각 다른 계층을 덮음 — 통합 시 네 벌을 충돌 매트릭스에 등록하고 `OpenPuck.ino`는 단일 기준으로 수렴 필요.

---

## 8. 요약 및 권고

### 8.1 분류 결과표

| 후보 | 분류 | 근거 (SHA·파일·심볼) |
|---|---|---|
| PR #267 `8579087` | **partial-port** | wake_hid/steam_commands/채널복구는 #273 `d2f7581`로 already-upstream; rf_timing·generation 트랜잭션·0x9F dedup·USB 비블로킹·WDT feed·wake nudge·puck_hid_driver는 미반영 (upstream grep 전무). haptics 대변경은 ripps와 중복 → reject |
| PR #332 `5d0d3b2` (= caden/connection-quality) | **adopt (펌웨어만)** | #273 위의 보완 계층, cherry `+`; BLE 모드와 무충돌 (coex가 rfLinkTask 자체를 스킵) |
| PR #316 `385142d` | **duplicate** | ripps `b8e4f2a`와 동일 수정, ripps/main 반영 완료; upstream 베이스에서만 adopt 대상 |
| PR #347 `8217333` | **partial-port / defer** | mode 13은 추가 하드웨어 전제 + ripps에 모드 자체 없음 → experimental. chord는 back4 전역 억제 부작용 있음 — 수정 후 소규모 포팅 |
| ripps 누락 9커밋 | 베이스 결정에 귀결 | `d2f7581,165c62d,1585b75,ebeccd5,37444c2,99c874e,0020aa6,9f67d7f,512a406` — cherry `=` 0 |
| ripps fix/* 3종 | **2개 already-in-ripps, 1개 reject** | `5fa2ea1`, `b8e4f2a` 반영 완료; `76e24f2`는 `e7fb3d5`로 revert (Windows 회귀, issue #31) |
| ripps/auto-channel `64a2001` | **reject as-is / partial-port (radio.cpp 헬퍼만)** | pre-#273 베이스, #273/#332와 의미 충돌 |
| crazynoob458 rf_link | **duplicate of #267 + style-only** | `8579087` 포함, `550c8b4`는 포맷 전용 (포팅 제외) |
| jc2_esb_coex 디코딩 | **duplicate (구조적), 공통화는 Worker C와 검증 후** | `decode_esb_reply` vs rf_link F1 walk |
| 5fa2ea1 (startup channel cfg 충돌) | **adopt (upstream 베이스 시)** | config.cpp, startup RF channel이 저장 설정에 밀리는 버그 — RF/저장 경계 |

### 8.2 예상 충돌 파일 (계획서 5절 CONFLICT_MATRIX 입력용)

- `OpenPuck/rf_link.cpp` / `rf_link.h`: #267(자매격 #273), #332, ripps `1db59dd/8326070/a752b06`, auto-channel, bmmund coex 게이트 — **단일 기준 필수**.
- `OpenPuck/radio.cpp`: auto-channel의 noise-scan vs #273 ambient survey.
- `OpenPuck/puck_hid.cpp`: #316/b8e4f2a (동일), #267 generation, f748fcf (이미 양쪽).
- `OpenPuck/OpenPuck.ino` / `controllers.cpp`: ripps dynamic-mount/USB 디바운스 vs #267 비블로킹 vs bmmund `pollRadioCoex`.
- `OpenPuck/config.cpp`: ripps `5fa2ea1` (startup channel byte) — Worker D와 경계.
- `OpenPuck/triton.h`: #347 `CHORD_DFU` vs 기존 `CHORD_BACK4` chord.
- TIMER3/PPI 13-16: #267 rf_timing vs #273 저널 — 하드웨어 자원 충돌.

### 8.3 베이스 선정에 대한 RF/USB 영역 근거

1. **upstream/main 베이스 권고**: ripps/main은 #273 RF recovery를 누락하지만 그 자리에 독자 구현(`1db59dd` 외)을 이미 갖고 있어, #332(및 #273 후속)을 얹으려면 두 벌의 채널 복구를 대merge하거나 하나를 버려야 함 — 충돌 비용이 큼. upstream 베이스에서는 #273/#313/#311/#295가 이미 있고 #316은 1줄 cherry-pick, #332는 곧바로 얹힘.
2. ripps/main의 RF/USB 고유 가치는 **fix/startup-channel-cfg-collision(`5fa2ea1`)**, **dynamic-mount·USB 디바운스 등 lifecycle 개선**, **f748fcf 등** 정도로 한정되며 이들은 모두 작은 단위 포팅으로 upstream에 옮길 수 있음. 반대로 ripps의 햅틱 대스택은 Worker B 영역이나, 그중 RF 결합부(PCM fast-cycle)는 #267 haptics와 경합.
3. **wake-mouse hid-steam 수정(`76e24f2`)은 채택 금지** — Windows 실기 회귀 리포트(ripps issue #31)로 revert된 경위.

### 8.4 미검증 명시

모든 Acceptance는 하드웨어 없이 미검증. 사용자 실행 절차는 각 절 Acceptance에 기재. 특히 RF 타이밍(rf_timing), 채널 이동(#332), mode 13 pacing(#347)은 반드시 실기 또는 시뮬레이터(`tools/hitch-sim`)로 검증 후 Stable 반영.
