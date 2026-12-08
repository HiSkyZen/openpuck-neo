# Joy-Con 2 BLE / Switch 2 감사 보고서 (워커 C — M3 담당)

- 작성 기준일: 2026-12-01
- 감사 범위: PR #343 (`refs/audit/pr/343` = `bmmund/feat/joycon2-ble`, head `c341e20deaef8fd77a6d85d9a315c2e0fe9c78aa`, 2커밋 38파일), libjoycon2 (`libjoycon2/main` = tag v0.1.0 = `aef70cb3a4ff42c65b887a62afebdc56895eeea9`, MIT), upstream WIP 브랜치 `upstream/ble-test` (`5681908`, 2026-07-05), 계획서 밖 포크 `auditforks/crazynoob458` (`3f07eb6f19a1a4240e3d9795a529a39c03c09488`, fork-only 54커밋/44파일, 베이스 `0020aa6` = upstream 1-behind).
- 방법: 읽기 전용 git(log/diff/show/ls-tree/merge-base/cherry)만 사용. PR 제목·계획서 요약을 믿지 않고 diff와 코드를 직접 읽음. 실기 없음 — 모든 동작 검증은 미검증.

---

## 1. PR #343 — "Add mode 14: Nintendo Switch 2 Joy-Con 2 BLE & optical mouse"

### Source
- `refs/audit/pr/343` head `c341e20`; 커밋: `d306df0` (libjoycon2 v0.1.0 vendor) + `c341e20` (모드 14 구현).
- Base: `git merge-base upstream/main refs/audit/pr/343` = `512a406e...` = **upstream/main과 동일, 0-behind / 2-ahead** (`git rev-list --left-right --count` = `0 2`). bmmund/main은 upstream 미러이므로 모든 변경은 이 PR에만 존재.

### Feature (실제 코드 기준)
- **신규 파일**: `OpenPuck/jc2_esb_coex.cpp` (정확히 **521줄** — 계획서 수치 확인), `jc2_esb_coex.h` (11줄), `mode_joycon2_ble.cpp` (440줄), `mode_joycon2_ble.h`, `jc2_pad_mouse.cpp` (267줄), `jc2_pad_mouse.h`, `OpenPuck/src/libjoycon2/` (17개 C/H + LICENSE + NOTICE.md, 7065줄), `tests/joycon2/test_joycon2_mode.cpp` (424줄), `tools/sync-libjoycon2.sh`, `tools/test-joycon2.py`.
- **수정 파일**: `OpenPuck.ino` (+41/-…: `MODE_SUFFIX`에 `'2'` 추가, 모드명 "SWITCH2(joycon2+mouse)", `keepCdc`에 mode 14 예외, `loop()`의 두 측정 블록 모두에서 `g_active->pollRadioCoex()`가 true면 `rfDiagTask()`/`rfLinkTask()` 건너뛰고 coex 스텝 실행), `config.h` (`MODE_SW_JC2 14`, `MODE_MAX 13→14`, `etypeForMode`에 `MODE_SW_JC2→ET_SWITCH`, `PS_MOUSE 3`/`PS_MAX 3` 추가), `controllers.h` (`IController::pollRadioCoex()` 새 virtual, 기본 false), `controllers.cpp` (`case MODE_SW_JC2: return &g_joycon2Ble;`), `haptics.cpp` (아래 참조), `serial_console.cpp` (`JC2_STATUS`/`JC2_PAIR` 명령), `webusb_config.cpp` (필드 102: 페어링 트리거 + L/R grip 펄스), `README.md`, `docs/index.html` (모드 버튼 14, `MODE_NAMES`, JS `etypeForMode` 미러).
- **BLE/ESB 공존 구조** (`jc2_esb_coex.cpp`, `mode_joycon2_ble.cpp::pollRadioCoex`):
  - libjoycon2의 nRF52 LL(`jc2_ll_nrf52.c`)이 `RADIO_IRQn`/`TIMER0_IRQn`을 **priority 0 ISR**로 점유하고(`NVIC_SetPriority(RADIO_IRQn,0)`, `TIMER0_IRQn,0`, `SWI0_EGU0_IRQn,2`), RAM 벡터 테이블(`s_ram_vectors[128]`, 512B, `SCB->VTOR`를 RAM으로 교체, `JC2_NRF52_USE_RAM_VTOR`)을 설치. 모드 진입 시 `NVIC_SetPriority(WDT_IRQn,2)`/`TIMER4_IRQn,2`로 기존 타이머를 BLE보다 낮춤.
  - 라디오 소유권: BLE가 메인. ESB는 BLE 유휴 갭 안에서만 실행 — `jc2_ll_acquire_gap(1350µs)`가 `s_radio_phase==RPHASE_IDLE`이고 모든 active 커넥션의 다음 RX까지 `min_free_us` 이상 남았는지 확인한 뒤 `NRF_RADIO->INTENCLR=0xFFFFFFFF` + TIMER0 COMPARE0/1 인터럽트 마스크로 BLE 라디오 IRQ를 갭 동안 차단하고 `RPHASE_GAP_BUSY`로 표시; `jc2_ll_release_gap()`이 복원. 갭 통계(`jc2_ll_get_gap_stats`: grants/skips/min/avg/max/histogram) 제공.
  - 갭 안에서 `run_slot_in_gap()`: E1 비콘(discovery ch2 / session), bare E3 poll(PID 사이클), 릴레이 플러시(`hapticPopRelayPayload` — PR이 `rfConnFlushRelay`를 `hapticPopRelayFrame`으로 리팩터링해 공용화한 부분), `decode_esb_reply`로 0xF1→`g_in` 디코딩. 폴 간격 `min_interval_us` = game_ready ? (link_up ? 3700µs : 4000µs) : 8000µs → 링크 시 최대 약 270Hz ESB poll. RX 윈도 `max_wait_us` 680/820µs + 주소 미도달 시 380µs 조기 중단, DWT CYCCNT로 µs 계측.
  - `loop()`에서 `pollRadioCoex()`가 true면 `rfDiagTask()`/`rfLinkTask()` 완전 스킵 — 단일 loop 태스크 안에서는 경합 없으나, priority-0 BLE ISR가 갭 밖에서 언제든 선점 가능(설계상 갭 안에는 마스크됨).
- **Joy-Con 2 L/R BLE 에뮬레이션** (`mode_joycon2_ble.cpp` + libjoycon2):
  - 페어링: WebUSB 필드 102 / CDC `JC2_PAIR` / Steam+View 1초 홀드 → `jc2_start_pairing(clear_bonds)`; L+R 80ms 홀드로 advertise 시작. `jc2_proto.c::handle_pairing_15`이 Joy-Con 2 0x15 페어링 응답 구현 — sub 0x04에서 LTK를 **하드코딩된 16바이트 상수 `ltk_b1`(5C F6 EE 79 2C DF 05 E1 BA 2B 63 25 C4 1A 5F 10)와 XOR**하여 저장 (실제 Joy-Con 2 프로토콜에 알려진 난독화 상수), sub 0x02에서 AES-128-ECB 검증. LL 암호화는 BLE LL AES-CCM(`jc2_crypto.c`, HW ECB 가속 사용 가능).
  - 본딩 지속성: `jc2_bond_t`(host_addr, ltk[2], mac) 단일 레코드를 LittleFS `/jc2_bonds.bin`에 `save_bond_fs`/`load_bond_fs` 콜백으로 저장/복원, magic `JC2_BOND_MAGIC`.
  - 자동 재연결: 본딩 시 `adv_use_reconnect[side]=true` → ADV_IND의 Nintendo 0x0553 manufacturer data에 host_addr 포함(`jc2_proto_build_adv`), 본드된 Switch 2만 연결.
  - 입력: `jc2InputFromSlot()`이 `g_in[slot]` → `jc2_input_t`로 변환(버튼 TB_*→JC2_BTN_*, `slotSticks`, IMU는 SC2 프레임→Switch 프레임 회전 + accel /4 (±2g→±8g 스케일), 배터리 %→mV). `task()` 1ms 주기로 `jc2_set_input()`. libjoycon2가 커넥션 이벤트마다 `build_live_input` 콜백으로 Report 0x05/0x07/0x08(버튼+스틱+IMU, R측에 0x38 광마우스 서브리포트) notification 전송.
  - 트랙패드→광마우스: `jc2_pad_mouse.cpp` — `g_padStick[]==PS_MOUSE`로 설정된 패드를 광마우스로(settle 25ms, adaptive LPF, radial hysteresis deadband, click damp, flick coast `g_mFric`, linger 8s, `g_mDiv` 스케일), `jc2EsbCoexPadSampleSeq`로 샘플 시퀀스 동기화.
- **~200Hz 보고 근거**: Switch 2가 요구하는 커넥션 인터벌 **5.0ms (ci=4)** — `jc2_ll_core.c`는 `interval>=4`를 수용("Accept Switch 2's 5.0 ms (interval = 4) as well as standard >= 6"), `interval_us = interval*1250`. 5ms = 200 커넥션 이벤트/초, 이벤트당 1개 입력 notification(`jc2_ll_stage_next_tx`의 `JC2_STAGED_LIVE`) → **약 200Hz 입력 보고**. 모션 타임스탬프는 1250µs(800Hz) 기준(`jc2_proto.c` seq==0 시딩 코멘트). libjoycon2 README도 "5.0 ms (200 Hz) connection interval" 명시. 다만 S140 SoftDevice는 ci<6을 거부하므로 bare-metal LL이 필수 — 이 점이 ble-test와의결정적인 차이.
- **HD Rumble 역전송 (Switch 2 → Joy-Con 2 → SC2)**: **수신/파싱만 있고 OpenPuck으로의 전달은 미구현**. libjoycon2는 `JC2_HDL_VIB_VAL`(0x0012) 및 `JC2_HDL_RUMBLE_CMD_VAL`(0x0016, 17/33바이트 rumble 프레임 + 선택 8바이트 커맨드) 쓰기를 받아 `dispatch_rumble` → `cbs.on_rumble`/`on_rumble_isr` + `rumble_mb[]` 메일박스에 저장(`joycon2.c:71-86,191-213`). 그러나 `mode_joycon2_ble.cpp`의 `jc2_config_default` 뒤 **오버라이드하는 콜백은 `load_bond`/`save_bond`뿐** — `on_rumble` 미등록이므로 rumble 프레임은 수신만 되고 SC2 ESB로 relay되지 않음. 결론: **HD Rumble 역전송 미지원** (라이브러리 수신단까지 구현, 펌웨어 전달단 없음). 계획서 Phase 3 "빠져 있으면 미지원 명시"에 해당.
- **NFC**: PR 전체와 libjoycon2에서 NFC/amiibo 관련 코드 **전무** → **미지원**.
- **모드 시스템**: `MODE_SW_JC2 14`, `MODE_MAX 14`. upstream/main은 `MODE_PS5_AUTH 13`(`512a406`, #342)이라 **ID 충돌 없음**. ripps/main은 `MODE_MAX 12`(13 없음)라 이 PR만 포팅하면 14는 비어 있으나, upstream #342를 함께 포팅하면 13/14가 모두 채워짐. 진입: 패널 버튼 14 / WebUSB 0x03. 종료: coex 디코더가 back4+A chord → `modeSwitchReboot(MODE_STEAM)` (리부트 기반 모드 전환, 기존과 동일). Mode 14는 USB에 게임패드 HID를 노출하지 않고 CDC+WebUSB만 유지(`keepCdc` 예외 처리)하며 USB identity는 057E:2066으로 위장(`begin()`).

### Baseline delta (upstream·ripps 대비)
- `git log --left-right --cherry-mark --oneline upstream/main...refs/audit/pr/343` → `>` 2개뿐, `=` 없음: **어디에도 없는 고유 변경**.
- `ripps/main...refs/audit/pr/343` cherry-mark도 `>`만: ripps에도 동일 구현 없음. `git grep jc2/joycon2 ripps/main` — **0건**. `pollRadioCoex`는 upstream에도 없음(PR이 신설).
- ripps/main과의 파일 충돌: `OpenPuck.ino`, `config.h`, `controllers.*`, `haptics.*`, `serial_console.cpp`, `webusb_config.cpp`, `docs/index.html`, `README.md`는 ripps가 크게 수정한 파일들이라 **ripps 베이스 선택 시 전부 3-way 수작업 필요**. upstream/main 베이스에서는 fast-forward 수준.

### Dependencies
- libjoycon2 v0.1.0 vendor (MIT, `OpenPuck/src/libjoycon2/`, Arduino sketch `src/` 재귀 컴파일로 빌드됨 — Makefile 변경 불필요).
- 베이스에 존재해야 하는 심볼 (모두 upstream/main `512a406`에 존재, PR이 0-behind이므로 보장됨): `tritonTimestamp47Us/Reset`, `OPK_TRITON_REPORT_STATE_TIMESTAMP`, `anySlotLinkUp`, `bondedSlotCount`, `g_connCooldown`, `g_crcps/g_norxps/g_relayps`, `modeSwitchReboot`, `hapticOnReconnect`, `rfConnQueueHapticRelay`, `RWAIT_DISABLED`, `rftx/rfrx`. **ripps/main에서는 이 중 일부가 다를 수 있어 포팅 비용 증가**.
- 하드웨어: nRF52840 (NRF52840_XXAA), HFXO 64MHz, TIMER0/RADIO/SWI0/EGU0 점유, RAM VTOR. SoftDevice 불필요.

### Evidence
- 위 파일들을 `git show refs/audit/pr/343:<path>`로 직접 읽음: `jc2_esb_coex.cpp` 521줄 전체, `mode_joycon2_ble.cpp` 440줄 전체, `haptics.cpp` diff 전체, `jc2_ll_nrf52.c` (acquire_gap/release_gap/remaining_gap, ISR/우선순위, RAM VTOR), `jc2_ll_core.c` (interval 수용, stage_next_tx), `jc2_proto.c` (pairing 0x15, ADV builder, report 0x07/0x08 builder), `jc2_att.c` (GATT 0x0001..0x0030, write 처리), `joycon2.c` (dispatch_rumble, bond 콜백), `jc2_types.h` (콜백 계약, save_bond-in-gap 경고), `jc2_pad_mouse.*`, `tests/joycon2/test_joycon2_mode.cpp` (호스트 테스트 6개: 모드 상수, 버튼/ 매핑, IMU/스틱/배터리, 패드마우스 settle/deadband, click damp/linger/coast, vendor 통합), `tools/test-joycon2.py` (C99/C++17 이중 헤더 게 + UBSan 빌드/실행).
- **CI 연결 없음**: PR은 `.github/workflows/*`와 `Makefile`을 수정하지 않음 — `tests/joycon2`·`tools/test-joycon2.py`는 **CI에 투입되지 않고 수동 실행만 가능**. 펌웨어 자체는 기존 build.yml이 PR head를 빌드하므로 컴파일은 CI가 커버.
- 실기: 전무 (페어링/재연결/장시간 시험 모두 미검증).

### Risks
1. **본딩 저장이 라디오 갭 안에서 LittleFS erase를 유발할 수 있음** — `jc2_types.h`의 계약은 "connected 상태의 save_bond는 ~1ms 이내, 4KB 페이지 erase(약 85ms)는 disconnect 시로 미룸 것"인데, `save_bond_fs`는 `InternalFS.remove` + 파일 재작성(최악의 경우 페이지 erase)을 그대로 수행. 연결 중 페어링 직후 저장이 85ms 갭 점유 → BLE supervision timeout으로 Joy-Con 2 끊김 가능. **최우선 리스크**.
2. **priority-0 RADIO/TIMER0 ISR + WDT를 priority 2로 낮춤** (`NVIC_SetPriority(WDT_IRQn,2)`) — 라디오 ISR이 멈추면 watchdog ISR이 선점 불가 → 기존 8초 watchdog 복구가 mode 14에서는 무력화될 수 있음. RAM VTOR 점령도 부팅 중 이뤄지나 모드 전환이 리부트 기반이라 복원 불필요(다만 mode 14 상태에서 WebUSB 펌웨어 업데이트 시 `fw_update.cpp`의 NVMC 직접 쓰기가 BLE LL과 충돌 — ble-test의 `bleShutdownForUpdate`에 해당하는 인터락이 #343에는 없음; 업데이트 후 리부트되므로 실는 연결 끊김 수준).
3. **ESB-in-gap 폴 누락**: 갭이 1350µs 미만이면 폴 스킵(`s_gap_skips`) — L+R 동시 연결(각 5ms CI) 시 갭이 좁아 SC2 입력률이 mode 14에서 저하될 수 있음. 설계상 BLE가 우선이며 갭 통계로 계측 가능하나 실측 미검증.
4. **RF 디코딩 ~200줄 중복** (`decode_esb_reply` vs `rf_link.cpp` 3476-3900행) — upstream은 `g_curSlot` 범위 가드, `sizeof(rfrx)` 경계, `onReport45`/`onAuxReport` 디스패치, Steam 숏프레스 remote wakeup 등을 포함하지만 coex 버전에는 없음(mode 14에서는 불필요하지만 **drift 위험**: upstream 디코더가 추후 수정되면 coex 복사본은 따라가지 않음).
5. **HD Rumble 역전송 미연결**(상동) — "지원"으로 오인될 수 있으므로 미지원으로 명시 필요. NFC 전무.
6. **자원**: libjoycon2 정적 RAM 대략 tx_q 32×255B×2링크 ≈ 16.3KB + `s_rx_dma_buf[260]` + RAM VTOR 512B + evt 로그 등 ≈ **약 18-20KB 추가** (정확값은 .map으로 확인 필요), flash는 C 7065줄. nRF52840 256KB RAM에는 맞으나 OpenPuck 본체(OPK_LOG 시 hapLog 80KB 별도)와 합산 검증 필요.
7. **호스트 테스트가 CI 밖** — 회귀 보호 없음.

### Decision
**adopt (독립 모드로 통합)** — 계획서 방침과 동일: mode 14를 독립 모드로 채택하고, RF 경로는 PR이 이미 공용화한 릴레이 인코딩(`hapticPopRelayPayload`)만 수용. 리포트 바디 디코딩 공용화는 실기 검증 후 2단계로. HD Rumble 역전송·NFC는 **미지원으로 명시**.

### Acceptance (사용자 실행 검증 절차 — 모두 현재 미검증)
1. `c341e20` 기준 `make build` 성공 + `.map`로 RAM/flash 여유 확인; `tools/test-joycon2.py` 실행 및 CI 투입.
2. Switch 2에서 WebUSB 필드 102(또는 CDC `JC2_PAIR`)로 L+R 페어링 → `JC2_STATUS`에서 `connR/connL`, `sec=1/1`, `ltk=1/1`, `ci=4` 확인.
3. 60초간 0x000E notification 실측 보고율 ≈ 200Hz (BLE 스니퍼 또는 `JC2_LINK`의 txHz).
4. mode 14 상태에서 SC2가 동시 폴되는지 `JC2_SC2 link=1 pollHz≈200-270` 확인; back4+A로 Steam 모드 복귀 확인.
5. 리부트 후 `/jc2_bonds.bin`으로 자동 재연결(광고에 host_addr 포함) 확인; 1시간 연속 입력/모드 전환/재연결 시험.
6. HD Rumble: Switch 2에서 진동 발생 시 SC2 미진동 **예상 결과(미지원)** — reverse 경로 미구현 확인.
7. 본딩 저장 중 BLE 끊김 여부 관측 (리스크 1 재현 시도).

---

## 2. libjoycon2 (bmmund/libjoycon2, MIT, C99 v0.1.0)

### Source
- `libjoycon2/main` = tag `v0.1.0` = `aef70cb3a4ff42c65b887a62afebdc56895eeea9` ("Initial release v0.1.0"). MIT LICENSE (blob `9402fd8...`) — PR의 `OpenPuck/src/libjoycon2/LICENSE`와 **동일 blob 확인**.

### Feature
- `src/` 17개 파일: `jc2_types.h` (GATT 핸들/커맨드/ `jc2_input_t` / `jc2_bond_t` / 콜백 계약), `joycon2.c/.h` (디바이스 파사드, dual-side ADV/reconnect FSM, rumble 메일박스, bond flush), `jc2_proto.c/.h` (커맨드 0x01..0x18 파서, 0x15 페어링 crypto, 0x0553 ADV, Report 0x05/0x07/0x08, SPI flash 에뮬레이션), `jc2_att.c/.h` (측별 48속성 GATT 0x0001..0x0030 + ATT 서버), `jc2_ll_core.c/.h` (BLE 5.0 LL: CONNECT_IND, CSA#2, DLE 251B, 2M PHY, ARQ, L2CAP 재조립), `jc2_crypto.c/.h` (SW AES-128-ECB + LL AES-CCM), `jc2_ll_nrf52.c/.h` (nRF52840 bare-metal RADIO+TIMER0+PPI priority-0 스케줄러, priority-2 SWI0 하위 절반(bottom half), RAM VTOR, ECB/RNG 포트, **coex gap API**), `jc2_ll_loopback.c/.h` (호스트 테스트용 loopback 백엔드), `jc2_port.h`, `jc2_ll.h`.
- 범위: Joy-Con 2 L+R **peripheral 에뮬레이션** + 광마우스 + 갭 공존 API. BLE **central/host**는 범위 밖 (그건 upstream ble-test의 영역).
- CI: upstream 저장소 자체에 `.github/workflows/ci.yml` (C99 `-Wpedantic -Werror` + C++17 헤더 게이트 + UBSan loopback E2E). OpenPuck PR로 들어와서는 CI 미연동.

### Baseline delta
- PR `d306df0`이 `OpenPuck/src/libjoycon2/`에 vendor. 17개 파일 전부 `libjoycon2/main:src/*`와 **blob SHA 동일 확인** — 무수정 vendor. `NOTICE.md`에 upstream URL, pinned v0.1.0/`aef70cb`, 벤더링 날짜, MIT 고지, 재동기화 방법(`tools/sync-libjoycon2.sh`) 명시. AGPL-3.0 프로젝트에 MIT vendor는 가능하며 저작권/라이선스 고지(NOTICE.md + LICENSE) 유지 요건 충족.

### Dependencies
- nRF52840 전용 백엔드(`jc2_ll_nrf52.c`)는 `NRF52840_XXAA && !JC2_HOST_TEST` 가드. Arduino 스케치 `src/` 하위 재귀 컴파일으로 별도 Makefile 수정 없이 빌드. HFXO 64MHz 사용, TIMER0 점유.
- 자원: 위 §1 Risks 6 참조 (정적 RAM 약 18-20KB 추정, .map 검증 필요).

### Evidence
- `git ls-tree libjoycon2/main`, README(아키텍처 표/설계 원칙), `src/*.c/h` 직접 열람, blob SHA 비교, `tools/sync-libjoycon2.sh`/`NOTICE.md` 열람.

### Risks
- v0.1.0 "Initial release" 단일 커밋 — upstream 변경 이력 1개뿐이라 회귀 이력 없음. save_bond-in-gap 계약 미준수 리스크는 OpenPuck 측 콜백 구현에 있음(§1 Risks 1).
- RAM VTOR + priority-0 ISR 점유는 펌웨어 전역에 영향 (§1 Risks 2).

### Decision
**adopt** — MIT vendor 그대로 수용, `LICENSE`+`NOTICE.md` 유지, `tools/sync-libjoycon2.sh`로 추적. 단, OpenPuck 측 `save_bond_fs`를 "connected 중 erase 회피" 계약에 맞게 수정 조건부.

### Acceptance
- `tools/test-joycon2.py` CI 투입; vendor blob이 `aef70cb`와 일치 유지; 라이선스 고지 파일 존재 확인; 빌드 .map 자원 검증.

---

## 3. upstream/ble-test (WIP, 2026-07-05)

### Source
- `upstream/ble-test` = 단일 커밋 `5681908` "BLE" (2026-07-05), base `a60a5d1` (2026-07-04) — **현재 upstream/main보다 약 4.5개월 뒤처진 stale base**, 미병합 WIP.

### Feature
- 정반대 방향: S140 **SoftDevice central**로 BLE 게임패드를 *입력 소스*로 연결(`ble_host.cpp` 962줄: 스캔/페어링/본딩/HID 구독 → `g_in` 합성 0x45 → `g_active->onReport45`), `rf_timeslot.cpp` (151줄) SoftDevice 라디오 타임슬롯으로 ESB와 공존, `drv_xinput_ble.cpp`, 패널 UI. Makefile에 LFCLK RC variant 추가 (클론 보드용).

### Baseline delta / #343과의 관계
- 코드 공유 **없음** (방향·스택 모두 다름): ble-test는 SoftDevice+S140 (ci≥7.5ms만 허용 → Joy-Con 2의 5ms peripheral 역할 **불가**), #343은 bare-metal LL (ci=4 가능). 공존 철학만 유사: ble-test는 "ESB가 타임슬롯을 요청하며 radio를 빌림", #343은 "BLE가 메인, ESB가 갭을 빌림" — **#343의 갭 API가 반대 방향 문제에 그대로응용 가능**.
- 유일하게 재사용 가치 있는 개념: `bleShutdownForUpdate()` — SoftDevice/BLE 활성 상태에서의 NVMC 직접 쓰기 금지 → 펌웨어 업데이트 전 BLE 종료 인터락. #343에는 이 인터락이 없음(§1 Risks 2).

### Decision
**defer (참고용)** — M3와 무관. 나중에 "BLE 게임패드를 입력으로" 기능(M4 이후)이나 펌웨어 업데이트 인터락 패턴 도입 시 재검토. stale base라 통째 포팅은 비추.

### Acceptance
- 해당 없음 (현 단계). 추후 채택 시 현재 main 대비 rebase 비용 평가.

---

## 4. crazynoob458 포크 — "Switch 2" 구현 (계획서 밖 발견)

### Source
- `auditforks/crazynoob458` head `3f07eb6`, fork-only 54커밋/44파일, merge-base `0020aa6` (2026-10-13) = **upstream 1-behind** (유일하게 없는 upstream 커밋이 `512a406` mode 13 PS5 auth).

### Feature (실제 코드 기준)
- **USB Switch 2 Pro Controller 에뮬레이션** (`mode_switch_pro2.cpp` 1511줄, `MODE_SW_PRO2 13`): 057E:2069, byte-exact HID/config descriptor (static_assert로 크기 고정), IF0 HID + IF1 vendor bulk + IF2-4 Nintendo audio shape, Report 0x09 (쿼터니언+Q16.16 accel 30B 모션) / 0x05 (raw IMU), vendor 플래시 커맨드 (multi-packet 128B, `SW2_FLASH_175000` 등 factory calibration), IMU 레지스터 0x0A, **동일한 0x15 페어링 XOR 상수**가 등장 (line 715: `ba 2b 63 25 c4 1a 5f 10` = ltk_b1 후반부).
- "haptics" 커밋군: Switch 2 Pro/Switch Pro HD rumble **수신→SC2 relay** (`hapticSwitchHd`, `haptics.cpp` +2427줄 — ripps 계열과 중복), per-type grip strength/limiter, 패널.
- "grip pin" (`2da0fe6`): config의 Switch 2 grip 입력 GPIO 핀 기본값 5/6 → 21/22 마이그레이션 마커.
- **BLE는 전혀 없음** — fork-only diff에서 `grep -w BLE` 0건. 즉 **#343의 경쟁 상수 보완재**: "Switch 2에 USB로 Pro 컨트롤러로 연결" vs "#343: Switch 2에 BLE Joy-Con 2로 연결".

### Baseline delta
- `git diff upstream/main...auditforks/crazynoob458` 44파일: `mode_switch_pro2.cpp` 외에 `haptics.cpp`(+2427), `config.*`, `puck_hid.cpp`, `rf_link.cpp`(+424), `webusb_config.cpp`, `docs/index.html`, `mode_ps5_audio.cpp` 등 **핵심 파일 대다수 점유** — ripps/main의 햅틱 스택과도 중복/충돌 (워커 B 영역).
- **모드 ID 충돌**: 포크는 `MODE_SW_PRO2 13` 사용. upstream/main은 13 = `MODE_PS5_AUTH` → **포팅 시 13→15로 재번호화 필수** (기존 값은 함부로 재번호화하지 않는다는 계획서 원칙 아래, 새 구현을 15로).

### Dependencies / Risks
- 베이스 1-behind + 핵심 파일 다수 변경 → 포팅 비용 큼. clang-format 커밋 다수(스타일은 양호), CI에 newswitch2 브랜치 트리거 추가. 코드 품질은 설명과 일치 (byte-exact descriptor 등 실전 캡처 기반).
- `hapticSwitchHd` (Switch 2 HD rumble → SC2 relay) 개념은 #343의 미구현 역전송 rumble 과제에 재사용 가능한 유일한 재료 — 다만 해당 코드가 대형 수정을 거친 haptics.cpp 안에 있어 선별 추출 필요.

### Decision
**defer (M3 범위 밖), partial-port 후보 (M4 "Switch 2 USB Pro2 모드")** — mode 14(BLE)와 별개 모드로, 13→15 재번호화 + haptics 선별 추출 조건. M3 달성에는 영향 없음.

### Acceptance
- 추후 채택 시: 모드 번호 재할당, `mode_switch_pro2.cpp` 단독 추출 가능 여부, haptics 충돌 해소(워커 B와 협의), 실기 Switch 2 USB 인식 시험.

---

## 5. RF 디코딩 중복: jc2_esb_coex.cpp vs rf_link.cpp

### 공통화 **가능** (동일 의미, 순수 함수)
- Report 0x45/0x42/0x47(OPK_TRITON_REPORT_STATE_TIMESTAMP) 바디 → `g_in[slot]` 디코딩: 양쪽 모두 `triton.h`의 `btnsOf/s16off/trigU8/imuFrom45/tritonTimestamp47Us/Reset`를 **같은 오프셋**으로 사용. 이 부분은 `triton.cpp`에 `tritonDecodeInputReport(slot, rep, tlen)` 같은 순수 함수로 추출 가능.
- 0x43 배터리 TLV, F2 disconnect 처리(memset g_in, `g_connReplyMs=0`, cooldown), RSSI 갱신, `hapticOnReconnect`, Steam+Y 파워오프 chord, E1 비콘 프레임 포맷, E3 bare poll + PID 사이클.
- **이미 공용화된 것**: 릴레이 프레임 인코딩 — PR이 `rfConnFlushRelay`를 `hapticPopRelayFrame`으로 빼고 `hapticPopRelayPayload()`를 export; coex가 이를 재사용.

### 공통화 **불가/위험** (BLE 타이밍 악화 없이는)
- 라디오 TX/RX 프리미티브: coex의 `bare_poll_once`는 380µs addr-abort + DWT µs계측 + 680/820µs 윈도(갭 한정)인데 반해 upstream `rfConnTx`는 `g_rxWin` 2000µs로 자유 실행 — 갭 안에서는 절대 긴 윈도를 쓸 수 없어 **같은 코드를 쓰면 BLE 앵커를 놓침**.
- 폴 스케줄: coex는 3.7-8ms 간격 + 갭 가용성(§1)에 종속, upstream은 `g_pollUs=4000` 고정 — 통합하면 ESB 모드가 BLE를 침범.
- fresh 중복제거/통계 소유권: coex는 자체 `prev_rep_rid/seq`, `win_*` 카운터 사용 (upstream의 `g_lastSeq/g_lastInputRid`, `g_stNew`와 별개) — 실행 컨텍스트가 달라 단일화하면 모드별 통계가 섞임.
- 부수효과: upstream은 Steam 숏프레스 remote wakeup + `onReport45`/`onAuxReport` 디스패치가 있지만 coex에는 없음(mode 14에서는 불필요). chord 처리도 다름 (coex는 back4+A→MODE_STEAM 명시적).

### Decision
**partial-port**: 단기 — 릴레이 인코딩 공용화만 수용(PR 내 이미 완료). 중기 — 실기 검증 후 report-body 디코딩만 `triton.cpp`로 추출. 라디오 프리미티브·스케줄·부수효과는 **의도적으로 분리 유지** (계획서 4.1 "BLE 모드에 기존 ESB 채널 정책을 그대로 적용하지 않는다"와 일치).

---

## 요약 및 권고

### 분류 결과

| 후보 | refs / SHA | 분류 | 근거 |
|---|---|---|---|
| PR #343 mode 14 (Joy-Con 2 BLE + 광마우스 + ESB 공존) | `refs/audit/pr/343` `c341e20` (+`d306df0`) | **adopt** (독립 모드) | upstream 0-behind, cherry-mark `>` only, ripps에 중복 없음; mode 14는 upstream 13(PS5 auth)과 충돌 없음 |
| libjoycon2 v0.1.0 vendor | `aef70cb`, PR 내 blob 동일 | **adopt** (MIT, LICENSE+NOTICE 유지) | 무수정 vendor 확인, sync 스크립트 존재 |
| HD Rumble 역전송 (Switch 2→SC2) | `joycon2.c dispatch_rumble`만 있고 `on_rumble` 미등록 | **미지원 명시** (추후 개발) | `mode_joycon2_ble.cpp`가 load/save_bond만 등록 |
| NFC | — | **미지원** | 코드 전무 |
| RF 디코딩 공용화 | `jc2_esb_coex.cpp` vs `rf_link.cpp` | **partial-port** (릴레이 인코딩만 선반영, report-body는 검증 후) | §5 |
| upstream/ble-test | `5681908` | **defer** (참고) | 반대방향(SoftDevice central), stale base 2026-07, ci≥7.5ms라 JC2 불가; fw-update 인터락 패턴만 가치 |
| crazynoob458 Switch 2 (USB Pro2) | `3f07eb6`, fork-only 54 | **defer / M4 partial-port 후보** | BLE 아님(USB 057E:2069), 보완재; mode 13이 upstream PS5_AUTH와 충돌 → 15로 재번호화 필요; haptics.cpp가 ripps와 중복 |
| #343 호스트 테스트 CI 투입 | `tests/joycon2/`, `tools/test-joycon2.py` | **adopt (CI 추가)** | 현재 workflow/Makefile 미변경이라 수동만 가능 |

### M3 달성 경로
1. 베이스 확정 후 `c341e20`을 기능 단위로 포팅 (config/controllers/OpenPuck.ino → haptics 리팩터 → libjoycon2 vendor → mode_joycon2_ble/jc2_pad_mouse/jc2_esb_coex → webusb/serial/panel).
2. 포팅 직후 **HD Rumble 역전송·NFC 미지원**을 문서·패널에 명시.
3. save_bond_fs를 "connected 중 flash erase 회피" 계약으로 수정 (우선순위 최상).
4. report-body 디코딩 공용화는 실기 검증 후 2단계.
5. Gate: §1 Acceptance의 실기 절차 (페어링/ci=4/200Hz 실측/공존 폴/재연결/1시간).

### 예상 충돌 파일 (계획서 5절 CONFLICT_MATRIX 입력용)
- `OpenPuck/OpenPuck.ino` — loop() 게이팅, keepCdc, MODE_SUFFIX/모드명: ripps와 3-way 필요.
- `OpenPuck/config.h` — MODE_SW_JC2=14, PS_MOUSE: upstream이면 clean, ripps는 MODE_MAX=12라 13(#342) 선반영 후 14 추가; crazynoob458은 13 사용 → 15로.
- `OpenPuck/controllers.{h,cpp}` — `pollRadioCoex` virtual: ripps의 IController와 병합.
- `OpenPuck/haptics.{cpp,h}` — `hapticPopRelayFrame` 리팩터 + `hapticPopRelayPayload` export + modeWantsImu: ripps/#238/#346과 충돌 가능 (워커 B와 협의).
- `OpenPuck/rf_link.cpp` — 직접 수정 없음, 단 coex의 디코딩 중복은 **유지** (공용화는 report-body만).
- `OpenPuck/webusb_config.cpp` (필드 102), `serial_console.cpp` (JC2_*), `docs/index.html`, `README.md` — 소규모.
- `OpenPuck/src/libjoycon2/` — 신규, 충돌 없음. `tests/joycon2/`, `tools/*` — 신규.

### 베이스 선정에 대한 이 영역의 근거
- **upstream/main (`512a406`) 베이스 권고**: #343이 정확히 그 위에 0-behind/2-ahead로 쌓여 있어 cherry-pick·기능 단위 포팅이 trivial; coex 코드가 의존하는 심볼(`tritonTimestamp47*`, `g_connCooldown`, `anySlotLinkUp` 등)이 upstream 기준으로 존재; mode 14가 비어 있고 mode 13(PS5 auth)도 이미 거기 있어 번호 충돌 없음. ripps/main 베이스로 가면 MODE_MAX=12라 13(#342)을 먼저 올려야 하고, `haptics.cpp`/`OpenPuck.ino` 등 동일 파일이 168파일 분기와 3-way 병합 필요 — M3 한정으로는 비효율. ripps의 햅틱 스택(M1/M2)은 그대로 별도 포팅.
- crazynoob458는 베이스와 무관하게 "13→15 재번호화"만 이슈.

### 최대 리스크 (Top 2)
1. **연결 중 본딩 저장의 flash erase가 BLE 갭(≥1500µs) 안에서 85ms 점유 → Joy-Con 2 supervision 끊김** (`save_bond_fs` vs `jc2_types.h` 계약 불일치) — 실기 전 코드 수정 권고.
2. **priority-0 BLE ISR + WDT priority 하향 + RAM VTOR 점령**으로 mode 14의 기존 watchdog/장애 복구 경로가 약화되고, 펌웨어 업데이트 시 NVMC 직접 쓰기 인터락 부재 — 장시간 실기 시험으로만 확인 가능 (현 미검증).
