# CALCULATIONS — Technical Calculations & Parameter Reference

> **Author:** Jithin Sreenu

Every timing, rate, resolution, CRC, and memory calculation used by the firmware,
with the source constant, formula, and worked example. All values derived from the
code constants (`adc_manager.h`, `adc.c`, `adc_manager.c`, `slave_comm.h`,
`smart_protocol.c`, `thresholds.h`, `FreeRTOSConfig.h`, `main.c`, `usart.c`) and
verified against the bundled HAL headers.

---

## 1. Clock tree

| Step | Setting | Frequency |
|---|---|---|
| MSI oscillator | `RCC_MSIRANGE_4` | 4 MHz |
| MSIK oscillator | `RCC_MSIKRANGE_4` | 4 MHz |
| PLL input | MSI / PLLM(1) | 4 MHz |
| PLL VCO | × PLLN(80) | 320 MHz |
| PLLP / 2 | → SYSCLK | 160 MHz |
| HCLK / PCLK1 / PCLK2 / PCLK3 | div 1 | 160 MHz |
| Flash latency | 4 wait states | — |
| ADC kernel | `ADC_CLK_SOURCE = MSIK`, `ADC_CLK_FREQ = 4 MHz` | 4 MHz |

```
fVCO   = 4 MHz / 1 × 80 = 320 MHz
SYSCLK = 320 MHz / 2    = 160 MHz
```

> Note: the `.ioc` was aligned with the code (`RCC.ADCFreq_Value = 4 MHz`,
> `ADCDACClockSelection = MSIK`, LDO supply, ADC1 + USART2 + GPDMA1 ch0-3
> declared) — CubeMX regeneration still overwrites `adc.c`/`usart.c` with HAL
> skeletons, so the register-level `adc.c` and the DMA MSP code must be restored
> after a regen (see `EDIT_LOG.md` Round 4).

## 2. UART calculations (both USARTs at 115200-8N1)

```
Tbit  = 1/115200 = 8.6806 µs
Tbyte = 10 × Tbit = 86.806 µs
BRR   = 160 MHz / (16 × 115200) = 86.806 → 86
Actual baud = 160 MHz / (16 × 86) = 116,279 bit/s  (+0.936 % error, < 2 % OK)
```

| Packet | Bytes | Transmit time | Period | Duty |
|---|---|---|---|---|
| Telemetry (25 B) | 25 | **2.170 ms** | 10 ms (100 Hz) | **21.7 %** |
| Slave frame (7 B) | 7 | **0.608 ms** | 3.33 ms (3×/10 ms) | 18.2 % per burst |
| Threshold packet (45 B) | 45 | **3.906 ms** | on demand | — |

Link budget at 100 Hz: 2.170 ms busy per 10 ms → 21.7 % of the console link; useful
rate = 2500 B/s (20.0 kbit/s of 115.2 kbit/s).

## 3. ADC timing

```
ADC_SMP_CYCLES = 0 → SMP = 2.5 cycles
Conv/channel   = 2.5 + 12.5 = 15 ADC cycles
Scan (3 ch)    = 45 cycles
DMA block      = 32 scans × 45 = 1440 cycles
Buffer         = 3 × 32 = 96 halfwords (192 B)
```

| Quantity | Formula | fADC = 4 MHz |
|---|---|---|
| Conv/channel | 15 / fADC | 3.750 µs |
| Full scan | 45 / fADC | 11.25 µs |
| DMA block | 1440 / fADC | **360 µs** |
| Block rate | fADC / 1440 | **2,778 Hz** |

**Re-arm model (current code):** the DMA is re-armed **inside the TC ISR**
(`ADC_DMA_Cplt`, adc_manager.c:67-74), so blocks flow continuously at 2,778 Hz;
`ADC_Poll()` (100 Hz) drains and FIR-processes one block per telemetry tick.

Init delays (counter-bounded, adc.c): regulator settle `ADC_REG_DELAY = 5000`
iterations (≈ 20 µs + margin); calibration/ADRDY polls `ADC_POLL_TIMEOUT =
1,600,000` iterations ≈ 10–30 ms. Counter loops are used because `HAL_GetTick()` is
frozen before the scheduler runs.

## 4. ADC → engineering units

```
K = 3.3 / 4095 = 0.80586 mV per count
V = counts × K
```

| Sensor | Scale S | Formula | Per count | Full scale (3.3 V) | @1.65 V |
|---|---|---|---|---|---|
| Force | 300 | N = V × 300 | 0.2418 N | 990 N | 495 N |
| Moment | 60 | Nm = V × 60 = 0.2 × force (same PC0 input) | 0.04835 Nm | 198 Nm | 99 Nm |
| Knee | 27 | deg = V × 27 | 0.02176° | 89.1° | 44.55° |
| Battery | 1.41 | V = Vpin × 1.41 | 1.137 mV | 4.65 V | 2.33 V |
| Valve | — | % = angle_x100 / 100 | 0.01 % | 100 % | 45.00 % |

**Battery divider (3.3 kΩ / 8.2 kΩ):**
```
pin = Vbatt × R2/(R1+R2) = 4.2 × 8.2/11.5 = 2.99 V
BATT_SCALE = (R1+R2)/R2 = 11.5/8.2 = 1.402 → 1.41
```

**Moment relationship:** `MOMENT_SCALE / FORCE_SCALE = 60/300 = 0.2` = 0.20 m lever arm.

## 5. Slave protocol (USART2, 7-byte frames)

```
Frame size = 7 B = 0.608 ms @115200
Delivery   = slave sends ≥ 3 redundant frames per 10 ms → 21 B → 1.823 ms (18.2 %)
Freshness  = 25 ms window − 10 ms cycle = 15 ms late-burst margin
Median ring = last 3 valid angles
Parse latency = last byte → idle detect (≈86.8 µs) → SLAVE_RxEvent → median
              ≈ 0.1–0.3 ms; worst-case valve age ≈ 10.3 ms < 25 ms ✓
```

Parser work is O(n): carry parser consumes ≥ 1 byte per iteration, worst case
64 bytes per idle event, no re-scan growth.

## 6. CRC-16/MODBUS

```
init 0xFFFF; per byte: crc ^= b; 8×: if (crc & 1) crc = (crc>>1) ^ 0xA001 else crc >>= 1
TX little-endian (low byte first)
```

Worked example — 45.00 % slave frame `A5 01 02 94 11`:

| Step | CRC |
|---|---|
| init | `FFFF` |
| after byte 0 (A5) | `FF5A` → 8 shifts `98A3` |
| after byte 1 (01) | `98A2` → 8 shifts `43C5` |
| after byte 2 (02) | `43C7` → 8 shifts `26D3` |
| after byte 3 (94) | `2647` → 8 shifts `FC4C` |
| after byte 4 (11) | `FC5D` → 8 shifts **`E966`** → TX `66 E9` ✓ |

Coverage: slave frame = bytes 0–4; telemetry = bytes 0–22; threshold packet = bytes 0–42.

## 7. FIR filter

```
Taps = 51 (odd → linear phase), cutoff = 25 Hz, Hamming window
fs = ADC block rate = 2,778 Hz
MACs per block = 51 × 3 ch × 32 samples = 4,896
At 100 Hz poll: 489.6 k MACs/s ≈ 0.5–1.0 % CPU @160 MHz
Memory: (65×4 × 2) × 3 channels = 1,560 B
```

## 8. RTOS / scheduler

```
Tick = 1 ms; demoStreamTimer = 10 ms → 100 Hz (auto-started in MX_FREERTOS_Init)
UartCmdTask = priority 24, stack 2,048 B, blocked on uartRxQueue (64 × 1 B)
Timer task stack = 256 words; RTOS heap = 16,384 B (~26 % used)
IRQ priority rule: FreeRTOS-API-safe IRQs need priority ≥ 5 — all peripherals = 5 ✓
```

Frame-build budget: packet build ≈ 1–3 µs + FIR ≈ 10–40 µs → ≪ 1 % of each 10 ms
period. DMA TX occupies 2.17 ms (21.7 %); an extra frame while busy is dropped
(`HAL_BUSY` path, by design).

## 9. Memory budget

| Block | Size |
|---|---|
| adc_dma_buf[96] | 192 B |
| slave_rx_dma_buf[64] | 64 B |
| txFrame[64] | 64 B |
| FIR state (3 × 520 B) | 1,560 B |
| Tasks + timer + queue + TCBs | ≈ 4,370 B |
| **RTOS heap used** | **≈ 4,300 B of 16,384 B (~26 %)** |
| Main stack (boot) | 1,024 B |
| Total SRAM available | 768 KB (+16 KB SRAM4) |

## 10. Boot timing (order of magnitude)

| Stage | Time |
|---|---|
| MSI start + PLL lock | ≈ 60–110 µs |
| Peripherals + USART1 | µs each |
| ADC regulator settle (counter loop) | ≈ 50–150 µs |
| ADC calibration | ≈ 0.1–1 ms |
| ADRDY | µs |
| osKernelStart → first 100 Hz frame | ≈ 2–20 ms after reset |

(No debug markers exist in the current code; boot is verified by the console prompt
and the immediate telemetry stream.)

## 11. Demo mode waveform (no sensors)

```
Period = 1.1 s → 110 frames @100 Hz
force   = 100 + 600·sin(π·phase)          → 100–700 N
moment  = 20·sin(2π·phase)                → ±20 Nm
knee    = 10° (phase ≤ 0.6); 10+50·(phase−0.6)/0.4  → 10–60° ramp
valve   = 30 + 40·phase                   → 30–70 %
battery = 4.20 − t·0.0002                 → −0.2 mV/s discharge from 4.20 V
state   = 0/1/2/3 phase windows
fault   = 0 (demo forces no faults)
```

## 12. End-to-end worked example (one 100 Hz cycle)

Setup: PC0 pot at 1.650 V, PC2 pot at 1.650 V, battery divider 2.99 V (4.2 V pack),
slave frame `A5 01 02 94 11 66 E9` (45.00 %).

```
1. ADC block (360 µs): per-channel mean ≈ 2048 / 2048 / 3712
2. ADC_Poll: FIR → fir_raw = 2048, 2048, 3712
3. Values:  force = 2048×0.80586e-3×300 = 495.1 N
            moment = 2048×0.80586e-3×60 = 99.0 Nm
            knee   = 2048×0.80586e-3×27  = 44.6°
            valve  = 4500/100            = 45.00 % (fresh)
            batt   = 3712×0.80586e-3×1.41 = 4.22 V
4. Faults:  ADC_CheckStuck (avg ≈ 2603 → OK) | THR_CheckTelemetry (if active)
5. Packet:  AA 55 seq | C8 68 (49512) | AE 26 (9902) | 68 11 (4456) |
            2D 00 (45) | A5 01 (421) | 01 | 00 00 | 00.. | CRC bytes 0–22
6. Transmit: 25 B = 2.170 ms via USART1 DMA; sequence++ if not HAL_BUSY
7. Timeline: [0 ms] timer fire → build → [0.03 ms] DMA starts → [2.17 ms] TXC
   → [10 ms] next frame
```

## 13. Full parameter reference

| Constant | Value | Where |
|---|---|---|
| SYSCLK / HCLK / PCLK1/2/3 | 160 MHz | main.c |
| PLL M/N/P/Q/R | 1/80/2/2/2 | main.c |
| UART baud | 115200, 8N1, 16× oversampling | usart.c |
| `ADC_CLK_SOURCE` / `ADC_CLK_FREQ` | MSIK / 4 MHz | adc_manager.h |
| `ADC_SMP_CYCLES` | 0 (2.5 cycles) | adc_manager.h |
| `ADC_NUM_CHANNELS` | 3 | adc_manager.h |
| `ADC_VREF` / `ADC_MAX_COUNTS` | 3.3 V / 4095 | adc_manager.h |
| `SAMPLES_PER_CHANNEL` / `ADC_DMA_BUF_SIZE` | 32 / 96 halfwords | adc_manager.c |
| `ADC_POLL_TIMEOUT` / `ADC_REG_DELAY` | 1,600,000 / 5000 iter | adc.c |
| `FORCE_SCALE` / `MOMENT_SCALE` / `KNEE_SCALE` / `BATT_SCALE` | 300 / 60 / 27 / 1.41 | adc_manager.h |
| `FIR_TAPS` / `FIR_FC` | 51 / 25 Hz | adc_manager.c |
| `SLAVE_SYNC/TYPE/LEN/FRAME_SIZE` | 0xA5 / 0x01 / 2 / 7 | slave_comm.h |
| `SLAVE_DMA_RX_BUF_SIZE` / `SLAVE_FRESH_MS` | 64 / 25 | slave_comm.h |
| `SLAVE_ANGLE_MIN/MAX` / `SLAVE_HIST_DEPTH` | 0/10000 / 3 | slave_comm.h |
| `SMART_PACKET_LEN` / CRC span | 25 B / bytes 0–22 | smart_protocol.c |
| `THR_PACKET_MIN_LEN` / payload | 45 B / 40 B (10×float32) | thresholds.h |
| `STATUS_ADC_STUCK_ZERO/VREF` | 0x4000 / 0x8000 | thresholds.h |
| Telemetry timer | 10 ms (100 Hz), auto-started | app_freertos.c |
| Tick / RTOS heap | 1000 Hz / 16,384 B | FreeRTOSConfig.h |
| Syscall IRQ priority limit | 5 | FreeRTOSConfig.h |
| Main stack (boot) | 1,024 B | linker script |
| SRAM | 768 KB (+16 KB SRAM4) | linker script |

*Formulas are implemented exactly as coded; delays and CPU % are estimates. The
4 vs 16 MHz ADC-clock scenario is the only parameter variance.*
