# MERGE LOG — Full MAIN Feature Merge + Working 6-Channel Arduino ADC

**Project:** STM32B-U585IIOTA02_IDEAL (STM32U585, Cortex-M33, prosthetic knee telemetry)
**Board:** ST B-U585I-IOT02A Discovery kit (UM2839)
**Copy project:** `D:\ONLY test\STM32B-U585IIOTA02_IDEAL - CopyADCONY_ARD\STM32B-U585IIOTA02_IDEAL`
**MAIN project:** `D:\ONLY test\MAIN\STM32B-U585IIOTA02_IDEAL`
**Date:** 2026-08-17
**Status:** All edits applied; static verification passed; build verification pending in STM32CubeIDE (no ARM toolchain on the editing PC)

---

## 0. Executive summary

| Topic | Result |
|---|---|
| Goal | Port ALL of MAIN's features (CLI, thresholds, coefficients, demo/real modes, fault system, USART2 slave link, BLE stub, smart protocol) into the Copy project, while keeping the Copy project's **working** 6-channel polling Arduino ADC (A0-A5) |
| Why | MAIN's ADC displays 0 in Telemetry Studio. Root causes found: MAIN's `.ioc` maps PC4 to `ADC1_IN5` (which is **PA0**), and MAIN's DMA/FIR ADC path never delivered samples |
| Approach | Overlay MAIN's source onto the Copy project, EXCEPT the ADC layer; rewrite `adc_manager.c/h` to wrap the Copy project's polling `ADC_ReadAll()` with an unchanged public API |
| Telemetry | Frame format byte-identical to MAIN (25-byte `AA 55` + CRC-16/MODBUS, 100 Hz via USART1 TX DMA) - Telemetry Studio parses it exactly like MAIN |
| Build errors found & fixed | (1) `HAL_ADC_MODULE_ENABLED` was commented out in the copied `stm32u5xx_hal_conf.h`; (2) new CLI code used `%f` while float printf is not enabled in the linker |
| New feature added | CLI command `adc` - live A0-A5 raw count + mV readout on the serial monitor |

---

## 1. Session 1 - Arduino ADC pins (A0-A5) rework (previous work)

### 1.1 Why

The user wanted the Copy project's ADC to read the **Arduino header pins** (A0-A5, CN16 connector) and display their values, instead of the original private PA-pin mapping.

### 1.2 Verified pin mapping (official STM32 Arduino core)

Checked against `variant_B_U585I_IOT02A.h` and `PeripheralPins_B_U585I_IOT02A.c` and DS13086 Table 27:

| Arduino pin | MCU pin | ADC1 channel |
|---|---|---|
| A0 | PC0 | IN1 |
| A1 | PC2 | IN3 |
| A2 | PC4 | IN13 |
| A3 | PC5 | IN14 |
| A4 | PA7 | IN12 |
| A5 | PB0 | IN15 |

### 1.3 Edits made

- **`.ioc`** - replaced the ADC channel configuration with the 6 channels above (ranks 1-6, single-ended, `NbrOfConversion=6`). Added PC5/PA7/PB0 as ADC pins.
- **`Core/Src/adc.c`** - HAL polling version: `MX_ADC1_Init()` plus helpers `ADC_ReadAll()` (all 6 channels in rank order), `ADC_Read()`, `ADC_ReadVoltage()`. This is the file that was later kept during the merge (MAIN's register-level DMA `adc.c` was NOT copied).
- **`Core/Src/adc.h`** - prototypes for the helpers above.
- **`HAL_ADC_MspInit`** - GPIOA/GPIOB/GPIOC clocks enabled (GPIOB added for PB0/A5).
- **`Core/Src/app_freertos.c` / `Core/Src/main.c`** - telemetry loop reading the channels (see Session 2).

### 1.4 Open question from this session

The user was asked whether A4 = PA7 should be included (PA7 is an official Arduino pin but was not in MAIN's original 3-channel sensor set). The question was left unanswered, so the decision was made to **include all 6 official Arduino pins**.

---

## 2. Session 2 - Telemetry port from MAIN (previous work)

### 2.1 What was ported

- **`Core/Src/smart_protocol.c` + `Core/Inc/smart_protocol.h`** - copied byte-identical from MAIN (25-byte frame, CRC-16/MODBUS, `SmartProtocol_BuildPacket()`).
- **`Core/Src/gpdma.c` + `Core/Inc/gpdma.h`** - `MX_GPDMA1_Init()` (clock + NVIC priorities only; channel IRQs are enabled by each peripheral's MSP *after* its HAL handle exists - the documented HardFault-avoidance strategy from MAIN's EDIT_LOG).
- **`Core/Src/usart.c` + `Core/Inc/usart.h`** - USART1 115200-8-N-1 with TX DMA on `GPDMA1_Channel0`.
- **`Core/Src/stm32u5xx_it.c`** - `GPDMA1_Channel0_IRQHandler` with NULL guard.
- **`Core/Src/main.c`** - `txFrame[64]`, `g_sequence`, `g_values`, static `txBusy`, `UART_SendDMA()` (copies into static `dma_tx_buf[256]`, gated by `txBusy`), `HAL_UART_TxCpltCallback()` (clears `txBusy`), `UART_SendString()`.
- **`Core/Src/app_freertos.c`** - 100 Hz telemetry loop (timer callback) sending the 25-byte frame via `UART_SendDMA()` + ASCII status print every 500 ms + LED heartbeat.

### 2.2 Frame content mapping used by the Copy project

| Field | Source |
|---|---|
| force (x100) | A0 = PC0 = IN1 (volts x scale) |
| moment (x100) | A1 = PC2 = IN3 (volts x scale) |
| knee (x100) | A2 = PC4 = IN13 (volts x scale) |
| valve (%) | A3 = PC5 = IN14 (% of VREF when no slave) |
| battery (x100) | A4 = PA7 = IN12 (volts x scale) |
| reserved [16-17] | A5 = PB0 = IN15 |

---

## 3. Session 3 - Root cause of MAIN's ADC reading 0

### 3.1 Evidence from MAIN's `.ioc`

A `Compare-Object` between both `.ioc` files showed MAIN's ADC section:

```
ADC1.Channel-2\#ChannelRegularConversion=ADC_CHANNEL_5
ADC1.NbrOfConversion=3
PC4.Mode=IN5
PC4.Signal=ADC1_IN5
```

`ADC1_IN5` on the STM32U585 is **PA0** - PC4 is physically **ADC1_IN13**. The wrong channel selector meant the battery channel (PC4) was wired to the wrong pin.

### 3.2 Root cause chain

1. MAIN's `.ioc` had PC4 wired to the wrong ADC channel (IN5 instead of IN13).
2. MAIN's `adc.c` was register-level (bypassing the HAL), driven by `GPDMA1_Channel1` circular DMA + 32-sample-per-channel / 51-tap FIR pipeline.
3. Per MAIN's own EDIT_LOG, that DMA/ISR/poll pipeline had a history of never delivering samples (`ADC_Poll()` returns immediately unless the DMA-TC ISR set `adc_dma_flag`).
4. Result: `fir_raw[]` stayed at the static-buffer default of 0, so telemetry showed perfect zeros.

### 3.3 Conclusion

The Copy project's plain HAL **polling** conversion was the reliable path and was therefore kept for the final merge.

---

## 4. Session 4 - Full MAIN merge (main work of this session)

### 4.1 Files copied from MAIN into the Copy project (overwrite)

`Core/Src`: `app_ble.c`, `app_freertos.c`, `coefficients.c`, `crc.c`, `fir_filter.c`, `gpdma.c`, `gpio.c`, `icache.c`, `main.c`, `sensor.c`, `slave_comm.c`, `smart_protocol.c`, `stm32u5xx_hal_msp.c`, `stm32u5xx_it.c`, `syscalls.c`, `sysmem.c`, `system_stm32u5xx.c`, `thresholds.c`, `usart.c`

`Core/Inc`: `app_freertos.h`, `coefficients.h`, `crc.h`, `fir_filter.h`, `gpdma.h`, `gpio.h`, `icache.h`, `main.h`, `slave_comm.h`, `smart_protocol.h`, `stm32u5xx_hal_conf.h`, `stm32u5xx_it.h`, `thresholds.h`, `usart.h` (+ all others)

`Drivers/`, `Middlewares/` - full recursive copy (MAIN's hand-tuned versions).
`docs/`, `README.md`, `CHANGELOG.md`, `EDIT_LOG.md`, `EDITS_LOG.md` - copied.

### 4.2 Files deliberately NOT copied (and why)

| File | Why excluded |
|---|---|
| `Core/Src/adc.c` (MAIN's) | Register-level DMA ADC; replaced by Copy's working HAL polling version |
| `Core/Inc/adc.h` (MAIN's) | Same reason |
| `Core/Src/test.c` (MAIN's) | Contains its own `int main(void)`; MAIN excludes it from the build via `.cproject` (`excluding="Src/test.c"`). Copying it would cause a duplicate-`main` linker error |
| `.ioc` (MAIN's) | Contains the wrong PC4->IN5 mapping and only 3 channels; Copy's `.ioc` (6 correct channels + all peripherals: GPDMA1, USART1, USART2, ICACHE, CRC, FreeRTOS) is kept |
| `.cproject`, `.project`, `.launch`, `.settings`, `.mxproject` | The Copy project's own build configuration must stay |

### 4.3 ADC layer rewrite - `adc_manager.h` / `adc_manager.c`

**Goal:** keep MAIN's public API exactly (so `main.c`, `app_freertos.c`, `coefficients.c` and the CLI compile and run unmodified) but back it with the polling ADC.

**`adc_manager.h` changes:**
- `ADC_NUM_CHANNELS` 3 -> **6** (A0-A5).
- Channel table extended with the correct port/pin/chsel for all 6 pins (verified against DS13086 Table 27). New channels: `ADC_CH_MOMENT` (A1), `ADC_CH_VALVE` (A3), `ADC_CH_EXTRA` (A5); `ADC_CH_BATTERY` moved to A4 (PA7, IN12).
- **Scale defaults changed to 1.0 (identity)**: `FORCE_SCALE`, `MOMENT_SCALE`, `KNEE_SCALE`, `BATT_SCALE` all 1.0.

**Why identity scales (important design decision):** the telemetry frame encodes force/moment/knee/battery as **int16 x100**. A value in millivolts (0-3300) would overflow (330000 > 32767). Volts (0-3.3) fit perfectly (0-330) and represent the raw pin reading the user wants to see. Real engineering units (N, Nm, deg) can be restored later via the CLI / coefficients packets without touching the frame format.

**`adc_manager.c` changes (full rewrite of the DMA/FIR core):**
- `ADC_Poll()` now calls `ADC_ReadAll()` (one polling scan of all 6 ranks) and copies the results into the same `fir_raw[]` array the getters read.
- `ADC_Manager_Init()` performs the first `ADC_Poll()` so the first frame already carries real data.
- `ADC_CheckStuck()` averages the 6 raw values (fault bits 14/15 unchanged).
- `ADC_GetMoment_Nm()` reads `ADC_CH_MOMENT` (A1) instead of being derived from the force channel as in MAIN.
- `ADC_GetValvePercent()` returns the slave value when fresh (`SLAVE_FRESH_MS`), else falls back to A3 as percent of VREF (so the pin is visible even without the slave board).
- `ADC_SetSampleTime()` / `ADC_SetFilterCutoff()` / `ADC_SetClockFreq()` became no-ops (polling mode has no DMA/FIR and the clock is fixed by CubeMX) - kept so `coefficients.c` and the CLI still compile.
- DMA buffer, `HAL_DMA_ErrorCallback`, FIR instances and the GPDMA1_Channel1 DMA code were removed.

### 4.4 `stm32u5xx_it.c` changes

- Removed `GPDMA1_Channel1_IRQHandler` and its `extern DMA_HandleTypeDef handle_GPDMA1_Channel1` declaration (the ADC DMA channel no longer exists; the symbol was defined in MAIN's `adc.c`, which was replaced).
- Updated the file's interrupt-handler table comment to reflect polling ADC.

---

## 5. Build error 1 - `ADC_HandleTypeDef` unknown (fix applied)

### 5.1 Error

```
unknown type name 'ADC_HandleTypeDef'; did you mean 'CRC_HandleTypeDef'?   adc.c line 25
'implicit declaration of function 'HAL_ADC_Init'   adc.c line 63
... (dozens of related ADC errors, make: [Core/Src/adc.o] Error 1)
```

### 5.2 Root cause

The merge copied MAIN's `stm32u5xx_hal_conf.h` over the Copy project's. MAIN's ADC is register-level and never used the HAL ADC driver, so that file had `HAL_ADC_MODULE_ENABLED` **commented out**:

```c
/*#define HAL_ADC_MODULE_ENABLED */   <- was this in the copied file
```

The Copy project's `adc.c` is HAL-based and needs the whole `stm32u5xx_hal_adc.c` driver + types.

### 5.3 Fix (why this is correct)

`Core/Inc/stm32u5xx_hal_conf.h` line 36: uncommented to `#define HAL_ADC_MODULE_ENABLED`. Verified all other needed modules were already enabled (UART, DMA, GPIO, EXTI, CRC, ICACHE, RCC, FLASH, PWR, CORTEX).

## 6. Session 5 - New CLI command `adc` (live pin readout)

### 6.1 Request

The user asked for a short CLI command (in the style of the existing `crc` command) that prints the **live ADC readings from the pins** on the serial monitor.

### 6.2 Implementation

Added to `ProcessCommand()` in `main.c`, right after the existing `adc debug` command:

- Command name: **`adc`**.
- Prints a header, then every 500 ms: `A0=1234 (1021mV) A1=... A2=... A3=... A4=... A5=...` (raw count + millivolts for all 6 Arduino pins).
- `ADC_Poll()` is called each cycle so the readout is fresh (same data source as the telemetry frames).
- Any keypress on the console exits the loop (drains one byte from `uartRxQueue`) and returns to the `CMD>` prompt.
- The 100 Hz Telemetry Studio stream keeps running in parallel.
- `help` command text updated to include `adc`.

### 6.3 Why millivolts, not `%f` volts

See build error 2 - it is the same reason MAIN prints floats by hand.

---

## 7. Build error 2 - float printf not enabled (fix applied)

### 7.1 Error

```
The float formatting support is not enabled, check your MCU Settings from "Project Properties > C/C++ Build > Settings > Tool Settings", or add manually "-u _printf_float" in linker flags.   main.c line 694
```

### 7.2 Root cause

The first draft of the `adc` command used `sprintf(..., "%5.2f", ...)` with `%f`. MAIN never uses `%f` anywhere - it formats floats by hand in `UART_SendFloat2()` (manual integer/frac split) - so the project's linker settings never enable float support for newlib-nano printf (`-u _printf_float` is not set).

### 7.3 Fix (why this is correct)

Rewrote the print line to use integer **millivolts**: `(unsigned)(voltage * 1000.0f)` with `%4u`. This removes the `%f` dependency entirely, keeps the project's no-float-printf convention, and is more precise (mV resolution instead of 2 decimals).

---

## 8. Final consistency verification (static checks performed)

- No remaining references to `handle_GPDMA1_Channel1`, `ADC_SMP_CYCLES`, `ADC_CLK_FREQ`, `ADC_CLK_SOURCE` outside `fir_filter.c` (which keeps its own self-contained FIR implementation, now unused but harmless).
- `UART_SendDMA` / `txFrame` / `g_values` / `g_sequence` / `txBusy` all defined in `main.c` and externed where needed (`app_freertos.c`).
- `BLE_SendString` stub exists in `app_ble.c` (mirrors to UART).
- `main()` init order: `MX_GPDMA1_Init` -> `MX_ICACHE_Init` -> `MX_CRC_Init` -> `MX_USART1_UART_Init` -> `MX_ADC1_Init` -> `ADC_Manager_Init` -> `MX_USART2_UART_Init` -> `SLAVE_Init` -> `HAL_UART_Receive_IT`.
- `.cproject` of the Copy project contains no unexpected exclusions (its `Src/test.c` exclusion is harmless - the file does not exist there).
- `FreeRTOSConfig.h` is identical between the two projects (timers enabled - needed by the 100 Hz `demoStreamTimer`).
- ADC HAL module re-enabled in `stm32u5xx_hal_conf.h` after the build error.
- All includes resolve: `adc_manager.h`, `cmsis_os2.h`, `app_freertos.h` (queue handle) are included in `main.c`.

---

## 9. Design decisions and why (summary)

| Decision | Why |
|---|---|
| Keep Copy's polling `adc.c` / `.ioc` | MAIN's DMA/FIR ADC path read 0; polling HAL is proven on this board |
| Rewrite `adc_manager` around `ADC_ReadAll` with identical API | `main.c`, `app_freertos.c`, `coefficients.c`, CLI compile unchanged |
| Scales default to 1.0 (volts) | int16 x100 encoding would overflow with mV; pin voltage is what the user wants to see |
| Valve = slave when fresh, else A3 % of VREF | Slave board may be absent; the pin must still be visible |
| Moment reads A1 (its own pin) | The Copy project's validated mapping assigns A1 to moment |
| Remove GPDMA1_Channel1 handler from `stm32u5xx_it.c` | ADC DMA removed; the symbol only existed in MAIN's `adc.c` |
| Exclude MAIN's `test.c` | It has its own `main()`; MAIN itself excludes it from the build |
| Keep Copy's `.ioc` | Correct 6-channel mapping + all peripherals (USART2, GPDMA1, ICACHE, CRC, FreeRTOS) |
| Keep MAIN's `stm32u5xx_hal_conf.h` but re-enable ADC HAL | Merged code needs CRC/ICACHE/UART/DMA modules MAIN configured; ADC HAL needed by polling `adc.c` |
| No `%f` in new code | Project linker has no `-u _printf_float`; MAIN's convention is manual float formatting |

---

## 10. Known limitations / follow-ups

1. **Build not yet verified** - no ARM toolchain on the editing PC; user must rebuild in STM32CubeIDE and confirm.
2. **Telemetry Studio field scaling** - values are now volts x100 (0-330), not N/Nm/deg. Check the TS chart scaling; the raw pin voltage is displayed.
3. **Stuck fault bit** - `ADC_CheckStuck()` averages all 6 pins; with most pins floating/ungrounded it may set fault bit 14 (0x4000) - harmless, just an indicator.
4. **Calibration** - identity scales are placeholders; use `set force/moment/knee/batt` or coefficients packets once real sensors are characterised.
5. **Slave link (USART2, PD5/PD6)** - valve falls back to A3 until a real slave board is connected.
6. **`fir_filter.c`** - kept but unused (polling mode has no FIR); could be removed later if desired.
7. **ADC sample times** - ranks 4-6 (A3/A4/A5) are set to 2.5 cycles in the `.ioc`, the rest to 12 cycles; fine for display purposes.

---

---

## 11. Session 6 - Slave link migrated USART2 -> USART3 (PD8/PD9)

### 11.1 Request

User asked whether the slave link could use USART3 instead of USART2, then confirmed the slave module is wired to PD8/PD9 and to **replace** USART2.

### 11.2 Feasibility check (done first)

- STM32U585 datasheet DS13086 Rev 10, Table 28: **PD8 = USART3_TX (AF7)**, **PD9 = USART3_RX (AF7)**. (PD8/PD9 are NOT USART2 pins - USART2 is PD5/PD6.)
- `GPDMA1_REQUEST_USART3_TX` (29) / `GPDMA1_REQUEST_USART3_RX` (28) exist in stm32u5xx_hal_dma.h.
- `GPIO_AF7_USART3` exists.
- USART3 sits on PCLK1 exactly like USART2 (160 MHz), so baud math is identical.

### 11.3 Changes applied

| File | Change |
|---|---|
| `STM32B-U585IIOTA02_IDEAL.ioc` | USART2 -> USART3 (`Mcu.IP13`), PD5/PD6 -> PD8/PD9 (`Mcu.Pin18/19`, signal blocks), `GPDMA1.REQUEST_GPDMACH2/3` -> USART3_TX/USART3_RX, `NVIC.USART2_IRQn` -> `USART3_IRQn`, `MX_USART2_UART_Init` -> `MX_USART3_UART_Init` in functionlistsort, `USART3.IPParameters`, `RCC.USART3Freq_Value` |
| `Core/Src/usart.c` | `huart2` -> `huart3` (handle, `MX_USART3_UART_Init`, `huart3.Instance = USART3`), MSP block: `RCC_PERIPHCLK_USART3` + `RCC_USART3CLKSOURCE_PCLK1`, `__HAL_RCC_USART3_CLK_ENABLE()`, GPIO PD8/PD9 AF7 (`GPIO_AF7_USART3`, `GPIO_PIN_8|9`), DMA requests `GPDMA1_REQUEST_USART3_TX/RX` on Ch2/Ch3, `HAL_NVIC_SetPriority(USART3_IRQn, 5, 0)` + enable; MspDeInit block updated identically |
| `Core/Inc/usart.h` | `extern huart3`, `MX_USART3_UART_Init` |
| `Core/Src/slave_comm.c` | all `&huart2` -> `&huart3` (idle-DMA RX arming x3, state check, `HAL_UART_Transmit_DMA`); comments updated |
| `Core/Inc/slave_comm.h` | comments USART2 -> USART3 |
| `Core/Src/stm32u5xx_it.c` | `USART2_IRQHandler` -> `USART3_IRQHandler` (calls `HAL_UART_IRQHandler(&huart3)`); interrupt table + channel-map comments updated |
| `Core/Src/main.c` | `MX_USART2_UART_Init()` -> `MX_USART3_UART_Init()`; `huart->Instance == USART2` -> `USART3` in `HAL_UART_RxCpltCallback`, `HAL_UARTEx_RxEventCallback`, `HAL_UART_ErrorCallback`; comments |
| `Core/Src/app_freertos.c` | comments only (USART2 -> USART3) |

### 11.4 Why this works (no behavior change)

- Same HAL UART driver (USART3 is UART-HAL compatible on U5), same baud/framing/FIFO config.
- Same DMA pattern: GPDMA1 Ch2 = USART3 TX, Ch3 = USART3 RX idle-line DMA.
- Same NVIC scheme: `USART3_IRQn` + both DMA channel IRQs at priority 5.
- Slave protocol, freshness check and telemetry path untouched.

### 11.5 Verification performed

- Grep across all `.c/.h/.ioc`: zero remaining `USART2`, `huart2`, `PD5`, `PD6` references in the Core tree (only fixed comments listed above were corrected).
- USART3 clock source (PCLK1) confirmed equal to the old USART2 clock (160 MHz), so 115200 baud error is unchanged.

### 11.6 Hardware note

Slave module wiring: **slave TX -> PD9 (USART3_RX)**, **slave RX <- PD8 (USART3_TX)**, common GND. Verify PD8/PD9 are free on the actual board (no conflict with other onboard peripherals per the B-U585I-IOT02A schematic).

---

---

## 12. Session 7 - Gait state machine (SWING/STANCE) with N-cycle window

### 12.1 Request

- Force is NOT a single sensor: **two load cells** (A0, A1) combined into one force value.
- **Moment is computed from the force** (force x moment arm), not from a pin directly.
- A **state machine** determines the leg phase (SWING / STANCE for now; more states later).
- The state machine samples the ADC for **N cycles**, then publishes **one value** (aggregated) into the telemetry packet.
- **N must be user-configurable** at runtime.

### 12.2 Decisions made (delegated to implementer)

| Topic | Decision | Why |
|---|---|---|
| Load cells | A0 = load cell 1, A1 = load cell 2 | User confirmed A0 & A1 |
| Combination method | SUM default; modes 0=SUM, 1=AVG, 2=MAX, 3=MIN — **runtime selectable** (`set lmode N`) | Sum is the standard for split loads; others kept for future sensors |
| Window size N | Default **10** (10 cycles @ 100 Hz = 100 ms window, ~10 Hz value updates); range 1..255 (`set cycles N`) | 100 ms smooths noise while staying responsive to gait cadence |
| Moment | `moment = force x arm`, arm default 0.2 m (`set arm x`) | Standard M = F x d; matches MAIN's 60/300 = 0.2 ratio |
| Stance threshold | Default 0.5 V; `set stance x` | Force >= threshold -> STANCE, else SWING |
| State reuse | Existing `THR_CheckTelemetry()` fault system kept running unchanged; state machine uses its own configurable threshold | User said reuse existing thresholds (faults) + only 2 states for now |
| Status command | `sm` — prints state, force, moment, window progress, mode, arm, threshold | Debugging |

### 12.3 Implementation

- **NEW `Core/Inc/state_machine.h` / `Core/Src/state_machine.c`**:
  - `SM_Run()` per telemetry tick: reads A0+A1 voltages, combines per-sample, accumulates into `g_buf[]`; every N cycles averages the window -> ONE force, moment = force x arm, state = STANCE/SWING, publishes.
  - `SM_Init()` at boot; `SM_SetWindowSize/CombineMode/MomentArm/StanceThreshold` + getters; `SM_PrintStatus()`.
  - No `%f` (project convention — integer mV prints only).
- **`app_freertos.c`** REAL branch: `ADC_Poll(); SM_Run();` then `g_values.force_N = SM_GetForce(); moment = SM_GetMoment(); systemState = SM_GetState();` (knee/valve/battery unchanged).
- **`main.c`**: `SM_Init()` after `ADC_Manager_Init()`; CLI commands `set cycles N`, `set lmode N`, `set arm x`, `set stance x`, `sm`; `help` updated.
- **Packet**: force/moment fields + state byte 13 (0=SWING, 1=STANCE) updated once per window; the 100 Hz stream continues with the last published values between windows.

### 12.4 Verification performed

- No `%f` / `double` in state_machine.c (float-printf linker not enabled).
- All `SM_*` calls resolve: app_freertos.c (Run/GetForce/GetMoment/GetState), main.c (Init + 5 CLI commands).
- Includes added: `state_machine.h` in app_freertos.c and main.c.
- DEMO mode untouched (simulated values still override the packet).

---

---

## 13. State machine code explanation (walkthrough)

This section explains how `state_machine.c` actually works, line by line.

### 13.1 The pipeline (one telemetry cycle = 10 ms @ 100 Hz)

```
100 Hz timer (DemoStreamCallback)
  |
  +-- ADC_Poll()            -> reads all 6 pins (A0..A5) once (polling scan)
  |
  +-- SM_Run()              -> state machine step (below)
  |
  +-- g_values.force   = SM_GetForce()    (updated once per window)
  |     g_values.moment = SM_GetMoment()
  |     g_values.state  = SM_GetState()
  |
  +-- SmartProtocol_BuildPacket() -> 25-byte frame
  +-- UART_SendDMA()             -> USART1 -> Telemetry Studio
```

### 13.2 SM_Run() step by step

```c
void SM_Run(void)
{
    float cell1 = ADC_GetVoltage(SM_CELL1_CH);   /* A0 = PC0 = IN1  */
    float cell2 = ADC_GetVoltage(SM_CELL2_CH);   /* A1 = PC2 = IN3  */

    g_buf[g_count++] = SM_Combine(cell1, cell2); /* per-sample combo */

    if (g_count < g_window)                       /* window not full */
        return;                                   /* -> keep sampling */

    float sum = 0.0f;
    for (uint8_t i = 0; i < g_window; i++)        /* average the window */
        sum += g_buf[i];
    g_force  = sum / (float)g_window;             /* ONE force value    */
    g_moment = g_force * g_arm;                   /* M = F x d          */
    g_state  = (g_force >= g_stance_thr)          /* leg loaded?        */
               ? SM_STATE_STANCE : SM_STATE_SWING;

    g_count = 0;                                  /* restart window     */
}
```

Step-by-step:

1. **Sample** — every 10 ms tick, the two load cell voltages (A0, A1) are read
   via `ADC_GetVoltage()` (raw counts x VREF / 4095). These are the per-cycle
   samples.
2. **Combine** — `SM_Combine()` merges the two cells into one sample using the
   selected mode: SUM (default), AVG, MAX or MIN. The result is appended to the
   ring buffer `g_buf[]` and the sample counter `g_count` is incremented.
3. **Window check** — if `g_count < g_window` (N), the window is not complete:
   `SM_Run()` returns immediately. The telemetry packet meanwhile keeps sending
   the **last published** force/moment/state (no gap in the stream).
4. **Window complete** (every N-th tick) — the N combined samples are averaged
   into ONE force value (`g_force`). Averaging over N samples cancels sensor
   noise and transients — this is the "one value from n cycles" the user asked
   for.
5. **Moment** — computed from the force: `g_moment = g_force x g_arm`
   (moment arm, default 0.2 m). No separate pin is used for moment anymore.
6. **State** — the classic threshold decision: if the averaged force is at or
   above the stance threshold (default 0.5 V) the leg is weight-bearing ->
   **STANCE**; otherwise **SWING**. The result lands in packet byte 13
   (`systemState`): 0 = SWING, 1 = STANCE.
7. **Reset** — `g_count = 0` and the next window starts accumulating.

### 13.3 Why SUM is the default combine mode

Two load cells on a prosthetic leg usually share the load (fore/aft or
medial/lateral halves). The TOTAL ground reaction force is therefore
cell1 + cell2 = SUM. AVG would be correct only if the two cells measure the
same point redundantly; MAX/MIN are edge-case detectors. All four are kept
selectable via `set lmode N` for future sensors.

### 13.4 Why N = 10 by default

At 100 Hz sampling: N = 10 -> 100 ms window -> the packet's force/moment/state
update 10 times per second. A human gait cycle is ~1 s, so 100 ms still
resolves the stance/swing phases cleanly while averaging away 60 Hz mains hum
and vibration noise. N = 1 gives a fully raw stream; N = 255 gives a ~2.5 s
heavy average (useful for bench calibration).

### 13.5 What the CLI commands actually do

| Command | Calls | Effect |
|---|---|---|
| `set cycles N` | `SM_SetWindowSize(N)` | Changes N, **restarts the window immediately** (g_count = 0) |
| `set lmode N` | `SM_SetCombineMode(N)` | 0=SUM 1=AVG 2=MAX 3=MIN; window restarts |
| `set arm x` | `SM_SetMomentArm(x)` | New moment arm in meters (M = F x d) |
| `set stance x` | `SM_SetStanceThreshold(x)` | New stance voltage threshold |
| `sm` | `SM_PrintStatus()` | Prints state, force (mV), moment, window progress, mode, arm, threshold |

### 13.6 Configuration flow (no reflash needed)

```
User types "set cycles 20" on the console
  -> ProcessCommand() validates (1..255)
  -> SM_SetWindowSize(20)   (rejects out-of-range values)
  -> next SM_Run() cycle uses the new window immediately
  -> telemetry packet now updates force/moment/state every 200 ms
```

All setters guard their inputs (`SM_SetWindowSize` rejects 0 and >255, etc.),
so a bad CLI value can never put the state machine into an invalid state.

### 13.7 State vs thresholds (two separate systems)

- **State machine** (`SM_Run` + `set stance`): decides SWING/STANCE for the
  packet state byte.
- **Fault system** (`THR_CheckTelemetry` + `set thr...` packets): compares all
  values against min/max limits and sets the 16-bit fault bits (0x0001...0x8000).
- Both run in parallel every cycle: a force above the fault max sets a fault
  bit AND still reports STANCE if it is above the stance threshold.

---

---

## 14. Session 8 - Slave state commands + per-state configurable ranges

### 14.1 User decisions (question tool)

| Question | Decision |
|---|---|
| Who decides valve actuation? | **Master sends state only** — the slave keeps full valve control (flexion/extension pulses + slew rate live on the slave side); master transmits just SWING/STANCE |
| Per-state ranges? | **Yes** — state decided by force (or moment) inside a configurable band per stance |

### 14.2 Master -> Slave command frame (NEW, TX on USART3)

```
A5 02 01 <state> <crc_lo> <crc_hi>     (6 bytes, CRC-16/MODBUS over bytes 0..3)
  0xA5      sync
  0x02      TYPE = state command
  0x01      LEN  = 1 payload byte
  state     0 = SWING, 1 = STANCE
  crc       CRC-16/MODBUS
```

- Sent by `SLAVE_SendState()` in slave_comm.c on **every state transition**
  (edge-detected in app_freertos.c via `g_lastSentState`; the frame is only
  sent when the state value actually changes).
- Slave firmware must be updated to parse TYPE 0x02 and map the state to its
  own flexion/extension valve pulses (with its own slew rate).
- `SLAVE_Send()` skips transmission if a TX is already in progress
  (no HAL_BUSY errors).

### 14.3 State decision by configurable ranges

- Decision input selectable: `set sinput 0` = FORCE (default), `1` = MOMENT.
- Ranges (volts on the decision input), STANCE checked first:

```
if    input in [st_min, st_max] -> STANCE
else if input in [sw_min, sw_max] -> SWING
else keep previous state (band gap = hysteresis, no oscillation)
```

- Defaults preserve the old single-threshold behavior:
  STANCE [0.5 .. 3.4], SWING [0.0 .. 3.4] (STANCE checked first => >= 0.5 => STANCE).
- CLI:
  - `set stance x` (unchanged name) = stance range MIN (backward compatible)
  - `set stmax x` = stance range max
  - `set swmin x`, `set swmax x` = swing band
  - `set sinput 0|1` = decision input
  - `sm` now also prints both ranges + the input name
- Setters validate (max >= min etc.), so CLI can't create inverted bands.

### 14.4 Verification performed

- No stale refs to the removed `SM_GetStanceThreshold`/`SM_DEFAULT_STANCE_THRESH`/`g_stance_thr`.
- No `%f` in state_machine.c (integer mV prints only).
- app_freertos.c REAL branch: SM_Run -> publish -> edge-detect -> SLAVE_SendState.
- USART3 TX while RX idle-DMA runs is safe (full-duplex pins PD8/PD9).

---

---

## 15. Session 9 - CLI "slave" status command

- New command `slave` prints the **value last sent to the slave**:
  `Last sent to slave: STANCE (1) frame A5 02 01 01 xx xx` (or SWING / "Nothing sent yet").
- Implemented via `SLAVE_GetLastSentState()` in slave_comm.c — a plain variable
  read, recorded inside `SLAVE_SendState()`. **No USART3 traffic, no per-cycle
  work, no timing impact** (user asked: skip if it slows the system — it does not;
  it only prints when the command is typed on the USART1 CLI).
- Also fixed a build error: state_machine.c static `g_mode` collided with the
  global `extern uint8_t g_mode` (REAL/DEMO mode) in main.h:57 —
  renamed to `g_sm_mode`.

---

---

## 16. Session 10 - Firmware 6-phase gait state machine

### 16.1 Request

The telemetry app now supports the 6-phase clinical state set; the firmware
must emit those codes. User chose **force bands + sequence** detection
(configurable) over force+moment detection.

### 16.2 State codes (match app STATE_LABELS exactly)

```
0 SWING  1 STANCE (generic fallback)  2 LOADING  3 MID-STANCE
4 TERMINAL-STANCE  5 PRE-SWING
```

### 16.3 Detection logic (state_machine.c SM_Run, per window, priority order)

| Band | Condition | Phase |
|---|---|---|
| SWING | input in [sw_min, sw_max] | SWING (clears mid_seen) |
| PRE-SWING | input in [ps_min, ps_max] AND mid_seen | PRE-SWING, else SWING |
| TRANSITION | input in [lo_min, lo_max] AND NOT mid_seen | LOADING |
| TRANSITION | input in [lo_min, lo_max] AND mid_seen | TERMINAL-STANCE |
| MID | input in [ms_min, ms_max] | MID-STANCE (sets mid_seen) |
| FALLBACK | input >= st_min | STANCE (generic loaded) |
| GAP | no band matched | keep previous state (hysteresis) |

- LOADING vs TERMINAL-STANCE share the transition band; the **mid_seen
  sequence flag** (set by MID-STANCE, cleared by SWING) separates them.
- Decision input: FORCE (default) or MOMENT via `set sinput` — bands are
  defined in volts on the selected input.
- Defaults (V): SW[0.00-0.20] PS[0.20-0.45] LO/TS[0.45-0.80] MS[0.80-3.40]
  ST>=0.50.

### 16.4 CLI

- New: `set psmin/psmax`, `set lomin/lomax`, `set msmin/msmax`.
- `set stance x` = STANCE fallback min (unchanged semantics), `set swmin/swmax`
  = SWING band (reinterpreted: old SWING max 3.4 is now 0.20 — see note),
  `set sinput`, `sm` prints all bands + state name.
- Setters validate (max >= min, >= 0); bands with gaps = hysteresis.

### 16.5 Slave mapping (important)

The slave still understands only 0/1. app_freertos.c now maps:
`slave_state = (SM_GetState() > 0) ? 1 : 0` before edge-detecting and
calling SLAVE_SendState(). Any stance-family phase commands the slave as
STANCE; SWING as SWING. Packet byte 13 carries the full 0-5 phase.

### 16.6 Caveats for the user

- Default SWING band was [0.00-3.40] (2-state era); it is now [0.00-0.20].
  With defaults the state now reports SWING only when truly unloaded, and
  the phase sequence LOADING -> MID-STANCE -> TERMINAL/PRE-SWING -> SWING
  requires force to pass through the bands in order. Re-tune with `sm` +
  the band commands against real sensor data (VREF = 3.3 V, so bands are
  in absolute volts).
- mid_seen sequencing means force jumping straight from SWING band to the
  transition band reads LOADING; a second rise through transition after
  MID-STANCE reads TERMINAL-STANCE — by design.

---

---

## 17. Session 11 - Telemetry app control features + firmware halt

### 17.1 Firmware (minimal — user asked "do we need to edit the firmware?")

Yes, one small addition: a **system halt** flag so the device is truly
non-functional during coefficient writes:

- `main.h`: `extern volatile uint8_t g_systemHalt;`
- `main.c`: defined; CLI `halt on` / `halt off` / `halt` (status) + help.
- `app_freertos.c`:
  - `DemoStreamCallback` returns immediately when halted (no telemetry, no
    ADC, no slave commands) — this is the "system not functional" state.
  - `ProcessBinaryCoeffPacket` auto-halts around the write as a safety net
    even if the app sends the packet without `halt on`.

### 17.2 Telemetry app (prosthetic-telemetry-electron/src/index.html)

| Feature | Implementation |
|---|---|
| Stop Stream | `btn-stop` on Overview; `S.stopped` freezes processPacket (charts/KPIs/recording/analytics), parser keeps running; button toggles to Resume Stream |
| Serial Monitor page | Terminal (RX ASCII/hex, TX echo, auto-scroll, pause, clear) + command input; hooked into `appendBytes` and TX paths |
| Quick command buttons | Configurable label→command list, localStorage `telemetry_quickcmds`, Manage/Add/Save UI; defaults: status, sm, slave, demo on, mode real, get thresholds, halt on, halt off |
| XY Plot page | X/Y dropdowns over time/force/moment/knee/valve/battery/state, window 10-6000 samples, 250 ms refresh, Clear + CSV export (electronAPI.writeFile) |
| Firmware Config page | All 14 SM values as CLI sends (`set cycles/lmode/arm/sinput/swmin...stmax`), Apply All / Get (sm) / Save / Load localStorage; password setter |
| Protected coeff send | Password (localStorage `telemetry_coeffpwd`) gates the Serial Monitor button AND the Coefficients tab buttons; flow: halt on → 80 ms → coeff packet (binary) → 120 ms → halt off; auto-resume on failure |

### 17.3 Verification

- Both inline scripts pass `node --check`.
- `refreshCoeffPacket()` returns `{packet, packetHex}` — used by the
  protected flow; binary write path identical to existing sendCoeffPacket.
- Firmware halt paths compile-safe (plain flag + early return).

---

*Document generated from the working session of 2026-08-17. All decisions recorded above were made during live analysis of both projects.*
---

## Session 12 (2026-08-20) � Telemetry app: crash & dropdown fixes while connected

### Symptom (user report)
App connected to the board: data arrives, but the app becomes unstable /
crashes, and dropdowns (selects) are unusable.

### Root causes found & fixed

1. **MAIN-PROCESS MEMORY LEAK ? CRASH (main.js)**
   - serialport:connect piped a ReadlineParser({ delimiter: '\n' }) onto
     the **binary** 25-byte telemetry stream. Frames contain no '\n', so the
     parser buffered data forever in the main process ? unbounded RAM ? crash.
   - Fix: removed the parser + @serialport/parser-readline require; raw
     chunks forwarded as-is via serialport:data. Left a CRITICAL comment.
   - Also removed dead serialReadLoop var (unused interval).

2. **Hidden-tab chart rendering (index.html)**
   - lush3d() ran full Plotly.react (WebGL scatter3d) 4x/s **even when
     the 3D tab was closed** � biggest CPU/GPU cost; can crash weak GPUs.
   - lushCharts() / lushAnalytics() / enderInspector() likewise ran
     on hidden tabs.
   - Fix: each now checks its panel .classList.contains('active') first.

3. **Data loss on Pause (index.html, flushCharts)**
   - Old code CLEARED S.pending when paused ? resume showed a gap.
   - Fix: return without clearing; charts resume intact.

4. **Unbounded buffers (index.html, processPacket)**
   - S.pending.* was unbounded when the waveforms tab stayed hidden.
   - Fix: PENDING_CAP = 2000 per channel (20 s at 100 Hz), splice oldest.

5. **100 Hz DOM churn (index.html)**
   - updateDashboard rewrote ~15 DOM nodes per packet (100 Hz).
   - Fix: throttled to ~20 Hz (50 ms gate).

6. **Serial monitor DOM churn (index.html)**
   - One <span> append per incoming chunk (~100/s) ? GC/jank.
   - Fix: S.smon.buf text buffer, flushed once per 100 ms tick
     (lushSerialMon()).

7. **Unstable dropdowns (index.html CSS)**
   - Transparent Plotly .plot-container overlay intercepted clicks on
     <select>/inputs ? dropdowns opened and instantly closed.
   - Fix: .tab-panel z-index layering + z-index: 30 on .field select,
     input, textarea, #smon-cmd, quick-cmd editor inputs.

8. **Unhandled renderer exceptions (index.html)**
   - Malformed-but-CRC-valid frame could throw in parsePacket and kill the
     stream; a Plotly error could kill the 100 ms tick.
   - Fix: try/catch in processPacket (bad frame ? stats.invalid + parser
     log, stream continues) and around every tick callback.

### 12.1 Verification
- 
ode --check main.js ?
- 
ode --check on extracted inline <script> from index.html ?
- 
pm run build:win ? ? both EXEs regenerated:
  - dist\Prosthetic Telemetry Studio-Portable-1.0.0.exe
  - dist\Prosthetic Telemetry Studio-Setup-1.0.0.exe

### 12.2 Note
- src/main.js / src/preload.js are STALE backup copies with mismatched
  IPC channel names (serial:* vs serialport:*) � the root main.js +
  preload.js are the active files per package.json; the src/ copies were
  NOT used. They can be deleted to avoid future confusion.
### 12.3 Regression fix (same session)
- My z-index CSS for the dropdown fix ALSO overrode .tab-panel with
  position: relative; z-index: 1/2. The original rules are
  position:absolute; inset:0; opacity:0 (+ .active ? opacity 1) � the
  override collapsed ALL inactive panels into normal flow ? every tab except
  Overview appeared empty.
- Fix: removed the .tab-panel overrides entirely; kept only
  .field select/input/textarea z-index:30 (position:relative beats the
  static Plotly paper layer � dropdown stability preserved) and
  .tab-panel .plot-container { z-index: 5 }. Added a WARNING comment.
- Rebuilt both EXEs.
### 12.4 The "+" mystery � real root cause (same session)
- User: "+" glyph appears on Overview Quick Actions + Serial Monitor quick
  command buttons; clicks don't work.
- Probed the LIVE app DOM with a temporary Electron script
  (overlay-probe.js, deleted after use): elementFromPoint over the buttons
  returned Plotly chart internals (the invisible chart-xy paper rect), not
  the buttons.
- MECHANISM: Plotly's transparent plot-paper <rect> carries inline
  pointer-events:all. Per SVG spec, pointer-events:all means "targetable
  regardless of visibility", so it pierced BOTH pointer-events:none AND
  opacity:0 (later even visibility:hidden) on the inactive tab's panel.
  The invisible chart therefore captured hover (the "+" = Plotly's zoom
  crosshair cursor) and clicks (started a zoom-box drag) over the buttons.
- FIX (index.html CSS):
  .tab-panel { visibility: hidden } + .tab-panel.active { visibility: visible }
  .tab-panel:not(.active) svg, .tab-panel:not(.active) svg * { pointer-events: none !important }
  (the svg * part is REQUIRED � pointer-events:all must be overridden on
  every svg descendant, !important beats the inline style).
- VERIFIED in Electron before rebuild: elementFromPoint over all Overview
  quick actions returns the buttons; a real OS-level sendInputEvent click
  on Serial Monitor "Manage Buttons" fired its handler.
- Rebuilt both EXEs.

---

## Session 13 (2026-08-20) � State-code sync audit: firmware <-> telemetry app

### What was checked (and found CORRECT)
- Codes: firmware SM_STATE_* (0 SWING, 1 STANCE, 2 LOADING, 3 MID-STANCE,
  4 TERMINAL-STANCE, 5 PRE-SWING) == app STATE_LABELS exactly.
- Packet layout: state at byte 13 (uint8, scale 1) both sides
  (smart_protocol.c buf[13] <-> PROTOCOL.FIELDS.state offset 13).
- App demo emulator cycles all 6 phases in clinical order.

### BUG 1 � Firmware DEMO mode sent only 4 states, wrong order (app_freertos.c)
- Old: phase<0.04 -> 0, <0.58 -> 1, <0.92 -> 2, else 3. TERMINAL-STANCE(4)
  and PRE-SWING(5) NEVER appeared in demo mode; STANCE(1) was emitted in a
  position the real state machine never produces.
- Fix: demo now mirrors the app demo + real SM: SWING(<0.04), LOADING(<0.12),
  MID-STANCE(<0.35), TERMINAL-STANCE(<0.58), PRE-SWING(<0.70), SWING(>=0.70),
  using SM_STATE_* macros; force/moment curves made coherent with the state
  (stance bump 10-58% of cycle, near-zero in swing).

### BUG 2 � Fault register decode mismatch (firmware bitmask vs app enum)
- Firmware sends faultCode as uint16 (bytes 14-15) which is a 16-bit BITMASK
  (STATUS_* in thresholds.h: bit0 force over max ... bit15 ADC stuck VREF).
- App read it as uint8 at offset 14 AND mapped it with enum labels
  {1:'Sensor warning', 2:'Comm fault', ...} -> wrong text for real codes.
- Fix (app): PROTOCOL.FIELDS fault -> uint16 @14; buildDemoPacket writes
  setUint16; added FAULT_BITS table + decodeFaults() bitmask decoder
  (shows ALL active violations, e.g. "Force over max; Battery below min").
  parsePacket now sets faultLabels/faultLabel from decodeFaults().

### Verification
- App inline script passes node --check; EXEs rebuilt (Portable + Setup).
- Firmware: edit reviewed; user must rebuild in STM32CubeIDE (no local
  toolchain). Comment block cosmetic mojibake pre-existed.
