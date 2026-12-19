# Hardware Changes Required — Bench & Next PCB Revision

> **Applies to:** EM04 DMC Slave PCB (`SlaveCard.pdf`), `B-U585I-IOT02A` Bench Master, and `ESP32 Pedograph` Simulator  
> **Date:** `2026-12-19`  
> **Temporary Software Workaround:** Already applied in firmware (`DMC_USE_INTERNAL_VREFBUF = 1` in `board_config.h`, `4×` ADC averaging & `36-cycle` sampling on `B-U585`, and `addNoise = false` + `Serial.setTimeout(20)` on `ESP32`). Complete the hardware items below when you have access to the boards.

---

## 1. EM04 DMC Slave PCB (`SlaveCard.pdf`) — Critical Fixes

### 1.1 Connect MCU Pin 31 (`VREF+`) to `+3.3V_A` *(CRITICAL — Causes `825 mA` / `OC_M1+OC_M2` / `100%`)*
- **What `SlaveCard.pdf` Page 1 shows:**
  - `U201` (`STM32U585ZIT6Q`) **Pin 31 (`VREF+`)** is only connected to two `4.7 µF` decoupling capacitors (`C220`) to `GND`. It has **no connection to `+3.3V` or `+3.3V_A`**.
  - Because `VREF+` floats near `0 V` when `VREFBUF` is disabled, every `ADC1` channel (`PA5`, `PA6`, `PB0`, `PA7`) pegs at `4095` (`0xFFF`) → `3.30 V × 250 mA/V = 825 mA` (trips software `OC_M1+OC_M2 > 320 mA`) and `100%` damper position even with **no motors and no sensors** connected.
- **Required Hardware Fix:**
  1. **Multimeter check first:** Measure **Pin 31 (`VREF+` / `C220` positive pad)** and **Pin 32 (`VDDA`)** relative to `GND` with the board powered (`SYS_LIVE` on).
     - Confirm Pin 32 (`VDDA`) is `~3.30 V`.
     - Confirm Pin 31 (`VREF+`) is floating / `~0 V` (NOT already shorted to `3.3 V`).
  2. **Solder a short jumper wire** from **`C220` (`VREF+`, Pin 31)** to **`+3.3V_A` (`C204` positive pad)** (or add a `0 Ω` resistor / PCB trace in the next revision).
  3. **After soldering the jumper wire:** Set `#define DMC_USE_INTERNAL_VREFBUF 0` in `STM32_SLAVE_MOTOR_CONTROLLER/Core/Inc/board_config.h`, rebuild, and re-flash!
     > **Safety Rule:** NEVER flash `DMC_USE_INTERNAL_VREFBUF = 1` (`2.5 V` internal reference) onto a board whose `VREF+` (Pin 31) is physically wired to `+3.3V_A`!

### 1.2 Verify `0 Ω` Bridge Resistors on Slave PCB
- **Master Link (`SlaveCard.pdf` Page 5):**
  - `R303` = **`0 Ω`** populated (`PB6 UART_TX` → `TP304 UTX_CANH`)
  - `R306` = **`0 Ω`** populated (`PG10 UART_RX` ← `TP305 URX_CANL`)
  - `R301` & `R305` = **`NC`** (CAN disconnected while using `USART1`)
- **PC / ST-Link VCP (`SlaveCard.pdf` Page 1):**
  - `R220` = **`0 Ω`** populated (`PC10 UART4_TX` → `TP205 VCP_RX`)
  - `R219` = **`0 Ω`** populated (`PC11 UART4_RX` ← `TP206 VCP_TX`)
  - Confirm Slave ST-Link actually has UART VCP pins (not a 4-pin SWD-only ST-Link V2 clone). If ST-Link `RX` is wired to `TP206`, swap wires so `RX → TP205`, `TX → TP206` (or set `DMC_VCP_SWAP_TXRX = 1`).

### 1.3 Open Sensor Inputs During Bench Testing (Optional)
- With **no damper sensors attached**, open `DA1_IN`/`DA2_IN` lines float and `U403` outputs random voltages. For clean zero-baseline bench tests, tie temporary `10 kΩ – 100 kΩ` pull-down resistors from `DA1_IN`/`DA2_IN` to `GND`.
- Note: `M1_IFB`/`M2_IFB` already have `21 kΩ` (`R501`/`R502`) and `10 kΩ` (`R506`/`R507`) pull-downs, so they will read `~0 mA` automatically once `VREF+` is powered.

---

## 2. Inter-Board Wiring & Noise Reduction (`ESP32` + `B-U585` + `EM04 DMC`)

These hardware changes stop the waveform distortion/noise seen on `B-U585` scopes when Slave `TP304` connects to `D0` (`PD9`):

| # | Connection | Hardware Addition | Why It Matters |
|---|---|---|---|
| 1 | **Star Ground (`GND`)** | Tie **`ESP32 GND`**, **`B-U585 GND`**, and **`Slave TP303 GND`** together with short thick wires at **one single point** on `B-U585`. | Eliminates ground-loop return current from `115200 baud` UART bursts, Slave `U102` charge pump, and `40 kHz` PWM coupling into `PC0`/`PC2` ADC. |
| 2 | **`Slave TP304 → B-U585 D0 (PD9)`** | Add a **`220 Ω – 330 Ω` series resistor** right in line with `TP304` and **twist the `TP304` wire with a direct `GND` wire**. | Damps fast digital edge ringing and stops clamp-diode current spikes. |
| 3 | **`ESP32 GPIO25 → B-U585 PC0 (A0)` & `GPIO26 → PC2 (A1)`** | Add a **`1 kΩ` series resistor + `1 µF` ceramic/film capacitor to `GND`** (`fc ≈ 159 Hz`) at the `B-U585` header side. | Smooths ESP32 8-bit DAC staircase (`~12.9 mV/step`) and shunts high-frequency UART/EMI noise to ground. |
| 4 | **Wire Routing** | Route analog wires (`A0/A1`) **physically separated** from digital UART wires (`D0/D1`). | Eliminates capacitive crosstalk between `D0`/`D1` and `A0`/`A1`. |
| 5 | **`B-U585 STMod+ CN2`** | Keep **`CN2` unplugged** while using Arduino `CN13` (`D0`/`D1`). | Per ST UM2839, `CN2` shares `PD8`/`PD9` with `CN13`. |

---

## 3. Summary Checklist for Next PCB Revision (`SlaveCard`)

- [ ] Tie `U201` Pin 31 (`VREF+`) to `+3.3V_A` through a `0 Ω` resistor or ferrite bead + decoupling (`C220` `4.7 µF` + `100 nF`). (Optionally add a solder jumper option for `VREFBUF` vs `+3.3V_A`.)
- [ ] Clarify silkscreen labels on `TP205` / `TP206` to note MCU direction (`MCU_TX/PC10 -> VCP_RX`, `MCU_RX/PC11 <- VCP_TX`).
- [ ] Add `220 Ω` series damping resistor in line with `TP304` (`UTX_CANH` / `PB6`) and `TP305` (`URX_CANL` / `PG10`).
- [ ] Keep `R303`/`R306` marked `0 Ω DNP=NO` for UART builds and `R301`/`R305` `NC` for UART builds.
- [ ] Add optional `100 kΩ` pull-downs on `DA1_IN`/`DA2_IN` pads so open sensor connectors read deterministic `0 V` instead of floating.
