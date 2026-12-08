# 입력 매핑 / 프로필 / 설정 저장소 감사 — Phase 0 (워커 D)

- 작성일: 2026-12-01 (KST), 기준 ref: `upstream/main` = `512a406e4749ee31b8887f57ad2f9160d89e9e80`, `ripps/main` = `ea8cf8bd0958019ebcbdd16d02e0d4d95217af8d`
- 범위: PR #309 / #333 (+ caden 브랜치 계보), Koutasora/main, silevence/main, upstream `bugfixes-mid-june-2026`, ripps/main의 기존 매핑/프로필 스택, `config.cpp/h`·`storage.cpp/h`·`identity.cpp`·`webusb_config.cpp/h`의 포크별 스키마 차이, 프로필/모드 전환 품질.
- 방법: git 읽기 전용 명령(log/diff/show/cherry/merge-base/ls-tree)만 사용. PR 제목·계획서 요약을 믿지 않고 실제 diff와 코드를 직접 읽음. 하드웨어가 없어 모든 동작 검증은 **미검증**이며, 각 후보 말미에 사용자가 실행할 검증 절차를 적는다.
- 파일 생성은 이 파일 하나만 수행했다 (다른 `docs/audit/*.md`는 미접근).

## 공통으로 확인한 기준선 사실 (중복 판정의 근거)

- `upstream/main`의 매핑 모델: `TypeCfg g_type[ET_COUNT]` (`back[4]`, `qamMap`, `abSwap`, `padHaptics`, `ledBright`, `rumble`) + `g_padStickCfg[ET_COUNT][2]` (PS_OFF/LEFT/RIGHT, `PS_MAX 2`), 라이브 미러 `g_back[]/g_qamMap/...`를 `applyActiveType()`가 갱신. 핫패스는 `gamepad_util.cpp psButtonsFromSteam()`이 `psOrBackCode()`로 패들/QAM 코드를 TB_*로 변환. 모드 전환은 back4+face/dpad 코드를 12회 폴 동안 디바운스 후 `modeSwitchReboot()` — **클린 USB detach + MCU 리부트**라서 전환 시 held input release는 리부트로 자동 해결된다 (`rf_link.cpp` ~3897-3930).
- QAM 리맵은 이미 upstream에 있다: `c9c1435` "DS4/5 Gyro fix and QAM mapping (#38)"이 `g_qamMap`을 도입했고 현재 main의 `TypeCfg.qamMap`, `psOrBackCode()`, WebUSB field `40+et*9+4`에 존재.
- upstream의 저장소: 단일 `/cfg.bin` + `struct Cfg`, `CFG_MAGIC 0xCF`, **tail-append + `CFG_LEN_MIN` short-file 허용 + 0xFF prefill 기본값** 規약 (magic 불일치만 전체 폐기). 별도 파일: `bonds.bin`, Switch Pro gyro 파일. `saveCfg()`는 remove+write (비원자적). 단, `ea8cf8b` (upstream/main HEAD~1)가 **설정 조용 구간 저장**을 이미 도입: `saveCfgSoon()`/`cfgSaveTask()`가 변경 멈춘 지 `CFG_SAVE_QUIET_MS`(1500 ms) 뒤에 저장 (플래시 쓰기 ~650 ms CPU 정지로 RF 끊김 방지).
- WebUSB 프로토콜: upstream blob 최신 v22 (`WB_PAYLEN 195`, p[196]=0x52 RF recovery 마커). ripps/main은 **v30** (ops 0x2C..0x34 + 0xB0 프레임, p[197]=audioHapticGain, p[216..239] 등). Koutasora는 v23(binds)/v25-v27(sounds)/v28(pressure) 식으로 같은 op 공간을 다르게 확장 (0x26..0x31, 0xB0/0xB2/0xB3/0xB4/0xB5/0xB6). caden PR #333은 버전 bump 없이 ops 0x26/0x27/0x28 + 0xB4 + `WB_PAYLEN 195→196`, p[197]=WB_CAP 비트. **세 포크가 같은 op/바이트 공간을 서로 다르게 사용하므로 통합 시 단일 op 할당이 필수** (아래 CONFLICT referent).

---

## 1. PR #309 (`refs/audit/pr/309` = `698d91b`) — paddle profiles

- **Source**: safijari/openpuck PR #309, head `698d91b48994d50eb5a693ace6e1f84a2aeaec2e` (Claude 작성, 1커밋/13파일). 동일 커밋이 `caden/paddle-profiles` 브랜치 head와 정확히 일치.
- **Feature (실제 코드)**: 신규 `OpenPuck/paddle_profiles.{h,cpp}` (472줄) — 에뮬레이션 유형별 4개 패들 레이아웃(PP_COUNT=4). active 레이아웃은 `g_type[et].back`(cfg.bin)에 유지, 나머지는 별도 `/paddles.bin`(자체 magic 0x50/ver 1). 컨트롤러 제스처: back4+RB/LB=다음/이전 프로필(버즈 1-4회), back4+Start=패들-assign 학습 모드(학습 중 입력 완전 차단), 패널 WebUSB ops 0x26/0x27/0x28 + 0xB4, blob p[197]=WB_CAP. `input_idle.{h,cpp}` 신규 — 컨트롤러 무입력 2초(최대 10분) "quiet moment"에만 플래시 저장 (`requestCfgSave()`/`cfgSaveTask()`). `haptics`에 `hapticFeedback()` UI 버즈 추가. `rf_link.cpp` 디코드 직후 `paddleProfilesOnInput()` 훅.
- **Baseline delta**: **PR #333의 직계 부모가 `698d91b`이다** (`git log refs/audit/pr/333`의 두 번째 커밋). 즉 #333은 #309를 **완전히 포함**하는 상위집합 — 둘을 따로 채택할 이유가 없다. 또한 베이스가 `0020aa6`(pre-#342)이라 현재 upstream 대비 `MODE_PS5_AUTH`(mode 13, #342)를 **삭제**하는 변경을 포함 (`MODE_MAX 13→12`, `MODE_SUFFIX`에서 'K' 제거) — 현재 main으로 포팅 시 mode 13 복원이 누락되면 회귀. 패들 프로필/레이아웃 전환 기능은 **ripps/main의 btnmap에 이미 존재** (아래 §7) — 중복.
- **Dependencies**: `config.cpp/h` (PS_DPAD 추가, save 훅), `rf_link.cpp`, `haptics.{h,cpp}`, `webusb_config.{h,cpp}`, `docs/index.html`, LittleFS.
- **Evidence**: `git diff upstream/main...refs/audit/pr/309 --stat` (13파일, +928/-13), `paddle_profiles.cpp` 전문, `config.h` diff, `git log refs/audit/pr/333 -2` (부모 관계). 실기·빌드 미실시 — 미검증.
- **Risks**: (a) back4 홀드 중 `g_back[]`이 바뀌면 **아직 눌린 패들이 새 매핑을 즉시 호스트로 송출** — chord pressing 동안 패들 비트를 마스킹하지 않고 LB/RB/VIEW/MENU만 마스킹 (`paddleProfilesOnInput`의 `if (back4)` 블록). release-first 미구현. (b) `PS_DPAD=3`을 cfg.bin padStick tail에 저장 — ripps의 `PS_DPAD_TOUCH=3`과 **값 충돌** (아래 §7). (c) AI 작성 코드이나 이 파일은 비교적 깔끔함 (슬롯별 상태, all-released 리암, USB suspend 가드 있음).
- **Decision**: **reject (as a separate candidate) — duplicate**: #333에 완전 포함. #333마저 ripps btnmap과 largely duplicate이므로 잔여 고유 기능(온컨트롤러 assign 학습 모드, quiet-moment 저장)만 partial-port対象.
- **Acceptance (포팅 시)**: mode 13 복원 확인 (`make build` + `MODE_SUFFIX`), 프로필 전환 시 back4 홀드 중 패들→호스트 누수 실기 테스트 (게임패드 입력 캡처), `/paddles.bin` magic/ver 검증, WebUSB 0x26-0x28 op 충돌 재할당 후 패널 왕복.

## 2. PR #333 (`refs/audit/pr/333` = `0c5db05`) — #309 + trackpad D-pad + layout flip

- **Source**: PR #333 head `0c5db05` (2커밋/15파일), 두 번째 커밋이 #309 head. `caden/dpad-and-layout-flip` = `0c5db05`와 동일. `caden/main`(7c46c70, fork-only 10커밋)에는 재작성된 `e100150`(=#309 내용) + `0c356c9`(=#333 내용) + 패널 고도화(`5564dd1`, `abc7665`) + hitch/link-stats(워커 A 영역) + Raytac 업데이터가 추가로 있음. `git diff refs/audit/pr/333 caden/main -- paddle_profiles.cpp pad_dpad.cpp config.cpp`는 거의 동일, `webusb_config.cpp`만 패널 개편 (+51/-17).
- **Feature (실제 코드)**: #309 전체 + `pad_dpad.{h,cpp}` (트랙패드 `PS_DPAD=3` 설정 시 **클릭 위치 기반 8방향 D-pad**, 데드존 반경 9000, tan22.5°=53/128 섹터, 대각선=두 방향, back4 홀드 시 chord 완성 방지용 차단) + back4+Select 레이아웃 플립 (`g_type[et].abSwap` 토글, 2버즈=닌텐도).
- **Baseline delta**: **#309를 포함하는 단일 구현이므로 둘 중 하나만 선택 — #333 선택이 맞다.** 단, pad_dpad는 ripps의 `PS_DPAD_CLICK`(gamepad_util.cpp `padDpadOne()`, 동일하게 위치 기반 8방향 + 상반방향 무효화 + 클릭 햅틱 피드백 포함 — ripps 구현이 상위집합)과 **duplicate**, layout flip은 ripps의 `btnmapToggleNintendo()`/`remapSwapCode()`와 **duplicate**. 고유 잔여: assign 학습 모드, quiet-save. 베이스가 pre-#342라 mode 13 삭제 문제 동일.
- **Dependencies**: 위 #309와 동일 + `triton.h` (TB_DUP 등).
- **Evidence**: `git diff refs/audit/pr/309 refs/audit/pr/333 --stat` (8파일 +103/-7, 즉 #333=#309+delta), `pad_dpad.cpp` 전문, ripps `gamepad_util.cpp:200-290` (`padDpadOne/padDpadBits/padDpadApply/padDpadClickFeedback`) 비교. 미검증 (실기 없음).
- **Risks**: #309와 동일 + `PS_DPAD=3` 값 충돌(ripps `PS_DPAD_TOUCH=3`과 동일 값에 의미 다름 — cfg.bin 공유 시 오해석). WebUSB ops 0x26-0x28/0xB4/p[197]이 ripps v30의 0x2C..0x34·p[197] 및 Koutasora 0x26..0x31·0xB4와 **op 충돌**.
- **Decision**: **partial-port** — ripps가 베이스면 pad_dpad/flip은 포팅하지 않음(ripps 것으로 대체). assign 학습 모드와 `input_idle` quiet-save는 선택적 포팅 (단, upstream `ea8cf8b`의 quiet-save와 통합 필요 — 입력 기반 2초版本이 더 강함).
- **Acceptance**: pad D-pad 8방향 실기 (클릭 위치별), 대각선 동시입력, back4 chord와 충돌 없는지, 프로필 전환 시 release-first 패치 후 입력 캡처로 누수 없음 확인.

## 3. Koutasora/main (`koutasora/main` = `b7f0de71ba81b21863b22dccb5dd251f88fc87f8`)

- **Source**: Koutasora/openpuck, fork-only 136커밋/67파일. **전제 정정**: `git merge-base upstream/main koutasora/main` = `512a406` (= 현재 upstream/main)이고 `rev-list --left-right --count` = **0/136** — 즉 "0-behind"이 문자 그대로이며 베이스는 **현재 upstream과 동일**하다. "매우 오래된 베이스"라는 전제는 잘못됨. 포팅 비용은 리베이스가 아니라 **파일 단위 충돌**이다.
- **Feature (실제 코드)**:
  - `binds.{h,cpp}` + `binds_fw.{h,cpp}`: 패들(L4/R4/L5/R5) 액션을 BUTTON/COMBO/MACRO/KEY/MOUSE 중 하나로 — `BindsCfg { active; act[3][ET_COUNT][4]; macro[8×16 steps] }`, 별도 `/binds.bin` (blob v2, v1→v2 마이그레이션 구현 커밋 `290bb0e`). back4+RB/LB 프로필 전환 (디바운스, 홀드당 1회), **back4 홀드 동안 `g_back[]`을 0으로 parking**하여 chord가 패들 매핑을 호스트로 새지 않게 함 (`bindsFwFilter`) — release 안전. 매크로는 "누르면 끝까지 1회 재생, 놓아도 중단 안 함, 재생 중 재누름 무시"로 명세됨 (Phase 4의 "매크로 취소" 요구에 대한 명시적 정책). `CHORD_NONE 0xFE` — back4 콤보를 "없음"으로 설정 가능 (`chordValid()`).
  - `kbm_fw.{h,cpp}` + `host_detect.{h,cpp}`: PC 호스트 판별(MS OS 2.0 descriptor, WebUSB 접속, PS auth heuristic, 수동 설정 `host.bin`) 시에만 USB **키보드 인터페이스** 추가 + 마우스 액션 전송. `modeHasKbm()`(PS5/HIDGYRO만)으로 콘솔 디스크립터 불변, 리부트 없는 재열거.
  - `pressure.{h,cpp}`: PS3/OG Xbox 모드에서 아날로그 트리거를 선택 버튼의 pressure 바이트로 전달 (MGS2 같은 게임용), `Cfg` tail에 `pressure[PRESS_MODES][3]` append (기존 offset 유지).
  - `sounds*.cpp`: 햅틱 멜로디(0x83) MIDI 에디터 — 계획서 "선택 기능".
- **Baseline delta**: ripps `feat/button-mapping` 브랜치는 **이미 ripps/main에 병합** (`cad804d` "Merge pull request #13 from ripps818/feat/button-mapping"; `git merge-base --is-ancestor 8afb803 ripps/main` 성공). ripps는 per-source remap + 유형별 3개 프로필 + Lizard 프로필을持つ一方, **KEY/MOUSE 액션과 매크로는 없음** (`remap.h`에 매크로 코드 128-255 "reserved, not built"로 명시).したがって Koutasora와 ripps는 패들 프로필 부분이 **partial duplicate**, Koutasora 고유는 KEY/MOUSE/매크로/콤보/host 조건부 키보드/아날로그 pressure.
- **Dependencies**: `binds.bin`/`host.bin` (자체 파일 — cfg.bin 불변), `usb_tx/usb_mount` (키보드 인터페이스 재열거), `rf_link.cpp` 훅, `webusb_config.cpp` (ops 0x26-0x2D, 0xB0/0xB2/0xB3/0xB4), `docs/index.html`, `docs/PROTOCOL.md`. 호스트 g++ 테스트 존재: `tests/binds`, `tests/pressure`.
- **Evidence**: `binds.h`/`binds_fw.h`/`kbm_fw.h`/`host_detect.h`/`pressure.h` 전문, `bindsFwFilter()` 본문, config diff (tail append + chordValid), `git log --cherry-mark upstream/main...koutasora/main` 136개, merge-base 확인. 실기 미검증 (포크 README에 "checklista: test na sprzęcie zaliczony" 등 실기 테스트 기록 다수 — 주장일 뿐 본 감사에서는 미검증).
- **Risks**: (a) ripps와 프로필 모델이 경합 — 하나만 선택하고 다른 쪽은 legacy view로만 호환해야 함. (b) 키보드 인터페이스 추가는 USB 디스크립터/시리얼 변경 + 콘솔 오인식 위험 — `modeHasKbm`/`host_detect` 가드가 핵심, 실기 검증 필수. (c) WebUSB op 0x26-0x31이 caden/ripps와 충돌. (d) 67파일 중 패널/사운드가 대부분 — 파일 단위 선별 포팅 필요.
- **Decision**: **partial-port** — binds의 액션 모델(KEY/MOUSE/MACRO/COMBO)을 ripps remap의 target 코드 공간(128+ 매크로 슬롯 활용)으로 **확장**하는 방향 채택; kbm_fw/host_detect는 PS5/HIDGYRO限定 기능으로 experimental부터; pressure와 CHORD_NONE은 작고 깔끔하므로 adopt; sounds는 **defer**.
- **Acceptance**: 호스트 g++ 테스트 `tests/binds`, `tests/pressure` 실행, 실기에서 PC/콘솔 판별·키보드 열거 확인, back4 홀드 중 패들 무누수 캡처, 매크로 재생/중단 정책 확인, binds.bin v1→v2 마이그레이션 fixture 테스트.

## 4. silevence/main (`silevence/main` = `c08b365f8831a4a70d9c89a29bc3b7299822ac78`)

- **Source**: silevence/openpuck, fork-only 10커밋/10파일, upstream 대비 1-behind (빠진 것: `512a406` mode 13뿐 — #270 `0020aa6`, #314 `9f67d7f`, #308 raw IMU는 모두 포함).
- **Feature (실제 코드)**: (a) **grip-sense gyro gate** — `g_gyroGateCfg[ET_COUNT]` (GYRO_ALWAYS/EITHER/BOTH/LEFT/RIGHT), `triton.h`에 `TB_LGRIP 0x20000000`/`TB_RGRIP 0x10000000` 추가 (upstream은 이 비트를 미정의 상태 — PROTOCOL §8의 실제 리포트 비트로 추정, 확인 필요), `rf_link.cpp` 디코드 직후 매 프레임 `g_in[slot].gx/gy/gz=0` (가속도는 통과) — 에뮬레이션 유형 한정. (b) **gyro dampening** — `g_gyroDampBtns`(트리거/범퍼/페이스/패들/스틱클릭/D-pad/패드클릭 그룹 비트),해제 후 `g_gyroDampHold`×10 ms 유지, `g_gyroDampPct` 비율로 rate 스케일. (c) Lizard gyro 마우스 출력 설정 `g_lzGyro*` (yaw/roll/player-space, invert, dots/360, sens, mix, deadzone, precision speed) + `LZ_GYRO_GRIP_*` activation 조건 (`lizard_map.h`, `mode_lizard.cpp lizardGyroActive()`).
- **Baseline delta**: upstream #270(`0020aa6`)은 Lizard 매핑 확장(패드/스틱→마우스, LZ_GYRO_RPAD/LSTICK/BTN activation)까지 이뤄졌고 #314는 dropped report 수정 — silevence는 그 **위에** grip 조건과 gyro 출력 셰이핑/감쇠를 얹는 **보완적** 변경. 중복 아님. 단 같은 파일(`rf_link.cpp` 디코드부, `mode_lizard.cpp`, `lizard_map.h`, `config` tail, `webusb_config.cpp`, `docs/index.html`)을 건드려 ripps/caden 포팅과 충돌.
- **Dependencies**: `config` tail-append (기존 offset 유지, 0xFF→default 规약 준수 — 확인함), `triton.h` 비트 28/29, WebUSB 필드/패널.
- **Evidence**: `git diff <merge-base> silevence/main` 각 파일, `rf_link.cpp` +100줄의 per-frame 게이트/감쇠 코드, `config.h/cpp`의 GYRO_*/LZG_* 정의와 tail 저장 코드. 미검증.
- **Risks**: (a) 비트 28/29가 실제 0x45 리포트의 grip 비트인지 PROTOCOL.md §8 대조 필요 (오인식 시 gyro 오작동). (b) 매 프레임 IMU 제로잉이 Steam 모드에는 영향 없어야 함 (코드상 ET_NONE 제외 — 확인) — 실기 확인 필요. (c) ripps 베이스 선택 시 ripps의 gyro 경로와 `rf_link.cpp` 동일 지점 충돌.
- **Decision**: **adopt (partial-port)** — gyro gate/dampening은 Phase 4 "자이로 감쇠" 요구 그 자체. Lizard 출력 설정은 선택적.
- **Acceptance**: grip 터치/비터치 시 gyro rate 0/정상 (오실로스코프 또는 WebUSB live view), 버튼 그룹별 감쇠 동작, hold 후 복귀 시간, Steam 모드 무영향 확인.

## 5. upstream `bugfixes-mid-june-2026` (QAM remapping)

- **Source**: `upstream/bugfixes-mid-june-2026` head `817f348` (+ `091dc21`), 브랜치는 upstream/main 대비 **104-behind / 10-fork-only** (2026-06-14 시대, 다수의 revert 포함).
- **Feature**: `817f348` "Add QAM button remapping support" — `g_qamMap` 도입, `tritonFromCode()` 헬퍼, 다수 모드에 적용.
- **Baseline delta**: **already-upstream** — 동일 기능이 `c9c1435` "DS4/5 Gyro fix and QAM mapping (#38)"로 훨씬 이전에 main에 병합됨 (`TypeCfg.qamMap`, `psOrBackCode()`의 `g_qamMap` 적용, WebUSB per-type field k=4, 시리얼 콘솔). `git cherry upstream/main upstream/bugfixes-mid-june-2026`에서 `817f348`/`091dc21`은 `+` (patch-id 불일치) —古い 별도 구현.
- **Decision**: **already-upstream / reject (브랜치 전체)** — QAM 리맵 포팅 불필요, 브랜치의 나머지 8커밋(revert 블록)는 104-behind의 잔재로 폐기 가치 없음.
- **Acceptance**: 해당 없음 (기존 main에서 QAM 리맵 패널 테스트만 수행).

## 6. config / storage / identity / webusb 스키마 포크별 차이

| 항목 | upstream/main `512a406` | ripps/main `ea8cf8b` | caden PR #333 | Koutasora `b7f0de7` | silevence `c08b365` |
|---|---|---|---|---|---|
| cfg.bin 형식 | `Cfg` + `CFG_MAGIC 0xCF`, tail-append, `CFG_LEN_MIN` short-file 허용, 0xFF prefill | 동일 규약 유지 + tail 추가 (chordDpad2 등) | 동일 + PS_DPAD 값 추가 | 동일 + `pressure[2][3]` tail append | 동일 + gyroGate/damp/lzGyro tail append |
| 쓰기 원자성 | remove+write (비원자적, torn write 위험) | **`storageWriteFile()` temp+검증+rename 원자적** + `storageBegin()`의 `lfs_check` 손상 이미지 사전 스캔 + `g_storageState` | 비원자적 (upstream 계승) + quiet-moment 지연 | 비원자적 (자체 파일만) | 비원자적 |
| 별도 파일 | bonds.bin, swPro gyro 파일 | + lfs_check 등 | `/paddles.bin` (magic 0x50/ver 1) | `/binds.bin` (blob v1→v2 마이그레이션), `/host.bin` | 없음 (cfg tail만) |
| 버전/마이그레이션 | magic 불일치=전체 폐기, tail=하위호환 (명시적이나 버전 필드는 없음) | 동일 + 프로토콜 v30 | 버전 bump 없음, p[197] WB_CAP 비트로 capability 광고 | blob 헤더에 버전, v1→v2 코드 내 마이그레이션 | tail-append만 |
| WebUSB | blob v22, WB_PAYLEN 195, ops ~0x01-0x25 | **v30**, ops 0x2C..0x34, 0xB0 프레임, p[197]=audioHapticGain, p[216..239] | ops 0x26-0x28, 0xB4, **WB_PAYLEN 196, p[197]=WB_CAP** | ops 0x26-0x31, 0xB0/0xB2/0xB3/0xB4/0xB5/0xB6, ~v28 | v22 계승 + 필드 추가 |
| identity.cpp | FICR 기반 시리얼 + 0x83 attr | 타임스탬프 상수만 변경 | 변경 없음 | 변경 없음 | 변경 없음 |

- **판정**: 계획서 4.3절 "기존 byte offset에 다른 의미를 덮어쓰지 않는다" — upstream/koutasora/silevence는 tail-append로 **준수**. caden은 p[197]을 append (upstream 기준 안전)하지만 **ripps p[197](audioHapticGain)과 충돌** — 베이스에 따라 재할당 필요. ripps는 과거에 일부 필드를 폐기("bytes read 0")한 전력이 있으므로 통합 프로토콜은 **새 버전(v31+)에서 여유 있는 상위 offset/ops를 중앙집중 할당**해야 한다.
- **백업/복구**: 어느 포크도 cfg 다중 백업/롤백은 없음. ripps의 원자적 쓰기 + 손상 스캔(`storage.cpp`/`lfs_check.cpp`, `tests/lfs_check`)이 실質的인 복구력 — **리pps 베이스의 이점,혹은 upstream 베이스에 storage 모듈 포팅 권고**.
- identity는 스키마 변경 없음 — 이 영역은 이슈 없음.

## 7. ripps/main의 기존 매핑/프로필 기능 (중복 판정 기준)

`ripps/main`에는 이미 완성된 매핑 엔진이 있다 (구 `feat/button-mapping` 브랜치, PR #13 `cad804d`로 병합 확인):

- `remap.{h,cpp}`: `ButtonMap { target[RS_COUNT=24] }` — 모든 물리 버튼(패들/QAM/트리거클릭/패드클릭 포함)을 target 코드(0..22, 128+ 매크로 예약)로 치환하는 단일 레이어. `remapButtons()`가 `gamepad_util.cpp:455`에서 핫패스 적용.
- `btnmap.{h,cpp}`: 유형별 **3개 프로필** (`BM_PROFILES=3`, `/btnmap.bin`), active 프로필이 `g_btnMap`/`g_padStick`이 되며 기존 `g_type[]` 설정은 legacy view로 호환 유지 (구 패널/백업 동작). 컨트롤러 제스처: modifier+prev/next로 프로필 전환 (`btnmapGesture()`, hold+latched, 해제 시 re-arm, 저장은 `BM_GESTURE_SAVE_MS` 지연), `g_gestureMask`로 modifier 마스킹, 버즈 피드백. Lizard 전용 프로필 3개도 (`btnmapLizardSelect`).
- `PS_DPAD_TOUCH 3` / `PS_DPAD_CLICK 4` / `PS_DISABLED 5` (`PS_MAX 5`) — 위치 기반 8방향 패드 D-pad + 패드 비활성화 (`gamepad_util.cpp padDpadOne/padDpadBits/padDpadApply`, 상반방향 무효화, 클릭 햅틱 피드백 포함). **caden #333의 `PS_DPAD=3`과 값 충돌**.
- Nintendo 레이아웃 토글 (`btnmapToggleNintendo`/`remapFacesSwapped`), QAM+Select 콤보 (`g_typeQamSelect`), back4+패드클릭 trackpad on/off 토글 (`g_touchpadDisabled`), per-type rumble strength.
- WebUSB v30: ops 0x2C..0x34 + 0xB0 프레임 (프로필 페이로드), 패널 프로필 에디터. 테스트: `tests/button_map`, `tests/button_profiles`, `tests/lizard_map`, `tests/settings_filter` 등 다수.
- 단, ripps/main은 9-behind이라 `MODE_PS5_AUTH`(13) 없음 (`MODE_MAX 12`) — caden PR과 같은 #342 이전 베이스.

## 8. 프로필/모드 전환 품질 요구사항 대조 (계획서 Phase 4)

| 요구 | upstream 모드 전환 | caden #333 프로필 전환 | ripps btnmap 제스처 | Koutasora binds |
|---|---|---|---|---|
| 전환 시 버튼 release | 리부트라 자동 해결 | **미흡**: back4 홀드 중 g_back 재지정 → 눌린 패들이 새 매핑 즉시 송출 (패들 비트 미마스킹) | 양호: modifier 마스킹(`g_gestureMask`), hold latch | **양호**: back4 홀드 동안 `g_back[]=0` parking, 복귀 시 복원 |
| 단축키 충돌 | back4 chord가 모드 전환 점유, face/dpad 마스킹 | back4+RB/LB/Start/Select 점유, chord 버튼 마스킹 | modifier+prev/next, 설정으로 버튼 선택 | back4+LB/RB 점유, `CHORD_NONE`으로 무효화 가능 |
| 매크로 취소 | 없음 | 없음 (매크로 미지원) | 매크로 미구현 (코드 128+ 예약만) | 명시적 정책: 1회 재생, 해제 시 중단 없음, 재생 중 무시 |
| 장치 분리 처리 | usb_mount가 연결 변동 시 리부트 없이 재열거 |슬로별 상태(s_cmd/s_learnSlot), learn 모드는 1대만 |슬로별 제스처 상태 |슬로별 raw 상태 (`g_rawButtons[NSLOT]`) |

---

## 요약 및 권고

### 분류 결과

| 후보 | 분류 | 핵심 근거 |
|---|---|---|
| PR #309 (`698d91b`) | **reject (duplicate)** | `0c5db05`의 직계 부모 — #333에 완전 포함 |
| PR #333 / caden/main 매핑부 (`0c5db05`, `e100150`+`0c356c9`) | **partial-port** | pad_dpad·layout flip은 ripps와 duplicate; 고유는 assign 학습 모드·quiet-save. mode 13 삭제 hazards, PS_DPAD=3·ops 0x26-0x28·p[197] 충돌 |
| Koutasora/main (`b7f0de7`) | **partial-port** (binds 액션 모델·kbm/host_detect·pressure·CHORD_NONE), sounds **defer** | 베이스는 현재 upstream과 동일 (0-behind, merge-base `512a406`) — "오래된 베이스" 전제 정정. ripps btnmap과 프로필 부분 중복, KEY/MOUSE/매크로는 ripps에 없는 고유 |
| silevence/main (`c08b365`) | **adopt (partial-port)** | #270/#314와 보완적 (중복 아님), gyro gate/dampening은 Phase 4 요구 그 자체 |
| upstream `bugfixes-mid-june-2026` | **already-upstream / reject** | QAM 리맵은 #38 (`c9c1435`)로 main에 이미 반영 |
| ripps/main 매핑 스택 (`remap`/`btnmap`, PR #13 병합) | **adopt (단일 엔진 후보)** | per-source remap + 3 프로필/유형 + Lizard 프로필 + 테스트 — 중복 candidata들의 상위 구현 |

### 단일 매핑/프로필 엔진 방향

1. **ripps `remap.cpp`+`btnmap.cpp`를 단일 엔진으로** 채택하고, Koutasora의 액션 모델을 remap target 코드 공간(128+ 매크로 슬롯 활용 + KEY/MOUSE 확장)으로 **병합** — 프로필 모델은 btnmap 1개만 유지 (caden의 4-프로필 패들-only 모델은 기각).
2. caden에서 가져올 것: **온컨트롤러 paddle-assign 학습 모드**(ripps는 패널 편집만) — 선택적; **quiet-moment 저장**은 upstream `ea8cf8b`의 quiet-save를 입력-idle 조건(caden `input_idle`)으로 강화하는 식으로 통합.
3. ripps의 `PS_DPAD_TOUCH/CLICK` 사용 — caden `pad_dpad.cpp` 기각. 레이아웃 플립은 ripps `btnmapToggleNintendo` 사용.
4. 전환 안전성: Koutasora의 **back4 홀드 중 `g_back[]` parking** 패턴을 통합 엔진의 제스처 경로에 필히 이식 (caden 구현의 누수 치명 약점).

### 채택 우선순위

1. ripps storage (`storage.cpp`/`lfs_check.cpp` 원자적 쓰기+손상 스캔) — 저장 무결성 기반.
2. ripps remap/btnmap 엔진 + silevence gyro gate/dampening.
3. Koutasora pressure + CHORD_NONE (작고 깔끔) → binds 액션(매크로/KBM) 확장.
4. Koutasora kbm_fw/host_detect (experimental, 콘솔 안전 실기 검증 후).
5. caden assign 학습 모드 (선택), sounds (defer).

### 예상 충돌 파일과 처리 방침 (계획서 5절 CONFLICT_MATRIX 입력용)

| 파일 | 충돌 내용 | 처리 방침 |
|---|---|---|
| `OpenPuck/config.h/.cpp` | Cfg tail 누적 (ripps·silevence·koutasora·caden 각자 추가), `PS_*` 값 공간 (caden PS_DPAD=3 vs ripps PS_DPAD_TOUCH=3), `TypeCfg` | 단일 Cfg tail 규칙 유지, PS_* 값 중앙 재번호, magic 불변 0xCF + tail append만 |
| `OpenPuck/rf_link.cpp` | 디코드 직후 훅 1곳 — caden `paddleProfilesOnInput`/`padDpadApply`/`inputIdleNote`, ripps `btnmapGesture`, silevence gyro gate, koutasora `bindsFwFilter`가 모두 같은 지점(~3744) | 훅 1개로 통합, 순서: pad-dpad → binds/remap → gesture → gyro gate → chord 감지 |
| `OpenPuck/gamepad_util.cpp` | upstream `psButtonsFromSteam` vs ripps `remapButtons` | ripps remap 채택 시 upstream 함수는 legacy view로 대체 |
| `OpenPuck/webusb_config.{h,cpp}` | op 0x26-0x34가 세 포크에서 의미 다름, 0xB0/0xB4 중복, p[197] WB_CAP vs audioHapticGain, WB_PAYLEN 195/196 | 프로토콜 **v31 단일 할당**: 상위 op 대역 + 상위 blob offset 사용, capability 협상은 버전 필드로 |
| `OpenPuck/haptics.{h,cpp}` | caden `hapticFeedback` vs ripps `hapticShortcutFeedback` | 하나로 통합 (UI 버즈, rumble 설정 우회) |
| `OpenPuck/triton.h` | silevence TB_LGRIP/TB_RGRIP (비트 28/29) | PROTOCOL.md §8 대조 후 확정, ripps와 동일 비트 확인 |
| `docs/index.html` | 세 포크 패널 각자 수정 | 단일 UI, 프로토콜 먼저 확정 |
| `OpenPuck/OpenPuck.ino` | setup/loop 훅 다수 | 단일 작업 목록으로 통합 |

### 설정 스키마 migration 전략

- `CFG_MAGIC 0xCF` 불변 + **tail-append만 허용** (모든 포크가 이미 이 규약을 따름). 새 필드는 `Cfg` 맨 끝에, `CFG_LEN_MIN` 갱신, 0xFF prefill=default.
- 별도 파일(`paddles.bin`/`binds.bin`/`host.bin`)은 각자 magic+ver 헤더 + in-file 마이그레이션 (koutasora v1→v2 사례를 템플릿으로).
- 쓰기는 ripps `storageWriteFile` (temp+verify+rename) 단일 경로로 통일, 리부트 전 `cfgSaveFlush` 유지. 롤백: 현재 단일 파일 구조상 "이전 버전으로 되돌리기"는 펌웨어 롤백에 의존 — 백업/복구(Phase 5)는 WebUSB로 cfg+bonds+프로필 전체 export/import를 구현하는 것으로 충분.
- **구버전 의미 덮어쓰기 금지**: caden p[197] WB_CAP는 ripps p[197]과 충돌하므로 통합 빌드에서는 미사용 offset에 재배치.

### 베이스 선정에 대한 이 영역의 근거

- 매핑/프로필/저장소 관점에서 **ripps/main을 베이스로 권고**: 완성된 remap/btnmap 엔진 + 테스트(`tests/button_map`, `button_profiles`, `lfs_check`) + 원자적 저장이 이미 있고, Koutasora(0-behind)·silevence(1-behind)·caden PR들의 매핑 기능이 대부분 그 위에 얹히는 형태. 단, ripps는 `MODE_PS5_AUTH`(13)을 잃었고(9-behind) WebUSB v30을 이미 점유했으므로, 통합 직후 **mode 13 복원(#342 cherry-pick)**과 **프로토콜 v31 op 재배치**를 첫 작업으로 해야 한다.
- upstream/main 베이스로 전환 시 이 영역의 포팅 비용이 크게 증가 (remap/btnmap/storage 전체 포팅 + caden/koutasora/silevence를 upstream `g_type[]` 모델로 재작성) — RF/햅틱 워커와 합의 없이는 비권고.
- **공통 선행 작업 (베이스 무관)**: (1) `git cherry`/patch-id로 열린 PR 대비 already-upstream 최종 확인 (#270/#314/#308/#38 반영済み 확인済), (2) CONFLICT_MATRIX에 위 충돌 파일 등록, (3) 통합 WebUSB op/blob 할당표(v31) 작성.

### 미검증 항목 및 사용자 검증 절차 (실기 없음)

1. 모든 후보 기능의 실기 동작 — 미검증. 검증 절차: 대상 보드에 베이스→후보 순으로 플래싱, Steam 모드에서 (a) back4+버튼 모드 전환 시 입력 캡처로 release 확인, (b) 프로필 전환 중 패들 홀드 입력 캡처로 누수 없음 확인, (c) 패드 D-pad 8방향·대각선, (d) gyro grip gate on/off, (e) 매크로 재생 정책, (f) KBM 모드에서 PC/콘솔 판별과 키보드 열거.
2. `TB_LGRIP/TB_RGRIP`(비트 28/29)가 실제 0x45 리포트의 grip 비트인지 `docs/PROTOCOL.md` §8과 스니퍼(`puck_sniffer`) 캡처로 대조.
3. 저장소: cfg.bin 손상 fixture로 `storageBegin`/`lfs_check` 복구 경로, 원자적 쓰기 실패 시 구 파일 유지 확인; binds.bin v1→v2 마이그레이션 fixture.
4. `make build`로 각 후보 단독 컴파일은 가능하나 본 감사에서는 미실시 — 통합 시 CI 빌드로 대체.
