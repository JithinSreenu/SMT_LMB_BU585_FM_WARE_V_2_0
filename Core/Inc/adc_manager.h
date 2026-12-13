/******************************************************************************
 * @file    adc_manager.h
 * @author  Jithin Sreenu
 ******************************************************************************/
#ifndef __ADC_MANAGER_H__
#define __ADC_MANAGER_H__

#include <stdint.h>

/*
 * Sensor channel mapping (ADC1) â€” B-U585I-IOT02A Arduino CN16 connector
 * Verified against STM32U585AIIx.xml / Arduino_Core_STM32 PeripheralPins.c
 * (CubeMX DB 6.0.180 â€” matches DS13086 Table 27):
 *   A0 = PC0 = ADC1_IN1,  A1 = PC2 = ADC1_IN3,  A2 = PC4 = ADC1_IN13
 *   A3 = PC5 = ADC1_IN14, A4 = PA7 = ADC1_IN12, A5 = PB0 = ADC1_IN15
 * (IN10/12/14 or an F4/G4-style mapping is wrong for U5, which is why
 *  every channel read 0 in the original MAIN firmware.)
 *
 * NOTE: this build reads all 6 channels in POLLING mode (see adc.c /
 * adc_manager.c) â€” the DMA+FIR pipeline from the original MAIN firmware is
 * replaced here because the DMA ADC on this board returned 0.
 */
#define ADC_NUM_CHANNELS   6

/*
 * Channel table â€” index order matches the sequential rank order used by
 * ADC_ReadAll() in adc.c (Rank1 = A0 ... Rank6 = A5).
 */
#define ADC_CH_FORCE       0   /* A0 = PC0 (ADC1_IN1)  â€” Arduino A0 */
#define ADC_CH_FORCE_PORT  GPIOC
#define ADC_CH_FORCE_PIN   GPIO_PIN_0
#define ADC_CH_FORCE_CHSEL ADC_CHSELR_CHSEL1

#define ADC_CH_MOMENT      1   /* A1 = PC2 (ADC1_IN3)  â€” Arduino A1 */
#define ADC_CH_MOMENT_PORT GPIOC
#define ADC_CH_MOMENT_PIN  GPIO_PIN_2
#define ADC_CH_MOMENT_CHSEL ADC_CHSELR_CHSEL3

#define ADC_CH_KNEE_ANGLE  2   /* A2 = PC4 (ADC1_IN13) â€” Arduino A2 */
#define ADC_CH_KNEE_PORT   GPIOC
#define ADC_CH_KNEE_PIN    GPIO_PIN_4
#define ADC_CH_KNEE_CHSEL  ADC_CHSELR_CHSEL13

#define ADC_CH_VALVE       3   /* A3 = PC5 (ADC1_IN14) â€” Arduino A3 */
#define ADC_CH_VALVE_PORT  GPIOC
#define ADC_CH_VALVE_PIN   GPIO_PIN_5
#define ADC_CH_VALVE_CHSEL ADC_CHSELR_CHSEL14

#define ADC_CH_BATTERY     4   /* A4 = PA7 (ADC1_IN12) â€” Arduino A4 */
#define ADC_CH_BATTERY_PORT  GPIOA
#define ADC_CH_BATTERY_PIN   GPIO_PIN_7
#define ADC_CH_BATTERY_CHSEL ADC_CHSELR_CHSEL12

#define ADC_CH_EXTRA       5   /* A5 = PB0 (ADC1_IN15) â€” Arduino A5 (reserved) */
#define ADC_CH_EXTRA_PORT  GPIOB
#define ADC_CH_EXTRA_PIN   GPIO_PIN_0
#define ADC_CH_EXTRA_CHSEL ADC_CHSELR_CHSEL15

/*
 * ADC electrical parameters
 */
#define ADC_VREF           3.3f    /* ADC reference voltage in Volts          */
#define ADC_MAX_COUNTS     4095.0f /* 12-bit ADC max count (2^12 - 1)        */

/*
 * Calibration scale factors
 * Defaults are IDENTITY (1.0): ADC_Get*() returns the raw pin voltage
 * (0.0 - 3.3 V), so Telemetry Studio displays the actual Arduino pin
 * value (force/moment/knee/battery = V x 100; valve = % of VREF).
 * Replace with real constants once sensors are characterised, or use the
 * CLI / coefficients packets at runtime.
 */
#define FORCE_SCALE          1.0f   /* A0 voltage -> force                    */
#define MOMENT_SCALE         1.0f   /* A1 voltage -> moment                   */
#define KNEE_SCALE           1.0f   /* A2 voltage -> knee angle               */
#define BATT_SCALE           1.0f   /* A4 voltage -> battery V                */

/*
 * Public API
 */

/* Initialise the ADC manager (first poll of all channels) */
void     ADC_Manager_Init(void);

/* Refresh all channel readings â€” call from the telemetry timer context */
void     ADC_Poll(void);

/* Dump ADC live register state over UART (debug command) */
void     ADC_Debug(const char *tag);

/* Sampling time is fixed by adc.c (polling HAL config) â€” kept for API/CLI compat */
void     ADC_SetSampleTime(uint32_t cycles);

/* Filtering is not used in polling mode â€” kept for API/CLI compat */
void     ADC_SetFilterCutoff(float fc_hz);

/* Runtime coefficient setters (called from coefficients.c) */
void     ADC_SetForceScale(float scale);
void     ADC_SetMomentScale(float scale);
void     ADC_SetKneeScale(float scale);
void     ADC_SetBatteryScale(float scale);

void     ADC_SetVref(float vref);
void     ADC_SetMaxCounts(float max_counts);

void     ADC_SetForceOffset(float offset);
void     ADC_SetMomentOffset(float offset);
void     ADC_SetKneeOffset(float offset);
void     ADC_SetBatteryOffset(float offset);

void     ADC_SetClockFreq(uint32_t freq_hz);

/* Switchable dual-bridge (atan2f A2+A5) vs single-channel (A2) knee mode */
void     ADC_SetKneeDualBridge(uint8_t enable);
uint8_t  ADC_GetKneeDualBridge(void);

/* Get the latest raw ADC count for a given channel index (0-5) */
uint16_t ADC_GetRaw(uint32_t channel);

/* Convert raw ADC counts to voltage for a given channel */
float    ADC_GetVoltage(uint32_t channel);

/* Per-sensor high-level helpers â€” return calibrated engineering values */
float ADC_GetForce_N(void);
float ADC_GetMoment_Nm(void);
float ADC_GetKneeAngle_deg(void);
float ADC_GetValvePercent(void);
float ADC_GetBattery_V(void);

/*
 * Check all ADC channels for stuck-at-zero conditions.
 * Returns STATUS_ADC_STUCK_ZERO (0x4000) if the average of all channels
 * is below the stuck threshold.
 */
uint16_t ADC_CheckStuck(void);

/*
 * Per-channel sensor diagnostics (fault detection).
 *
 * Each channel is tracked with an exponential moving average + variance
 * across ADC_Poll() calls (nominal 100 Hz). Three fault conditions:
 *   stuck-zero  raw <= 2 counts for STUCK_N polls       (~0.5 s)
 *   stuck-VREF  raw >= MAX-2 for STUCK_N polls
 *   flatline    variance < FLAT_VAR for FLAT_N polls after the EMA
 *               decays (~1.5 s total at 100 Hz)
 *               (a live 12-bit channel always shows a few counts of
 *               noise; a variance pinned near zero means shorted/frozen)
 *
 * Returns fault-register sensor-fail bits (thresholds.h numbering):
 *   ch0 (force/cell1) or ch1 (moment/cell2) -> 0x0004 (moment is derived
 *     from both cells, so either cell failing invalidates force+moment)
 *   ch2 (knee)   -> 0x0080
 *   ch3 (valve)  -> 0x0400 (checked only when the slave link is NOT the
 *     active valve source, i.e. A3 is actually in use)
 *   ch4 (battery)-> 0x2000
 *   ch5 (extra)  -> no fault bit (reserved; visible in `sensors` readout)
 *
 * NOTE: a floating (disconnected, no pull) pin wanders mid-range with high
 * variance, which no statistical test can separate from a live signal.
 * Wire unused/checked inputs with a pull-down so disconnects park at 0 and
 * trip stuck-zero; use PC threshold bands for plausibility on top.
 */
uint16_t ADC_CheckSensors(void);

/* Print per-channel diagnostics over UART (CLI `sensors` command) */
void     ADC_SensorStatus(void);

#endif