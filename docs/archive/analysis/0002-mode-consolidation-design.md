# 0002 — 모드 ID 체계 단일화 + WebUSB v31 + config 값 충돌 정리 설계

- 작성일: 2026-12-01 (KST). 작성: 모드/WebUSB 통합 설계 (설계-only 단계 — 펌웨어/패널 코드 무수정)
- 베이스: `integration` 브랜치 = ripps/main `ea8cf8b` + #314 포팅 `b1d9f52`. 모든 git 참조는 읽기 전용(log/show/grep)으로 확인한 값.
- 근거 문서: `docs/audit/CONFLICT_MATRIX.md` §3-4, `docs/audit/FEATURE_MATRIX.md` §3/§5/§6, `docs/audit/joycon2-ble.md` (감사 C), `docs/audit/ui-boards-misc.md` (감사 E), `docs/PROTOCOL.md`, `docs/audit/BASELINE.md` §5 (로컬 게이트).
- 실기 없음: 본 문서의 동작 검증 항목은 모두 **미검증**이며, 각 항목에 사용자 실행 절차를 명시한다.
- 표기: `p[n]`은 status blob의 바이트 인덱스(헤더 포함: `p[0]=0xA5`, `p[1]=WB_PAYLEN`, payload는 `p[2]`부터). 페이로드 오프셋은 `p[n]-2`.

---

## 0. 현재 상태 (실측 요약)

### 0.1 ripps 모드 테이블 (OpenPuck/config.h:60-86)

| ID | 심볼 | 이름 | 비고 |
|---|---|---|---|
| 0 | `MODE_STEAM` | Valve puck | |
| 1 | `MODE_XBOX` | XInput + 우패드 마우스 (PC) | #296이 이 모드를 콘솔용으로 재작성 — 우리는 보존 |
| 2 | `MODE_SW_HORI` | HORIPAD | |
| 3 | `MODE_LIZARD` | puck HID kb/mouse | |
| 4 | `MODE_SW_PRO` | Switch Pro (057E:2009) | |
| 5 | `MODE_PS5` | DualSense | |
| 6 | `MODE_HIDGYRO` | DS4+gyro | |
| 7 | `MODE_PS5_GAME` | clean PS5 | `modeIsCleanPS()` (config.h:91-94) |
| 8 | `MODE_DS4_GAME` | clean DS4 | ↑ |
| 9 | `MODE_PS3` | DualShock3 (real PS3) | ↑ |
| 10 | `MODE_XBOX_OG` | OG Xbox (045E:0289) | #235의 `MODE_WAKE 10`과 충돌 |
| 11 | `MODE_DINPUT` | DirectInput | |
| 12 | `MODE_SINPUT` | SInput | |
| — | `MODE_MAX 12` | config.h:86 | |

연동 지점: `controllerFor()` (OpenPuck/controllers.cpp:20-53), `MODE_SUFFIX[]` (OpenPuck.ino:74-76, 13문자), `MODE_NAME[]` (OpenPuck.ino:330-341), `etypeForMode()` (config.h:117-143), `modeValid()` (config.h:106-109), 패널 `MODE_NAMES/MODE_ORDER/MODE_GLYPHS/MODE_DESC` (panel/status.js:14-33).

### 0.2 ripps WebUSB v30 (OpenPuck/webusb_config.cpp)

- blob: `p[2]=30`, `WB_PAYLEN 250` (line 133), TX 버퍼 `CFG_TUD_VENDOR_TX_BUFSIZE=256` (Makefile; static_assert line 137-139).
- 점유된 blob 바이트: `p[195]=g_rumbleStyle`, `p[196]=0x52` (RF marker, line 379-382 — upstream v22와 동일 의미), `p[197]=g_audioHapticGain`, `p[198]=g_audioHaptics`, `p[199..204]` LED, `p[205]=g_audioHapticStyle`, `p[206..207]` 트리거, `p[208]` 스피커, `p[209]` knee, `p[210]` createAsTouch, `p[211]` 프로필, `p[212..215]` grip strength, `p[216..247]` 햅틱 그리드 (HAP_COUNT=8, config.h:298), `p[248..251]` QA+Select 타깃. **즉 p[0..251] 전부 사용 중** — v31은 `p[252]+`로만 확장 가능 (TX 버퍼 상향 필요).
- op 공간: 유효 op = `0x01..0x1A`, `0x20..0x36` (파서 게이트 line 1101-1102). **0x27/0x28은 ripps v23의 Switch Pro 프레임/저장으로 점유** (line 1156, 1190). 여유: `0x1B..0x1F`, `0x37+`.
- device→host 프레임 마커: `0xA5`(blob) `0xA6`(capture) `0xA7`(bonds) `0xA8`(flight) `0xA9`(wedge) `0xAA`(lizard) `0xAB`(fwup ack) `0xAD`(RF) `0xAE`(SwPro) `0xAF`(motion) `0xB0`(map dump) `0xB1`(PCM). 여유: `0xAC`, `0xB2..0xFF`.
- 0x02 field 공간: 사용 중 = 1..116 개별 + `40..75`(per-type 40+et*9+k) + 80..88 + 97..116 + `120..151`(120+4k+t 그리드) + 152..155 + 156..159(156+LZH) + 190..252(legacy 무시). 여유: **117..119, 160..189, 232..238, 253+**.

### 0.3 포크별 충돌 출처 (실측)

| 출처 | SHA | 모드 | blob | op/field |
|---|---|---|---|---|
| upstream #342 PS5 auth | `512a406` | `MODE_PS5_AUTH 13`, `MODE_MAX 13`; `modeIsCleanPS`에 13 추가 | — | — |
| PR #343 Joy-Con 2 | `c341e20` (base `512a406`, 0-behind) | `MODE_SW_JC2 14`, `MODE_MAX 14`; `PS_MOUSE 3`, `PS_MAX 3` (config.h:64-65,181-182) | — | **field 102** = JC2 페어링 트리거 (webusb_config.cpp:1331-1341) |
| upstream #296 Xbox360 | `37444c2` | `MODE_MAX 12` 유지 — mode 1(`MODE_XBOX`) 자체를 콘솔용으로 재작성 (`xboxClean`, OpenPuck.ino diff) | PROTOCOL.md +67행 | Makefile/webusb_config |
| PR #235 MODE_WAKE | `7e703b5` | `MODE_WAKE 10` (= `MODE_XBOX_OG`과 충돌), `MODE_MAX 10` | v21: `p[195]=wakeMod`, `p[196]=wakeKey`, `WB_PAYLEN 195` | — |
| crazynoob458 SW Pro2 | `3f07eb6` (base `0020aa6`) | `MODE_SW_PRO2 13` (= #342의 13과 충돌) | — | — |
| caden/main | — | — | `WB_PAYLEN 196`, `p[197]=WB_CAPS` (WB_CAP_* line 113-119) | ops `0x26`(전체 패들 프로필→`0xB4`), `0x27`(교체 7B), `0x28`(활성화 3B); 프레임 `0xB4`/`0xB5`(linkstats) |
| Koutasora/main `b7f0de7` | — | — | v23: `p[197]=g_binds.active`, `WB_PAYLEN 202` | ops `0x26..0x2A`(binds: 0x26 read→`0xB2`, 0x27 live→`0xB0`, 0x28 stage, 0x29 apply, 0x2A activate→`0xB3` ack), `0x2B` host byte; 프레임 `0xB4`=진단 |
| PR #219 XIAO | `42af0ca` | — | `p[195]=g_modeLed` (upstream v22 기준) | — |
| PR #290 status-led | `1c92d03` | — | "v22", `WB_PAYLEN 200`, `p[196]=g_ledMode` | — |

핵심 충돌 정리:
1. **p[197]**: caden `WB_CAP` vs ripps `audioHapticGain` vs Koutasora `binds.active` → ripps 베이스에서는 ripps 의미 유지, capability는 v31 신구역으로.
2. **p[195]/p[196]**: upstream v22/ripps v30은 rumble style/RF marker로 점유 → #219(`p[195]`), #235(`p[195..196]`), #290(`p[196]`) 모두 **재배치 필수**.
3. **ops 0x26-0x28**: caden(패들 프로필) vs Koutasora(binds) vs ripps(0x27/0x28 점유) → v31 `0x37+`로 재배치.
4. **프레임 0xB0/0xB4**: ripps `0xB0`=map dump vs Koutasora `0xB0`=live state; caden `0xB4` vs Koutasora `0xB4` → v31 단일 할당.
5. **field 102**: ripps v24 = trigger deadzone vs #343 = JC2 pairing → v31 field 160+로 이전.
6. **모드 번호**: 10(XBOX_OG vs WAKE), 13(PS5_AUTH vs SW_PRO2) → §1 배치표.
7. **PS_ 값**: ripps `PS_DPAD_TOUCH=3`/`PS_DPAD_CLICK=4`/`PS_DISABLED=5`/`PS_MAX=5` (config.h:218-224) vs caden `PS_DPAD=3`/`PS_MAX=3` vs #343 `PS_MOUSE=3` → §3.

---

## 1. 산출물 1 — 모드 ID 체계 단일화 설계

### 1.1 배치표 (v31 최종안)

원칙: 기존 값(0..12)은 **절대 재번호화하지 않음** (CONFLICT_MATRIX §4). 새 구현은 빈 번호부터 순차 배정.

| ID | 심볼 (신규 정의 위치: config.h) | 이름 | 출처 SHA | `etypeForMode` | clean? | 상태 |
|---|---|---|---|---|---|---|
| 0..12 | 기존 `MODE_*` | — | ripps `ea8cf8b` | 기존대로 | 기존대로 | **불변** |
| 13 | `MODE_PS5_AUTH 13` | PS5 real console (P5General auth) | `512a406` (#342) | `ET_DS5` | yes — `modeIsCleanPS()`에 추가 (upstream과 동일, 512a406:config.h:70-71) | 채택 |
| 14 | `MODE_SW_JC2 14` | Joy-Con 2 BLE + 광마우스 | `c341e20` (#343) | `ET_SWITCH` (c341e20:config.h:104) | no — USB는 CDC+WebUSB만, HID 미노출 (`keepCdc` 예외) | 채택 |
| 15 | `MODE_XBOX360 15` | Xbox 360 console (libxsm3 auth) | `37444c2` (#296) — 파일을 `mode_xbox360.*`로 개명하여 이관 | `ET_XBOX` | yes — `xboxClean` 치환 (`g_usbMode==MODE_XBOX360`) | 채택 (신규 모드로) |
| 16 | `MODE_WAKE 16` | wake keyboard (Alt+P) | `7e703b5` (#235, 10→16 재번호) | `ET_NONE` | n/a (키보드만 노출) | partial-port 또는 defer |
| 17 | `MODE_SW_PRO2 17` | Switch 2 Pro USB (057E:2069) | `3f07eb6` (13→17 재번호) | `ET_SWITCH` | yes | **defer (M4)**, 번호 예약 |
| — | `MODE_MAX 16` | (17은 예약, PRO2 착수 시 17로 확정) | — | — | — | — |

구체 변경 파일:줄 (구현 시):
- `OpenPuck/config.h:60-86` — 위 표대로 `#define` 추가, `MODE_MAX 16`. `modeValid()`(106-109)는 `m<=MODE_MAX`라 자동 확장. `modeIsCleanPS()`(91-94)에 `MODE_PS5_AUTH` 추가. `etypeForMode()`(117-143)에 13→ET_DS5, 14→ET_SWITCH, 15→ET_XBOX, 16→ET_NONE(default) 추가.
- `OpenPuck/OpenPuck.ino:74-76` — `MODE_SUFFIX[]` 13→17문자 확장: 13=`'A'`(auth), 14=`'2'`(#343과 동일), 15=`'6'`(xbox**360**), 16=`'W'`(wake). (기존 'X','3' 등과 중복 금지 — '3'은 PS3, '2'는 미사용 확인.)
- `OpenPuck/OpenPuck.ino:330-341` — `MODE_NAME[]` 13..16 추가: `"PS5(auth)"`, `"SWITCH2(joycon2+mouse)"`, `"XBOX360(console)"`, `"WAKE(kbd)"`.
- `OpenPuck/controllers.cpp:20-53` — `controllerFor()`에 `case MODE_PS5_AUTH: return &g_ps5Auth;` 등. 13/14/15는 각 mode 파일의 싱글톤, 16은 `&g_wakeKbd`.
- `OpenPuck/controllers.h:21-90` — `IController`에 `virtual bool pollRadioCoex() { return false; }` 추가 (#343이 신설한 virtual; ripps IController와 병합).
- `OpenPuck/OpenPuck.ino` loop() — `g_active->pollRadioCoex()`가 true면 `rfDiagTask()`/`rfLinkTask()` 스킵하고 coex 스텝 실행 (#343의 두 측정 블록 게이팅 이식).
- `panel/status.js:14-33` — `MODE_NAMES`, `MODE_ORDER`, `MODE_GLYPHS`, `MODE_DESC`를 17 엔트리로 확장.
- `docs/PROTOCOL.md` §9 (line 321+) — 모드 표에 13..17 행 추가.

### 1.2 모드 전환 라이프사이클 (현행 구조 + 설계 요건)

현행은 **전면 리부트 기반**이며 이를 유지한다:

```
사용자/패널 op 0x03 (webusb_config.cpp:1916-1927)
  → modeSwitchReboot(m) (OpenPuck.ino:129-148)
      → saveMode(m) (modeValid 게이트)
      → btnmapFlush(); cfgSaveFlush()   // 대기중 설정 flush
      → USBDevice.detach() + delay(120ms)  // 호스트 ghost device 방지
      → faultDiagArmIntentionalReset()     // 리셋 원인 분류
      → NVIC_SystemReset()
  → setup(): g_active = controllerFor(g_usbMode) (line 206)
      → g_active->beginPool() / begin() (line 237, 297)
      → usbReenumerate(k): usbIdentity() + mountSlots(k) (line 84-110)
```

- `IController`에는 `begin()`만 있고 `end()`는 없다 — 모드 종료는 MCU 리부트로만 이뤄지므로 `end()` 추가는 **불필요**; 단 #343의 mode 14는 RAM VTOR + ISR 우선순위를 점령하므로 "리부트=복원"계약이 성립함을 문서화 (펌웨어 업데이트 시 NVMC 직접 쓰기 인터락만 추가: `bleShutdownForUpdate()` 패턴, upstream/ble-test `5681908` 참고 — 미구현, 실기 미검증).
- 워치독: `NRF_WDT` CRV=8s (OpenPuck.ino:374-381), loop()에서 `RR[0]` feed (line 402). mode 14 진입 시 `NVIC_SetPriority(WDT_IRQn,2)` + `SCB->VTOR`를 RAM으로 교체하므로 (jc2_ll_nrf52.c) **mode 14 한정으로 기존 8s 복구가 약화**됨 — 설계 요건: (a) mode 14에서 WDT priority 하향은 모드 진입 시에만, 리부트 전환이라 복원 불필요; (b) `save_bond_fs`의 LittleFS erase(최대 85ms)가 BLE 갭 안에서 supervision 끊김을 유발할 수 있으므로 "connected 중 erase 회피" 계약으로 수정 선행 (joycon2-ble.md §1 Risks 1); (c) fw_update NVMC 인터락 추가 권고. 모두 **실기 미검증**.
- WebUSB op 0x03은 `modeValid(m)` 게이트만 거치므로 MODE_MAX 확장만으로 13..16 전환 가능 — 패널은 blob ver≥31 + cap bit로만 노출 (§2.3).

---

## 2. 산출물 2 — WebUSB v31 프로토콜 설계

### 2.0 원칙

1. **append-only**: ripps v30의 모든 offset/op 의미 불변. (CONFLICT_MATRIX §3; upstream webusb_config.cpp:324의 "append-only at p[196]" 규칙과 동일 철학.) ripps v30이 이미 `p[0..251]`을 점유했으므로 v31 신구역은 `p[252]+`.
2. **단일 버전 계보**: `p[2]=31` (`WB_PAYLEN` 250→260). upstream v22/#235 v21/#290 "v22"는 이 계보에서 historia로만 참조.
3. **capability negotiation**: 패널은 `p[2]>=31` AND `p[252]`(WB_CAP) 비트로 기능 노출 (§2.3). 구 패널(v30)은 p[2]=30을 보고 기존대로 동작.

### 2.1 v31 blob 재배치안

변경: `WB_PAYLEN 250→260` (webusb_config.cpp:133), `p[2]=31`, Makefile `CFG_TUD_VENDOR_TX_BUFSIZE 256→512` (RAM +256B, static_assert line 137은 `2+WB_PAYLEN` 연동이라 자동 수용). 패널은 `transferIn(128)` 2패킷→3패킷 (panel/protocol.js:169 `readFrame(0xA5,12)`의 길이 인자만 상향).

| blob 바이트 | v31 내용 | 출처/근거 |
|---|---|---|
| `p[0..251]` | **불변** (v30 의미 그대로) | append-only |
| `p[252]` | `WB_CAP` 비트맵: bit0=PADDLE_PROFILES(caden), bit1=LINKSTATS, bit2=PAD_DPAD(PS_DPAD_TOUCH/CLICK 존재), bit3=LAYOUT_FLIP, bit4=MODE_PS5_AUTH(13), bit5=MODE_SW_JC2(14), bit6=MODE_XBOX360(15), bit7=MODE_WAKE(16) | caden `WB_CAP_*`(p[197])를 이리로 relocation — **p[197]=audioHapticGain 유지** |
| `p[253]` | `WB_CAP2`: bit0=JC2_BLE 구현 존재, bit1=PS5_AUTH 어댑터 attached, bit2=PRO2 예약(17), rest 0 | #343/#342 |
| `p[254]` | wake hotkey modifier | #235의 `p[195]=wakeMod` relocation; field 161 |
| `p[255]` | wake hotkey HID usage | #235의 `p[196]=wakeKey` relocation; field 162 |
| `p[256]` | JC2 상태 nibble: bit0=connL, bit1=connR, bit2=pairing, bit3=secured | #343 (field 102를 대체하는 상태 보고) |
| `p[257]` | `g_modeLed` (XIAO RGB 모드 컬러) | #219의 `p[195]=g_modeLed` relocation; field 163 |
| `p[258..261]` | 예약 (0) | — |

### 2.2 v31 op / 프레임 / field 재배치표

파서 게이트 (webusb_config.cpp:1101-1102)를 `(op<0x01||op>0x1A)&&(op<0x20||op>0x42)`로 확장. 길이 테이블 (1121-1137)에 신규 op 추가.

| v31 op | 길이 | 동작 | device→host 응답 | 원래 위치 |
|---|---|---|---|---|
| `0x01..0x1A`, `0x20..0x36` | 불변 | ripps v30 그대로 | 불변 | — |
| `0x37` | 1 | 전체 패들 프로필 덤프 요청 | `0xB6` 프레임 | caden `0x26`(+`0xB4`→`0xB6`) |
| `0x38` | 7 | `[et][prof][L4][R4][L5][R5]` 프로필 교체 | `0xB6` | caden `0x27` |
| `0x39` | 3 | `[et][prof]` 프로필 활성화 | `0xB6` | caden `0x28` |
| `0x3A` | 1 | 연결 품질 스냅샷 | `0xB7` 프레임 | caden `0xB5` |
| `0x3B` | 2 | binds 청크 read `[idx]` | `0xB2` | Koutasora `0x26` |
| `0x3C` | 2 | binds live state `[slot\|0xFF]` | **`0xB9`** (0xB0은 ripps 점유) | Koutasora `0x27`(+`0xB0`→`0xB9`) |
| `0x3D` | 가변 | binds 청크 stage `[idx][len][data]` (0x21과 동일 resync 게이트) | `0xB3` ack | Koutasora `0x28` |
| `0x3E` | 1 | stage된 binds 검증/적용/저장 | `0xB3` | Koutasora `0x29` |
| `0x3F` | 2 | `[profile]` binds 활성화 (+확인 진동) | `0xB3` | Koutasora `0x2A` |
| `0x40` | 1 | JC2 페어링 트리거 (1=pair, 2=grip pulse) | blob `p[256]` 갱신 | **#343 field 102** (ripps 102=trigger deadzone과 충돌) |
| `0x41` | 1 | JC2 상세 상태 요청 (connR/L, sec, ltk, ci) | `0xBA` 프레임 | #343 CDC `JC2_STATUS`의 WebUSB 버전 |
| `0x42` | 3 | wake hotkey 설정 `[mod][key]` | blob `p[254..255]` | #235 |

프레임 마커 v31 할당 (ripps 기존 `0xA5..0xB1` 불변, 여유분 사용):

| 마커 | v31 의미 | 비고 |
|---|---|---|
| `0xB2`, `0xB3` | Koutasora binds 청크/ack | ripps 미사용 — 그대로 |
| `0xB6` | caden 패들 프로필 덤프 | caden `0xB4` relocation |
| `0xB7` | caden 연결 품질 | caden `0xB5` relocation |
| `0xB8` | Koutasora 진단 프레임 | Koutasora `0xB4` relocation (caden과 충돌 회피) |
| `0xB9` | Koutasora live state | Koutasora `0xB0` relocation (ripps 0xB0 점유) |
| `0xBA` | JC2 상태 (`[ver][connL][connR][secL][secR][ltkL][ltkR][ciL][ciR]`) | #343 |

field (op 0x02) v31 — ripps 점유(§0.2) 회피, 여유구간 160..189 사용:

| field | v31 내용 | 출처 |
|---|---|---|
| `160` | JC2 pairing/grip pulse (1/2) — op `0x40`과 동일 효과, 하위호환용 | #343의 field 102 **이전** |
| `161` | wake modifier byte | #235 |
| `162` | wake HID usage | #235 |
| `163` | `g_modeLed` (XIAO RGB) | #219 |
| `164..189` | 예약 | — |

### 2.3 capability negotiation 설계

- 펌웨어: `p[2]=31` + `p[252]/p[253]` caps. 예: mode 14 구현이 ito 들어오면 bit5=1; 패널은 bit를 보고 모드 버튼 14를 노출.
- 패널: `panel/protocol.js`의 버전 게이트 패턴 (line 52-53의 "ver≥16 아니면 0x11 미전송" 논리와 동일하게) — `applyBlob`에서 `ver>=31 && (cap & bit)`일 때만 해당 UI/ops 전송. 구 펌웨어(v30)에는 cap 바이트가 0으로 읽히므로(짧은 blob은 0 패딩) 모든 신기능 자동 숨김.
- 하위호환: v31 펌웨어 + 구 패널(v30) — 패널은 `p[2]=31≥30`을 보고 기존 필드/ops만 사용, 신구역 무시. **단방향 안전**.

### 2.4 패널/PROTOCOL.md 갱신 지점 목록

| 파일 | 변경 |
|---|---|
| `panel/protocol.js` | `readBlob` 길이, ver≥31 게이트, ops `0x37..0x42` 송신, 프레임 `0xB6..0xBA` 수신 |
| `panel/status.js` | `MODE_NAMES/MODE_ORDER/MODE_GLYPHS/MODE_DESC` 17 엔트리 (§1.1), blob `p[252..257]` 파싱 |
| `panel/profiles.js` | caden 패들 프로필 UI → ops `0x37..0x39` |
| `panel/rf.js` | caden linkstats → op `0x3A`/`0xB7` |
| `panel/app.js` | 모드 전환 확인 대화상자에 13..16 clean-mode 경고 (§1.1의 clean 열) |
| `panel/types.js` | PS_DPAD_TOUCH/CLICK(3/4) + PS_MOUSE(6) 값 (§3) |
| `docs/PROTOCOL.md` | §9 모드 표 13..17행; §10에 v31 op/field/blob 표 추가 (기존 표는 "v30까지"로 명시) |
| 번들 재생성 | `make panel` → `docs/index.html` 갱신; 게이트: `python3 tools/build_panel.py --check` (pr-check.yml:43-45) 통과 필수 |

---

## 3. 산출물 3 — config 값 충돌 정리 설계

### 3.1 PS_* enum 통합안 (ripples enum 기준)

| 값 | ripps (config.h:218-224) | caden | #343 | v31 결정 |
|---|---|---|---|---|
| 0 | `PS_OFF` | `PS_OFF` | `PS_OFF` | 불변 |
| 1 | `PS_LEFT` | `PS_LEFT` | `PS_LEFT` | 불변 |
| 2 | `PS_RIGHT` | `PS_RIGHT` | `PS_RIGHT` | 불변 |
| 3 | `PS_DPAD_TOUCH` | `PS_DPAD` (동일 의미: 패드=D-pad) | `PS_MOUSE` ⚠ | **3 = `PS_DPAD_TOUCH` 유지**. caden 값 3은 의미 동일하여 **파일 호환** |
| 4 | `PS_DPAD_CLICK` | (없음) | — | 불변 |
| 5 | `PS_DISABLED` | (없음) | — | 불변 |
| 6 | — | — | `PS_MOUSE` (3→6 **재번호**) | **`PS_MOUSE 6`, `PS_MAX 6` 신설** — #343의 3이 ripps에서는 DPAD_TOUCH이므로 6으로 |

- `g_padStickCfg[ET_COUNT][2]`에 저장되는 값이므로 재번호는 cfg.bin에 직접 영향: ripps 기기에는 6이 저장된 적 없음 → `loadCfg`의 `c.padStick[i][k] <= PS_MAX` 게이트(config.cpp:517-521)가 6까지 naturally 확장, 구 파일(≤5)은 무손. caden 포크 기기에서 온 cfg.bin의 3은 PS_DPAD_TOUCH으로 해석 — caden의 PS_DPAD와 의미 동일하여 **오히려 안전**.
- `panel/types.js:23` ("3 touch, 4 click")에 6=mouse 추가.

### 3.2 cfg.bin 스키마 / migration

현행 메커니즘 (config.cpp:277-335, 446-530):
- `CFG_MAGIC 0xCF` + struct `Cfg` + **tail-append 정책**: 신 필드는 struct 끝에만 추가, `CFG_LEN_MIN = offsetof(Cfg, chordDpad)` 이하의 짧은 파일도 수용, 0xFF prefill이 "미설정→기본값".
- 모드 관련 저장값: `Cfg.mode`, `Cfg.bootMode`, `Cfg.chordBtn[3]`, `Cfg.chordDpad[4]` — 모두 `modeValid()` 게이트로 로드 (config.cpp:486-505). **MODE_MAX 12→16 확장은 기존 cfg.bin에 안전**: 구 파일에는 13+ 값이 없고, 0xFF는 기본값으로 떨어짐.

v31 설계:
1. `CFG_MAGIC` **0xCF 유지** (레이아웃 변경 아님 — 모드 번호만 늘었을 뿐, 저장 구조 불변).
2. 신 영속 필드(wake hotkey `mod/key`, JC2 본드 메타, `g_modeLed` 등)가 필요하면 `struct Cfg` **tail에만** 추가하고 `CFG_LEN_MIN`은 현행 유지 (구버전 파일 수용 유지).
3. migration 테스트 (tests/storage/run.py 패턴 — 호스트 clang 심빌드):
   - golden fixture 추가: `tests/storage/fixtures/cfg_v30_full.bin` (현 `sizeof(Cfg)` 길이), `cfg_v30_short.bin` (CFG_LEN_MIN 길이), `cfg_blank.bin`.
   - 단언: (a) short 파일 로드 시 tail 필드=기본값; (b) `padStick=3`→`PS_DPAD_TOUCH`, `padStick=6`→`PS_MOUSE`(신규), `padStick=7`→무시; (c) `chordBtn`에 13..16이 저장된 파일을 MODE_MAX=16 펌웨어가 로드하면 유지, MODE_MAX=12인 구 펌웨어에서는 기본값 — 회귀는 "구 펌웨어가 신 cfg를 읽지 않음" 방향이라 안전; (d) magic 불일치 시 전량 기본값 + 재작성.
   - golden 갱신 절차: `struct Cfg` 변경 시 `tests/storage/run.py`가 fixture를 재생성하는 `--update-golden` 플래그 추가를 설계하고, PR 본문에 "golden 재생성 커밋" 명시. (현 run.py는 healthy.bin.gz(LittleFS 이미지)를 마운트 테스트에만 사용 — cfg golden과 분리.)
4. LittleFS 레벨: `storageWriteFile`의 tmp+rename 원자적 쓰기 (tests/storage/run.py에서 검증됨) — 모드 전환 시 `saveMode`도 동일 경로.

---

## 4. 산출물 4 — 실행 계획 (커밋 분할, 게이트 포함)

로컬 게이트 (BASELINE.md §5): `make build` 성공 + host 논리 테스트 16종 (`for t in tests/*/run.py; do python3 "$t"; done`, pr-check.yml:57과 동일 명령) — 기지 실패 `hd_rumble`, `pad_ticks`는 포팅 전후 diff 없음으로 판정. CI는 현재 부재 (모든 workflow가 타 저장소 조건) — "CI 검증됨" 표기 금지.

| 순서 | 커밋 | 내용 (파일) | 의존성 | 게이트 |
|---|---|---|---|---|
| C1 | `mode-table: unify mode IDs 13-16, PS_MOUSE=6` | config.h (MODE_13..16, MODE_MAX=16, PS_MOUSE=6, modeIsCleanPS/etypeForMode), OpenPuck.ino (MODE_SUFFIX/MODE_NAME), controllers.{h,cpp} (빈 case → `&g_steamPuck` fallback 유지, `pollRadioCoex` virtual 추가), panel/status.js (17 엔트리), docs/PROTOCOL.md §9, tests/storage golden fixture 추가 | 없음 | make build + 16 tests + `tools/build_panel.py --check` |
| C2 | `port #342: MODE_PS5_AUTH=13 (512a406)` | `mode_ps5_auth.{cpp,h}` (713+22줄), MAX3421E SPI host 드라이버, controllers.cpp case 13, OpenPuck.ino clean-PS 게이트, docs/PS5_AUTH.md, tools/p5_check.py | C1 (13번 선점) | make build + tests |
| C3 | `port #343: MODE_SW_JC2=14 (c341e20 + d306df0)` | `OpenPuck/src/libjoycon2/` (17파일, MIT LICENSE+NOTICE), `jc2_esb_coex.{cpp,h}`, `mode_joycon2_ble.{cpp,h}`, `jc2_pad_mouse.{cpp,h}`, controllers case 14 + loop 게이팅, `PS_MOUSE=6` 사용으로 전환, `save_bond_fs` erase 회피 수정, serial_console `JC2_*`, webusb field 102→**v31 op 0x40/field 160로 이전** (C4와 함께 landed 원칙 — C3에서는 임시로 field 160 사용), tests/joycon2/, tools/test-joycon2.py (+CI 연결은 CI 복구 후) | C1, C2 (config.h 13/14 동시 편집 회피 + upstream과 번호 일치) | make build + tests + `tools/test-joycon2.py` + .map RAM/flash 확인 |
| C4 | `webusb v31: blob p[252..261], ops 0x37-0x42, frames 0xB6-0xBA, caps` | webusb_config.cpp (WB_PAYLEN 260, p[2]=31, 파서 게이트 0x42까지, cap 바이트, op 핸들러), Makefile (TX_BUFSIZE 512), panel/protocol.js + 신기능 패널 파일, `make panel`, docs/PROTOCOL.md §10 | C1 (cap bit가 모드 존재 광고), C3의 field 102 이전 | make build + tests + panel jsdom 테스트(4종) + `build_panel.py --check` |
| C5 | `port #296 as MODE_XBOX360=15 (37444c2 → mode_xbox360.*)` | `mode_xbox360.{cpp,h}` (구 mode_xinput.cpp 재작성본을 개명), `xinput_auth.{cpp,h}`, `xinput_auth_platform.cpp`, `xinput_descriptors.h`, `xinput_strings.cpp`, `xinput_usb.cpp`, `OpenPuck/src/libxsm3/` (LICENSE+NOTICE), tests/xinput/, tools/test-xinput.py, tools/check-xinput-usb.py; ripps `mode_xinput.cpp`(mode 1, PC용) **무변경**; `xboxClean`을 `MODE_XBOX360`로 치환 | C1 | make build + tests + test-xinput.py |
| C6 (defer) | `port #235 as MODE_WAKE=16 (7e703b5)` | `mode_wake.{cpp,h}`, docs/WAKE_MODE.md, blob p[254..255]/field 161-162 (C4에서 자리만 확보) | C1, C4 | make build + tests |
| C7 (defer, M4) | `crazynoob458 MODE_SW_PRO2=17 (3f07eb6)` | `mode_switch_pro2.cpp` 단독 추출 가능성 선검증, haptics 선별 추출 (워커 B 협의) | C1 | — |

### 4.1 순서 권고와 의존성 reasoning

- **#342 → #343 → #296 순**: #343의 base는 `512a406`(=13점유) 위 0-behind이므로, ripps에서 #343을 먼저 포팅하면 config.h의 `MODE_MAX 13→14` 주변 컨텍스트가 upstream과 달라 3-way 병합 비용이 증가한다. #342를 먼저 올리면 13/14가 upstream과 **동일 번호**로 확정되어 이후 문서·패널·cfg.bin 모두 번호 혼선 없음. #296은 ripps의 `mode_xinput.cpp`를 덮어쓰는 방식이므로 **파일 개명(`mode_xbox360.*`)으로 우회** — 순서상 #343 이후에 해도 충돌 없음 (상이한 파일).
- **v31은 모드 정비(적어도 C1) 이후**: cap bit(`p[252]`)가 "mode 13/14/15/16 구현 존재"를 광고해야 패널이 해당 버튼을 노출하므로, 프로토콜만 먼저 올리면 패널이 빈.cap을 보고 버튼을 숨겨야 해 사용자 혼란. 단 append-only라 **v31 스켈레톤(버전 바이트+caps 자리만)은 C1과 같은 마일스톤에 함께 올려도 무방** — 권고: C1에 `p[2]=31` 선반영은 보류, C4에서 일괄.
- **C3의 field 102 문제**: #343은 field 102를 쓰지만 ripps v24는 trigger deadzone으로 사용 중. C3에서 바로 field 160/op 0x40로 이전(C4과 의미 동일)하여 C4는 순수 추가만 되게 한다.

### 4.2 리스크와 대응

| 리스크 | 심각도 | 대응 |
|---|---|---|
| cfg.bin migration — MODE_MAX 확장으로 chordBtn 13..16이 구 펌웨어에서 invalid→valid | 낮음 | 구 펌웨어는 신 cfg를 안 쓰고, 신 펌웨어는 구 cfg의 0xFF를 기본값 처리 (config.cpp:486-505). golden fixture로 회귀 테스트 (§3.2) |
| PS_MOUSE=6 재번호 — #343 코드 내 `PS_MOUSE` 하드코딩 | 중간 | C3 포팅 시 전량 `PS_MOUSE`(값 6)으로 치환, grep으로 0건 확인 게이트 |
| 패널 번들 최신성 게이트 — panel/*.js 수정 후 `make panel` 미실행 시 pr-check 실패 | 중간 | 모든 패널 변경 커밋은 `python3 tools/build_panel.py` 실행을 포함해야 `docs/index.html`이 갱신됨; 로컬 게이트에 `--check` 추가 |
| mode 14 RAM — libjoycon2 약 18-20KB 추가 (joycon2-ble.md §1 Risks 6) | 중간 | C3 게이트에 `.map` 파싱 단언 추가 (RAM 237,568B 중 53,672B 사용 기준 +20KB 여유) |
| mode 14 WDT priority 2 하향 + RAM VTOR — 기존 8s watchdog 복구 약화, fw_update NVMC 인터락 부재 | 높음 | C3에 `save_bond_fs` erase 회피 + fw-update 인터락(ble-test 패턴) 선반영; 실기 1시간 연속 시험은 **미검증**, 사용자 절차: joycon2-ble.md §1 Acceptance |
| flash 384KB `FWUP_MAX_IMG` 예산 (BASELINE.md §2) | 중간 | C2/C3/C5 각 커밋에서 빌드 산출물 크기 기록, 384KB 초과 시 C5 이후로 분리 |
| op 0x37+ 파서 게이트 누락 시 신 op 조용히 drop | 낮음 | line 1101 게이트 확장 + tests/final_webusb에 v31 op 왕복 테스트 추가 |
| CI 부재 — 회귀 보호 없음 | 중간 | 로컬 게이트(make build+16 tests) 자동화 스크립트 `tools/` 추가 검토; CI 복구 전 "CI 검증" 표기 금지 (BASELINE.md §5) |

### 4.3 미검증 항목 (실기 없음 — 사용자 실행 절차)

| 항목 | 사용자 검증 절차 |
|---|---|
| mode 13 PS5 auth 실기 | `docs/PS5_AUTH.md`의 배선/브링업 + `tools/p5_check.py`로 서명 스트림 확인, modded PS5 또는 UHS mini v2.0에서 실기 (512a406 커밋 메시지 기준 "bench-verified, not yet on a real PS5") |
| mode 14 페어링/200Hz/공존 | joycon2-ble.md §1 Acceptance 1-7 (WebUSB op 0x40 페어링 → `JC2_STATUS` ci=4 확인 → 60초 0x000E 보고율 ≈200Hz 스니퍼 → back4+A 복귀 → 리부트 후 자동 재연결) |
| mode 15 Xbox360 콘솔 인증 | tests/xinput fixtures로 crypto 회귀 + 실 Xbox 360에서 인증/입력 시험 |
| mode 16 wake 핫키 사이클 | S5 상태 PC에서 SC2 연결 시 Alt+P 전송→부팅→puck 복귀 (7e703b5 Acceptance) |
| v31 패널 하위호환 | v30 펌웨어에 v31 패널 연결 시 신기능 자동 숨김 확인; v31 펌웨어에 구 패널 연결 시 p[2]=31≥30으로 기존 동작 확인 |

---

## 5. 결정 요약 (구현자가 그대로 따르는 체크리스트)

1. 모드: 13=`MODE_PS5_AUTH`(#342), 14=`MODE_SW_JC2`(#343), 15=`MODE_XBOX360`(#296, 파일 개명), 16=`MODE_WAKE`(#235, 10→16), 17=`MODE_SW_PRO2` 예약(crazynoob458, defer), `MODE_MAX 16`. 기존 0..12 불변.
2. blob: v31=`p[2]=31`, `WB_PAYLEN 260`, TX 버퍼 512; 신구역 `p[252]`=WB_CAP, `p[253]`=WB_CAP2, `p[254..255]`=wake hotkey, `p[256]`=JC2 상태, `p[257]`=g_modeLed; `p[0..251]` 불변.
3. op: ripps `0x01..0x1A`,`0x20..0x36` 불변; 신 `0x37..0x3F`=caden/Koutasora 재배치, `0x40`=JC2 pair, `0x41`=JC2 status, `0x42`=wake hotkey; 프레임 `0xB6..0xBA` 신할당, Koutasora `0xB0→0xB9`/`0xB4→0xB8`, caden `0xB4→0xB6`/`0xB5→0xB7`.
4. field: 신 `160`=JC2(#343의 102 이전), `161/162`=wake, `163`=modeLed; ripps 기존 필드 불변.
5. config: ripps PS enum 기준, `PS_MOUSE=6` 신설(`PS_MAX 6`), caden `PS_DPAD=3`≡`PS_DPAD_TOUCH=3` 호환; `CFG_MAGIC 0xCF` 유지 + tail-append + tests/storage golden fixture.
6. 순서: C1 테이블 → C2 #342 → C3 #343 → C4 v31 → C5 #296 → C6/C7 defer. 각 커밋 게이트 = `make build` + `tests/*/run.py` 16종(기지실패 2종 diff 확인) + 패널 변경 시 `tools/build_panel.py --check`.
