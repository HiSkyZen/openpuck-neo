# 햅틱 엔진 감사 보고서 (워커 B — docs/audit/haptics.md)

- 기준일: 2026-12-01 (KST). 감사 대상 고정 SHA는 `docs/audit/SOURCES.md` §2 참조.
- 범위: ripps/main 햅틱 스택 전체, ripps 햅틱 브랜치 10개, PR #238 / #346 / #303, puck_hid/OpenPuck.ino의 0x88 처리, PCM 큐 설계(계획서 4.2절 대조), 햅틱 설정 스키마.
- 방법: git 읽기 전용 명령(log/diff/show/cherry/cherry-mark/ls-tree)으로만 조사했다. 코드와 diff를 직접 읽고 PR 제목·문서 설명은 교차검증만 했다. **실기 없음 — 모든 동작 검증은 미검증**이며 말미에 사용자 검증 절차를 제시한다.
- 표기: SHA는 7자리 축약, 심볼·경로는 영문 원문 그대로.

---

## 0. 감사 범위/방법 요약

| 대상 | ref / SHA | 결과 요약 |
|---|---|---|
| ripps/main 햅틱 스택 | `ripps/main` = `ea8cf8b` | M1(PCM relay)·M2(DualSense Audio + Switch HD Rumble) 모두 구현 완비. 단일 햅틱 엔진 소스로 채택 가능 |
| ripps 햅틱 브랜치 10개 | `ripps/dualsense-haptic` 등 | 전부 main에 병합됨(ancestor). 유일한 예외 1커밋도 main의 동일 기능의 진화형으로 커버됨 |
| PR #238 | `refs/audit/pr/238` = `3e2e07e` | ripps/main에 완전히 포함된 **구버전 스냅샷**. PR 대신 ripps/main을 소스로 채택 |
| PR #346 | `refs/audit/pr/346` = `49511cf` | 0x88 릴레이라는 점은 ripps/main이 상위집합. 단, 단일 flush라 8 kHz 스트림에서 underrun |
| PR #303 | `refs/audit/pr/303` = `6fdd6eb` | AI(Codex) 작성. 햅틱 부분은 ripps/main의 열등한 구버전과 동일 구조 — 전부 duplicate |
| upstream/main 비교 | `upstream/main` = `512a406` | 0x88 PCM relay·UAC1 오디오·HD Rumble **모두 없음**(0x80–0x86만 relay, RELAY_MAXP=60) |

핵심 수치(코드로 확인): RF poll cycle `g_pollUs` = 4000 us = **250 Hz 고정**(ripps `rf_link.cpp:54-56`, upstream `config.cpp:88`). 0x88 PCM 프레임 = `[n][31 u-law L][31 u-law R]` = 63B, `PCM_SAMPLES 31`, `PCM_RATE_HZ 4000` (`haptics.h:199-207`). 따라서 4 kHz 스트림은 129 frames/s, 8 kHz(`PCM_FMT_ULAW_8K`, `0x86 {2,2,8}`)는 **258 frames/s > 250 Hz poll** — 계획서 4.2절 경고("8 kHz라고 해서 모든 전송 모드에서 같은 처리량이 보장되지 않는다")가 코드로 확인됨.

---

## 1. ripps/main 햅틱 스택 전체 — adopt

**Source.** `ripps/main` `ea8cf8b`: `OpenPuck/haptics.cpp` (1902줄), `haptics.h` (381줄), `mode_ps5_audio.cpp` (1055줄, upstream에 파일 자체가 없음), `mode_ps5_audio.h`, `puck_hid.cpp`, `mode_switch_pro.cpp`, `mode_ps5.cpp`, `config.cpp/h`, `webusb_config.cpp`, `docs/DUALSENSE_HAPTICS.md`, `tests/hd_rumble/run.py`, `tests/type_haptics/run.py`.

**Feature (실제 코드 기반).**

- **M1 — Steam PCM relay (full-rate).** `puck_hid.cpp` `handleSet()`: OUTPUT report `rid 0x80–0x89` 전체를 `isHaptic=true`로 `relayEnqueue` (ripps `puck_hid.cpp:285-316`; 코멘트에 0x87/0x88/0x89가 63B 샘플 스트림임을 명시). `rfConnFlushRelay()` (`haptics.cpp:1322`)는 type-05 framing `E3[1+rl][05][rid][data]`로 1 cycle 1프레임 송신 + backlog으로 동일 cycle에 2번째 프레임까지 송신(`rf_link.cpp:4479-4489`, 8 kHz 258/s를 250 Hz cycle에 맞추기 위함) + PCM 프레임(0x86–0x89) 무응답 시 동일 PID로 1회 즉시 재전송, 이후 cycle에 `PCM_RELAY_RETRIES=2`회 requeue (`haptics.cpp:1445-1472`), reply window `PCM_RX_WIN_US 1200`. 계측: `PcmDiag g_pcmDiag` (made/sent/acked/requeued/lost/evicted, 0x44 이벤트, replyUs 버킷, crcBad, queueDelay/madeGap, dryEnd/dryMid/dryStart, lateMin/Max/AtDry, flushSkip) — WebUSB op `0x35` → `0xB1` 프레임 (`webusb_config.cpp:726-740`).
- **M2a — DualSense 4채널 UAC1 오디오.** `mode_ps5_audio.cpp`: UAC1 class driver (custom `usbd_class_driver_t`, IAD 3개 인터페이스: AC + AS OUT 0x08 + AS IN 0x88), 48 kHz 4ch int16 (FL FR RL RR; ch3/ch4 = L/R LRA dedicated haptic tracks), ISO OUT 버퍼 392B x2 ping-pong. `processAudioSamples()` (`mode_ps5_audio.cpp:331`): 대역 분리 biquad(2.72 Hz split), zero-crossing 기반 주파수 추정, RMS→envelope(instant rise/halving fall, gate HAPTIC 400 / TONE 100 / WAVE 16), auto-gain ref (`AUTO_REF_MIN 8192`, 1/1024 sink), 4가지 style: RUMBLE(0x80)/TONE(0x83 tone, TONE_BANDS 40–250 Hz, 200 ms refresh 60 ms)/SPLIT/WAVE(기본; haptic 채널을 1.6 kHz LP → 4 kHz decimate → soft-limit → u-law → 0x88 grip PCM stream, `WAVE_HANG_MS 300`). Speaker도 PCM으로 grip에 합성(AGC target 0.7). DSP: `hapticSoftLimit`(knee `g_hapticLimitKnee`), `hapticLiftGain`(soft boost, cap 1.5–4x), `waveExpandGain`(level-dependent up to 2x, DualSense 실측). ISO endpoint wedge 감지 `isoWatch`(50 ms stall → close/reopen/re-arm, `g_pcmDiag.isoRecover`). usbd 800B 스택 보호를 위해 샘플 처리는 버퍼 단위로 하고 무거운 envelope 계산은 `ps5AudioTask()`(20 ms tick, loop)에서.
- **M2b — Switch Pro HD Rumble.** `mode_switch_pro.cpp` `hdrDecode()`: 4바이트 HD rumble 프레임의 4가지 packed mode(7-bit absolute / 5-bit relative amp / freq mix) 전부 디코드, per-motor 상태 유지, amplitude log2 1/32 → `g_hdrLevel[]` 16-bit, frequency → `g_hdrFrequency[band][i+64]` (160/320 Hz 중심 exp2). `haptics.cpp` `hapticHdTask()`/`hdPcmRun()`: 4 band를 sine 합성해 phase-continuous PCM을 grip으로 (`HD_PCM_RATE_HZ` = 4 kHz 기본, `OPK_HD_PCM_8K` 시 8 kHz), 고대역은 trackpad에 0x83 tone(`hdToneKeep`, HD_TONE_MS 120 / refresh 50 ms / step 2 dB, cut -128 dB),또는 0x80 rumble — style은 `g_typeHaptic[HAP_STYLE][ET_SWITCH]` (RUMBLE/TONE/SPLIT/WAVE). hang `HD_PCM_HANG_MS 500`, tail trim `HD_PCM_TAIL_MS 150` + 0x86 op1 stop. 이펙트 재시작 시 phase 리셋(issue #17 beat 방지).
- **공통 rumble 경로.** `hapticSteamRumble` → style shaping(integer-only, usbd ISR-safe: MONO/HEAVY/LIGHT/SWAP/PUNCHY/SOFT/HD) → `g_rumbleScale`% → `hapticUpdateRumble()`: legacy rumble + audio haptics를 같은 actuator에 가산(16-bit saturate), 20 ms throttle, STOP은 `RUMBLE_STOP_REPS=3` 버스트(NO-ACK relay에서 stop 분실 방지), stuck-rumble watchdog. `relayEnqueueFront()`로 trackpad click pulse는 PCM 프레임보다 우선.
- **릴레이 큐.** per-slot ring `g_rq[NSLOT][RELAY_QLEN=32]`, producer(usbd ISR + loop) PRIMASK 직렬화, consumer(rfConnFlushRelay)만 해당 slot drain, full 시 **oldest evict**(g_relayDrops++), 역desync guard cap → `g_ringFault`. `relayClearSlot()` on bonding. reconnect 시 `hapticCancelPendingOn(slot)`이 stale ON 프레임(0x80/0x82/0x83/0x81 pulse) void. post-connect block(`g_hapticBlockOn/Ms`)은 **양쪽 모두 현재 영구 비활성화** (`hapticOnReconnect`가 `g_hapticBlockUntil=0`으로; ripps `haptics.cpp:1560-1575`, upstream 동일).
- **Lizard/pad 햅틱.** `hapticTask()`가 id9(SETTING_LIZARD_MODE) keep, trackpad tick spacing/click pressure 설정(`padCtrlWrite`), PAD_HAPTICS_ON/CLICK/OFF per-type steering.

**Baseline delta (upstream 대비).** upstream `haptics.cpp` 904줄 vs ripps 1902줄. upstream은 OUTPUT 0x80–0x86만 relay하고 `RELAY_MAXP=60` (`upstream puck_hid.cpp:272`), 0x87–0x89 OUTPUT은 "settings"로 보고 relay하지 않음, `relayEnqueueFront`/PCM retry/PcmDiag/backlog 2nd flush/전체 UAC1/HD Rumble이 **없음**. ripps의 9개 upstream 미반영 커밋 중 햅틱 관련은 없음(주로 RF/페어링 — 다른 워커 영역). 반대로 ripps가 누락한 upstream 햅틱 변경도 없음: `git log --left-right --cherry-mark upstream/main...ripps/main`에서 햅틱 파일 관련 `<`(upstream-only) 커밋은 #295 DualSense framing fix(`ebeccd5`) 하나이며, ripps `mode_ps5.cpp`는 이미 해당 수정을 포함(자체 구현이라 patch-id는 다름).

**Dependencies.** TinyUSB UAC1 class driver 직접 구현(`uac1_get_driver`), `CFG_TUD_HID` 외에 오디오 EPC가 필요 — Makefile의 TinyUSB 오버라이드에 의존. `faultDiagTrace(FR_RELAY/FR_RINGF)`, `usbTxBoost/Unboost` (issue-72 livelock 회피) 사용.

**Evidence.** 위 파일 전부 `git show ripps/main:<path>`로 직접 독해. `docs/DUALSENSE_HAPTICS.md`는 코드와 대체로 일치하나 한 곳 불일치: §7은 "0x86을 매 stream start와 1초마다 재전송"이라 쓰였으나 코드(`hdPcmRun`, `waveUpdate`)는 "0x86은 stream당 1회만 — mid-stream 재전송 시 1초마다 stutter"로 정반대. **코드를 우선**.

**Risks.**
- usbd task 800B 스택에서 `processAudioSamples` 호출 — ripps가 pannableuras로 방어했으나 회귀 위험 (실기 필요).
- PCM stream이 relay ring을 점유하면 일반 feature command가 evict될 수 있음 — 현재 oldest-evict라 **오래된 command가 밀릴 수 있고** newest PCM이 우선. 정지 명령(0x9F/0x82 off)은 burst라 비교적 안전하나, ring full + 연속 PCM일 때 stop이 밀릴 Theoretically 가능 → 실기 검증 필요.
- `g_pcmUsPerSample[slot]`은 자체 stream(`hapticPcmStart`)에서만 설정되고 host가 보낸 0x86 format은 추적 안 함 → host 8 kHz stream의 `lateMin/lateMax` 계측이 4 kHz 기준으로 계산됨(진단 수치 왜곡, 동작에는 무관).
- Hang(500 ms)·pre-buffer(24–40 ms) 파라미터는 IMU 실측값이나 **실기 없이 phylogeny 확인 불가**.

**Decision.** **adopt** — ripps/main `ea8cf8b`의 햅틱 스택 전체를 단일 햅틱 엔진으로 채택. PR #238/#346/#303에서 별도 채택할 것은 없음.

**Acceptance (사용자 실기 검증 절차 — 전부 미검증).**
1. Steam + PadForge PCM 출력(8 kHz): WebUSB op 0x35 `0xB1` 프레임에서 `lost`/`dryMid`/`evicted` ≈ 0, `lateMax-lateMin` < 120 ms(컨트롤러 jitter buffer 한도) 확인.
2. 4 kHz vs 8 kHz(`0x86 {2,2,9}` vs `{2,2,8}`) 각각 10분 스트림: underrun(0x44 event 0x02 `dryMid`) 비교.
3. DualSense Full 모드 + Stellar Blade 등 wave 게임: 컨트롤러 IMU 캡처로 grip PCM 재생 확인.
4. Switch Pro HD: Fire Emblem/Crash Bandicoot packed-mode 게임에서 idle buzz absence 확인.
5. RF 1% 패킷 손실 환경에서 stop 분실 → stuck rumble 재현 안 됨(RUMBLE_STOP_REPS burst) 확인.

---

## 2. ripps 햅틱 브랜치 10개 — 전부 already-in-ripps/main

**Source.** `ripps/dualsense-haptic`, `feat/trigger-haptics`, `feat/per-type-haptics`, `feat/ds5-wave-scale`, `feat/switch-hd-grip-limiter`, `fix/hd-wave-onset-phase`, `fix/switch-hd-rumble-click`, `feat/lizard-pad-haptics`, `feat/touchpad-haptic-sliders`, `feat/pad-dpad-feedback`.

**Feature / Baseline delta.** `git rev-list --left-right --count --cherry-mark ripps/main...ripps/<b>` 결과: 9개 브랜치가 **0 right-only** = main의 ancestor, 즉 main에 100% 병합됨. 예외: `feat/touchpad-haptic-sliders` tip `39df4b9`("per-mode trackpad click strength and movement-tick level") 1커밋만 main에 patch-id 불일치나, 동일 제목의 진화형 `533600d`가 main에 있고 `padClickGain()`이 main `haptics.cpp` `rfConnQueueHapticRelay`에 존재 → 실질 커버됨. `dualsense-haptic` = PR #238과 동일 head(`3e2e07e`, §3 참조).

**Decision.** **already-upstream(in-ripps/main)** 전부. 별도 포팅 불필요. 통합 시 이 브랜치들은 무시하고 main만 본다.

---

## 3. PR #238 (ripps818, 29커밋 32파일) — duplicate (superseded by ripps/main)

**Source.** `refs/audit/pr/238` head `3e2e07e`, base `2a1e54b`(`upstream #286` 시대). 병합 이력에 upstream merge `5ca6670` 포함.

**Feature.** PR은 DualSense UAC1(`c9a4980`), 0x87–0x89 full-rate relay(`62f63c8`), wave PCM(`ac4aad8`), HD rumble(`011a7ba`), per-type haptics(`f07a8bf`...), PCM retry(`9275d82`) 등 — **전부 ripps/main에 존재**.

**Baseline delta.** `git cherry ripps/main refs/audit/pr/238`: 29개 중 27개 `+`(patch-id 불일치 — rebase로 내용이 진화했기 때문), 2개 `-`. 그러나 `git diff refs/audit/pr/238 ripps/main -- OpenPuck/haptics.cpp` 등 햅틱 파일에서 PR-only 심볼은 `imuForceRaw`/`modeWantsImu` 2개뿐이며 이들은 upstream/main에 이미 있는 IMU 함수. 햅틱 파일 diff는 ripps/main 쪽이 +944/-332로 **진화형 상위집합**. `git log ripps/main -- OpenPuck/haptics.cpp mode_ps5_audio.cpp`에 PR의 29커밋과 1:1 대응되는 후속 커밋 다수(`32a8ff2`=9275d82, `b1d22df`=a017ccd, `cf78066`=e044e62 등).

**Decision.** **duplicate** — PR을 merge/cherry-pick하지 말고 **ripps/main을 햅틱 소스로 채택**. PR은 stale이며 conflict만 양산.

**Acceptance.** 위 §1의 실기 절차와 동일.

---

## 4. PR #346 (danielarlt, 1커밋 3파일) — partial-port (ripps/main이 상위집합, 단 rate limit 차이)

**Source.** `refs/audit/pr/346` head `49511cf`, base = `upstream/main` `512a406`. 변경: `haptics.h` `RELAY_MAXP` 60→63, `puck_hid.cpp` OUTPUT relay 조건에 `|| rid == 0x88` 추가, `docs/PROTOCOL.md` 표 정정(0x88 = HAPTIC_PCM_AUDIO 63B `[31 L][31 R]` mu-law, 0x86 = PCM_MODE).

**Feature (실제 diff).** upstream에서 0x88 OUTPUT이 relay되지 않던 것을 63B 그대로 type-05로 relay. **변경 없음: rf_link.cpp** — 즉 1 poll cycle당 최대 1 프레임(250 Hz 상한).

**ripps full-rate relay와 비교.**

| 항목 | PR #346 | ripps/main |
|---|---|---|
| 0x88 relay | 단일 flush, 250 Hz 상한 → **8 kHz(258/s) underrun, 4 kHz(129/s)는 OK** | backlog 2nd flush(`rf_link.cpp:4485`) → 최대 500/s, 8 kHz 수용 |
| 63B payload | `RELAY_MAXP 63` **전체**(feature cmd도 63까지) | `RELAY_MAXP 63`(haptic) / `RELAY_CMD_MAXP 60`(feature-01은 60 상한 — controller가 63B command 버퍼에 복사, ripps 코멘트) |
| 분실 복구 | 없음(단일 전송) | 동일 PID 즉시 재전송 + `PCM_RELAY_RETRIES=2` requeue, `PCM_RX_WIN_US 1200` |
| 계측 | 없음 | `PcmDiag` 전체 (op 0x35/0xB1) |
| 0x86 format | relay만 | relay + 자체 stream은 4K/8K format 명시(`PCM_FMT_ULAW_4K/8K`) |
| stop 정책 | 상속(upstream과 동일) | 동일 + PCM requeue cap |

**0x88 vs feature command 구분 (질문 5).** 양쪽 모두에서: OUTPUT report(`type==HID_REPORT_TYPE_OUTPUT`)의 rid 0x88 → `isHaptic=true` → type-05 framing `E3[1+rl][05][88][data]`; feature report rid 0x01의 cmd byte → `isHaptic=false` → type-01 framing `E3[2+rl][01][cmd][len][data]`(+query trailer). **같은 숫자 0x88이라도 report type과 framing이 다르며**, upstream 코멘트("type-05로 0x87+를 보내면 controller가 DISCARD")와 ripps 코멘트("type-05가 0x87+를 OUTPUT 샘플 스트림으로 라우팅")는 상충하지만, **0x88 PCM은 type-05로만 도달**한다는 점은 #346 diff와 ripps 코드가 일치. upstream/main은 OUTPUT 0x88을 아예 relay하지 않아 PadForge/Steam의 PCM이 컨트롤러에 도달하지 못함.

**PadForge 호환 관점.** 호스트(Steam/PadForge)가 Steam 모드 puck에 0x88 OUTPUT을 보내면: #346은 4 kHz까지 정상, 8 kHz stream은 ring evict + controller "ran dry"(0x44 event 0x02). ripps는 8 kHz도 수용. **통합 기준은 ripps/main**.

**Decision.** **partial-port** — 개념(0x88=PCM relay, RELAY_MAXP 63)은 ripps/main이 이미 포함; #346에서 추가로 가져올 것은 `docs/PROTOCOL.md`의 0x88 표 정정뿐(upstream 문서의 "0x87/0x88/0x89는 settings" 기술은 코드와 불일치). 코드는 ripps/main 기준 채택.

**Risks.** #346 단독 채택 시 8 kHz PCM underrun(audible dry). ripps 채택 시 ring evict가 command를 밀 수 있음(§1 Risks).

**Acceptance.** §1의 1–2번 절차 + PadForge 8 kHz LiveHaptics 10분 무underrun.

---

## 5. PR #303 (Codex, 1커밋 31파일) — duplicate (햅틱 부분은 ripps/main의 구버전)

**Source.** `refs/audit/pr/303` head `6fdd6eb`, base `2a1e54b`(구 upstream). `git cherry upstream/main` = `+` (upstream에 동일 patch 없음).

**Feature (햅틱 부분만).** `haptics.cpp` +280줄: `RUMBLE_STYLE_HD 8`, `g_hdPadScale`, `hapticSwitchHd/Pitch`, `hapticHdTask`(pad tone `hdPadTone` 20 ms duration + grip 0x80 rumble, 16 ms refresh), `hapticShortcutFeedback`. `mode_switch_pro.cpp`: HD rumble 4-band + frequency 디코드(`hdrFreq5`, `g_hdrFrequency`). `rf_link.cpp`는 햅틱 무관(shortcut feedback 호출만).

**ripps와 중복/품질 비교.** ripps/main의 `hapticHdTask`/`hdPcmRun`/`hdToneKeep`/`hdStop`은 #303의 동일 함수의 **진화형** — wave PCM style, hang 500 ms, tone refresh/step/cut 정책, phase 리셋(issue #17) 추가. `mode_switch_pro.cpp`의 `hdrDecode`/`hdrFreq5`/`g_hdrFrequency` 구조는 #303 diff와 실질 동일(ripps가 이를도입했거나 같은 기반). 즉 #303의 햅틱 코드는 ripps/main에 **모두 포함 + 상위 기능**. #303 고유한 것은 trackpad D-pad/프로필/저장(매핑 워커 영역) — 햅틱으로는 채택 불필요. AI 작성물답게 `haptics.cpp`에 `hapticReinit` TODO 코멘트 등 잡음 다수.

**Decision.** **duplicate (reject for haptics)** — 햅틱은 ripps/main 채택. #303의 `tests/hd_rumble/run.py`는 ripps `tests/hd_rumble/run.py`와 유사한 host-side harness로, ripps 것이 더 최신.

---

## 6. PCM 큐 설계 비교 (계획서 4.2절 대조)

계획서 4.2 요구: 용량 제한 / 시간 기반 폐기 또는 재동기화 / underrun·overrun 계측 / 일반 제어·정지 명령 우선순위 보장.

| 요구사항 | upstream/main | ripps/main | PR #346 |
|---|---|---|---|
| 용량 제한 | `RELAY_QLEN 32`/slot, full 시 oldest evict | 동일 + `g_relayDrops`/`g_pcmDiag.evicted` 계수, 역desync guard `g_ringFault` | upstream 상속 |
| 시간 기반 폐기/재동기화 | 없음(무기한 대기, 단 reconnect 시 stale ON void) | PCM 프레임 `tries` 한도 재전송 후 `lost`로 폐기(`PCM_RELAY_RETRIES 2`); stream 레벨 재동기는 controller pre-buffer(16 ms 임계, `hapticPcmFrameLen`)와 dry-event 계측 | 없음 |
| underrun/overrun 계측 | `g_relayDrops`, `g_ringFault`만 | `PcmDiag` 전수(§1) + WebUSB 0x35/0xB1 | 없음 |
| 제어/정지 우선순위 | stop burst ×3; relay flush 생략 조건(전 cycle 무응답 시 telemetry 우선) | 동일 + `relayEnqueueFront`(click pulse가 PCM보다 우선) + backlog 2nd flush는 requeue 뒤에는 생략 | upstream 상속 |
| producer/consumer race | PRIMASK + entry copy-out + guard cap | 동일(동일 코드) | 동일 |

**평가.** ripps/main은 4.2절 4대 요구를 모두 충족. 남은 gap: (a) ring full 시 oldest evict가 **오래된 정지/제어 명령을 PCM에 밀리게** 할 수 있음 — 정지 burst 3회 + front-queue로 완화되나 PCM 연속 stream 중 feature command 지연은 실기 계측 필요; (b) 시간 기반 폐기는 "tries 한도"이지 wall-clock expiry가 아니라, 장시간 link-down 시 큐는 reconnect 때 통째로 void되므로 실질적으로 OK.

**Decision.** ripps/main 큐 설계 adopt. #346/upstream 단독으로는 4.2절 미충족(계측 없음, 8 kHz underrun).

---

## 7. 햅틱 설정 스키마 (config + WebUSB)

| 항목 | upstream/main (protocol v21) | ripps/main (v30) |
|---|---|---|
| blob 버전 | v21 (`p[53]` rumble pct/2, `p[195]` style, v11 hapticBlock) | v30 (`p[216+4*setting+type]` per-type haptic grid, `p[197..]` audio gain/style, `p[209]` knee, `p[208]` speaker) |
| 설정 변수 | `g_rumbleScale`, `g_rumbleStyle`(0–6), `g_hapticBlockOn/Ms`, `g_suspendOff`, `g_lizKeep`, per-type `padHaptics`/`rumble` | + `g_audioHaptics`, `g_audioHapticGain`, `g_audioHapticStyle`(RUMBLE/TONE/SPLIT/WAVE), `g_audioSpeaker`, `g_hdPadScale`, `g_hapticLimitKnee`, `g_hapticLift`, `g_trigHaptics`, `g_typeHaptic[HAP_COUNT=8][ET_COUNT]` (KNEE/STYLE/CLICK/TICK/TICKGAIN/LIFT/TRIG/DPAD), `g_typeRumbleScale[]` |
| WebUSB 노출 | op 0x16 test rumble, blob fields 22/39/… | + op `0x27`→0xAE (Switch Pro profiles/HD/shortcut), `0x28` save, op `0x35`→0xB1 PCM diag, waveMask/scale (`webusb_config.cpp:767`), per-type haptic fields 120+4*setting+type |
| 하위호환 | v21까지 migration 내장 | v30까지 migration, "기존 byte offset에 다른 의미 덮어쓰지 않음"(v21 필드 유지, p[205]/p[209]는 구 패널 호환용 live copy) |

**차이 핵심.** ripps는 햅틱 설정을 per-type grid(`g_typeHaptic`)로 일반화했고 WebUSB 프로토콜을 v21→v30으로 확장(신규 필드는 append-only). upstream v21은 rumble strength/style 2개뿐. 통합 시 ripps v30 스키마 채택, upstream 패널(구버전)은 v21 필드로 동작을 유지.

**Decision.** adopt ripps/main config/webusb 햅틱 스키마. 계획서 4.3("기존 byte offset 덮어쓰기 금지") — ripps가 v21 필드를 live copy로 유지하므로 충족.

---

## 8. 요약 및 권고

### 분류 결과

| 후보 | 분류 | 근거 |
|---|---|---|
| ripps/main 햅틱 스택 (`ea8cf8b`) | **adopt** | haptics.cpp/h, mode_ps5_audio.cpp, puck_hid.cpp, mode_switch_pro.cpp, config/webusb — 전부 직접 독해 |
| ripps 햅틱 브랜치 10개 | **already-upstream(in ripps/main)** | 9개 ancestor, 1개 tip은 main의 진화형(`533600d`)으로 커버 |
| PR #238 (`3e2e07e`) | **duplicate** — ripps/main이 진화형 상위집합 | git cherry 27+, diff에서 PR-only 햅틱 심볼 0 |
| PR #346 (`49511cf`) | **partial-port** — ripps/main 채택, 문서 정정만 반영 | 8 kHz=258/s > 250 Hz 단일 flush라 underrun; ripps backlog이 해결 |
| PR #303 (`6fdd6eb`) | **duplicate(reject for haptics)** | 햅틱 코드가 ripps/main의 구버전과 동일 구조, 기능 열등 |
| upstream/main 햅틱 | baseline (0x80–0x86 relay만) | 0x88/UAC1/HD Rumble 없음 — ripps 없이는 M1/M2 불가 |

### 단일 햅틱 엔진 설계 방향
- **M1 (Steam PCM relay):** ripps/main의 relay ring + type-05 0x80–0x89 relay + backlog 2nd flush + PCM retry(2) + PcmDiag(0xB1) 그대로. #346는 8 kHz에서 underrun되므로 단독 채택 불가.
- **M2 (DualSense Audio + Switch HD Rumble):** ripps/main의 `mode_ps5_audio.cpp`(4 style) + `hapticHdTask`/`hdPcmRun`(4 style) 그대로. gain/limiter(knee)/lift/wave-expand는 per-type grid(`g_typeHaptic`)로 설정.
- **우선순위:** 채택 순서 = ripps/main → (문서만) #346 PROTOCOL.md 정정 → 나머지 reject. PR #238/#303은 merge하지 말 것.

### 예상 충돌 파일 (계획서 5절 CONFLICT_MATRIX 입력용)
| 파일 | 충돌 소스 | 처리 방침 |
|---|---|---|
| `OpenPuck/haptics.cpp/h` | #238, #303, #346 (모두 ripps/main과 중복) | ripps/main 단일 소스, PR merge 금지 |
| `OpenPuck/puck_hid.cpp` | #238, #346 (0x88 relay 조건), #316 | ripps의 0x80–0x89 type-05 relay 유지; #346의 RELAY_MAXP 63은 ripps의 63/60 분리와 병합 — **feature cmd는 60 상한 유지** |
| `OpenPuck/rf_link.cpp` | #238(backlog flush), #267, #332 | ripps의 doPoll backlog/telemetry-우선 로직 기준, RF 워커와 협의 |
| `OpenPuck/mode_ps5_audio.cpp` | #238 only | ripps/main 파일 통째로 |
| `OpenPuck/mode_switch_pro.cpp` | #303 | ripps/main (hdrDecode freq 포함)이 상위 |
| `OpenPuck/config.cpp/h`, `webusb_config.cpp`, `docs/index.html`(panel) | #238, #303, #290 | ripps v30 스키마 + ripps panel 단일 채택 |
| `docs/PROTOCOL.md` | #346 | 0x88=PCM 표 정정만 반영, 나머지는 ripps 문서를 우선 |

### 최대 리스크
1. **8 kHz PCM vs 250 Hz poll**: ripps backlog(2/cycle=500/s)으로 cover되나, relay ring 32개가 연속 PCM으로 가득 차면 **정지/제어 명령이 oldest-evict로 밀릴 수 있음** — 실기(1% loss, 10분 8 kHz stream + stop 응답) 검증 필수. 미검증.
2. **usbd 800B 스택 내 오디오 처리**(`processAudioSamples`) — ripps가 버퍼 단위 처리로 방어했으나 회귀 시 RR_LOCKUP 류 hang 가능. `g_ringFault`/watchdog 외 실기 검증 필수. 미검증.

### 베이스 선정에 대한 햅틱 영역 근거
- upstream/main에는 **M1(0x88 PCM relay)·M2(UAC1 DualSense, Switch HD Rumble)가 전무**하다. 이를 upstream 베이스에 포팅하려면 ripps/main 239커밋 중 햅틱 부분만 발췌하는 수고가 들고, 그 포팅 산출물이 결국 ripps/main 코드와 동일해진다.
- ripps/main은 upstream 9-behind에 불과하고 햅틱 관련 upstream-only 변경은 #295 DualSense framing 1건뿐(ripps에 실질 포함). 햅틱 관점에서 ripps/main을 베이스로 삼아도 손실이 없으며, upstream 베이스를 택하면 M1/M2를 통째로 새로 이식해야 한다.
- **권고: 베이스 = ripps/main (`ea8cf8b`)**, 햅틱 엔진은 ripps/main을 그대로 사용하고 #346는 문서 정정만, #238/#303은 reject. 단, ripps/main의 패널·RF·저장소 부채(다른 워커 보고서 참조)와 통합 시 `haptics.cpp`/`puck_hid.cpp`/`rf_link.cpp` 동시 수정은 직렬화 필요.
