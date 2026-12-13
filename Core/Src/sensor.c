/*
 * sensor.c
 *
 *  Created on: Jul 15, 2026
 *      Author: Jithin Sreenu
 *
 *  FOR FUTURE USE — Legacy polling-based ADC force/moment reader.
 *  Currently NOT compiled (entire body is commented out).
 *
 *  The active ADC driver is in adc_manager.c (DMA-based, continuous scan).
 *  Keep this file as a reference for a simpler blocking-read approach.
 */


/* FUTURE ADC FORCE INPUT CODE - NOT USED NOW

#include "adc.h"

static uint16_t adc_force_raw = 0;
static float adc_vref = 3.3f;
static float force_zero_voltage = 1.65f;
static float force_gain_N_per_V = 100.0f;
static float lever_arm_m = 0.20f;

static uint16_t ReadForceADC(void)
{
  HAL_ADC_Start(&hadc1);
  HAL_ADC_PollForConversion(&hadc1, 100);
  adc_force_raw = (uint16_t)HAL_ADC_GetValue(&hadc1);
  HAL_ADC_Stop(&hadc1);
  return adc_force_raw;
}

static float ADCCountsToVoltage(uint16_t adc_counts)
{
  return ((float)adc_counts * adc_vref) / 4095.0f;
}

static float ComputeForceFromADC(uint16_t adc_counts)
{
  float voltage = ADCCountsToVoltage(adc_counts);
  return force_gain_N_per_V * (voltage - force_zero_voltage);
}

static float ComputeMomentFromForce(float force_N)
{
  return force_N * lever_arm_m;
}

static void UpdateTelemetryFromADC(void)
{
  uint16_t raw;
  float force_N;
  float moment_Nm;

  raw = ReadForceADC();
  force_N = ComputeForceFromADC(raw);
  moment_Nm = ComputeMomentFromForce(force_N);

  g_values.force_N = force_N;
  g_values.moment_Nm = moment_Nm;
}

*/
