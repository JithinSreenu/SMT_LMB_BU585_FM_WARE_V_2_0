
/*
 * @author Jithin Sreenu
 */
/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    adc.c
  * @brief   This file provides code for the configuration
  *          of the ADC instances in polling mode (no DMA).
  *
*          6 channels in scan mode (U5 channel map, DS13086 Table 27):
*            Rank 1: PC0 (ADC1_IN1)   = Arduino A0
*            Rank 2: PC2 (ADC1_IN3)   = Arduino A1
*            Rank 3: PC4 (ADC1_IN13)  = Arduino A2
*            Rank 4: PC5 (ADC1_IN14)  = Arduino A3
*            Rank 5: PA7 (ADC1_IN12)  = Arduino A4
*            Rank 6: PB0 (ADC1_IN15)  = Arduino A5
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "adc.h"

/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

ADC_HandleTypeDef hadc1;

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
void MX_ADC1_Init(void)
{
  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /* Enable ADC12 clock */
  __HAL_RCC_ADC12_CLK_ENABLE();

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV1;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.ScanConvMode = ADC_SCAN_ENABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = 6;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
  hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  hadc1.Init.LeftBitShift = ADC_LEFTBITSHIFT_NONE;
  hadc1.Init.OversamplingMode = DISABLE;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /* Calibrate ADC: mandatory on STM32U5, otherwise the ADC stays in
     deep power-down mode and every conversion returns 0 */
  if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel 1: PC0 = ADC1_IN1 (Arduino A0)
  */
  sConfig.Channel = ADC_CHANNEL_1;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_36CYCLES;
  sConfig.SingleDiff = ADC_SINGLE_ENDED;
  sConfig.OffsetNumber = ADC_OFFSET_NONE;
  sConfig.Offset = 0;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel 2: PC2 = ADC1_IN3 (Arduino A1)
  */
  sConfig.Channel = ADC_CHANNEL_3;
  sConfig.Rank = ADC_REGULAR_RANK_2;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel 3: PC4 = ADC1_IN13 (Arduino A2)
  */
  sConfig.Channel = ADC_CHANNEL_13;
  sConfig.Rank = ADC_REGULAR_RANK_3;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel 4: PC5 = ADC1_IN14 (Arduino A3)
  */
  sConfig.Channel = ADC_CHANNEL_14;
  sConfig.Rank = ADC_REGULAR_RANK_4;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel 5: PA7 = ADC1_IN12 (Arduino A4)
  */
  sConfig.Channel = ADC_CHANNEL_12;
  sConfig.Rank = ADC_REGULAR_RANK_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel 6: PB0 = ADC1_IN15 (Arduino A5)
  */
  sConfig.Channel = ADC_CHANNEL_15;
  sConfig.Rank = ADC_REGULAR_RANK_6;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */
}

/**
  * @brief ADC MSP Initialization
  * @param hadc: ADC handle pointer
  * @retval None
  */
void HAL_ADC_MspInit(ADC_HandleTypeDef* hadc)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  if(hadc->Instance==ADC1)
  {
    /* USER CODE BEGIN ADC1_MspInit 0 */

    /* USER CODE END ADC1_MspInit 0 */

    /* ADC1 clock source configuration */
    PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADCDAC;
    PeriphClkInit.AdcDacClockSelection = RCC_ADCDACCLKSOURCE_MSIK;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
    {
      Error_Handler();
    }

    /* Enable GPIOA, GPIOB and GPIOC clocks for the ADC pins */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    /* Configure PA7 (ADC1_IN12, Arduino A4) as analog input */
    GPIO_InitStruct.Pin = GPIO_PIN_7;
    GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* Configure PB0 (ADC1_IN15, Arduino A5) as analog input */
    GPIO_InitStruct.Pin = GPIO_PIN_0;
    GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

    /* Configure PC0 (IN1), PC2 (IN3), PC4 (IN13), PC5 (IN14) = Arduino A0-A3 as analog input */
    GPIO_InitStruct.Pin = GPIO_PIN_0 | GPIO_PIN_2 | GPIO_PIN_4 | GPIO_PIN_5;
    GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

    /* USER CODE BEGIN ADC1_MspInit 1 */

    /* USER CODE END ADC1_MspInit 1 */
  }
}

/**
  * @brief ADC MSP De-Initialization
  * @param hadc: ADC handle pointer
  * @retval None
  */
void HAL_ADC_MspDeInit(ADC_HandleTypeDef* hadc)
{
  if(hadc->Instance==ADC1)
  {
    /* USER CODE BEGIN ADC1_MspDeInit 0 */

    /* USER CODE END ADC1_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_ADC12_CLK_DISABLE();

    /**ADC1 GPIO Configuration
      PC0 ------> ADC1_IN1   (Arduino A0)
      PC2 ------> ADC1_IN3   (Arduino A1)
      PC4 ------> ADC1_IN13  (Arduino A2)
      PC5 ------> ADC1_IN14  (Arduino A3)
      PA7 ------> ADC1_IN12  (Arduino A4)
      PB0 ------> ADC1_IN15  (Arduino A5)
    */
    HAL_GPIO_DeInit(GPIOA, GPIO_PIN_7);
    HAL_GPIO_DeInit(GPIOB, GPIO_PIN_0);
    HAL_GPIO_DeInit(GPIOC, GPIO_PIN_0 | GPIO_PIN_2 | GPIO_PIN_4 | GPIO_PIN_5);

    /* USER CODE BEGIN ADC1_MspDeInit 1 */

    /* USER CODE END ADC1_MspDeInit 1 */
  }
}

/* USER CODE BEGIN 1 */

/**
  * @brief  Read all 6 Arduino ADC channels in rank order (polling mode)
  * @param  values: array of 6 uint16_t, filled with raw 12-bit counts (0-4095)
  * @retval None
  */
void ADC_ReadAll(uint16_t *values)
{
  /* 4x scan average rejects UART/ground-bounce spikes (~288 us @ 4 MHz MSIK). */
  uint32_t acc[6] = {0};
  for (uint8_t s = 0; s < 4U; s++)
  {
    HAL_ADC_Start(&hadc1);
    for (uint8_t i = 0; i < 6; i++)
    {
      if (HAL_ADC_PollForConversion(&hadc1, 100) == HAL_OK)
      {
        acc[i] += (uint16_t)HAL_ADC_GetValue(&hadc1);
      }
    }
    HAL_ADC_Stop(&hadc1);
  }
  for (uint8_t i = 0; i < 6; i++)
  {
    values[i] = (uint16_t)(acc[i] / 4U);
  }
}

/**
  * @brief  Read ADC raw value of rank 1 (A0 = PC0 = ADC1_IN1), polling mode
  * @retval 12-bit ADC count (0-4095)
  */
uint16_t ADC_Read(void)
{
  uint16_t values[6];
  ADC_ReadAll(values);
  return values[0];
}

/**
  * @brief  Read ADC and convert to voltage
  * @retval Voltage in volts (0.0 - 3.3)
  */
float ADC_ReadVoltage(void)
{
  uint16_t raw = ADC_Read();
  return (float)raw * 3.3f / 4095.0f;
}

/* USER CODE END 1 */
