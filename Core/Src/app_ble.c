/******************************************************************************
 * @file    app_ble.c
 * @author  Jithin Sreenu
 ******************************************************************************/
/*
 * app_ble.c
 *
 * BLE passthrough stub â€” currently routes BLE traffic to UART for debug.
 * Replace the body of BLE_SendString() with real BLE stack calls once
 * the BLE module is integrated.
 */

#include "main.h"
#include <string.h>

/* ========================================================================== */
/* External references                                                        */
/* ========================================================================== */
extern UART_HandleTypeDef huart1;

/* ========================================================================== */
/* BLE_SendString â€” Transmit a string over BLE (stub: mirrors to UART)       */
/* Prints a one-time hook confirmation, then discards. Implement real BLE     */
/* transport here.                                                            */
/* ========================================================================== */
void BLE_SendString(const char *s)
{
  static uint8_t once = 0;

  if (once == 0)
  {
    const char *tag = "[BLE hook OK]\r\n";
    HAL_UART_Transmit(&huart1, (uint8_t *)tag, strlen(tag), 500);
    once = 1;
  }

  (void)s;
}
