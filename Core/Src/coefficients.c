/******************************************************************************
 * @file    coefficients.c
 * @author  Jithin Sreenu
 ******************************************************************************/
#include "coefficients.h"
#include "adc_manager.h"
#include "adc.h"
#include "stm32u5xx_hal_flash.h"
#include "stm32u5xx_hal_flash_ex.h"
#include <string.h>
#include <stdio.h>

/* Global coefficient state */
uint8_t g_coefficientsActive = 0;
Coefficients_t g_coefficients = {
    .force_scale    = 300.0f,
    .moment_scale   = 60.0f,
    .knee_scale     = 27.0f,
    .batt_scale     = 1.41f,
    .adc_vref       = 3.3f,
    .adc_max        = 4095.0f,
    .force_offset   = 0.0f,
    .moment_offset  = 0.0f,
    .knee_offset    = 0.0f,
    .batt_offset    = 0.0f,
    .adc_smp        = 0.0f,
    .adc_clk        = 4000000.0f
};

/* Local CRC-16/MODBUS (same polynomial as smart_protocol.c) */
static uint16_t crc16_modbus(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : (crc >> 1);
    }
    return crc;
}

/* ============================================================================ */
/* Flash persistence                                                            */
/* ============================================================================ */

/* 4 + 2 + 1 + 1 + 48 = 56 bytes, padded to a full 64-byte quadword image */
typedef struct
{
    uint32_t magic;                         /* COEFF_FLASH_MAGIC               */
    uint16_t crc;                           /* CRC-16/MODBUS over values[]     */
    uint8_t  version;                       /* COEFF_FLASH_VERSION             */
    uint8_t  reserved;
    float    values[COEFF_NUM_FIELDS];      /* Field order per COEFF_IDX_*     */
} CoeffFlashRecord_t;

/* 16-byte aligned static buffer for quadword (128-bit) programming */
static uint8_t s_flashBuf[64] __attribute__((aligned(16)));

/* COEFF_SaveToFlash — Erase + re-program the reserved page with the current
   g_coefficients. Skips the erase/write when the stored record is identical
   (saves flash wear). Returns 1 on success, 0 on failure. */
uint8_t COEFF_SaveToFlash(void)
{
    static const CoeffFlashRecord_t *stored = (const CoeffFlashRecord_t *)COEFF_FLASH_ADDR;
    CoeffFlashRecord_t rec;
    uint32_t pageError = 0;
    HAL_StatusTypeDef st = HAL_ERROR;
    uint32_t off;

    memset(&rec, 0, sizeof(rec));
    rec.magic   = COEFF_FLASH_MAGIC;
    rec.version = COEFF_FLASH_VERSION;
    rec.values[COEFF_IDX_FORCE_SCALE]   = g_coefficients.force_scale;
    rec.values[COEFF_IDX_MOMENT_SCALE]  = g_coefficients.moment_scale;
    rec.values[COEFF_IDX_KNEE_SCALE]    = g_coefficients.knee_scale;
    rec.values[COEFF_IDX_BATT_SCALE]    = g_coefficients.batt_scale;
    rec.values[COEFF_IDX_ADC_VREF]      = g_coefficients.adc_vref;
    rec.values[COEFF_IDX_ADC_MAX]       = g_coefficients.adc_max;
    rec.values[COEFF_IDX_FORCE_OFFSET]  = g_coefficients.force_offset;
    rec.values[COEFF_IDX_MOMENT_OFFSET] = g_coefficients.moment_offset;
    rec.values[COEFF_IDX_KNEE_OFFSET]   = g_coefficients.knee_offset;
    rec.values[COEFF_IDX_BATT_OFFSET]   = g_coefficients.batt_offset;
    rec.values[COEFF_IDX_ADC_SMP]       = g_coefficients.adc_smp;
    rec.values[COEFF_IDX_ADC_CLK]       = g_coefficients.adc_clk;
    rec.crc = crc16_modbus((const uint8_t *)rec.values, sizeof(rec.values));

    if (stored->magic == rec.magic && stored->version == rec.version &&
        memcmp(&stored->values, &rec.values, sizeof(rec.values)) == 0 &&
        stored->crc == rec.crc)
    {
        return 1; /* already stored */
    }

    memset(s_flashBuf, 0xFF, sizeof(s_flashBuf));
    memcpy(s_flashBuf, &rec, sizeof(rec));

    HAL_FLASH_Unlock();

    FLASH_EraseInitTypeDef erase = {0};
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks     = COEFF_FLASH_BANK;
    erase.Page      = COEFF_FLASH_PAGE;
    erase.NbPages   = 1;

    st = HAL_FLASHEx_Erase(&erase, &pageError);
    if (st == HAL_OK)
    {
        for (off = 0; off < sizeof(s_flashBuf); off += 16)
        {
            st = HAL_FLASH_Program(FLASH_TYPEPROGRAM_QUADWORD,
                                   COEFF_FLASH_ADDR + off,
                                   (uint32_t)&s_flashBuf[off]);
            if (st != HAL_OK)
                break;
        }
    }

    HAL_FLASH_Lock();
    return (st == HAL_OK);
}

/* COEFF_LoadFromFlash — Restore g_coefficients from the reserved flash page.
   Returns 1 (and applies the values) when a valid record exists, else 0. */
uint8_t COEFF_LoadFromFlash(void)
{
    const CoeffFlashRecord_t *rec = (const CoeffFlashRecord_t *)COEFF_FLASH_ADDR;

    if (rec->magic != COEFF_FLASH_MAGIC || rec->version != COEFF_FLASH_VERSION)
        return 0;

    if (rec->crc != crc16_modbus((const uint8_t *)rec->values, sizeof(rec->values)))
        return 0;

    g_coefficients.force_scale    = rec->values[COEFF_IDX_FORCE_SCALE];
    g_coefficients.moment_scale   = rec->values[COEFF_IDX_MOMENT_SCALE];
    g_coefficients.knee_scale     = rec->values[COEFF_IDX_KNEE_SCALE];
    g_coefficients.batt_scale     = rec->values[COEFF_IDX_BATT_SCALE];
    g_coefficients.adc_vref       = rec->values[COEFF_IDX_ADC_VREF];
    g_coefficients.adc_max        = rec->values[COEFF_IDX_ADC_MAX];
    g_coefficients.force_offset   = rec->values[COEFF_IDX_FORCE_OFFSET];
    g_coefficients.moment_offset  = rec->values[COEFF_IDX_MOMENT_OFFSET];
    g_coefficients.knee_offset    = rec->values[COEFF_IDX_KNEE_OFFSET];
    g_coefficients.batt_offset    = rec->values[COEFF_IDX_BATT_OFFSET];
    g_coefficients.adc_smp        = rec->values[COEFF_IDX_ADC_SMP];
    g_coefficients.adc_clk        = rec->values[COEFF_IDX_ADC_CLK];

    g_coefficientsActive = 1;
    COEFF_Apply();
    return 1;
}

/* Helper: read little-endian float32 from byte array */
static float read_f32_le(const uint8_t *p)
{
    union { uint32_t u; float f; } cvt;
    cvt.u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return cvt.f;
}

/* COEFF_ProcessPacket — Parse an incoming coefficient packet from the PC
   Returns 1 on success (CRC valid, values stored), 0 on failure. */
uint8_t COEFF_ProcessPacket(const uint8_t *buf, uint16_t len)
{
    if (len < COEFF_PACKET_MIN_LEN)
        return 0;

    if (buf[0] != COEFF_PACKET_SYNC)
        return 0;

    if (buf[1] != COEFF_PACKET_TYPE)
        return 0;

    uint8_t payload_len = buf[2];
    if (payload_len != COEFF_PAYLOAD_LEN)
        return 0;

    const uint8_t *payload = buf + 3;
    uint16_t crc_rx = (uint16_t)payload[payload_len] | ((uint16_t)payload[payload_len + 1] << 8);
    uint16_t crc_calc = crc16_modbus(buf, 3 + payload_len);
    if (crc_rx != crc_calc)
        return 0;

    /* All good - extract float32 values */
    g_coefficients.force_scale    = read_f32_le(payload + COEFF_IDX_FORCE_SCALE * 4);
    g_coefficients.moment_scale   = read_f32_le(payload + COEFF_IDX_MOMENT_SCALE * 4);
    g_coefficients.knee_scale     = read_f32_le(payload + COEFF_IDX_KNEE_SCALE * 4);
    g_coefficients.batt_scale     = read_f32_le(payload + COEFF_IDX_BATT_SCALE * 4);
    g_coefficients.adc_vref       = read_f32_le(payload + COEFF_IDX_ADC_VREF * 4);
    g_coefficients.adc_max        = read_f32_le(payload + COEFF_IDX_ADC_MAX * 4);
    g_coefficients.force_offset   = read_f32_le(payload + COEFF_IDX_FORCE_OFFSET * 4);
    g_coefficients.moment_offset  = read_f32_le(payload + COEFF_IDX_MOMENT_OFFSET * 4);
    g_coefficients.knee_offset    = read_f32_le(payload + COEFF_IDX_KNEE_OFFSET * 4);
    g_coefficients.batt_offset    = read_f32_le(payload + COEFF_IDX_BATT_OFFSET * 4);
    g_coefficients.adc_smp        = read_f32_le(payload + COEFF_IDX_ADC_SMP * 4);
    g_coefficients.adc_clk        = read_f32_le(payload + COEFF_IDX_ADC_CLK * 4);

    g_coefficientsActive = 1;

    /* Apply immediately to runtime config */
    COEFF_Apply();

    /* Persist to internal flash so the values survive power cycles */
    COEFF_SaveToFlash();

    return 1;
}

/* COEFF_Apply — Apply coefficients to runtime ADC configuration */
void COEFF_Apply(void)
{
    if (!g_coefficientsActive)
        return;

    /* Update ADC manager scale factors */
    ADC_SetForceScale(g_coefficients.force_scale);
    ADC_SetMomentScale(g_coefficients.moment_scale);
    ADC_SetKneeScale(g_coefficients.knee_scale);
    ADC_SetBatteryScale(g_coefficients.batt_scale);

    /* Update ADC electrical parameters */
    ADC_SetVref(g_coefficients.adc_vref);
    ADC_SetMaxCounts(g_coefficients.adc_max);

    /* Update offsets */
    ADC_SetForceOffset(g_coefficients.force_offset);
    ADC_SetMomentOffset(g_coefficients.moment_offset);
    ADC_SetKneeOffset(g_coefficients.knee_offset);
    ADC_SetBatteryOffset(g_coefficients.batt_offset);

    /* Update ADC sample cycles and clock (requires ADC restart) */
    uint32_t smp = (uint32_t)g_coefficients.adc_smp;
    if (smp > 7) smp = 0;
    ADC_SetSampleTime(smp);

    uint32_t clk = (uint32_t)g_coefficients.adc_clk;
    if (clk == 0) clk = 4000000;
    ADC_SetClockFreq(clk);
}

/* COEFF_Print — Display current coefficient values over UART */
void COEFF_Print(void)
{
    char buf[96];

    if (!g_coefficientsActive)
    {
        UART_SendString("Coefficients: not set\r\n");
        return;
    }

    UART_SendString("=== Coefficients ===\r\n");

    sprintf(buf, "Force Scale    : %.3f N/V\r\n", g_coefficients.force_scale);
    UART_SendString(buf);
    sprintf(buf, "Moment Scale   : %.3f Nm/V\r\n", g_coefficients.moment_scale);
    UART_SendString(buf);
    sprintf(buf, "Knee Scale     : %.3f deg/V\r\n", g_coefficients.knee_scale);
    UART_SendString(buf);
    sprintf(buf, "Battery Scale  : %.3f V/V\r\n", g_coefficients.batt_scale);
    UART_SendString(buf);

    sprintf(buf, "ADC VREF       : %.3f V\r\n", g_coefficients.adc_vref);
    UART_SendString(buf);
    sprintf(buf, "ADC Max Counts : %.0f\r\n", g_coefficients.adc_max);
    UART_SendString(buf);

    sprintf(buf, "Force Offset   : %.3f N\r\n", g_coefficients.force_offset);
    UART_SendString(buf);
    sprintf(buf, "Moment Offset  : %.3f Nm\r\n", g_coefficients.moment_offset);
    UART_SendString(buf);
    sprintf(buf, "Knee Offset    : %.3f deg\r\n", g_coefficients.knee_offset);
    UART_SendString(buf);
    sprintf(buf, "Battery Offset : %.3f V\r\n", g_coefficients.batt_offset);
    UART_SendString(buf);

    sprintf(buf, "ADC Sample Cyc : %.0f (0-7)\r\n", g_coefficients.adc_smp);
    UART_SendString(buf);
    sprintf(buf, "ADC Clock Freq : %.0f Hz\r\n", g_coefficients.adc_clk);
    UART_SendString(buf);
}