/*
 * smart_protocol.h
 *
 *  Created on: Jul 13, 2026
 *      Author: Jithin Sreenu
 *
 *  Defines the telemetry data struct and the smart protocol packet builder
 *  for communication between the STM32 and the dashboard/PC.
 *
 *  Packet format (25 bytes):
 *    [0-1]   Sync bytes          0xAA 0x55
 *    [2]     Sequence number
 *    [3-4]   Force               int16  (N * 100)
 *    [5-6]   Moment              int16  (Nm * 100)
 *    [7-8]   Knee angle          int16  (deg * 100)
 *    [9-10]  Valve position      uint16 (percent)
 *    [11-12] Battery voltage     uint16 (V * 100)
 *    [13]    System state        uint8
 *    [14-15] Fault code          uint16 (bitmask, see thresholds.h)
 *    [23-24] CRC-16/MODBUS       uint16
 */

#ifndef SMART_PROTOCOL_H
#define SMART_PROTOCOL_H

#include <stdint.h>

/* ========================================================================== */
/* Telemetry data structure                                                   */
/* This struct holds all sensor values, system state, and fault bits.         */
/* Filled by DemoStreamCallback (app_freertos.c) and transmitted via          */
/* SmartProtocol_BuildPacket().                                                */
/* ========================================================================== */
typedef struct
{
  float force_N;                /* Force reading in Newtons                    */
  float moment_Nm;              /* Moment reading in Newton-metres             */
  float kneeAngle_deg;          /* Knee joint angle in degrees                 */
  float valvePosition_percent;  /* Spool / valve position in percent           */
  float batteryVoltage_V;       /* Battery voltage in Volts                    */
  uint8_t systemState;          /* System operating state (0-255)              */
  uint16_t faultCode;           /* 16-bit fault register bitmask               */
} TelemetryValues_t;

/* ========================================================================== */
/* Public API                                                                 */
/* ========================================================================== */
void SmartProtocol_BuildPacket(uint8_t *buf,
                                uint16_t *outLen,
                                uint8_t sequence,
                                const TelemetryValues_t *values);

#endif