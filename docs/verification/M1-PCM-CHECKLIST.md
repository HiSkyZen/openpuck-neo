# M1 검증 체크리스트 — Steam 0x88 PCM 햅틱 relay (실기)

- 상태: **미검증** — 이 체크리스트 전 항목 통과 전까지 M1은 "구현됨, 미검증"으로 표기한다.
- 작성: 2026-12-01 (Opus 감사 1의 "M1 조기 검증" 요구에 따라 9커밋 포팅 완주 전 선행 작성)
- 대상: integration 브랜치의 ripps 햅틱 스택 (haptics.cpp 0x88 relay + backlog 2nd flush)
- 계획서 근거: §9 "M1의 PCM 경로를 조기에 검증", §8 검증 전략

## 0. 전제 — 0x88 프로토콜 의미 가설 검증 (최우선)

upstream과 ripps/#346의 해석이 정면 충돌하는 미검증 가설을 먼저 판정한다:
- upstream: "63-byte settings/config reports 0x87/0x88/0x89 are NOT haptics" (relay도 안 함)
- ripps/danielarlt #346: 0x88 = grip PCM 햅틱 스트림 (31+31 샘플 stereo)

**절차 (정품 Puck 기준선)**: `puck_sniffer/`로 정품 Valve Puck + Steam Controller 2 연결 중 RF 트래픽을 캡처한다. 햅틱 이벤트(트랙패드 접촉 진동 등) 발생 시 0x88 프레임이 관찰되고 내용이 PCM 샘플(가청 주파수대 진폭 변화)으로 보이는가?
- [ ] 0x88 프레임이 햅틱 이벤트와 동기 관찰됨 → ripps 해석 지지
- [ ] 0x88이 햅틱과 무관한 시점에만 관찰됨(설정 변경 등) → upstream 해석 지지 — **M1 전체 재검토**
- 기록: 캡처 로그, 프레임 hexdump 5개 이상, 타임스탬프

## 1. PadForge 경로 스트림 테스트 (Windows)

사전 조건: OpenPuck Steam 모드, PadForge(가상 DualSense Full + PCM 출력 활성화), Steam Input의 이중 처리 비활성(HidHide 등), 정품 Puck을 비교군으로 준비.

- [ ] **기본 동작**: PadForge 햅틱 출력 → SC2 실제 진동 발생 (유선 Steam 모드와 RF 모드 모두)
- [ ] **지속 스트림**: 8 kHz PCM 스트림 10분 연속 — 끊김/뒤섞임/과열 소리 없음, 지연 누적 없음
- [ ] **정지 응답**: 스트림 중 정지 명령 → 즉시(체감 < 100ms) 진동 정지. relay ring이 가득 찬 상태에서도 정지가 밀리지 않음 (감사 B 리스크: oldest-evict가 정지/제어를 밀어내는가)
- [ ] **일반 명령 공존**: PCM 스트림 중 일반 rumble 명령과 feature 명령이 정상 전달
- [ ] **입력 회귀 없음**: PCM 재생 중 버튼/트랙패드/자이로 입력 지연·누락 없음
- [ ] **비교**: 동일 파형에서 정품 Puck 대비 진동 강도·선명도 차이 기록 (주관 점수 + 캡처 로그)

## 2. 4 kHz report vs 8 kHz 스트림 구분 (계획서 §Phase 2)

- [ ] 호스트가 4 kHz로 보고(report 기반)하는 경로와 8 kHz 오디오 스트림 경로를 구분해 각각 테스트
- [ ] 4 kHz 경로에서 backlog 2nd flush가 underrun을 일으키지 않는지 (감사 B: 단일 flush는 underrun — ripps 구현의 핵심 개선점 확인)

## 3. USB 유선 경로 (RF 없이)

- [ ] USB 연결만으로 PCM relay 동작 (RF 없는 순수 유선 모드)
- [ ] USB 연결/분리 중 스트림 안정성, 재연결 후 잔여 진동 없음

## 4. 회귀 게이트 (계획서 §8.2 차단 조건 매핑)

- [ ] PCM 지연 누적 없음 (장시간 후 진동-호스트 출력 간 싱크 유지)
- [ ] 일반 입력 latency 회귀 없음 (체감 + 계측 가능 시)
- [ ] 재연결/절전/전원 종료 후 stuck input·잔류 진동 없음
- [ ] 펌웨어 업데이트(WebUSB) 후에도 설정·페어링 보존, PCM 동작 유지

## 5. 로그 수집

- 시리얼 콘솔(OpenPuck/serial_console.cpp) 디버그 출력 활성 방법과 예상 로그 항목을 firmware 측에서 미리 문서화할 것 (Phase 1 포팅 중 `EXTRA_FLAGS` 진단 옵션 확인)
- 실패 시: 증상, 재현 절차, 시리얼 로그, 스니퍼 캡처를 리포지토리 이슈로 첨부

## 판정 기준

- 0.~2. 전 항목 통과 → M1 "실기 검증됨" (Stable 배포 전제 충족의 일부)
- 0.에서 upstream 해석이 맞으면 ripps PCM 엔진의 0x88 처리 재설계 필요 → **즉시 리드에 보고**
- 1., 4.의 회귀 항목은 계획서 §8.2의 Stable 차단 조건 — 실패 시 해당 변경은 integration 병합 불가
