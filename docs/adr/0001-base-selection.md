# ADR-0001: 통합 베이스 선정

- 상태: 승인 (2026-12-01, KST)
- 결정자: Phase 0 리드 (5개 영역 감사 + 베이스라인 빌드 근거)
- 관련 문서: `docs/audit/SOURCES.md`, `BASELINE.md`, `FEATURE_MATRIX.md`, `CONFLICT_MATRIX.md`, 5개 영역 감사 보고서

## 결정

**OpenPuck-Neo의 통합 베이스는 ripps818/openpuck `main`, 고정 SHA `ea8cf8bd0958019ebcbdd16d02e0d4d95217af8d` 로 한다.**

- `integration` 브랜치를 해당 SHA에서 생성하고, Phase 1의 첫 작업으로 upstream 누락 9커밋을 선별 포팅한다.
- upstream 공식 `main`(`512a406e`)은 지속 동기화 기준으로 유지하며, 이후 upstream 변경은 기능 단위로 검토·포팅한다(계획서 7.2절).

## 배경

두 후보를 동일 조건(Windows, arduino-cli 1.6.0, Adafruit nRF52 1.7.0, FQBN `adafruit:nrf52:feather52840`, 각자의 `make build` 기본값)에서 빌드해 베이스라인을 확보했다(BASELINE.md). 양쪽 모두 빌드 성공. 5개 영역(RF/USB, 햅틱, Joy-Con 2, 매핑/설정, UI/보드)을 Mistral Large 4 High 감사 워커가 독립 감사했다.

## 근거 (가중치 순)

1. **M1/M2(햅틱)가 ripps에만 존재한다 (결정적).** upstream `main`에는 0x88 PCM relay, UAC1 USB Audio, HD Rumble가 전무하다 — puck_hid.cpp `handleSet`은 rid 0x80–0x86만 relay(`RELAY_MAXP=60`)하며, 0x87/0x88/0x89는 디스크립터에 OUTPUT으로 존재하지만 설정/config로 취급되어 relay되지 않는다(리드 근거 재확인 [E1][E2]). 프로젝트 1순위 목표인 Steam PCM relay와 DualSense USB Audio를 upstream 베이스로 달성하려면 ripps의 햅틱 스택(haptics.cpp 1902줄 + mode_ps5_audio + puck_hid)을 통째로 이식해야 하고, 그 결과물은 ripps/main을 재현하는 것과 같아진다(감사 B).
   **미검증 전제**: 0x88의 프로토콜 의미는 upstream(config 리포트)과 ripps/#346(grip PCM 햅틱) 해석이 정면으로 상충하며 실기 검증 전까지 가설이다(검증 절차: `docs/verification/M1-PCM-CHECKLIST.md` §0). 가설이 기각되면 M1의 0x88 처리 재설계가 필요하다.
2. **빌드 시스템의 성숙도.** ripps는 WebUSB 펌웨어 업데이트의 384KB 앱 제약(FWUP_MAX_IMG)에 맞춰 `-Os -ffast-math` + 타이밍 파일 `-O2` pragma opt-in, 미사용 TinyUSB 클래스 제거(~7KB), `_printf_float` 제거(~8KB), `xTaskCreate` wrap 스택 증설을 이미 갖춘다. upstream 빌드 체계(-Ofast)는 266KB(32%)로 384KB의 69%에서 출발해 통합 기능 추가 시 제약 초과 위험이 크다(BASELINE.md). ripps 체계는 191KB(23%)로 여유를 갖는다.
3. **매핑 엔진·저장 신뢰성.** ripps의 remap/btnmap 엔진(3프로필, Lizard 프로필, 원자적 저장 `storageWriteFile`, 테스트)은 단일 엔진 기준으로 최적이다. silevence(1-behind)와 caden PR은 ripps 구조와 직접 병합 가능하며, Koutasora(merge-base=upstream tip `512a406`, 리드 실측)의 매핑 기능은 ripps remap 엔진에 적응 포팅하는 형태다(감사 D).
4. **UI·배포 체계.** ripps `panel/`(단일 UI 후보)과 nightly/pages CI가 계획서 Phase 5의 Stable/Nightly 분리와 정확히 일치한다(감사 E).
5. **베이스 간 거리 비대칭.** ripps는 upstream 대비 9커밋 뒤처진 것이 전부다. 반대 방향(upstream 베이스)은 239커밋/168파일을 이식해야 한다. 9커밋 포팅은 `ripps/port/upstream-oct13`에서 선례가 있는 ripps가 이미 수행하던 작업이다.

## 반대 의견과 응답

- **감사 A (RF/USB): upstream 베이스 권고** — upstream이 #273/#313/#295/#311을 이미 갖고 ripps의 RF/USB 고유 가치는 소규모 포팅 가능이라는 근거. 응답: 9커밋은 ripps 베이스로 선별 포팅이 가능하다. **리드 dry-run 실측(2026-12-01, `git cherry-pick -n` 후 즉시 원상복구)**: 충돌 파일 — #273: 10, #296: 6, #270: 5, #342: 3, #295/#308/#313/#311/#314: 각 1 (합계 ~30), #343(Joy-Con 2): 7. 반대 방향(리더 실측 168파일 diff) 대비 한 자릿 수준이다. 단 #273의 rf_link.cpp는 행 단위 충돌 규모가 클 수 있으므로(3274행 증가) 채널 수렴 설계에서 별도 측정한다.
- **감사 C (Joy-Con 2): upstream 베이스 권고(M3 한정)** — #343이 upstream tip 위 0-behind/2-ahead로 쌓여 있어 그 위에서는 직관적 포팅이 가능하다는 근거. 응답: #343의 ripps 베이스 포팅은 38파일 3-way 병합으로 한정되며, mode 14는 두 베이스 모두 번호 충돌이 없다. M3만을 위해 전체 베이스를 뒤집는 것은 M1/M2 비용과 불균형이다. 대신 #343 포팅 시 감사 C의 수정 권고(본딩 저장 중 erase, ISR/WDT 강등)를 선행 반영한다.

## 파급 효과와 조건

1. Phase 1 첫 작업 = upstream 9커밋 선별 포팅(`512a406` #342, `d2f7581` #273, `165c62d` #313, `1585b75` #311, `99c874e` #308, `0020aa6`+#`9f67d7f` #270/#314, `37444c2` #296; `ebeccd5` #295는 실질 포함 여부 재확인).
2. 채널 복구 단일 정책 수렴 전까지 #332(hitch-aware)는 병합하지 않는다.
3. WebUSB blob v31 단일 계보, 모드 번호 체계(#342→13, #343→14, 신규 15+), config 값 충돌(PS_DPAD 계열) 정리를 #342 포팅과 동시에 수행한다.
4. 모든 실기 검증 항목은 미검증 상태로, 정식 Stable 배포의 전제조건으로 남는다(각 보고서의 Acceptance 참조).
5. 컴파일 게이트: 모든 포팅 단계에서 `make build` + 기존 host 테스트 통과. 실패 시 해당 포팅은 분리 브랜치로 격리.

## 롤백

- `integration`은 고정 SHA에서 생성되므로 베이스 재검토 시 브랜치 재생성으로 롤백 가능하다(첫 Stable 배포 전까지 비용 低).
- `sources.lock.json`에 모든 소스가 고정되어 있어 감사 재현이 가능하다.

## 감사 이력

- 2026-12-01 외부 감사 1 (claude-opus-5-5, effort high — `.tools/audit-result-1.txt`, 사본 `docs/audit/external/audit-1.md`):
  - 방향성 보통 / 환각 경미 / 편향 경미~보통 / 집착 심각.
  - 채택: CI 미존재 지적(모든 workflow가 `github.repository` 조건으로 원 소유자 전용 → 우리 저장소에서는 CI가 돌지 않음. "CI에 위임"은 안전망이 아니었음), ADR 표현 정정(위 반영), M1 조기 검증(체크리스트 선행 작성), 9커밋 dry-run 충돌 실측(위 반영), 남은 로컬 테스트 2종을 기지 실패로 고정.
  - 부분 기각: "워커 수치 미검증" 지적 — 168파일·38파일·9커밋 patch-id·merge-base 등 핵심 수치는 리드가 직접 측정한 값임(본문에 표기). 단 #273 rf_link.cpp 행 단위 충돌 규모는 실측 전까지 미확인으로 둔다.
