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

1. **M1/M2(햅틱)가 ripps에만 존재한다 (결정적).** upstream `main`에는 0x88 PCM relay, UAC1 USB Audio, HD Rumble가 전무하다(0x80–0x86만 존재, RELAY_MAXP=60). 프로젝트 1순위 목표인 Steam PCM relay와 DualSense USB Audio를 upstream 베이스로 달성하려면 ripps의 햅틱 스택(haptics.cpp 1902줄 + mode_ps5_audio + puck_hid)을 통째로 이식해야 하고, 그 결과물은 ripps/main을 재현하는 것과 같아진다(감사 B).
2. **빌드 시스템의 성숙도.** ripps는 WebUSB 펌웨어 업데이트의 384KB 앱 제약(FWUP_MAX_IMG)에 맞춰 `-Os -ffast-math` + 타이밍 파일 `-O2` pragma opt-in, 미사용 TinyUSB 클래스 제거(~7KB), `_printf_float` 제거(~8KB), `xTaskCreate` wrap 스택 증설을 이미 갖춘다. upstream 기본 빌드는 266KB(32%)로 384KB 제약에 근접하며, 통합 기능을 더하면 초과 위험이 크다(BASELINE.md).
3. **매핑 엔진·저장 신뢰성.** ripps의 remap/btnmap 엔진(3프로필, Lizard 프로필, 원자적 저장 `storageWriteFile`, 테스트)은 단일 엔진 기준으로 최적이며, Koutasora(최신 upstream tip 기반)·silevence·caden PR들이 그 구조 위에 얹는 형태다(감사 D).
4. **UI·배포 체계.** ripps `panel/`(단일 UI 후보)과 nightly/pages CI가 계획서 Phase 5의 Stable/Nightly 분리와 정확히 일치한다(감사 E).
5. **베이스 간 거리 비대칭.** ripps는 upstream 대비 9커밋 뒤처진 것이 전부다. 반대 방향(upstream 베이스)은 239커밋/168파일을 이식해야 한다. 9커밋 포팅은 `ripps/port/upstream-oct13`에서 선례가 있는 ripps가 이미 수행하던 작업이다.

## 반대 의견과 응답

- **감사 A (RF/USB): upstream 베이스 권고** — upstream이 #273/#313/#295/#311을 이미 갖고 ripps의 RF/USB 고유 가치는 소규모 포팅 가능이라는 근거. 응답: #273/#313/#311 등 9커밋은 ripps 베이스로 선별 포팅이 가능하고(6장 목록), 포팅 비용이 햅틱 스택 이식(168파일)보다 훨씬 작다. 채택하되 감사 A가 지적한 **채널 복구 이중 구현**은 단일 정책 수렴을 포팅 선행 조건으로 한다(CONFLICT_MATRIX 1장).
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
