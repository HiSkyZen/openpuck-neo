# 충돌 매트릭스 (Phase 0 — CONFLICT_MATRIX.md)

- 기준일: 2026-12-01 (KST). 근거: 5개 감사 보고서의 "예상 충돌 파일과 처리 방침".
- 목적: 통합(Phase 1~)에서 파일·식별자 수준의 충돌 지점과 처리 원칙을 사전 확정.

## 1. RF/채널 복구 — 수렴 완료 (0001 분석, 2026-12-01 확정)

| 충돌면 | 관련 구현 | 처리 방침 |
|---|---|---|
| 채널 이동/복구 알고리즘 | ripps 자체 복구(`1db59dd`/`8326070`/`a752b06`) vs upstream #273(`d2f7581`) vs PR #332(`5d0d3b2`) | **단일 정책 = ripps (B) 확정.** #273은 (B)와 동일 계보(상위집합 = B)로 delta 없음 — 전체 포팅 기각. #332는 (B) 위에 리베이스: hop 대상은 `rfRecoveryChannelEnabled()` 마스크 존중, HP_CH_COUNT=39 일치 확인 |
| TIMER3 / PPI 13-16 | #267 rf_timing(트리 부재) vs 저널의 CC[5] 읽기 | 현재 integration 트리에 TIMER3 초기화 주체 없음 — 저널은 fail-closed offline 경로로 동작(크래시 아님). #267 rf_timing 포팅 시점에 소유권 표 재검토. 양 구현 모두 CC[5]만 읽기 전용으로 빌림 — 유일한 공존 해법 유지 |
| `jc2_esb_coex.cpp` RF 디코딩 | `decode_esb_reply()` ≈ rf_link.cpp F1 TLV 디코딩 | 라디오 프리미티브·스케줄 분리 유지. 디코딩 계층만 후속 공용화(M3 이후). 릴레이 인코딩은 이미 공용(`hapticPopRelayPayload`) |

## 2. 햅틱 (감사 B)

| 충돌면 | 관련 구현 | 처리 방침 |
|---|---|---|
| 햅틱 엔진 진입점 | ripps haptics.cpp(1902줄) = 단일 기준 | #238/#303/#346의 햅틱 코드는 미병합. #346은 PROTOCOL.md 0x88=PCM 표 정정만 반영 |
| PCM ring(32) oldest-evict vs 정지/제어 명령 | ripps relay | 정지 명령이 PCM에 밀리지 않는지 실기 시험(10분 8kHz + stop 응답, 1% loss 허용 기준 선정). 계획서 4.2절 큐 정책 요건 대조 |
| usbd 태스크 스택(800B) 내 오디오 처리 | ripps `xTaskCreate` wrap | 통합 후 스택 크기 재확인, RR_LOCKUP 회귀 시험 |

## 3. WebUSB blob/프로토콜 — v31 재설계 (감사 D·E)

| 충돌면 | 관련 구현 | 처리 방침 |
|---|---|---|
| blob 버전 계보 | upstream v22 vs ripps v30 vs #235 v21 vs #290 "v22" | **v31 단일 계보 수립.** append-only(p[197]+), 기존 offset 의미 불변(계획서 4.3절) |
| p[195]/p[196] 점유 | upstream v22: p[195]=rumble style, p[196]=RF marker vs #219(p[195]=g_modeLed), #235(p[195..196]), #290(WB_PAYLEN 200) | 기존 점유 우선. 신규는 p[197]+로 할당 |
| op 코드 공간 | caden 0x26-0x28·0xB4 vs ripps v30 0x2C-0x34·0xB0 vs Koutasora 0x26-0x31·0xB0/0xB4 | 단일 op 할당표 작성 후 재배치. `p[197](WB_CAP)`(caden) vs `p[197](audioHapticGain)`(ripps) 충돌 해소 |
| capability negotiation | 기존 패널(v30) | 신규 기능 노출은 capability 비트로 제어(계획서 4.3절) |

## 4. 모드/설정 식별자 (감사 C·D·E)

| 충돌면 | 관련 구현 | 처리 방침 |
|---|---|---|
| 모드 번호 | ripps MODE_MAX=12 vs upstream mode 13(PS5 auth, #342) vs #343 mode 14 vs #235 MODE_WAKE 10(=upstream MODE_XBOX_OG 10) vs crazynoob458 MODE_SW_PRO2 13 | **모드 번호 체계 단일화**: #342→13, #343→14 유지(계획서: 기존 값 함부로 재번호화 금지), #235는 15+로 재번호화, crazynoob458 SW_PRO2는 15+로. 모드 테이블 + 문서 동기화 |
| config 값 충돌 | caden `PS_DPAD=3` vs ripps `PS_DPAD_TOUCH=3` | cfg.bin 공유 시 오해석 방지 — 통합 enum 설계에서 값 재조정 + migration 테스트 |
| 설정 저장 포맷 | ripps storage(원자적 쓰기) 기준 | 다른 포크의 config.cpp/h 변경은 ripps 스키마에 매핑해 이식. 스키마 버전 + fixture 기반 migration 테스트 |
| 프로필 전환 안전성 | caden #333 `g_back[]` 교체 시 패들 미마스킹 | release-first 미구현 — Koutasora의 back4 홀드 parking 패턴으로 수정 후 채택 |

## 5. UI/빌드/배포 (감사 E·리드)

| 충돌면 | 관련 구현 | 처리 방침 |
|---|---|---|
| 패널 단일 구현 | ripps `panel/` 채택 | #260 Svelte은 기각, #257/#336은 중복 — 제2 UI 병합 금지 |
| Makefile 병합 | upstream(libxsm3 포맷 제외) vs ripps(-Os 프로파일, USB 클래스 트리밍) | ripps 빌드 시스템 기준. `FORMAT_FILES`의 libxsm3 제외 조항 재검토, Windows `make format` 경고(`find: paths must precede expression`) 수정 후 사용 |
| CI | ripps nightly/pages + upstream build/release | 통합 CI에 #343 호스트 테스트(tests/joycon2/) 연결 추가 |
| 보드 플래시 배치 | #310(InternalFS 0xD9000 shadow) vs #268/#217(커스텀 부트로더/nosd) | #310 우선 채택. #268/#217은 비가역 변경이라 실험 브랜치에서만(계획서 2.1절, `experimental/*`) |

## 6. 라이선스/출처

- 통합 결과물: AGPL-3.0. ripps/Koutasora/silevence/caden/#343 모두 AGPL 계열 포크 — 문제 없음.
- libjoycon2(MIT): vendor 시 LICENSE+NOTICE 유지(감사 C 확인 완료).
- 모든 포팅 커밋은 원본 저장소/PR/커밋 SHA를 커밋 본문에 기록(계획서 7.2절).
- StonedModder OpenPuck-Flasher: 펌웨어와 독립 도구 — AGPL 고지 유지 시 채택 가능.
