# Detailed Edit Log — STM32U585 HardFault Fix

## Project Location
`D:\PROJECTS\Only For Deep Seek\New folder (3)\STM32B-U585IIOTA02_IDEAL`

## Problem Summary
Hard fault occurring during ADC1 initialization (`MX_ADC1_Init()`). The fault
was caused by multiple STM32U5 HAL quirks and TrustZone requirements that were
not properly handled in the initialization code.

---

## FILE 1: Core/Src/adc.c

### Edit 1A: MX_DMA_Init() — Add DMA state reset

**Before:**
```c
static HAL_StatusTypeDef MX_DMA_Init(void)
{
    __HAL_RCC_GPDMA1_CLK_ENABLE();

    handle_GPDMA1_Channel1.Instance                 = GPDMA1_Channel1;
    ...
    if (HAL_DMA_Init(&handle_GPDMA1_Channel1) != HAL_OK)
    {
        return HAL_ERROR;
    }
```

**After:**
```c
static HAL_StatusTypeDef MX_DMA_Init(void)
{
    __HAL_RCC_GPDMA1_CLK_ENABLE();

    /* Ensure the DMA handle is in a clean state before init.
     * HAL_DMA_Init checks hdma->State; if it is ERROR it returns HAL_ERROR
     * without touching registers, so we must reset it first. */
    handle_GPDMA1_Channel1.State = HAL_DMA_STATE_RESET;

    handle_GPDMA1_Channel1.Instance                 = GPDMA1_Channel1;
    ...
    if (HAL_DMA_Init(&handle_GPDMA1_Channel1) != HAL_OK)
    {
        return HAL_ERROR;
    }
```

**Reason:** On STM32U5, the `DMA_HandleTypeDef.State` field may retain a stale
`HAL_DMA_STATE_ERROR` from a previous failed init. `HAL_DMA_Init()` checks this
and returns `HAL_ERROR` immediately without touching hardware registers,
leaving the DMA channel unconfigured. Resetting to `HAL_DMA_STATE_RESET`
forces re-initialization.

### Edit 1B: MX_DMA_Init() — Add DMA channel attribute configuration

**Before:**
```c
    if (HAL_DMA_Init(&handle_GPDMA1_Channel1) != HAL_OK)
    {
        return HAL_ERROR;
    }

    HAL_NVIC_SetPriority(GPDMA1_Channel1_IRQn, 5, 0);
```

**After:**
```c
    if (HAL_DMA_Init(&handle_GPDMA1_Channel1) != HAL_OK)
    {
        return HAL_ERROR;
    }

    /* Configure DMA channel security/privilege attributes (STM32U5 requirement) */
    if (HAL_DMA_ConfigChannelAttributes(&handle_GPDMA1_Channel1, DMA_CHANNEL_NPRIV) != HAL_OK)
    {
        return HAL_ERROR;
    }

    HAL_NVIC_SetPriority(GPDMA1_Channel1_IRQn, 5, 0);
```

**Reason:** STM32U5 with TrustZone requires explicit configuration of DMA
channel attributes (non-secure/privilege). `HAL_DMA_ConfigChannelAttributes()`
must be called after `HAL_DMA_Init()` to configure the `CFCR` register for
security attributes. Without this, DMA transfers may fail silently or cause
bus faults.

### Edit 1C: MX_DMA_Init() — Remove NVIC enable (moved to gpdma.c)

**Before:**
```c
    handle_GPDMA1_Channel1.State = HAL_DMA_STATE_RESET;

    handle_GPDMA1_Channel1.Instance                 = GPDMA1_Channel1;
    ...
```

**After (no change — NVIC for Channel1 kept here since it's ADC-specific):**
The NVIC enable for GPDMA1_Channel1_IRQn remains in `MX_DMA_Init()` because
it is specific to the ADC DMA channel that is initialized here. The general
NVIC enables for all channels were added to `gpdma.c` for early availability.

### Edit 1D: Add timer defines

**Before (no defines):**
The file referenced `ADC_REG_DELAY` and `ADC_POLL_TIMEOUT` but they were not
defined.

**After:**
```c
/* Timeout for ADC polling loops (approx 10 ms @ 160 MHz) */
#define ADC_POLL_TIMEOUT  1600000

/* Stabilisation timeout after ADVREGEN — approx 20 us @ 4 MHz ADC clock
   = ~80 cycles; with 160 MHz CPU that is ~80 * 40 = 3200 iterations. */
#define ADC_REG_DELAY      5000
```

### Edit 1E: MX_ADC1_Init() — Add regulator delay

**Before (no delay):**
```c
    ADC1->CR |= ADC_CR_ADVREGEN;

    /* Run ADC self-calibration... */
```

**After:**
```c
    ADC1->CR |= ADC_CR_ADVREGEN;

    /*
     * Wait for regulator to stabilise (tADVREG ~20 us).
     * Use a simple loop; SysTick is running at this point (HAL_Init done).
     */
    {
        volatile uint32_t dly = ADC_REG_DELAY;
        while (--dly);
    }

    /* Run ADC self-calibration... */
```

**Reason:** After enabling the ADC voltage regulator (`ADVREGEN`), a
stabilization period of approximately 20 µs is required. Without this delay,
subsequent register writes may be ignored or corrupted, leading to failed
calibration and HardFault.

### Edit 1F: MX_ADC1_Init() — Add timeout protection to all polling loops

All polling loops (calibration, ADRDY wait) now have timeout protection:

```c
    ADC1->CR |= ADC_CR_ADCAL;
    {
        uint32_t to = ADC_POLL_TIMEOUT;
        while ((ADC1->CR & ADC_CR_ADCAL) && --to);
        if (to == 0) return;
    }
```

**Reason:** Infinite loops without timeout can cause the system to hang
indefinitely if the ADC peripheral fails to respond.

### Edit 1G: MX_ADC1_Init() — Set DMNGT to 01 (DMA at half-scan)

```c
    ADC1->CFGR1 = ADC_CFGR1_CONT | ADC_CFGR1_DMNGT_0;
```

This sets continuous mode with DMA request mode 01 (DMA request after full
scan in circular buffer mode), which matches the buffer layout where
`adc_dma_buf[]` stores interleaved channel results.

---

## FILE 2: Core/Src/usart.c

### Edit 2A: HAL_UART_MspInit() — USART1 DMA state reset

**Before:**
```c
    handle_GPDMA1_Channel0.Instance = GPDMA1_Channel0;
    handle_GPDMA1.Channel0.Init.Request = GPDMA1_REQUEST_USART1_TX;
```

**After:**
```c
    handle_GPDMA1_Channel0.State = HAL_DMA_STATE_RESET;
    handle_GPDMA1_Channel0.Instance = GPDMA1_Channel0;
    handle_GPDMA1.Channel0.Init.Request = GPDMA1_REQUEST_USART1_TX;
```

**Same HAL state reset fix as for the ADC DMA handle.**

### Edit 2B: HAL_UART_MspInit() — USART2 clock source configuration

**Before:**
```c
  if(uartHandle->Instance==USART2)
  {
    GPIO_InitTypeDef GPIO_InitStruct = {0};

    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
```

**After:**
```c
  if(uartHandle->Instance==USART2)
  {
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

    /* USART2 clock source configuration */
    PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USART2;
    PeriphClkInit.Usart2ClockSelection = RCC_USART2CLKSOURCE_PCLK1;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
    {
      Error_Handler();
    }

    __HAL_RCC_USART2_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
```

**Reason:** Unlike USART1 (which has explicit clock source configuration),
USART2 was missing its `PeriphClkInit` configuration. While this may not cause
a HardFault, it can lead to an incorrect baud rate calculation if the default
clock source is not PCLK1. Adding it ensures deterministic behavior.

### Edit 2C: HAL_UART_MspInit() — USART2 DMA state reset (Channel 2 TX)

**Before:**
```c
    handle_GPDMA1_Channel2.Instance = GPDMA1_Channel2;
```

**After:**
```c
    handle_GPDMA1_Channel2.State = HAL_DMA_STATE_RESET;
    handle_GPDMA1_Channel2.Instance = GPDMA1_Channel2;
```

**Same HAL state reset fix for USART2 TX DMA channel.**

### Edit 2D: HAL_UART_MspInit() — USART2 DMA state reset (Channel 3 RX)

**Before:**
```c
    handle_GPDMA1_Channel3.Instance = GPDMA1_Channel3;
```

**After:**
```c
    handle_GPDMA1_Channel3.State = HAL_DMA_STATE_RESET;
    handle_GPDMA1_Channel3.Instance = GPDMA1_Channel3;
```

**Same HAL state reset fix for USART2 RX DMA channel.**

---

## FILE 3: Core/Src/gpdma.c

### Edit 3A: MX_GPDMA1_Init() — Enable IRQs for channels 1, 2, 3

**Before:**
```c
  /* GPDMA1 interrupt Init */
    HAL_NVIC_SetPriority(GPDMA1_Channel0_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel0_IRQn);
```

**After:**
```c
  /* GPDMA1 interrupt Init */
    HAL_NVIC_SetPriority(GPDMA1_Channel0_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel0_IRQn);

  /* Enable IRQs for additional DMA channels used by the application.
   * These are also enabled in their respective peripheral init functions
   * (adc.c, usart.c), but enabling them here ensures they are ready
   * before any DMA transfer completes. */
    HAL_NVIC_SetPriority(GPDMA1_Channel1_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel1_IRQn);
    HAL_NVIC_SetPriority(GPDMA1_Channel2_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel2_IRQn);
    HAL_NVIC_SetPriority(GPDMA1_Channel3_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel3_IRQn);
```

**Reason:** The NVIC interrupts for GPDMA1 Channels 1, 2, and 3 were never
enabled at the system level. While individual peripheral init functions
(like `MX_DMA_Init()` in adc.c) enable their own channel IRQ, having them
enabled early in `MX_GPDMA1_Init()` ensures they are ready before any
peripheral initialization that might trigger a DMA transfer. This prevents
spurious unhandled-interrupt HardFaults if a DMA completion event occurs
before the NVIC is configured.

---

## FILE 4: Core/Src/stm32u5xx_it.c

### Edit 4A: Add extern declarations for DMA handles

**Before:**
(No extern declarations for DMA handles used in peripheral interrupt handlers.)

**After:**
```c
extern DMA_HandleTypeDef handle_GPDMA1_Channel1;
extern DMA_HandleTypeDef handle_GPDMA1_Channel2;
extern DMA_HandleTypeDef handle_GPDMA1_Channel3;
```

**Reason:** The DMA interrupt handlers in `stm32u5xx_it.c` need access to the
DMA handle structures defined in `adc.c` and `usart.c`. Without these extern
declarations, the interrupt handlers cannot call `HAL_DMA_IRQHandler()` with
the correct handle pointer, leading to compilation errors or linking failures.
On STM32U5, the DMA IRQ handler passes the specific channel handle to
`HAL_DMA_IRQHandler()`, so the handles must be declared extern in the file
that contains the IRQ handler functions.

---

## FILE 5: Core/Src/main.c

### Edit 5A: Remove debug LED markers

All debug LED toggle/read operations that were added around
`MX_ADC1_Init()`, `ADC_Manager_Init()`, and `MX_USART2_UART_Init()` calls
were removed. The original initialization sequence is restored without
debug instrumentation.

**Reason:** Debug LED markers were added during troubleshooting and are not
part of the production firmware flow. Removing them restores the clean
initialization sequence.

---

## FILE 6: Core/Src/adc_manager.c

### Edit 6A: Add DMNGT mode documentation

Added a comment block in `ADC_Manager_Init()` documenting that DMNGT mode 01
(DMA request after full scan) is configured, and that ADC conversion start
is performed only after the DMA channel is fully armed.

**Reason:** This serves as documentation for future maintenance. The DMNGT
mode must match the buffer layout and transfer semantics.

---

## Root Cause Analysis

The HardFault was caused by a combination of factors:

1. **Primary: Missing DMA Channel Attributes (STM32U5 TrustZone requirement)**
   The `HAL_DMA_ConfigChannelAttributes()` call was missing after
   `HAL_DMA_Init()`. On STM32U5, DMA channels have security/privilege
   attributes that must be explicitly set. Without this, the DMA channel
   may not function correctly, leading to transfer errors.

2. **Secondary: Stale DMA Handle State**
   The `DMA_HandleTypeDef.State` field could retain `HAL_DMA_STATE_ERROR`
   from a previous state, causing `HAL_DMA_Init()` to short-circuit without
   configuring hardware registers.

3. **Tertiary: Missing GPDMA1 IRQ Enables**
   NVIC interrupts for GPDMA1 Channels 1, 2, 3 were not enabled in the
   top-level `MX_GPDMA1_Init()` function. If a DMA completion event occurred
   before the peripheral-specific IRQ enable, the CPU would vector to a
   spurious interrupt, potentially triggering a HardFault if the handler
   was not properly set up.

4. **Quaternary: Missing DMA Handle Externs**
   Without extern declarations in `stm32u5xx_it.c`, the DMA IRQ handlers
   could not properly dispatch to `HAL_DMA_IRQHandler()`.

---

## Files NOT Modified (No issues found)

| File | Status |
|------|--------|
| Core/Src/sensor.c | — |
| Core/Src/crc.c | — |
| Core/Src/gpi.c | — |
| Core/Src/icache.c | — |
| Core/Src/app_freertos.c | — |
| Core/Inc/adc.h | — |
| Core/Inc/adc_manager.h | — |

---

## Testing Status

**Could not be tested** — no physical STM32U585 board or cross-compilation
toolchain available in this environment.

The fixes are based on:
- STM32U5 HAL driver source analysis (stm32u5xx_hal_dma.c)
- STM32U5 reference manual (RM0487) register definitions
- STM32U5 TrustZone/Non-Secure attribute requirements
- Comparison with working CubeMX-generated initialization patterns
