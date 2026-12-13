/*
 * smart_protocol.c
 *
 *  Created on: Jul 13, 2026
 *      Author: Jithin Sreenu
 *
 *  Implements the smart telemetry protocol packet builder.
 *  Converts floating-point sensor data into a fixed 25-byte binary frame
 *  with CRC-16/MODBUS protection for transmission over UART/DMA.
 */

#include "smart_protocol.h"
#include <string.h>

/* ========================================================================== */
/* Packet layout constants                                                     */
/* ========================================================================== */
#define SMART_PACKET_LEN        25U   /* Total packet size in bytes           */
#define SMART_CRC_INPUT_LEN     23U   /* Number of bytes CRC is computed over */

/* ========================================================================== */
/* Little-endian helpers                                                      */
/* ========================================================================== */

/* Store uint16 as little-endian into buffer */
static void put_u16_le(uint8_t *b, uint16_t v)
{
  b[0] = (uint8_t)(v & 0xFFU);
  b[1] = (uint8_t)((v >> 8) & 0xFFU);
}

/* Store int16 as little-endian into buffer */
static void put_i16_le(uint8_t *b, int16_t v)
{
  b[0] = (uint8_t)(v & 0xFF);
  b[1] = (uint8_t)((v >> 8) & 0xFF);
}

/* ========================================================================== */
/* CRC-16/MODBUS computation                                                  */
/* Polynomial 0x8005, initial 0xFFFF, used for packet integrity checking.    */
/* ========================================================================== */
static uint16_t crc16_modbus(const uint8_t *data, uint8_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint8_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++)
        {
            if (crc & 0x0001)
                crc = (crc >> 1) ^ 0xA001;
            else
                crc = (crc >> 1);
        }
    }
    return crc;
}

/* ========================================================================== */
/* Public API — Build a complete smart protocol packet                        */
/* ========================================================================== */
void SmartProtocol_BuildPacket(uint8_t *buf,
                               uint16_t *outLen,
                               uint8_t sequence,
                               const TelemetryValues_t *values)
{
  memset(buf, 0, SMART_PACKET_LEN);

  /* Scale floating-point sensor values to fixed-point for transmission */
  int16_t force_x100    = (int16_t)(values->force_N * 100.0f);
  int16_t moment_x100   = (int16_t)(values->moment_Nm * 100.0f);
  int16_t knee_x100     = (int16_t)(values->kneeAngle_deg * 100.0f);
  uint16_t valve_raw    = (uint16_t)(values->valvePosition_percent);
  uint16_t battery_x100 = (uint16_t)(values->batteryVoltage_V * 100.0f);

  /* Header: sync bytes + sequence */
  buf[0] = 0xAA;
  buf[1] = 0x55;
  buf[2] = sequence;

  /* Payload: sensor data in fixed-point little-endian */
  put_i16_le(&buf[3],  force_x100);
  put_i16_le(&buf[5],  moment_x100);
  put_i16_le(&buf[7],  knee_x100);
  put_u16_le(&buf[9],  valve_raw);
  put_u16_le(&buf[11], battery_x100);
  buf[13] = values->systemState;
  put_u16_le(&buf[14], values->faultCode);

  /* Footer: CRC-16 covering bytes 0-22 */
  uint16_t crc = crc16_modbus(buf, SMART_CRC_INPUT_LEN);
  buf[23] = (uint8_t)(crc & 0xFFU);
  buf[24] = (uint8_t)((crc >> 8) & 0xFFU);

  *outLen = SMART_PACKET_LEN;
}

