# OpenPuck Ultimate — 통합 펌웨어 개발 계획안

- 문서 버전: 0.1
- 작성 기준일: 2026-11-27 (KST)
- 상태: 개발 착수 전 계획 / 소스 감사 및 실기 검증 필요
- 프로젝트명: OpenPuck Ultimate (가칭)
- 대상: Steam Controller 2 및 nRF52840 기반 OpenPuck 호환 하드웨어

## 1. 프로젝트 목적

OpenPuck의 공식 upstream, 미병합 Pull Request, 독립적으로 발전 중인 포크에서 유용한 구현을 선별하여 단일 nRF52840 기반의 완성도 높은 범용 컨트롤러 무선 어댑터를 구축한다.

단순히 모든 PR을 병합하거나 기능 수를 늘리는 것이 목적이 아니다. **동일 기능을 구현하는 복수의 코드 중 가장 정확하고 안정적이며 유지보수하기 쉬운 구현을 선택하고, 기존 기능의 성능을 보존하면서 일관된 펌웨어로 통합한다.**

### 1.1 우선 목표

1. **PC:** Steam Controller 2의 네이티브 RF 연결 및 PadForge 등 호스트 소프트웨어를 통한 고품질 PCM 햅틱 전달을 확보한다.
2. **Switch 2:** 추가 하드웨어 없이 Joy-Con 2 L/R 네이티브 BLE 에뮬레이션을 지원하고 트랙패드 기반 마우스 및 IMU를 활용한다.
3. **햅틱:** DualSense USB Audio 기반 원본 햅틱과 Switch Pro HD Rumble을 Steam Controller 2의 실제 액추에이터 특성에 맞게 재현한다.
4. **기반 품질:** 입력 지연, RF 끊김, 재연결, USB 호환성, 저장소 무결성, 펌웨어 업데이트 안정성을 개선한다.
5. **편의성:** 장치별 매핑, 후면 버튼 프로필, 트랙패드 및 자이로 설정, 일관된 설정 UI를 제공한다.
6. **지속 가능성:** upstream과의 동기화, 변경 출처 추적, 자동 빌드 및 하드웨어 회귀 검증이 가능한 개발 체계를 마련한다.

### 1.2 비목표 및 범위 제한

- 단일 nRF52840에서 구현 가능한 기능을 기본으로 한다. 추가 MCU, USB Host 칩, 인증 어댑터를 필수로 요구하지 않는다.
- PS5 콘솔 인증 어댑터 모드는 이번 핵심 목표가 아니다. 기존 코드와 호환성을 확인하되 별도 빌드 옵션 또는 별도 브랜치로 관리하는 것을 우선 검토한다.
- Arduino/nRF52 기반 펌웨어를 Zephyr 등으로 전면 재작성하는 것은 초기 범위에서 제외한다. 실제 자원·타이밍 제약으로 기존 구조에서 해결할 수 없을 때만 재검토한다.
- 모든 주변기기, 콘솔, 보드를 처음부터 동시에 지원한다고 선언하지 않는다. 실기 검증된 조합만 정식 지원으로 표기한다.
- Steam Controller 2에는 물리적인 DualSense 적응형 트리거 저항 모터, 전용 스피커·마이크 등 일부 하드웨어가 없다. 트랙패드 햅틱 등으로 대체 표현하는 기능과 실제 하드웨어 기능을 구분한다.

## 2. 출발점 및 근거의 한계

기획에 앞서 확인한 자료는 GitHub 저장소 검색 결과 최대 100개, 주요 활성 포크의 브랜치·커밋 이력, 일부 README, 주요 PR의 변경 파일 목록 및 RF/PCM 관련 패치이다. 모든 포크의 전체 커밋 그래프와 모든 소스 파일을 전수 감사한 상태는 아니다. 실제 통합, 펌웨어 빌드, 플래싱, 하드웨어 테스트도 수행하지 않았다.

아래 PR 번호·브랜치·수치는 조사 당시 스냅샷이며 개발 착수 시 GitHub 원본에서 다시 확인한다. PR 제목이나 상태, 구현 범위가 다르면 본 문서가 아닌 최신 소스와 PR의 실제 내용을 우선한다. 구현 여부, 정확성, 현재 upstream 반영 여부, 실기 테스트 여부를 각각 구분한다.

### 2.1 기준 후보 비교

| 후보 | 공식 main 대비 조사 당시 상태 | 장점 | 위험 |
|---|---|---|---|
| [safijari/openpuck](https://github.com/safijari/openpuck) `main` | 기준 | upstream 추적 용이, 최신 공식 기능 | 대규모 햅틱 기능을 별도로 포팅해야 할 수 있음 |
| [ripps818/openpuck](https://github.com/ripps818/openpuck) `main` | 239 commits ahead / 9 behind, 168 변경 파일 | PCM·HD Rumble·USB Audio·설정·배포 기반이 풍부 | 분기 규모가 크고 공식 RF 변경 누락 및 충돌 가능 |
| [bmmund/openpuck](https://github.com/bmmund/openpuck/tree/feat/joycon2-ble) `feat/joycon2-ble` | 2 ahead / 0 behind, 38 변경 파일 | Joy-Con 2 및 BLE/ESB 공존 구현 | 별도 RF 경로의 회귀 및 코드 중복 위험 |
| [cadenabelcannon-ctrl/openpuck](https://github.com/cadenabelcannon-ctrl/openpuck) `main` | 10 ahead / 1 behind, 25 변경 파일 | 후면 버튼 프로필·연결 품질·트랙패드 개선 | 설정 및 RF 경로 중복 |

**잠정 베이스: ripps818/main.** 다만 먼저 공식 main과 양방향 diff, 누락된 upstream 커밋, RF/USB/저장소 구조를 검토한다. ripps818의 기술 부채나 상충 변경을 해소하는 비용이 크다면 공식 main을 베이스로 전환하고 필요한 기능을 포팅한다. 베이스 결정 전 대규모 통합 코드를 작성하지 않는다.

비교 링크: [ripps818](https://github.com/safijari/openpuck/compare/main...ripps818:openpuck:main) / [bmmund](https://github.com/safijari/openpuck/compare/main...bmmund:openpuck:feat/joycon2-ble) / [cadenabelcannon-ctrl](https://github.com/safijari/openpuck/compare/main...cadenabelcannon-ctrl:openpuck:main)

## 3. 후보 소스 및 기능 채택 명세

상태 정의: **핵심** = 제품 목표상 반드시 달성할 기능(특정 PR의 무조건 병합을 의미하지 않음), **후보** = 비교·검증 후 채택, **선택** = 핵심 안정화 이후 검토.

### 3.1 핵심 전송 및 햅틱

| 소스 | 기능 / 검토 대상 | 처리 방침 |
|---|---|---|
| [ripps818/main](https://github.com/ripps818/openpuck) / [#238](https://github.com/safijari/openpuck/pull/238) | DualSense 4채널 USB Audio, PCM 파형 처리, Switch HD Rumble, 햅틱 제어 | 핵심. 최신 main 구현과 PR의 차이를 확인하여 단일 햅틱 엔진 채택 |
| [#346](https://github.com/safijari/openpuck/pull/346) / [danielarlt](https://github.com/danielarlt/openpuck/tree/feat/relay-0x88-pcm-haptics) | Steam 모드 PCM HID Output Report `0x88` 릴레이 | 핵심. ripps818의 full-rate relay와 비교해 하나의 구현으로 통합 |
| [#343](https://github.com/safijari/openpuck/pull/343) / [libjoycon2](https://github.com/bmmund/libjoycon2) | Joy-Con 2 L/R BLE, 트랙패드 마우스, BLE/ESB 공존 | 핵심. 기본적으로 독립 모드로 통합하고 RF 경로를 공통화할 수 있는 부분만 선별 |
| [#267](https://github.com/safijari/openpuck/pull/267) | RF timing, feature transaction, USB/RF 응답 처리 | 후보. upstream에 이미 반영된 부분 제거, 재현 가능한 안정성 개선만 포팅 |
| [#332](https://github.com/safijari/openpuck/pull/332) | hitch-aware 채널 전환, 링크 통계 | 후보. 기존 채널 복구 알고리즘과 중복 여부 및 BLE 모드 호환성 검토 |
| [#303](https://github.com/safijari/openpuck/pull/303) | Switch Pro HD Rumble 및 관련 설정 | 후보. ripps818의 최신 구현과 중복되면 별도 병합하지 않음 |
| [#316](https://github.com/safijari/openpuck/pull/316) | `puck_hid.cpp`의 Steam 연결 관련 수정 후보 | 후보. 정확한 수정 범위·최신 반영 여부 확인 후 적용 |

### 3.2 입력 매핑, 설정, 보드

| 소스 | 기능 / 검토 대상 | 처리 방침 |
|---|---|---|
| [#309](https://github.com/safijari/openpuck/pull/309), [#333](https://github.com/safijari/openpuck/pull/333), [cadenabelcannon-ctrl](https://github.com/cadenabelcannon-ctrl/openpuck) | 후면 버튼 프로필, 트랙패드 D-pad, 배열 전환, 링크 정보 | 후보. #333에 #309의 기능이 중복 포함되는지 확인하고 하나의 구현만 선택 |
| [Koutasora](https://github.com/Koutasora/openpuck) | 버튼·조합·매크로·키보드·마우스, 프로필, PS3/OG Xbox 아날로그 버튼 | 후보. 매핑·프로필 기능을 선별; 햅틱 멜로디 편집기는 선택 기능으로 분리 |
| [silevence](https://github.com/silevence/openpuck) | Lizard 모드 자이로 및 입력 감쇠 | 후보. 공통 매핑 레이어 및 캘리브레이션과의 호환성 확인 |
| [#310](https://github.com/safijari/openpuck/pull/310) | Nordic PCA10059 보드 지원 | 후보. 부트로더, SoftDevice, 플래시 배치 및 실제 보드 검증 |
| [#268](https://github.com/safijari/openpuck/pull/268) | Makerdiary MDK 지원 | 후보. 최초 설치와 복구 절차를 별도 검증 |
| [#219](https://github.com/safijari/openpuck/pull/219) | Seeed XIAO nRF52840 지원 | 후보. 보드별 링크 스크립트, 전원 및 USB 검증 |
| [#290](https://github.com/safijari/openpuck/pull/290) | 상태 LED 관련 설정 | 선택. 기능 추가 대비 자원 및 프로토콜 비용 평가 |
| [#257](https://github.com/safijari/openpuck/pull/257), [#260](https://github.com/safijari/openpuck/pull/260) | WebUI 구조 개선 후보 | 후보. 기존 ripps818 설정 UI와 비교, 검증된 프로토콜을 유지하는 UI 선택 |
| [#245](https://github.com/safijari/openpuck/pull/245) | 설정 초기화 관련 후보 | 후보. 실제 diff와 범위 확인 |
| [#325](https://github.com/safijari/openpuck/pull/325) / [#326](https://github.com/safijari/openpuck/pull/326) / [#327](https://github.com/safijari/openpuck/pull/327) | ReversePuck 입력, USB, 앱 배포 개선 | 선택. 메인 펌웨어와 독립된 검증 및 릴리스 |
| [#347](https://github.com/safijari/openpuck/pull/347) | PS5 인증 모드 개선 후보 | 선택. 추가 하드웨어 전용 경로로 분리 검토 |

전체 목록: [공식 PR](https://github.com/safijari/openpuck/pulls) / [공개 포크](https://github.com/safijari/openpuck/forks). 표에 없는 PR·활성 포크도 Phase 0에서 조사한다. 기능 이름은 조사 당시의 요약이며 PR 원문의 명세를 대체하지 않는다.

## 4. 목표 아키텍처

```mermaid
flowchart TD
  SC[Steam Controller 2] <-->|2.4 GHz RF| R[RF transport / radio scheduler]
  R <--> I[Canonical input state / mapping]
  R <--> H[Haptics engine / RF output queue]
  I <--> P[Device personality adapters]
  H <--> P
  P <-->|USB| U[PC / wired console / PadForge]
  P <-->|BLE via radio scheduler| J[Switch 2 / Joy-Con 2]
  C[Versioned configuration / persistence] <--> I
  C <--> H
  C <--> R
  W[WebUSB configurator] <--> C
  D[Diagnostics / test counters] --- R
  D --- H
```

이는 목표 책임 분리 구조이며, 현재 코드에 동일한 추상화가 존재한다는 의미는 아니다. 기존 모듈을 활용하고 필요 최소한의 인터페이스만 추가한다.

### 4.1 RF transport

- 일반 ESB 모드와 Joy-Con 2 BLE 공존 모드의 라디오 소유권 및 전환 시점을 명시한다.
- RF 프레이밍, 입력 보고서 해석, 연결 상태, 시퀀스·타임스탬프 관리, 하위 계층 재전송을 가능한 범위에서 공통화한다.
- 실시간 경로에서 블로킹 USB 처리, 플래시 쓰기, 과도한 로깅을 금지한다.
- 채널 전환·재연결·다중 컨트롤러 스케줄링 정책은 모드의 전송 조건에 맞게 적용한다. BLE 모드에 기존 ESB 채널 정책을 그대로 적용하지 않는다.

### 4.2 입력·햅틱 엔진

- 물리 입력 해석과 가상 장치별 버튼 매핑을 분리한다. 타임스탬프, IMU, 트랙패드 및 연결 해제 상태를 공통 모델에 유지한다.
- 일반 진동, HD Rumble, PCM 스트림, 매핑 피드백을 서로 다른 이벤트 유형으로 처리한다. 단일 RF 출력 큐 정책으로 자원 경쟁을 제어한다.
- PCM 큐는 지연 누적을 방지할 수 있도록 용량 제한, 시간 기반 폐기 또는 재동기화 정책, underrun/overrun 계측을 갖춘다. 일반 제어 명령과 정지 명령의 전달도 보장해야 한다.
- 이미 검증된 포크의 샘플레이트·인코딩·프레임 구조를 소스 및 테스트로 확인한다. 특정 모드가 8 kHz를 사용한다고 해서 모든 전송 모드에서 같은 처리량이 보장되지는 않는다.

### 4.3 설정 및 USB/BLE 장치 모드

- USB personality별 디스크립터, HID/Audio 인터페이스, report 처리, 모드 번호를 명시적으로 관리한다.
- Joy-Con 2 PR의 모드 ID와 upstream PS5 인증 모드 등 기존 모드 ID의 충돌 여부를 검사한다. 기존 값은 함부로 재번호화하지 않는다.
- WebUSB 프로토콜은 버전 또는 capability negotiation으로 신규 기능 노출을 제어한다. 기존 byte offset에 다른 의미를 덮어쓰지 않는다.
- 설정·페어링·프로필은 스키마 버전 및 마이그레이션 테스트를 갖추고, 기존 저장 데이터의 손상 없이 롤백할 수 있도록 백업·복구 방식을 정의한다.

## 5. 핵심 충돌 분석 및 처리 방침

| 충돌 지점 | 관련 소스 | 처리 원칙 |
|---|---|---|
| `OpenPuck/rf_link.cpp` | #238, #267, #303, #309, #332, #333, 각 포크 | RF 동작을 단일 기준으로 유지, 기능 단위 포팅 및 계측 |
| `jc2_esb_coex.cpp` | #343 | 약 521줄 신규 공존 스케줄러 및 일부 RF 입력 디코딩 중복. 일반 RF 경로와 BLE 모드의 차이 명시, 공통화는 동작 검증 후 진행 |
| `haptics.cpp`, `haptics.h` | #238, #267, #303, #309, #333, #343, #346 | PCM relay, 자체 PCM 생성, HD Rumble, 매핑 피드백 간 큐·포맷·정지 정책 통합 |
| `puck_hid.cpp` | #238, #267, #316, #346 | report type 및 ID별 의미 구분. 특히 `0x88` PCM Output과 feature command 혼동 금지 |
| `OpenPuck.ino`, `controllers.cpp` | #343 및 다수 | 모드 전환, 초기화/종료, 라디오 및 USB lifecycle 일관성 |
| `config.cpp/h`, `storage.cpp/h` | 햅틱·프로필·RF·보드 관련 변경 | 기존 포맷과 migration, 파일 쓰기 정책, 오류 복구 통합 |
| `webusb_config.cpp/h`, `docs/index.html` 및 JS | 대부분의 기능 PR | UI보다 펌웨어 프로토콜을 먼저 확정, 단일 UI 구현 유지 |
| `Makefile`, board config, CI, linker script | #219, #268, #310, 각 포크 | 보드별 빌드 프로파일·메모리·부트로더 영역 검증 |

PR #346은 조사 당시 변경 파일 3개로 비교적 작고, #238은 32개, #343은 38개였다. 변경 파일 개수는 구현 품질이나 병합 안전성의 척도가 아니다. 특히 #343과 #332는 Git상 충돌하지 않더라도 별도 RF 실행 경로 때문에 의미상 충돌하거나 개선 효과가 누락될 수 있다.

## 6. 개발 단계 및 완료 조건

### Phase 0 — 소스 전수 감사 및 기준선 확정

**이 단계의 결과물 없이 본격적인 병합을 시작하지 않는다.**

- 모든 공개 PR의 상태(open/closed/merged), head SHA, base SHA, 변경 파일, 테스트 및 리뷰 정보를 수집한다.
- 공식 저장소와 실제 활성 포크를 확인한다. 동명이인 프로젝트, 단순 upstream 미러, 중복 포크를 구분한다. 브랜치 및 GitHub 릴리스와 별개로 실제 커밋을 조사한다.
- 변경 구현을 기능별로 비교한다. 동일 기능의 다른 구현, squash merge, cherry-pick, upstream 반영 여부는 SHA뿐 아니라 patch/diff와 동작을 함께 검토한다.
- 각 저장소의 라이선스 및 third-party notice, 툴체인, 보드/부트로더, 테스트 목록과 실기 보고를 조사한다.
- 공식 main과 ripps818/main을 각각 고정된 SHA로 빌드한다. 현재 대상 보드에서 기준 성능을 측정한다.
- 두 후보의 RF, USB, storage, config, haptics 구조 및 필요한 포팅 비용을 비교해 베이스를 ADR로 확정한다.

**산출물:** `docs/audit/SOURCES.md`, `docs/audit/FEATURE_MATRIX.md`, `docs/audit/CONFLICT_MATRIX.md`, `docs/audit/BASELINE.md`, `docs/adr/0001-base-selection.md`, `sources.lock.json`.

**Gate:** 핵심 후보마다 출처·고정 SHA·중복 관계·의존성·테스트 수준·채택 결정을 기록했고, 적어도 대상 보드의 베이스 빌드/복구 경로가 확인되어야 한다. 실기가 없다면 해당 항목은 미검증으로 기록하고 정식 배포의 전제조건으로 남긴다.

### Phase 1 — Core 안정화

- 선정 베이스를 공식 upstream과 비교하고 누락된 유효 수정만 포팅한다.
- RF 타이밍·feature 거래·USB 연결 안정성 및 저장소 손상 방지 기능을 단계적으로 적용한다.
- #332의 hitch-aware 정책은 기존 채널 복구 기능을 대체/보완하는 조건을 확인한 후 활성화한다. 최초에는 실험 옵션으로 제공한다.
- CI와 디버그 카운터를 마련하고 기존 모드의 기본 입력, 진동, 페어링, 재연결, 전원 종료, 설정 업데이트 동작을 확인한다.

**Gate:** 대상 보드 빌드 및 기준 기능 검증 통과, 기존 설정의 마이그레이션 검증, 성능 회귀가 없거나 명시적으로 승인됨.

### Phase 2 — Haptics 및 PadForge 호환

- Steam mode의 native PCM relay(`0x88` 포함)를 우선 완성한다.
- ripps818의 full-rate relay와 #346의 최소 패치를 비교한다. 4 kHz 보고서와 8 kHz 호스트 스트림을 구분해 테스트하며 report framing과 인코딩을 확인한다.
- DualSense 4채널 USB Audio의 햅틱 채널 처리, Switch Pro HD Rumble 파형 재현을 검증한다.
- gain, limiter, 필터, 적응형 트리거의 대체 햅틱 등은 기능별로 원본 동작과 비교하고 필요할 때만 활성화한다.
- Windows에서 실제 PadForge + OpenPuck Steam 모드 + DualSense Full + PCM 출력 기능을 테스트한다. 가상 DualSense의 독립적 HID/Audio 경로와 OpenPuck 자체 DualSense 모드는 별도 검증한다.

**Gate:** 네이티브 파형 전달이 실제 스팀 컨트롤러에서 작동하며, 장시간 스트림에서 지연 누적·끊김·정지 실패·일반 입력 회귀가 없어야 한다. USB 유선 및 정품 Puck을 비교군으로 사용한다.

### Phase 3 — Switch 2 네이티브 BLE

- #343을 pinned head에서 가져오고 libjoycon2 라이선스와 의존성을 검증한다.
- Joy-Con 2 L/R 페어링, 본딩 지속성, 자동 재연결, 버튼·스틱·IMU, 트랙패드 마우스 변환을 독립 모드로 활성화한다.
- BLE와 ESB 라디오 소유권, 타이머·인터럽트·DMA 및 스케줄 예산을 검증한다.
- 기존 RF 디코딩 로직과 `jc2_esb_coex.cpp`의 중복·차이를 조사해 공통화하되 BLE 타이밍을 악화시키지 않는다.
- HD Rumble 역전송은 #343과 libjoycon2의 실제 지원 범위를 먼저 검증한 후 별도의 개발 작업으로 진행한다. 현재 구현에서 빠져 있다면 미지원으로 명시한다. NFC 역시 필수 목표로 가정하지 않는다.

**Gate:** 실제 Switch 2에서 최소 1시간 연속 입력·모드 전환·재연결 시험, L/R 및 마우스 정상 동작, 기존 USB/Steam 모드 회귀 없음. PR 작성자의 약 200 Hz 보고 수치는 재현 목표로만 사용하며 실제 측정으로 검증한다.

### Phase 4 — 입력 매핑 및 주변기기

- 단일 프로필/매핑 엔진을 선정하고 #309/#333/Koutasora의 중복 기능을 통합한다.
- 후면 버튼 프로필, 버튼 조합, 트랙패드 D-pad, 자이로 감쇠, 키보드·마우스 매핑을 순차적으로 적용한다.
- 프로필 및 모드 변경 시 버튼 release, 단축키 충돌 방지, 매크로 취소 및 장치 분리 처리 검증.
- 추가 보드 지원은 보드별로 분리된 작은 변경으로 통합한다. 보유 보드를 우선하고 미보유 보드는 CI 지원/실험 지원으로 표시한다.

**Gate:** 매핑 및 저장 복구 테스트, 기존 단축키와 Steam Input/PadForge 충돌 검사, 대상 보드 정상 동작.

### Phase 5 — Configurator 및 배포 체계

- 선택한 UI를 단일 프로토콜 문서와 동기화한다. 안정판과 실험판 간 capability 차이를 표시한다.
- 설정 백업/복원, 버전 migration, 펌웨어 업데이트, factory reset 및 복구 모드를 확인한다.
- 보드별 UF2 및 필요한 경우 별도 HEX를 CI에서 생성하고 해시, 기준 커밋, 툴체인 버전을 제공한다.
- Stable은 실기 검증된 기능만 활성화하고, Nightly/Experimental에는 미검증 기능을 명확히 표시한다.

**Gate:** 이전 릴리스에서 업그레이드, 설정 복구, DFU 복구, 펌웨어/설정 UI 버전 불일치에 대한 안전한 실패 확인.

### Phase 6 — Release 및 유지보수

- 테스트 결과, 성능 비교, 지원 매트릭스, 알려진 문제, 원본 기여자 및 출처를 릴리스 노트에 기재한다.
- upstream 동기화 주기 및 신규 PR 도입 절차를 정하고 CI 회귀를 통과한 변경만 안정 브랜치에 반영한다.
- ReversePuck, 추가 하드웨어 기능 등 비핵심 확장 작업은 핵심 안정화 이후 진행한다.

## 7. 통합 작업 방식 및 Git 운영

### 7.1 출처 고정 및 감사

예시 초기 명령(공개 저장소를 로컬로 읽어오는 작업이며 아직 실행하지 않음):

```bash
git clone https://github.com/safijari/openpuck.git openpuck-ultimate
cd openpuck-ultimate
git remote rename origin upstream
git remote add ripps https://github.com/ripps818/openpuck.git
git remote add bmmund https://github.com/bmmund/openpuck.git
git remote add caden https://github.com/cadenabelcannon-ctrl/openpuck.git
git remote add koutasora https://github.com/Koutasora/openpuck.git
git remote add silevence https://github.com/silevence/openpuck.git
git fetch --all --tags
# PR head들을 감사 전용 ref에 저장한다. 병합은 하지 않는다.
for n in 238 343 346 267 332 303 309 333 316 310 268 219 257 260 245 290 325 326 327 347; do
  git fetch upstream "refs/pull/$n/head:refs/audit/pr/$n" || echo "PR $n: verify separately"
done
git rev-list --left-right --count upstream/main...ripps/main
git log --left-right --cherry-mark --oneline upstream/main...ripps/main
git diff --stat upstream/main...ripps/main
```

실제 작업에서는 remote 명과 URL, PR ref의 존재 및 SHA를 다시 검증한다. `sources.lock.json`에는 모든 채택·검토 소스의 URL, 원본 ref, pinned commit SHA, 확인일, 라이선스, 채택 상태를 저장한다. SHA는 실제 fetch 결과에서 생성한다.

### 7.2 브랜치 운영

| 브랜치 | 역할 |
|---|---|
| `main` | 검증된 안정 코드 |
| `integration` | 다음 통합 릴리스 후보 |
| `feat/core-*` | RF/USB/storage 기반 개선 |
| `feat/haptics-*` | PCM/HD Rumble 개선 |
| `feat/joycon2-*` | BLE 공존 및 Joy-Con 2 기능 |
| `feat/mapping-*`, `feat/boards-*` | 기능 단위 개발 |
| `experimental/*` | 실기 미검증·추가 하드웨어 기능 |

베이스 확정 이후 해당 고정 SHA에서 `integration`을 생성한다. 기능별 소스가 잘 분리되어 있으면 `git cherry-pick -x <SHA>`로 출처를 보존한다. 대형 PR이나 중복·상충 변경은 통째로 merge/cherry-pick하지 않고 검토된 코드 단위로 포팅하며, 커밋 본문에 원본 저장소/PR/커밋 SHA와 변경 이유를 기록한다. 원본 라이선스와 저작권 고지를 유지한다.

### 7.3 병렬 에이전트 운영

- Phase 0은 독립 워커가 RF/USB, 햅틱, Joy-Con 2, 매핑/UI/보드 소스를 각각 감사할 수 있다. 기준 SHA·파일 소유권은 리드가 관리한다.
- 통합 이후에는 격리된 Git worktree에서 작업한다. 동일 RF/haptics/config 파일을 동시에 수정하는 작업은 직렬화한다.
- 리드가 diff를 검토하고 통합한다. 독립 리뷰어는 회귀, 동시성, 타이밍, 메모리 경계 및 저장 포맷을 확인한다.
- 완료 보고는 변경 SHA, 실행한 명령, 테스트 로그, 미검증 항목, 알려진 문제 및 재현 절차를 포함한다. 테스트되지 않은 기능을 성공으로 보고하지 않는다.

## 8. 검증 전략 및 성능 기준

아래 값은 **프로젝트의 제안된 acceptance target**이지 현재 달성값이나 실측 결과가 아니다. Phase 0 기준선이 확보되면 보드 및 모드별로 확정한다.

| 항목 | 비교군 / 측정 방식 | 목표 |
|---|---|---|
| 입력 지연 | 정품 Puck, 공식 upstream, 선정 베이스 / 동일 호스트·컨트롤러·RF 조건에서 물리 입력 또는 검증 가능한 계측 | 일반 ESB 모드에서 median/p95/p99 악화 최소화; 베이스 대비 p95 추가 지연 1 ms 이내를 잠정 목표로 설정 |
| 입력 보고서 | 모드별 fresh report, 중복·누락·간격·최대 hitch 측정 | 베이스 수준 유지; Joy-Con 2 모드는 #343의 약 200 Hz 목표 검증 |
| RF 안정성 | 깨끗한 환경 및 일반 Wi-Fi 혼잡 환경, 거리/보드 동일 | 기준선 대비 끊김·hitch 증가 없음; 채널 이동 실패 시 안전 복귀 |
| PCM 햅틱 | 유선, 정품 Puck, fork / 동일 입력 파형 및 액추에이터 진동 측정 | 누락·중복·지연 누적 없이 재생; 측정 환경과 허용 편차를 사전 정의 |
| 햅틱 latency | 호스트 출력 시점과 물리 액추에이터 응답의 차이 | 기준 구현 대비 악화 없음; 오디오 왕복 지연·입력 지연과 별도 보고 |
| 재연결/전원 | 반복 연결·절전·전원 종료·다중 슬롯 | stuck input 및 잔류 진동 없음, 페어링 정보 보존 |
| 자원 | 빌드 map, peak stack/heap, queue occupancy, 타이머/IRQ 충돌 검사 | 보드별 RAM/flash/stack 여유 확보, 최대 동시 기능에서도 메모리 부족 없음 |
| 설정/DFU | migration fixtures, 백업/복구, 실제 보드 플래싱 | 데이터 손상 없이 업데이트, 실패 후 복구 가능 |

### 8.1 하드웨어 및 게임 테스트 매트릭스

- **Windows + Steam:** 물리 컨트롤러와 가상 장치의 중복 접근 여부, 기존 장치 입력 및 reconnect 검증.
- **Windows + PadForge:** OpenPuck Steam 모드 → PadForge 가상 DualSense Full → 네이티브 햅틱 출력. Steam Input의 중복 처리 방지 설정과 HidHide 예외 목록을 점검한다. 기본 테스트는 정품 Puck 및 실제 USB 연결과 같은 조건으로 진행한다.
- **Windows + OpenPuck 자체 DualSense 모드:** PadForge 없이 4채널 USB Audio 기반 햅틱을 지원하는 게임에서 직접 검증.
- **게임 예시:** 리터널, 라쳇 앤 클랭크: 리프트 어파트, 명일방주: 엔드필드 등. 각 게임의 플랫폼 버전과 네이티브 햅틱 지원을 사전 확인한다.
- **Switch 2:** 기존 Switch Pro USB 모드 및 신규 Joy-Con 2 BLE 모드, 마우스 호환 게임, 모션, 재연결, 장시간 동작.
- **다중 컨트롤러:** 기존 최대 연결 지원 범위 안에서 동시 입력·출력·한 대 종료 후 나머지 유지 테스트. BLE 공존 모드의 동시 연결 한도는 별도 확인한다.
- **보드:** 실제 보유 nRF52840 보드를 1차 필수 대상으로 지정한다. Nordic, XIAO, Makerdiary 등은 실물 확보 여부에 맞게 검증 상태를 구분한다.

최소한 baseline → 변경 버전 → baseline 재검증 방식으로 반복 측정한다. 동일 조건에서 가능한 여러 번 측정하고 평균뿐 아니라 p95/p99 및 최악의 hitch를 기록한다. 주관적인 게임 체감은 계측과 별도 기록한다. 전체 지연과 펌웨어 추가 지연을 혼동하지 않는다.

### 8.2 CI 및 릴리스 차단 조건

- 컴파일 및 기존 host test 실패, USB/HID report regression, 설정 스키마 비호환, RF timer/IRQ 충돌, 입력 고착, 플래시 손상, PCM 지연 누적, 복구 불가 문제가 발견되면 해당 기능의 Stable 병합을 차단한다.
- HIL(hardware-in-the-loop) 검증을 제공할 수 없는 경우 수동 테스트 체크리스트와 증적을 필수로 남긴다. 컴파일 성공만으로 실기 지원을 선언하지 않는다.
- 실제 지원 여부는 `supported`, `experimental`, `not tested`, `unsupported`로 분리 표기한다.

## 9. 우선순위 및 첫 마일스톤

| 마일스톤 | 완료 내용 | 가치 |
|---|---|---|
| M0 | 소스 감사, 고정 SHA, 베이스 선정, 기준선 | 잘못된 베이스 및 중복 병합 방지 |
| M1 | Core + Steam PCM relay | 현재 PC/PadForge 햅틱 문제 해결 |
| M2 | DualSense USB Audio + Switch HD Rumble 안정화 | PC와 유선 콘솔의 햅틱 경험 개선 |
| M3 | Joy-Con 2 BLE + 마우스 + IMU | 기존 개인 프로젝트의 핵심 목표 달성 |
| M4 | 프로필·매핑·UI·보드 확대 | 범용성 및 사용 편의 개선 |
| M5 | 검증된 첫 Stable 릴리스 | 배포 및 유지보수 가능 |

작업 순서는 안정성 및 의존성에 따라 조정할 수 있다. 다만 M0을 생략하지 않고 M1의 PCM 경로를 조기에 검증한다. 일정과 인력은 아직 확정되지 않았으므로 기간을 임의로 약속하지 않는다.

## 10. 후속 에이전트 인계 지시

1. 이 문서를 요구사항 및 초기 후보 목록으로 사용하되 PR 설명만 믿지 말고 실제 Git ref와 소스를 검증한다.
2. 첫 작업은 Phase 0이다. 공개 포크·PR 인벤토리, 커밋 기반 중복 제거, 소스 감사, 베이스 선정 보고서를 작성한다.
3. 각 후보를 `adopt`, `partial-port`, `already-upstream`, `duplicate`, `defer`, `reject` 중 하나로 분류하고 이유 및 증거를 기록한다.
4. 베이스 결정과 핵심 소스의 동작/테스트 비교가 끝나면 Core부터 순차적으로 통합한다. 기능 단위로 빌드 및 회귀 테스트를 수행한다.
5. 이미 좋은 구현이 있는 기능을 새로 작성하지 않는다. 공통화는 검증된 동작을 해치지 않는 범위에서 진행하고, 새로운 추상화는 실제 충돌·중복·유지보수 문제를 해결할 때만 도입한다.
6. 실제 하드웨어가 없는 항목은 미검증으로 명시하고, 사용자가 실행할 수 있는 테스트 절차와 기대 결과를 제공한다. 실패 시 로그와 재현 경로를 수집한다.
7. 프로젝트 범위의 핵심 변경, 라이선스 문제, 부트로더/저장 포맷의 비가역적 변경은 근거와 롤백 계획을 먼저 제시한다.
8. 첫 배포는 기본 보드 및 핵심 기능에 집중한다. 부가 기능 때문에 PC의 PCM 햅틱 또는 Switch 2 네이티브 무선의 완성도를 희생하지 않는다.

### 10.1 첫 보고서의 필수 필드

| 필드 | 내용 |
|---|---|
| Source | 저장소/PR/브랜치/고정 SHA |
| Feature | 실제 구현 기능과 파일·심볼 |
| Baseline delta | upstream 대비 차이 및 중복/누락 관계 |
| Dependencies | 모듈·설정·보드·라이선스 의존성 |
| Evidence | 테스트 코드·CI·하드웨어 로그·사용기 구분 |
| Risks | RF/USB/haptics/storage/호환성/성능 위험 |
| Decision | 채택·부분 포팅·중복·보류·제외 |
| Acceptance | 적용 후 통과해야 할 검증 항목 |

## 11. 참고 소스

- 공식 OpenPuck: https://github.com/safijari/openpuck
- 공식 PR 목록: https://github.com/safijari/openpuck/pulls
- 공식 포크 목록: https://github.com/safijari/openpuck/forks
- ripps818: https://github.com/ripps818/openpuck
- ripps818 햅틱 문서: https://github.com/ripps818/openpuck/blob/main/docs/DUALSENSE_HAPTICS.md
- ripps818 릴리스: https://github.com/ripps818/openpuck/releases
- Joy-Con 2 PR: https://github.com/safijari/openpuck/pull/343
- libjoycon2: https://github.com/bmmund/libjoycon2
- PCM 릴레이 PR: https://github.com/safijari/openpuck/pull/346
- PadForge: https://github.com/hifihedgehog/PadForge
- PadForge 햅틱 문서: https://padforge.org/docs/reference/steam-controller-haptics-internals/

**최종 원칙:** 가장 많은 기능을 가진 OpenPuck이 아니라, 유용한 기능을 가장 안정적으로 수행하고 실제 하드웨어에서 검증된 OpenPuck을 만든다.
