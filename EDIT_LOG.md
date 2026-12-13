# EDIT LOG — GPDMA1 / ADC1 Boot HardFault Fix

**Project:** STM32B-U585IIOTA02_IDEAL (STM32U585, Cortex-M33, prosthetic knee telemetry)
**Board:** ST B-U585I-IOT02A Discovery kit (UM2839)
**Date:** 2026-08-06
**Status:** All edits applied; static verification passed; hardware test pending (no board available at time of editing)

---

## 1. Problem statement

- The firmware could **hang (HardFault) inside `MX_ADC1_Init()`** at boot, or fail to
  boot at all.
- A "working" copy (Copy27 / "Leguna") only worked because of a band-aid:
  `__disable_irq()` at the start of `MX_ADC1_Init()` and `__enable_irq()` at the end.
  Copy26 vs Copy27 were byte-identical on disk, which proved the difference was not
  source code.

## 2. Root cause

```
MX_GPDMA1_Init()  (called from main() before any HAL DMA handle exists)
    |-- HAL_NVIC_EnableIRQ(GPDMA1_Channel0..3_IRQn)   <-- BUG: enabled too early
    |
    +-- GPDMA1 registers retain stale event flags across resets
        (TC/HT/DTE/ULE/USE/SUSP/TO from a previous session)
        |
        +-- First instruction that re-arms the NVIC (or __enable_irq() in the
            band-aid version) lets a pending/stale IRQ fire immediately
            |
            +-- HAL_DMA_IRQHandler(&handle) with handle.Instance == NULL
                (handle not configured yet)
                |
                +-- GET_DMA_INSTANCE reads (DMA*)0 -> NULL dereference
                    -> HardFault  (stm32u5xx_hal_dma.c, HAL_DMA_IRQHandler)
```

**Secondary bug in the band-aid version:** even with `__disable_irq()`, a stale flag
remained pending in the NVIC. When `__enable_irq()` ran, the IRQ fired while
`XferCpltCallback` was still NULL (registered later in `ADC_Manager_Init()`), so
`HAL_DMA_IRQHandler()` called a NULL function pointer -> HardFault.

**Related observation:** telemetry showing "perfect zero" on all ADC channels with no
sensor connected was the *software default state* (static buffers), not a real
measurement — i.e. the ADC->DMA->ISR->poll pipeline never delivered a sample
(`ADC_Poll()` returns immediately unless the DMA-TC ISR set `adc_dma_flag`,
adc_manager.c:76-83).

## 3. Fix strategy

1. **Enable each GPDMA1 channel IRQ only after its HAL handle is fully configured**
   (Instance set, HAL_DMA_Init done, callback registered).
2. **Clear stale channel event flags** (via CFCR, which exists on STM32U5) before
   arming the NVIC line, on every channel.
3. **NULL-guard every GPDMA1 ISR** as a second line of defence.
4. **Make all init failure paths non-fatal**: `__enable_irq()` before every early
   return in `MX_ADC1_Init()` so the system boots and reports a fault instead of
   hanging in `Error_Handler()`.

---

## 4. Edits

### 4.1 `Core/Src/gpdma.c` — remove early IRQ enables (priorities only)

**File:** `Core/Src/gpdma.c`, `MX_GPDMA1_Init()`, lines 38-48

**Before (bug):**

```c
HAL_NVIC_SetPriority(GPDMA1_Channel0_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel0_IRQn);
HAL_NVIC_SetPriority(GPDMA1_Channel1_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel1_IRQn);
HAL_NVIC_SetPriority(GPDMA1_Channel2_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel2_IRQn);
HAL_NVIC_SetPriority(GPDMA1_Channel3_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel3_IRQn);
```

**After (fixed):**

```c
/* GPDMA1 interrupt Init — priorities only.
 * Channel IRQs are enabled by each peripheral init AFTER its HAL handle
 * is fully configured (adc.c MX_DMA_Init -> GPDMA1_Channel1;
 * usart.c HAL_UART_MspInit -> Ch0/Ch2/Ch3). Enabling a channel IRQ here,
 * before its handle exists, lets a stale/spurious event fire
 * HAL_DMA_IRQHandler() on a zeroed handle (Instance == NULL), which
 * dereferences NULL and escalates to a HardFault. */
HAL_NVIC_SetPriority(GPDMA1_Channel0_IRQn, 5, 0);
HAL_NVIC_SetPriority(GPDMA1_Channel1_IRQn, 5, 0);
HAL_NVIC_SetPriority(GPDMA1_Channel2_IRQn, 5, 0);
HAL_NVIC_SetPriority(GPDMA1_Channel3_IRQn, 5, 0);
```

### 4.2 `Core/Src/adc.c` — clean-state + stale-flag clear + safe IRQ arming

**File:** `Core/Src/adc.c`, `MX_DMA_Init()`, lines 60, 88-98

**Added:** handle `State` reset before `HAL_DMA_Init` (line 60):

```c
handle_GPDMA1_Channel1.State = HAL_DMA_STATE_RESET;
```

**Added:** stale-flag clear before enabling the IRQ (lines 88-95):

```c
/* Clear any stale channel event flags left from a previous session.
 * GPDMA1 retains its flag state across resets; if a flag is pending when
 * the NVIC line is armed, HAL_DMA_IRQHandler() runs immediately and can
 * dereference a half-initialised handle -> HardFault. */
__HAL_DMA_CLEAR_FLAG(&handle_GPDMA1_Channel1,
                     DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE |
                     DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP |
                     DMA_FLAG_TO);
```

**Changed:** IRQ enable kept, but now guaranteed to run only after the handle is
configured (lines 97-98):

```c
HAL_NVIC_SetPriority(GPDMA1_Channel1_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel1_IRQn);
```

**File:** `Core/Src/adc.c`, `MX_ADC1_Init()` — all early-return paths now re-enable
interrupts (non-fatal failure handling):

| Line | Failure path | Added code |
|------|--------------|------------|
| 157  | `MX_DMA_Init() != HAL_OK` | `__enable_irq();` before `return;` |
| 181  | ADC calibration timeout (`to == 0`) | `__enable_irq();` before `return;` |
| 209  | ADRDY wait timeout (`to == 0`) | `__enable_irq();` before `return;` |
| 212  | normal success path | `__enable_irq();` |

**Before (band-aid version, "Leguna"):** `__disable_irq()` at function entry
(line ~120) + single `__enable_irq()` at the end (line ~202) — removed; each path
now re-enables explicitly.

### 4.3 `Core/Src/usart.c` — Ch0/Ch2/Ch3 hardened the same way

**File:** `Core/Src/usart.c`, `HAL_UART_MspInit()`

**Channel 0 (USART1 TX)** — lines 317-328:

```c
/* Clear any stale channel event flags left from a previous session
 * before arming the NVIC line (same hardening as adc.c MX_DMA_Init). */
__HAL_DMA_CLEAR_FLAG(&handle_GPDMA1_Channel0,
                     DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE |
                     DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP |
                     DMA_FLAG_TO);

/* Enable GPDMA1 Ch0 IRQ only now, after the handle is fully configured.
 * (Was previously enabled in MX_GPDMA1_Init before the handle existed —
 * a stale flag would fire HAL_DMA_IRQHandler() on a NULL Instance.) */
HAL_NVIC_SetPriority(GPDMA1_Channel0_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel0_IRQn);
```

**Channel 2 (USART2 TX)** — stale-flag clear added at lines 412-416, IRQ enable at
lines 448-449:

```c
/* Clear any stale channel event flags before arming the NVIC line. */
__HAL_DMA_CLEAR_FLAG(&handle_GPDMA1_Channel2,
                     DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE |
                     DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP |
                     DMA_FLAG_TO);
...
HAL_NVIC_SetPriority(GPDMA1_Channel2_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel2_IRQn);
```

**Channel 3 (USART2 RX)** — stale-flag clear added at lines 439-443, IRQ enable at
lines 450-451:

```c
/* Clear any stale channel event flags before arming the NVIC line. */
__HAL_DMA_CLEAR_FLAG(&handle_GPDMA1_Channel3,
                     DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE |
                     DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP |
                     DMA_FLAG_TO);
...
HAL_NVIC_SetPriority(GPDMA1_Channel3_IRQn, 5, 0);
HAL_NVIC_EnableIRQ(GPDMA1_Channel3_IRQn);
```

### 4.4 `Core/Src/stm32u5xx_it.c` — NULL-guards in all GPDMA1 ISRs

**File:** `Core/Src/stm32u5xx_it.c`, lines 259-281. Each ISR now returns early if
the handle is not yet initialised:

```c
void GPDMA1_Channel0_IRQHandler(void)
{
  if (handle_GPDMA1_Channel0.Instance == NULL) return;
  HAL_DMA_IRQHandler(&handle_GPDMA1_Channel0);
}

void GPDMA1_Channel1_IRQHandler(void)
{
  if (handle_GPDMA1_Channel1.Instance == NULL) return;
  HAL_DMA_IRQHandler(&handle_GPDMA1_Channel1);
}

void GPDMA1_Channel2_IRQHandler(void)
{
  if (handle_GPDMA1_Channel2.Instance == NULL) return;
  HAL_DMA_IRQHandler(&handle_GPDMA1_Channel2);
}

void GPDMA1_Channel3_IRQHandler(void)
{
  if (handle_GPDMA1_Channel3.Instance == NULL) return;
  HAL_DMA_IRQHandler(&handle_GPDMA1_Channel3);
}
```

---

## 5. Final GPDMA1 IRQ enable map (after fix)

| Channel | Function | Handle config location | IRQ armed | Stale flags cleared |
|---|---|---|---|---|
| Ch0 | USART1 TX | usart.c `HAL_UART_MspInit` (~line 280-310) | usart.c:328 | usart.c:319-322 |
| Ch1 | ADC1 -> RAM | adc.c `MX_DMA_Init` (line 62) | adc.c:98 | adc.c:92-95 |
| Ch2 | USART2 TX | usart.c `HAL_UART_MspInit` (line 406) | usart.c:449 | usart.c:413-416 |
| Ch3 | USART2 RX | usart.c `HAL_UART_MspInit` (line 433) | usart.c:451 | usart.c:440-443 |

Peripheral init order in `main()` (main.c:114-149):
`MX_GPDMA1_Init` -> `MX_USART1_UART_Init` -> `MX_ADC1_Init` -> `ADC_Manager_Init`
-> `MX_USART2_UART_Init` -> `SLAVE_Init` -> FreeRTOS.

## 6. Static verification performed (no toolchain/hardware available)

- `CFCR` register exists: `stm32u585xx.h:441` — `__HAL_DMA_CLEAR_FLAG` writes CFCR.
- `DMA_FLAG_TC/HT/DTE/ULE/USE/SUSP/TO` all defined: `stm32u5xx_hal_dma.h:238-244`.
- CFCR flag bits at positions 8-14 match the CSR flag bits used by the HAL macros
  (`stm32u5xx_hal_dma.h`, `__HAL_DMA_GET_FLAG` / `__HAL_DMA_CLEAR_FLAG`).
- All macros reachable: `usart.c -> usart.h -> main.h -> stm32u5xx_hal.h ->
  stm32u5xx_hal_conf.h` with `HAL_DMA_MODULE_ENABLED` -> `stm32u5xx_hal_dma.h`.
- No duplicate symbols: `test.c` excluded from build (`.cproject`,
  `excluding="Src/test.c"`); `Core/Src/Backup/*.bak` not compiled.
- `Error_Handler()` (main.c:881-888) is a deliberate hard hang
  (`__disable_irq(); while(1);`) — any HAL init failure looks like "stuck".

## 7. Hardware test procedure (when board is available)

1. **Full power cycle** (unplug USB, replug) — GPDMA1 flags persist across debugger
   resets; the bug is best reproduced after a cold boot. The fix makes both reset
   types safe, but cold boot is the definitive test.
2. Flash the firmware. System should boot to the serial prompt (USART1 VCP console,
   115200-8N1).
3. `mode real` then `demo on` -> 10 Hz telemetry stream.
4. Expected results:
   - `faultCode` = `0x0000` if the ADC pipeline is converting (no sensor).
   - Floating pins may read ~0 V -> `faultCode` = `0x4000` (stuck-zero) is also
     legitimate if pins genuinely sit at 0 V.
   - **Not** a HardFault/hang at boot, and no boot-time fault before the prompt.
5. If `faultCode` = `0x4000` persists: feed a known voltage (0-3.3 V) to a channel
   and confirm the value tracks it. If it stays frozen at 0.00 with 0x4000, the
   pipeline is still dead and further debugging is required.
6. Any fault output prints CFSR/PC via `Fault_Dump()` (stm32u5xx_it.c) over USART1.

## 8. Physical pin reference (B-U585I-IOT02A, UM2839)

| Firmware channel | MCU pin | ADC1 channel | Where to feed signal |
|---|---|---|---|
| Force | PA0 | IN1 | STMOD+ CN3 pin 1 (STMOD+.1_UART2_CTS) |
| Knee angle | PA1 | IN2 | STMOD+ CN3 pin 4 (STMOD+.1_UART2_RTS) |
| Battery | PA3 | IN4 | STMOD+ CN3 pin 3 (STMOD+.1_UART2_RX) |
| GND | — | — | STMOD+ CN3 pin 5 |

Notes:
- Max input 3.3 V (ADC VREF = 3.3 V). Use a divider from 5 V (CN3 pin 6/15) or a pot.
- No sub-GHz (SPSGRF) module mounted, and nothing in the Pmod connector CN4
  (shares signals with CN3).
- Firmware USART2 slave link is on PD5/PD6 (STMOD+.2 pins 19/2) — independent of ADC.
- Arduino header A0-A5 (PC0/PC2/PC4/PC5/PA7/PB0) are real ADC pins but NOT read by
  this firmware; remap required in adc.c/adc_manager.h to use them.

---

# EDIT ROUND 2 — Port Copy25 features onto the fixed codebase (2026-08-06)

## 9. Change list (confirmed with user, then applied)

### 9.1 `Core/Src/app_freertos.c` — auto-start telemetry at 100 Hz
- `MX_FREERTOS_Init()` (~line 165): after `osTimerNew(...)`, auto-start:
  `if (demoStreamTimerHandle != NULL) osTimerStart(demoStreamTimerHandle, 10);`
  → stream runs immediately at boot, no `demo on` needed.
- Demo battery waveform (line 434): `8.20 − t*0.0002` → `4.20 − t*0.0002`
  (matches real 4.2 V max battery). Header comment updated too.

### 9.2 `Core/Src/main.c`
- `demo on` command (line 677): period 100 → 10 ms, message "Demo stream ON (100 Hz)".
- Slave RX path: `HAL_UART_RxCpltCallback` USART2 branch removed; new
  `HAL_UARTEx_RxEventCallback(huart, Size)` → `SLAVE_RxEvent(Size)` for USART2
  (idle-line DMA). USART1 branch in RxCpltCallback unchanged.

### 9.3 `Core/Inc/slave_comm.h` — 7-byte protocol restored
- `SLAVE_TYPE_SPOOL 0x01`, `SLAVE_PAYLOAD_LEN 2`, `SLAVE_FRAME_SIZE 7`,
  `SLAVE_MAX_PAYLOAD 8`, `SLAVE_FRESH_MS 25`, `SLAVE_ANGLE_MIN 0`,
  `SLAVE_ANGLE_MAX 10000`.
- `extern volatile uint32_t g_slaveLastValidTick` restored.
- API: `SLAVE_RxEvent(uint16_t size)` replaces `SLAVE_RxCplt(void)`.

### 9.4 `Core/Src/slave_comm.c` — full Copy25 parser restored
- Frame: `[0]=A5, [1]=TYPE 0x01, [2]=LEN 2, [3-4]=angle(x100, LE),
  [5-6]=CRC-16/MODBUS over bytes 0..4`.
- Idle-line DMA: `SLAVE_Init`/`SLAVE_RxEvent`/`SLAVE_RxService` use
  `HAL_UARTEx_ReceiveToIdle_DMA` (parse ~1 ms after burst).
- Carry-based residual parser `SLAVE_RxChunk()` (re-sync, no overflow).
- Median-of-3 selection (`angle_push`/`angle_median`), bounds 0..10000,
  freshness stamping.
- `SLAVE_Send()` kept (USART2 TX DMA, busy-skip).

### 9.5 `Core/Src/adc_manager.c` — valve freshness gate restored
- `ADC_GetValvePercent()`: requires `g_slaveDataValid &&
  (HAL_GetTick() - g_slaveLastValidTick) <= SLAVE_FRESH_MS` (25 ms) → else 0%.

### 9.6 `Core/Inc/adc_manager.h` — battery scale for 4.2 V source
- `BATT_SCALE` 5.0 → **1.41** for divider **3.3 kΩ (top) / 8.2 kΩ (bottom)**:
  4.2 V → 2.99 V at pin → telemetry shows true 0–4.2 V.

### 9.7 `Core/Src/stm32u5xx_it.c`
- Comment fix: USART2 handler note now "idle-line RX DMA -> SLAVE_RxEvent".

## 10. What was deliberately NOT ported (current fixes kept)
- GPDMA hardening: stale-flag clears, ISR NULL-guards, priorities-only gpdma.c,
  `__enable_irq()` on early returns, DMA re-arm inside `ADC_DMA_Cplt()` ISR.
- USART2 explicit PCLK1 clock config, USART1 error recovery.
- SMPR bit-field `i*3` fix. No M1/M2/LED debug markers.

## 11. Verification (static, no toolchain/hardware)
- `HAL_UARTEx_ReceiveToIdle_DMA` present in stm32u5xx_hal_uart_ex.c.
- `USART2_IRQHandler` → `HAL_UART_IRQHandler` (idle events reach
  `HAL_UARTEx_RxEventCallback`).
- No leftover `SLAVE_RxCplt`/`SLAVE_ScanDMA` references.
- `SLAVE_FRESH_MS`, `g_slaveLastValidTick` defined once, visible in adc_manager.c
  (includes slave_comm.h).
- Timer auto-start (10 ms) at app_freertos.c:165-169; `demo on` period 10 ms.
- Test frames (7-byte, CRC verified): 0% `A5 01 02 00 00 C8 25`,
  10% `A5 01 02 E8 03 C6 24`, 45% `A5 01 02 94 11 66 E9`,
  100% `A5 01 02 10 27 85 FF`.

## 12. Post-change hardware test
1. Power cycle, open console 115200 → **stream starts automatically at 100 Hz**
   (simulated data; battery falls slowly from 4.20 V).
2. Slave test: feed `A5 01 02 94 11 66 E9` into PD6 → valve shows 45.00%.
   Stop feeding for >25 ms → valve drops to 0 (freshness gate).
3. `demo on` / `demo off` still work (on = 100 Hz, off = stop).
4. Battery channel: 4.2 V battery through 3.3k/8.2k divider → ~4.2 V shown;
   direct 3.3 V at pin = 4.65 V (never exceed 3.3 V at the pin).


## 13. Documentation package (Round 3)
Complete documentation set written to the project root and docs/ - all values verified
against current code constants (adc_manager.h/.c, slave_comm.h/.c, smart_protocol.c,
app_freertos.c, main.c, thresholds.h):
- README.md - overview, quick start, feature table, doc index.
- docs/CONNECTIONS.md - full wiring, pin locations, console/slave links, power notes.
- docs/CALIBRATION.md - scale table, load-cell/divider/gain math, knee, valve, thresholds.
- docs/TESTING.md - T1..T9 bench procedures + failure signature table.
- docs/DEMO_MODE.md - simulated waveforms (verified vs app_freertos.c:430-439), pot/PSU feeding.
- docs/PROTOCOL.md - 7-byte slave frame + verified test frames, 25-byte telemetry layout,
  45-byte threshold packet, CRC-16/MODBUS reference, fault bit table, CLI list.
- docs/CALCULATIONS.md - clock tree, UART/CRC/FIR/ADC/RTOS/memory math, end-to-end example.
- docs/OPERATING_GUIDE.md - port of Copy25 OPERATING_DEMO_GUIDE.md updated to current
  constants (BATT_SCALE 1.41 / 4.2 V, no M1/M2 markers, no adc CLI).
- docs/PROJECT_DOCUMENTATION.md - legacy banner added pointing to current docs (it still
  contains stale float-packet layout, old 12V battery scale, M1/M2 markers).
Verification: demo formulas grep-compared against app_freertos.c:430-439; moment derivation
confirmed vs adc_manager.c:181-184 (same PA0 input, 60/300 = 0.2 lever arm); worked example
hex encodings recomputed (495.12 N = 0xC168, 99.02 Nm = 0x26AE, 44.56 deg = 0x1168,
4.218 V = 421 = 0x01A5); CRC-16/MODBUS example hand-traced (66 E9 for 45%).

## 14. .ioc aligned with firmware (Round 4)
STM32B-U585IIOTA02_IDEAL.ioc edited to exactly match the code (was stale:
no ADC/USART2/DMA entries, 16 MHz ADC freq, SMPS power):
- Pins: + PA0 (ADC1_IN1), PA1 (ADC1_IN2), PA3 (ADC1_IN4), PD5/PD6 (USART2).
- IPs: + ADC1, + USART2 (IPNb 12 -> 14; PinsNb 15 -> 23).
- ADC1: 3 ch IN1/IN2/IN4, 12-bit, 2.5-cycle sampling, continuous conversion,
  ConversionDataManagement=DMA_ONESHOT (DMNGT=01, matches adc.c CFGR1),
  async DIV1, software trigger, overrun preserved.
- GPDMA1: + ch1 ADC1 (periph->mem), ch2 USART2_TX, ch3 USART2_RX
  (matches usart.c/adc.c handles).
- NVIC: + USART2_IRQn + GPDMA1_Channel1/2/3_IRQn at priority 5 (matches code).
- RCC.ADCFreq_Value 16000000 -> 4000000 + ADCDACClockSelection=MSIK
  (matches ADC_CLK_SOURCE/adc_manager.h).
- PWR.PowerMode SMPS -> LDO (matches SystemPower_Config PWR_LDO_SUPPLY).
- functionlistsort order matches main() init (GPIO, GPDMA1, ICACHE, CRC, USART1,
  ADC1, USART2).
- Key format verified against real CubeMX 6.x U5 .ioc files (Channel-0#ChannelRegularConversion
  etc.). CAUTION: CubeMX regeneration clobbers custom adc.c (register-level) and the
  DMA MSP init in usart.c - restore them after any regen.

## 15. .ioc audit fixes (Round 4b)
Full cross-check of every resource used by code vs .ioc found 2 more mismatches, now fixed:
- ProjectManager.StackSize 0x400 -> 0x1000 (matches _Min_Stack_Size in STM32U585AIIXQ_FLASH.ld:43).
- RTOS2CcCMSISJjRTOS2JjHeap HeapIi4 -> HeapIi5 (HeapIiN = N*2KB; HeapIi4=8KB was the
  pre-rework size in FreeRTOSConfig.h.bak, current code uses configTOTAL_HEAP_SIZE 16384).
Verified matching (no change needed): LED labels PH6/PH7 = main.h defines; gpio.c only
initializes GPIOH; no TIM/IWDG/RTC/I2C/SPI/etc. clock enables anywhere in Core/Src;
USART sections match CubeMX convention (baud not stored - regen yields 115200 default);
app_ble.c is a UART-only stub (no BLE peripheral).

## 16. Program explanation document (Round 5)
docs/PROGRAM_EXPLANATION.md added - code-level walkthrough: architecture diagram,
file map, main() boot sequence, register-level ADC/GPDMA pipeline + ISR re-arm,
USART1 console path (IRQ -> queue -> CLI task, TX DMA busy-drop), USART2 slave
path (idle-DMA, carry parser, median-of-3, freshness, error recovery), telemetry
packet build, thresholds/faults, RTOS layout, demo vs real mode, resilience
features, memory, extension guide, golden rules. All line references verified
against current sources. README.md index + revision history updated.
