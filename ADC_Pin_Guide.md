# STM32 ADC — Changing / Adding Pins (Universal Guide)

Applies to any STM32 + STM32Cube HAL project (written for this project: B-U585I-IOT02A, STM32U585, FreeRTOS, polling mode).

---

## 1. The big picture

Every ADC conversion on STM32 boils down to 4 things:

1. **ADC clock enabled** (once per ADC instance)
2. **Channel selected** (`ADC_CHANNEL_x` in `HAL_ADC_ConfigChannel`)
3. **GPIO pin put in analog mode** (`HAL_GPIO_Init` with `GPIO_MODE_ANALOG`)
4. **Read the result** (`HAL_ADC_Start` → `HAL_ADC_PollForConversion` → `HAL_ADC_GetValue`)

That's it. Changing pins = changing steps 2 and 3. Nothing else.

---

## 2. CRITICAL: how to find a pin's channel number

**The channel number is a property of the MCU, not of your code.**
`ADC_CHANNEL_1` does NOT mean "the pin called PA1". It means "ADC input IN1", and each chip family maps IN1..INx to different physical pins.

Example that burned this project: on STM32U585,
- `ADC_CHANNEL_1`  = **PC0** (Arduino A0)
- `ADC_CHANNEL_3`  = **PC2** (Arduino A1)
- `ADC_CHANNEL_5`  = **PA0**
- `ADC_CHANNEL_6`  = **PA1**
- `ADC_CHANNEL_8`  = **PA3**
- `ADC_CHANNEL_13` = **PC4** (Arduino A2)

### How to look it up — 3 methods:

**Method A — CubeMX (recommended, zero mistakes):**
1. Open the `.ioc` in STM32CubeMX
2. In the pinout view, click the pin (e.g. PC0)
3. Select `ADC1_INx` from the menu — CubeMX shows the correct channel name
4. Click "Generate Code"

**Method B — Datasheet:** search the chip datasheet's "Alternate function table" for the pin → it lists `ADC1_INx`.

**Method C — STM32 Arduino core (handy tables):** `Arduino_Core_STM32/variants/<family>/PeripheralPins.c` has the full pin→ADC map. For the U5 family (verified against STM32U585AIIx.xml, CubeMX DB 6.0.180 — matches DS13086 Table 27):

| MCU pin | ADC1 channel | Arduino pin (B-U585I-IOT02A) |
|---------|--------------|------------------------------|
| PC0 | 1 | A0 |
| PC1 | 2 | — |
| PC2 | 3 | A1 |
| PC3 | 4 | — |
| PA0 | 5 | — |
| PA1 | 6 | — |
| PA2 | 7 | — |
| PA3 | 8 | — |
| PA4 | 9 | — |
| PA5 | 10 | — |
| PA6 | 11 | — |
| PA7 | 12 | A4 (I2C1_SDA) |
| PC4 | 13 | A2 |
| PC5 | 14 | A3 |
| PB0 | 15 | A5 (I2C1_SCL) |
| PB1 | 16 | — |
| PB2 | 17 | — |

> **U5 trap:** the channel number is NOT the pin number. `ADC_CHANNEL_1` is PC0, `ADC_CHANNEL_5` is PA0, `ADC_CHANNEL_13` is PC4. Using an F4/G4-style mapping (e.g. PA0=IN1, PC0=IN12) makes every channel read 0 because the ADC samples a different, unconnected pin.

---

## 3. Changing the pin (e.g. from PC0 to PA1)

Edit **3 places** in `Core/Src/adc.c`:

### 3.1 Channel config in `MX_ADC1_Init()`
```c
sConfig.Channel = ADC_CHANNEL_6;      /* PA1 = ADC1_IN6 */
sConfig.Rank = ADC_REGULAR_RANK_1;
sConfig.SamplingTime = ADC_SAMPLETIME_12CYCLES;
sConfig.SingleDiff = ADC_SINGLE_ENDED;
sConfig.OffsetNumber = ADC_OFFSET_NONE;
sConfig.Offset = 0;
if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
{
  Error_Handler();
}
```

### 3.2 GPIO in `HAL_ADC_MspInit()` (this is where the pin physically gets used)
```c
if(hadc->Instance==ADC1)
{
  /* (clock source config stays as is) */

  __HAL_RCC_GPIOA_CLK_ENABLE();              /* <-- port of the new pin */

  GPIO_InitStruct.Pin  = GPIO_PIN_1;         /* <-- pin number */
  GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);    /* <-- port */
}
```

### 3.3 Cleanup in `HAL_ADC_MspDeInit()`
```c
HAL_GPIO_DeInit(GPIOA, GPIO_PIN_1);
```

> **Port ↔ clock ↔ macro quick map:**
> | Port | Clock macro | HAL_GPIO_Init arg |
> |------|-------------|-------------------|
> | PA | `__HAL_RCC_GPIOA_CLK_ENABLE()` | `GPIOA` |
> | PB | `__HAL_RCC_GPIOB_CLK_ENABLE()` | `GPIOB` |
> | PC | `__HAL_RCC_GPIOC_CLK_ENABLE()` | `GPIOC` |
> | ... | `__HAL_RCC_GPIOx_CLK_ENABLE()` | `GPIOx` |

> **Pin macro:** `GPIO_PIN_0` … `GPIO_PIN_15`. A 32-bit mask — can be OR-combined: `GPIO_PIN_0 | GPIO_PIN_1`.

---

## 4. Adding a second channel (e.g. PC0 = A0 and PC2 = A1)

### 4.1 Config — enable scan, raise the count, add the channel
In `MX_ADC1_Init()`:
```c
hadc1.Init.ScanConvMode    = ADC_SCAN_ENABLE;   /* was DISABLE */
hadc1.Init.NbrOfConversion = 2;                 /* was 1 */

/* Channel 1: PC0 (Arduino A0) */
sConfig.Channel = ADC_CHANNEL_1;
sConfig.Rank    = ADC_REGULAR_RANK_1;
HAL_ADC_ConfigChannel(&hadc1, &sConfig);

/* Channel 2: PC2 (Arduino A1) — configure the SAME struct again */
sConfig.Channel = ADC_CHANNEL_3;
sConfig.Rank    = ADC_REGULAR_RANK_2;
HAL_ADC_ConfigChannel(&hadc1, &sConfig);
```

### 4.2 GPIO — add the pin to MspInit
```c
__HAL_RCC_GPIOC_CLK_ENABLE();                  /* both pins are on port C */

GPIO_InitStruct.Pin  = GPIO_PIN_0 | GPIO_PIN_2;  /* both at once */
GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
GPIO_InitStruct.Pull = GPIO_NOPULL;
HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);
```

### 4.3 Reading — start once, poll per rank
```c
uint16_t read2ch(void)
{
  uint16_t vals[2];
  HAL_ADC_Start(&hadc1);                       /* starts the whole sequence */

  HAL_ADC_PollForConversion(&hadc1, 100);      /* rank 1 done */
  vals[0] = (uint16_t)HAL_ADC_GetValue(&hadc1);/* = ADC_CHANNEL_1 (PC0) */

  HAL_ADC_PollForConversion(&hadc1, 100);      /* rank 2 done */
  vals[1] = (uint16_t)HAL_ADC_GetValue(&hadc1);/* = ADC_CHANNEL_3 (PC2) */

  HAL_ADC_Stop(&hadc1);
  return vals[0];
}
```

**Rule:** values come back in **rank order**, not channel-number order.

---

## 5. Adding a third/fourth channel

Same recipe — bump `NbrOfConversion`, add `sConfig.Channel` + `sConfig.Rank = ADC_REGULAR_RANK_3/4/...` blocks, add pins to the GPIO init, and poll/read N times. Max rank on STM32 = 16 conversions.

---

## 6. Universal checklist (use for ANY pin change)

- [ ] 1. Look up the channel: pin → `ADCx_INy` → `ADC_CHANNEL_y` (datasheet / CubeMX)
- [ ] 2. `sConfig.Channel = ADC_CHANNEL_y;` set in `MX_ADCx_Init()`
- [ ] 3. Port clock enabled: `__HAL_RCC_GPIO<x>_CLK_ENABLE()`
- [ ] 4. Pin set to analog in `HAL_ADC_MspInit()`: `HAL_GPIO_Init(GPIO<x>, ...)` with `GPIO_PIN_<n>`
- [ ] 5. DeInit mirrors the pin in `HAL_ADC_MspDeInit()`
- [ ] 6. If >1 channel: `ScanConvMode = ADC_SCAN_ENABLE`, `NbrOfConversion = N`, ranks 1..N
- [ ] 7. Read values in rank order

---

## 7. Common mistakes (all produce "0" or garbage)

| Symptom | Cause | Fix |
|---------|-------|-----|
| Always 0.000 V | Pin configured for channel X but wire on channel Y's pin | Match pin ↔ channel (Section 2) |
| Always 0.000 V | Pin not in analog mode (still GPIO) | `GPIO_MODE_ANALOG` in MspInit |
| Always 0.000 V | Pin left floating / tied to GND | Wire pot wiper + pull-up to 3.3 V |
| Jumps between extremes | Floating pin picking up noise | Don't leave ADC pins unconnected; `GPIO_NOPULL` is fine for pots |
| Only reads first channel | Forgot rank 2+ / scan mode / NbrOfConversion | Section 4 |
| ADC not starting | ADC clock not enabled | `__HAL_RCC_ADC12_CLK_ENABLE()` (or `ADC34` etc.) |
| Wrong scale (0–4095 vs 0–1023) | Arduino AVR reference | STM32 U5 ADC is 12-bit → mV = raw × 3300 / 4095 |

---

## 8. Quick reference — this project's files

| What | Where |
|------|-------|
| ADC channel + config | `Core/Src/adc.c` → `MX_ADC1_Init()` |
| GPIO pin (analog mode) | `Core/Src/adc.c` → `HAL_ADC_MspInit()` |
| Pin cleanup | `Core/Src/adc.c` → `HAL_ADC_MspDeInit()` |
| Read function | `Core/Src/adc.c` → `ADC_Read()` / `ADC_ReadVoltage()` |
| Task that prints | `Core/Src/app_freertos.c` → `StartAnalogTask()` |
| Prototypes | `Core/Inc/adc.h` |
| HAL module enable | `Core/Inc/stm32u5xx_hal_conf.h` → `HAL_ADC_MODULE_ENABLED` |
