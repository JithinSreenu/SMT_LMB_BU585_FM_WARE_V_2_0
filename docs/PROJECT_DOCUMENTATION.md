# Prosthetic Knee Telemetry Firmware — Complete Documentation

> **Author:** Jithin Sreenu

> [!IMPORTANT] Legacy reference — superseded in places
> This document was written before Rounds 1–2 of the firmware rework
> (GPDMA fix + 7-byte slave protocol + 100 Hz auto-stream). **Where it conflicts
> with the files below, the files win:**
> - `docs/PROTOCOL.md` — current 7-byte slave frame, 25-byte telemetry layout, CLI
> - `docs/CONNECTIONS.md` — current wiring (battery divider 3.3k/8.2k, slave on PD6)
> - `docs/CALIBRATION.md` — current scales (`BATT_SCALE = 1.41`, demo battery 4.2 V)
> - `docs/CALCULATIONS.md` — clock/ADC/UART/FIR calculations
> - `docs/TESTING.md` — bench test procedures
> - `docs/DEMO_MODE.md`, `docs/OPERATING_GUIDE.md` — demo & operating paths
> - `EDIT_LOG.md` — Round 1 (GPDMA/ADC hardening) and Round 2 (slave/demo) changes
>
> Notable known-stale content in THIS file: telemetry format sections describing
> a floating-point/old packet layout, old battery scale (×5 / 12 V), old demo
> battery start, boot debug markers M1/M2 (removed), and pre-Round-1 recovery
> paths, **ADC pins (this file uses PA0/PA1/PA3 = IN1/IN2/IN4; the firmware now reads
> PC0/PC2/PC4 = IN1/IN3/IN5 on Arduino header A0/A1/A2 - see docs/CONNECTIONS.md)**,
> and the **boot default (this file assumes MODE_DEMO; the firmware now boots into
> MODE_REAL)**. Keep this file for architecture history; consult the list above
> for the current truth.

**Project:** STM32B-U585IIOTA02_IDEAL  
**MCU:** STM32U585AIIxQ (Cortex-M33 @ 160 MHz)  
**Board:** B-U585I-IOT02A  
**Toolchain:** STM32CubeIDE + ARM GCC (GNU Tools for STM32 13.3.rel1)  
**RTOS:** FreeRTOS 11.2.0 via CMSIS-RTOS v2  
**Last Updated:** July 2026 (banner added — see supersession list above)

---

## Table of Contents

1. [Project Overview](#1-project-overview)
2. [Hardware Setup](#2-hardware-setup)
3. [System Block Diagram](#3-system-block-diagram)
4. [Project File Structure](#4-project-file-structure)
5. [System Startup & Initialisation](#5-system-startup--initialisation)
6. [RTOS Objects (Tasks, Queues, Timers)](#6-rtos-objects)
7. [File-by-File Reference](#7-file-by-file-reference)
   - [main.h](#71-mainh)
   - [main.c](#72-mainc)
   - [smart_protocol.h / .c](#73-smart_protocolh--c)
   - [adc.h / adc.c](#74-adch--adcc)
   - [adc_manager.h / adc_manager.c](#75-adc_managerh--adc_managerc)
   - [thresholds.h / thresholds.c](#76-thresholdsh--thresholdsc)
   - [usart.h / usart.c](#77-usarth--usartc)
   - [app_freertos.h / app_freertos.c](#78-app_freertosh--app_freertosc)
   - [app_ble.c](#79-app_blec)
   - [Other CubeMX-Generated Files](#710-other-cubemx-generated-files)
8. [Protocol Specification](#8-protocol-specification)
   - [Smart Protocol (Telemetry 25-byte Packet)](#81-smart-protocol-telemetry-data)
   - [Threshold Packet (Dashboard → MCU)](#82-threshold-packet-dashboard--mcu)
9. [CLI Command Reference](#9-cli-command-reference)
10. [Data Flow](#10-data-flow)
11. [How to Modify / Extend](#11-how-to-modify--extend)
12. [Known Issues & Troubleshooting](#12-known-issues--troubleshooting)

---

## 1. Project Overview

This firmware runs on an STM32U585 microcontroller mounted on a B-U585I-IOT02A Discovery board. Its purpose is to:

1. **Read analog sensors** (load cell, hall-effect sensors) on PA0–PA3 using the ADC
2. **Convert raw voltages** into engineering values (force, moment, knee angle, valve %, battery V)
3. **Send telemetry** to a PC dashboard over USART1 (115200 baud) using a custom binary protocol
4. **Accept commands** from a serial terminal (CLI) or from the PC dashboard
5. **Enforce safety thresholds** — if any sensor value exceeds a configurable limit, a fault code is inserted into the telemetry stream

The system has two operating modes:
- **DEMO mode** (default) — generates synthetic sine-wave data for testing the dashboard
- **REAL mode** — reads live ADC values from the connected sensors

---

## 2. Hardware Setup

### Required connections

| STM32 Pin | Signal | Connect to |
|-----------|--------|------------|
| PA0 | ADC1_IN1 | Load cell / force sensor (0–3.3 V) |
| PA1 | ADC1_IN2 | Hall-effect sensor 1 — knee angle (0–3.3 V) |
| PA2 | ADC1_IN3 | Hall-effect sensor 2 — spool/valve position (0–3.3 V) |
| PA3 | ADC1_IN4 | Battery voltage through voltage divider (0–3.3 V) |
| PA9 | USART1_TX | ST-Link VCP TX (or USB-serial RX) |
| PA10 | USART1_RX | ST-Link VCP RX (or USB-serial TX) |
| PH6 | GPIO output | Red LED (active LOW — RESET = ON) |
| PH7 | GPIO output | Green LED (active LOW — RESET = ON) |

### Power
- The B-U585I-IOT02A board is powered via USB (ST-Link USB port)
- SMPS supply mode is configured via `HAL_PWREx_ConfigSupply(PWR_SMPS_SUPPLY)`

### Default jumper/switch settings
- JP1 (IDD): closed
- JP2 (VDD_USB): closed for USB VCP
- SW1 (BOOT0): 0 (Flash boot)
- SW2 (NRST): not used

---

## 3. System Block Diagram

```
====================================================================================================================
  PROSTHETIC KNEE TELEMETRY SYSTEM — COMPLETE SYSTEM BLOCK DIAGRAM
====================================================================================================================

                          ┌─────────────────────────────────────────────────────────────────┐
                          │                      PHYSICAL HARDWARE                         │
                          └─────────────────────────────────────────────────────────────────┘

  ┌───────────────────────────────────────────────────────────────────────────────────────────────────────────────┐
  │                                                MASTER BOARD                                                │
  │                                            STM32U585 (Cortex-M33)                                          │
  │                                                                                                             │
  │  ┌───────────────────────────────────────────────────────────────────────────────────────────────────────┐   │
  │  │                                              ADC1                                                     │   │
  │  │  ┌──────────────┐  ┌──────────────┐  ┌──────────────┐  ┌───────────────────────────────────────┐     │   │
  │  │  │  PA0 - IN1   │  │  PA1 - IN2   │  │  PA3 - IN4   │  │  CHSELR = CH1 | CH2 | CH4              │     │   │
  │  │  │  Force       │  │  Knee Angle  │  │  Battery     │  │  CONT=1, DMNGT=3, SMP=2.5 cyc           │     │   │
  │  │  │  Sensor      │  │  Sensor      │  │  Divider     │  │  CLK = MSIK @ 4 MHz                     │     │   │
  │  │  │  (Load Cell) │  │  (Pot/Encoder│  │  (x2 Divider)│  │  Scan Rate: 88.9 kHz/ch                 │     │   │
  │  │  └──────┬───────┘  └──────┬───────┘  └──────┬───────┘  │  32 samples/ch/DMA cycle = 360 us        │     │   │
  │  │         │                 │                 │          └───────────────────────────────────────┘     │   │
  │  │         ▼                 ▼                 ▼                                                       │   │
  │  │    ┌─────────────────────────────────────────────┐                                                  │   │
  │  │    │  GPDMA1_Channel1 — ADC1 → adc_dma_buf[96]  │  ←── NORMAL mode, re-armed in callback           │   │
  │  │    │  SRC = ADC1_DR (fixed), DST = RAM (incr)    │                                                  │   │
  │  │    │  Width = 16-bit (halfword)                  │                                                  │   │
  │  │    └────────────────────┬────────────────────────┘                                                  │   │
  │  │                         │ DMA TC interrupt                                                            │   │
  │  │                         ▼                                                                             │   │
  │  │    ┌──────────────────────────────────────────────────────────────────────┐                           │   │
  │  │    │  ADC_DMA_Cplt() — ISR context                                       │                           │   │
  │  │    │  1. ADC_ProcessFilter() for each of 3 channels:                     │                           │   │
  │  │    │     a. De-interleave: adc_dma_buf[ch], [ch+3], [ch+6]...            │                           │   │
  │  │    │     b. FIR_Update() × 32 samples per channel (51-tap Hamming LP)    │                           │   │
  │  │    │     c. Average 32 filtered values: fir_raw[ch] = average            │                           │   │
  │  │    │  2. HAL_DMA_Abort() → HAL_DMA_Start_IT() — re-arm DMA              │                           │   │
  │  │    └────────────────────┬────────────────────────────────────────────────┘                           │   │
  │  │                         │ fir_raw[0..2] updated every 360 us                                         │   │
  │  │                         ▼                                                                             │   │
  │  │                    ┌──────────┐  ┌──────────┐  ┌──────────┐                                         │   │
  │  │                    │fir_raw[0]│  │fir_raw[1]│  │fir_raw[2]│                                         │   │
  │  │                    │  Force   │  │  Knee    │  │ Battery  │                                         │   │
  │  │                    └────┬─────┘  └────┬─────┘  └────┬─────┘                                         │   │
  │  │                         │             │             │                                               │   │
  │  └─────────────────────────┼─────────────┼─────────────┼───────────────────────────────────────────────┘   │
  │                            │             │             │                                                  │
  │  ┌─────────────────────────┼─────────────┼─────────────┼───────────────────────────────────────────────┐   │
  │  │                         │             │             │                   USART1                       │   │
  │  │                         │             │             │     ┌──────────────────────────────────┐      │   │
  │  │                         │             │             │     │  PA9 — TX (DMA, GPDMA1_Ch0)       │      │   │
  │  │                         │             │             │     │  PA10 — RX (Interrupt, 1 byte)     │      │   │
  │  │                         ▼             ▼             ▼     │  115200 8N1, no flow control       │      │   │
  │  │                    ┌────────────────────────────────┐    └────────────────┬─────────────────┘      │   │
  │  │                    │ DemoStreamCallback() — Timer     │                   │                        │   │
  │  │                    │ Called periodically (~30 Hz)     │                   │                        │   │
  │  │                    │                                  │                   ▼                        │   │
  │  │                    │  MODE_REAL:                      │    ┌──────────────────────────────┐        │   │
  │  │                    │    ADC_GetForce_N()   = fir_raw  │    │   PC Dashboard (Laptop)       │        │   │
  │  │                    │    ADC_GetMoment_Nm() = fir_raw  │    │   USB ↔ UART Bridge           │        │   │
  │  │                    │    ADC_GetKneeAngle() = fir_raw  │    │   Receives 25-byte telemetry   │        │   │
  │  │                    │    ADC_GetBattery_V() = fir_raw  │    │   Sends threshold packets      │        │   │
  │  │                    │    ADC_GetValvePercent() = slave  │    └──────────────────────────────┘        │   │
  │  │                    │    ADC_CheckStuck() — diag       │                                          │   │
  │  │                    │                                  │                                          │   │
  │  │                    │  MODE_DEMO:                      │                                          │   │
  │  │                    │    Synthetic gait cycle (1.1 s)  │                                          │   │
  │  │                    │    Sinusoid force, ramp knee     │                                          │   │
  │  │                    │                                  │                                          │   │
  │  │                    │  THR_CheckTelemetry()            │                                          │   │
  │  │                    │  SmartProtocol_BuildPacket()     │                                          │   │
  │  │                    │  UART_SendDMA(txFrame, len)      │                                          │   │
  │  │                    └────────────────────────────────┘                                           │   │
  │  └──────────────────────────────────────────────────────────────────────────────────────────────────┘   │
  │                                                                                                         │
  │  ┌──────────────────────────────────────────────────────────────────────────────────────────────────┐   │
  │  │                                              USART2                                              │   │
  │  │  ┌──────────────────────────────────────────────────────────────────────────────────────────┐   │   │
  │  │  │  PD5 — TX (DMA, GPDMA1_Ch2, NORMAL)                                                     │   │   │
  │  │  │  PD6 — RX (DMA, GPDMA1_Ch3, NORMAL, re-armed in SLAVE_RxCplt)                           │   │   │
  │  │  │  115200 8N1, no flow control                                                             │   │   │
  │  │  │                                                                                           │   │   │
  │  │  │  ┌─────────────────┐    DMA RX complete    ┌────────────────────────────┐                 │   │   │
  │  │  │  │  DMA writes      │─────── IRQ ─────────▶│  SLAVE_RxCplt() (ISR)      │                 │   │   │
  │  │  │  │  slave_rx_dma_buf│                      │  1. SLAVE_ScanDMA()         │                 │   │   │
  │  │  │  │  [64 bytes]      │                      │     For i in 0..59:         │                 │   │   │
  │  │  │  │                   │                      │       if buf[i]==0xA5:     │                 │   │   │
  │  │  │  │                   │                      │         SLAVE_ParseFrame() │                 │   │   │
  │  │  │  │                   │                      │  2. Re-arm:                │                 │   │   │
  │  │  │  │                   │                      │     HAL_UART_Receive_DMA() │                 │   │   │
  │  │  │  │                   │                      │     (retry on fail)        │                 │   │   │
  │  │  │  └─────────────────┘                       └────────────┬───────────────┘                 │   │   │
  │  │  │                                                         │ g_slaveSpoolAngle_x100            │   │   │
  │  │  │                                                         ▼ g_slaveDataValid                   │   │   │
  │  │  │                                                      ┌─────┐                                │   │   │
  │  │  │                                                      │Global│                                │   │   │
  │  │  │                                                      │Shared│                                │   │   │
  │  │  │                                                      │ Var  │                                │   │   │
  │  │  │                                                      └──┬──┘                                │   │   │
  │  │  │                                                         │                                    │   │   │
  │  │  │                                                         ▼ (read by task context)              │   │   │
  │  │  │                                                    ADC_GetValvePercent()                     │   │   │
  │  │  └──────────────────────────────────────────────────────────────────────────────────────────┘   │   │
  │  │                                                                                                   │   │
  │  │  ┌──────────────────────────────────────────────────────────────────────────────────────────┐   │   │
  │  │  │  5-BYTE FRAME PROTOCOL (Slave → Master)                                                  │   │   │
  │  │  │                                                                                           │   │   │
  │  │  │    Byte 0:  0xA5 (Sync)                                                                   │   │   │
  │  │  │    Byte 1:  Spool Angle Low Byte  (uint16 x 100)                                         │   │   │
  │  │  │    Byte 2:  Spool Angle High Byte                                                         │   │   │
  │  │  │    Byte 3:  CRC-16/MODBUS Low Byte  (poly 0x8005, init 0xFFFF)                           │   │   │
  │  │  │    Byte 4:  CRC-16/MODBUS High Byte                                                       │   │   │
  │  │  └──────────────────────────────────────────────────────────────────────────────────────────┘   │   │
  │  └──────────────────────────────────────────────────────────────────────────────────────────────────┘   │
  └───────────────────────────────────────────────────────────────────────────────────────────────────────────┘


  ┌───────────────────────────────────────────────────────────────────────────────────────────────────────────┐
  │                                              SLAVE BOARD                                                 │
  │                                       Motor Controller (Unknown MCU)                                      │
  │                                                                                                           │
  │  ┌──────────────────────────────────────────────────────────────────────────────────────────────────┐   │
  │  │                                                                                                   │   │
  │  │  Reads: Spool Valve Position Sensor (potentiometer / hall effect)                                │   │
  │  │                                                                                                   │   │
  │  │  Builds: 5-byte frame every control cycle:                                                       │   │
  │  │    [0xA5][angle_L][angle_H][CRC_L][CRC_H]                                                        │   │
  │  │                                                                                                   │   │
  │  │  Transmits via: USART (connected to Master PD6/RX)                                                │   │
  │  │  Baud rate: 115200 (must match Master's SLAVE_UART_BAUD)                                         │   │
  │  │                                                                                                   │   │
  │  │  Receives: Commands from Master via USART (optional, for future control)                          │   │
  │  └──────────────────────────────────────────────────────────────────────────────────────────────────┘   │
  └───────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

### Power Supply

```
  ┌───────────┐
  │ Battery   │
  │ 11.1-16.8V│
  │ (3S LiPo) │
  └─────┬─────┘
        │
        ├───────────────────► Voltage Divider (R1:R2 = 4:1) ──► PA3 (ADC1_IN4 — Battery Monitor)
        │
        └──► 3.3V Regulator ──► VDD (STM32U585 + Sensors)
```

### Data Flow Summary — By Priority

**HIGHEST PRIORITY** (GPDMA1_Ch1_IRQn — prio 5)  
Every **360 µs**:
- ADC1 completes 96 conversions (3 ch x 32)
- DMA TCIF → `ADC_DMA_Cplt()` → FIR filter all 96 samples (4,896 MACs, ~245 µs)
- Re-arm DMA for next 96 conversions

**MEDIUM PRIORITY** (USART2 / GPDMA1_Ch3_IRQn — prio 5)  
Every **64 bytes received (~5.6 ms @ 115200)**:
- `SLAVE_RxCplt()` → Scan 64-byte buffer for valid 0xA5 sync frames
- Validate CRC-16, extract spool angle → Re-arm DMA

**LOW PRIORITY** (USART1_IRQn — prio 5 / Timer Task — prio Normal)  
Every **30 Hz (33 ms)**:
- `DemoStreamCallback()` → read sensors, build 25-byte packet, send via USART1 TX DMA

**BACKGROUND** (UartCmdTask — prio Normal)  
- Block on `uartRxQueue`, process CLI or binary threshold packets

### Telemetry Packet Format (SmartProtocol, 25 bytes — Master → PC)

```
┌──────┬──────┬──────┬──────┬──────┬──────┬──────┬──────┬──────┬──────┬──────┬─────┬──────┬──────┬──────┐
│ Sync │ Len  │ Seq  │  Force (float, 4 bytes)    │  Moment (float, 4 bytes)  │Knee  │...   │CRC-16│
│ 0xAA │ 0x19 │   n  ├──────┬──────┬──────┬──────┼──────┬──────┬──────┬──────┤Angle │      │ 2 b  │
│  1b  │  1b  │  1b  │  b0  │  b1  │  b2  │  b3  │  b0  │  b1  │  b2  │  b3  │ 4b   │ 4b   │ 2b   │
└──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┴──────┘
```

Fields: Force(N) | Moment(Nm) | KneeAngle(deg) | ValvePos(%) | Battery(V) | State | Fault

### FIR Filter Specification

| Parameter      | Value                                    |
|----------------|------------------------------------------|
| Filter type    | Low-pass, Finite Impulse Response (FIR)  |
| Window         | Hamming (0.54 - 0.46*cos(2pin/(N-1)))   |
| Taps           | 51 (odd → linear phase)                  |
| Cutoff         | 25 Hz (adjustable via ADC_SetFilterCutoff()) |
| Sampling rate  | 2,778 Hz (88.9 kHz / 32 samples)         |
| Architecture   | Direct-form convolution, circular delay line |
| Instances      | 3 (one per ADC channel)                  |

### Hardware Pin Map (STM32U585)

| Pin  | Port   | Function    | Connected To                     |
|------|--------|-------------|----------------------------------|
| PA0  | GPIOA  | ADC1_IN1    | Force sensor (load cell amp)     |
| PA1  | GPIOA  | ADC1_IN2    | Knee angle sensor                |
| PA3  | GPIOA  | ADC1_IN4    | Battery voltage divider           |
| PA9  | GPIOA  | USART1_TX   | USB-serial → PC Dashboard        |
| PA10 | GPIOA  | USART1_RX   | USB-serial ← PC Dashboard        |
| PD5  | GPIOD  | USART2_TX   | Slave Board (motor control)      |
| PD6  | GPIOD  | USART2_RX   | Slave Board (motor control)      |

### Interrupt & DMA Channel Map

| IRQ Handler            | Priority | DMA Channel  | Purpose                            |
|------------------------|----------|--------------|------------------------------------|
| GPDMA1_Ch0_IRQHandler  | 5        | GPDMA1_Ch0   | USART1 TX (telemetry to PC)        |
| GPDMA1_Ch1_IRQHandler  | 5        | GPDMA1_Ch1   | ADC1 → adc_dma_buf (sensor data)   |
| GPDMA1_Ch2_IRQHandler  | 5        | GPDMA1_Ch2   | USART2 TX (commands to slave)      |
| GPDMA1_Ch3_IRQHandler  | 5        | GPDMA1_Ch3   | USART2 RX (slave spool angle)      |
| USART1_IRQHandler      | 5        | —            | USART1 RX (CLI bytes)              |
| USART2_IRQHandler      | 5        | —            | USART2 events (idle, error)        |
| SysTick_Handler        | 15       | —            | FreeRTOS system tick               |

### Firmware Module Dependencies

```
┌─────────────┐     ┌─────────────────┐     ┌─────────────────┐
│  adc.c      │────▶│  adc_manager.c  │────▶│  app_freertos.c │
│  (register  │     │  (DMA + FIR)    │     │  (RTOS + Timer) │
│   level)    │     │                 │     │                 │
└─────────────┘     └─────────────────┘     └─────────────────┘
                              │                        │
                              ▼                        ▼
                     ┌─────────────────┐     ┌──────────────────┐
                     │  fir_filter.c   │     │  slave_comm.c    │
                     │  (51-tap LP)    │     │  (USART2 proto)  │
                     └─────────────────┘     └──────────────────┘
                                                     │
                                                     ▼
                                            ┌─────────────────┐
                                            │  usart.c         │
                                            │  (USART1 + USART2 │
                                            │   + DMA config)  │
                                            └─────────────────┘
```

### Boot Sequence

```
Step 1:  SystemInit() — STM32U5 HAL init, clock tree
Step 2:  MX_GPIO_Init() — GPIOs (default CubeMX)
Step 3:  MX_ADC1_Init() — ADC1 register-level:
         - GPIO analog pins x 3 (PA0, PA1, PA3)
         - GPDMA1_Ch1 init (ADC1 → memory)
         - DEEPPWD clear, regulator on, calibrate
         - CHSELR, SMPR1, CFGR1 (CONT + DMNGT=3)
         - ADEN, wait ADRDY
Step 4:  MX_USART1_UART_Init() — PC dashboard UART
Step 5:  MX_USART2_UART_Init() — Slave UART
Step 6:  ADC_Manager_Init() — Start ADC pipeline:
         - Set XferCpltCallback = ADC_DMA_Cplt
         - ADC_InitFilter() — design 3x FIR filters
         - HAL_DMA_Start_IT() — begin ADC→DMA transfers
         - Set ADSTART — continuous conversions
Step 7:  SLAVE_Init() — Begin USART2 DMA reception
Step 8:  MX_FREERTOS_Init() — Create RTOS objects
Step 9:  osKernelStart() — FreeRTOS scheduler starts
```

### Error Recovery Paths (post-fix)

| Failure Condition                    | Recovery Action                                      |
|--------------------------------------|------------------------------------------------------|
| ADC calibration timeout              | `Error_Handler()` (adc.c:140)                        |
| ADC ready timeout                    | `Error_Handler()` (adc.c:159)                        |
| ADC disable timeout                  | `Error_Handler()` (adc.c:182)                        |
| ADC re-enable timeout                | `Error_Handler()` (adc.c:190)                        |
| USART2 DMA RX re-arm fail            | `SLAVE_Init()` retry (slave_comm.c:121)              |
| USART2 TX busy (concurrent)          | Silently skip (slave_comm.c:143-144)                 |
| NaN in FIR coeffs (bad config)       | Clamped to safe range (fir_filter.c:62-63)           |
| USART2 init/IRQ/DMA init failure     | HAL `Error_Handler()`                                |

### Sample Rate & Timing Summary

| Parameter           | Value                                |
|---------------------|--------------------------------------|
| ADC clock           | 4.000 MHz (MSIK)                    |
| SMP + conv          | 2.5 + 12.5 = 15 cycles per channel |
| Scan rate           | 4 MHz / (15 x 3) = 88.9 kHz/ch     |
| DMA cycle           | 32 x 3 = 96 samples = 360 us       |
| FIR processing      | 96 x 51 = 4,896 MACs = ~245 us     |
| FIR decimated fs    | 88.9 kHz / 32 = 2,778 Hz           |
| FIR cutoff          | 25 Hz                              |
| Slave baud          | 115,200 bps = 11,520 bytes/sec     |
| Slave DMA period    | 64 bytes / 11,520 Bps = 5.56 ms    |
| Telemetry rate      | ~30 Hz (33 ms, configurable)        |

---

## 4. Project File Structure

```
STM32B-U585IIOTA02_IDEAL/
│
├── Core/                          ← Application code (CubeMX user area)
│   ├── Inc/                       ← Header files
│   │   ├── main.h                 ← LED defines, MODE_DEMO/REAL, global externs
│   │   ├── adc.h                  ← ADC1 handle extern, MX_ADC1_Init()
│   │   ├── adc_manager.h          ← Channel mapping, scale constants, ADC API
│   │   ├── smart_protocol.h       ← TelemetryValues_t struct, BuildPacket()
│   │   ├── thresholds.h           ← Threshold struct, packet parser API
│   │   ├── app_freertos.h         ← RTOS task/queue handles, MX_FREERTOS_Init()
│   │   ├── usart.h                ← UART handle extern, MX_USART1_UART_Init()
│   │   ├── crc.h / gpdma.h /
│   │   │   gpio.h / icache.h      ← CubeMX-generated peripheral headers
│   │   ├── FreeRTOSConfig.h       ← FreeRTOS kernel config (heap size, priorities)
│   │   ├── stm32u5xx_hal_conf.h   ← HAL module enable/disable
│   │   └── stm32u5xx_it.h        ← IRQ handler prototypes
│   │
│   ├── Src/                       ← Source files
│   │   ├── main.c                 ← Entry point, CLI, LED control, UART helpers
│   │   ├── adc.c                  ← ADC1 low-level register init (4-ch scan)
│   │   ├── adc_manager.c          ← DMA-driven circular sampling + averaging
│   │   ├── smart_protocol.c       ← 25-byte packet builder + CRC-16/MODBUS
│   │   ├── thresholds.c           ← Threshold packet parser + value checker
│   │   ├── app_freertos.c         ← RTOS: task, queue, timer, streaming logic
│   │   ├── app_ble.c              ← BLE stub (placeholder for future)
│   │   ├── usart.c                ← USART1 init @115200 + DMA TX config
│   │   ├── stm32u5xx_it.c        ← IRQ handlers (DMA, USART)
│   │   ├── stm32u5xx_hal_msp.c   ← HAL MSP init (PendSV priority)
│   │   ├── gpdma.c / gpio.c /
│   │   │   crc.c / icache.c       ← CubeMX-generated peripheral init
│   │   ├── sensor.c               ← FUTURE ADC code (entirely commented out)
│   │   ├── syscalls.c / sysmem.c  ← Newlib stubs (_sbrk, _write, etc.)
│   │   ├── system_stm32u5xx.c    ← SystemInit, clock update
│   │   └── test.c                 ← STALE duplicate of main.c (excluded from build)
│   │
│   └── Startup/
│       └── startup_stm32u585aiixq.s  ← Reset vector, weak default handlers
│
├── Drivers/                       ← STM32Cube HAL + CMSIS
│   └── STM32U5xx_HAL_Driver/
│       └── Src/                   ← ~30 HAL .c files (hal_uart, hal_dma, etc.)
│
├── Middlewares/
│   └── Third_Party/
│       ├── FreeRTOS/              ← FreeRTOS kernel 11.2.0
│       └── CMSIS/                 ← CMSIS-RTOS v2 API
│
├── Debug/                         ← Build artifacts (makefile, .elf, .hex, .bin, .map)
│
├── STM32B-U585IIOTA02_IDEAL.ioc   ← CubeMX project file (pinout, clock, peripherals)
├── STM32U585AIIXQ_FLASH.ld        ← Linker script (Flash: 2 MB, RAM: 768 KB)
└── STM32U585AIIXQ_RAM.ld         ← RAM-only linker script (for debug)
```

### Files you should edit vs files CubeMX regenerates

| Edit freely | CubeMX regen will overwrite | Don't touch |
|-------------|---------------------------|-------------|
| `Core/Inc/adc_manager.h` | `Core/Inc/main.h` (only `USER CODE` sections) | `Drivers/*` |
| `Core/Inc/thresholds.h` | `Core/Inc/usart.h` (only `USER CODE` sections) | `Middlewares/*` |
| `Core/Inc/smart_protocol.h` | `Core/Inc/adc.h` (only `USER CODE` sections) | `Debug/*` |
| `Core/Src/main.c` (USER CODE only) | `Core/Src/gpio.c` | `Core/Startup/*.s` |
| `Core/Src/adc.c` | `Core/Src/usart.c` (USER CODE only) | |
| `Core/Src/adc_manager.c` | `Core/Src/gpdma.c` | |
| `Core/Src/thresholds.c` | `Core/Src/stm32u5xx_it.c` | |
| `Core/Src/smart_protocol.c` | | |
| `Core/Src/app_freertos.c` (USER CODE only) | | |
| `Core/Src/app_ble.c` | | |

**Important:** CubeMQ inserts `/* USER CODE BEGIN ... */` and `/* USER CODE END ... */` markers. Code written between these markers is preserved across CubeMX regeneration. Code outside them will be lost.

---

## 5. System Startup & Initialisation

The boot sequence is:

```
Power-on reset
  → startup_stm32u585aiixq.s
      → Copy .data from Flash to RAM
      → Zero .bss
      → Call SystemInit()       (FPU enable, vector table relocate)
      → Call main()
```

### `main()` — Line 121 of main.c

```
main()
│
├── HAL_Init()                   ← Configure SysTick as HAL tick (1 ms)
├── SystemPower_Config()         ← SMPS supply mode
├── SystemClock_Config()         ← PLL 160 MHz from MSI
│
├── MX_GPIO_Init()               ← PH6, PH7 as push-pull outputs (LEDs OFF → RESET)
├── MX_GPDMA1_Init()             ← Enable GPDMA1 clock, set Channel 0 IRQ priority
├── MX_ICACHE_Init()             ← Enable instruction cache (1-way)
├── MX_CRC_Init()                ← Enable CRC peripheral
├── MX_USART1_UART_Init()        ← USART1 @115200 8N1 + DMA TX init
├── MX_ADC1_Init()               ← PA0–PA3 analog, 4-ch scan, continuous, DMA
├── ADC_Manager_Init()           ← Start DMA circular capture, start ADC
│
├── osKernelInitialize()         ← Initialise FreeRTOS kernel
├── MX_FREERTOS_Init()           ← Create queue, timer, task
├── HAL_UART_Receive_IT()        ← Start UART RX interrupt (1 byte)
├── UART_SendString(banner)      ← Print "UART Terminal Ready"
├── PrintPrompt()                ← Print "CMD> "
│
└── osKernelStart()              ← Start scheduler (never returns)
```

### Clock tree

```
MSI (4 MHz) → PLL (M=1, N=80, P=2, Q=2, R=2) → 160 MHz SYSCLK
                                                      → HCLK = 160 MHz
                                                      → PCLK1 = 160 MHz
                                                      → PCLK2 = 160 MHz
                                                      → PCLK3 = 160 MHz
```

---

## 6. RTOS Objects

Created in `MX_FREERTOS_Init()` (app_freertos.c line 76).

### Queue: `uartRxQueueHandle`
- **Type:** `osMessageQueueId_t`
- **Capacity:** 64 items
- **Item size:** 1 byte (`uint8_t`)
- **Purpose:** ISR-to-task communication — each received UART byte is pushed here by `HAL_UART_RxCpltCallback`

### Timer: `demoStreamTimerHandle`
- **Type:** `osTimerId_t`
- **Mode:** Periodic (`osTimerPeriodic`)
- **Period:** 100 ms (10 Hz)
- **Callback:** `DemoStreamCallback`
- **Purpose:** Generates and transmits telemetry packets at 10 Hz

### Task: `UartCmdTaskHandle`
- **Entry:** `StartUartCmdTask`
- **Priority:** `osPriorityNormal`
- **Stack size:** 2048 bytes (`512 * 4`)
- **Purpose:** Reads bytes from `uartRxQueueHandle`, assembles them into lines or binary packets, dispatches to `ProcessCommand()` or `THR_ProcessPacket()`

---

## 7. File-by-File Reference

### 7.1 `main.h`

**Purpose:** Shared definitions and extern declarations for the entire project.

#### Important defines

| Define | Value | Purpose |
|--------|-------|---------|
| `MODE_DEMO` | `0` | Default operating mode — synthetic data |
| `MODE_REAL` | `1` | Live ADC sensor data mode |
| `LED_RED_Pin` | `GPIO_PIN_6` | Red LED on PH6 |
| `LED_RED_GPIO_Port` | `GPIOH` | Port H |
| `LED_GREEN_Pin` | `GPIO_PIN_7` | Green LED on PH7 |
| `LED_GREEN_GPIO_Port` | `GPIOH` | Port H |

#### Extern declarations

```c
extern uint8_t g_mode;              // Current mode: MODE_DEMO or MODE_REAL
void UART_SendString(const char *s); // Send a null-terminated string over UART
void UART_SendFloat2(float value);   // Print a float with 2 decimal places
```

**How to edit:** Add new shared globals between the `USER CODE BEGIN EFP` / `USER CODE END EFP` markers.

**Effect of editing:** If you add an `extern` here, any `.c` file that includes `main.h` (directly or indirectly) can see that symbol. If you remove an existing `extern`, linker errors will occur in files that reference it.

---

### 7.2 `main.c`

**Size:** 863 lines  
**Purpose:** Application entry point, CLI command processor, LED control, UART helper functions.

#### Global variables (line 60–75)

| Variable | Type | Initial | Purpose |
|----------|------|---------|---------|
| `rx_byte` | `uint8_t` | — | Single-byte buffer for UART RX interrupt |
| `termMode` | `TerminalMode_t` | `MODE_COMMAND` | State machine for multi-step `data` entry |
| `txBusy` | `uint8_t` | `0` | DMA TX busy flag (1 = transmitting) |
| `txFrame[64]` | `uint8_t` | — | Buffer for building TX packets |
| `g_values` | `TelemetryValues_t` | `{0}` | Current telemetry values |
| `g_sequence` | `uint8_t` | `0` | Packet sequence counter (increments per sent packet) |
| `g_mode` | `uint8_t` | `MODE_DEMO` | Operating mode |

**How to edit:** Add new globals between `USER CODE BEGIN PV` / `USER CODE END PV`.

#### Functions

##### `int main(void)` — Line 121
Boot sequence shown in section 4.

**Edit notes:**
- The commented-out blocks (lines 135–142) are old non-RTOS code kept for reference
- Peripheral init order matters: `MX_USART1_UART_Init` before `MX_ADC1_Init` (no dependency, but conventional)
- `ADC_Manager_Init()` must come after `MX_ADC1_Init()` because it uses the ADC handle

**If you remove** `ADC_Manager_Init()` → DMA will not start, ADC_GetRaw() returns 0.
**If you remove** `osKernelStart()` → RTOS never runs, UART task dead.

---

##### `void SystemClock_Config(void)` — Line 170
Configures PLL to 160 MHz from MSI.

**Effect of editing:** Changing PLL multipliers/dividers changes the CPU frequency and all derived peripheral clocks. Must stay within STM32U585 specs (max 160 MHz).

---

##### `static void SystemPower_Config(void)` — Line 214
Enables SMPS supply mode.

**Effect of editing:** Changing to LDO supply (`PWR_LDO_SUPPLY`) increases power consumption. Only change if your board doesn't have an SMPS.

---

##### `void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)` — Line 232
UART RX interrupt callback — fires on every received byte.

```c
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1)
    {
        HAL_GPIO_TogglePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin);  // Visual RX indicator
        (void)osMessageQueuePut(uartRxQueueHandle, &rx_byte, 0, 0);  // Push to RTOS queue
        HAL_UART_Receive_IT(&huart1, &rx_byte, 1);  // Re-arm interrupt
    }
}
```

**What it does:** Every byte received toggles the green LED and queues the byte. The blinking green LED indicates active UART communication.

**Effect of editing:**
- Removing the LED toggle → no visual feedback on RX
- Removing `osMessageQueuePut` → UART command task gets no data, CLI dead
- Removing `HAL_UART_Receive_IT` → only one byte ever received
- Adding a long delay here → ruins UART reception at high baud rates (ISR context!)

---

##### `void UART_SendString(const char *s)` — Line 246
Blocking string transmission.

```c
void UART_SendString(const char *s)
{
    while (txBusy) { osDelay(1); }  // Wait for DMA TX to finish
    HAL_UART_Transmit(&huart1, (uint8_t *)s, strlen(s), HAL_MAX_DELAY);
    BLE_SendString(s);  // Mirror to BLE stub
}
```

**Parameters:** `s` — null-terminated string to send  
**Note:** This function is **non-static** and declared in `main.h`. Other files (`thresholds.c`, `app_freertos.c`) call it via the `main.h` declaration.  
**If you make it static again** → linker error `undefined reference to UART_SendString` in thresholds.c and app_freertos.c.

**Effect of editing:**
- The `while (txBusy)` spinlock blocks the calling task until DMA finishes. If DMA never completes (e.g., UART hardware fault), the task hangs forever. Add a timeout if robustness is critical.
- `BLE_SendString(s)` currently does nothing after the first call. If you implement real BLE, this will add latency.

---

##### `void UART_SendFloat2(float value)` — Line 763
Formats a float to 2 decimal places and sends it. Example: `3.14`, `-0.50`.

```c
void UART_SendFloat2(float value)
{
    // Handles negative, splits integer/frac, calls UART_SendUint + UART_SendString(".")
}
```

**Non-static** — declared in `main.h`.

**Effect of editing:** Changing the formatting logic (e.g., 3 decimal places) affects all telemetry output and the `get thresholds` display.

---

##### `static void UART_SendUint(uint32_t value)` — Line 733
Manual uint32-to-string conversion (no `sprintf`). Used by `UART_SendFloat2` and `PrintCurrentTelemetry`.

**Static** — only callable from within `main.c`.

**If you need it from another file:** Remove `static` and add declaration to `main.h`.

---

##### `HAL_StatusTypeDef UART_SendDMA(uint8_t *buf, uint16_t len)` — Line 827
Non-blocking DMA transmit.

```c
HAL_StatusTypeDef UART_SendDMA(uint8_t *buf, uint16_t len)
{
    if (txBusy) return HAL_BUSY;
    txBusy = 1;
    if (HAL_UART_Transmit_DMA(&huart1, buf, len) != HAL_OK)
    {
        txBusy = 0;
        return HAL_ERROR;
    }
    return HAL_OK;
}
```

**Parameters:** `buf` — data to send (must remain valid until DMA completes!), `len` — length in bytes  
**Returns:** `HAL_OK` (started), `HAL_BUSY` (previous TX in progress), `HAL_ERROR` (DMA init failed)  
**Note:** `buf` must have scope that outlives the DMA transfer (global or static). Stack-local buffers will be overwritten!

**Effect of editing:** The `txBusy` mechanism prevents concurrent DMA sends. If you remove the `txBusy` check, two simultaneous `HAL_UART_Transmit_DMA` calls will corrupt each other.

---

##### `void ProcessCommand(char *cmd)` — Line 310
Main CLI command dispatcher. See full [CLI Reference](#9-cli-command-reference).

---

##### `HAL_StatusTypeDef UART_SendDMA(uint8_t *buf, uint16_t len)` — Line 827
See above.

---

##### `void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)` — Line 843
DMA TX complete callback — clears `txBusy`.

**Effect of editing:** If you remove `txBusy = 0`, all subsequent `UART_SendDMA` calls will return `HAL_BUSY` forever.

---

##### `void Error_Handler(void)` — Line 851
Disables interrupts and hangs forever. Called when any HAL initialisation fails.

**Effect of editing:** You could add a debug message or LED pattern here before entering the infinite loop.

---

##### `static void PrintCurrentTelemetry(void)` — Line 794
Prints all 7 telemetry fields via `UART_SendFloat2` / `UART_SendUint`.

**Static** — only called from within `ProcessCommand` in `main.c`.

---

### 7.3 `smart_protocol.h` / `smart_protocol.c`

**Purpose:** Definition of the telemetry data structure and the binary packet builder.

#### `TelemetryValues_t` struct

| Field | Type | Range | Unit |
|-------|------|-------|------|
| `force_N` | `float` | ±3.4e38 | Newtons |
| `moment_Nm` | `float` | ±3.4e38 | Newton-metres |
| `kneeAngle_deg` | `float` | ±3.4e38 | Degrees |
| `valvePosition_percent` | `float` | ±3.4e38 | Percent |
| `batteryVoltage_V` | `float` | ±3.4e38 | Volts |
| `systemState` | `uint8_t` | 0–255 | State code |
| `faultCode` | `uint8_t` | 0–255 | Fault code |

**How to edit:** You can add new fields to this struct, but you must also update `SmartProtocol_BuildPacket()` to serialize them and the dashboard parser to deserialize them.

---

#### Internal Helper Functions (static)

##### `static void put_u16_le(uint8_t *b, uint16_t v)` — Line 18
Writes a 16-bit unsigned integer in little-endian format.

##### `static void put_i16_le(uint8_t *b, int16_t v)` — Line 24
Writes a 16-bit signed integer in little-endian format.

##### `static uint16_t crc16_modbus(const uint8_t *data, uint8_t len)` — Line 30
Computes CRC-16/MODBUS (polynomial `0xA001`, initial `0xFFFF`).

**Note:** This function is `static`. `thresholds.c` has its own identical copy. If you modify one, you must modify the other to keep them in sync.

---

#### Public Function

##### `void SmartProtocol_BuildPacket(uint8_t *buf, uint16_t *outLen, uint8_t sequence, const TelemetryValues_t *values)` — Line 46

**Parameters:**
- `buf` — output buffer (must be ≥ 25 bytes)
- `outLen` — receives 25 (packet length)
- `sequence` — sequence number byte
- `values` — telemetry data

**Packet format** — see [Section 7.1](#81-smart-protocol-telemetry-data).

**Effect of editing:** The packet format **must** match what the dashboard expects. If you change byte positions, scale factors, or CRC algorithm, the dashboard will reject packets as invalid CRC.

---

### 7.4 `adc.h` / `adc.c`

**Purpose:** Low-level ADC1 initialisation using direct register writes (HAL ADC driver is NOT used).

#### `adc.h`

```c
extern DMA_HandleTypeDef handle_GPDMA1_Channel1;
void MX_ADC1_Init(void);
```

`handle_GPDMA1_Channel1` is the DMA handle used for ADC. It is defined in `adc.c` and referenced in `adc_manager.c`.

---

#### `adc.c` Functions

##### `static void MX_DMA_Init(void)` — Line 8
Configures GPDMA1 Channel 1 for ADC-to-memory transfer.

Key configuration:
- **Request:** `GPDMA1_REQUEST_ADC1` — ADC triggers the DMA
- **Direction:** Peripheral to memory
- **Source increment:** Fixed (ADC data register)
- **Destination increment:** Incremented (buffer)
- **Data width:** Halfword (16-bit = ADC resolution)
- **Mode:** `DMA_NORMAL` — single block, then stop; restarted in callback
- **Burst length:** 1 (single transfer per request)

**Effect of editing:** Changing `DMA_NORMAL` to `DMA_CIRCULAR` would avoid the restart-callback hack in `adc_manager.c`, but is more complex to configure on STM32U5 GPDMA.

---

##### `void MX_ADC1_Init(void)` — Line 33
Initialises ADC1 with 4 channels in scan mode.

Step by step:
1. **Enable clocks:** GPIOA (for PA0–PA3), ADC12, ADCDAC clock source = MSIK
2. **Configure PA0–PA3 as analog inputs** (NOPULL, LOW speed)
3. **Configure DMA** (calls `MX_DMA_Init()`)
4. **Enable regulator:** `ADC1->CR |= ADC_CR_ADVREGEN`, wait 1 µs
5. **Calibrate:** Set `ADC_CR_ADCAL`, wait until cleared
6. **Clear CFGR2 and SMPR1** (keep defaults)
7. **Select channels:** `CHSELR = CHSEL1 | CHSEL2 | CHSEL3 | CHSEL4`
8. **Set CFGR1:** `CONT` (continuous) + `DMNGT = 3` (DMA)
9. **Enable ADC:** Set `ADEN`, wait for `ADRDY`

**Effect of editing:**
- **Changing CHSELR** — adding/removing channels changes which pins are scanned and the order of data in the DMA buffer. Must update `adc_manager.h` channel defines and `ADC_GetRaw()` stride.
- **Removing CONT** — ADC does one scan then stops. DMA fills once, then stops. Manager must restart ADC too.
- **Changing DMNGT** — `DMNGT = 3` is "DMA mode 3" (generate DMA request on each conversion). Mode 1 or 2 have different triggering behaviour.
- **Changing SMPR** — longer sampling time = slower conversion but more accurate for high-impedance sensors.

---

### 7.5 `adc_manager.h` / `adc_manager.c`

**Purpose:** High-level ADC sampling manager — starts the DMA, restarts it on completion, provides per-channel averaged readings.

#### `adc_manager.h`

##### Channel defines

| Define | Value | Pin | ADC Input | Measurement |
|--------|-------|-----|-----------|-------------|
| `ADC_CH_FORCE` | `0` | PA0 | ADC1_IN1 | Load cell / force |
| `ADC_CH_KNEE_ANGLE` | `1` | PA1 | ADC1_IN2 | Knee angle hall sensor |
| `ADC_CH_SPOOL` | `2` | PA2 | ADC1_IN3 | Valve spool hall sensor |
| `ADC_CH_BATTERY` | `3` | PA3 | ADC1_IN4 | Battery voltage |
| `ADC_NUM_CHANNELS` | `4` | — | — | Number of channels in scan |

**How to edit:** If you add/remove ADC channels, update:
1. `ADC_NUM_CHANNELS`
2. Add/remove channel defines
3. `ADC1->CHSELR` in `adc.c`
4. GPIO init in `adc.c`
5. Per-sensor helper functions in `adc_manager.c`

##### Scale constants

| Constant | Value | Meaning |
|----------|-------|---------|
| `ADC_VREF` | `3.3f` | ADC reference voltage |
| `ADC_MAX_COUNTS` | `4095.0f` | 12-bit ADC max value |
| `FORCE_SCALE` | `300.0f` | 0–3.3 V → 0–990 N |
| `MOMENT_SCALE` | `60.0f` | 0–3.3 V → 0–198 Nm |
| `KNEE_SCALE` | `27.0f` | 0–3.3 V → 0–89° |
| `VALVE_SCALE` | `30.0f` | 0–3.3 V → 0–99% |
| `BATT_SCALE` | `5.0f` | 0–3.3 V → 0–16.5 V (×5 divider) |

**These are placeholder values.** To calibrate: connect a known physical stimulus, read `ADC_GetVoltage(ch)` via the CLI, then compute `SCALE = desired_output / measured_voltage`.

**Effect of editing:** Changing `FORCE_SCALE` from 300 to 500 means 3.3 V on PA0 now reports 1650 N instead of 990 N. The dashboard will display the new value immediately.

---

#### `adc_manager.c` Functions

##### `static void ADC_DMA_Cplt(DMA_HandleTypeDef *hdma)` — Line 16
DMA transfer-complete callback — restarts the DMA in IT mode.

```c
static void ADC_DMA_Cplt(DMA_HandleTypeDef *hdma)
{
    hdma->State = HAL_DMA_STATE_READY;
    HAL_DMA_Start_IT(hdma, (uint32_t)&ADC1->DR, (uint32_t)adc_dma_buf, ADC_DMA_BUF_SIZE);
}
```

**What it does:** Directly sets the HAL state to READY (the HAL normally does this after the callback returns, but we need it done NOW to re-arm), then restarts the DMA.

**Potential issue:** Directly writing `hdma->State` bypasses the HAL state machine. If a future HAL version checks state validity differently, this could break. A safer alternative: use `HAL_DMA_Abort()` first, but that adds overhead.

**If you remove the restart:** Only 128 samples ever collected, then ADC data piles up unread.

---

##### `void ADC_Manager_Init(void)` — Line 23
Registers the DMA callback, starts the first DMA transfer, starts ADC conversions.

```c
void ADC_Manager_Init(void)
{
    handle_GPDMA1_Channel1.XferCpltCallback = ADC_DMA_Cplt;
    HAL_DMA_Start_IT(&handle_GPDMA1_Channel1, &ADC1->DR, adc_dma_buf, ADC_DMA_BUF_SIZE);
    ADC1->CR |= ADC_CR_ADSTART;
}
```

**After this call:** The ADC is continuously converting and DMA is continuously cycling the 128-sample buffer.

---

##### `uint16_t ADC_GetRaw(uint32_t channel)` — Line 39
Returns the averaged raw ADC counts for the requested channel.

```c
uint16_t ADC_GetRaw(uint32_t channel)
{
    uint32_t sum = 0, n = 0;
    for (uint32_t i = channel; i < ADC_DMA_BUF_SIZE; i += ADC_NUM_CHANNELS)
    {
        sum += adc_dma_buf[i];
        n++;
    }
    return (n > 0) ? (uint16_t)(sum / n) : 0;
}
```

**How it works:** The DMA buffer is interleaved: `[ch0][ch1][ch2][ch3][ch0][ch1]...`. For channel `N`, it sums every 4th element starting at index `N`.

**Parameters:** `channel` = `ADC_CH_FORCE` (0), `ADC_CH_KNEE_ANGLE` (1), `ADC_CH_SPOOL` (2), `ADC_CH_BATTERY` (3)  
**Returns:** Average of 32 raw 12-bit ADC counts (0–4095)

**Effect of editing:**
- Changing `ADC_NUM_CHANNELS` without updating `ADC1->CHSELR` → wrong stride, data aliasing
- Changing `SAMPLES_PER_CHANNEL` (32) → different number of averages, changes buffer size

---

##### `float ADC_GetVoltage(uint32_t channel)` — Line 54
Converts raw counts to voltage: `raw / 4095 * 3.3`.

---

##### `float ADC_GetForce_N(void)` — Line 65
`voltage(PA0) × FORCE_SCALE`

##### `float ADC_GetMoment_Nm(void)` — Line 70
`voltage(PA0) × MOMENT_SCALE`  
**Note:** Moment is derived from the same PA0 input, NOT from a separate sensor.

##### `float ADC_GetKneeAngle_deg(void)` — Line 75
`voltage(PA1) × KNEE_SCALE`

##### `float ADC_GetValvePercent(void)` — Line 80
`voltage(PA2) × VALVE_SCALE`

##### `float ADC_GetBattery_V(void)` — Line 85
`voltage(PA3) × BATT_SCALE`

---

### 7.6 `thresholds.h` / `thresholds.c`

**Purpose:** Receive, store, check, and display safety thresholds for all 5 telemetry parameters.

#### `thresholds.h`

##### Threshold packet format constants

| Define | Value | Purpose |
|--------|-------|---------|
| `THR_PACKET_SYNC` | `0xA5` | First byte of threshold packet |
| `THR_PACKET_TYPE` | `0x31` | Second byte (packet type identifier) |
| `THR_PACKET_MIN_LEN` | `45` | Total packet length (1+1+1+40+2) |
| `THR_PAYLOAD_LEN` | `40` | 10 floats × 4 bytes |

##### Threshold struct

```c
typedef struct {
    float force_min, force_max;
    float moment_min, moment_max;
    float knee_min, knee_max;
    float valve_min, valve_max;
    float batt_min, batt_max;
} Thresholds_t;
```

##### Global variables

```c
extern uint8_t g_thresholdsActive;  // 1 = thresholds have been set from PC
extern Thresholds_t g_thresholds;    // Current threshold values
```

---

#### `thresholds.c` Functions

##### `static uint16_t crc16_modbus(const uint8_t *data, uint16_t len)` — Line 7
Identical to the CRC in `smart_protocol.c`. Must match for packet validation.

**If you modify one, modify the other** or extract into a shared `crc16.h`.

---

##### `static float read_f32_le(const uint8_t *b)` — Line 25
Reads a little-endian IEEE 754 float from a byte array.

```c
static float read_f32_le(const uint8_t *b)
{
    union { uint32_t u; float f; } conv;
    conv.u = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
             ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return conv.f;
}
```

Works because Cortex-M33 is little-endian.

---

##### `uint8_t THR_ProcessPacket(const uint8_t *buf, uint16_t len)` — Line 36
Parses a threshold packet from the dashboard.

Validation steps:
1. Length ≥ 45
2. `buf[0]` == `0xA5` (sync)
3. `buf[1]` == `0x31` (type)
4. `buf[2]` == 40 (payload length)
5. CRC-16/MODBUS over bytes 0–42 matches bytes 43–44

On success: stores all 10 float values in `g_thresholds`, sets `g_thresholdsActive = 1`.

**Returns:** `1` = packet valid and stored, `0` = invalid

**Effect of editing:** The CRC must use the same initial value (0xFFFF) and polynomial (0xA001) as the dashboard's `crc16()` function.

---

##### `uint8_t THR_CheckTelemetry(const TelemetryValues_t *v)` — Line 73
Checks telemetry values against active thresholds.

```c
uint8_t THR_CheckTelemetry(const TelemetryValues_t *v)
{
    if (!g_thresholdsActive) return 0;

    if (v->force_N < g_thresholds.force_min || v->force_N > g_thresholds.force_max)
        return 1;  // Fault code 1 = force
    // ... similar for moment (2), knee (3), valve (4), battery (5)

    return 0;  // OK
}
```

**Returns:** `0` = all OK, `1`–`5` = which parameter exceeded its limit

**How it's used:** Called in `DemoStreamCallback` right before building the packet. If non-zero, `g_values.faultCode` is set to the returned code, which gets sent in the next telemetry packet. The dashboard then shows the alarm.

**Effect of editing:** Adding new parameters requires adding new fields to `Thresholds_t`, updating `THR_ProcessPacket`, `THR_CheckTelemetry`, and `THR_Print`.

---

##### `void THR_Print(void)` — Line 99
Prints all threshold values via UART. Called from `ProcessCommand` when user types `get thresholds`.

**Effect of editing:** If you add threshold fields, update this function to display them.

---

### 7.7 `usart.h` / `usart.c`

**Purpose:** USART1 initialisation and MSP (MCU Support Package) configuration.

#### Key externs

```c
extern UART_HandleTypeDef huart1;                // UART handle
extern DMA_HandleTypeDef handle_GPDMA1_Channel0;  // DMA channel for UART TX
```

#### `MX_USART1_UART_Init()` — Line 32 of usart.c

Configures USART1: 115200 baud, 8 data bits, 1 stop bit, no parity, no flow control, oversampling by 16, FIFO disabled.

**Effect of editing:** Changing baud rate requires matching change on the PC serial port software.

---

#### `HAL_UART_MspInit()` — Line 75 of usart.c

Called automatically by `HAL_UART_Init()`. Configures:
- **Clock:** USART1 clock from PCLK2 (160 MHz)
- **GPIO:** PA9 = USART1_TX (AF7), PA10 = USART1_RX (AF7)
- **DMA:** GPDMA1 Channel 0 for TX (memory-to-peripheral, byte, normal mode)
- **NVIC:** USART1 interrupt priority 5

**Effect of editing:** If you change the USART pins, you must update the GPIO configuration here. If you remove the DMA init, `HAL_UART_Transmit_DMA` will fail.

---

### 7.8 `app_freertos.h` / `app_freertos.c`

**Purpose:** FreeRTOS kernel objects and the two main runtime functions: CLI task and telemetry timer callback.

#### `app_freertos.h` — Key externs

```c
extern osThreadId_t UartCmdTaskHandle;
extern osMessageQueueId_t uartRxQueueHandle;
```

These are referenced in `main.c` (for `extern osMessageQueueId_t uartRxQueueHandle`) and in `ProcessCommand` (for `extern osTimerId_t demoStreamTimerHandle`, which is actually local to `app_freertos.c`).

---

#### `app_freertos.c` Functions

##### `void MX_FREERTOS_Init(void)` — Line 76
Creates all RTOS objects:
1. **Timer:** `demoStreamTimer` — periodic, 100 ms, callback = `DemoStreamCallback`
2. **Queue:** `uartRxQueue` — 64 slots × 1 byte
3. **Task:** `UartCmdTask` — entry = `StartUartCmdTask`, stack = 2048 bytes, priority = normal

**Effect of editing:** 
- Changing timer period changes telemetry rate (e.g., 1000 ms = 1 Hz)
- Reducing queue size may cause dropped bytes at high baud rates
- Reducing task stack may cause stack overflow (hard fault)

---

##### `void StartUartCmdTask(void *argument)` — Line 117
The CLI command task — reads bytes from `uartRxQueueHandle` and processes them.

**Two processing modes** — binary and text:

**Binary mode (threshold packet):**
1. When `idx == 0` and incoming byte == `0xA5`: switch to binary mode
2. Accumulate 45 bytes into `binBuf`
3. Call `ProcessBinaryThresholdPacket(binBuf, 45)`
4. Switch back to text mode

**Text mode (normal CLI):**
1. Accumulate bytes into `cmdBuf` up to 127 chars
2. On `\r` or `\n`: null-terminate, call `ProcessCommand(cmdBuf)`, reset
3. `\b` or `DEL` (127): backspace
4. Overflow (128 chars): reset buffer

**Effect of editing:**
- If you add a new binary packet type: add a new sync byte check and routing
- If you change `THR_PACKET_MIN_LEN` in thresholds.h: the binary accumulation threshold here must match
- If you increase `cmdBuf` size: ensure it doesn't overflow the task stack (2048 bytes total)

---

##### `static void ProcessBinaryThresholdPacket(const uint8_t *buf, uint16_t len)` — Line 191
Calls `THR_ProcessPacket()` and prints status message.

---

##### `static void DemoStreamCallback(void *argument)` — Line 205
The heart of the telemetry system — called every 100 ms.

```c
static void DemoStreamCallback(void *argument)
{
    uint16_t len;

    if (g_mode == MODE_REAL)
    {
        // Read all 4 ADC channels
        g_values.force_N            = ADC_GetForce_N();
        g_values.moment_Nm          = ADC_GetMoment_Nm();
        g_values.kneeAngle_deg      = ADC_GetKneeAngle_deg();
        g_values.valvePosition_percent = ADC_GetValvePercent();
        g_values.batteryVoltage_V   = ADC_GetBattery_V();
    }
    else  // MODE_DEMO
    {
        // Generate synthetic sine-wave data
        float t = HAL_GetTick() / 1000.0f;
        float phase = fmodf(t, 1.1f) / 1.1f;

        g_values.force_N = 100.0f + 600.0f * sinf(phase * PI);
        g_values.moment_Nm = 20.0f * sinf(phase * 2.0f * PI);
        g_values.kneeAngle_deg = (phase > 0.6f) ? (10.0f + 50.0f * ((phase - 0.6f) / 0.4f)) : 10.0f;
        g_values.valvePosition_percent = 30.0f + 40.0f * phase;
        g_values.batteryVoltage_V = 8.20f - (t * 0.0002f);

        // State cycles through 0→1→2→3 based on gait phase
        // Fault code resets to 0 each tick
    }

    // Check thresholds — overrides faultCode if exceeded
    uint8_t fc = THR_CheckTelemetry(&g_values);
    if (fc) g_values.faultCode = fc;

    // Build and send 25-byte packet
    SmartProtocol_BuildPacket(txFrame, &len, g_sequence, &g_values);

    if (UART_SendDMA(txFrame, len) != HAL_BUSY)
        g_sequence++;
}
```

**What it does:**
- In REAL mode: reads all 4 ADC channels via the averaging manager
- In DEMO mode: generates a 1.1-second gait cycle with sine-wave force/moment, ramped knee, ramped valve, decaying battery
- Checks thresholds and sets fault code if exceeded
- Builds the 25-byte Smart Protocol packet
- Sends it via DMA (non-blocking)

**Effect of editing:**
- **MODE_DEMO data range:** Changing the sine amplitude (e.g., force from 600 to 1000) changes what the dashboard displays in demo mode
- **Removing THR_CheckTelemetry:** Thresholds become PC-only visual indicators with no MCU-side enforcement
- **Removing SmartProtocol_BuildPacket:** No packet sent, dashboard shows stale data
- **Adding delay here:** Delays the entire 100 ms timer, other tasks and timer callbacks may drift

---

### 7.9 `app_ble.c`

**Purpose:** Placeholder for future BLE support.

```c
void BLE_SendString(const char *s)
{
    static uint8_t once = 0;
    if (once == 0) {
        UART_SendString("[BLE hook OK]\r\n");
        once = 1;
    }
    (void)s;  // String is discarded
}
```

Called from `UART_SendString()` in `main.c`. Currently does nothing after the first call.

**To implement real BLE:** Replace the function body with actual BLE UART service writes. The Inventek ISM43362 module on the B-U585I-IOT02A board supports BLE but is not initialised in this project.

---

### 7.10 Other CubeMX-Generated Files

These files are generated by STM32CubeMX and typically don't need manual editing:

| File | Purpose | What it does |
|------|---------|--------------|
| `gpio.c` | GPIO init | Enables GPIOH/A clocks, configures PH6/PH7 as push-pull outputs (active low), initial state = RESET (ON) |
| `gpdma.c` | GPDMA1 clock + NVIC | Enables GPDMA1 clock, sets Channel 0 IRQ priority to 5 |
| `crc.c` | CRC peripheral init | Default polynomial, default init value |
| `icache.c` | Instruction cache | 1-way direct-mapped, enabled |
| `stm32u5xx_hal_msp.c` | HAL MSP | Sets PendSV priority to 15 |
| `stm32u5xx_it.c` | IRQ handlers | NMI, HardFault, MemManage, BusFault, UsageFault → infinite loop; GPDMA1_Channel0 → HAL_DMA_IRQHandler; USART1 → HAL_UART_IRQHandler |
| `FreeRTOSConfig.h` | RTOS config | configCPU_CLOCK_HZ, configTICK_RATE_HZ (1000), configTOTAL_HEAP_SIZE (8192), configENABLE_FPU (0) |
| `stm32u5xx_hal_conf.h` | HAL config | Which HAL modules are enabled |
| `system_stm32u5xx.c` | System init | SystemInit (FPU, vector table), SystemCoreClockUpdate |

---

## 8. Protocol Specification

### 8.1 Smart Protocol (Telemetry Data)

**Direction:** STM32 → Dashboard  
**Rate:** 10 Hz (100 ms timer)  
**Length:** 25 bytes  
**Sync bytes:** `0xAA 0x55`

#### Byte layout

| Offset | Size | Field | Type | Scale | Example |
|--------|------|-------|------|-------|---------|
| 0 | 1 | Sync byte 1 | `uint8_t` | — | `0xAA` |
| 1 | 1 | Sync byte 2 | `uint8_t` | — | `0x55` |
| 2 | 1 | Sequence | `uint8_t` | 1 | `0..255` |
| 3–4 | 2 | Force | `int16` LE | ×100 | `50000` = 500.00 N |
| 5–6 | 2 | Moment | `int16` LE | ×100 | `2000` = 20.00 Nm |
| 7–8 | 2 | Knee angle | `int16` LE | ×100 | `4500` = 45.00° |
| 9–10 | 2 | Valve position | `uint16` LE | 1 | `50` = 50% |
| 11–12 | 2 | Battery voltage | `uint16` LE | ×100 | `820` = 8.20 V |
| 13 | 1 | System state | `uint8_t` | 1 | `0=Idle, 1=Stance, 2=Swing, 3=Assist` |
| 14 | 1 | Fault code | `uint8_t` | 1 | `0=OK, 1=Force, 2=Moment, 3=Knee, 4=Valve, 5=Battery` |
| 15–22 | 8 | Reserved | — | — | Zeros (padding) |
| 23–24 | 2 | CRC-16/MODBUS | `uint16` LE | — | Over bytes 0–22 |

**CRC:** CRC-16/MODBUS (`0x8005` reflected = `0xA001`, init = `0xFFFF`).

**To modify:** Edit `smart_protocol.c` — update byte positions, add/remove fields, change scale factors. The dashboard parser (`index.html`) must be updated identically.

---

### 8.2 Threshold Packet (Dashboard → STM32)

**Direction:** Dashboard → STM32  
**Trigger:** User clicks "Send to USB" in dashboard Thresholds tab  
**Length:** 45 bytes  
**Sync byte:** `0xA5`  
**Type byte:** `0x31`

#### Byte layout

| Offset | Size | Field | Type | Notes |
|--------|------|-------|------|-------|
| 0 | 1 | Sync | `uint8_t` | `0xA5` |
| 1 | 1 | Type | `uint8_t` | `0x31` |
| 2 | 1 | Payload length | `uint8_t` | `40` |
| 3–6 | 4 | Force min | `float32` LE | |
| 7–10 | 4 | Force max | `float32` LE | |
| 11–14 | 4 | Moment min | `float32` LE | |
| 15–18 | 4 | Moment max | `float32` LE | |
| 19–22 | 4 | Knee min | `float32` LE | |
| 23–26 | 4 | Knee max | `float32` LE | |
| 27–30 | 4 | Valve min | `float32` LE | |
| 31–34 | 4 | Valve max | `float32` LE | |
| 35–38 | 4 | Batt min | `float32` LE | |
| 39–42 | 4 | Batt max | `float32` LE | |
| 43 | 1 | CRC low | `uint8_t` | CRC-16/MODBUS over bytes 0–42 |
| 44 | 1 | CRC high | `uint8_t` | |

**CRC:** Same CRC-16/MODBUS as Smart Protocol.

**To modify:** Edit `thresholds.c` and `thresholds.h` for the MCU side; edit `index.html` `buildThresholdPacket()` for the dashboard side.

---

## 9. CLI Command Reference

Type any command at the `CMD>` prompt and press Enter.

### LED control

| Command | Effect |
|---------|--------|
| `red on` | Red LED ON (RESET = active low) |
| `red off` | Red LED OFF |
| `green on` | Green LED ON |
| `green off` | Green LED OFF |
| `all on` | Both LEDs ON |
| `all off` | Both LEDs OFF |
| `status` | Show LED states |

### Telemetry commands

| Command | Effect |
|---------|--------|
| `show` | Print all 7 telemetry values |
| `data` | Multi-step entry: prompts for force, moment, knee, valve, batt, state, fault |
| `set force 123.45` | Set force directly (use `show` to verify) |
| `set moment 12.34` | Set moment directly |
| `set knee 45.0` | Set knee angle directly |
| `set valve 67.8` | Set valve % directly |
| `set batt 8.20` | Set battery voltage directly |
| `set state 2` | Set system state (0–255) |
| `set fault 0` | Set fault code (0–255) |
| `smart` | Build and send one telemetry packet (increments sequence) |
| `crc` | Build packet and show sequence, length, CRC16, hex dump |

### Streaming control

| Command | Effect |
|---------|--------|
| `demo on` | Start 10 Hz telemetry stream (timer) |
| `demo off` | Stop telemetry stream |

### Mode switching

| Command | Effect |
|---------|--------|
| `mode demo` | Switch to simulated data (default) |
| `mode real` | Switch to live ADC sensor data |

### Threshold commands

| Command | Effect |
|---------|--------|
| `get thresholds` | Print all current threshold limits |

### System

| Command | Effect |
|---------|--------|
| `help` | Show all available commands |
| `dmatest` | Send "DMA TX OK" via DMA to verify TX DMA works |

---

## 10. Data Flow

### REAL mode data flow

```
PA0 (force) ─┐
PA1 (knee)  ─┤
PA2 (valve) ─┤     4-ch scan     GPDMA1_Ch1
PA3 (batt)  ─┘──→ ADC1 ──────→ 128-sample buffer
                                         │
                                         ▼
                                 ADC_GetRaw(channel)
                                   (stride=4, avg 32)
                                         │
                                         ▼
                                 ADC_GetVoltage(channel)
                                   (counts × 3.3 / 4095)
                                         │
                                         ▼
                                 ADC_GetForce_N() = V × FORCE_SCALE
                                 ADC_GetMoment_Nm() = V × MOMENT_SCALE
                                 ADC_GetKneeAngle_deg() = V × KNEE_SCALE
                                 ADC_GetValvePercent() = V × VALVE_SCALE
                                 ADC_GetBattery_V() = V × BATT_SCALE
                                         │
                                         ▼
                                 g_values {force, moment, knee, valve, batt}
                                         │
                                         ▼
                                 THR_CheckTelemetry()
                                   → sets g_values.faultCode if exceeded
                                         │
                                         ▼
                                 SmartProtocol_BuildPacket()
                                   → 25-byte binary frame with CRC
                                         │
                                         ▼
                                 UART_SendDMA() → GPDMA1_Ch0 → PA9 (TX)
                                         │
                                         ▼
                                 Dashboard receives, parses, displays
```

### DEMO mode data flow

```
DemoStreamCallback (100 ms timer)
  → HAL_GetTick() → phase = fmod(t, 1.1) / 1.1
  → force = 100 + 600*sin(phase*PI)
  → moment = 20*sin(phase*2*PI)
  → knee = ramped between 10° and 60°
  → valve = 30 + 40*phase (0–70%)
  → batt = 8.20 - t*0.0002 (slowly drops)
  → state cycles 0→1→2→3
  → faultCode = 0

  → THR_CheckTelemetry (overrides fault if exceeded)
  → SmartProtocol_BuildPacket
  → UART_SendDMA
  → Dashboard
```

### Threshold packet flow

```
Dashboard "Send to USB" button
  → buildThresholdPacket() → [0xA5][0x31][40][10 floats][CRC16]
  → USB serial write
  → STM32 PA10 (RX) → interrupt → uartRxQueue
  → StartUartCmdTask detects 0xA5
  → accumulates 45 bytes
  → ProcessBinaryThresholdPacket()
  → THR_ProcessPacket() → CRC validate → store in g_thresholds
  → g_thresholdsActive = 1
  → Every subsequent DemoStreamCallback calls THR_CheckTelemetry()
  → If limit exceeded → g_values.faultCode set → dashboard shows alarm
```

### CLI command flow

```
User types "set force 500\r\n"
  → PA10 (RX) → USART1 interrupt
  → HAL_UART_RxCpltCallback → toggle green LED, push byte to uartRxQueue
  → StartUartCmdTask receives byte, appends to cmdBuf[128]
  → '\n' received → null-terminate → ProcessCommand("set force 500")
  → StringToLower("set force 500")
  → strncmp matches "set force "
  → strtof(&cmd[10]) = 500.0f
  → g_values.force_N = 500.0
  → UART_SendString("Force updated\r\n")
  → PrintPrompt() → "CMD> "
```

---

## 11. How to Modify / Extend

### 11.1 Adding a new ADC channel (e.g., a 5th sensor)

1. **adc.c:** Add `GPIO_InitStruct.Pin = GPIO_PIN_4; HAL_GPIO_Init(...)` after line 59
2. **adc.c:** Add `ADC_CHSELR_CHSEL5` to CHSELR (line 73)
3. **adc_manager.h:** Add `#define ADC_CH_NEW_SENSOR 4` and increment `ADC_NUM_CHANNELS` to 5
4. **adc_manager.c:** Add `float ADC_GetNewSensor(void) { ... }` helper
5. **smart_protocol.h:** Add new field to `TelemetryValues_t` struct
6. **smart_protocol.c:** Serialize the new field in `SmartProtocol_BuildPacket`
7. **app_freertos.c:** Read the new sensor in `DemoStreamCallback`
8. **thresholds.h:** Add min/max fields for the new parameter
9. **thresholds.c:** Update `THR_ProcessPacket`, `THR_CheckTelemetry`, `THR_Print`
10. **Dashboard (`index.html`):** Update packet parser, display, threshold form

### 11.2 Changing the telemetry rate

Edit `osTimerStart(demoStreamTimerHandle, 100)` in `main.c` line 640. The period is in milliseconds:
- `100` = 10 Hz
- `50` = 20 Hz
- `200` = 5 Hz

### 11.3 Calibrating a sensor

1. Apply a known physical value (e.g., 50 N force)
2. Read the raw voltage by temporarily adding `UART_SendFloat2(ADC_GetVoltage(ADC_CH_FORCE))` or using the debugger
3. Compute: `NEW_SCALE = known_value / measured_voltage`
4. Update the `*_SCALE` constant in `adc_manager.h`

Example: 50 N force gives 0.85 V → `FORCE_SCALE = 50.0 / 0.85 = 58.82`

### 11.4 Adding a new CLI command

1. In `main.c` `ProcessCommand()` function, add a new `else if` block before the `else` (unknown command) block
2. If it needs shared data, add an `extern` or declare in `main.h`
3. Add to the help string

### 11.5 Implementing BLE

Replace the body of `BLE_SendString()` in `app_ble.c` with actual BLE writes. The B-U585I-IOT02A has an Inventek ISM43362 module. You'll need to:
1. Add BLE stack initialisation (SPI + AT commands or similar)
2. Configure a UART-style BLE service
3. Write `BLE_SendString()` to send data over that service

### 11.6 Changing UART baud rate

Edit line 43 of `usart.c`:
```c
huart1.Init.BaudRate = 115200;  // Change to 9600, 57600, 230400, etc.
```
Must match the PC serial port configuration.

### 11.7 Enabling the FPU (important!)

**Current state:** `configENABLE_FPU` is `0` in `FreeRTOSConfig.h`, but the compiler uses `-mfloat-abi=hard`. This means:
- The compiler generates FPU instructions
- FreeRTOS does NOT save/restore FPU registers on context switch
- Any task using `float` (all of them — telemetry values are floats) will corrupt another task's FPU state

**Fix:** Set `#define configENABLE_FPU 1` in `FreeRTOSConfig.h`.

### 11.8 Configuring thresholds without the dashboard

Thresholds can only be set via the binary packet from the dashboard. There is no CLI command to set individual thresholds on the STM32 side. To add one:

1. Add a command like `set thr force max 500` in `main.c` `ProcessCommand()`
2. Parse the values and write to `g_thresholds`
3. Set `g_thresholdsActive = 1`

---

## 12. Known Issues & Troubleshooting

### Build errors

| Error | Likely cause | Fix |
|-------|-------------|-----|
| `undefined reference to UART_SendString` | Function was made `static` in main.c | Remove `static` from the definition |
| `undefined reference to THR_ProcessPacket` | `thresholds.c` not included in build | Check `.cproject` exclusions; add file |
| `multiple definition of main` | `test.c` is included in build | Exclude `test.c` in `.cproject` |
| `static declaration follows non-static` | Forward declaration doesn't match definition | Make both `static` or both non-static |

### Runtime issues

| Symptom | Likely cause | Check |
|---------|-------------|-------|
| Green LED not blinking on UART RX | USART1 interrupt not firing | NVIC enable, pin connections |
| `CMD>` prompt shows but commands don't respond | `uartRxQueueHandle` not created before RX start | `HAL_UART_Receive_IT` after `MX_FREERTOS_Init` |
| Dashboard shows stale data (last packet > 1s ago) | `demo on` not typed, or DMA TX not working | Type `demo on`, try `dmatest` |
| ADC readings always 0 | DMA not started, or ADC not converting | Check `ADC_Manager_Init` called, `ADC1->CR |= ADSTART` |
| Float values corrupted / incorrect | FPU context corruption (`configENABLE_FPU = 0`) | Set `configENABLE_FPU 1` in FreeRTOSConfig.h |
| Task hangs at `while (txBusy)` | DMA TX complete callback not firing | Check `HAL_UART_TxCpltCallback` clears `txBusy` |
| Thresholds not applied | Packet CRC mismatch or wrong format | Check sync byte `0xA5`, type byte `0x31`, CRC algorithm |
| Random resets or hard faults | Stack overflow (UartCmdTask = 2048 bytes) | Increase `stack_size` in `app_freertos.c` or `configTOTAL_HEAP_SIZE` |

### Debugging tips

- **LED patterns:** Green LED toggles on each received byte — if solid/flickering, UART is working. Red LED is for application use.
- **Test DMA:** `dmatest` command sends "DMA TX OK" via DMA. If it prints, TX DMA is working.
- **Test ADC:** In REAL mode with `demo on`, the `show` command displays current telemetry. If values are 0, ADC isn't reading.
- **Test packet format:** `crc` command builds a packet and prints the hex dump. Verify against dashboard expectations.
- **Use `get thresholds`:** After sending thresholds from the dashboard, verify they were received.

---

*End of documentation.*
