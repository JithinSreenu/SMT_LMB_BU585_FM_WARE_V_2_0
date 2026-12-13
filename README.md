# STM32B-U585IIOTA02_IDEAL — Prosthetic Knee Telemetry & Master Testbed Firmware

> **Author:** Jithin Sreenu

Firmware for an **STM32U585 (Cortex-M33)** prosthetic knee telemetry and control system running on the ST **B-U585I-IOT02A Discovery kit**. Runs the **production Master (`STM32_MASTER_CONTROLLER`) functional stack** (1 kHz gait control loop, multi-packet Slave protocol, dual-motor commands, ASCII tunnel, AES-256-GCM encryption, and Unified GUI `0xAA 0x57` DMC stream) while keeping all **B-U585I-IOT02A pins and UART ports** unchanged.

- **MCU:** STM32U585AII6Q, 160 MHz, 768 KB SRAM, 2 MB Dual-Bank Flash
- **Board:** ST B-U585I-IOT02A (UM2839)
- **RTOS:** FreeRTOS (CMSIS-RTOS2), 1 ms tick (`demoStreamTimer` @ 1 kHz)
- **Toolchain:** STM32CubeIDE (`arm-none-eabi-gcc`, Makefile build in `Debug/`)

---

## Quick start (3 steps)

1. **Power & Connect:** Plug ST-LINK USB for power + flashing + USART1 Virtual COM console (**115200-8N1**, `PA9/PA10`). Connect Slave DMC UART to **USART3** (`PD8 TX / PD9 RX @ 115200-8N1`).
2. **Flash & Stream:** Telemetry (**25-byte `0xAA 0x55` frames @ 100 Hz**) starts automatically at boot in `MODE_REAL` (live ADC on Arduino header `CN17` `A0–A5`). Without sensors attached, send `mode demo` for a clean 6-phase simulated gait wave, or connect **Prosthetic Telemetry Studio v1.4.0** (Unified mode auto-starts `dmc stream on`).
3. **Verify:** Send `board`, `sm`, `sensors`, or `crypto status` over the console to inspect live board state.

---

## Feature summary

| Feature | Details |
|---|---|
| **Control & Telemetry** | **1 kHz** RTOS control loop (`ADC_Poll` + `SM_Run`), **100 Hz** PC telemetry (`0xAA 0x55`, 25 B plaintext or 31 B AES-256-GCM v2), **20 Hz** interleaved DMC telemetry (`0xAA 0x57`, 25 B) |
| **ADC (`ADC1` Polling)** | 6 channels on `CN17` `A0–A5` (`PC0`, `PC2`, `PC4`, `PC5`, `PA7`, `PB0`), 12-bit hardware-calibrated, per-channel stuck/flatline diagnostics |
| **Knee Sensor Mode** | Switchable via CLI (`knee dual 0\|1`): single-ended `A2` (`PC4`, default) or dual `atan2f(A5, A2)` quadrature |
| **State Machine** | 6-phase clinical gait FSM (`SWING..PRE-SWING`); production defaults `SM_COMBINE_DIRECT` (`lmode 4`) & `SM_MOMENT_DIRECT` (`mmode 3`), switchable at runtime |
| **Slave Link (`USART3`)** | `PD8 TX / PD9 RX` idle-line DMA; `0xA5` frames: `0x01` spool, `0x02` gait state, `0x03` dual cmd (`dmc dual`), `0x05` ext status, `0x10` bidirectional ASCII tunnel (`dmc <cmd>`) |
| **Encryption** | Opt-in **AES-256-GCM** (`crypto.c`, 31 B frames + 19 B hello `A5 5A 10`, HW AES with SW fallback, PSK stored on Flash Bank 2 Page 126) |
| **On-board LEDs** | `PH6` (`LED_RED`) and `PH7` (`LED_GREEN`) active-low (`GPIO_PIN_RESET = ON`) |

---

## Key pin map (`B-U585I-IOT02A`)

| Function | MCU Pin | Board Connector / Role |
|---|---|---|
| Force / Load Cell 1 (`ADC1_IN1`) | `PC0` | Arduino `CN17` **A0** |
| Moment / Load Cell 2 (`ADC1_IN3`) | `PC2` | Arduino `CN17` **A1** |
| Knee Angle (`ADC1_IN13`) | `PC4` | Arduino `CN17` **A2** |
| Analog Valve Backup (`ADC1_IN14`) | `PC5` | Arduino `CN17` **A3** (used if `USART3` slave stale) |
| Battery Sense (`ADC1_IN12`) | `PA7` | Arduino `CN17` **A4** |
| Extra / Dual-Knee B (`ADC1_IN15`) | `PB0` | Arduino `CN17` **A5** (`atan2f` ch B when `knee dual 1`) |
| PC Console / Telemetry (`USART1`) | `PA9` TX / `PA10` RX | ST-LINK VCP / header @ 115200-8N1 |
| Slave DMC Link (`USART3`) | `PD8` TX / `PD9` RX | Inter-board UART @ 115200-8N1 |
| Status LEDs | `PH6` RED / `PH7` GREEN | Active-low (`GPIO_PIN_RESET = ON`) |

---

## Documentation index

| Document | Content |
|---|---|
| [`OPERATION_MANUAL.md`](OPERATION_MANUAL.md) | **Operation Manual** — setup, Studio v1.4.0 guide, CLI commands, encryption, troubleshooting |
| [`CHANGE_MANUAL.md`](CHANGE_MANUAL.md) | **Change Manual** — full delta from base IDEAL firmware to production-ported testbed |
| [`CODE_EDIT_MANUAL.md`](CODE_EDIT_MANUAL.md) | **Code Edit Manual** — "Where Do I Edit...?" quick lookup + step-by-step developer recipes |
| [`CHANGELOG.md`](CHANGELOG.md) | Chronological change log (`2026-08` through `2026-12-13`) |
| [`ADC_Pin_Guide.md`](ADC_Pin_Guide.md) | STM32U585 pin-to-`ADC_CHANNEL_x` mapping & HAL ADC rules |
| [`docs/PROTOCOL.md`](docs/PROTOCOL.md) | Frame formats (`0xAA 0x55`, `0xAA 0x57`, `0xA5`, `0x31/0x32`, AES-GCM v2) & CLI reference |
| [`docs/CONNECTIONS.md`](docs/CONNECTIONS.md) | Complete bench wiring reference (`USART1`, `USART3`, `A0–A5`, power) |
| [`docs/OPERATING_GUIDE.md`](docs/OPERATING_GUIDE.md) | Bench bring-up walkthrough (no hardware / pots / full harness) |
| [`docs/CRYPTO.md`](docs/CRYPTO.md) | AES-256-GCM cryptography specification & HW/SW fallback design |
| [`docs/CRYPTO_BENCH.md`](docs/CRYPTO_BENCH.md) | Step-by-step encryption bench test procedure |
| [`docs/CALIBRATION.md`](docs/CALIBRATION.md) | Sensor calibration, scale/offset coefficients & flash persistence |
| [`docs/CALCULATIONS.md`](docs/CALCULATIONS.md) | Timing, rate, resolution, CRC-16, and memory math |
| [`docs/TESTING.md`](docs/TESTING.md) | Bench acceptance procedures |
| [`docs/PROGRAM_EXPLANATION.md`](docs/PROGRAM_EXPLANATION.md) | Deep-dive architecture & RTOS data flow |
