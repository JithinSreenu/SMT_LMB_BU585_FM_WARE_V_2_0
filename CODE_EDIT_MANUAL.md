# Code Edit Manual — `STM32B-U585IIOTA02_IDEAL`

> **Purpose:** Developer quick-reference showing **exactly which file, macro, or function to edit** when modifying pins, rates, state machine thresholds, sensors, CLI commands, Slave link framing, or encryption—without breaking `B-U585I-IOT02A` hardware compatibility.

---

## 1. Quick Lookup: "Where Do I Edit...?"

| What You Want to Change | Exact File | Exact Symbol / Line Block |
|---|---|---|
| **Control loop frequency (`1 kHz`)** | `Core/Src/app_freertos.c` | `osTimerStart(demoStreamTimerHandle, 1);` inside `MX_FREERTOS_Init()` |
| **PC Telemetry stream rate (`100 Hz`)** | `Core/Src/app_freertos.c` | `if (++s_telem_div < 10U)` inside `DemoStreamCallback()` |
| **DMC interleaved stream rate (`20 Hz`)** | `Core/Src/app_freertos.c` | `s_telem_div == 5U` / `if (++s_dmc_div >= 5U)` inside `DemoStreamCallback()` |
| **Demo gait waveform period / amplitudes** | `Core/Src/app_freertos.c` | `fmodf(t, 1.1f)` & `g_values.*` inside `DemoStreamCallback()` (`g_mode != MODE_REAL`) |
| **ADC pin assignments (`A0–A5`)** | `Core/Inc/adc_manager.h`, `Core/Src/adc.c` | `ADC_CH_*` indices + `MX_ADC1_Init()` channel ranks (`ADC_CHANNEL_*`) |
| **Sensor default scales / VREF** | `Core/Inc/adc_manager.h` | `FORCE_SCALE`, `MOMENT_SCALE`, `KNEE_SCALE`, `BATT_SCALE`, `ADC_VREF`, `ADC_MAX_COUNTS` |
| **Single-ch vs Dual-ch Knee math** | `Core/Src/adc_manager.c` | `g_knee_dual_bridge` & `ADC_GetKneeAngle_deg()` |
| **Sensor stuck / flatline thresholds** | `Core/Src/adc_manager.c` | `SENSOR_STUCK_LO`, `SENSOR_STUCK_HI`, `SENSOR_STUCK_N`, `SENSOR_FLAT_VAR`, `SENSOR_FLAT_N` |
| **Default Load Combine / Moment modes** | `Core/Inc/state_machine.h`, `Core/Src/state_machine.c` | `SM_DEFAULT_COMBINE_MODE` (`SM_COMBINE_DIRECT`), `g_mm_mode` (`SM_MOMENT_DIRECT`) |
| **Gait phase voltage/knee bands & window** | `Core/Inc/state_machine.h` | `SM_DEFAULT_WINDOW` (`10`), `SM_DEFAULT_*_MIN/MAX`, `SM_DEFAULT_KNEE_*` |
| **Moment calculation formulas** | `Core/Src/state_machine.c` | `SM_ComputeMoment(float v1, float v2, float force)` |
| **PC Console UART (`USART1` baud/pins)** | `Core/Src/usart.c` | `MX_USART1_UART_Init()` (`115200`), `HAL_UART_MspInit()` (`PA9`/`PA10`) |
| **Slave DMC UART (`USART3` baud/pins)** | `Core/Src/usart.c`, `Core/Inc/slave_comm.h` | `MX_USART3_UART_Init()` (`115200`), `SLAVE_FRESH_MS` (`25`), `SLAVE_ANGLE_MAX` (`10000`) |
| **DMC dual-target scaling / packet bytes** | `Core/Src/slave_comm.c` | `SLAVE_SendDualCmd()`, `SLAVE_BuildDmcPacket()` (`0xAA 0x57`) |
| **Add / modify CLI commands** | `Core/Src/main.c` | `ProcessCommand(char *cmd)` + `help` command string + `UART_SendString()` |
| **Developer `help <key>` password** | `Core/Src/main.c` | `#define HELP_PASSWORD "dev-access"` (line 62) |
| **LED pins / polarity (`PH6`/`PH7`)** | `Core/Src/gpio.c`, `Core/Src/main.c` | `LED_Red_On/Off()`, `LED_Green_On/Off()` (`GPIO_PIN_RESET` = ON) |
| **Crypto PSK Flash Page** | `Core/Inc/crypto.h` | `CRYPTO_FLASH_ADDR` (`0x081FC000`, Bank 2 Page 126) — **never share Page 127 (`coefficients.c`)** |
| **MCU Power Mode (LDO vs SMPS)** | `Core/Src/main.c` | `SystemPower_Config()` (`PWR_LDO_SUPPLY` / `PWR_SMPS_SUPPLY`) |

---

## 2. Developer Recipes

### Recipe A — Changing Telemetry or Control-Loop Rates
In `Core/Src/app_freertos.c`:
1. `demoStreamTimer` period in `MX_FREERTOS_Init()` controls the base tick (`1` = `1 ms` = `1 kHz`).
2. `DemoStreamCallback()` executes every tick:
   * Change `10U` in `if (++s_telem_div < 10U)` to change `0xAA 0x55` rate ($\text{Rate} = \frac{1000}{\text{div}}$ Hz). Keep `s_seqT` in Telemetry Studio (`0.01` s per seq) in mind if changing away from `100 Hz`.
   * Change `5U` in `if (++s_dmc_div >= 5U)` to adjust the `0xAA 0x57` DMC packet rate ($\frac{100}{\text{div}}$ Hz; default `5` = `20 Hz`).
   * Keep `s_telem_div == 5U` offset so `0xAA 0x57` and `0xAA 0x55` DMA transfers never collide on `huart1`.

### Recipe B — Modifying ADC Channels (`ADC1` Polling)
> **STM32U585 Rule:** Pin numbers (`PC4`, `PA7`, `PB0`) do **not** match `ADC_CHANNEL_x` indices. Always check `Core/Src/adc.c` header comments (`DS13086 Table 27`) and `ADC_Pin_Guide.md`.
1. In `Core/Src/adc.c`: configure the GPIO in `HAL_ADC_MspInit()` (`GPIO_MODE_ANALOG`, `GPIO_NOPULL`), update `hadc1.Init.NbrOfConversion`, and assign the exact `ADC_CHANNEL_x` to the desired `ADC_REGULAR_RANK_k`.
2. In `Core/Inc/adc_manager.h`: verify `ADC_NUM_CHANNELS` and `ADC_CH_*` 0-based indices match Ranks `1..N`.
3. Never delete `HAL_ADCEx_Calibration_Start(&hadc1, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED)`—STM32U5 ADC stays powered down (returns 0) without initial calibration.

### Recipe C — Switching Knee Angle Formula (Single-Channel vs Dual Quadrature)
* **Runtime switch:** Send `knee dual 1` (dual `A2 + A5` `atan2f`) or `knee dual 0` (single `A2`) over CLI.
* **Compile-time default:** Edit `static uint8_t g_knee_dual_bridge = 0;` in `Core/Src/adc_manager.c`.
* **Gain/Midpoint tuning:** Inside `ADC_GetKneeAngle_deg()` (`adc_manager.c`), adjust midpoint (`g_adc_vref * 0.5f`) or add a `0.5f` factor if wiring an HMC1512 sensor ($180^\circ$ mechanical cycle = $360^\circ$ electrical).

### Recipe D — Adding a New Gait State Formula or Threshold
1. Edit default phase ranges or window size in `Core/Inc/state_machine.h`.
2. Edit `SM_Combine()` or `SM_ComputeMoment()` in `Core/Src/state_machine.c` to add a new combine (`lmode`) or moment (`mmode`) formula, then update the bounds check in `SM_SetCombineMode()` / `SM_SetMomentMode()`.
3. Notice `g_mode == MODE_REAL` in `DemoStreamCallback()` uses `MOMENT_SCALE` (`ADC_SetMomentScale()`): keep runtime scales at `1.0f` unless calibrating physical Newtons / Newton-meters.

### Recipe E — Adding a CLI Command (and Tunneling to Slave)
1. Open `Core/Src/main.c` → `ProcessCommand(char *cmd)`. (`StringToLower(cmd)` runs automatically before matching, so compare **lowercase** only—except arguments after a prefix if case-sensitive.)
2. Add `else if (strcmp(cmd, "mycmd") == 0)` (or `strncmp`), output status via `UART_SendString(...)`, and append `"mycmd"` to the `help <key>` command string.
3. Keep `UART_SendString()` out of ISR and timer callbacks—call it only from `UartCmdTask` (command handlers and `SLAVE_TunnelDrain()`), where `txBusy` safely serializes blocking `HAL_UART_Transmit` after DMA completion.

---

## 3. Critical Hardware & RTOS Safeguards (Do Not Remove)

1. **`vApplicationTickHook()` → `HAL_IncTick()` (`Core/Src/app_freertos.c`):** FreeRTOS owns SysTick; removing this freezes `HAL_GetTick()`, `SLAVE_FRESH_MS`, ADC polling, and DMA timeouts.
2. **`HAL_ADCEx_Calibration_Start()` (`Core/Src/adc.c`):** Required after `HAL_ADC_Init()` on STM32U5; otherwise all ADC channels return `0`.
3. **Separate Flash Pages (`Core/Inc/crypto.h` vs `coefficients.c`):** Crypto PSK occupies **Bank 2 Page 126 (`0x081FC000`)**; coefficients occupy **Page 127 (`0x081FE000`)**. Erasing one must never overlap the other (8 KB STM32U5 flash pages).
4. **`crypto hello` `txBusy` wait (`Core/Src/main.c`):** Do not revert `crypto hello` back to unguarded `UART_SendDMA()`, or 100 Hz telemetry DMA transfers will cause `"TX busy"` drops during encrypted session setup.
5. **UART Error Auto-Recovery (`Core/Src/main.c` `HAL_UART_ErrorCallback`):** Preserves `USART1` (`HAL_UART_Receive_IT`) and flags `g_slaveLinkError = 1` (`SLAVE_RxService()` recovers `USART3` idle-DMA) so bus noise / hot-plugging never locks up comms.
