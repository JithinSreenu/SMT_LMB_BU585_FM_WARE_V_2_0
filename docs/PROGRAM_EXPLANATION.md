# PROGRAM EXPLANATION — How the Firmware Works

> **Author:** Jithin Sreenu

A code-level walkthrough of the STM32U585 gait-sensor firmware: boot sequence,
the ADC/DMA pipeline, the two UART paths, the telemetry packet, fault detection,
the RTOS layout, and the demo/real data modes. Read this after `CONNECTIONS.md`
and before `CALCULATIONS.md`.

---

## 1. Architecture at a glance

```
                         ┌─────────────────────────── FreeRTOS (CMSIS-RTOS v2) ───────────────────────────┐
                         │                                                                                │
  ┌──────────┐  ADC1   ┌────────────┐  360 µs blocks   ┌────────────┐  100 Hz   ┌───────────┐  25 B   ┌────────┐
  │ Sensors  │────────►│ GPDMA1 Ch1 │───────────────►  │ ADC_Poll() │──────────►│ DemoStream │──────►│ USART1 │──► PC
  │ PC0/PC2/ │ (DMA    │ (ISR rearm)│  fir_raw[3][32]  │ FIR + scale│──────────►│ Callback  │ TX DMA │ 115200 │   (25 B
  │ PC4      │  free)  └────────────┘                  └────────────┘  g_values │ (100 Hz)  │        └────────┘    frames)
 └──────────┘                                                                   │
 ┌──────────┐  7 B frames ┌────────────┐  idle event   ┌─────────────┐           │
 │ Slave    │────────────►│ GPDMA1 Ch3 │─────────────► │ SLAVE_RxEvent│────────►│ (median, freshness)
 │ (USART2  │  115200     │ (USART2 RX)│   ~1 ms       │ parser      │ g_slave │
 │  PD6)    │             └────────────┘               └─────────────┘         │
 └──────────┘                                                                   │
 ┌──────────┐  1 byte/IRQ ┌────────────┐   queue       ┌──────────────┐        │
 │ Console  │────────────►│ USART1 RX  │──────────────►│ UartCmdTask  │        │
 │ (USART1  │  IT         │ (ISR)      │ 64 × uint8    │ CLI / binary │◄───────┘
 │  PA10)   │             └────────────┘               └──────────────┘
 └──────────┘
```

Two independent acquisition paths, one 100 Hz consumer (`DemoStreamCallback`):

| Path | Peripheral | Transport | Result |
|---|---|---|---|
| Analog | ADC1 + GPDMA1 Ch1 | continuous DMA blocks | force, moment, knee, battery |
| Slave | USART2 + GPDMA1 Ch3 | idle-line DMA + parser | valve position (median, fresh) |
| Telemetry | USART1 + GPDMA1 Ch0 | TX DMA | 25-byte frame to PC @100 Hz |

## 2. File map

| File | Role |
|---|---|
| `main.c` | Boot, clock/power config, console CLI, LED helpers, UART callbacks |
| `adc.c` | **Register-level** ADC1 init (non-HAL): pins, calibration, scan, DMA ch1 |
| `adc_manager.c` | DMA re-arm ISR, FIR filters, scaling to engineering units, stuck check |
| `fir_filter.c` | 51-tap Hamming low-pass FIR (25 Hz cutoff) |
| `usart.c` | USART1/2 HAL init + MspInit (GPIO, DMA ch0/2/3, NVIC) |
| `slave_comm.c` | USART2 frame parser (carry state machine), median-of-3, freshness |
| `smart_protocol.c` | 25-byte telemetry packet builder + CRC-16/MODBUS |
| `thresholds.c` | 45-byte threshold packet parse + fault-bit checking |
| `app_freertos.c` | RTOS objects, UartCmdTask, DemoStreamCallback (demo waveforms) |
| `crc.c`, `icache.c`, `gpio.c`, `gpdma.c` | CubeMX peripherals (CRC unit, ICACHE, LEDs, DMA priorities) |
| `app_ble.c` | BLE stub — mirrors to UART1 only, no peripheral (placeholder) |

## 3. Boot sequence (`main()`)

```
HAL_Init()                     — SysTick, flash, NVIC grouping
SystemPower_Config()           — PWR_LDO_SUPPLY (LDO rail)
SystemClock_Config()           — MSI 4 MHz → PLL (M=1, N=80, P=2) → 160 MHz;
                                 MSIK 4 MHz enabled for the ADC kernel clock
MX_GPIO_Init()                 — PH6/PH7 LEDs
MX_GPDMA1_Init()               — NVIC priorities only for ch0-3 (IRQ enables
                                  happen later, after each handle exists —
                                  Round-1 hardening against stale-flag HardFault)
MX_ICACHE_Init() / MX_CRC_Init()
MX_USART1_UART_Init()          — console + GPDMA1 ch0 (TX) + USART1 IRQ
MX_ADC1_Init()                 — register-level: pins → DMA ch1 → calibration
                                  → scan(IN1,IN3,IN5) → CONT + DMNGT=10 → ADEN
ADC_Manager_Init()             — FIR init; DMA armed, ADC conversion starts
MX_USART2_UART_Init()          — slave link + ch2 (TX) + ch3 (RX) + IRQs
SLAVE_Init()                   — idle-DMA receive armed (HAL_UARTEx_ReceiveToIdle_DMA)
osKernelInitialize() / MX_FREERTOS_Init()   — queue, 10 ms timer, CLI task
HAL_UART_Receive_IT(&huart1, …)             — console RX byte-by-byte (IRQ)
osKernelStart()                — scheduler; never returns
```

Every init step that can fail (ADC calibration, ADRDY, DMA start) is
**non-fatal**: it logs nothing but lets the system boot, and the telemetry
reports a stuck-zero fault (0x4000) instead of hanging.

## 4. ADC pipeline (the heart of the firmware)

### 4.1 Register-level init (`adc.c`)
CubeMX's HAL `adc.c` was replaced with direct-register code (see the warning
at `adc.c:10` — regeneration overwrites it):

- Pins PC0/PC2/PC4 → analog, `ADC_CHSELR` = CHSEL1|CHSEL3|CHSEL5 (from the table in `adc_manager.h`)
- GPDMA1 Ch1: `DMA_PERIPH_TO_MEMORY`, halfwords, `DMA_NORMAL`, request `ADC1`
- ADC power: exit DEEPPWD → `ADVREGEN` → delay (~20 µs) → `ADCAL` (with timeout)
- `CFGR2 = 0` (async clock from MSIK 4 MHz, DIV1); `SMPR1` per channel (2.5 cycles)
- `CFGR1 = CONT | DMNGT_1` → **continuous conversion, one DMA request after EACH
  conversion** (3 requests per scan) — this is what produces the interleaved
  [ch0][ch1][ch2]×32 layout in `adc_dma_buf`. (`DMNGT_0` would be one request per
  full scan and move only the last channel's value — see the warning in `adc.c`.)

### 4.2 DMA block flow (`adc_manager.c`)
```
ADC scans continuously → DMNGT request → GPDMA1 Ch1 fills adc_dma_buf[96]
→ block complete → ADC_DMA_Cplt ISR → HAL_DMA_Start_IT re-arms for next block
                                      → adc_dma_flag = 1
→ DemoStreamCallback (100 Hz) → ADC_Poll() → flag consumed → ADC_ProcessFilter()
  → FIR each channel → fir_raw[3][32] block average → engineering units
```
Re-arming **inside the ISR** (`adc_manager.c:67-74`) is deliberate: the channel
auto-disables after a NORMAL block, and re-arming from ISR removes the
Abort+Start race of re-arming from the timer task (Round-1 fix). At 4 MHz ADC
clock a block completes every ~360 µs ≪ 10 ms poll period, so no sample is lost.

### 4.3 FIR → units
- 51-tap Hamming low-pass, 25 Hz cutoff, linear phase (see `CALCULATIONS.md` §7)
- Per block: per-channel mean of 32 FIR-filtered samples
- `force = V × 300`, `moment = V × 60` (**same PC0 input** — 0.2 m lever arm),
  `knee = V × 27`, `battery = V × 1.41` (3.3 kΩ/8.2 kΩ divider)

### 4.4 Stuck detection
`ADC_CheckStuck()` averages the whole bank: ≈ 0 V → bit 14 (0x4000),
≈ 3.3 V → bit 15 (0x8000). Kept in `g_values.faultCode`.

## 5. Console path (USART1)

1. `HAL_UART_Receive_IT(&huart1, &rx_byte, 1)` (main.c:140) — one byte per IRQ.
2. ISR → `HAL_UART_RxCpltCallback` → toggles green LED, pushes byte to
   `uartRxQueue` (64 × uint8), re-arms RX. Errors → `HAL_UART_ErrorCallback`
   clears ORE/FE/NE and re-arms (a bus glitch cannot kill the console).
3. `UartCmdTask` (priority normal, 2 KB stack) blocks on the queue:
   - text mode: accumulates into `cmdBuf[128]` until `\r`/`\n`, then
     `ProcessCommand()` — the CLI table (main.c:352-724): `mode`, `demo`,
     `set force/moment/knee/valve/batt/state/fault`, `status`, `show`, `data`,
     `crc`, `dmatest`, `smart`, LED commands, `help`
   - binary mode: when the first byte is `0xA5` it switches to binary
     accumulation; at 45 bytes → `ProcessBinaryThresholdPacket()` (thresholds)
   - every loop iteration also calls `SLAVE_RxService()` so the slave link is
     re-armed even before the first timer tick
4. Output: `UART_SendString` (polling) for CLI text; telemetry goes through
   `UART_SendDMA` (GPDMA1 ch0, `HAL_UART_Transmit_DMA`), dropping a frame
   silently if the link is busy (HAL_BUSY) rather than stalling the 100 Hz
   cadence. `HAL_UART_TxCpltCallback` marks the channel free.

## 6. Slave path (USART2, valve position)

```
Slave (PD6) ── 7-byte frame A5 01 02 LL HH crc_lo crc_hi ──► USART2 RX
  → HAL_UARTEx_ReceiveToIdle_DMA fills slave_rx_dma_buf[64]
  → line idle → HAL_UARTEx_RxEventCallback (main.c:239) → SLAVE_RxEvent(Size)
  → carry parser: leftover bytes kept; scan for 0xA5 sync, TYPE/LEN check,
    CRC-16/MODBUS over bytes 0-4, bounds 0..10000
  → valid angle → pushed into median ring (depth 3) + g_slaveLastValidTick stamp
  → angle_median() published to g_slaveSpoolAngle_x100
```

- **Idle-line DMA** means the callback fires ~1 ms after the last slave byte —
  no waiting for a full 64-byte buffer (`slave_comm.c:17-21`).
- **Median-of-3** filters one corrupt-but-CRC-passing outlier (slave sends
  ≥ 3 redundant frames per 10 ms).
- **Freshness gate** (`adc_manager.c:193`): `ADC_GetValvePercent()` returns 0
  unless a valid frame arrived within `SLAVE_FRESH_MS` (25 ms).
- **Error recovery**: a USART error flags `g_slaveLinkError`; the task-context
  `SLAVE_RxService()` re-arms the idle-DMA receive so a single bus glitch
  cannot kill the link.

## 7. Telemetry packet (`smart_protocol.c`)

`DemoStreamCallback` (100 Hz) reads `g_values` and builds the 25-byte frame:

```
AA 55 seq | force×100 i16 | moment×100 i16 | knee×100 i16 | valve u16
| battery×100 u16 | state u8 | fault u16 | 7×0 | CRC-16/MODBUS (bytes 0-22)
```

Fixed-point ×100 scaling keeps full precision over UART. CRC-16/MODBUS
(0xFFFF/0xA001, little-endian TX) protects every frame. Full layout in
`docs/PROTOCOL.md` §2.

## 8. Thresholds & faults

- PC sends the 45-byte packet `A5 31 … 10×float32 … CRC` (bytes 0-42) over the
  same console USART1; `ProcessBinaryThresholdPacket()` validates CRC, stores
  min/max for force/moment/knee/valve/battery, sets `g_thresholdsActive`.
- Every telemetry cycle, `THR_CheckTelemetry()` compares `g_values` against the
  limits and ORs fault bits 0–13 into `faultCode` (table in `docs/PROTOCOL.md` §5).
- Bits 14/15 are the ADC stuck flags (§4.4) — the only faults that occur with
  no thresholds loaded.

## 9. RTOS layout

| Object | Type | Details |
|---|---|---|
| `demoStreamTimer` | periodic timer, 10 ms | 100 Hz — `DemoStreamCallback`; auto-started at boot (`app_freertos.c:165-169`) |
| `uartRxQueue` | queue, 64 × uint8 | console bytes ISR → task |
| `UartCmdTask` | task, priority normal, 2 KB stack | CLI + binary packets + `SLAVE_RxService()` |
| Tick | SysTick, 1000 Hz | configTICK_RATE_HZ; IRQ priorities ≥ 5 reserved for FreeRTOS-safe ISRs (all peripherals = 5) |
| Heap | heap_4, 16 KB | `configTOTAL_HEAP_SIZE` (~26 % used) |

There is no dedicated ADC task: the DMA ISR does the re-arm, and the 10 ms
timer callback does filter/pack/transmit — everything time-critical is either
ISR or timer context, keeping the CLI task slow-safe.

## 10. Demo vs REAL mode

- `g_mode` (main.h): `MODE_REAL` (default — live ADC) / `MODE_DEMO` (no sensors).
- REAL: `g_values` filled from ADC + slave (§4–6).
- DEMO: `DemoStreamCallback` synthesizes a 1.1 s gait cycle — force
  `100+600·sin(π·phase)`, moment `20·sin(2π·phase)`, knee ramp 10–60°,
  valve 30–70 %, battery `4.20 − t·0.0002`, state windows, fault forced 0
  (app_freertos.c:423-442). Exact waveforms in `docs/DEMO_MODE.md`.
- Either way the 25-byte frame is transmitted at 100 Hz — the dashboard cannot
  tell the difference, which is the point of the demo mode.

## 11. Resilience features (Rounds 1–2 hardening)

- GPDMA IRQ enables moved **after** each handle is fully configured; stale
  DMA flags cleared before arming NVIC (`adc.c:88-98`, `usart.c:317-328`,
  `gpdma.c` comment) — fixes boot-time HardFault from stale GPDMA flags.
- `__enable_irq()` restored on every early-return path in `adc.c`.
- All init/calibration/ADRDY/DMA polls are counter-bounded → no infinite hangs.
- ADC failure is non-fatal; slave link self-recovers via `SLAVE_RxService()`.
- Telemetry TX busy-drops frames instead of blocking the 100 Hz cadence.
- Console backspace/overflow handling; CLI errors return usage text.

## 12. Memory (see `CALCULATIONS.md` §9 for full budget)

| Block | Size |
|---|---|
| `adc_dma_buf[96]` | 192 B |
| `slave_rx_dma_buf[64]` | 64 B |
| FIR state (3 × 520 B) | 1,560 B |
| Task/timer/queue + TCBs | ≈ 4,370 B |
| RTOS heap (heap_4) | 16,384 B (≈ 26 % used) |
| Main stack (boot) | 4 KB (`_Min_Stack_Size`) |

## 13. How to modify / extend

| Change | Where |
|---|---|
| Sensor scales (calibration) | `adc_manager.h` `FORCE_SCALE` etc. |
| ADC pins/channels | `adc_manager.h` `ADC_CH_*` + `adc.c` pin table (keep in sync) |
| Sampling time | `ADC_SMP_CYCLES` / `ADC_SetSampleTime()` |
| FIR cutoff | `ADC_SetFilterCutoff()` |
| Telemetry rate | timer period `app_freertos.c:168` (10 ms = 100 Hz) |
| Packet layout | `smart_protocol.c` + `docs/PROTOCOL.md` |
| New CLI command | `ProcessCommand()` in `main.c` |
| Threshold limits UI | dashboard → 45-byte packet (`thresholds.h`) |
| Slave protocol | `slave_comm.h` constants + parser in `slave_comm.c` |
| New sensor channel | table + index + scale + `docs/CALCULATIONS.md` §4 |

## 14. Golden rules

1. **Never regenerate and ship `adc.c`/`usart.c` blindly** — restore the
   register-level ADC init and the DMA MSP init after any CubeMX regeneration
   (`.ioc` matches the design; the C files are the truth).
2. Keep the DMA re-arm in the ISR (`ADC_DMA_Cplt`) — moving it to task context
   reintroduces the Abort+Start race.
3. Any ISR that touches FreeRTOS APIs must stay at priority ≥ 5
   (`configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`).
4. When adding buffers, mind the 16 KB RTOS heap and 768 KB SRAM budget.
