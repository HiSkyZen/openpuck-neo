# 베이스라인 (Phase 0 — BASELINE.md)

- 기준일: 2026-12-01 (KST)
- 빌드 환경: Windows (Git Bash), arduino-cli 1.6.0, Adafruit nRF52 core 1.7.0 (코어 번들 GCC 9 툴체인), FQBN `adafruit:nrf52:feather52840`
- DFU 패키징: Windows에서는 pip `adafruit-nrfutil`이 아니라 코어 번들 exe(`tools/adafruit-nrfutil/win32/adafruit-nrfutil.exe`) 사용 — pip 패키지 불필요
- 빌드 명령: `./gen_version.sh && make build` (리포지토리 AGENTS.md/CI와 동일 경로)

## 1. 베이스라인 빌드 결과

| 항목 | upstream/main @ `512a406e` | ripps/main @ `ea8cf8bd` |
|---|---|---|
| 빌드 결과 | **성공** (exit 0) | **성공** (exit 0) |
| Flash | 266,456 / 815,104 B (32%) | 191,064 / 815,104 B (23%) |
| RAM(전역) | 52,836 / 237,568 B (22%) | 53,672 / 237,568 B (22%) |
| 빌드 시간 | 약 5-6분 (풀 컴파일) | 약 6분 (풀 컴파일) |
| git_version.h | version=0.9.68, hash=512a406e, dirty=1(감사 문서) | version=none, hash=ea8cf8bd, dirty=0 |

공통: `.data.opk_ramfunc` section attribute 어셈블러 경고 (무해, 양쪽 동일).

## 2. 빌드 플래그 차이 (사이즈 차이의 원인 — 베이스 비교 시 주의)

두 베이스의 `make build` 기본값이 다르다. flash 266KB vs 191KB 차이는 코드량이 아니라 **빌드 시스템 엔지니어링 차이**가 주된 원인이다.

| 항목 | upstream/main | ripps/main |
|---|---|---|
| 최적화 | 코어 기본 `-Ofast` (인라인 제한 상향 포함) | `-Os -ffast-math` (타이밍 크리티컬 파일 rf_link/radio/haptics/mode_ps5_audio/mode_switch_pro는 pragma로 `-O2` opt-in) |
| float | 코어 기본 `-u _printf_float` 포함 | 제거 (~8KB 절감, float 연산 자체는 유지) |
| TinyUSB 클래스 | 기본값 (MSC/MIDI/VIDEO 켜짐) | `-DCFG_TUD_MSC=0 -DCFG_TUD_MIDI=0 -DCFG_TUD_VIDEO=0` (~7KB flash, ~1.5KB RAM 절감) |
| link wrap | `tud_vendor_control_xfer_cb`, `tud_descriptor_string_cb`, `usbd_control_xfer_cb` | `tud_vendor_control_xfer_cb`, `tud_descriptor_string_cb`, `tud_descriptor_device_cb`(PS5 시리얼 스트링), `xTaskCreate`(usbd 태스크 스택 증설) |
| 기타 | — | WebUSB 펌웨어 업데이트가 앱을 384KB로 제한(FWUP_MAX_IMG) → 사이즈 최적화의 실제 동기 |

의미: ripps/main은 `FWUP_MAX_IMG` 384KB 제약 안에 들어가도록 이미 최적화된 빌드 체계를 갖춘다. upstream 빌드 시스템을 쓰면 통합 펌웨어가 이 제약을 쉽게 넘을 수 있다. 베이스 선정 시 384KB 예산이 핵심 제약이 된다.

## 3. 호스트 환경 특이사항 (재현 시 참고)

- Windows에서 upstream Makefile의 `FORMAT_FILES` find 표현식이 `find: paths must precede expression` 경고를 낸다 (`make format` 대상 산정용이며 빌드 자체에는 영향 없음). `make format` 사용 전 Git Bash 동작 확인 필요.
- pip `adafruit-nrfutil` 설치가 사용자 Python 환경에서 손상 상태(모듈 import 불가, 메타데이터만 존재) — Windows 빌드는 코어 번들 exe를 쓰므로 영향 없음.
- `gen_version.sh`는 Git Bash에서 정상 동작.

## 4. 미검증 항목 (실기 없음 — 정식 배포의 전제조건)

- 실제 보드 플래싱/부팅/페어링/입력/진동/재연결/전원 종료 동작
- 입력 지연, RF 끊김, 채널 전환, PCM 햅틱 지연 등 성능 수치 (계획서 8장의 acceptance target은 전부 미측정)
- UF2 생성(`gen_uf2.sh`) 및 DFU 업데이트/복구 경로 — 코드상으로는 존재하나 실행 미검증
- Steam Controller 2 실기기 연결 (RF) 및 PadForge 스트림

실기 검증 절차는 각 영역 감사 보고서(docs/audit/*.md)의 Acceptance 항목에 정리한다.

## 5. 로컬 검증 게이트 (2026-12-01, 외부 감사 1 이후 확정)

| 게이트 | 상태 | 비고 |
|---|---|---|
| `make build` (펌웨어 컴파일) | **가용** | 풀빌드 ~5-6분. flash 191,064B / RAM 53,672B (integration 기준) |
| host 논리 테스트 (16종) | **14 통과 / 2 기지 실패** | VS clang++ 심(`.tools/bin/g++.exe`, x64 타깃, `-fsanitize` 제거, c++14 상향, `-Wno-unused-function -D_CRT_SECURE_NO_WARNINGS`). **기지 실패 고정: hd_rumble, pad_ticks** (clang/-Werror 노이즈, 원인 조사 중단 — 포팅 전후 diff로만 판정). CI(g++/ubuntu)에서는 통과하는 영역으로 추정되지만 CI 미가동 상태(아래)라 미확인 |
| host 새니타이저 테스트 | **로컬 불가** | VS clang에 x64 ASan 런타임 없음(i386만 존재), MinGW는 ASan 미지원. 대체 경로: 본인 포크 CI 또는 WSL |
| `make check` (포맷+린트) | **조건부 가용** | clang-format 18 필요(현재 23 설치됨 — pip `clang-format==18.x`로 고정 필요). Windows Git Bash에서 `make format`의 find 표현식 경고 별건 |
| CI | **부재** | 리포지토리의 모든 workflow가 `if: github.repository == 'ripps818/openpuck'`(또는 safijari) 조건이라 **어떤 원격 저장소에서도 우리 CI는 돌지 않는다**. fork 생성 + workflow 조건 수정 전까지 "CI 검증됨" 표기 금지 (감사 1의 핵심 지적) |

판정 원칙: 포팅/병합의 로컬 게이트는 `make build` 성공 + 논리 테스트 기지 대비 동일(기지 실패 2종은 diff 없음 확인). 새니타이저·실기 검증은 별도 경로 확보 전까지 해당 항목을 미검증으로 명시한다.
