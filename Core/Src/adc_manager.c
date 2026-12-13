/******************************************************************************
 * @file    adc_manager.c
 * @author  Jithin Sreenu
 ******************************************************************************/
#include "adc_manager.h"
#include "adc.h"
#include "main.h"
#include "slave_comm.h"
#include <math.h>
#include <stdio.h>

/*
 * Polling-mode ADC manager.
 *
 * The original MAIN firmware drove ADC1 in scan mode with a GPDMA1_Channel1
 * circular DMA buffer (32 samples per channel) plus a 51-tap FIR filter,
 * but that path returned 0 on this board (the ADC never produced data).
 * This build instead reads all 6 Arduino ADC pins (A0-A5) via the plain
 * HAL polling conversion in adc.c (ADC_ReadAll), once per telemetry tick
 * (100 Hz). The public API is unchanged so main.c / app_freertos.c /
 * coefficients.c / the CLI work unmodified.
 */

/* Latest raw count per channel, refreshed by ADC_Poll() (ADC_ReadAll order) */
static volatile uint16_t fir_raw[ADC_NUM_CHANNELS];

/*
 * ADC stuck-at-fault detection
 * Averages ALL channels. If the average is near 0 or near VREF, the ADC is
 * likely stuck (disconnected / shorted).
 * Uses fault register bits 14 (0x4000) and 15 (0x8000).
 */
#define STATUS_ADC_STUCK_ZERO   0x4000
#define STATUS_ADC_STUCK_VREF   0x8000

/* Per-channel sensor-fail bits (match thresholds.h numbering) */
#define STATUS_FORCE_SENSOR_FAIL    0x0004
#define STATUS_KNEE_SENSOR_FAIL     0x0080
#define STATUS_VALVE_SENSOR_FAIL    0x0400
#define STATUS_BATT_SENSOR_FAIL     0x2000

/*
 * Per-channel diagnostics tuning (poll counts assume ~100 Hz telemetry;
 * the `adc` live-loop polls slower, so times stretch there — harmless).
 */
#define SENSOR_STUCK_LO     2u      /* raw <= 2 counts ~= 0 V */
#define SENSOR_STUCK_HI     ((uint16_t)(ADC_MAX_COUNTS - 2))
#define SENSOR_STUCK_N      50u     /* ~0.5 s to trip stuck-zero/VREF */
#define SENSOR_FLAT_VAR     0.25f   /* counts^2; live 12-bit noise is >> this */
#define SENSOR_FLAT_N       100u    /* ~1.0 s of near-zero variance to trip */
#define SENSOR_EMA_A        0.05f   /* EMA factor: ~20-poll time constant */

static float    sens_mean[ADC_NUM_CHANNELS];
static float    sens_var[ADC_NUM_CHANNELS];
static uint16_t sens_loCnt[ADC_NUM_CHANNELS];
static uint16_t sens_hiCnt[ADC_NUM_CHANNELS];
static uint16_t sens_flatCnt[ADC_NUM_CHANNELS];
static uint8_t  sens_init = 0;
static uint8_t  g_knee_dual_bridge = 0; /* B-U585I-IOT02A default: single-ch A2 */

static void sensors_reset(void)
{
    for (uint32_t i = 0; i < ADC_NUM_CHANNELS; i++)
    {
        sens_mean[i] = 0.0f;
        sens_var[i] = 4.0f; /* healthy default: first frames never false-flat */
        sens_loCnt[i] = 0;
        sens_hiCnt[i] = 0;
        sens_flatCnt[i] = 0;
    }
    sens_init = 1;
}

/* Valve fault source selection: A3 matters only when the slave link is
   NOT the active valve source (mirrors ADC_GetValvePercent). */
static uint8_t valve_uses_analog(void)
{
    if (g_slaveDataValid &&
        (HAL_GetTick() - g_slaveLastValidTick) <= SLAVE_FRESH_MS)
        return 0;
    return 1;
}

void ADC_Poll(void)
{
    uint16_t raw[ADC_NUM_CHANNELS];

    ADC_ReadAll(raw);

    if (!sens_init)
        sensors_reset();

    for (uint32_t i = 0; i < ADC_NUM_CHANNELS; i++)
    {
        float x = (float)raw[i];
        fir_raw[i] = raw[i];

        /* EMA mean + variance (per-channel health tracking) */
        float d = x - sens_mean[i];
        if (sens_mean[i] == 0.0f && sens_var[i] == 4.0f && sens_loCnt[i] == 0 &&
            sens_hiCnt[i] == 0 && sens_flatCnt[i] == 0 && raw[i] != 0)
        {
            /* First real sample seeds the mean (avoids a 0-start transient) */
            sens_mean[i] = x;
        }
        else
        {
            sens_mean[i] += SENSOR_EMA_A * d;
            sens_var[i] += SENSOR_EMA_A * (d * d - sens_var[i]);
            if (sens_var[i] < 0.0f)
                sens_var[i] = 0.0f;
        }

        /* Debounced condition counters (auto-clear when signal returns) */
        if (raw[i] <= SENSOR_STUCK_LO) { if (sens_loCnt[i] < 0xFFFFu) sens_loCnt[i]++; }
        else sens_loCnt[i] = 0;
        if (raw[i] >= SENSOR_STUCK_HI) { if (sens_hiCnt[i] < 0xFFFFu) sens_hiCnt[i]++; }
        else sens_hiCnt[i] = 0;
        if (sens_var[i] < SENSOR_FLAT_VAR) { if (sens_flatCnt[i] < 0xFFFFu) sens_flatCnt[i]++; }
        else sens_flatCnt[i] = 0;
    }
}

/*
 * ADC_Debug â€” bench tooling. Dumps the live silicon state so a stuck-zero
 * readout can be traced to (a) ADC not converting, (b) bad channel mapping,
 * or (c) scale/offset. Prints via UART; safe to call from command-handler
 * context.
 */
void ADC_Debug(const char *tag)
{
    char line[96];

    sprintf(line, "\r\n=== ADC debug [%s] ===\r\n", tag);
    UART_SendString(line);

    sprintf(line, "ISR=0x%08lX CR=0x%08lX CFGR1=0x%08lX CHSELR=0x%08lX\r\n",
            (unsigned long)ADC1->ISR, (unsigned long)ADC1->CR,
            (unsigned long)ADC1->CFGR1, (unsigned long)ADC1->CHSELR);
    UART_SendString(line);

    sprintf(line, "DR=0x%04lX  raw[A0..A5]: %u %u %u %u %u %u\r\n",
            (unsigned long)(ADC1->DR & 0xFFFUL),
            (unsigned)fir_raw[0], (unsigned)fir_raw[1],
            (unsigned)fir_raw[2], (unsigned)fir_raw[3],
            (unsigned)fir_raw[4], (unsigned)fir_raw[5]);
    UART_SendString(line);

    sprintf(line, "Stuck=0x%04X\r\n", (unsigned)ADC_CheckStuck());
    UART_SendString(line);
}

/*
 * Initialisation â€” take one full polling reading so the first telemetry
 * frame already carries real data. Called once from main() after
 * MX_ADC1_Init().
 */
void ADC_Manager_Init(void)
{
    ADC_Poll();
}

/*
 * Sampling time is fixed in adc.c (HAL polling config, 12.5 cycles).
 * Kept as a no-op so the CLI / coefficients packet handler still compiles.
 */
void ADC_SetSampleTime(uint32_t cycles)
{
    (void)cycles;
}

/*
 * No filtering is applied in polling mode. Kept as a no-op for API/CLI
 * compatibility.
 */
void ADC_SetFilterCutoff(float fc_hz)
{
    (void)fc_hz;
}

uint16_t ADC_CheckStuck(void)
{
    uint32_t sum = 0;
    for (uint32_t i = 0; i < ADC_NUM_CHANNELS; i++)
        sum += fir_raw[i];

    uint16_t avg = (ADC_NUM_CHANNELS > 0) ? (uint16_t)(sum / ADC_NUM_CHANNELS) : 0;

    if (avg < 2)
        return STATUS_ADC_STUCK_ZERO;
    if (avg > (uint16_t)(ADC_MAX_COUNTS - 2))
        return STATUS_ADC_STUCK_VREF;
    return 0;
}

/* Per-channel fault predicate (debounced): stuck-lo, stuck-hi, or flatline */
static uint8_t channel_bad(uint32_t ch)
{
    if (ch >= ADC_NUM_CHANNELS)
        return 0;
    if (sens_loCnt[ch] >= SENSOR_STUCK_N)
        return 1;
    if (sens_hiCnt[ch] >= SENSOR_STUCK_N)
        return 1;
    if (sens_flatCnt[ch] >= SENSOR_FLAT_N)
        return 1;
    return 0;
}

uint16_t ADC_CheckSensors(void)
{
    uint16_t faults = 0;

    if (!sens_init)
        return 0;

    /* ch0/ch1 are the two load cells; moment is derived from both, so a
       failure on either invalidates force AND moment -> 0x0004. */
    if (channel_bad(ADC_CH_FORCE) || channel_bad(ADC_CH_MOMENT))
        faults |= STATUS_FORCE_SENSOR_FAIL;
    if (channel_bad(ADC_CH_KNEE_ANGLE))
        faults |= STATUS_KNEE_SENSOR_FAIL;
    /* A3 is only the valve source when the slave link is stale/absent */
    if (valve_uses_analog() && channel_bad(ADC_CH_VALVE))
        faults |= STATUS_VALVE_SENSOR_FAIL;
    if (channel_bad(ADC_CH_BATTERY))
        faults |= STATUS_BATT_SENSOR_FAIL;
    /* ch5 (extra/reserved): tracked for the `sensors` readout, no fault bit */
    return faults;
}

void ADC_SensorStatus(void)
{
    static const char *names[ADC_NUM_CHANNELS] =
        { "A0 force", "A1 moment", "A2 knee", "A3 valve", "A4 batt", "A5 extra" };
    char line[96];

    UART_SendString("\r\n=== Sensors ===\r\n");
    UART_SendString("ch  raw    mV     var     state\r\n");
    for (uint32_t i = 0; i < ADC_NUM_CHANNELS; i++)
    {
        const char *st = "OK";
        if (sens_loCnt[i] >= SENSOR_STUCK_N)      st = "STUCK-LO";
        else if (sens_hiCnt[i] >= SENSOR_STUCK_N) st = "STUCK-HI";
        else if (sens_flatCnt[i] >= SENSOR_FLAT_N) st = "FLATLINE";

        uint32_t mv = (uint32_t)(ADC_GetVoltage(i) * 1000.0f);
        uint32_t vv = (uint32_t)(sens_var[i] * 100.0f); /* var x100 */
        sprintf(line, "%s %5u %5lu %7lu.%02lu %s\r\n",
                names[i], (unsigned)fir_raw[i],
                (unsigned long)mv,
                (unsigned long)(vv / 100u), (unsigned long)(vv % 100u), st);
        UART_SendString(line);
    }
    sprintf(line, "knee_mode=%s faults=0x%04X (bank=0x%04X)\r\n",
            g_knee_dual_bridge ? "dual" : "single",
            (unsigned)ADC_CheckSensors(), (unsigned)ADC_CheckStuck());
    UART_SendString(line);
}

/*
 * Per-channel averaged raw reading
 * Returns the latest raw count for the given channel index (0-5).
 */
uint16_t ADC_GetRaw(uint32_t channel)
{
    if (channel >= ADC_NUM_CHANNELS) return 0;
    return fir_raw[channel];
}

/* ========================================================================== */
/* Runtime coefficient setters (called from coefficients.c)                    */
/* ========================================================================== */

/* Scale factor globals (override FORCE_SCALE etc. macros at runtime) */
static float g_force_scale   = FORCE_SCALE;
static float g_moment_scale  = MOMENT_SCALE;
static float g_knee_scale    = KNEE_SCALE;
static float g_batt_scale    = BATT_SCALE;
static float g_adc_vref      = ADC_VREF;
static float g_adc_max       = ADC_MAX_COUNTS;
static float g_force_offset  = 0.0f;
static float g_moment_offset = 0.0f;
static float g_knee_offset   = 0.0f;
static float g_batt_offset   = 0.0f;

void ADC_SetForceScale(float scale)   { if (scale > 0) g_force_scale = scale; }
void ADC_SetMomentScale(float scale)  { if (scale > 0) g_moment_scale = scale; }
void ADC_SetKneeScale(float scale)    { if (scale > 0) g_knee_scale = scale; }
void ADC_SetBatteryScale(float scale) { if (scale > 0) g_batt_scale = scale; }

void ADC_SetVref(float vref)      { if (vref > 0) g_adc_vref = vref; }
void ADC_SetMaxCounts(float maxc) { if (maxc > 0) g_adc_max = maxc; }

void ADC_SetForceOffset(float offset)   { g_force_offset = offset; }
void ADC_SetMomentOffset(float offset)  { g_moment_offset = offset; }
void ADC_SetKneeOffset(float offset)    { g_knee_offset = offset; }
void ADC_SetBatteryOffset(float offset) { g_batt_offset = offset; }

void ADC_SetClockFreq(uint32_t freq_hz)
{
    /* ADC clock is fixed by the CubeMX configuration in adc.c. */
    (void)freq_hz;
}

void ADC_SetKneeDualBridge(uint8_t enable) { g_knee_dual_bridge = enable ? 1U : 0U; }
uint8_t ADC_GetKneeDualBridge(void)        { return g_knee_dual_bridge; }

/* Per-channel voltage conversion using runtime globals */
float ADC_GetVoltage(uint32_t channel)
{
    if (channel >= ADC_NUM_CHANNELS) return 0.0f;
    return (float)fir_raw[channel] * g_adc_vref / g_adc_max;
}

/* High-level per-sensor engineering-value helpers using runtime globals */
float ADC_GetForce_N(void)
{
    return (ADC_GetVoltage(ADC_CH_FORCE) + g_force_offset) * g_force_scale;
}

float ADC_GetMoment_Nm(void)
{
    return (ADC_GetVoltage(ADC_CH_MOMENT) + g_moment_offset) * g_moment_scale;
}

float ADC_GetKneeAngle_deg(void)
{
    if (g_knee_dual_bridge)
    {
        float mid = g_adc_vref * 0.5f;
        float va = ADC_GetVoltage(ADC_CH_KNEE_ANGLE) - mid;
        float vb = ADC_GetVoltage(ADC_CH_EXTRA) - mid;
        float deg = atan2f(vb, va) * 57.2957795f;
        return (deg + g_knee_offset) * g_knee_scale;
    }
    return (ADC_GetVoltage(ADC_CH_KNEE_ANGLE) + g_knee_offset) * g_knee_scale;
}

float ADC_GetValvePercent(void)
{
    if (g_slaveDataValid && (HAL_GetTick() - g_slaveLastValidTick) <= SLAVE_FRESH_MS)
        return (float)g_slaveSpoolAngle_x100 / 100.0f;
    /* No slave link: report Arduino A3 as percent of VREF */
    return ADC_GetVoltage(ADC_CH_VALVE) / g_adc_vref * 100.0f;
}

float ADC_GetBattery_V(void)
{
    return (ADC_GetVoltage(ADC_CH_BATTERY) + g_batt_offset) * g_batt_scale;
}