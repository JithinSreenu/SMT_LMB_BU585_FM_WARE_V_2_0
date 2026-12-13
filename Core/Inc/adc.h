/******************************************************************************
 * @file    adc.h
 * @author  Jithin Sreenu
 ******************************************************************************/
/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    adc.h
  * @brief   This file contains all the function prototypes for
  *          the adc.c file
  ******************************************************************************
  */
/* USER CODE END Header */
/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __ADC_H__
#define __ADC_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

void MX_ADC1_Init(void);

/* USER CODE BEGIN Prototypes */
void     ADC_ReadAll(uint16_t *values); /* Read all 6 channels in rank order (A0=PC0, A1=PC2, A2=PC4, A3=PC5, A4=PA7, A5=PB0) */
uint16_t ADC_Read(void);                /* Read rank 1 (A0 = PC0 = ADC1_IN1) */
float    ADC_ReadVoltage(void);         /* Read rank 1 and convert to voltage */
/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif
#endif /* __ADC_H__ */