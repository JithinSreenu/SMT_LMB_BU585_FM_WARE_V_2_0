/******************************************************************************
 * @file    usart.c
 * @author  Jithin Sreenu
 ******************************************************************************/
/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    usart.c
  * @brief   This file provides code for the configuration
  *          of the USART instances.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* ========================================================================== */
/*
 * INCLUDES — module dependencies
 * Brings in the USART HAL header which provides UART_HandleTypeDef,
 * DMA_HandleTypeDef, HAL_UART_Init, HAL_DMA_Init, GPIO init macros,
 * NVIC priority/IRQ enable functions, and all USART/DMA/GPDMA peripheral
 * register definitions for the STM32U5 series.
 * Edit notes: add additional headers here if you need extended UART features
 * (e.g. "usart_ex.h" for FIFO threshold APIs).
 */
/* ========================================================================== */
#include "usart.h"

/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/* ========================================================================== */
/*
 * USART & DMA HANDLE DEFINITIONS — peripheral instance handles
 *
 * WHAT:
 *   Global HAL handles for the two USART instances and their associated DMA
 *   channels. These handles are initialized in the MX_*_Init() calls and are
 *   referenced throughout the application to send/receive data.
 *
 * HANDLE TABLE:
 *   huart1                   — USART1 (pins PA9-TX / PA10-RX, AF7)
 *   huart3                   — USART3 (pins PD8-TX / PD9-RX, AF7)
 *   handle_GPDMA1_Channel0  — GPDMA1 Ch0, USART1 TX (mem→periph)
 *   handle_GPDMA1_Channel2  — GPDMA1 Ch2, USART3 TX (mem→periph)
 *   handle_GPDMA1_Channel3  — GPDMA1 Ch3, USART3 RX (periph→mem)
 *
 * WHY:
 *   USART1 is typically used for debug/VCP console output. USART3 is used for
 *   application-level serial communication (e.g. module command interface).
 *   DMA offloads byte-by-byte transfer from the CPU for high-throughput,
 *   non-blocking operation.
 *
 * EDIT NOTES:
 *   - To add a new USART instance, declare a UART_HandleTypeDef here, then
 *     create a corresponding MX_USARTx_UART_Init() and MSP init/deinit.
 *   - DMA handles map to fixed GPDMA1 channel numbers. If swapping channels,
 *     update both the handle name and all references in the MSP init block.
 */
/* ========================================================================== */
UART_HandleTypeDef huart1;
UART_HandleTypeDef huart3;
DMA_HandleTypeDef handle_GPDMA1_Channel0;
DMA_HandleTypeDef handle_GPDMA1_Channel2;
DMA_HandleTypeDef handle_GPDMA1_Channel3;

/* ========================================================================== */
/*
 * MX_USART1_UART_Init — USART1 peripheral initialization
 *
 * WHAT:
 *   Configures USART1 for 115200-8N1 operation with both TX and RX enabled.
 *   No hardware flow control. 16× oversampling, single-bit sampling disabled.
 *   FIFO mode is disabled; TX and RX FIFO thresholds are set to 1/8 (lowest
 *   watermark) though they are inactive while FIFO is off.
 *   The HAL_UART_Init() call triggers HAL_UART_MspInit() which sets up GPIO
 *   (PA9-TX, PA10-RX, AF7), DMA (GPDMA1_Channel0 for TX), and NVIC.
 *
 * WHY:
 *   115200 baud is the standard debug terminal speed on this platform. 8N1
 *   is the most common serial framing, compatible with most UART bridges and
 *   terminal emulators (PuTTY, TeraTerm, etc.). No flow control avoids extra
 *   pin wiring on debug headers. 16× oversampling gives the most robust
 *   sampling window for the given clock rate.
 *
 * EDIT NOTES:
 *   - Change BaudRate for faster/slower links (e.g. 921600 for high-speed).
 *     Verify the USART1 clock source (PCLK2, see MspInit) supports it.
 *   - To enable HW flow control, wire RTS/CTS pins and set HwFlowCtl to
 *     UART_HWCONTROL_RTS_CTS.
 *   - To enable FIFO mode, change DisableFifoMode → EnableFifoMode and
 *     adjust threshold to UART_TXFIFO_THRESHOLD_1_2 or higher for fewer
 *     interrupts at the cost of latency.
 */
/* ========================================================================== */
void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetTxFifoThreshold(&huart1, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetRxFifoThreshold(&huart1, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_DisableFifoMode(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/* ========================================================================== */
/*
 * MX_USART3_UART_Init — USART3 peripheral initialization
 *
 * WHAT:
 *   Configures USART3 identically to USART1 (115200-8N1, TX+RX, no flow
 *   control, 16× oversampling, FIFO disabled). The init call triggers
 *   HAL_UART_MspInit() which sets up GPIO (PD8-TX, PD9-RX, AF7), both TX and
 *   RX DMA channels (GPDMA1_Channel2 for TX, GPDMA1_Channel3 for RX), and
 *   NVIC for USART3 and both DMA channels.
 *
 * WHY:
 *   USART3 is the primary application communication port (e.g. connected to a
 *   radio module, sensor gateway, or external MCU). Using DMA for both TX and
 *   RX enables full-duplex, interrupt-driven transfers without blocking the
 *   CPU in polling loops.
 *
 * EDIT NOTES:
 *   - Changing baud rate here also requires checking the PCLK1 frequency
 *     feeding USART3 in HAL_UART_MspInit (currently no explicit clock config,
 *     unlike USART1 which selects PCLK2).
 *   - If the external module uses a different framing (e.g. 9-bit, parity),
 *     modify WordLength and Parity fields.
 *   - To switch to interrupt-only mode (no DMA), remove the DMA handle
 *     declarations in MspInit and rely on HAL_UART_Transmit_IT / Receive_IT.
 */
/* ========================================================================== */
void MX_USART3_UART_Init(void)
{
    huart3.Instance = USART3;
    huart3.Init.BaudRate = 115200;
    huart3.Init.WordLength = UART_WORDLENGTH_8B;
    huart3.Init.StopBits = UART_STOPBITS_1;
    huart3.Init.Parity = UART_PARITY_NONE;
    huart3.Init.Mode = UART_MODE_TX_RX;
    huart3.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart3.Init.OverSampling = UART_OVERSAMPLING_16;
    huart3.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
    huart3.Init.ClockPrescaler = UART_PRESCALER_DIV1;
    huart3.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    if (HAL_UART_Init(&huart3) != HAL_OK)
    {
        Error_Handler();
    }
    if (HAL_UARTEx_SetTxFifoThreshold(&huart3, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
    {
        Error_Handler();
    }
    if (HAL_UARTEx_SetRxFifoThreshold(&huart3, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
    {
        Error_Handler();
    }
    if (HAL_UARTEx_DisableFifoMode(&huart3) != HAL_OK)
    {
        Error_Handler();
    }
}

/* ========================================================================== */
/*
 * HAL_UART_MspInit — MCU-specific USART pin, clock, DMA & NVIC init
 *
 * WHAT:
 *   HAL callback invoked automatically by HAL_UART_Init(). This function is
 *   the MCU-assembly layer: it enables clocks, configures GPIO pins in
 *   alternate-function mode, initializes DMA channels for TX/RX, links them
 *   to the UART handle, and sets up NVIC interrupt priorities.
 *
 * WHY:
 *   Separating "peripheral logic" (baud, framing) from "MCU wiring" (pins,
 *   clocks, DMA, NVIC) keeps the init code portable. To port this code to a
 *   different STM32 variant, only MspInit/MspDeInit need rewriting.
 *
 * EDIT NOTES:
 *   - Each USART instance has its own block guarded by Instance comparison.
 *   - If you re-map USART pins to different GPIO ports, update the pin/port
 *     and Alternate value in the corresponding block.
 *   - To add a new USART instance, add an else-if block following the same
 *     pattern: clock enable → GPIO init → DMA init → LINKMA → NVIC set.
 *   - NVIC preemption priority (currently 5) can be raised/lowered per
 *     instance to control interrupt nesting behavior.
 */
/* ========================================================================== */
void HAL_UART_MspInit(UART_HandleTypeDef* uartHandle)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};
  /* ------------------------------------------------------------------------ */
  /*
   * USART1 — clock source, GPIO, DMA (TX only), and NVIC
   *
   * CLOCK:   USART1 clocked from PCLK2 (typically 100 MHz on STM32U585).
   *          The PeriphClkInit selects RCC_USART1CLKSOURCE_PCLK2 explicitly.
   *
   * GPIO:    PA9  — USART1_TX  (AF7, push-pull, no pull, low speed)
   *          PA10 — USART1_RX  (AF7, push-pull, no pull, low speed)
   *          Low speed is fine for 115200 baud (rise time << bit period).
   *
   * DMA:     GPDMA1_Channel0 — USART1_TX request, memory→peripheral, byte
   *          width, single burst, normal (non-circular) mode. No RX DMA —
   *          USART1 RX is typically serviced by interrupt (polled or IT).
   *
   * NVIC:    USART1_IRQn at preemption priority 5, subpriority 0.
   *
   * EDIT NOTES:
   *   - To add USART1 RX DMA, configure another GPDMA1 channel with
   *     GPDMA1_REQUEST_USART1_RX and direction PERIPH_TO_MEMORY, then
   *     __HAL_LINKDMA(uartHandle, hdmarx, ...).
   *   - If changing the clock source, update PeriphClkInit and verify baud
   *     error stays under ~2%.
   *   - GPIO speed can be increased to HIGH for baud rates > 1 Mbps.
   */
  /* ------------------------------------------------------------------------ */
  if(uartHandle->Instance==USART1)
  {
  /* USER CODE BEGIN USART1_MspInit 0 */

  /* USER CODE END USART1_MspInit 0 */

  /** Initializes the peripherals clock
  */
    PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USART1;
    PeriphClkInit.Usart1ClockSelection = RCC_USART1CLKSOURCE_PCLK2;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
    {
      Error_Handler();
    }

    /* USART1 clock enable */
    __HAL_RCC_USART1_CLK_ENABLE();

    __HAL_RCC_GPIOA_CLK_ENABLE();
    /**USART1 GPIO Configuration
    PA10     ------> USART1_RX
    PA9     ------> USART1_TX
    */
    GPIO_InitStruct.Pin = GPIO_PIN_10|GPIO_PIN_9;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    GPIO_InitStruct.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* USART1 DMA Init */
    /* GPDMA1_REQUEST_USART1_TX Init */
    handle_GPDMA1_Channel0.State = HAL_DMA_STATE_RESET;
    handle_GPDMA1_Channel0.Instance = GPDMA1_Channel0;
    handle_GPDMA1_Channel0.Init.Request = GPDMA1_REQUEST_USART1_TX;
    handle_GPDMA1_Channel0.Init.BlkHWRequest = DMA_BREQ_SINGLE_BURST;
    handle_GPDMA1_Channel0.Init.Direction = DMA_MEMORY_TO_PERIPH;
    handle_GPDMA1_Channel0.Init.SrcInc = DMA_SINC_INCREMENTED;
    handle_GPDMA1_Channel0.Init.DestInc = DMA_DINC_FIXED;
    handle_GPDMA1_Channel0.Init.SrcDataWidth = DMA_SRC_DATAWIDTH_BYTE;
    handle_GPDMA1_Channel0.Init.DestDataWidth = DMA_DEST_DATAWIDTH_BYTE;
    handle_GPDMA1_Channel0.Init.Priority = DMA_LOW_PRIORITY_LOW_WEIGHT;
    handle_GPDMA1_Channel0.Init.SrcBurstLength = 1;
    handle_GPDMA1_Channel0.Init.DestBurstLength = 1;
    handle_GPDMA1_Channel0.Init.TransferAllocatedPort = DMA_SRC_ALLOCATED_PORT0|DMA_DEST_ALLOCATED_PORT0;
    handle_GPDMA1_Channel0.Init.TransferEventMode = DMA_TCEM_BLOCK_TRANSFER;
    handle_GPDMA1_Channel0.Init.Mode = DMA_NORMAL;
    if (HAL_DMA_Init(&handle_GPDMA1_Channel0) != HAL_OK)
    {
      Error_Handler();
    }

    __HAL_LINKDMA(uartHandle, hdmatx, handle_GPDMA1_Channel0);

    if (HAL_DMA_ConfigChannelAttributes(&handle_GPDMA1_Channel0, DMA_CHANNEL_NPRIV) != HAL_OK)
    {
      Error_Handler();
    }

    /* Clear any stale channel event flags left from a previous session
     * before arming the NVIC line (same hardening as adc.c MX_DMA_Init). */
    __HAL_DMA_CLEAR_FLAG(&handle_GPDMA1_Channel0,
                         DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE |
                         DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP |
                         DMA_FLAG_TO);

    /* Enable GPDMA1 Ch0 IRQ only now, after the handle is fully configured.
     * (Was previously enabled in MX_GPDMA1_Init before the handle existed —
     * a stale flag would fire HAL_DMA_IRQHandler() on a NULL Instance.) */
    HAL_NVIC_SetPriority(GPDMA1_Channel0_IRQn, 5, 0);
    HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel0_IRQn);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel0_IRQn);

    /* USART1 interrupt Init */
    HAL_NVIC_SetPriority(USART1_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
  /* USER CODE BEGIN USART1_MspInit 1 */

  /* USER CODE END USART1_MspInit 1 */
  }

  /* ------------------------------------------------------------------------ */
  /*
   * USART3 — GPIO, DMA (TX + RX), and NVIC
   *
   * CLOCK:   USART3 clocked from PCLK1 (default, no explicit PeriphClkInit
   *          needed if using the stock HCLK configuration).
   *
   * GPIO:    PD8 — USART3_TX  (AF7, push-pull, no pull, low speed)
   *          PD9 — USART3_RX  (AF7, push-pull, no pull, low speed)
   *
   * DMA:     GPDMA1_Channel2 — USART3_TX request, memory→peripheral, byte
   *          width, normal mode, low priority.
   *          GPDMA1_Channel3 — USART3_RX request, peripheral→memory, byte
   *          width (SrcInc fixed, DestInc incremented), normal mode.
   *          Both channels configured as non-privileged (DMA_CHANNEL_NPRIV).
   *
   * NVIC:    Three interrupts enabled at priority 5/0:
   *            - USART3_IRQn         (UART events — IDLE, TC, ERR)
   *            - GPDMA1_Channel2_IRQn (TX DMA completion)
   *            - GPDMA1_Channel3_IRQn (RX DMA completion)
   *
   * EDIT NOTES:
   *   - To disable DMA for USART3 (polling/IT only), remove the channel init
   *     blocks for Channels 2 and 3 and use HAL_UART_Transmit_IT/Receive_IT.
   *   - If using circular DMA for continuous RX (e.g. for a GPS module),
   *     set Channel3.Mode = DMA_CIRCULAR instead of DMA_NORMAL.
   *   - NVIC priorities 5/0 are mid-range; raise to 0 for time-critical
   *     protocols or lower to 7 if this is a background debug port.
   */
  /* ------------------------------------------------------------------------ */
  if(uartHandle->Instance==USART3)
  {
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

    /* USART3 clock source configuration */
    PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USART3;
    PeriphClkInit.Usart3ClockSelection = RCC_USART3CLKSOURCE_PCLK1;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
    {
      Error_Handler();
    }

    __HAL_RCC_USART3_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();

    GPIO_InitStruct.Pin = GPIO_PIN_8 | GPIO_PIN_9;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    GPIO_InitStruct.Alternate = GPIO_AF7_USART3;
    HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

    handle_GPDMA1_Channel2.State = HAL_DMA_STATE_RESET;
    handle_GPDMA1_Channel2.Instance = GPDMA1_Channel2;
    handle_GPDMA1_Channel2.Init.Request = GPDMA1_REQUEST_USART3_TX;
    handle_GPDMA1_Channel2.Init.BlkHWRequest = DMA_BREQ_SINGLE_BURST;
    handle_GPDMA1_Channel2.Init.Direction = DMA_MEMORY_TO_PERIPH;
    handle_GPDMA1_Channel2.Init.SrcInc = DMA_SINC_INCREMENTED;
    handle_GPDMA1_Channel2.Init.DestInc = DMA_DINC_FIXED;
    handle_GPDMA1_Channel2.Init.SrcDataWidth = DMA_SRC_DATAWIDTH_BYTE;
    handle_GPDMA1_Channel2.Init.DestDataWidth = DMA_DEST_DATAWIDTH_BYTE;
    handle_GPDMA1_Channel2.Init.SrcBurstLength = 1;
    handle_GPDMA1_Channel2.Init.DestBurstLength = 1;
    handle_GPDMA1_Channel2.Init.TransferAllocatedPort = DMA_SRC_ALLOCATED_PORT0 | DMA_DEST_ALLOCATED_PORT0;
    handle_GPDMA1_Channel2.Init.TransferEventMode = DMA_TCEM_BLOCK_TRANSFER;
    handle_GPDMA1_Channel2.Init.Mode = DMA_NORMAL;
    handle_GPDMA1_Channel2.Init.Priority = DMA_LOW_PRIORITY_LOW_WEIGHT;
    if (HAL_DMA_Init(&handle_GPDMA1_Channel2) != HAL_OK)
        Error_Handler();
    __HAL_LINKDMA(uartHandle, hdmatx, handle_GPDMA1_Channel2);
    if (HAL_DMA_ConfigChannelAttributes(&handle_GPDMA1_Channel2, DMA_CHANNEL_NPRIV) != HAL_OK)
        Error_Handler();

    /* Clear any stale channel event flags before arming the NVIC line. */
    __HAL_DMA_CLEAR_FLAG(&handle_GPDMA1_Channel2,
                         DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE |
                         DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP |
                         DMA_FLAG_TO);

    handle_GPDMA1_Channel3.State = HAL_DMA_STATE_RESET;
    handle_GPDMA1_Channel3.Instance = GPDMA1_Channel3;
    handle_GPDMA1_Channel3.Init.Request = GPDMA1_REQUEST_USART3_RX;
    handle_GPDMA1_Channel3.Init.BlkHWRequest = DMA_BREQ_SINGLE_BURST;
    handle_GPDMA1_Channel3.Init.Direction = DMA_PERIPH_TO_MEMORY;
    handle_GPDMA1_Channel3.Init.SrcInc = DMA_SINC_FIXED;
    handle_GPDMA1_Channel3.Init.DestInc = DMA_DINC_INCREMENTED;
    handle_GPDMA1_Channel3.Init.SrcDataWidth = DMA_SRC_DATAWIDTH_BYTE;
    handle_GPDMA1_Channel3.Init.DestDataWidth = DMA_DEST_DATAWIDTH_BYTE;
    handle_GPDMA1_Channel3.Init.SrcBurstLength = 1;
    handle_GPDMA1_Channel3.Init.DestBurstLength = 1;
    handle_GPDMA1_Channel3.Init.TransferAllocatedPort = DMA_SRC_ALLOCATED_PORT0 | DMA_DEST_ALLOCATED_PORT0;
    handle_GPDMA1_Channel3.Init.TransferEventMode = DMA_TCEM_BLOCK_TRANSFER;
    handle_GPDMA1_Channel3.Init.Mode = DMA_NORMAL;
    handle_GPDMA1_Channel3.Init.Priority = DMA_LOW_PRIORITY_LOW_WEIGHT;
    if (HAL_DMA_Init(&handle_GPDMA1_Channel3) != HAL_OK)
        Error_Handler();
    __HAL_LINKDMA(uartHandle, hdmarx, handle_GPDMA1_Channel3);
    if (HAL_DMA_ConfigChannelAttributes(&handle_GPDMA1_Channel3, DMA_CHANNEL_NPRIV) != HAL_OK)
        Error_Handler();

    /* Clear any stale channel event flags before arming the NVIC line. */
    __HAL_DMA_CLEAR_FLAG(&handle_GPDMA1_Channel3,
                         DMA_FLAG_TC | DMA_FLAG_HT | DMA_FLAG_DTE |
                         DMA_FLAG_ULE | DMA_FLAG_USE | DMA_FLAG_SUSP |
                         DMA_FLAG_TO);

    HAL_NVIC_SetPriority(USART3_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(USART3_IRQn);

    HAL_NVIC_SetPriority(GPDMA1_Channel2_IRQn, 5, 0);
    HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel2_IRQn);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel2_IRQn);
    HAL_NVIC_SetPriority(GPDMA1_Channel3_IRQn, 5, 0);
    HAL_NVIC_ClearPendingIRQ(GPDMA1_Channel3_IRQn);
    HAL_NVIC_EnableIRQ(GPDMA1_Channel3_IRQn);
  }
}

/* ========================================================================== */
/*
 * HAL_UART_MspDeInit — Reverse of MspInit: disable clock, GPIO, DMA, NVIC
 *
 * WHAT:
 *   HAL callback invoked by HAL_UART_DeInit() or HAL_UART_Init() on failure.
 *   Tears down the MCU-level configuration: disables USART peripheral clock,
 *   de-initializes GPIO pins back to default state, de-initializes DMA
 *   channels, and disables NVIC interrupts.
 *
 * WHY:
 *   Clean teardown is essential for low-power modes (stop/standby), safe
 *   re-initialization, and avoiding dangling interrupt vectors after a
 *   peripheral is disabled.
 *
 * EDIT NOTES:
 *   - Currently covers USART1 only. If USART3 de-init is needed, add an
 *     else-if block for USART3 mirroring the init order: clock disable,
 *     GPIO de-init, DMA de-init (both channels), NVIC disable.
 *   - DMA de-init uses the linked handle (uartHandle->hdmatx/hdmarx), so it
 *     automatically picks the correct channel handle set up by MspInit.
 *   - GPIO_DeInit resets the pin to analog input, saving power.
 */
/* ========================================================================== */
void HAL_UART_MspDeInit(UART_HandleTypeDef* uartHandle)
{

  if(uartHandle->Instance==USART1)
  {
  /* USER CODE BEGIN USART1_MspDeInit 0 */

  /* USER CODE END USART1_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_USART1_CLK_DISABLE();

    /**USART1 GPIO Configuration
    PA10     ------> USART1_RX
    PA9     ------> USART1_TX
    */
    HAL_GPIO_DeInit(GPIOA, GPIO_PIN_10|GPIO_PIN_9);

    /* USART1 DMA DeInit */
    HAL_DMA_DeInit(uartHandle->hdmatx);

    /* USART1 interrupt Deinit */
    HAL_NVIC_DisableIRQ(USART1_IRQn);
  /* USER CODE BEGIN USART1_MspDeInit 1 */

  /* USER CODE END USART1_MspDeInit 1 */
  }
  else if(uartHandle->Instance==USART3)
  {
      __HAL_RCC_USART3_CLK_DISABLE();
      HAL_GPIO_DeInit(GPIOD, GPIO_PIN_8 | GPIO_PIN_9);
      if (uartHandle->hdmatx) HAL_DMA_DeInit(uartHandle->hdmatx);
      if (uartHandle->hdmarx) HAL_DMA_DeInit(uartHandle->hdmarx);
      HAL_NVIC_DisableIRQ(USART3_IRQn);
      HAL_NVIC_DisableIRQ(GPDMA1_Channel2_IRQn);
      HAL_NVIC_DisableIRQ(GPDMA1_Channel3_IRQn);
  }
}

/* USER CODE BEGIN 1 */

/* USER CODE END 1 */

