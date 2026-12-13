# Operation Manual — `STM32B-U585IIOTA02_IDEAL` + Unified Telemetry Studio `v1.4.0`

> **Target Hardware:** ST **B-U585I-IOT02A Discovery Kit** (`STM32U585`, 160 MHz) acting as the Master Control Card (MCC) bench testbed  
> **Companion GUI:** **Prosthetic Telemetry Studio v1.4.0** (`Prosthetic_Master_GUI`)  
> **Author:** Jithin Sreenu

---

## 1. System Overview & Hardware Connections

Plug the **ST-LINK USB** cable into the PC for board power, SWD flashing, and the **USART1 Virtual COM Port (115200-8N1)**. Connect the Damper Motor Control (DMC) slave board to **USART3**.

| Signal / Interface | `B-U585I-IOT02A` Pin | Connector / Peripheral | Notes |
|---|---|---|---|
| **PC Console & Telemetry** | `PA9` (TX) / `PA10` (RX) | `USART1` (ST-LINK VCP, 115200-8N1) | Sends `0xAA 0x55` (100 Hz), `0xAA 0x57` (20 Hz), and ASCII CLI |
| **Slave DMC Link** | `PD8` (TX) / `PD9` (RX) | `USART3` (115200-8N1, idle-DMA RX) | Sends/receives `0xA5` frames (`0x01/0x02/0x03/0x05/0x10`) + common **GND** |
| **Force / Cell 1** | `PC0` (`ADC1_IN1`) | Arduino `CN17` **A0** | 0–3.3 V analog input (default direct Force in `lmode 4`) |
| **Moment / Cell 2** | `PC2` (`ADC1_IN3`) | Arduino `CN17` **A1** | 0–3.3 V analog input (default direct Moment in `mmode 3`) |
| **Knee Angle (Ch A)** | `PC4` (`ADC1_IN13`) | Arduino `CN17` **A2** | Single-ended knee angle (`knee dual 0`), or Cos/Sin A (`knee dual 1`) |
| **Valve Analog Backup** | `PC5` (`ADC1_IN14`) | Arduino `CN17` **A3** | Used automatically if `USART3` slave frames go stale (> 25 ms) |
| **Battery Monitor** | `PA7` (`ADC1_IN12`) | Arduino `CN17` **A4** | 0–3.3 V divider input |
| **Extra / Knee Ch B** | `PB0` (`ADC1_IN15`) | Arduino `CN17` **A5** | Used with `PC4` for `atan2f` dual-bridge angle when `knee dual 1` |
| **Status LEDs** | `PH6` (Red) / `PH7` (Green) | On-board LEDs | Active-low (`GPIO_PIN_RESET = ON`). Green toggles on USART1 RX bytes. |

---

## 2. Boot Behavior & Operating Modes

At power-on / reset:
1. System clock starts at **160 MHz**; `CRYPTO_Init()` initializes HW/SW AES-256 and RNG and loads persisted PSK/arm state from Flash Bank 2 Page 126 (`0x081FC000`).
2. `COEFF_LoadFromFlash()` restores saved sensor scales/offsets (if present in Page 127).
3. `SLAVE_Init()` arms `USART3` idle-line DMA reception (`128 B` buffer).
4. The `1 kHz` FreeRTOS timer (`demoStreamTimer`, 1 ms period) starts automatically in **`MODE_REAL`**:
   * Runs `ADC_Poll()` and `SM_Run()` at **1000 Hz** (1 kHz).
   * Publishes gait transitions (`SWING = 0`, `STANCE = 1`) over `USART3` via `SLAVE_SendState()`.
   * Decimates and transmits PC telemetry (`0xAA 0x55`) at **100 Hz** (`25 B` plaintext, or `31 B` AES-256-GCM if armed).
   * When `dmc stream on` is active, interleaves `25 B` `0xAA 0x57` Slave DMC frames at **20 Hz** (5 ms offset from Master packets).

### Switching Between Live Hardware (`REAL`) and Simulated (`DEMO`)
* Without sensors attached, floating analog pins produce noise or stuck faults (`0x4000`). Send **`mode demo`** to stream a clean 6-phase clinical gait cycle (`SWING → LOADING → MID-STANCE → TERMINAL-STANCE → PRE-SWING → SWING`, 1.1 s period).
* Send **`mode real`** to return to live `ADC1` sensor acquisition.

---

## 3. Using Prosthetic Telemetry Studio `v1.4.0`

1. Launch **Prosthetic Telemetry Studio v1.4.0** (portable or installed `.exe`).
2. **Windows Split-Screen Ready:** Snap side-by-side (`Win + Left / Win + Right`) with another tool or resize down to `360×420`; at `<= 980 px` width the sidebar collapses into a toggleable drawer (`☰` button in the titlebar).
3. Select **Software Mode → `Unified (Master + Slave)`**, click **Connect USB**, and choose the ST-LINK COM port (`115200` baud). Telemetry begins immediately; Unified mode automatically sends `dmc stream on`.
4. **High-Precision Oscilloscopes (`Waveforms`, `Scope`, and `DMC` tabs):**
   * **Timebase:** Select `50 ms/div` (`0.5s`) up to `6 s/div` (`60s`), or scroll mouse wheel over any trace.
   * **Edge Trigger:** Set `Trig` to `Rising ↗` or `Falling ↘`, pick trigger `Src` (`Force`, `Moment`, `Knee`, `Valve`, `Batt`), and enter threshold `Lvl` to lock repetitive gait cycles. On **Bench Scope**, use **Single** to capture and freeze one triggered sweep.
   * **Inspect & Measure:** Hover any canvas for exact interpolated `(t, value)` readouts; **click** once to drop **Cursor A**, **click** again to drop **Cursor B** for live **`Δt`, `1/Δt` (Hz), and `Δy`**, and **double-click** to clear cursors.
   * **Lock Y / Smooth F/M:** Toggle **Lock Y** to freeze vertical scaling; toggle **Smooth F/M** to linearly reconstruct staircase window averages on display (recordings/CSV exports always stay raw).
5. **Unified DMC Tab (`Slave Motor`):**
   * Adjust **Motor 1 / Motor 2** sliders (`dmc dual <c1> <c2>`), tune PID/limits/polynomial coefficients, or send tunnel commands directly to the Slave MCU (`0x10` tunnel over `USART3`) while watching **Cmd1/Pos1/Cmd2/Pos2** on the 4-trace Motor Oscilloscope.

---

## 4. Enabling Link Encryption (`AES-256-GCM`)

1. Connect USB in **Telemetry Studio → Security / Config** (or use **Auto Setup**).
2. Enter or generate a 64-hex-character Pre-Shared Key (32 bytes) and run:
   * `set key <64hex>`
   * `crypto on`
   * `reboot`
3. Wait ~2 s for USB/COM reconnect, then click **Set + Request** (`crypto hello`).
4. Studio unlocks the AES-256-GCM session (even if the board has already been streaming for minutes with `s_counter >= 256`) and switches the security badge to **Encrypted**.
5. To verify on CLI: run `crypto status` (shows `Armed : ON (v2 31B)`, `Key : set`, HW/SW AES engine, TRNG status, and `Counter`).

---

## 5. Complete CLI Command Reference (`USART1`)

*Note: Bare `help` prints `Restricted. Usage: help <key>`. Send `help dev-access` (`HELP_PASSWORD` in `main.c`) for the on-board command dump.*

### Board, Stream & Mode Control
| Command | Action |
|---|---|
| `board` | Print testbed identity, links (`USART1`/`USART3`), Knee mode (`SINGLE`/`DUAL`), and mode (`REAL`/`DEMO`) |
| `status` / `show` / `smart` | Print LED states (`status`), labelled telemetry (`show`), or state machine summary (`smart` / `sm`) |
| `mode demo` / `mode real` | Switch between synthetic 6-phase gait (`DEMO`) and live `ADC1` (`REAL`) |
| `demo on` / `demo off` | Start / stop the periodic telemetry timer |
| `halt on` / `halt off` / `halt` | Pause telemetry & slave commands for safe coefficient flashing |
| `reboot` | `NVIC_SystemReset()` after 200 ms UART flush |
| `red on\|off`, `green on\|off`, `all on\|off` | Control `PH6` (Red) and `PH7` (Green) LEDs |

### Sensors & Calibration
| Command | Action |
|---|---|
| `sensors` | Print per-channel `A0–A5` raw counts, mV, variance, health (`OK`/`STUCK-LO`/`STUCK-HI`/`FLATLINE`), `knee_mode`, and fault bits |
| `adc` / `adc debug` | Stream live `A0–A5` readings every 500 ms (any key exits) / dump `ADC1` registers |
| `knee dual 0\|1` | `0`: Single-channel `A2` (`PC4`, default); `1`: Dual `atan2f(A5, A2)` around `vref/2` |
| `get thresholds` / `get coefficients` | Print active fault thresholds or runtime scale/offset coefficients |

### State Machine (`sm`)
| Command | Action |
|---|---|
| `set cycles <1..255>` | Window averaging length (1 kHz ticks; default `10` = 10 ms) |
| `set lmode <0..4>` | Load-cell combine: `0=SUM`, `1=AVG`, `2=MAX`, `3=MIN`, **`4=DIRECT`** (default) |
| `set mmode <0..3>` | Moment formula: `0=FORCE_ARM`, `1=DIFF`, `2=ABSDIFF`, **`3=DIRECT`** (default) |
| `set sinput <0..2>` | Decision input: `0=FORCE`, `1=MOMENT`, `2=FORCE_KNEE` |
| `set arm <m>` | Lever arm in meters for `FORCE_ARM`/`DIFF`/`ABSDIFF` |
| `set swmin/swmax/lomin/lomax/msmin/msmax/psmin/psmax/stmin <V>` | Set voltage phase bands |
| `set kswmin/kswmax/klo_min/klo_max/kmsmin/kmsmax/ktermmin/ktermmax/kpremin/kpremax <deg>` | Set knee angle bands for `FORCE_KNEE` |

### Slave DMC Control (`USART3`)
| Command | Action |
|---|---|
| `slave` | Show last state sent to Slave (`SWING`/`STANCE` over `USART3`) |
| `dmc link` | Confirm active inter-board link (`USART3 PD8/PD9 @ 115200`) |
| `dmc stream on\|off` | Enable/disable 20 Hz `0xAA 0x57` DMC telemetry interleaving |
| `dmc status` | Print cached extended Slave status (`spool1/2`, `cmd1/2`, `i1/2`, `nfault`, `en`) as JSON |
| `dmc dual <c1%> <c2%>` | Command Motor 1 and Motor 2 setpoints (`0..100%`) via `0x03` frame |
| `dmc <slave_cmd>` | Tunnel ASCII command to Slave CLI (e.g., `dmc PING`, `dmc SET_PID 1 12 0.8 0.3`) |

### Link Encryption (`AES-256-GCM`)
| Command | Action |
|---|---|
| `set key <64hex>` | Persist 32-byte PSK to Flash Page 126 |
| `crypto on` / `crypto off` | Arm/disarm `31 B` encrypted v2 telemetry |
| `crypto hello` | Wait up to 30 ms for idle DMA, then emit `19 B` `A5 5A 10 \| nonce[16]` |
| `crypto status` | Print armed state, key status, HW/SW AES, RNG, counter, and nonce preview |

---

## 6. Fault Bitmask Reference & Troubleshooting

| Bit Mask | Cause | Recovery |
|---|---|---|
| `0x0001` / `0x0002` | Force over max / under min threshold | Adjust load or update thresholds in Studio |
| `0x0004` | Force/Moment channel (`A0`/`A1`) stuck or flatline | Tie inputs cleanly (0–3.3 V with pull-down) |
| `0x0080` | Knee channel (`A2`) stuck or flatline | Check `PC4` / potentiometer connection |
| `0x0400` | Analog valve backup (`A3`) fail (when `USART3` stale) | Connect Slave on `USART3` (`PD8/PD9`) or wire `A3` |
| `0x2000` | Battery sense (`A4`) fail | Check `PA7` voltage divider |
| `0x4000` / `0x8000` | Global ADC bank stuck near 0 V or VREF | Verify 3.3 V sensor harness and ground |

* **No telemetry on COM port:** Confirm `115200-8N1`, check `PA9/PA10` / ST-LINK VCP, ensure `demo on` wasn't stopped or `halt on` active.
* **Slave valve reads 0%:** Verify `TX ↔ RX` crossover (`PD8 → Slave RX`, `PD9 ← Slave TX`), shared `GND`, and `115200` baud.
