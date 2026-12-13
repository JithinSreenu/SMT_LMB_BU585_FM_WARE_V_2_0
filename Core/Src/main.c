/******************************************************************************
 * @file    main.c
 * @author  Jithin Sreenu
 ******************************************************************************/
/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "cmsis_os2.h"
#include "crc.h"
#include "gpdma.h"
#include "icache.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
/* Application-level headers for CLI, telemetry, ADC, and threshold checking */
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include "smart_protocol.h"
#include "adc.h"
#include "adc_manager.h"
#include "state_machine.h"
#include "thresholds.h"
#include "coefficients.h"
#include "slave_comm.h"
#include "crypto.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* Terminal state machine — guides the user through multi-step data entry
   for force, moment, knee angle, valve, battery, state, and fault code. */
typedef enum
{
  MODE_COMMAND = 0,
  MODE_WAIT_FORCE,
  MODE_WAIT_MOMENT,
  MODE_WAIT_KNEE,
  MODE_WAIT_VALVE,
  MODE_WAIT_BATT,
  MODE_WAIT_STATE,
  MODE_WAIT_FAULT
} TerminalMode_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Developer key guarding the `help` command list. Bare `help` (and the
   boot banner) reveal nothing; `help <key>` prints the full list.
   Change this before any release build. Lowercase, no spaces
   (the CLI lowercases input before matching). */
#define HELP_PASSWORD  "dev-access"
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
/* ---- UART / FreeRTOS ---- */
uint8_t rx_byte;                            /* Single byte received from UART ISR     */
extern osMessageQueueId_t uartRxQueueHandle;/* Queue feeding received bytes to task   */

/* ---- CLI terminal ---- */
static TerminalMode_t termMode = MODE_COMMAND;/* Current multi-step entry mode         */
static uint8_t txBusy = 0;                  /* DMA TX busy flag                        */
uint8_t txFrame[64];                        /* Shared TX buffer for DMA and packet     */

/* ---- Telemetry globals ---- */
TelemetryValues_t g_values = {0};           /* Current sensor + state + fault values   */
uint8_t g_sequence = 0;                     /* Smart protocol packet sequence counter   */
uint8_t g_mode = MODE_REAL;                 /* REAL (ADC) or DEMO (simulated) mode     */
volatile uint8_t g_systemHalt = 0;          /* 1 = telemetry/slave stream halted        */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void SystemPower_Config(void);
void MX_FREERTOS_Init(void);

/* USER CODE BEGIN PFP */
/* ---- UART transport ---- */
HAL_StatusTypeDef UART_SendDMA(uint8_t *buf, uint16_t len);
void UART_SendString(const char *s);

/* ---- CLI command processing ---- */
void ProcessCommand(char *cmd);
static void PrintPrompt(void);
static void PrintCurrentTelemetry(void);

/* ---- LED control ---- */
static void LED_Red_On(void);
static void LED_Red_Off(void);
static void LED_Green_On(void);
static void LED_Green_Off(void);
static void LED_All_On(void);
static void LED_All_Off(void);

/* ---- String utilities ---- */
static void StringToLower(char *s);
static int IsFloatString(const char *s);
static int IsIntString(const char *s);

/* ---- Numeric output formatters ---- */
static void UART_SendUint(uint32_t value);
void UART_SendFloat2(float value);

/* ---- External BLE stub ---- */
extern void BLE_SendString(const char *s);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* USER CODE END 0 */

int main(void)
{
  /* ---- HAL and system init ---- */
  HAL_Init();
  SystemPower_Config();
  SystemClock_Config();

  /* Enable VDDA (analog power domain) — without this the ADC has no
   * analog supply and every conversion reads 0 on STM32U5. */
  HAL_PWREx_EnableVddA();

  /* ---- Peripheral init ---- */
  MX_GPIO_Init();
  MX_GPDMA1_Init();
  MX_ICACHE_Init();
  MX_CRC_Init();
  MX_USART1_UART_Init();

MX_ADC1_Init();
    ADC_Manager_Init();
    SM_Init();
    CRYPTO_Init();

  /* ---- Master-slave link (USART3) ---- */
  MX_USART3_UART_Init();
  SLAVE_Init();

  /* ---- FreeRTOS kernel init ---- */
  osKernelInitialize();
  MX_FREERTOS_Init();

  /* ---- Start UART RX (queue must exist first) ---- */
  HAL_UART_Receive_IT(&huart1, &rx_byte, 1);

  /* ---- Start RTOS scheduler ---- */
  osKernelStart();

  /* Scheduler never returns — this is unreachable */
  while (1)
  {
  }
}

/* ========================================================================== */
/* System clock configuration                                                 */
/* MSI oscillator → PLL → 160 MHz system clock.                               */
/* ========================================================================== */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_MSI | RCC_OSCILLATORTYPE_MSIK;
  RCC_OscInitStruct.MSIState = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = RCC_MSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.MSIClockRange = RCC_MSIRANGE_4;
  RCC_OscInitStruct.MSIKState = RCC_MSIK_ON;
  RCC_OscInitStruct.MSIKClockRange = RCC_MSIKRANGE_4;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_MSI;
  RCC_OscInitStruct.PLL.PLLMBOOST = RCC_PLLMBOOST_DIV1;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 80;
  RCC_OscInitStruct.PLL.PLLP = 2;
  RCC_OscInitStruct.PLL.PLLQ = 2;
  RCC_OscInitStruct.PLL.PLLR = 2;
  RCC_OscInitStruct.PLL.PLLRGE = RCC_PLLVCIRANGE_0;
  RCC_OscInitStruct.PLL.PLLFRACN = 0;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2
                              |RCC_CLOCKTYPE_PCLK3;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/* ========================================================================== */
/* System power configuration — enables SMPS regulator                       */
/* ========================================================================== */
static void SystemPower_Config(void)
{
  /*
   * LDO supply — more robust; SMPS is more efficient but requires correct
   * external inductor/caps. If ADC init hangs, LDO eliminates SMPS as cause.
   * On B-U585I-IOT02A both options work.
   */
  if (HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY) != HAL_OK)
  {
    Error_Handler();
  }
}

/* ========================================================================== */
/* HAL UART receive callback — called from ISR on each received byte          */
/* Toggles green LED as heartbeat, pushes byte to FreeRTOS queue, re-arms IT. */
/* ========================================================================== */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    HAL_GPIO_TogglePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin);
    (void)osMessageQueuePut(uartRxQueueHandle, &rx_byte, 0, 0);
    HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
  }
  else if (huart->Instance == USART3)
  {
    /* Handled by HAL_UARTEx_RxEventCallback (idle-line DMA) */
  }
}

/* ========================================================================== */
/* USART3 idle-DMA event — fires ~1 ms after each slave packet burst          */
/* (USART3 RX uses HAL_UARTEx_ReceiveToIdle_DMA, not plain Receive_DMA)        */
/* ========================================================================== */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
  if (huart->Instance == USART3)
  {
    SLAVE_RxEvent(Size);
  }
}

/* ========================================================================== */
/* HAL UART error callback — called from the UART ISR on overrun / frame /    */
/* noise / parity errors. Re-arms the receive path so a single bus glitch     */
/* cannot silently kill the console or the slave link.                        */
/* ========================================================================== */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    /* Clear error flags and re-arm CLI RX */
    __HAL_UART_CLEAR_OREFLAG(huart);
    __HAL_UART_CLEAR_FEFLAG(huart);
    __HAL_UART_CLEAR_NEFLAG(huart);
    HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
  }
  else if (huart->Instance == USART3)
  {
    /* Flag the slave link; SLAVE_RxService() re-arms it from task context */
    __HAL_UART_CLEAR_OREFLAG(huart);
    __HAL_UART_CLEAR_FEFLAG(huart);
    g_slaveLinkError = 1;
  }
}

/* ========================================================================== */
/* UART string transmit — blocking transmit with BLE passthrough             */
/* Spins until any in-progress DMA completes, then uses HAL_UART_Transmit.    */
/* ========================================================================== */
void UART_SendString(const char *s)
{
  /* Spin-wait for any in-progress DMA TX to finish */
  uint32_t _to = 10000000;
  while (txBusy)
  {
    if (--_to == 0) break;
    __NOP();
  }

  /* Claim the bus, blocking-transmit (avoids DMA conflict on huart1), release */
  txBusy = 1;
  HAL_UART_Transmit(&huart1, (uint8_t *)s, strlen(s), 1000);
  txBusy = 0;

  BLE_SendString(s);
}

/* ========================================================================== */
/* LED control helpers — active-low (GPIO_PIN_RESET = ON)                    */
/* ========================================================================== */
static void LED_Red_On(void)
{
  HAL_GPIO_WritePin(LED_RED_GPIO_Port, LED_RED_Pin, GPIO_PIN_RESET);
}

static void LED_Red_Off(void)
{
  HAL_GPIO_WritePin(LED_RED_GPIO_Port, LED_RED_Pin, GPIO_PIN_SET);
}

static void LED_Green_On(void)
{
  HAL_GPIO_WritePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin, GPIO_PIN_RESET);
}

static void LED_Green_Off(void)
{
  HAL_GPIO_WritePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin, GPIO_PIN_SET);
}

static void LED_All_On(void)
{
  LED_Red_On();
  LED_Green_On();
}

static void LED_All_Off(void)
{
  LED_Red_Off();
  LED_Green_Off();
}

/* ========================================================================== */
/* String utility — convert in-place to lowercase                            */
/* ========================================================================== */
static void StringToLower(char *s)
{
  while (*s)
  {
    *s = (char)tolower((unsigned char)*s);
    s++;
  }
}

/* ========================================================================== */
/* CLI prompt — print "CMD> "                                                */
/* ========================================================================== */
static void PrintPrompt(void)
{
  UART_SendString("CMD> ");
}


/* ========================================================================== */
/* CLI command processor — parses and executes all terminal commands         */
/* ========================================================================== */
void ProcessCommand(char *cmd)
{
  char msg[160];

  /* ---- Multi-step data entry: force ---- */
  if (termMode == MODE_WAIT_FORCE)
  {
    if (IsFloatString(cmd))
    {
      g_values.force_N = strtof(cmd, NULL);
      UART_SendString("Enter moment (Nm):\r\n");
      termMode = MODE_WAIT_MOMENT;
    }
    else
    {
      UART_SendString("Invalid force. Enter force (N):\r\n");
    }
    return;
  }

  /* ---- Multi-step data entry: moment ---- */
  if (termMode == MODE_WAIT_MOMENT)
  {
    if (IsFloatString(cmd))
    {
      g_values.moment_Nm = strtof(cmd, NULL);
      UART_SendString("Enter knee angle (deg):\r\n");
      termMode = MODE_WAIT_KNEE;
    }
    else
    {
      UART_SendString("Invalid moment. Enter moment (Nm):\r\n");
    }
    return;
  }

  /* ---- Multi-step data entry: knee angle ---- */
  if (termMode == MODE_WAIT_KNEE)
  {
    if (IsFloatString(cmd))
    {
      g_values.kneeAngle_deg = strtof(cmd, NULL);
      UART_SendString("Enter valve position (%):\r\n");
      termMode = MODE_WAIT_VALVE;
    }
    else
    {
      UART_SendString("Invalid knee angle. Enter knee angle (deg):\r\n");
    }
    return;
  }

  /* ---- Multi-step data entry: valve position ---- */
  if (termMode == MODE_WAIT_VALVE)
  {
    if (IsFloatString(cmd))
    {
      g_values.valvePosition_percent = strtof(cmd, NULL);
      UART_SendString("Enter battery voltage (V):\r\n");
      termMode = MODE_WAIT_BATT;
    }
    else
    {
      UART_SendString("Invalid valve position. Enter valve position (%):\r\n");
    }
    return;
  }

  /* ---- Multi-step data entry: battery voltage ---- */
  if (termMode == MODE_WAIT_BATT)
  {
    if (IsFloatString(cmd))
    {
      g_values.batteryVoltage_V = strtof(cmd, NULL);
      UART_SendString("Enter system state:\r\n");
      termMode = MODE_WAIT_STATE;
    }
    else
    {
      UART_SendString("Invalid battery voltage. Enter battery voltage (V):\r\n");
    }
    return;
  }

  /* ---- Multi-step data entry: system state ---- */
  if (termMode == MODE_WAIT_STATE)
  {
    if (IsIntString(cmd))
    {
      int v = atoi(cmd);
      if (v < 0 || v > 255)
      {
        UART_SendString("Invalid system state range. Enter 0..255:\r\n");
      }
      else
      {
        g_values.systemState = (uint8_t)v;
        UART_SendString("Enter fault code:\r\n");
        termMode = MODE_WAIT_FAULT;
      }
    }
    else
    {
      UART_SendString("Invalid system state. Enter system state:\r\n");
    }
    return;
  }

  /* ---- Multi-step data entry: fault code (final step) ---- */
  if (termMode == MODE_WAIT_FAULT)
  {
    if (IsIntString(cmd))
    {
      long v = atol(cmd);
      if (v < 0 || v > 65535)
      {
        UART_SendString("Invalid fault code range. Enter 0..65535:\r\n");
      }
      else
      {
        g_values.faultCode = (uint16_t)v;
        UART_SendString("Telemetry updated:\r\n");
        PrintCurrentTelemetry();
        termMode = MODE_COMMAND;
        PrintPrompt();
      }
    }
    else
    {
      UART_SendString("Invalid fault code. Enter fault code:\r\n");
    }
    return;
  }

  /* ---- If not in command mode, block other commands ---- */
  if (termMode != MODE_COMMAND)
  {
    UART_SendString("Finish current data entry first.\r\n");
    return;
  }

  StringToLower(cmd);

  /* ============= LED commands ============= */
  if (strcmp(cmd, "red on") == 0)
  {
    LED_Red_On();
    UART_SendString("Red LED ON\r\n");
  }
  else if (strcmp(cmd, "red off") == 0)
  {
    LED_Red_Off();
    UART_SendString("Red LED OFF\r\n");
  }
  else if (strcmp(cmd, "green on") == 0)
  {
    LED_Green_On();
    UART_SendString("Green LED ON\r\n");
  }
  else if (strcmp(cmd, "green off") == 0)
  {
    LED_Green_Off();
    UART_SendString("Green LED OFF\r\n");
  }
  else if (strcmp(cmd, "all on") == 0)
  {
    LED_All_On();
    UART_SendString("All LEDs ON\r\n");
  }
  else if (strcmp(cmd, "all off") == 0)
  {
    LED_All_Off();
    UART_SendString("All LEDs OFF\r\n");
  }
  /* ============= Status command ============= */
  else if (strcmp(cmd, "status") == 0)
  {
    GPIO_PinState red = HAL_GPIO_ReadPin(LED_RED_GPIO_Port, LED_RED_Pin);
    GPIO_PinState green = HAL_GPIO_ReadPin(LED_GREEN_GPIO_Port, LED_GREEN_Pin);

    strcpy(msg, "RED:");
    UART_SendString(msg);
    UART_SendString((red == GPIO_PIN_RESET) ? "ON" : "OFF");
    UART_SendString(" GREEN:");
    UART_SendString((green == GPIO_PIN_RESET) ? "ON" : "OFF");
    UART_SendString("\r\n");
  }
  /* ============= Data-entry mode ============= */
  else if (strcmp(cmd, "data") == 0)
  {
    UART_SendString("Enter force (N):\r\n");
    termMode = MODE_WAIT_FORCE;
  }
  /* ============= Show current telemetry ============= */
  else if (strcmp(cmd, "show") == 0)
  {
    PrintCurrentTelemetry();
  }
  /* ============= CRC debug ============= */
  else if (strcmp(cmd, "crc") == 0)
  {
    uint16_t len;
    uint16_t crc16;
    uint32_t i;
    char line[160];
    char one[8];

    SmartProtocol_BuildPacket(txFrame, &len, g_sequence, &g_values);

    crc16 =  (uint16_t)txFrame[23]
           | ((uint16_t)txFrame[24] << 8);

    sprintf(line, "SEQ=%u LEN=%u CRC16=0x%04X\r\n", g_sequence, len, crc16);
    UART_SendString(line);

    UART_SendString("FRAME: ");
    for (i = 0; i < len; i++)
    {
      sprintf(one, "%02X ", txFrame[i]);
      UART_SendString(one);
    }
    UART_SendString("\r\n");
  }
  /* ============= DMA test ============= */
  else if (strcmp(cmd, "dmatest") == 0)
  {
    strcpy((char *)txFrame, "DMA TX OK\r\n");

    if (UART_SendDMA(txFrame, strlen((char *)txFrame)) == HAL_BUSY)
    {
      UART_SendString("TX busy\r\n");
    }
  }
  /* ============= Set force ============= */
  else if (strncmp(cmd, "set force ", 10) == 0)
  {
    g_values.force_N = strtof(&cmd[10], NULL);
    UART_SendString("Force updated\r\n");
  }
  /* ============= Set moment ============= */
  else if (strncmp(cmd, "set moment ", 11) == 0)
  {
    g_values.moment_Nm = strtof(&cmd[11], NULL);
    UART_SendString("Moment updated\r\n");
  }
  /* ============= Set knee angle ============= */
  else if (strncmp(cmd, "set knee ", 9) == 0)
  {
    g_values.kneeAngle_deg = strtof(&cmd[9], NULL);
    UART_SendString("Knee angle updated\r\n");
  }
  /* ============= Set valve position ============= */
  else if (strncmp(cmd, "set valve ", 10) == 0)
  {
    g_values.valvePosition_percent = strtof(&cmd[10], NULL);
    UART_SendString("Valve position updated\r\n");
  }
  /* ============= Set battery voltage ============= */
  else if (strncmp(cmd, "set batt ", 9) == 0)
  {
    g_values.batteryVoltage_V = strtof(&cmd[9], NULL);
    UART_SendString("Battery voltage updated\r\n");
  }
  /* ============= Set system state (0-255) ============= */
  else if (strncmp(cmd, "set state ", 10) == 0)
  {
    if (IsIntString(&cmd[10]))
    {
      int v = atoi(&cmd[10]);
      if (v >= 0 && v <= 255)
      {
        g_values.systemState = (uint8_t)v;
        UART_SendString("System state updated\r\n");
      }
      else
      {
        UART_SendString("State must be 0..255\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid state value\r\n");
    }
  }
  /* ============= Set fault code (0-65535) ============= */
  else if (strncmp(cmd, "set fault ", 10) == 0)
  {
    if (IsIntString(&cmd[10]))
    {
      long v = atol(&cmd[10]);
      if (v >= 0 && v <= 65535)
      {
        g_values.faultCode = (uint16_t)v;
        UART_SendString("Fault code updated\r\n");
      }
      else
      {
        UART_SendString("Fault must be 0..65535\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid fault value\r\n");
    }
  }
  /* ============= Send smart-protocol packet ============= */
  else if (strcmp(cmd, "smart") == 0)
  {
    uint16_t len;

    SmartProtocol_BuildPacket(txFrame, &len, g_sequence, &g_values);

    if (UART_SendDMA(txFrame, len) == HAL_BUSY)
    {
      UART_SendString("TX busy\r\n");
    }
    else
    {
      g_sequence++;
    }
  }
  /* ============= Per-channel sensor diagnostics ============= */
  else if (strcmp(cmd, "sensors") == 0)
  {
    ADC_SensorStatus();
  }
  /* ============= ADC debug dump ============= */
  else if (strcmp(cmd, "adc debug") == 0)
  {
    ADC_Debug("cmd");
  }
  /* ============= Live ADC pin readout ============= */
  else if (strcmp(cmd, "adc") == 0)
  {
    uint8_t key;
    char line[160];

    UART_SendString("\r\nLive ADC pins (A0-A5) - press any key to exit\r\n");
    while (1)
    {
      ADC_Poll();

      sprintf(line, "A0=%5u (%4umV) A1=%5u (%4umV) A2=%5u (%4umV) A3=%5u (%4umV) A4=%5u (%4umV) A5=%5u (%4umV)\r\n",
              (unsigned)ADC_GetRaw(ADC_CH_FORCE),      (unsigned)(ADC_GetVoltage(ADC_CH_FORCE) * 1000.0f),
              (unsigned)ADC_GetRaw(ADC_CH_MOMENT),     (unsigned)(ADC_GetVoltage(ADC_CH_MOMENT) * 1000.0f),
              (unsigned)ADC_GetRaw(ADC_CH_KNEE_ANGLE), (unsigned)(ADC_GetVoltage(ADC_CH_KNEE_ANGLE) * 1000.0f),
              (unsigned)ADC_GetRaw(ADC_CH_VALVE),      (unsigned)(ADC_GetVoltage(ADC_CH_VALVE) * 1000.0f),
              (unsigned)ADC_GetRaw(ADC_CH_BATTERY),    (unsigned)(ADC_GetVoltage(ADC_CH_BATTERY) * 1000.0f),
              (unsigned)ADC_GetRaw(ADC_CH_EXTRA),      (unsigned)(ADC_GetVoltage(ADC_CH_EXTRA) * 1000.0f));
      UART_SendString(line);

      if (osMessageQueueGet(uartRxQueueHandle, &key, NULL, 500) == osOK)
        break;
    }
    UART_SendString("Live ADC readout stopped\r\n");
  }
  /* ============= State machine: window size (N cycles) ============= */
  else if (strncmp(cmd, "set cycles ", 11) == 0)
  {
    if (IsIntString(&cmd[11]))
    {
      int v = atoi(&cmd[11]);
      if (v >= 1 && v <= 255)
      {
        SM_SetWindowSize((uint8_t)v);
        char line[48];
        sprintf(line, "Window size set to %d cycles\r\n", v);
        UART_SendString(line);
      }
      else
      {
        UART_SendString("Cycles must be 1..255\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid cycles value\r\n");
    }
  }
  /* ============= State machine: load-cell combine mode ============= */
  else if (strncmp(cmd, "set lmode ", 10) == 0)
  {
    if (IsIntString(&cmd[10]))
    {
      int v = atoi(&cmd[10]);
      if (v >= 0 && v <= 4)
      {
        SM_SetCombineMode((uint8_t)v);
        UART_SendString("Load-cell mode set (0=SUM 1=AVG 2=MAX 3=MIN 4=DIRECT)\r\n");
      }
      else
      {
        UART_SendString("Mode must be 0..4 (0=SUM 1=AVG 2=MAX 3=MIN 4=DIRECT)\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid mode value\r\n");
    }
  }
  /* ============= State machine: moment arm ============= */
  else if (strncmp(cmd, "set arm ", 8) == 0)
  {
    if (IsFloatString(&cmd[8]))
    {
      float v = strtof(&cmd[8], NULL);
      if (v > 0.0f)
      {
        SM_SetMomentArm(v);
        UART_SendString("Moment arm updated\r\n");
      }
      else
      {
        UART_SendString("Arm must be > 0\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid arm value\r\n");
    }
  }
  /* ============= State machine: stance threshold ============= */
  else if (strncmp(cmd, "set stance ", 11) == 0)
  {
    if (IsFloatString(&cmd[11]))
    {
      float v = strtof(&cmd[11], NULL);
      if (v >= 0.0f)
      {
        SM_SetStanceMin(v);
        UART_SendString("Stance min updated\r\n");
      }
      else
      {
        UART_SendString("Threshold must be >= 0\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid threshold value\r\n");
    }
  }
  /* ============= State machine status ============= */
  else if (strcmp(cmd, "sm") == 0)
  {
    SM_PrintStatus();
  }
  /* ============= State machine: stance range max ============= */
  else if (strncmp(cmd, "set stmax ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f && v >= SM_GetStanceMin())
      {
        SM_SetStanceMax(v);
        UART_SendString("Stance range max updated\r\n");
      }
      else
      {
        UART_SendString("Max must be >= 0 and >= stance min\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: swing range min ============= */
  else if (strncmp(cmd, "set swmin ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f)
      {
        SM_SetSwingMin(v);
        UART_SendString("Swing range min updated\r\n");
      }
      else
      {
        UART_SendString("Min must be >= 0\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: swing range max ============= */
  else if (strncmp(cmd, "set swmax ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f && v >= SM_GetSwingMin())
      {
        SM_SetSwingMax(v);
        UART_SendString("Swing range max updated\r\n");
      }
      else
      {
        UART_SendString("Max must be >= 0 and >= swing min\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: pre-swing band min ============= */
  else if (strncmp(cmd, "set psmin ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f)
      {
        SM_SetPreSwingMin(v);
        UART_SendString("Pre-swing min updated\r\n");
      }
      else
      {
        UART_SendString("Min must be >= 0\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: pre-swing band max ============= */
  else if (strncmp(cmd, "set psmax ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f && v >= SM_GetPreSwingMin())
      {
        SM_SetPreSwingMax(v);
        UART_SendString("Pre-swing max updated\r\n");
      }
      else
      {
        UART_SendString("Max must be >= 0 and >= pre-swing min\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: loading/terminal transition min ============= */
  else if (strncmp(cmd, "set lomin ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f)
      {
        SM_SetLoadingMin(v);
        UART_SendString("Loading/terminal min updated\r\n");
      }
      else
      {
        UART_SendString("Min must be >= 0\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: loading/terminal transition max ============= */
  else if (strncmp(cmd, "set lomax ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f && v >= SM_GetLoadingMin())
      {
        SM_SetLoadingMax(v);
        UART_SendString("Loading/terminal max updated\r\n");
      }
      else
      {
        UART_SendString("Max must be >= 0 and >= loading min\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: mid-stance band min ============= */
  else if (strncmp(cmd, "set msmin ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f)
      {
        SM_SetMidStanceMin(v);
        UART_SendString("Mid-stance min updated\r\n");
      }
      else
      {
        UART_SendString("Min must be >= 0\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: mid-stance band max ============= */
  else if (strncmp(cmd, "set msmax ", 10) == 0)
  {
    if (IsFloatString(&cmd[10]))
    {
      float v = strtof(&cmd[10], NULL);
      if (v >= 0.0f && v >= SM_GetMidStanceMin())
      {
        SM_SetMidStanceMax(v);
        UART_SendString("Mid-stance max updated\r\n");
      }
      else
      {
        UART_SendString("Max must be >= 0 and >= mid-stance min\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: decision input ============= */
  else if (strncmp(cmd, "set sinput ", 11) == 0)
  {
    if (IsIntString(&cmd[11]))
    {
      int v = atoi(&cmd[11]);
      if (v >= 0 && v <= 2)
      {
        SM_SetDecisionInput((uint8_t)v);
        if (v == 0) UART_SendString("Decision input set (0=FORCE)\r\n");
        else if (v == 1) UART_SendString("Decision input set (1=MOMENT)\r\n");
        else UART_SendString("Decision input set (2=FORCE_KNEE)\r\n");
      }
      else
      {
        UART_SendString("Input must be 0 (FORCE), 1 (MOMENT), or 2 (FORCE_KNEE)\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: moment calculation mode ============= */
  else if (strncmp(cmd, "set mmode ", 10) == 0)
  {
    if (IsIntString(&cmd[10]))
    {
      int v = atoi(&cmd[10]);
      if (v >= 0 && v <= 3)
      {
        SM_SetMomentMode((uint8_t)v);
        UART_SendString("Moment mode set (0=FORCE_ARM 1=DIFF 2=ABSDIFF 3=DIRECT)\r\n");
      }
      else
      {
        UART_SendString("Mode must be 0..3 (0=FORCE_ARM 1=DIFF 2=ABSDIFF 3=DIRECT)\r\n");
      }
    }
    else
    {
      UART_SendString("Invalid value\r\n");
    }
  }
  /* ============= State machine: knee angle bands (for FORCE_KNEE mode) ============= */
  else if (strncmp(cmd, "set kswmin ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneeSwingMin(v); UART_SendString("Knee swing min set\r\n");
  }
  else if (strncmp(cmd, "set kswmax ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneeSwingMax(v); UART_SendString("Knee swing max set\r\n");
  }
  else if (strncmp(cmd, "set kpsmin ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneePreSwingMin(v); UART_SendString("Knee pre-swing min set\r\n");
  }
  else if (strncmp(cmd, "set kpsmax ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneePreSwingMax(v); UART_SendString("Knee pre-swing max set\r\n");
  }
  else if (strncmp(cmd, "set klo_min ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneeLoadingMin(v); UART_SendString("Knee loading min set\r\n");
  }
  else if (strncmp(cmd, "set klo_max ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneeLoadingMax(v); UART_SendString("Knee loading max set\r\n");
  }
  else if (strncmp(cmd, "set kmsmin ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneeMidStanceMin(v); UART_SendString("Knee mid-stance min set\r\n");
  }
  else if (strncmp(cmd, "set kmsmax ", 11) == 0)
  {
    float v = atof(cmd + 11); SM_SetKneeMidStanceMax(v); UART_SendString("Knee mid-stance max set\r\n");
  }
  else if (strncmp(cmd, "set ktermmin ", 13) == 0)
  {
    float v = atof(cmd + 13); SM_SetKneeTerminalMin(v); UART_SendString("Knee terminal min set\r\n");
  }
  else if (strncmp(cmd, "set ktermmax ", 13) == 0)
  {
    float v = atof(cmd + 13); SM_SetKneeTerminalMax(v); UART_SendString("Knee terminal max set\r\n");
  }
  else if (strncmp(cmd, "set kpremin ", 12) == 0)
  {
    float v = atof(cmd + 12); SM_SetKneePreSwingMin2(v); UART_SendString("Knee pre-swing min (alt) set\r\n");
  }
  else if (strncmp(cmd, "set kpremax ", 12) == 0)
  {
    float v = atof(cmd + 12); SM_SetKneePreSwingMax2(v); UART_SendString("Knee pre-swing max (alt) set\r\n");
  }
  /* ============= Slave: status, dual cmd & ASCII tunnel ==================== */
  else if (strcmp(cmd, "slave") == 0)
  {
    uint8_t s = SLAVE_GetLastSentState();
    char line[80];
    if (s == SM_STATE_STANCE)
      sprintf(line, "Last sent to slave: STANCE (1) [USART3]\r\n");
    else if (s == SM_STATE_SWING)
      sprintf(line, "Last sent to slave: SWING (0) [USART3]\r\n");
    else
      sprintf(line, "Nothing sent to slave yet [USART3]\r\n");
    UART_SendString(line);
  }
  else if (strcmp(cmd, "dmc link") == 0 || strcmp(cmd, "dmc link status") == 0)
  {
    UART_SendString("DMC link: USART3 (PD8/PD9 @ 115200)\r\n");
  }
  else if (strcmp(cmd, "dmc stream on") == 0)
  {
    g_dmcStreamEnabled = 1U;
    UART_SendString("DMC telemetry stream ON (0xAA 0x57 @ 20Hz)\r\n");
  }
  else if (strcmp(cmd, "dmc stream off") == 0)
  {
    g_dmcStreamEnabled = 0U;
    UART_SendString("DMC telemetry stream OFF\r\n");
  }
  else if (strcmp(cmd, "dmc status") == 0)
  {
    char line[160];
    uint8_t alive = (g_slaveExt.valid && (HAL_GetTick() - g_slaveExt.last_tick <= 250U)) ? 1U : 0U;
    sprintf(line, "{\"dmc\":1,\"alive\":%u,\"link\":\"USART3\",\"c1\":%.2f,\"c2\":%.2f,\"f1\":%.2f,\"f2\":%.2f,\"i1\":%.1f,\"i2\":%.1f,\"nfault\":%u,\"en\":%u}\r\n",
            (unsigned)alive,
            (double)g_slaveExt.cmd1_x100 / 100.0, (double)g_slaveExt.cmd2_x100 / 100.0,
            (double)g_slaveExt.spool1_x100 / 100.0, (double)g_slaveExt.spool2_x100 / 100.0,
            (double)g_slaveExt.i1_x10 / 10.0, (double)g_slaveExt.i2_x10 / 10.0,
            (unsigned)g_slaveExt.nfault, (unsigned)(g_slaveExt.flags & 0x01U));
    UART_SendString(line);
  }
  else if (strncmp(cmd, "dmc dual ", 9) == 0)
  {
    float c1 = 0.0f, c2 = 0.0f;
    if (sscanf(&cmd[9], "%f %f", &c1, &c2) == 2)
    {
      SLAVE_SendDualCmd(c1, c2);
      char line[64];
      sprintf(line, "DMC dual target -> %.1f%%, %.1f%%\r\n", (double)c1, (double)c2);
      UART_SendString(line);
    }
    else
    {
      UART_SendString("Usage: dmc dual <c1%> <c2%>\r\n");
    }
  }
  else if (strncmp(cmd, "dmc ", 4) == 0)
  {
    SLAVE_SendTunnelCmd(&cmd[4]);
  }
  /* ============= System halt (non-functional mode for calibration) ============= */
  else if (strcmp(cmd, "halt on") == 0)
  {
    g_systemHalt = 1;
    UART_SendString("System HALTED — telemetry and valve commands stopped\r\n");
  }
  else if (strcmp(cmd, "halt off") == 0)
  {
    g_systemHalt = 0;
    UART_SendString("System resumed\r\n");
  }
  else if (strcmp(cmd, "halt") == 0)
  {
    UART_SendString(g_systemHalt ? "System is HALTED\r\n" : "System is RUNNING\r\n");
  }
  /* ============= Demo stream control ============= */
  else if (strcmp(cmd, "demo on") == 0)
  {
    extern osTimerId_t demoStreamTimerHandle;
    osTimerStart(demoStreamTimerHandle, 10);
    UART_SendString("Demo stream ON (100 Hz)\r\n");
  }
  else if (strcmp(cmd, "demo off") == 0)
  {
    extern osTimerId_t demoStreamTimerHandle;
    osTimerStop(demoStreamTimerHandle);
    UART_SendString("Demo stream OFF\r\n");
  }
  /* ============= Mode switching ============= */
  else if (strcmp(cmd, "mode demo") == 0)
  {
    g_mode = MODE_DEMO;
    UART_SendString("Switched to DEMO mode (simulated data)\r\n");
  }
  else if (strcmp(cmd, "mode real") == 0)
  {
    g_mode = MODE_REAL;
    UART_SendString("Switched to REAL mode (ADC sensor data)\r\n");
  }
  /* ============= Threshold commands ============= */
  else if (strcmp(cmd, "get thresholds") == 0)
  {
    THR_Print();
  }
  else if (strcmp(cmd, "get coefficients") == 0)
  {
    COEFF_Print();
  }
  /* ============= Software reset (used by crypto auto-setup) ============= */
  else if (strcmp(cmd, "reboot") == 0)
  {
    UART_SendString("Rebooting...\r\n");
    osDelay(200); /* let the message leave the UART before reset */
    NVIC_SystemReset();
  }
  /* ============= Crypto (AES-256-GCM link encryption) ============= */
  else if (strcmp(cmd, "crypto status") == 0)
  {
    CRYPTO_PrintStatus();
  }
  else if (strcmp(cmd, "crypto on") == 0)
  {
    if (CRYPTO_SetArmed(1))
    {
      if (CRYPTO_IsArmed())
        UART_SendString("Crypto ARMED — telemetry sends 31B v2 frames\r\n");
      else
        UART_SendString("Crypto armed but NO PSK SET — still plaintext until 'set key <64hex>'\r\n");
    }
    else
      UART_SendString("Crypto arm FAILED (flash write error)\r\n");
  }
  else if (strcmp(cmd, "crypto off") == 0)
  {
    if (CRYPTO_SetArmed(0))
      UART_SendString("Crypto OFF — telemetry sends 25B plaintext\r\n");
    else
      UART_SendString("Crypto disarm FAILED (flash write error)\r\n");
  }
  else if (strcmp(cmd, "crypto hello") == 0)
  {
    uint8_t hello[CRYPTO_HELLO_LEN];
    CRYPTO_BuildHello(hello);
    /* Wait up to 30 ms for any active 100 Hz DMA transfer so hello never drops. */
    uint32_t wait_ms = 0;
    while (txBusy && wait_ms < 30U)
    {
      osDelay(1);
      wait_ms++;
    }
    txBusy = 1;
    (void)HAL_UART_Transmit(&huart1, hello, CRYPTO_HELLO_LEN, 100);
    txBusy = 0;
  }
  else if (strncmp(cmd, "set key ", 8) == 0)
  {
    uint8_t psk[32];
    if (CRYPTO_ParseHex64(&cmd[8], psk))
    {
      if (CRYPTO_SetPsk(psk))
      {
        memset(psk, 0, sizeof(psk));
        UART_SendString("PSK stored — reboot for fresh nonce/session, then Set+Request in app\r\n");
      }
      else
      {
        memset(psk, 0, sizeof(psk));
        UART_SendString("PSK store FAILED (flash write error)\r\n");
      }
    }
    else
    {
      UART_SendString("Usage: set key <64 hex chars>\r\n");
    }
  }
  else if (strncmp(cmd, "knee dual ", 10) == 0)
  {
    ADC_SetKneeDualBridge((uint8_t)(atoi(&cmd[10]) != 0));
    UART_SendString(ADC_GetKneeDualBridge() ? "Knee mode: DUAL-SINCOS (A2+A5)\r\n" : "Knee mode: SINGLE-CH (A2)\r\n");
  }
  else if (strcmp(cmd, "board") == 0)
  {
    char line[160];
    sprintf(line, "B-U585I-IOT02A Testbed | PC=USART1(PA9/10) | DMC=USART3(PD8/9) | Knee=%s | Mode=%s\r\n",
            ADC_GetKneeDualBridge() ? "DUAL" : "SINGLE",
            (g_mode == MODE_REAL) ? "REAL" : "DEMO");
    UART_SendString(line);
  }
  /* ============= Help (developer-key gated) ============= */
else if (strncmp(cmd, "help ", 5) == 0)
    {
      if (strcmp(&cmd[5], HELP_PASSWORD) == 0)
      {
      UART_SendString("Commands: red on, red off, green on, green off, all on, all off, status, show, data, crc, dmatest, sensors, adc, adc debug, set force x, set moment x, set knee x, set valve x, set batt x, set state x, set fault x, smart, set cycles N, set lmode N, set arm x, set stance x, set stmax x, set swmin x, set swmax x, set psmin x, set psmax x, set lomin x, set lomax x, set msmin x, set msmax x, set sinput N, set mmode N, set kswmin x, set kswmax x, set kpsmin x, set kpsmax x, set klo_min x, set klo_max x, set kmsmin x, set kmsmax x, set ktermmin x, set ktermmax x, set kpremin x, set kpremax x, sm, slave, dmc stream on|off, dmc status, dmc dual c1 c2, dmc <cmd>, dmc link, knee dual <0|1>, board, halt on, halt off, halt, demo on, demo off, mode demo, mode real, get thresholds, get coefficients, crypto status, crypto on, crypto off, crypto hello, set key <64hex>, reboot, help\r\n");
      }
      else
      {
        UART_SendString("Denied\r\n");
        osDelay(500); /* slow brute-force over the console */
      }
    }
  else if (strcmp(cmd, "help") == 0)
    {
      UART_SendString("Restricted. Usage: help <key>\r\n");
    }
  else
  {
    UART_SendString("Unknown command\r\n");
  }

  if (termMode == MODE_COMMAND)
  {
    PrintPrompt();
  }
}


/* ========================================================================== */
/* String validation helpers                                                  */
/* ========================================================================== */

/* Returns 1 if the string is a valid floating-point number */
static int IsFloatString(const char *s)
{
  char *endptr;

  if (*s == '\0')
    return 0;

  strtof(s, &endptr);

  return (*endptr == '\0');
}

/* Returns 1 if the string is a valid integer (optional +/- sign + digits) */
static int IsIntString(const char *s)
{
  if (*s == '\0')
    return 0;

  if (*s == '+' || *s == '-')
    s++;

  if (*s == '\0')
    return 0;

  while (*s)
  {
    if (!isdigit((unsigned char)*s))
      return 0;
    s++;
  }

  return 1;
}

/* ========================================================================== */
/* Numeric output formatters — transmit uint32 and float32 over UART          */
/* ========================================================================== */

/* Transmit an unsigned 32-bit integer as decimal string */
static void UART_SendUint(uint32_t value)
{
  char buf[11];
  int i = 0;
  int j;
  char tmp;

  if (value == 0U)
  {
    UART_SendString("0");
    return;
  }

  while ((value > 0U) && (i < (int)(sizeof(buf) - 1)))
  {
    buf[i++] = (char)('0' + (value % 10U));
    value /= 10U;
  }

  for (j = 0; j < (i / 2); j++)
  {
    tmp = buf[j];
    buf[j] = buf[i - 1 - j];
    buf[i - 1 - j] = tmp;
  }

  buf[i] = '\0';
  UART_SendString(buf);
}

/* Transmit a float with 2 decimal places (e.g. "12.34") */
void UART_SendFloat2(float value)
{
  uint32_t intPart;
  uint32_t fracPart;

  if (value < 0.0f)
  {
    UART_SendString("-");
    value = -value;
  }

  intPart = (uint32_t)value;
  fracPart = (uint32_t)((value - (float)intPart) * 100.0f + 0.5f);

  if (fracPart >= 100U)
  {
    intPart++;
    fracPart = 0U;
  }

  UART_SendUint(intPart);
  UART_SendString(".");

  if (fracPart < 10U)
  {
    UART_SendString("0");
  }

  UART_SendUint(fracPart);
}

/* ========================================================================== */
/* PrintCurrentTelemetry — send all telemetry values as labelled text over   */
/* UART. Called by the "show" CLI command and after data entry completes.     */
/* ========================================================================== */
static void PrintCurrentTelemetry(void)
{
  UART_SendString("FORCE=");
  UART_SendFloat2(g_values.force_N);
  UART_SendString(" N ");

  UART_SendString("MOMENT=");
  UART_SendFloat2(g_values.moment_Nm);
  UART_SendString(" Nm ");

  UART_SendString("KNEE=");
  UART_SendFloat2(g_values.kneeAngle_deg);
  UART_SendString(" deg ");

  UART_SendString("VALVE=");
  UART_SendFloat2(g_values.valvePosition_percent);
  UART_SendString(" % ");

  UART_SendString("BATT=");
  UART_SendFloat2(g_values.batteryVoltage_V);
  UART_SendString(" V ");

  UART_SendString("STATE=");
  UART_SendUint(g_values.systemState);
  UART_SendString(" ");

  UART_SendString("FAULT=");
  UART_SendUint(g_values.faultCode);
  UART_SendString("\r\n");
}

/* ========================================================================== */
/* DMA-based UART transmit — non-blocking, sets txBusy flag                  */
/*                                                                           */
/* The frame is COPIED into a dedicated TX buffer before the DMA starts.     */
/* The caller's buffer (e.g. the shared txFrame used by the 100 Hz demo      */
/* stream and by the command handler) can then be reused immediately by any  */
/* other task without tearing the bytes the DMA is still shifting out —      */
/* tearing the buffer mid-transmit was the boot-time CRC-corruption cause.   */
/* ========================================================================== */
static uint8_t dma_tx_buf[256];

HAL_StatusTypeDef UART_SendDMA(uint8_t *buf, uint16_t len)
{
  if (txBusy)
    return HAL_BUSY;

  if (len > sizeof(dma_tx_buf))
    return HAL_ERROR;

  txBusy = 1;
  memcpy(dma_tx_buf, buf, len);

  if (HAL_UART_Transmit_DMA(&huart1, dma_tx_buf, len) != HAL_OK)
  {
    txBusy = 0;
    return HAL_ERROR;
  }

  return HAL_OK;
}

/* ========================================================================== */
/* HAL UART TX complete callback — clears txBusy so next TX can start        */
/* ========================================================================== */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    txBusy = 0;
  }
}

/* ========================================================================== */
/* Error handler — disables interrupts and halts                             */
/* ========================================================================== */
void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {

  }
}
#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
}
#endif
