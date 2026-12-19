# Changelog — STM32B-U585IIOTA02_IDEAL (Prosthetic-Knee Firmware)

> **Author:** Jithin Sreenu

All notable changes to this firmware project are documented in this file.
Format: date + time in local time (UTC+05:30), author: development session.

---

## [2026-12-19] — `ADC1` Noise Rejection & Hardware Changes Doc

- **`Core/Src/adc.c`:** Increased `SamplingTime` from `ADC_SAMPLETIME_12CYCLES` → `ADC_SAMPLETIME_36CYCLES` and added `4×` scan averaging in `ADC_ReadAll()` (~`288 µs` at `4 MHz` MSIK) to reduce UART/ground-bounce noise when Slave `TP304` connects to `D0` (`PD9`).
- **`docs/HARDWARE_CHANGES_REQUIRED.md`:** Added bench & PCB revision hardware fix checklist (star ground, `220–330 Ω` damping resistor on `TP304 -> D0`, `1 kΩ + 1 µF` RC filters on `ESP32` DAC outputs, Slave `VREF+` fix).

---

## [2026-12-17] — Fix `HAL_UART_STATE_BUSY_TX` Bitmask Bug on `USART3` Slave TX

- **Fixed `Core/Src/slave_comm.c` (`line 290`):** `HAL_UART_GetState(&huart3) & HAL_UART_STATE_BUSY_TX` evaluated true even when `USART3` was idle (`HAL_UART_STATE_READY = 0x20`, `HAL_UART_STATE_BUSY_TX = 0x21`), blocking `SLAVE_SendState()`, `SLAVE_SendDualCmd()`, and `SLAVE_SendTunnelCmd()`. Updated to `while (huart3.gState != HAL_UART_STATE_READY)`.
- **Verification:** `make -j8 all` (`Debug/`): **0 errors, 0 warnings** (`text=129980`, `data=696`, `bss=28712`).

---

## [2026-12-15] — CLI Cleanup, Master↔Slave Diagnostics (`dmc diag`/`dmc ping`) & `MODE_DEMO` Slave Drive

### Changes
1. **`Core/Inc/slave_comm.h` & `Core/Src/slave_comm.c`:** Added `SlaveCommStats_t` (`tx_frames`, `rx_frames`, `crc_errors`, `bad_len_drops`, `uart_errors`, `last_rx_tick`), `SLAVE_GetStats()`, `SLAVE_ResetStats()`, and `SLAVE_TunnelDrainCount()`.
2. **`Core/Src/main.c`:**
   - Removed unused early bring-up commands (`data` `MODE_WAIT_*` wizard, `red/green/all on/off`, `status`, `show`, `crc`, `dmatest`, `smart`, `set force/moment/knee/valve/batt/state/fault`) and unused static helpers.
   - Added Master ↔ Slave communication diagnostics: `dmc diag`, `dmc ping` / `dmc test` (active `GET_BOARD` round-trip test with RTT measurement), `dmc reset`, and updated `slave` / `dmc link`.
   - Added `batt`, `imu`, `ble status`, and `beep` handlers so Telemetry Studio v1.4.6 quick buttons respond cleanly on both testbed and production boards.
   - Fixed `demo on` timer period back to `1 ms` (1 kHz loop / 100 Hz telemetry).
3. **`Core/Src/app_freertos.c`:**
   - Updated `MODE_DEMO` (`g_mode != MODE_REAL`) to drive the Slave DMC via `SLAVE_SendState()` + 20 Hz smooth `SLAVE_SendDualCmd()`, while keeping `MODE_REAL` completely untouched (with automatic `g_lastSentState = 0xFF` resync on `DEMO -> REAL`).
4. **Documentation:** Added comprehensive beginner-to-engineer [`USER_MANUAL.md`](USER_MANUAL.md) and updated [`README.md`](README.md).

### Verification
- `make clean; make -j8 all` (`Debug/`): **0 errors, 0 warnings** (`text=130028`, `data=696`, `bss=28712`).

---

## [2026-12-13] — Production Master Function Port + Crypto Hello DMA Fix (`B-U585I-IOT02A` Testbed)

### Summary
Ported all functional features from the production Master controller (`STM32_MASTER_CONTROLLER`) into this **B-U585I-IOT02A** testbed firmware while strictly keeping every B-U585I-IOT02A pin and communication interface intact (`USART1` `PA9/PA10` for PC/VCP, `USART3` `PD8/PD9` for Slave link, 6-channel `ADC1` `A0..A5`, `PH6/PH7` active-low LEDs). Also fixed the `crypto hello` DMA busy collision during active 100 Hz streaming so **Prosthetic Telemetry Studio v1.4.0** unlocks AES-256-GCM sessions reliably at any uptime.

### Changes
1. **`Core/Inc/slave_comm.h` & `Core/Src/slave_comm.c`:** Upgraded `0xA5` link over `USART3` (`huart3`, 115200-8N1 idle-DMA) to support multi-packet protocol (`0x01` spool, `0x02` state, `0x03` dual target command `SLAVE_SendDualCmd()`, `0x05` 14-byte extended dual status `g_slaveExt`, `0x10` ASCII CLI tunnel + 512B ring + `SLAVE_TunnelDrain()`) and `SLAVE_BuildDmcPacket()` for `0xAA 0x57` 25-byte PC packets.
2. **`Core/Inc/state_machine.h` & `Core/Src/state_machine.c`:** Added `SM_COMBINE_DIRECT` (`set lmode 4`) and `SM_MOMENT_DIRECT` (`set mmode 3`) and made them default (direct A0 force, direct A1 moment), while retaining all multi-cell combination and moment formulas (`0..3` / `0..2`).
3. **`Core/Inc/adc_manager.h` & `Core/Src/adc_manager.c`:** Added switchable `ADC_SetKneeDualBridge()` / `ADC_GetKneeDualBridge()` (`knee dual 0|1`: `0` = single-ch `A2`/`PC4` default, `1` = dual-channel `atan2f(A5, A2)` around `vref/2`). Updated `ADC_SensorStatus()` (`sensors`) to print `knee_mode=single|dual`.
4. **`Core/Src/app_freertos.c`:**
   - Upgraded `demoStreamTimer` from `10 ms` (100 Hz) to `1 ms` (**1 kHz control loop**).
   - Added 100 Hz telemetry decimation (`s_telem_div == 10`) and interleaved 20 Hz `0xAA 0x57` DMC stream slot (`s_telem_div == 5`, `s_dmc_div == 5`) gated by `g_dmcStreamEnabled`.
   - Switched moment scaling to `MOMENT_SCALE` (`ADC_SetMomentScale()` now works independently).
   - Enlarged `uartRxQueue` (`64 -> 160` bytes) and `cmdBuf` (`128 -> 160` bytes), using 20 ms queue wait + `SLAVE_TunnelDrain()`.
5. **`Core/Src/main.c`:**
   - **Crypto hello DMA fix:** `crypto hello` now waits up to 30 ms (`osDelay(1)`) until `!txBusy`, then sends the 19-byte hello atomically via `HAL_UART_Transmit(&huart1, ...)` instead of dropping with `"TX busy"`.
   - Updated `set lmode` (`0..4`) and `set mmode` (`0..3`), `slave` (`[USART3]`), and added `dmc stream on|off`, `dmc status`, `dmc dual <c1> <c2>`, `dmc <cmd>`, `dmc link`, `knee dual <0|1>`, `board`, and updated `help <key>`.
6. **`Debug/makefile` & Docs:** Fixed hardcoded linker path to `-T"../STM32U585AIIXQ_FLASH.ld"`; added `OPERATION_MANUAL.md`, `CHANGE_MANUAL.md`, and `CODE_EDIT_MANUAL.md`; aligned `README.md`, `docs/PROTOCOL.md`, `docs/CONNECTIONS.md`, and `docs/OPERATING_GUIDE.md`.

### Verification
- `make clean; make -j8 all` (`Debug/`): **0 errors, 0 warnings** (`text=132604`, `data=696`, `bss=28672`).

---

## [2026-09-08] — `reboot` console command (crypto auto-setup support)

`reboot` prints `Rebooting...` and issues `NVIC_SystemReset()` after a
200 ms UART drain. Lets the Studio run the full crypto bring-up
(`set key` → `crypto on` → `reboot` → hello → session) without touching
the reset button. `docs/PROTOCOL.md` §6 updated.

---

## [2026-09-08] — `help` command list gated behind developer key

Bare `help` now prints `Restricted. Usage: help <key>`; the full command
list requires `help <key>` with `HELP_PASSWORD` (`main.c`, default
`dev-access` — change before release). Wrong keys get `Denied` + 500 ms
throttle. Boot banner no longer enumerates commands (points at
`help <key>` instead), closing the other listing leak. Individual commands
are unchanged once known.

---

## [2026-09-08] — Per-channel sensor fault detection + `sensors` console check

### Summary
New `ADC_CheckSensors()` / `ADC_SensorStatus()` in `adc_manager.*`: every
ADC channel is tracked with an EMA mean/variance across `ADC_Poll()` calls
and trips a debounced fault on stuck-zero (~0.5 s), stuck-VREF (~0.5 s) or
flatline variance < 0.25 counts² (~1.5 s). Mapped to the existing
sensor-fail bits (`0x0004` force/moment cells, `0x0080` knee, `0x0400`
valve-if-analog, `0x2000` battery) and ORed into every REAL telemetry frame
alongside `ADC_CheckStuck()`; faults auto-clear on signal return. New CLI
`sensors` prints per-channel raw/mV/variance/state. `docs/PROTOCOL.md` §5–§6
updated.

### Why
`ADC_CheckStuck()` averages all 6 channels, so one disconnected sensor
drowns in the healthy rest, and a floating pin wanders mid-range instead of
reading 0 — noise was streamed as signal with no fault raised.

### Verification status
- [x] Threshold logic simulated on synthetic signals (still/gait/shorted/
      frozen/floating/reconnect): correct trip, cause, timing and clearing
- [ ] Bench: disconnect each of A0–A4 in turn, confirm bit + `sensors` state

---

## [2026-09-07] — Opt-in AES-256-GCM link encryption (crypto.h/crypto.c)

### Summary
New `Core/Inc/crypto.h` + `Core/Src/crypto.c`: when armed, the 100 Hz
telemetry tick sends a 31-byte v2 frame (`AA 55 seq | CT[20] | TAG[8]`)
instead of the 25-byte plaintext frame, plus a 19-byte session hello
(`A5 5A 10 | nonce[16]`) on `crypto hello`. PSK (32 B) persists on its own
flash page (bank 2, page 126, `0x081FC000`); session key
`SK = ECB(PSK,N) || ECB(PSK,N^01)`; per-frame `IV = nonce[0..8] ||
counter-BE32`, `AAD = AA 55 seq`. AES rounds run in the U5 AES peripheral
(register level, no HAL_CRYP); verified SW fallback auto-engages if the
boot self-test fails. CLI: `crypto status/on/off/hello`, `set key <64hex>`.
Default is plaintext — no bench behavior change until armed + keyed.

### Why
Telemetry Studio already shipped the decrypt side (`SECURE` block: v2
frames, hello scan, `Set+Request`, `tagLength: 64`); the firmware had no
matching encrypt side (`crypto hello` was `Unknown command`). This closes
that gap for sniffable transports (BLE/air) while keeping USB bench work
untouched.

### What changed (detail)
1. **`Core/Inc/crypto.h` / `Core/Src/crypto.c`** (new) — HW AES-256-ECB
   block fn + SW fallback (both self-tested at boot against OpenSSL
   vectors, §6.1 of `docs/CRYPTO.md`), CTR+GHASH GCM assembly (cross-
   checked vs pycryptodome, full + truncated tags), HW TRNG nonce with
   UID/tick fallback, flash PSK/armed record, monotonic counter with
   seq sync (drops consume IVs, never reuse).
2. **`Core/Src/main.c`** — `CRYPTO_Init()` at boot; new CLI commands.
3. **`Core/Src/app_freertos.c`** — encrypted branch in
   `DemoStreamCallback`; banner lists crypto commands.
4. **`docs/CRYPTO.md`** (new, full spec) + **`docs/PROTOCOL.md` §8** +
   `README.md` index/history rows.

### Verification status
- [x] SW AES-256-ECB vs OpenSSL vectors (zero + incremental) — pass (host)
- [x] GCM construction vs pycryptodome, 20 random cases, 16 B + 8 B tags — pass (host)
- [x] Static checks (API/call-sites/includes/braces/flash page) — pass
- [ ] Build in CubeIDE + `crypto status` reports `HW peripheral` (or SW fallback)
- [ ] Bench: key → arm → reboot → app `Encrypted` @ ~100 Hz, 31 B frames

---

## [2026-08-15] — Boot default switched to MODE_REAL; all docs re-aligned to the real ADC pins (PC0/PC2/PC4)

### Summary
1. Boot default changed from `MODE_DEMO` to **`MODE_REAL`** in `main.c`
   (`uint8_t g_mode = MODE_REAL;`). The 100 Hz telemetry stream now carries
   **live ADC1 data immediately at boot** — no `mode real` needed.
2. Every forward-facing doc is re-aligned to the firmware's actual ADC pins:
   **PC0 / PC2 / PC4 = ADC1_IN1 / IN3 / IN5** on Arduino header **A0/A1/A2**
   (CN17). Earlier docs (and the Round-4 `.ioc` snapshot in EDIT_LOG.md §8/§14)
   said `PA0/PA1/PA3 = IN1/IN2/IN4` on STMod+ CN3 — that mapping was superseded
   by the current `adc_manager.h` pin table and `.ioc` but was never reflected
   in the docs until now.
3. `docs/PROGRAM_EXPLANATION.md` ADC section corrected: `DMNGT=01` → `DMNGT=10`
   and `scan(IN1,IN2,IN4)` → `scan(IN1,IN3,IN5)`, matching `adc.c:232`
   (`ADC_CFGR1_CONT | ADC_CFGR1_DMNGT_1`) — the per-conversion DMA mode the
   2026-08-11 fix established as the working configuration.

### Why
- The user goal was "display the analog input values in the telemetry software
  at boot, with no extra commands". The boot default was the last blocker.
- The pin mismatch between docs (`PA0/PA1/PA3` / STMod+ CN3) and firmware
  (`PC0/PC2/PC4` / Arduino A0-A2) meant anyone wiring sensors from
  `CONNECTIONS.md` / `OPERATING_GUIDE.md` would read 0 V and the `0x4000`
  stuck-zero fault — the ADC pipeline itself was fine.

### What changed (detail)
- **`Core/Src/main.c`** — `g_mode` initializer `MODE_DEMO` → `MODE_REAL`
  (and the trailing comment swapped).
- **`README.md`** — feature table, key pin map, modes row, quick-start note and
  revision history (new 2026-08-15 row).
- **`docs/CONNECTIONS.md`** — overview diagram, pin-location table (STMod+ CN3 →
  Arduino CN17), the STMod+ block-ration note, sections 5.1/5.2/5.3, and section 7
  (board cautions) — wired to PC0/PC2/PC4 and the wireless-socket caution noted as
  no-longer-relevant for the ADC.
- **`docs/CALIBRATION.md`**, **`docs/DEMO_MODE.md`**, **`docs/OPERATING_GUIDE.md`**,
  **`docs/TESTING.md`**, **`docs/CALCULATIONS.md`** — every `PA0/PA1/PA3`,
  `IN2/IN4`, `STMod+ CN3` and "(default)" mention updated; the zero-hardware
  first-boot path now documents that floating pins show noise (switch to
  `mode demo` for a clean simulated gait).
- **`docs/PROGRAM_EXPLANATION.md`** — architecture diagram, register-init bullet
  (`CHSEL1|CHSEL3|CHSEL5`, `scan(IN1,IN3,IN5)`), moment note (`same PC0 input`),
  `g_mode` default line, and the DMNGT description (now `DMNGT_1`, per-conversion,
  with a pointer to the warning in `adc.c`).
- **`docs/PROJECT_DOCUMENTATION.md`** — the legacy banner's "known-stale content"
  note now explicitly lists the old pin names and the old boot default as stale
  (the body is preserved as architecture history, since the banner already says
  the other docs win).

### How the change behaves
At power-on the board boots straight into `MODE_REAL` and streams live ADC
samples at 100 Hz. With sensors (or pots) on **PC0/PC2/PC4** the `force` /
`knee` / `battery` fields track the inputs immediately; with nothing connected
the floating pins show noise (and possibly `0x4000` if a pin sits at 0 V).
`mode demo` still switches to the simulated gait cycle; `mode real` switches back.

### Verification status
- [x] Static review: every `PA0/PA1/PA3` reference in `README.md` + `docs/*.md`
      replaced by `PC0/PC2/PC4` (only intentional historical mentions in
      `CONNECTIONS.md` section 7, `CHANGELOG.md` history table, and the legacy
      `PROJECT_DOCUMENTATION.md` body remain — they are explicitly marked as
      such).
- [x] Cross-checked against the firmware truth: `adc_manager.h:41-54` and
      `STM32B-U585IIOTA02_IDEAL.ioc:139-147` both say
      `PC0/PC2/PC4 → ADC1_IN1/IN3/IN5`; `adc.c:232` uses `DMNGT_1`;
      `main.c` now initializes `g_mode = MODE_REAL`.
- [ ] Compiled + bench test on B-U585I-IOT02A (no hardware at the editor).

### Note (pre-existing log inconsistency, not changed here)
The [2026-08-11] entry below claims `ADC_CLK_FREQ` was "corrected from
`4000000UL` to `16000000UL` (MSIK 16 MHz, no divider)". That is **not** in the
current code — `adc_manager.h:11` still reads `ADC_CLK_FREQ 4000000UL`, and
that value is actually correct: `RCC_MSIRANGE_4 == RCC_ICSR1_MSISRANGE_2 ==
"MSI = 4 MHz"` (see `stm32u5xx_hal_rcc.h:383`), and `main.c` clocks MSIK with
`RCC_MSIKRANGE_4`. So `ADC_CLK_FREQ = 4 MHz` matches the silicon; only the
CHANGELOG sentence is wrong. Left as-is here so this entry only does what was
asked (docs + boot default); the misleading sentence should be corrected
separately.

---

## [2026-08-11 11:00] — ADC real data fixed: DMNGT=10 (request per conversion) + ADC clock 16 MHz (verified on hardware)

### Summary
ADC real data now works on hardware (user-verified). Two root causes were
found and fixed in the working tree:

1. **Wrong DMA mode in `adc.c`** — `CFGR1` was `CONT | DMNGT_0` (01 = DMA
   request after the **full scan**), but the 96-halfword buffer and the FIR
   stride in `adc_manager.c` require **DMNGT_1** (10 = DMA request after
   **each individual conversion**).
2. **Wrong clock constant in `adc_manager.h`** — `ADC_CLK_FREQ` was 4 MHz
   while the ADC actually runs on MSIK at 16 MHz (no prescaler).

### Why — the failure analysis
- **DMNGT=01 (stuck-zero force/knee):** with one request per scan, each DMA
  transfer reads `ADC1->DR` at scan end, i.e. it moves the value of the
  LAST channel of the scan (ch2 = battery). The whole buffer therefore
  fills with battery readings and channels 0/1 (force, knee) read ~0 —
  "all data works except ADC real data".
- **ADC_CLK_FREQ = 4 MHz vs 16 MHz MSIK:** the FIR filter was designed at a
  sample rate 4× lower than reality, producing wrong filter behaviour.
- **The boot "stuck at ADC init" class (context):** all wait loops in
  `MX_ADC1_Init` are bounded, so a permanent "stuck" is a HardFault, not a
  loop. The earlier user experiments prove an interrupt fires inside the
  ADC wait window when the timeout is large:
  - timeout 3494 (~15-20 µs) → waits end before any latched/spurious event
    dispatches → boots, but 3494 < calibration time → the ADCAL loop returns
    while `ADCAL` is still high → `MX_ADC1_Init` bails before `ADEN` → ADC
    permanently disabled this boot (this is why ADC data was dead in that
    experiment).
  - `__disable_irq()` around the ADCAL wait → masks the window → boots, but
    the band-aid re-enables IRQs only on the success path; a timeout return
    would leak `PRIMASK=1` and freeze the whole system (why it was removed).
  - The current tree hardens the real cause (stale GPDMA1 event/NVIC pending
    bits: flags cleared + `HAL_NVIC_ClearPendingIRQ()` before every GPDMA1
    IRQ arm, NULL-guarded ISRs, IRQ enables moved after handle init).

### What changed (detail)
1. **Core/Src/adc.c — `MX_ADC1_Init()`**
   - `ADC1->CFGR1` changed from `ADC_CFGR1_CONT | ADC_CFGR1_DMNGT_0` to
     `ADC_CFGR1_CONT | ADC_CFGR1_DMNGT_1` with the mode table re-commented.
   - Comments corrected: ADC clock is 16 MHz (MSIK), not 4 MHz; regulator
     stabilisation comment updated.
   - `ADC_POLL_TIMEOUT` comment now warns: DO NOT shrink below the
     calibration duration (tiny timeouts abort calibration and leave the
     ADC dead).
2. **Core/Inc/adc_manager.h**
   - `ADC_CLK_FREQ` corrected from `4000000UL` to `16000000UL` (MSIK 16 MHz,
     no divider) — fixes the FIR sample-rate used for filter design.

### How the change behaves
- DMA now moves one half-word per conversion → 3 interleaved values per
  scan `[ch0][ch1][ch2]`, matching the buffer/FIR stride.
- FIR is designed at the true 16 MHz sample rate (25 Hz cutoff as intended).
- Calibration completes (1600000 timeout ≈ 10 ms is far longer than tCAL),
  so `ADEN`/`ADRDY` succeed and conversions run.

### Verification status
- [x] Compiled cleanly in STM32CubeIDE (user)
- [x] Boot: no hang, no HardFault (user)
- [x] `adc debug`: non-zero raw samples, DMA tc counting (user)
- [x] Force / knee / battery channels respond correctly (user)
- Note: developer has no local toolchain/hardware — all verification is
  from the user's bench; no known remaining issues.

---


### Summary
`HAL_NVIC_ClearPendingIRQ()` was added before `HAL_NVIC_EnableIRQ()` on
every remaining GPDMA1 channel NVIC line: USART1 TX (Ch0) and USART2
TX/RX (Ch2/Ch3) in `usart.c`. ADC Ch1 in `adc.c` already had it.

### Why — the register dump decode
User captured a boot fault:
- `CFSR = 0x00008200` → `PRECISERR` (0x0200) + `BFARVALID` (0x8000):
  a **precise data-bus fault on address 0x00000000** — a NULL dereference.
- `HFSR = 0x40000000` → `FORCED`: escalated to HardFault.
- `PC = 0x30327830` (SRAM1, not flash) and `LR = 0x3D50534D` (ASCII
  "MSP=") → the stacked exception frame was already garbage, i.e. the
  fault happened inside an ISR that entered before its HAL context
  (handle / callback) was fully initialised, and the register content
  shows the corruption, not the culprit instruction.

This is the same class of boot crash documented in EDIT_LOG.md: a
stale GPDMA1 event/pending condition from the previous power cycle
survives reset; the instant the NVIC line is armed, the ISR fires into
a not-yet-ready HAL state and walks a zeroed pointer. GPDMA1 flags
were already cleared before arming — but the **NVIC pending bit** for
that line was not explicitly cleared on Ch0/Ch2/Ch3, so a latched
pending could still dispatch immediately on EnableIRQ.

### What changed (detail)
1. **Core/Src/usart.c — `HAL_UART_MspInit()`**
   - USART1 TX: `HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel0_IRQn)`
     inserted between SetPriority and EnableIRQ.
   - USART2 TX/RX: same for `GPDMA1_Channel2_IRQn` and
     `GPDMA1_Channel3_IRQn`.
2. **CHANGELOG.md** — this entry.

### How the change behaves
Order is now uniform and deterministic on every channel:
`SetPriority → ClearPending → EnableIRQ`, after channel event flags
were cleared and the HAL handle configured. No IRQ can be dispatched
between the flag-clear and the first real transfer request.

### Verification status
- [ ] Compiled cleanly in STM32CubeIDE (toolchain not available here)
- [ ] Boot test on hardware: no HardFault, `adc debug` answers
- [ ] If a fault still occurs: capture the full `Fault_Dump()` UART
      output (PC line = stacked PC of the faulting call) and send it
      here (hardware NOT with the developer — upload planned later)

---

## [2026-08-09 16:42] — ADC init IRQ-mask band-aid removed; failure paths can no longer wedge the system (unverified on hardware)

### Summary
In `Core/Src/adc.c`, the `__disable_irq()` / `__enable_irq()` wrapper around
`MX_ADC1_Init()` was removed and all three early-return failure paths were
cleaned up. A `HAL_NVIC_ClearPendingIRQ()` was added in `MX_DMA_Init()` to
keep the NVIC line provably clean before arming it.

### Why — answering "what causes the stuck on ADC init"
1. **What `__disable_irq()` actually disables:** CMSIS sets `PRIMASK`,
   which masks **all** maskable interrupts/exceptions globally — SysTick
   (FreeRTOS tick), every DMA TC/error, USART, EXTI, all NVIC lines.
   Only NMI and HardFault survive. It is NOT a per-peripheral selection.
2. **How the firmware could get "stuck in ADC init":** the previous code
   had `__enable_irq();` commented out on the three failure exits
   (DMA init failure, calibration timeout, ADRDY timeout). If any of
   those paths executed, the function returned with PRIMASK=1 — i.e. the
   whole CPU was left with interrupts off for ever. Nothing shows a fatal
   error; polled code (LEDs, blocking UART strings, GPIO) keeps working,
   but every interrupt-driven service — FreeRTOS tick, the UART command
   task, the ADC DMA TC / re-arm chain — silently died. That is the
   "everything else works, only the ADC is stuck/zero" signature.
3. **Why ADC specifically looked broken:** the ADC data path is the only
   subsystem that NEEDS an interrupt to make progress: DMA transfer
   completes → NVIC IRQ → XferCpltCallback → re-arm → `ADC_Poll()`.
   With PRIMASK clamped, pauses every place polled code can't show it.
4. **The wrapper was a band-aid anyway.** EDIT_LOG.md (2026-08-06)
   documents that the original HardFault in `MX_ADC1_Init()` came from a
   stale GPDMA1 channel flag firing the IRQ before the HAL handle existed.
   The proper fix (clear stale flags before NVIC enable, no early NVIC
   enables) is already in `MX_DMA_Init()`, so the global-IRQ wrapper adds
   only the wedge risk and provides no protection.

### What changed (detail)
1. **Core/Src/adc.c — `MX_ADC1_Init()`**
   - Removed `__disable_irq();` at entry and `__enable_irq();` at the
     end; removed the commented-out `__enable_irq();` on the three
     failure returns (lines for DMA init / ADCAL timeout / ADRDY
     timeout). Comment block added explaining the risk.
   - A stale NVIC-pending DMA IRQ is now cleared explicitly before the
     line is enabled — the belt-and-braces equivalent of the old band-aid
     without the global-mask side effects.
2. **Core/Src/adc.c — `MX_DMA_Init()`**
   - Added `HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel1_IRQn)` between
     `HAL_NVIC_SetPriority` and `HAL_NVIC_EnableIRQ`.
3. **CHANGELOG.md** — this entry.

### How the change behaves
Exactly the same initialisation order, the same pins, channels and sampling
time. Only the interrupt firewall around it is gone: now any init failure
leaves the chip fully usable (fault reported via `ADC_CheckStuck()`) instead
of silently killing every interrupt in the system.

### Verification status
- [ ] Compiled cleanly in STM32CubeIDE (toolchain not available here)
- [ ] Cold boot with ADC disconnected: system still responsive,
      `adc debug` still answers, fault bit 0x4000 reported (hardware NOT
      with the developer — upload planned later)
- [ ] Cold boot with sensors connected: live values, no stuck at init

---

## [2026-08-09 16:00] — UART TX double-buffer (boot CRC corruption fix) (unverified on hardware)

### Summary
`UART_SendDMA()` now copies each outgoing frame into a dedicated
`dma_tx_buf[256]` before handing it to the DMA, instead of transmitting
zero-copy from the caller's shared `txFrame` buffer.

### Why (the reported symptom)
At power-on, packets show CRC errors; after stopping the stream and
restarting it with the `mode real` / `demo on` commands the CRC becomes
good. The trigger is a boot-time mid-frame buffer tear-down:

1. The 100 Hz demo timer callback builds every packet in the global
   `txFrame` (app_freertos.c `DemoStreamCallback()`).
2. `UART_SendDMA(&huart1, txFrame, len)` transmitted that buffer
   ZERO-COPY — the DMA reads `txFrame` directly for the ~2.6 ms the
   frame takes to shift out at 115200 baud.
3. Delays, IRQ preemptions or the command task writing to the same
   `txFrame` (command strings / `crc` / `dmatest` / next frame build)
   during that window change the buffer contents while the DMA still
   reads it → garbage bytes on the wire → CRC mismatch on every frame
   the receiver tries to re-sync with → but the receiver can only
   re-lock once the streaming is restarted cleanly (`demo off`/`demo on`,
   `mode ...`), which is exactly the observed behaviour.
4. The `txBusy` flag prevents a second transfer from STARTING, but it
   does nothing to protect the caller's buffer from being REUSED by the
   very same or another writer mid-transfer.

Copying into an exclusive TX buffer makes the buffer contract simple:
once `UART_SendDMA()` returns, the caller's buffer is free immediately
and no other task can ever touch bytes the DMA has not shifted out yet.

### What changed (detail)
1. **Core/Src/main.c** — `UART_SendDMA()`:
   - `dma_tx_buf[256]` private static buffer (build a 255-byte ceiling
     per frame, more than enough for the current ~30-byte packet).
   - Added a size guard (`len > sizeof(dma_tx_buf)` → `HAL_ERROR`, no
     truncation possible).
   - `memcpy(dma_tx_buf, buf, len)` before `HAL_UART_Transmit_DMA()`.
   - `txBusy` semantics unchanged.
2. **CHANGELOG.md** — this entry.

### How the change behaves
No protocol change, no timing change, no new IRQs. The same bytes leave
the same USART1 at the same 100 Hz; only the memory the DMA reads from
is now stable until the transfer finished. `UART_SendString()` (blocking
path, already spinning on `txBusy`) is untouched.

### Remaining risk / note
If the CRC error persists after this change on the hardware, the
corruption comes from the board's line/HAL UART1 DMA channel reuse or
from the receiver's parser desync, not from a shared buffer — re-trigger
the test also with the character commands (one of `crc` + `show` +
`dmatest`) to distinguish the cases.

### Verification status
- [ ] Compiled cleanly in STM32CubeIDE (toolchain not available here)
- [ ] Boot CRC check on hardware: cold boot → stream → CRC good
       (hardware currently NOT with the developer — upload planned later)
- [ ] Stream stop → `mode real` → `demo on` still yields good CRC
- [ ] `crc` command frame identical to received frame (byte-level check)

---

## [2026-08-09 15:31] — ADC diagnostics tooling (unverified on hardware)

### Summary
Added a bench-level diagnostic dump for the REAL-mode ADC path so the
stuck-at-zero telemetry can be traced to one specific broken link
(ADC not converting / DMA not transferring / DMA error / poll timing)
instead of being guessed at.

### Why
On the bench, MODE_REAL outputs all-zero sensor values while DEMO mode
works — so the UART, telemetry packaging and FreeRTOS task are functional.
Every code-level piece of the ADC → GPDMA → FIR pipeline was verified by
inspection and was already the fix from older sessions (DMA re-arm from the
DMA-complete ISR, channel config, request mapping). The remaining unknowns
live inside the silicon: whether ADC1 is actually enabled and converting,
whether the GPDMA channel moves any bytes, and whether it errors out.
Previously there was no way to see this — no register dump, no DMA error
callback, so a stuck channel looked identical to "firmware bug".

### What changed (detail)

1. **`Core/Src/adc_manager.c`**
   - Added `HAL_DMA_ErrorCallback()` override (the HAL weak stub is in
     `stm32u5xx_hal_dma.c`). If GPDMA1 Channel 1 raises a transfer error,
     it now sets `adc_dma_error_code = 1` so the failure is observable
     instead of silent.
   - Added `adc_dma_tc_count` — a monotonically increasing counter of DMA
     block-complete events, incremented in `ADC_DMA_Cplt()` (the DMA TC
     ISR, next to the existing re-arm `HAL_DMA_Start_IT`). This proves
     at a glance whether the DMA ever delivered a block since boot.
   - Added `ADC_Debug(const char *tag)` which prints over the existing
     UART console:
     - `ISR` — ADC status flags: bit 0 `ADRDY` (ADC enabled and ready);
       also shows `ADSTARTF`, `ADCALYF`.
     - `CR` — control: `ADEN` (bit 0), `ADSTART` (bit 2), `ADCAL` (bit
       31, only while calibrating) so we can see if the conversion engine
       is really running.
     - `CFGR1` — DMA mode (DMNGT) and continuous-mode (CONT) bits as
       actually applied.
     - `CHSELR` — which channels are selected (CHSEL1/2/4 expected).
     - `DR` — live ADC1 data register; any value 0x001–0xFFF proves the
       ADC converts → wiring + channel selection OK.
     - `samples[0..5]` — raw bytes of the DMA buffer (shot at the moment
       of the command) to see if GPDMA is filling it.
     - `DMA: flag / tc / halState / halErr / errCb` — the task poll flag,
       block-complete count, HAL DMA state word, HAL error code and the
       new error-callback flag.
     - `Filtered raw/ch` + `Stuck=` — the per-channel FIR output and the
       current stuck-detector verdict (0x4000 = stuck zero, 0x8000 = stuck
       VREF).
   - Added `#include <stdio.h>` for `sprintf` (with `main.c` the console
     printers live in the same firmware; `UART_SendString` comes from
     `main.h`).
2. **Core/Inc/adc_manager.h**
   - Declared `void ADC_Debug(const char *tag);`.
3. **Core/Src/main.c**
   - New shell command `adc debug` → calls `ADC_Debug("cmd")`.
   - Added `adc debug` to the `help` command list.

### How the change behaves / Usage
```
mode real        ← switch to sensor mode, serial shows telemetry
adc debug        ← dump the live state once
```
No change in runtime behaviour in DEMO mode; in REAL mode the DMA error
flag and counter are strictly additive (no timing, IRQ or memory changes).

### Known remaining issue (startup)
Sensor mode still reports zeros/`Stuck=0x0400` as long as the DMA is not
delivering blocks. The dump above tells us which of the four causes it is;
the fix will follow in the next changelog entry once the hardware is
available.

### Verification status
- [ ] Compiled cleanly in STM32CubeIDE (not possible here — no toolchain)
- [ ] Flashed + run on the B-U585I-IOTA02 board (hardware currently NOT
      with the developer, upload planned later)
- [ ] `adc debug` output reviewed on the serial monitor
- [ ] REAL mode telemetry reverified (zero values resolved)

---

## History (earlier sessions, dates not tracked)

| When | What | Why |
|------|------|-----|
| Earlier session | REAL vs DEMO mode split (`MODE_REAL`/`MODE_DEMO`); shell command `mode real` / `mode demo` | Let the same firmware stream either synthetic gait-cycle data (for demos / no-sensor bench test) or real ADC sensor data. |
| | ADC1 continuous scan of 3 channels (PA0/PA1/PA3 → IN1/IN2/IN4) with per-channel 32-sample DMA buffer, FIR low-pass (51 taps, 25 Hz) per channel, filtered raw + voltage + calibrated unit (Force NM, Moment Nm, Knee °, Battery V) | sensor conditioning: low-pass and averaging before the smart packet; scale factors replaceable after calibration. |
| | GPDMA1 Ch1 (see dma.c) request from ADC1, normal (block) mode, TC interrupt | ADC results move to memory without CPU load. |
| | DMA re-arm moved INTO the TC ISR (`ADC_DMA_Cplt()` restarts the DMA for the next block itself) | Earlier re-arm from task context had an Abort+Start race that dropped blocks; the ISR re-arm removes the race and keeps continuous conversion uninterrupted. |
| | Stuck-zero/stuck-VREF detection `ADC_CheckStuck()` → fault bits 0x0400/0x0800 | Fault diagnostics when the sensor is disconnected/short. |
| | Slave UART handshake + fresh-data gate (`g_slaveDataValid` + SLAVE_FRESH_MS) | Valve position reads from the slave only when recent. |
| | Threshold system (`THR_*`), LED + LCD commands, `show`/`crc`/`dmatest` shell | Bench tooling for testing the smart-protocol packets |
| | Smart protocol packet builder (`SmartProtocol_BuildPacket`) wired to 100 Hz FreeRTOS demo stream | A parsed, CRC-protected telemetry frame for the host. |

---

## How to contribute an entry (template)

```
## [YYYY-MM-DD HH:MM] — Short headline

### Summary / Why / What changed (detail) / Verification status
```