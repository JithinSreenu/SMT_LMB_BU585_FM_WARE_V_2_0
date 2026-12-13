/******************************************************************************
 * @file    stm32u5xx_it.c
 * @author  Jithin Sreenu
 ******************************************************************************/
/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    stm32u5xx_it.c
  * @brief   Interrupt Service Routines.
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
/* FILE: stm32u5xx_it.c — Interrupt Service Routines                          */
/*                                                                             */
/* This file implements the interrupt handlers for peripherals used in the     */
/* prosthetic knee telemetry firmware. Each handler calls the corresponding    */
/* HAL driver ISR function which dispatches to user callbacks.                 */
/*                                                                             */
/* INTERRUPT HANDLER TABLE:                                                    */
/*                                                                             */
/*   Handler                   | Peripheral        | Priority | Purpose        */
/*   --------------------------+-------------------+----------+--------------- */
/*   GPDMA1_Channel0_IRQHandler| GPDMA1 Ch0        | 5        | USART1 TX DMA  */
/*   GPDMA1_Channel2_IRQHandler| GPDMA1 Ch2        | 5        | USART3 TX DMA  */
/*   GPDMA1_Channel3_IRQHandler| GPDMA1 Ch3        | 5        | USART3 RX DMA  */
/*   USART1_IRQHandler         | USART1            | 5        | CLI + Telemetry*/
/*   USART3_IRQHandler         | USART3            | 5        | Slave UART     */
/*   SysTick_Handler           | SysTick           | 15       | RTOS tick      */
/*                                                                             */
/* NOTE: GPDMA1_Channel1 (ADC1 DMA) has no handler here — this project reads   */
/*       the ADC in polling mode (see adc.c / adc_manager.c), no ADC DMA.      */
/*                                                                             */
/* EDIT NOTES:                                                                 */
/*   - Add new peripheral IRQ handlers below the USART section                 */
/*   - Enable the IRQ in the peripheral's MSP init function (usart.c, etc.)   */
/*   - Priority group 4 (4 preempt bits, 0 sub bits) as set in CubeMX         */
/* ========================================================================== */

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "stm32u5xx_it.h"
#include "FreeRTOS.h"
#include "task.h"
/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "usart.h"
#include "adc.h"
#include <stdio.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN TD */

/* USER CODE END TD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/*
 * Fault_Dump — print the fault registers over USART1, then light the RED LED.
 * Extracts the stacked PC/LR of the faulting instruction from the exception
 * frame on the active stack (Cortex-M33 frame: R0..R3,R12,LR,PC,xPSR →
 * PC at offset +24, LR at +20 from the stack pointer).
 *
 * CFSR decode (Cortex-M33):
 *   MMFSR [7:0]:   0x01 IACCVIOL, 0x02 DACCVIOL (data access violation),
 *                  0x08 MSTKERR, 0x10 MUNSTKERR
 *   BFSR  [15:8]:  0x100 IBUSERR, 0x200 PRECISERR, 0x400 IMPRECISERR,
 *                  0x800 BFARVALID
 *   UFSR  [31:16]: 0x10000 UNDEFINSTR, 0x40000 INVPC, 0x80000 INVSTATE,
 *                  0x100000 DIVBYZERO
 *   MMARVALID = bit 7 of MMFSR (0x0080) → MMFAR holds the faulting address.
 *   HFSR.FORCED (0x40000000): fault escalated by the processor.
 */
static void Fault_Dump(const char *faultName)
{
  volatile uint32_t cfsr  = SCB->CFSR;
  volatile uint32_t hfsr  = SCB->HFSR;
  volatile uint32_t mmfar = SCB->MMFAR;
  volatile uint32_t bfar  = SCB->BFAR;
  volatile uint32_t psp   = 0;
  volatile uint32_t msp   = 0;
  volatile uint32_t ctrl  = 0;
  volatile uint32_t pc    = 0;
  volatile uint32_t lr    = 0;
  char buf[160];

  __asm volatile ("mrs %0, psp"     : "=r" (psp));
  __asm volatile ("mrs %0, msp"     : "=r" (msp));
  __asm volatile ("mrs %0, control" : "=r" (ctrl));

  if (ctrl & 2U) /* PSP active → exception frame on task stack */
  {
    pc = *(uint32_t *)(psp + 24);
    lr = *(uint32_t *)(psp + 20);
  }
  else            /* MSP active → exception frame on main stack */
  {
    pc = *(uint32_t *)(msp + 24);
    lr = *(uint32_t *)(msp + 20);
  }

  HAL_GPIO_WritePin(LED_RED_GPIO_Port, LED_RED_Pin, GPIO_PIN_RESET); /* RED ON */

  sprintf(buf, "\r\n=== %s ===\r\n", faultName);
  HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)strlen(buf), 1000);

  sprintf(buf, "CFSR=0x%08lX  HFSR=0x%08lX\r\n", (unsigned long)cfsr, (unsigned long)hfsr);
  HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)strlen(buf), 1000);

  sprintf(buf, "MMFAR=0x%08lX  BFAR=0x%08lX\r\n", (unsigned long)mmfar, (unsigned long)bfar);
  HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)strlen(buf), 1000);

  sprintf(buf, "PC=0x%08lX  LR=0x%08lX\r\n", (unsigned long)pc, (unsigned long)lr);
  HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)strlen(buf), 1000);

  sprintf(buf, "MSP=0x%08lX  PSP=0x%08lX  CONTROL=0x%08lX\r\n",
          (unsigned long)msp, (unsigned long)psp, (unsigned long)ctrl);
  HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)strlen(buf), 1000);
}

/* USER CODE END 0 */

/* External variables --------------------------------------------------------*/
extern DMA_HandleTypeDef handle_GPDMA1_Channel0;
extern DMA_HandleTypeDef handle_GPDMA1_Channel2;
extern DMA_HandleTypeDef handle_GPDMA1_Channel3;
extern UART_HandleTypeDef huart1;
/* USER CODE BEGIN EV */

/* USER CODE END EV */

/******************************************************************************/
/*           Cortex Processor Interruption and Exception Handlers          */
/******************************************************************************/
/**
  * @brief This function handles Non maskable interrupt.
  */
void NMI_Handler(void)
{
  /* USER CODE BEGIN NonMaskableInt_IRQn 0 */

  /* USER CODE END NonMaskableInt_IRQn 0 */
  /* USER CODE BEGIN NonMaskableInt_IRQn 1 */
   while (1)
  {
  }
  /* USER CODE END NonMaskableInt_IRQn 1 */
}

/**
  * @brief This function handles Hard fault interrupt.
  */
void HardFault_Handler(void)
{
  /* USER CODE BEGIN HardFault_IRQn 0 */
  Fault_Dump("HARD FAULT");
  /* USER CODE END HardFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_HardFault_IRQn 0 */
    /* USER CODE END W1_HardFault_IRQn 0 */
  }
}

/**
  * @brief This function handles Memory management fault.
  */
void MemManage_Handler(void)
{
  /* USER CODE BEGIN MemoryManagement_IRQn 0 */
  Fault_Dump("MEM MANAGE FAULT");
  /* USER CODE END MemoryManagement_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_MemoryManagement_IRQn 0 */
    /* USER CODE END W1_MemoryManagement_IRQn 0 */
  }
}

/**
  * @brief This function handles Prefetch fault, memory access fault.
  */
void BusFault_Handler(void)
{
  /* USER CODE BEGIN BusFault_IRQn 0 */
  Fault_Dump("BUS FAULT");
  /* USER CODE END BusFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_BusFault_IRQn 0 */
    /* USER CODE END W1_BusFault_IRQn 0 */
  }
}

/**
  * @brief This function handles Undefined instruction or illegal state.
  */
void UsageFault_Handler(void)
{
  /* USER CODE BEGIN UsageFault_IRQn 0 */
  Fault_Dump("USAGE FAULT");
  /* USER CODE END UsageFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_UsageFault_IRQn 0 */
    /* USER CODE END W1_UsageFault_IRQn 0 */
  }
}

/**
  * @brief This function handles Debug monitor.
  */
void DebugMon_Handler(void)
{
  /* USER CODE BEGIN DebugMonitor_IRQn 0 */

  /* USER CODE END DebugMonitor_IRQn 0 */
  /* USER CODE BEGIN DebugMonitor_IRQn 1 */

  /* USER CODE END DebugMonitor_IRQn 1 */
}

/*
 * PERIPHERAL INTERRUPT HANDLERS — DMA channels
 * Each GPDMA1 channel interrupt is forwarded to the HAL DMA IRQ handler,
 * which then calls the appropriate transfer-complete or error callback.
 * CHANNEL MAP:  Ch0 — USART1 TX   Ch1 — ADC1   Ch2 — USART3 TX   Ch3 — USART3 RX
 */

void GPDMA1_Channel0_IRQHandler(void)
{
  if (handle_GPDMA1_Channel0.Instance == NULL) return;
  HAL_DMA_IRQHandler(&handle_GPDMA1_Channel0);
}

void GPDMA1_Channel2_IRQHandler(void)
{
  if (handle_GPDMA1_Channel2.Instance == NULL) return;
  HAL_DMA_IRQHandler(&handle_GPDMA1_Channel2);
}

void GPDMA1_Channel3_IRQHandler(void)
{
  if (handle_GPDMA1_Channel3.Instance == NULL) return;
  HAL_DMA_IRQHandler(&handle_GPDMA1_Channel3);
}

/*
 * PERIPHERAL INTERRUPT HANDLERS — USART serial ports
 * USART1 (PC dashboard): RX interrupt-driven -> uartRxQueue, TX DMA
 * USART3 (Slave link):   idle-line RX DMA -> SLAVE_RxEvent, TX DMA
 */

void USART1_IRQHandler(void)
{
  HAL_UART_IRQHandler(&huart1);
}

void USART3_IRQHandler(void)
{
  HAL_UART_IRQHandler(&huart3);
}

/* USER CODE BEGIN 1 */

/* SysTick_Handler is handled by FreeRTOS (port.c).
   HAL_IncTick() is called from vApplicationTickHook instead. */

/* USER CODE END 1 */
