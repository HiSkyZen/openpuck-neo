# 0001 — RF 채널 복구 수렴 분석: (A) upstream #273 `d2f7581` vs (B) ripps 자체 구현

- 작성: 통합 프로젝트 RF 수렴 분석 (읽기 전용 git 분석, 펌웨어 수정 없음)
- 범위: `d2f7581` (PR #273), `1db59dd` / `8326070` / `a752b06` (ripps), `5d0d3b2` (refs/audit/pr/332), `8579087` (refs/audit/pr/267)
- 로컬 게이트: `make build` on integration HEAD = **PASS** (exit 0, flash 191080 B / 23%, RAM 53672 B / 22%)

## 0. 결론 요약 (TL;DR)

**(A)와 (B)는 별개의 구현이 아니다.** `d2f7581`의 `rf_link.h`·`rf_journal_layout.h`는 `1db59dd`와 **바이트 동일**(CRLF-only 제외), `rf_link.cpp`는 4347줄 중 **42줄만** 다르고 그마저 복구 코드가 아닌 ripps 전용 기능(터치패드 래치, `lastPollReplied` 텔레메트리 우선순위)이다. 두 구현의 복구 코어는 ixelyth 계열의 동일 작업물이며, (B)는 그 위에 채널 마스크/저널 format 3→4/저널 클리어/패널 채널セット UI를 **추가한 상위집합**이다. 따라서 (A) 전체 포팅은 복구 기능상 이득이 0이고 충돌 비용(10파일/106 헝크)만 발생한다. **권고: (i) (B) 유지 + (A)의 delta 선별 포팅 — 실질적 delta는 없음 — 후속 PR #332만 (B) 위에 리베이스.**

## 1. 두 구현의 구조 비교

### 1.1 공통 코어 (A ≡ B, 출처 동일)

| 영역 | 심볼/구조 (양쪽 동일) | 비고 |
|---|---|---|
| 핸드오프 상태 머신 | `RfChannelHandoffState`: `RF_CH_IDLE/HOP_PENDING/QUIET_DWELL/ACQUIRE/ROLLBACK_QUIET_DWELL/ROLLBACK_ACQUIRE` (`g_rfChHandoffState`) | 중립 게이트 + 실패 시 롤백 |
| 코호트(다중 컨트롤러) 복구 | `RfChannelGroupPhase` (`RF_GROUP_*`, `g_rfChGroupActive`, `rfChannelGroupBegin/Task`) | 단일 채널 공유, 코호트 단위 조정 |
| 자동 복구 트리거 | `rfLinkQualityTask()` → `rfCohortQualityWindow()`: 1 s 윈도우(`RF_LINK_QUALITY_WINDOW_MS`), 성공률 < 550‰(`RF_LINK_QUALITY_BAD_SUCCESS_PERMILLE`) 연속 악화 시 `rfChannelRecoveryRequest()` → `rfHopTo(g_recoveryTargetChannel)`, 쿨다운 `RF_RECOVER_MS`=2000 ms | PR #332가 "55% 3초"로 언급하는 그 로직 |
| 채널 선택 정책 | `rfChannelHistoryDesignation()` (`RF_CHANNEL_GOOD/POOR/MIXED/UNEXPLORED`, worst<55→POOR), `rfChannelHistorySelectGoodPrior()`, `rfChannelHistorySelectUnexplored()` | (A) 14풀 인덱싱 vs (B) 39후보 인덱싱 (차이점은 §3) |
| 스캔/서베이 | `rfAmbientMeasureChannel()` (RSSI 샘플링, `sampleUs`), `rfAmbientSurveyTask()`, `RfAmbientSurveyFailure` | 동일 |
| 저널 빌더 | `RfJournalBuilderPhase` (IDLE/SURVEY/HOPPING/SETTLING/MEASURING/BETWEEN/SELECTING/FINAL_HOP/SAVING/PAUSED/COMPLETE/CANCELED/FAILED), `rfJournalBuilder*()` | 동일 |
| 저널 물리 레이아웃 | `rf_journal_layout.h` **동일**: 2 page × 4096 B @ `0x86000` (`OPK_RF_JOURNAL_BASE`), 앱 이미지 하한/업데이트 데이터 상한 바깥, `--section-start=.rf_journal_guard=0x86000` | Makefile 동일 استخراج |
| 저널 쓰기 | `rfChannelJournalStep/MaybeCollect/StartWrite/FinishWrite/ProgramWord/ErasePage`, NVMC 직접 제어 + SoftDevice 동시성 고려 `g_channelJournalSoftDeviceEnabled` | 동일 |
| WebUSB 노출 | 상태 blob 필드 97..101 (97=status req, 98=ambient survey, 99=hop, 100=startup channel `saveRfStartupLastGoodChannel`, 101=builder start/cancel), 전용 `0xAD` 프레임, v22 append-only 마커 `p[196]=0x52` (`p[181]`은 Steam-Machine 토글 유지) | 동일 |
| 시리얼 콘솔 | `HOP a->b` (`rfHopTo`), adaptive recovery 토글 | 동일 |

### 1.2 (B)만의 확장 (ripps 후속 커밋)

| 기능 | 커밋 | 핵심 심볼 |
|---|---|---|
| User-selectable recovery channel set | `8326070` | 39후보(짝수 4..80), `g_rfChannelMask`(39비트, cfg.bin tail에 LE 5바이트 영속, 구 cfg는 0xFF→`RF_CHANNEL_MASK_DEFAULT` 14채널로 폴백), `rfRecoverySetChannelMask()`, `rfChannelMaskValid()`, `rfRecoveryChannelEnabled()`, `rfRecoveryDefaultChannel()`, WebUSB op `0x2B`, `0xAD` v2 (행 페이징=field 97), protocol v29 |
| 저널 format 3→4 + v2 import + 공존 | `8326070`, `5f17c1d` | `RF_CHANNEL_JOURNAL_FORMAT 4u`, `rfChannelJournalImportV2()`, `rfChannelJournalReadValidV2()`, `rfChannelJournalCopyRows()`, `rfChannelJournalSkipErasedWords()` (format별 stride 분리, 상호 미간섭) |
| 저널 클리어 | `e2ec7e7` | `rfRecoveryRequestJournalClear()`, WebUSB field 113, factory-reset 빌드도 저널 소거 |
| 패널 채널 UI | `8d64c50`, `f961deb`, `ff76db6`, `4e1941d` | 채널セット 선택, 테이블에서 채널 토글, poor 채널 비활성화, 백업에 채널セット+히스토리 스냅샷 |
| 호스트 논리 테스트 | `8326070` | `tests/rf_channel_set/run.py` — 실제 마스크/저널 코드를 호스트에서 컴파일해 v2 import·format 공존 검증 |

## 2. 계보 추정 (lineage)

근거:

1. `git show d2f7581:OpenPuck/rf_link.h` vs `git show 1db59dd:OpenPuck/rf_link.h` → **동일** (225줄, CRLF 외 무차이). `rf_journal_layout.h` 동일. `radio.cpp/h`, `serial_console.cpp`, `fw_update.cpp`, `ARCHITECTURE.md` 동일.
2. `rf_link.cpp` diff = 42줄 (`0xEDB88320` 포맷팅 1줄, 터치패드 래치 `chPadLatched` ~30줄, `lastPollReplied` 텔레메트리-우선 ~11줄) — **모두 ripps 전용 비복구 기능**.
3. `d2f7581` 커밋 메시지: "Reconcile the **hardware-validated RF recovery work** with current upstream main", `Co-authored-by: ...ixelyth...`. ixelyth는 PR #267(`8579087`) 작성자.
4. `rf_journal_layout.h`를 건드린 커밋은 전체 이력에서 **정확히 2개**: `1db59dd` (ripps, 2026-09-06) 와 `d2f7581` (Edgar+ixelyth, 2026-10-13, PR #273).
5. ixelyth 명의 커밋 중 복구 코어를 담은 것은 이 저장소에 없음(rf_timing만) → 원본은 오프레포 브랜치.

판정: **독립 병진 개발이 아니라 동일 작업물의 두 수용**. ixelyth 계열의 RF 복구 작업물이 존재했고, ripps가 먼저 자사 베이스에 반영(`1db59dd`, 09-06), 동일 작업물이 upstream main에 reconcile되어 PR #273(`d2f7581`, 10-13)으로 병합된 것이다. "ripps가 ixelyth의 작업을 선반영했는가/반대인가"에 대한 답: ripps 쪽이 **시간상 선제 수용**, #273은 동일 코드의 upstream 이식이며 그 과정에서 베이스 차이만큼 파일 단위 diff가 생겼다(config 36, webusb 222, haptics 259, ino 83, puck_hid 55, Makefile 27 diff-lines — 모두 reconcile 베이스 차이).

## 3. Delta 목록 (심볼 단위)

### 3.1 (A) `d2f7581`에만 있고 (B)에 없는 것 — 복구 기능 기준 **거의 없음**

| 심볼/기능 | 위치 | 실체 |
|---|---|---|
| `rfChannelHistoryPoolIndex()` | A rf_link.cpp:811 | 고정 14풀 인덱싱 — (B)의 마스크 기반 인덱싱(`rfRecoveryChannelIndex/At/IndexEnabled`)으로 **대치됨**, 기능 공백 아님 |
| WebUSB 복구 심볼 | A webusb_config.cpp | `comm` 비교 결과 A-only **0개** (B가 `g_rfChannelMask`, `rfRecoverySetChannelMask`, `rfRecoveryRequestJournalClear`를 추가로 가질 뿐) |

(A)의 나머지 diff(17파일 중 config/haptics/puck_hid/ino/Makefile/index.html)는 **upstream main과의 reconcile 산물**(Triton/SDL #271, PlayStation #272, Steam Machine #242 등 베이스 기능)이지 복구 기능이 아니다. 베이스는 ADR-0001에서 ripps/main으로 уже 결정되어 추가 논의 불필요.

### 3.2 (B) ripps/main에만 있는 것

`g_rfChannelMask` + `rfRecoverySetChannelMask/rfChannelMaskValid/rfRecoveryChannelEnabled/rfRecoveryDefaultChannel/rfRecoveryIndexSelectable`, `rfRecoveryRequestJournalClear`, `rfChannelJournalImportV2/ReadValidV2/CopyRows/SkipErasedWords`, `rfJournalBuilderSeek`, journal `FORMAT 4`, WebUSB op `0x2B` + `0xAD` v2 + field 113, 패널 채널세트 UI 4종, `tests/rf_channel_set/`, plus ripps 베이스 고유 복구 주변 수정(`5fa2ea1` startup-channel cfg 충돌 수정, `0e4b912` fading slot 폴레이트).

## 4. TIMER3 / PPI 13-16 리소스 소유권

| 사용자 | TIMER3 | PPI | 비고 |
|---|---|---|---|
| PR #267 `8579087` `rf_timing.cpp` (신규 200줄) | **소유**: 16 MHz, PRESCALER=0, 32-bit, CC[0..4] 캡처 | **소유**: ch 13(READY)/14(ADDRESS)/15(PAYLOAD)/16(END) | 이 커밋에만 존재, integration 트리 **부재** |
| (A) `d2f7581` rf_link.cpp:1334-1346 | **읽기 전용**: `rfChannelJournalTimerReady()`(MODE/BITMODE/PRESCALER==0 확인), `TASKS_CAPTURE[5]`/`CC[5]`만 사용 | 미사용 | 주석: "CC[0..4]와 PPI13..16은 건드리지 않는다; 타이머 미설정 시 offline로 fail-closed" |
| (B) working tree rf_link.cpp:1500-1518 | (A)와 **동일** (읽기 전용, CC[5]) | 미사용 | 동일 fail-closed 설계 |
| integration HEAD 전체 | `git grep NRF_TIMER3 HEAD` = **rf_link.cpp 하나뿐**, 초기화 코드 없음 (`TASKS_START`/`PRESCALER=` 지정: 0건) | PPI 13-16 사용 **없음** | |

감사 A의 위험은 **현재 integration 트리에서는 실현 상태가 다르다**: TIMER3를 16 MHz로 기동하는 주체(rf_timing)가 없으므로 `rfChannelJournalTimerReady()`는 부팅 후 false일 가능성이 높고, 저널 쓰기 시간 계측은 offline 경로로 fail-closed된다(기능 저하, 크래시 아님 — 설계상 의도된 fallback). (A)와 (B) 모두 동일하게 이 함정에 걸려 있으므로 수렴 선택과 무관하게, 추후 #267의 rf_timing을 포팅하면 TIMER3/PPI 13-16 경합이 발생하며 이때는 저널이 CC[5]만 빌리는 현 설계가 유일한 공존 해법이다.

## 5. PR #332 (`5d0d3b2`) — 어느 구현 위에 설계됐나

- `git merge-base --is-ancestor d2f7581 5d0d3b2` = **YES** → #332는 (A) #273 **직계 위**에 설계 (base `0020aa6` = upstream/main 1-behind). `1db59dd`는 ancestor 아님.
- 구성: 11파일 +2020. 신규 `hitch_policy.{h,cpp}` 521줄 (HP_HITCH_MS=40, HP_Z=1.5 Poisson, **HP_CH_COUNT=39 하드코딩**, 단일 컨트롤러만), `link_stats.{h,cpp}` 314줄, rf_link.cpp **+112줄/4 헝크** (`hitchNotePoll`/`linkStatsPoll`을 `rfConnStep`에, `hitchTask()`를 `rfLinkTask`에), rf_link.h +3 (`rfHitchPolicyState`), WebUSB op `0x29`(0xB5 응답)/`0x2A` 리셋, 마커 `p[197]`, 패널 +239줄, `tools/hitch-sim` 701줄.
- (A)에 대한 의존 심볼: `rfHopTo`, `g_rfChHandoffState`/`RF_CH_IDLE`, `g_rfChGroupActive`, `rfLinkQualityTask` — **모두 (B)에도 존재** (working tree rf_link.cpp:419/434/472/2934). HP_CH_COUNT=39는 (B)의 39후보와 **정확히 일치** (A는 내부적으로도 `RF_RECOVERY_CHANNEL_COUNT 39` 사용, 선택만 14풀).
- (B) 위 적응 필요 목록:
  1. rf_link.cpp 4 헝크 리베이스 — `rfConnStep` 헝크는 (B)의 `lastPollReplied` 변경과 **컨텍스트 충돌** (수동 재배치, ~2줄); `rfLinkTask` 헝크는 `rfLinkQualityTask(); rfAmbientSurveyTask();` 직후라 거의 그대로.
  2. **WebUSB op 충돌**: (B)는 이미 0x29=IMU-on, 0x2A=모션 샘플(0xAF)로 사용 → #332의 0x29/0x2A를 빈 op(예: 0x36/0x37)로 재매핑.
  3. **blob 마커 충돌**: #332는 p[197]을 기능 광고 바이트로 사용하지만 (B)는 p[197]=audioHapticGain, p[198]=audioHaptics 사용 중 → append-only 다음 바이트(예: p[199])로 이전.
  4. hitch 이동은 `rfHopTo()` 경유이므로 (B)의 마스크 정책(`rfRecoveryChannelEnabled`)을 존중할지 결정 — (B)에서는 패널 Hop도 마스크 기반이므로 hitch도 enabled-set으로 제한하는 쪽이 일관.
- 추정 작업량: 펌웨어 5파일(hitch_policy.*, link_stats.*, rf_link.cpp/h, webusb_config.cpp) ≈ +900줄 중 **재작성/재매핑 ~50-80줄**, 패널 별도.

## 6. 충돌 비용 실측 (옵션 ii의 실비용)

`git merge-tree --write-tree HEAD d2f7581` (dry-run, 읽기 전용):

| 파일 | 충돌 헝크 | 비고 |
|---|---|---|
| OpenPuck/rf_link.cpp | **76** (608 충돌줄: ours 437 / theirs 171) | `git show d2f7581 -- OpenPuck/rf_link.cpp | wc -l` = 3377 (stat +3274) |
| OpenPuck/webusb_config.cpp | 11 | |
| OpenPuck/config.cpp | 5 | |
| OpenPuck/radio.cpp | 3 | |
| OpenPuck/rf_link.h | 3 | |
| docs/index.html | 3 | |
| OpenPuck/haptics.cpp | 2 | |
| ARCHITECTURE.md / Makefile / OpenPuck/puck_hid.cpp | 1 each | |
| **합계** | **106 헝크, 10파일** | 원시 diff 17파일 +3974/-127 |

핵심: rf_link.cpp의 76 헝크 중 **대다수는** (A)에도 있고 (B)에도 있는 동일 복구 코드가 위치만 달라 생긴 중복 헝크** (§2) — 해결 규칙 "복구 블록은 (B) 유지"를 정하면 의미론적 해소는 쉽지만, 608줄을 일일이 확인하는 리뷰 비용과 실수 여지가 크다. 그리고 (A)로 교체하면 §3.2의 (B) 고유 기능(마스크/format 4/저널 클리어/패널 UI)이 **사라지는 퇴행**이 발생해 `8326070`+`5f17c1d`+`e2ec7e7`를 다시 포팅해야 한다(+503/-153, 7파일, tests 포함).

## 7. 권고

### 단일 권고: (i) — (B) ripps/main 유지, (A)는 포팅하지 않음 (delta 없음), PR #332만 (B) 위에 리베이스

근거:

1. **기능**: (A)의 복구 코어 ≡ (B) (§2). (A)-only 복구 심볼은 `rfChannelHistoryPoolIndex` 하나뿐이고 (B)의 마스크 설계로 대치됨. (B)는 그 위에 39후보 마스크/format 4/저널 클리어/패널 UI/호스트 테스트까지 **상위집합**.
2. **코드 품질·완성도**: (B)는 `tests/rf_channel_set/run.py`로 마스크·저널 공존을 호스트에서 검증 가능; (A)는 시뮬레이션/테스트 부재. (B)의 저널은 format 간 공존 설계(상호 미간섭)로 (A) format 2 대비 업그레이드 내구성 우수.
3. **충돌 비용**: (ii)는 10파일/106 헝크(608줄 in rf_link.cpp)를 해소하고 그중 복구 블록은 어차피 (B)를 유지해야 하는 모순적 해결이며, 그 후에도 (B)-고유 기능 재포팅이 필요 → **(i) 대비 순손실**.
4. **로컬 게이트 검증 가능성**: (B) 상태에서 `make build` **PASS 실측**(flash 191080 B/23%, RAM 53672 B/22%); (A) 포팅 후 동일 게이트를 다시 통과한다는 보장이 없고 106 헝크 해소 과정에서 회귀 위험만 추가. (B)의 논리 테스트(`tests/rf_channel_set/run.py`)는 별도 실행 없이 CI에서 실행 가능한 구조.
5. **유지보수성**: 단일 구현 유지 = CONFLICT_MATRIX의 "두 벌의 채널 이동 로직 공존 금지" 원칙 충족. #332는 (B)의 심볼을 그대로 쓰므로 (B) 위 리베이스가 자연스러운 다음 단계.

### 작업 규모 추정

| 시나리오 | 파일 | 행 | 비고 |
|---|---|---|---|
| (i) (B) 유지 + (A) delta 선별 포팅 | **0** (복구 delta 없음) | 0 | 베이스 reconcile 관련은 ADR-0001 범위 밖 |
| (i') 추가로 #332를 (B) 위에 얹기 | 5 펌웨어 파일 + 패널 | ~+900 (재매핑 ~50-80줄) | §5의 4가지 적응 |
| (ii) (A) 전체 포팅 | 17 (충돌 10) | +3974/-127 원시, 해소 대상 106 헝크 | + (B)고유기능 재포팅 7파일 +503/-153 |

### 대안 시나리오 (채택하지 않는 이유 명시)

- **(ii) (A) 전체 포팅**: upstream 정통성을 얻지만 복구 기능상 이득 0, 106 헝크 해소 비용, (B) 고유기능 퇴행 후 재포팅, #332가 자연히 얹힘 — 이점은 "upstream와 diff 최소화" 하나뿐이며 ADR-0001이 이미 ripps/main 베이스를 결정했으므로 소용없음.
- **양쪽 공존**: CONFLICT_MATRIX 금지 사항. 두 벌의 `rfHopTo`/핸드오프가 경합하면 롤백 의미가 붕괴된다.

## 8. 포팅/수렴 시 예상 회귀와 실기 검증 항목

(현 권고 (i)에서는 (A) 포팅이 없으므로 (B) 현상 유지 + #332 얹기 기준)

1. **페어링**: ch2 discovery rendezvous(`g_rfCh=2`)와 per-bond 세션 주소(`rfGenSessionAddr`) 불변 확인; E1 keepalive(`g_e1keepalive`)가 공유 "ibex" 주소에서 끊기지 않는지.
2. **재연결**: 저장된 Startup 채널이 마스크에서 비활성화되면 `rfRecoveryDefaultChannel()`(18 또는 최저 enabled)로 부팅하는지; `5fa2ea1` create-as-touch가 startup 채널을 덮어쓰지 않는지.
3. **채널 이동 실패 시 복귀**: `RF_CH_ROLLBACK_QUIET_DWELL → RF_CH_ROLLBACK_ACQUIRE`가 old 채널을 다시 잡는지, 코호트 이동 시 `RF_GROUP_PARTIAL_*` 경로로 부분 실패 컨트롤러가 복귀하는지, `rfRecoveryTargetFailed`/`rfChannelRecoveryCooldownActive`가 재시도를 rate-limit하는지.
4. **저널**: 기존 format 2/3 저널의 v2 import 1회 수행 후 format 4 재작성, 페이지 회수 중 reclaim 충돌 없음; factory-reset 빌드가 저널까지 지우는지(`e2ec7e7`); TIMER3 미기동 시 fail-closed offline 경로로 저하(크래시 없음) 확인.
5. **WebUSB**: op 0x2B 마스크 쓰기가 Builder 실행 중 거부되는지; 0xAD v2 페이징(field 97); #332 얹을 때 op 0x29/0x2A·p[197] 재매핑 후 기존 IMU/오디오 햅틱 기능 무회귀.
6. **#332 실기**: 단일 컨트롤러일 때만 hitch 이동, 40 ms hitch 2회 트리거, 2배 개선 Poisson 경계, futile-hop 백오프, -80 dBm 약신호 시 이동 금지, mode 14(BLE)에서 `rfLinkTask` 자체가 skip되므로 hitchTask도 미동작(수집 공백) — `tools/hitch-sim` 호스트 시뮬레이션 + Wi-Fi 혼잡 환경 실기.
7. **로컬 게이트**: 변경 후 `make build` (현 PASS 기준: flash ≤ 815104 B 여유, RAM 53672 B) + `tests/rf_channel_set/run.py` 호스트 테스트.

## 9. 근거 데이터 (원시 명령)

```text
git show d2f7581 --stat                    # 17 files, +3974/-127; rf_link.cpp +3274
git show d2f7581 -- OpenPuck/rf_link.cpp | wc -l   # 3377
git show 1db59dd --stat                    # 18 files, +4012/-671; rf_link.cpp +3418
diff <(git show d2f7581:OpenPuck/rf_link.h) <(git show 1db59dd:OpenPuck/rf_link.h)   # 동일
diff <(git show d2f7581:OpenPuck/rf_link.cpp) <(git show 1db59dd:OpenPuck/rf_link.cpp) | grep -c '^[<>]'  # 42
git merge-tree --write-tree HEAD d2f7581   # 10 CONFLICT 파일; rf_link.cpp 76 헝크/608줄
git merge-base --is-ancestor d2f7581 5d0d3b2   # YES (PR #332는 A 위에 설계)
git grep -ln NRF_TIMER3 HEAD -- OpenPuck   # rf_link.cpp only (읽기 전용)
make build                                 # exit 0, flash 191080 B (23%), RAM 53672 B (22%)
```
