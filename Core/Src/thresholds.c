/******************************************************************************
 * @file    thresholds.c
 * @author  Jithin Sreenu
 ******************************************************************************/
#include "thresholds.h"

/* ========================================================================== */
/* Global threshold state                                                     */
/* g_thresholdsActive is set to 1 after the first valid packet from the PC.   */
/* ========================================================================== */
uint8_t g_thresholdsActive = 0;
Thresholds_t g_thresholds = {0};

/* ========================================================================== */
/* Local CRC-16/MODBUS (same polynomial as smart_protocol.c)                  */
/* Polynomial 0x8005, initial 0xFFFF, used for packet integrity.             */
/* ========================================================================== */
static uint16_t crc16_modbus(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++)
        {
            if (crc & 0x0001)
                crc = (crc >> 1) ^ 0xA001;
            else
                crc >>= 1;
        }
    }
    return crc;
}

/* ========================================================================== */
/* Little-endian float32 reader                                               */
/* Reconstructs a 32-bit float from 4 consecutive little-endian bytes.        */
/* ========================================================================== */
static float read_f32_le(const uint8_t *b)
{
    union { uint32_t u; float f; } conv;
    conv.u = (uint32_t)b[0]
           | ((uint32_t)b[1] << 8)
           | ((uint32_t)b[2] << 16)
           | ((uint32_t)b[3] << 24);
    return conv.f;
}

/* ========================================================================== */
/* THR_ProcessPacket — Parse an incoming threshold packet from the PC         */
/* Packet format: sync(0xA5) + type(0x31) + len + 40B payload + CRC16        */
/* Returns 1 on success, 0 on any validation failure.                         */
/* ========================================================================== */
uint8_t THR_ProcessPacket(const uint8_t *buf, uint16_t len)
{
    if (len < THR_PACKET_MIN_LEN)
        return 0;

    if (buf[0] != THR_PACKET_SYNC || buf[1] != THR_PACKET_TYPE)
        return 0;

    uint8_t payloadLen = buf[2];
    if (payloadLen != THR_PAYLOAD_LEN)
        return 0;

    uint16_t crcField = (uint16_t)buf[3 + payloadLen]
                      | ((uint16_t)buf[4 + payloadLen] << 8);

    uint16_t crcCalc = crc16_modbus(buf, 3 + payloadLen);
    if (crcCalc != crcField)
        return 0;

    const uint8_t *p = buf + 3;
    g_thresholds.force_min  = read_f32_le(p + THR_IDX_FORCE_MIN * 4);
    g_thresholds.force_max  = read_f32_le(p + THR_IDX_FORCE_MAX * 4);
    g_thresholds.moment_min = read_f32_le(p + THR_IDX_MOMENT_MIN * 4);
    g_thresholds.moment_max = read_f32_le(p + THR_IDX_MOMENT_MAX * 4);
    g_thresholds.knee_min   = read_f32_le(p + THR_IDX_KNEE_MIN * 4);
    g_thresholds.knee_max   = read_f32_le(p + THR_IDX_KNEE_MAX * 4);
    g_thresholds.valve_min  = read_f32_le(p + THR_IDX_VALVE_MIN * 4);
    g_thresholds.valve_max  = read_f32_le(p + THR_IDX_VALVE_MAX * 4);
    g_thresholds.batt_min   = read_f32_le(p + THR_IDX_BATT_MIN * 4);
    g_thresholds.batt_max   = read_f32_le(p + THR_IDX_BATT_MAX * 4);

    g_thresholdsActive = 1;
    return 1;
}

/* ========================================================================== */
/* THR_CheckTelemetry — Compare live data against active thresholds           */
/* Returns a 16-bit fault bitmask. Each bit indicates a threshold violation.  */
/* Returns 0 if no thresholds have been set (g_thresholdsActive == 0).        */
/* ========================================================================== */
uint16_t THR_CheckTelemetry(const TelemetryValues_t *v)
{
    uint16_t status = 0;

    if (!g_thresholdsActive)
        return 0;

    if (v->force_N < g_thresholds.force_min)
        status |= STATUS_FORCE_UNDER_MIN;
    if (v->force_N > g_thresholds.force_max)
        status |= STATUS_FORCE_OVER_MAX;

    if (v->moment_Nm < g_thresholds.moment_min)
        status |= STATUS_MOMENT_UNDER_MIN;
    if (v->moment_Nm > g_thresholds.moment_max)
        status |= STATUS_MOMENT_OVER_MAX;

    if (v->kneeAngle_deg < g_thresholds.knee_min)
        status |= STATUS_KNEE_UNDER_MIN;
    if (v->kneeAngle_deg > g_thresholds.knee_max)
        status |= STATUS_KNEE_OVER_MAX;

    if (v->valvePosition_percent < g_thresholds.valve_min)
        status |= STATUS_VALVE_UNDER_MIN;
    if (v->valvePosition_percent > g_thresholds.valve_max)
        status |= STATUS_VALVE_OVER_MAX;

    if (v->batteryVoltage_V < g_thresholds.batt_min)
        status |= STATUS_BATT_UNDER_MIN;
    if (v->batteryVoltage_V > g_thresholds.batt_max)
        status |= STATUS_BATT_OVER_MAX;

    return status;
}

/* ========================================================================== */
/* THR_Print — Display current threshold values over UART                     */
/* Used by the "get thresholds" CLI command.                                  */
/* ========================================================================== */
#include "main.h"

void THR_Print(void)
{
    UART_SendString("Thresholds:\r\n");

    UART_SendString(" Force: ");
    UART_SendString("min="); UART_SendFloat2(g_thresholds.force_min);
    UART_SendString(" max="); UART_SendFloat2(g_thresholds.force_max);
    UART_SendString(" N\r\n");

    UART_SendString(" Moment: ");
    UART_SendString("min="); UART_SendFloat2(g_thresholds.moment_min);
    UART_SendString(" max="); UART_SendFloat2(g_thresholds.moment_max);
    UART_SendString(" Nm\r\n");

    UART_SendString(" Knee: ");
    UART_SendString("min="); UART_SendFloat2(g_thresholds.knee_min);
    UART_SendString(" max="); UART_SendFloat2(g_thresholds.knee_max);
    UART_SendString(" deg\r\n");

    UART_SendString(" Valve: ");
    UART_SendString("min="); UART_SendFloat2(g_thresholds.valve_min);
    UART_SendString(" max="); UART_SendFloat2(g_thresholds.valve_max);
    UART_SendString(" %\r\n");

    UART_SendString(" Battery: ");
    UART_SendString("min="); UART_SendFloat2(g_thresholds.batt_min);
    UART_SendString(" max="); UART_SendFloat2(g_thresholds.batt_max);
    UART_SendString(" V\r\n");
}
