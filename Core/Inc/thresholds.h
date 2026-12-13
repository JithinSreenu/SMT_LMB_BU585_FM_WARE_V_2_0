/******************************************************************************
 * @file    thresholds.h
 * @author  Jithin Sreenu
 ******************************************************************************/
#ifndef __THRESHOLDS_H__
#define __THRESHOLDS_H__

#include <stdint.h>
#include "smart_protocol.h"

/* ========================================================================== */
/* Binary threshold packet format (from PC dashboard)                         */
/* ========================================================================== */

#define THR_PACKET_SYNC     0xA5   /* Packet sync byte                        */
#define THR_PACKET_TYPE     0x31   /* Packet type identifier                  */
#define THR_PACKET_MIN_LEN  45     /* Minimum valid packet length (bytes)     */

/* 10 x float32 little-endian = 40 bytes payload */
#define THR_NUM_FIELDS      10
#define THR_PAYLOAD_LEN     (THR_NUM_FIELDS * 4)

/* Payload field indexes (each index x 4 = byte offset into payload) */
#define THR_IDX_FORCE_MIN   0
#define THR_IDX_FORCE_MAX   1
#define THR_IDX_MOMENT_MIN  2
#define THR_IDX_MOMENT_MAX  3
#define THR_IDX_KNEE_MIN    4
#define THR_IDX_KNEE_MAX    5
#define THR_IDX_VALVE_MIN   6
#define THR_IDX_VALVE_MAX   7
#define THR_IDX_BATT_MIN    8
#define THR_IDX_BATT_MAX    9

/* ========================================================================== */
/* Thresholds data structure                                                  */
/* Stores min/max limits for each sensor. Loaded from PC via binary packet.   */
/* ========================================================================== */
typedef struct
{
    float force_min;
    float force_max;
    float moment_min;
    float moment_max;
    float knee_min;
    float knee_max;
    float valve_min;
    float valve_max;
    float batt_min;
    float batt_max;
} Thresholds_t;

/* ========================================================================== */
/* Fault code bit definitions (16-bit faultCode register)                     */
/* Bit assignments match the dashboard protocol specification.                */
/* ========================================================================== */

#define STATUS_FORCE_OVER_MAX       0x0001   /* Bit 0: Force exceeds max     */
#define STATUS_FORCE_UNDER_MIN      0x0002   /* Bit 1: Force below min       */
#define STATUS_FORCE_SENSOR_FAIL    0x0004   /* Bit 2: Force sensor fault    */
#define STATUS_MOMENT_OVER_MAX      0x0008   /* Bit 3: Moment exceeds max    */
#define STATUS_MOMENT_UNDER_MIN     0x0010   /* Bit 4: Moment below min      */
#define STATUS_KNEE_OVER_MAX        0x0020   /* Bit 5: Knee exceeds max      */
#define STATUS_KNEE_UNDER_MIN       0x0040   /* Bit 6: Knee below min        */
#define STATUS_KNEE_SENSOR_FAIL     0x0080   /* Bit 7: Knee sensor fault     */
#define STATUS_VALVE_OVER_MAX       0x0100   /* Bit 8: Valve exceeds max     */
#define STATUS_VALVE_UNDER_MIN      0x0200   /* Bit 9: Valve below min       */
#define STATUS_VALVE_SENSOR_FAIL    0x0400   /* Bit 10: Valve sensor fault   */
#define STATUS_BATT_OVER_MAX        0x0800   /* Bit 11: Battery exceeds max  */
#define STATUS_BATT_UNDER_MIN       0x1000   /* Bit 12: Battery below min    */
#define STATUS_BATT_SENSOR_FAIL     0x2000   /* Bit 13: Battery sensor fault */
#define STATUS_ADC_STUCK_ZERO       0x4000   /* Bit 14: ADC stuck at zero    */
#define STATUS_ADC_STUCK_VREF       0x8000   /* Bit 15: ADC stuck at VREF    */

/* ========================================================================== */
/* Global threshold state                                                     */
/* g_thresholdsActive = 1 once a valid packet has been received from the PC.  */
/* ========================================================================== */
extern uint8_t g_thresholdsActive;
extern Thresholds_t g_thresholds;

/* ========================================================================== */
/* Public API                                                                 */
/* ========================================================================== */

/* Parse a binary threshold packet from the PC.
   Returns 1 on success (CRC valid, values stored), 0 on failure. */
uint8_t THR_ProcessPacket(const uint8_t *buf, uint16_t len);

/* Compare live telemetry against active thresholds.
   Returns 16-bit fault code with violation bits set. */
uint16_t THR_CheckTelemetry(const TelemetryValues_t *v);

/* Print current threshold limits via UART_SendString */
void THR_Print(void);

#endif
