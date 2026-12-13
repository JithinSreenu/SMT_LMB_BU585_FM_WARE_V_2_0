# Change Manual — `STM32B-U585IIOTA02_IDEAL` (Production Port & GUI Sync)

> **Release Date:** 2026-12-13  
> **Scope:** Porting production Master functions (`STM32_MASTER_CONTROLLER`) to the `B-U585I-IOT02A` Discovery testbed while preserving all Discovery board pins/peripherals, fixing AES-256-GCM handshake reliability, and pairing with **Prosthetic Telemetry Studio v1.4.0**.

---

## 1. Design Principle: Functional Parity, Hardware Isolation

This firmware runs the **complete production Master application behavior** on the **B-U585I-IOT02A Discovery Kit** so software, protocol, state machine, encryption, and GUI workflows can be bench-validated before deploying to the custom EM04 Master PCB.

| Subsystem | Custom EM04 Production PCB | `B-U585I-IOT02A` Testbed (`IDEAL`) |
|---|---|---|
| **PC Link** | USB Type-C CDC (`PA11/PA12`) + BLE | **`USART1` (`PA9/PA10`) ST-LINK VCP @ 115200-8N1** (Preserved) |
| **DMC Slave Link** | Runtime `USART2` (`PD5/PD6`) / `FDCAN1` (`PB8/PB9`) | **`USART3` (`PD8/PD9`) Idle-DMA @ 115200-8N1** (Preserved) |
| **ADC Sensors** | 5-ch (`PA7`, `PA6`, `PC0`, `PC3`, `PA0`) + I2C3 Fuel Gauge | **6-ch `ADC1` (`PC0`, `PC2`, `PC4`, `PC5`, `PA7`, `PB0`)** (Preserved) |
| **Status LEDs** | `PF1` / `PF5` (`board_config.h` selectable polarity) | **`PH6` / `PH7` Active-Low** (Preserved) |
| **Extra HW** | `IMU` (BMI323), `MAX17260`, `DAC1`, Buzzer, Vib motor | Excluded (uses `B-U585I-IOT02A` pins/ADC directly) |

---

## 2. Firmware File-by-File Change Summary

### 2.1 Multi-Packet Slave Protocol & DMC Telemetry ([`slave_comm.h`](Core/Inc/slave_comm.h), [`slave_comm.c`](Core/Src/slave_comm.c))
* **Before:** Only parsed 7-byte `0x01` spool angle frames and sent 6-byte `0x02` state frames over `huart3`.
* **After:**
  * Kept strictly bound to **`USART3` (`huart3`)** without pulling in `FDCAN1` or `board_config.h`.
  * Enlarged DMA RX buffer (`64 → 128 B`) and generalized variable-length `0xA5` frame parser (`SLAVE_CARRY_MAX = 128`).
  * Added **`0x05` Extended Status (`SlaveExtStatus_t g_slaveExt`)** decoder (`cmd1/2`, `spool1/2`, `i1/2`, `nfault`, `flags`, freshness timestamp).
  * Added **`0x03` Dual Command (`SLAVE_SendDualCmd(angle1_pct, angle2_pct)`)** clamping `0..100%` to `int16 × 100`.
  * Added **`0x10` Bidirectional ASCII CLI Tunnel (`SLAVE_SendTunnelCmd()`, 512 B ring + `SLAVE_TunnelDrain()`)** forwarding Slave responses to the PC console.
  * Added **`SLAVE_BuildDmcPacket(uint8_t *buf25, uint8_t seq)`** emitting `0xAA 0x57` 25-byte unified GUI packets (hardcoding `buf25[22] = 0` for UART link).

### 2.2 Gait State Machine Modes ([`state_machine.h`](Core/Inc/state_machine.h), [`state_machine.c`](Core/Src/state_machine.c))
* Added **`SM_COMBINE_DIRECT (4)`** (`cell1 = A0` direct) and **`SM_MOMENT_DIRECT (3)`** (`v2 = A1` direct) and set them as boot defaults (`SM_DEFAULT_COMBINE_MODE = SM_COMBINE_DIRECT`, `g_mm_mode = SM_MOMENT_DIRECT`) to match EM04 behavior.
* Expanded CLI guards in `SM_SetCombineMode()` (`<= SM_COMBINE_DIRECT`) and `SM_SetMomentMode()` (`<= SM_MOMENT_DIRECT`) and updated `SM_PrintStatus()` (`sm`) strings.
* All legacy multi-cell modes (`SUM/AVG/MAX/MIN` and `FORCE_ARM/DIFF/ABSDIFF`) remain selectable at runtime via `set lmode` and `set mmode`.

### 2.3 Switchable Knee Angle Mode ([`adc_manager.h`](Core/Inc/adc_manager.h), [`adc_manager.c`](Core/Src/adc_manager.c))
* Preserved the 6-channel `B-U585I-IOT02A` polling scan (`A0..A5`).
* Added `ADC_SetKneeDualBridge(uint8_t enable)` / `ADC_GetKneeDualBridge()` (defaults to `0` single-channel `A2` = `PC4`).
* When enabled (`knee dual 1`), `ADC_GetKneeAngle_deg()` computes quadrature angle via `atan2f(A5 - Vref/2, A2 - Vref/2) * 57.2957795f`.
* Updated `ADC_SensorStatus()` (`sensors`) to display `knee_mode=single|dual`.

### 2.4 FreeRTOS Loop Rate, Decimation & Queue Sizing ([`app_freertos.c`](Core/Src/app_freertos.c))
* **Before:** `demoStreamTimer` ran at `10 ms` (100 Hz); `uartRxQueue` was `64` bytes with `osWaitForever`; `cmdBuf` was `128` bytes; moment multiplied by `FORCE_SCALE`.
* **After:**
  * `demoStreamTimer` runs at **`1 ms` (1 kHz)**: `ADC_Poll()` and `SM_Run()` execute every millisecond.
  * PC telemetry (`0xAA 0x55`) decimates cleanly via `s_telem_div` (`1000 / 10 = 100 Hz`).
  * Interleaved **`0xAA 0x57` DMC telemetry (`20 Hz`)** runs on phase slot `s_telem_div == 5` (`s_dmc_div >= 5`) whenever `g_dmcStreamEnabled == 1`.
  * `g_values.moment_Nm` now uses `MOMENT_SCALE` (fixing runtime `ADC_SetMomentScale()` from GUI coefficients).
  * `uartRxQueue` expanded to **`160` bytes**, `cmdBuf` expanded to **`160` bytes**, and `StartUartCmdTask` wakes at least every **`20 ms`** to drain `SLAVE_TunnelDrain()`.

### 2.5 CLI Commands & Crypto Hello DMA Fix ([`main.c`](Core/Src/main.c))
* **Fixed `crypto hello` collision:** Previously returned `"TX busy\r\n"` whenever the 100 Hz DMA stream had `txBusy == 1`. Now polls `txBusy` with `osDelay(1)` for up to **30 ms**, then sends the 19-byte `A5 5A 10 | nonce[16]` hello cleanly over `huart1`.
* **Expanded CLI:** Updated `set lmode (0..4)` & `set mmode (0..3)`, tagged `slave` with `[USART3]`, and added `dmc link`, `dmc stream on|off`, `dmc status`, `dmc dual <c1> <c2>`, `dmc <cmd>`, `knee dual <0|1>`, `board`, and updated `help <key>`.

### 2.6 Build Portability & Verification ([`Debug/makefile`](Debug/makefile))
* Replaced hardcoded old copy path `-T"D:\ONLY test\STM32B-U585IIOTA02_IDEAL - CopyADCONY_ARD\..."` with `-T"../STM32U585AIIXQ_FLASH.ld"`.
* Clean rebuild (`make clean; make -j8 all`) succeeded with **0 errors, 0 warnings** (`text=132604`, `data=696`, `bss=28672`).

---

## 3. Companion GUI Changes (`Prosthetic_Master_GUI` v1.4.0)

* **AES-256-GCM Decryption Sync Fix (`src/app.js`):** Fixed post-2.56s (`s_counter >= 256`) session desync via parallel WebCrypto epoch scanning (`0..2048` + `Counter : N` CLI hint), excised hello bytes from `S.rx`, serialized `helloBusy`, probed burst drops (`+256*k`), and eliminated double `tagFails++`.
* **Windows Split Screen & Fluid Resizing (`main.js`, `src/index.html`):** Lowered `minWidth`/`minHeight` to `360×420`, switched Windows to `titleBarStyle: 'hidden'` + `titleBarOverlay` (`transparent: false`), added collapsible sidebar drawer (`<= 980px`), and wrapped all grids cleanly.
* **High-Precision 60 FPS Oscilloscopes (`src/app.js`, `src/index.html`, `src/index.combined.html`):** Replaced Plotly live waveforms and DMC tracking plots with `<canvas>` HiDPI oscilloscopes (`10×8` graticule, Edge Trigger, Min-Max decimation, hover HUD, A/B Δt/Δy cursors, live RMS/Vpp/Min/Max stats).
* **Rebuilt Outputs (`v1.4.0`):** Both NSIS Installer (`Prosthetic Telemetry Studio-Setup-1.4.0.exe`) and Portable (`Prosthetic Telemetry Studio-Portable-1.4.0.exe`) built and verified.
