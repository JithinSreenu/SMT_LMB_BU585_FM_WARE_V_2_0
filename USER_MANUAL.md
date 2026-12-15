# `B-U585I-IOT02A` Master Testbed (`STM32B-U585IIOTA02_IDEAL`) — Complete User Manual

> **Goal of this guide:** Allow anyone—with zero prior knowledge of this project—to install the software, wire a **B-U585I-IOT02A** Discovery kit to an **EM04 Slave Damper Motor Card (DMC)**, flash the firmware, test sensors, verify the communication link, and run real or demo gait tests.

---

## Table of Contents
1. [Project Ecosystem & Links](#1-project-ecosystem--links)
2. [What You Need Before Starting](#2-what-you-need-before-starting)
3. [Building & Flashing the Firmware](#3-building--flashing-the-firmware)
4. [Exact Wiring: `B-U585I-IOT02A` ↔ EM04 DMC Slave PCB](#4-exact-wiring-b-u585i-iot02a--em04-dmc-slave-pcb)
5. [Bench Sensor Wiring (Optional Analog Tests)](#5-bench-sensor-wiring-optional-analog-tests)
6. [Using Prosthetic Telemetry Studio (`v1.4.6`)](#6-using-prosthetic-telemetry-studio-v146)
7. [Verifying Master ↔ Slave Communication (`dmc diag` & `dmc ping`)](#7-verifying-master--slave-communication-dmc-diag--dmc-ping)
8. [Running `Mode Demo` vs `Mode Real`](#8-running-mode-demo-vs-mode-real)
9. [Complete CLI Command Reference](#9-complete-cli-command-reference)
10. [AES-256-GCM Encryption Quick Guide](#10-aes-256-gcm-encryption-quick-guide)
11. [Troubleshooting](#11-troubleshooting)

---

## 1. Project Ecosystem & Links

| Component | Link |
|---|---|
| **`B-U585I-IOT02A` Bench Master (This Repo)** | https://github.com/JithinSreenu/SMT_LMB_BU585_FM_WARE_V_2_0 |
| **EM04 Custom Production Master** | https://github.com/JithinSreenu/Master_Controller_V_0_1 |
| **EM04 Damper Motor Slave (DMC)** | https://github.com/JithinSreenu/Slave_Motor_Controller_V_0_1 |
| **Telemetry Studio GUI (`v1.4.6` Source)** | https://github.com/JithinSreenu/Prosthetic_Telemetry_Studio_V1_4_6 |
| **Windows Installer (`Setup-1.4.6.exe`)** | [Download on Google Drive](https://drive.google.com/file/d/1rQvPAMhU9GvRlzMS0y4KPQJzPj4TyuNd/view?usp=drivesdk) |

---

## 2. What You Need Before Starting

- **ST B-U585I-IOT02A** Discovery Kit + **Micro-USB data cable** (plugged into **`CN8` ST-LINK**).
- **EM04 DMC Slave PCB** (already flashed with `Slave_Motor_Controller_V_0_1`) + 3 female-to-female jumper wires (`3.3 V` UART).
- **Windows PC** with **STM32CubeIDE 1.18.1+** and **Prosthetic Telemetry Studio v1.4.6**.

---

## 3. Building & Flashing the Firmware

1. Open **STM32CubeIDE**.
2. Click **File → Open Projects from File System...** → select `STM32B-U585IIOTA02_IDEAL`.
3. Click **Project → Build Project (`Ctrl+B`)**. Verify `0 errors, 0 warnings` (`Debug/STM32B-U585IIOTA02_IDEAL.elf` created).
4. Connect Micro-USB to **ST-LINK (`CN8`)** on `B-U585I-IOT02A` (top corner near the embedded ST-LINK IC).
5. Click **Run (`Ctrl+F11`)** to flash and start the MCU. Notice green/red LEDs (`LD7`/`LD6`) — green toggles on received UART commands.

---

## 4. Exact Wiring: `B-U585I-IOT02A` ↔ EM04 DMC Slave PCB

### ⚠️ Critical Pin Warning on the EM04 DMC Board
The EM04 DMC PCB has **two separate serial ports**:
1. **`TP205` (`VCP_RX` / `PC11`) & `TP206` (`VCP_TX` / `PC10`)** right next to the ST-LINK pins = **`UART4`** (for standalone PC VCP USB-TTL testing **without** a Master).
2. **`TP304` (`UTX_CANH` / `PB6`) & `TP305` (`URX_CANL` / `PG10`)** on Schematic Page 5 **`MCC INTERFACE`** = **`USART1`** (this is the **Master ↔ Slave port**!).

**Connect these exact 3 wires (`3.3 V` logic only — NEVER 5 V):**

| `B-U585I-IOT02A` Pin | Direction | EM04 DMC Board (`MCC INTERFACE` — `SlaveCard.pdf` Pg 5) |
|---|---|---|
| Arduino **`D1`** (`PD8`, `USART3_TX`) | ───▶ | **`TP305`** (`URX_CANL` → `PG10` `USART1_RX` via `R306 = 0 Ω`) |
| Arduino **`D0`** (`PD9`, `USART3_RX`) | ◀─── | **`TP304`** (`UTX_CANH` → `PB6` `USART1_TX` via `R303 = 0 Ω`) |
| Arduino **`GND`** | ──── | **`TP303`** (`GND`) *(or `TP208`/`TP209` `GND`)* |

- Make sure the DMC PCB is also powered safely (`SYS_LIVE` `3.0–4.2 V` or `+3.3 V` logic supply).
- Keep the `B-U585I-IOT02A` **ST-LINK `CN8`** USB plugged into your PC (supplies power + PC COM port).

---

## 5. Bench Sensor Wiring (Optional Analog Tests)

All analog inputs on `B-U585I-IOT02A` accept **`0 – 3.3 V` only** on Arduino connector **`CN17`**:

| Arduino Pin | MCU Pin | Function | Bench Test Tip |
|---|---|---|---|
| **A0** | `PC0` | Force / Load Cell 1 | 10 kΩ pot across `3V3`/`GND` (or leave tied to `GND` for `0 N`) |
| **A1** | `PC2` | Moment / Load Cell 2 | 10 kΩ pot or `GND` |
| **A2** | `PC4` | Knee Angle A | 10 kΩ pot across `3V3`/`GND` (`0°–120°`) |
| **A3** | `PC5` | Analog Valve Backup | Optional feedback voltage |
| **A4** | `PA7` | Battery Sense (`BATT`) | `3.3 kΩ / 8.2 kΩ` divider (`4.2 V` → `2.99 V` max) |
| **A5** | `PB0` | Knee Angle B (`knee dual 1`) | Second quadrature channel if testing sin/cos mode |

---

## 6. Using Prosthetic Telemetry Studio (`v1.4.6`)

1. Launch **Prosthetic Telemetry Studio v1.4.6**.
2. Top-left **Software Mode**: select **`Unified (Master + Slave)`**.
3. Open **USB / BLE** tab → set Baud **`115200`** → click **Connect USB Serial** → select **`STMicroelectronics STLink Virtual COM Port`**.
4. What you'll see right away:
   - **Overview & Waveforms:** 100 Hz real-time gauges & 60+ FPS Canvas Oscilloscopes.
   - **Slave Motor (DMC) tab:** Automatically sends `dmc stream on` after connecting so live `Cmd1/Pos1`, `Cmd2/Pos2`, `I1/I2` currents, `nFAULT`, and the **Motor & Damper Action Visualizer** animate in real time.

---

## 7. Verifying Master ↔ Slave Communication (`dmc diag` & `dmc ping`)

Open Telemetry Studio → **Serial Monitor** tab and click the quick buttons (or type commands):

1. Click **`Ping Slave`** (`dmc ping`):
   - Sends `GET_BOARD` from `B-U585I-IOT02A` (`PD8`) to DMC (`TP305`/`PG10`) and waits up to 120 ms for DMC's JSON reply back on `PD9`.
   - **Healthy Output:**
     ```text
     {"type":"BOARD","card":"DMC_EM04","supply":"LDO","vcp":"UART4(PC10/11)","swap":0,"sensor":"ANALOG(PA5/PA6)","master":"USART1(PB6/PG10)"}
     DMC PING PASS: RTT=18ms (+1 RX frames, tunnelBytes=135) on USART3 (PD8/PD9)
     ```
   - **Disconnected Output:**
     ```text
     DMC PING FAIL: No reply in 120ms (Total RX=0 CRC_Err=0). Verify PD8->DMC TP305(PG10), PD9<-DMC TP304(PB6), Common GND.
     ```
2. Click **`Slave Link/Diag`** (`dmc diag`):
   - Shows `ONLINE` / `STALE` / `OFFLINE`, hardware `RX`, `TX`, `CRC_Err`, `BadLen`, `UART_Err`, `LastRX` age (`ms`), `Stream=ON|OFF`, and `LastCmd`.
3. Send **`dmc reset`** anytime to zero out all link counters before a fresh test.

---

## 8. Running `Mode Demo` vs `Mode Real`

| Action | Where | What Happens |
|---|---|---|
| **Board Demo Mode** | `Serial Monitor` → **`Mode Demo`** (`mode demo`) | Master generates a 1.1 s 6-phase prosthetic gait wave **and** sends `SWING`/`STANCE` + **20 Hz dual motor targets (`SLAVE_SendDualCmd`)** to the Slave DMC so real motors track the simulated gait! |
| **Board Real Mode** | `Serial Monitor` → **`Mode Real`** (`mode real`) | Default boot mode. Reads real `CN17` `A0–A5` ADCs at 1 kHz, runs `SM_Run()`, and commands the Slave on real `SWING`/`STANCE` transitions (`mode demo` → `mode real` has zero leftover state). |
| **GUI Offline Demo** | `Overview` → **Demo Mode** | Disconnects USB Serial and simulates Master-only charts inside the PC app (does NOT drive boards). |

---

## 9. Complete CLI Command Reference

| Command | Purpose |
|---|---|
| `board`, `sensors`, `adc`, `adc debug` | Board identity (`USART1`/`USART3`/mode), ADC voltages (`mV`) & stuck-sensor diagnostics |
| `batt`, `imu`, `ble status`, `beep` | `batt` prints battery voltage; `imu`/`ble status`/`beep` are EM04 placeholders on `B-U585I-IOT02A` |
| `knee dual <0\|1>` | `0` = single-channel `A2` (`PC4`), `1` = dual sin/cos `atan2f(A5, A2)` |
| `sm`, `set cycles/lmode/mmode/sinput/arm/stance/...` | Inspect or tune gait state machine |
| `slave`, `dmc link`, `dmc diag`, `dmc ping`, `dmc test`, `dmc reset` | Check Master↔Slave `USART3` health, run live ping test, reset counters |
| `dmc status`, `dmc stream on\|off`, `dmc dual <c1> <c2>`, `dmc <cmd>` | Query Slave JSON, toggle 20 Hz `0xAA 0x57` PC stream, drive motors, or tunnel (`dmc GET_BOARD`, `dmc STOP`, `dmc RUN`, `dmc CLEAR_FAULT`) |
| `mode demo`, `mode real`, `demo on`, `demo off`, `halt on\|off`, `reboot` | Mode control, timer control (`1 kHz`), calibration halt, soft reset |
| `get thresholds`, `get coefficients` | Dump Flash/active calibration & threshold limits |
| `crypto status\|on\|off\|hello`, `set key <64hex>` | Manage AES-256-GCM encryption |
| `help dev-access` | Show full firmware command list |

---

## 10. AES-256-GCM Encryption Quick Guide

1. Connect `B-U585I-IOT02A` USB COM port in Telemetry Studio → **USB / BLE** tab.
2. Under **Link Encryption (AES-256-GCM)** click **Generate Random Key** → **One-Click Auto Setup**.
3. Follow the prompt (`reboot` / power cycle) → badge turns **Encrypted · AES-256-GCM**.
4. To return to plaintext: run `crypto off` and `reboot` in Serial Monitor.

---

## 11. Troubleshooting

- **`dmc ping` says `DMC PING FAIL`:**
  - Confirm you wired `D0/D1` to **`TP304/TP305`** (`MCC INTERFACE`), **NOT** `TP205/TP206` (`VCP` near ST-LINK).
  - Confirm `GND` (`TP303` / `TP208`) is connected between both boards.
  - Check DMC power (`SYS_LIVE` / `+3.3 V`) and verify `STM32_SLAVE_MOTOR_CONTROLLER` is flashed & running.
- **Slave telemetry updates, but motors stay `FAULT` / `STOP`:**
  - `SYS_LIVE` is off so `DRV8411A` pulls `PG7` (`M12_NFAULT`) LOW, OR `PA7`/`PB0` `IFB` floats above `1.28 V`. Power `SYS_LIVE` cleanly and click **Clear Fault** on the **Slave Motor (DMC)** tab.
- **Board won't reconnect after `demo off`:**
  - Send `demo on` (resumes 1 kHz control / 100 Hz telemetry timer) or press black Reset button (`NRST`).
