/******************************************************************************
 * @file    coefficients.h
 * @author  Jithin Sreenu
 ******************************************************************************/
#ifndef __COEFFICIENTS_H__
#define __COEFFICIENTS_H__

#include <stdint.h>

/* ========================================================================== */
/* Binary coefficient packet format (from PC dashboard)                       */
/* ========================================================================== */

#define COEFF_PACKET_SYNC     0xA5   /* Packet sync byte                        */
#define COEFF_PACKET_TYPE     0x32   /* Packet type identifier                  */
#define COEFF_PACKET_MIN_LEN  53     /* Minimum valid packet length (bytes)     */

/* 12 x float32 little-endian = 48 bytes payload */
#define COEFF_NUM_FIELDS      12
#define COEFF_PAYLOAD_LEN     (COEFF_NUM_FIELDS * 4)

/* Payload field indexes (each index x 4 = byte offset into payload) */
#define COEFF_IDX_FORCE_SCALE     0
#define COEFF_IDX_MOMENT_SCALE    1
#define COEFF_IDX_KNEE_SCALE      2
#define COEFF_IDX_BATT_SCALE      3
#define COEFF_IDX_ADC_VREF        4
#define COEFF_IDX_ADC_MAX         5
#define COEFF_IDX_FORCE_OFFSET    6
#define COEFF_IDX_MOMENT_OFFSET   7
#define COEFF_IDX_KNEE_OFFSET     8
#define COEFF_IDX_BATT_OFFSET     9
#define COEFF_IDX_ADC_SMP         10
#define COEFF_IDX_ADC_CLK         11

/* ========================================================================== */
/* Coefficients data structure                                                */
/* Stores scale factors, offsets, and ADC parameters. Loaded from PC.         */
/* ========================================================================== */
typedef struct
{
    float force_scale;      /* Force scale factor (N per V)          */
    float moment_scale;     /* Moment scale factor (Nm per V)        */
    float knee_scale;       /* Knee scale factor (deg per V)         */
    float batt_scale;       /* Battery scale factor (V per V)        */
    float adc_vref;         /* ADC reference voltage (V)             */
    float adc_max;          /* ADC max counts (4095 for 12-bit)      */
    float force_offset;     /* Force zero offset (N)                 */
    float moment_offset;    /* Moment zero offset (Nm)               */
    float knee_offset;      /* Knee zero offset (deg)                */
    float batt_offset;      /* Battery zero offset (V)               */
    float adc_smp;          /* ADC sample cycles (0-7)               */
    float adc_clk;          /* ADC clock frequency (Hz)              */
} Coefficients_t;

/* ========================================================================== */
/* Global coefficient state                                                   */
/* ========================================================================== */
extern uint8_t g_coefficientsActive;
extern Coefficients_t g_coefficients;

/* ========================================================================== */
/* Flash persistence                                                          */
/* Uses the last 8 KB page of the 2 MB internal flash (bank 2, page 127).     */
/* ========================================================================== */

#define COEFF_FLASH_MAGIC     0x434F4546UL  /* "COEF"                          */
#define COEFF_FLASH_ADDR      0x081FE000UL  /* Last 8 KB page (bank 2)         */
#define COEFF_FLASH_PAGE      127U          /* Page index within bank 2        */
#define COEFF_FLASH_BANK      0x00000002U   /* FLASH_BANK_2                    */
#define COEFF_FLASH_VERSION   1U

/* ========================================================================== */
/* Public API                                                                 */
/* ========================================================================== */

/* Parse a binary coefficient packet from the PC.
   Returns 1 on success (CRC valid, values stored), 0 on failure.
   On success the values are applied and saved to internal flash. */
uint8_t COEFF_ProcessPacket(const uint8_t *buf, uint16_t len);

/* Apply coefficients to runtime configuration */
void COEFF_Apply(void);

/* Save current g_coefficients to internal flash (skips write if unchanged).
   Returns 1 on success, 0 on failure. */
uint8_t COEFF_SaveToFlash(void);

/* Load coefficients from internal flash. Validates magic + CRC before use.
   Returns 1 if restored (and applied), 0 if no valid record exists. */
uint8_t COEFF_LoadFromFlash(void);

/* Print current coefficient values via UART_SendString */
void COEFF_Print(void);

#endif