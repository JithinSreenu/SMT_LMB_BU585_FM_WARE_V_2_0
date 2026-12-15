# STM32B-U585IIOTA02_IDEAL — `B-U585I-IOT02A` Master Testbed Firmware

> **Author:** Jithin Sreenu  
> **Hardware Target:** ST **B-U585I-IOT02A Discovery Kit** (`STM32U585AII6`, 160 MHz Cortex-M33)  
> **Repository:** https://github.com/JithinSreenu/SMT_LMB_BU585_FM_WARE_V_2_0

---

## Ecosystem Repositories & Downloads

| Component | Repository / Download |
|---|---|
| **`B-U585I-IOT02A` Bench Master (This Repo)** | https://github.com/JithinSreenu/SMT_LMB_BU585_FM_WARE_V_2_0 |
| **EM04 Production Master (Custom PCB)** | https://github.com/JithinSreenu/Master_Controller_V_0_1 |
| **EM04 Damper Motor Slave (DMC)** | https://github.com/JithinSreenu/Slave_Motor_Controller_V_0_1 |
| **Telemetry Studio GUI (`v1.4.6` Source)** | https://github.com/JithinSreenu/Prosthetic_Telemetry_Studio_V1_4_6 |
| **Windows Installer (`Setup-1.4.6.exe`)** | [Download from Google Drive (Anyone with link)](https://drive.google.com/file/d/1rQvPAMhU9GvRlzMS0y4KPQJzPj4TyuNd/view?usp=drivesdk) |

---

## Purpose

Runs the full **EM04 Master functional stack** on an off-the-shelf **ST B-U585I-IOT02A** Discovery board so you can test **Telemetry Studio**, **AES-256-GCM encryption**, and a real **EM04 Slave Damper Motor Card (DMC)** before the custom EM04 Master PCB is assembled.

- **PC Console / Telemetry:** ST-LINK Micro-USB (`CN8` -> `USART1` `PA9`/`PA10` @ `115200 8N1`).
- **Master ↔ Slave Link:** Arduino `D1`/`D0` (`USART3` `PD8` TX / `PD9` RX @ `115200 8N1`) with idle-line DMA, TX/RX/CRC error counters, and round-trip **`dmc ping`** / **`dmc diag`** diagnostics.
- **`MODE_DEMO` Drives Slave:** Sending **`mode demo`** generates a realistic 1.1 s prosthetic gait telemetry stream to PC **and** sends `SLAVE_SendState()` + 20 Hz smooth dual setpoints (`SLAVE_SendDualCmd`) to the DMC Slave (zero impact on `MODE_REAL`).

---

## Quick Start (3 Steps)

1. **Install Telemetry Studio:** Run [`Prosthetic Telemetry Studio-Setup-1.4.6.exe`](https://drive.google.com/file/d/1rQvPAMhU9GvRlzMS0y4KPQJzPj4TyuNd/view?usp=drivesdk).
2. **Wire `B-U585I-IOT02A` ↔ EM04 DMC Slave PCB (`3.3 V` logic):**
   - `B-U585I-IOT02A` **`D1` (`PD8` TX)** ───▶ DMC **`TP305`** (`URX_CANL` = `PG10` RX)
   - `B-U585I-IOT02A` **`D0` (`PD9` RX)** ◀─── DMC **`TP304`** (`UTX_CANH` = `PB6` TX)
   - `B-U585I-IOT02A` **`GND`** ─────────── DMC **`TP303`** (`GND`)
   *(Note: Do NOT wire Arduino `D0/D1` to the `TP205/TP206` VCP pins near ST-LINK on the DMC; those belong to `UART4` standalone PC VCP.)*
3. **Connect & Verify:**
   - Plug Micro-USB into **`CN8`** (`ST-LINK`), open Telemetry Studio in **`Unified (Master + Slave)`** mode, connect the COM port (`115200`).
   - Open **`Serial Monitor`** → click **`Ping Slave`** (`dmc ping`) or **`Slave Link/Diag`** (`dmc diag`) to verify wiring (`DMC PING PASS`).
   - Click **`Mode Demo`** (`mode demo`) to drive live simulated gait to both Telemetry Studio and the Slave DMC motors; click **`Mode Real`** (`mode real`) to return to `CN17` `A0–A5` ADC sensors.

---

## Key Pin Map (`B-U585I-IOT02A`)

| Function | MCU Pin | Discovery Header / Connector |
|---|---|---|
| Force / Load Cell 1 (`ADC1_IN1`) | `PC0` | Arduino `CN17` **A0** |
| Moment / Load Cell 2 (`ADC1_IN3`) | `PC2` | Arduino `CN17` **A1** |
| Knee Angle (`ADC1_IN13`) | `PC4` | Arduino `CN17` **A2** (`knee dual 1` adds `A5`) |
| Analog Valve Backup (`ADC1_IN14`) | `PC5` | Arduino `CN17` **A3** |
| Battery Sense (`ADC1_IN12`) | `PA7` | Arduino `CN17` **A4** (`3.3k/8.2k` divider, max `3.3 V` at pin) |
| Extra / Dual-Knee B (`ADC1_IN15`) | `PB0` | Arduino `CN17` **A5** |
| PC Telemetry / CLI (`USART1`) | `PA9` TX / `PA10` RX | On-board **ST-LINK `CN8` VCP** (`115200 8N1`) |
| Slave DMC Link (`USART3`) | `PD8` TX / `PD9` RX | Arduino **`D1` (TX) / `D0` (RX)** (`115200 8N1`) |
| Status LEDs | `PH6` RED / `PH7` GREEN | Active-low (`LD6` / `LD7`) |

---

## Complete Documentation Index

| Document | Description |
|---|---|
| **[`USER_MANUAL.md`](USER_MANUAL.md)** | **Complete Beginner User Manual** — step-by-step setup, exact DMC wiring, GUI guide, link diagnostics, all CLI commands, troubleshooting |
| [`OPERATION_MANUAL.md`](OPERATION_MANUAL.md) | Technical operation reference (AES-256-GCM crypto, telemetry packets, calibration) |
| [`CODE_EDIT_MANUAL.md`](CODE_EDIT_MANUAL.md) | Code edit recipes (`main.c`, `app_freertos.c`, `adc_manager.c`, `slave_comm.c`) |
| [`CHANGE_MANUAL.md`](CHANGE_MANUAL.md) | Porting changelog from legacy IDEAL base to EM04 feature parity |
| [`CHANGELOG.md`](CHANGELOG.md) | Chronological version log |
| [`docs/CONNECTIONS.md`](docs/CONNECTIONS.md) | Sensor divider circuits & `UM2839` hardware cautions |
| [`docs/PROTOCOL.md`](docs/PROTOCOL.md) | Exact `0xAA 0x55`, `0xAA 0x57`, `0xA5`, and `v2` crypto frame byte layouts |
