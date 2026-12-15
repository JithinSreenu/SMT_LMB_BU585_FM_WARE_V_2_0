/******************************************************************************
 * @file    app_freertos.c
 * @author  Jithin Sreenu
 ******************************************************************************/
/* USER CODE BEGIN Header */
	/**
	  ******************************************************************************
	  * File Name          : app_freertos.c
	  * Description        : FreeRTOS applicative file
	  ******************************************************************************
	  */
	/* USER CODE END Header */

/*
 * FILE OVERVIEW

 * This file implements the FreeRTOS application layer for the STM32U585
 * prosthetic-orthotic controller. It provides:

 *   Section               | Content
 *   ----------------------+--------------------------------------------------
 *   FreeRTOS objects      | demoStreamTimer (periodic timer for telemetry),
 *                         | uartRxQueue (ISR-safe byte FIFO),
 *                         | UartCmdTask (command-processing thread)
 *   MX_FREERTOS_Init()    | Factory that creates all the above objects
 *   StartUartCmdTask()    | Byte-processing loop: text CLI + binary packets
 *   ProcessBinaryThresholdPacket() | CRC-validate and apply PC thresholds
 *   vApplicationTickHook() | Advances HAL_IncTick() from FreeRTOS tick
 *   DemoStreamCallback()  | Builds & sends telemetry frames (real/demo mode)

 * Edit notes:
 *   - Object attributes (priority, stack, queue depth) are defined in the
 *     Private variables section below.
 *   - Adding a new RTOS object requires: (a) handle + attributes here,
 *     (b) osXxxNew() call in MX_FREERTOS_Init(), (c) matching cleanup.
 *   - All UART-bytes-to-application logic flows through uartRxQueue.
 */

	/* Includes ------------------------------------------------------------------*/
	#include "app_freertos.h"

	/* Private includes ----------------------------------------------------------*/
	/* USER CODE BEGIN Includes */
	#include <string.h>
	#include <math.h>
	#include "cmsis_os2.h"
	#include "smart_protocol.h"
	#include "usart.h"

	extern void ProcessCommand(char *cmd);
	extern uint8_t txFrame[];
	extern TelemetryValues_t g_values;
	extern uint8_t g_sequence;
	extern uint8_t g_mode;
	extern HAL_StatusTypeDef UART_SendDMA(uint8_t *buf, uint16_t len);
#include "adc_manager.h"
#include "state_machine.h"
#include "slave_comm.h"
#include "thresholds.h"
#include "coefficients.h"
#include "crypto.h"
#include "main.h"
	/* USER CODE END Includes */

	/* Private typedef -----------------------------------------------------------*/
	/* USER CODE BEGIN PTD */
	/* USER CODE END PTD */

	/* Private define ------------------------------------------------------------*/
	/* USER CODE BEGIN PD */
	/* USER CODE END PD */

	/* Private macro -------------------------------------------------------------*/
	/* USER CODE BEGIN PM */
	/* USER CODE END PM */

	/* Private variables ---------------------------------------------------------*/
	/* USER CODE BEGIN Variables */

/*
 * FREERTOS OBJECT DEFINITIONS â€” Timer, Task, and Queue handles/attributes

 * demoStreamTimer  (osTimerId_t):
 *   Periodic software timer that drives DemoStreamCallback(). Transmits
 *   telemetry frames at a fixed rate. The timer period is determined by
 *   the argument passed to osTimerNew() in MX_FREERTOS_Init.
 *   Edit: change the period in MX_FREERTOS_Init to adjust telemetry rate.

 * UartCmdTask      (osThreadId_t):
 *   Priority: osPriorityNormal. Stack: 2048 bytes (512 * 4).
 *   Reads queued UART bytes, accumulates text commands or binary threshold
 *   packets. Blocking on uartRxQueue with osWaitForever.
 *   Edit: increase stack_size if deeper call chains are added; adjust
 *   priority if task response time must be improved.

 * uartRxQueue      (osMessageQueueId_t):
 *   Depth 64, message size 1 byte. ISR-safe byte FIFO from UART RX interrupt
 *   to UartCmdTask.
 *   Edit: increase depth at high baud rates to reduce drop probability.
 */

	/* Definitions for demoStreamTimer */
	osTimerId_t demoStreamTimerHandle;
	const osTimerAttr_t demoStreamTimer_attributes = {
	  .name = "demoStreamTimer"
	};
	/* USER CODE END Variables */
	/* Definitions for UartCmdTask */
	osThreadId_t UartCmdTaskHandle;
	const osThreadAttr_t UartCmdTask_attributes = {
	  .name = "UartCmdTask",
	  .priority = (osPriority_t) osPriorityNormal,
	  .stack_size = 512 * 4
	};
	/* Definitions for uartRxQueue */
	osMessageQueueId_t uartRxQueueHandle;
	const osMessageQueueAttr_t uartRxQueue_attributes = {
	  .name = "uartRxQueue"
	};

	/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */
static uint8_t g_lastSentState = 0xFF;   /* state last commanded to slave  */

static void DemoStreamCallback(void *argument);
static void ProcessBinaryThresholdPacket(const uint8_t *buf, uint16_t len);
static void ProcessBinaryCoeffPacket(const uint8_t *buf, uint16_t len);
/* USER CODE END FunctionPrototypes */

/*
 * MX_FREERTOS_Init() â€” RTOS object factory (called once at boot)

 * Purpose:   Creates all FreeRTOS objects used by the application:

 *   1. demoStreamTimer (osTimerPeriodic)
 *        Calls DemoStreamCallback() at a fixed interval to stream telemetry
 *        frames over UART. The period (in ticks) is the 2nd argument of
 *        osTimerNew().
 *        Edit: change the timer period to speed up / slow down telemetry.

 *   2. uartRxQueue (osMessageQueue, depth 64, msg size 1 byte)
 *        ISR-safe FIFO that transports incoming UART bytes from the RX
 *        interrupt to StartUartCmdTask.
 *        Edit: increase depth if characters are dropped at high baud rates.

 *   3. UartCmdTask (osThread, priority osPriorityNormal, stack 2048 bytes)
 *        Infinite loop that reads from uartRxQueue and dispatches text
 *        commands or binary threshold packets.
 *        Edit: adjust priority or stack_size in UartCmdTask_attributes.

 * Creation order matters: the queue must exist before the task starts.

 * I/O:       None.

 * Edit notes:
 *   - To add a new task: define osThreadAttr_t, then call osThreadNew()
 *   - To add a new queue: define osMessageQueueAttr_t, then osMessageQueueNew
 *   - To add a new timer: define osTimerAttr_t, then osTimerNew()
 *   - Keep the creation order: queues â†’ timers â†’ tasks
 */
	void MX_FREERTOS_Init(void) {
	  /* USER CODE BEGIN Init */
	  /* USER CODE END Init */

	  /* USER CODE BEGIN RTOS_MUTEX */
	  /* add mutexes, ... */
	  /* USER CODE END RTOS_MUTEX */

	  /* USER CODE BEGIN RTOS_SEMAPHORES */
	  /* add semaphores, ... */
	  /* USER CODE END RTOS_SEMAPHORES */

	  /* USER CODE BEGIN RTOS_TIMERS */
	  /* start timers, add new ones, ... */
	  demoStreamTimerHandle = osTimerNew(DemoStreamCallback, osTimerPeriodic, NULL, &demoStreamTimer_attributes);
	  if (demoStreamTimerHandle != NULL)
	  {
	    osTimerStart(demoStreamTimerHandle, 1);    /* 1 ms = 1 kHz control loop */
	  }
	  /* USER CODE END RTOS_TIMERS */
	  /* creation of uartRxQueue */
	  uartRxQueueHandle = osMessageQueueNew (160, sizeof(uint8_t), &uartRxQueue_attributes);

	  /* USER CODE BEGIN RTOS_QUEUES */
	  /* add queues, ... */
	  /* USER CODE END RTOS_QUEUES */
	  /* creation of UartCmdTask */
	  UartCmdTaskHandle = osThreadNew(StartUartCmdTask , NULL, &UartCmdTask_attributes);

	  /* USER CODE BEGIN RTOS_THREADS */
	  /* add threads, ... */
	  /* USER CODE END RTOS_THREADS */

	  /* USER CODE BEGIN RTOS_EVENTS */
	  /* add events, ... */
	  /* USER CODE END RTOS_EVENTS */

	}
	/* USER CODE BEGIN Header_StartDefaultTask */
	/**
	* @brief Function implementing the UartCmdTask thread.
	* @param argument: Not used
	* @retval None
	*/
	/* USER CODE END Header_StartDefaultTask */

/*
 * StartUartCmdTask() â€” UART command-line / binary-packet reader task

 * Purpose:   Foreground RTOS task that blocks on uartRxQueue (osWaitForever)
 *            and processes each received byte in one of two modes:

 *   BINARY MODE (threshold-packet reception):
 *     When idx == 0 and ch == THR_PACKET_SYNC, the task transitions to
 *     inBinary = 1. Bytes are accumulated in binBuf[64] until
 *     THR_PACKET_MIN_LEN is reached, then ProcessBinaryThresholdPacket() is
 *     called. Both accumulators are reset afterward.

 *   TEXT MODE (CLI command processing):
 *     Characters are appended to cmdBuf[128] until \\r or \\n is received.
 *     The buffer is null-terminated and passed to ProcessCommand().
 *     Backspace (\\b, 0x7F) removes the preceding character.
 *     If cmdBuf overflows (>= 127 chars stored), the buffer is silently
 *     cleared and the partial line is discarded to prevent runaway input.

 * I/O:       Reads single bytes from uartRxQueue (osMessageQueue).
 *            Dispatches complete commands to ProcessCommand().
 *            Dispatches binary packets to ProcessBinaryThresholdPacket().
 *            No return value (infinite loop).

 * Edit notes:
 *   - cmdBuf[] size: change the literal 128 and the sizeof(cmdBuf) checks
 *   - binBuf[] size: must be >= largest threshold packet the protocol allows
 *   - THR_PACKET_SYNC and THR_PACKET_MIN_LEN are defined in thresholds.h
 *   - To support additional line-ending characters, extend the \\r || \\n
 *     condition
 *   - To change the blocking behaviour, modify the osMessageQueueGet timeout
 */
	void StartUartCmdTask (void *argument)
	{
	  uint8_t ch;
	  char cmdBuf[160];
	  uint32_t idx = 0;
	  uint8_t binBuf[64];
	  uint16_t binIdx = 0;
	  uint8_t inBinary = 0;

	  memset(cmdBuf, 0, sizeof(cmdBuf));

	  UART_SendString("\r\nUART Terminal Ready\r\n");
	  UART_SendString("Type 'help <key>' for the command list.\r\n");

	  /* Restore persistent coefficients saved to internal flash */
	  if (COEFF_LoadFromFlash())
	  {
	    UART_SendString("Coefficients restored from flash\r\n");
	  }

	  for(;;)
	  {
		SLAVE_RxService();
		SLAVE_TunnelDrain();
		if (osMessageQueueGet(uartRxQueueHandle, &ch, NULL, 20) == osOK)
		{
/* ---------- binary packet mode (thresholds or coefficients) ---------- */
  if (inBinary)
  {
    if (binIdx < sizeof(binBuf))
      binBuf[binIdx++] = ch;

    /* Try threshold packet first (type 0x31) */
    if (binIdx >= THR_PACKET_MIN_LEN && binBuf[1] == THR_PACKET_TYPE)
    {
      ProcessBinaryThresholdPacket(binBuf, binIdx);
      binIdx = 0;
      inBinary = 0;
      continue;
    }

    /* Try coefficient packet (type 0x32) */
    if (binIdx >= COEFF_PACKET_MIN_LEN && binBuf[1] == COEFF_PACKET_TYPE)
    {
      ProcessBinaryCoeffPacket(binBuf, binIdx);
      binIdx = 0;
      inBinary = 0;
      continue;
    }
    continue;
  }

  /* Detect packet sync byte at start of a line */
  if (idx == 0 && ch == THR_PACKET_SYNC)
  {
    inBinary = 1;
    binBuf[0] = ch;
    binIdx = 1;
    continue;
  }

		  /* ---------- normal text command mode ---------- */
		  if (ch == '\r' || ch == '\n')
		  {
			if (idx > 0)
			{
			  cmdBuf[idx] = '\0';
			  ProcessCommand(cmdBuf);
			  idx = 0;
			  memset(cmdBuf, 0, sizeof(cmdBuf));
			}
		  }
		  else if (ch == '\b' || ch == 127)
		  {
			if (idx > 0)
			{
			  idx--;
			  cmdBuf[idx] = '\0';
			}
		  }
		  else
		  {
			if (idx < (sizeof(cmdBuf) - 1))
			{
			  cmdBuf[idx++] = (char)ch;
			}
			else
			{
			  idx = 0;
			  memset(cmdBuf, 0, sizeof(cmdBuf));
			}
		  }
		}
		else
		{
		  /* Periodic wakeup (20 ms timeout) to drain Slave tunnel replies */
		  SLAVE_TunnelDrain();
		}
	  }
	}

/*
 * ProcessBinaryThresholdPacket() â€” Validate and apply PC-sent threshold

 * Purpose:   Entry point for binary threshold packets received over UART.
 *            Delegates CRC validation and parameter parsing to
 *            THR_ProcessPacket(). On success the new thresholds are applied
 *            immediately; on failure an error string is printed.

 * I/O:       buf â€” pointer to raw packet bytes (sync, payload, CRC)
 *            len â€” number of bytes accumulated in binBuf
 *            Returns void; status reported via UART_SendString()

 * Edit notes:
 *   - Packet format (sync + payload + CRC) is defined in thresholds.h
 *   - Validation logic lives in THR_ProcessPacket() in thresholds.c
 *   - Modify the UART_SendString() messages to change user feedback
 */
static void ProcessBinaryThresholdPacket(const uint8_t *buf, uint16_t len)
{
  if (THR_ProcessPacket(buf, len))
  {
    UART_SendString("Thresholds updated from PC\r\n");
  }
  else
  {
    UART_SendString("Threshold packet invalid (CRC/length)\r\n");
  }
}

/* ========================================================================== */
/* ProcessBinaryCoeffPacket() — Validate and apply PC-sent coefficients       */
/* ========================================================================== */
static void ProcessBinaryCoeffPacket(const uint8_t *buf, uint16_t len)
{
  /* Safety net: the system must be non-functional while coefficients are
     written, even if the app forgets the "halt on" command. */
  g_systemHalt = 1;
  if (COEFF_ProcessPacket(buf, len))
  {
    UART_SendString("Coefficients updated from PC\r\n");
  }
  else
  {
    UART_SendString("Coefficient packet invalid (CRC/length)\r\n");
  }
  g_systemHalt = 0;
}

/* Private application code -------------------------------------------------- */
/* USER CODE BEGIN Application */

/*
 * vApplicationTickHook() â€” FreeRTOS tick hook (called from SysTick ISR)

 * Purpose:   Invoked every RTOS tick from the SysTick IRQ handler. Since
 *            FreeRTOS owns the SysTick interrupt, the HAL timebase must be
 *            advanced explicitly. Without this call, HAL_GetTick() would
 *            never increment and all HAL timeout-based functions would hang.

 * WARNING:   Executes in ISR context â€” no blocking, no printf, no semaphore
 *            operations from within this hook.

 * Edit notes:
 *   - Keep this function minimal; move heavy periodic work to a timer
 *   - If using a different HAL timebase source, remove or conditionalize
 *     this call
 */
void vApplicationTickHook(void)
{
	HAL_IncTick();
}

/*
 * DemoStreamCallback() â€” Telemetry frame builder and UART transmitter

 * Purpose:   Periodic callback driven by demoStreamTimer. Builds a
 *            SmartProtocol telemetry frame from either live ADC readings
 *            (MODE_REAL) or synthetic gait-cycle data (MODE_DEMO), runs
 *            threshold checks, and transmits the frame over UART via DMA.

 * MODE_REAL â€” ADC-sourced data path:
 *   - Reads force_N, moment_Nm, kneeAngle_deg, valvePosition_percent,
 *     batteryVoltage_V from ADC_Get*() accessors.
 *   - ADC_CheckStuck() detects sensor-stuck faults.

 * MODE_DEMO â€” Simulated gait cycle (1.1 s period):
 *   - force_N:      sinusoid ranging 100â€“700 N
 *   - moment_Nm:    sine, Â±20 Nm
 *   - kneeAngle_deg: 10Â° during stance (60% cycle), ramps to 60Â° in swing
 *   - valvePosition: linear 30â€“70%
 *   - batteryVoltage_V: 4.20 V â€“ slow linear discharge (0.2 mV/s)
*   - systemState:   gait phase 0..5 (SM_STATE_* = app STATE_LABELS,
 *                    see demo branch below)
 *   - faultCode:     forced to 0 (no fault in demo mode)
 *
 * Post-processing pipeline (both modes):
 *   1. THR_CheckTelemetry(&g_values) ORs limit violations into faultCode
 *   2. SmartProtocol_BuildPacket() serialises the TelemetryValues_t struct
 *      into txFrame[]
 *   3. UART_SendDMA() enqueues the frame; g_sequence is incremented only
 *      when the return is not HAL_BUSY

 * Edit notes:
 *   - Gait period: change 1.1f in the phase = fmodf(t, 1.1f) / 1.1f line
 *   - Force/moment amplitude: adjust peak values in the sinf() formulas
 *   - Knee ramp: change 0.6f (trigger point) or 50.0f (rate multiplier)
 *   - Battery discharge: adjust t * 0.0002f factor
 *   - To add new telemetry fields: extend TelemetryValues_t struct and
 *     update SmartProtocol_BuildPacket() arguments
 */
	static void DemoStreamCallback(void *argument)
	{
	  uint16_t len;

  /* ========== HALT — system non-functional (coefficient write / calibration) ===
     Skips telemetry build, ADC and slave commands entirely. */
  if (g_systemHalt)
    return;

  /* ========== 1 kHz services: USART3 DMC recovery + decimation ============== */
  static uint16_t s_telem_div = 0;
  static uint8_t  s_prev_mode = MODE_REAL;
  if (g_mode == MODE_REAL && s_prev_mode != MODE_REAL)
  {
    /* Force immediate SWING/STANCE resync when returning from DEMO -> REAL */
    g_lastSentState = 0xFF;
  }
  s_prev_mode = g_mode;
  SLAVE_RxService();

  /* ========== MODE_REAL -- ADC sensor data @ 1 kHz ========================= */
  if (g_mode == MODE_REAL)
  {
    ADC_Poll();
    SM_Run(); /* gait state machine: N-cycle window -> one force/moment/state */

    g_values.force_N            = SM_GetForce() * FORCE_SCALE;
    g_values.moment_Nm          = SM_GetMoment() * MOMENT_SCALE;
    g_values.kneeAngle_deg      = ADC_GetKneeAngle_deg();
    g_values.valvePosition_percent = ADC_GetValvePercent();
    g_values.batteryVoltage_V   = ADC_GetBattery_V();
    g_values.systemState        = SM_GetState();

    g_values.faultCode = (uint16_t)(ADC_CheckStuck() | ADC_CheckSensors());

    /* On every state transition, command the slave (0=SWING, 1=STANCE). */
    uint8_t st = SM_GetState();
    uint8_t slave_state = (st > 0) ? 1 : 0;
    if (slave_state != g_lastSentState)
    {
      g_lastSentState = slave_state;
      SLAVE_SendState(slave_state);
    }
  }

  /* Interleaved 20 Hz DMC Slave telemetry slot (5 ms offset from 100 Hz telemetry) */
  if (g_dmcStreamEnabled && s_telem_div == 5U)
  {
    static uint8_t s_dmc_div = 0;
    static uint8_t s_dmc_seq = 0;
    if (++s_dmc_div >= 5U)
    {
      s_dmc_div = 0;
      uint8_t dmcFrame[25];
      SLAVE_BuildDmcPacket(dmcFrame, s_dmc_seq++);
      (void)UART_SendDMA(dmcFrame, 25U);
    }
  }

  /* Decimate PC telemetry packet stream to 100 Hz (1000 / 10) */
  if (++s_telem_div < 10U)
    return;
  s_telem_div = 0;

  /* ========== MODE_DEMO -- simulated data @ 100 Hz ========================= */
  if (g_mode != MODE_REAL)
  {
    uint32_t tick = HAL_GetTick();
    float t = tick / 1000.0f;
    float phase = fmodf(t, 1.1f) / 1.1f;

    /* 6-phase clinical demo — phase edges and sequence mirror the
       telemetry app's demo emulator (SWING -> LOADING -> MID-STANCE ->
       TERMINAL-STANCE -> PRE-SWING -> SWING) and the REAL state machine
       codes (SM_STATE_*, state_machine.h). Old code emitted only 0..3 in
       a different order, so the app never saw TERMINAL-STANCE / PRE-SWING
       in demo mode — that mismatch is fixed here. */
    if (phase < 0.04f)            g_values.systemState = SM_STATE_SWING;
    else if (phase < 0.12f)       g_values.systemState = SM_STATE_LOADING;
    else if (phase < 0.35f)       g_values.systemState = SM_STATE_MID_STANCE;
    else if (phase < 0.58f)       g_values.systemState = SM_STATE_TERMINAL_STANCE;
    else if (phase < 0.70f)       g_values.systemState = SM_STATE_PRE_SWING;
    else                          g_values.systemState = SM_STATE_SWING;

    /* Force/moment coherent with the state: stance bump during
       LOADING..TERMINAL-STANCE, near-zero in swing. */
    if (phase >= 0.10f && phase < 0.58f)
    {
      float p = (phase - 0.10f) / 0.48f;              /* 0..1 over the bump */
      g_values.force_N   = 720.0f * sinf(p * 3.14159265f);
      g_values.moment_Nm =  32.0f * sinf(p * 3.14159265f);
    }
    else
    {
      g_values.force_N   = 12.0f + 10.0f * sinf(phase * 6.0f * 3.14159265f);
      g_values.moment_Nm = -2.0f +  1.5f * sinf(phase * 6.0f * 3.14159265f);
    }
    g_values.kneeAngle_deg = (phase > 0.6f) ? (10.0f + 50.0f * ((phase - 0.6f) / 0.4f)) : 10.0f;
    g_values.valvePosition_percent = 30.0f + 40.0f * phase;
    g_values.batteryVoltage_V = 4.20f - (t * 0.0002f);

    g_values.faultCode = 0;

    /* Command the Slave DMC continuously during MODE_DEMO (zero effect on MODE_REAL).
       Sends SWING/STANCE state transitions + 20 Hz smooth prosthetic gait dual setpoints. */
    {
      static uint8_t s_demo_dmc_div = 0U;
      uint8_t slave_state = (g_values.systemState > 0U) ? 1U : 0U;
      if (slave_state != g_lastSentState)
      {
        g_lastSentState = slave_state;
        SLAVE_SendState(slave_state);
      }
      else if (++s_demo_dmc_div >= 5U)
      {
        float demo_c1 = 0.0f, demo_c2 = 0.0f;
        s_demo_dmc_div = 0U;
        if (phase < 0.60f)
        {
          float s = sinf((phase / 0.60f) * 3.14159265f);
          demo_c1 = 10.0f + 35.0f * s;
          demo_c2 = 5.0f  + 12.0f * s;
        }
        else
        {
          float sw = sinf(((phase - 0.60f) / 0.40f) * 3.14159265f);
          demo_c1 = 55.0f * sw;
          demo_c2 = 15.0f * sw;
        }
        SLAVE_SendDualCmd(demo_c1, demo_c2);
      }
    }
  }

  /* ========== Threshold check ========== */
  g_values.faultCode |= THR_CheckTelemetry(&g_values);

	  if (CRYPTO_IsArmed())
	  {
	    /* Encrypted path: sync seq to the crypto counter so AAD seq and
	       IV counter stay consistent (dropped frames just appear as gaps). */
	    static uint8_t enc31[CRYPTO_FRAME_LEN];
	    g_sequence = (uint8_t)(CRYPTO_GetCounter() & 0xFFu);
	    SmartProtocol_BuildPacket(txFrame, &len, g_sequence, &g_values);
	    CRYPTO_EncryptFrame(txFrame, enc31);
	    if (UART_SendDMA(enc31, CRYPTO_FRAME_LEN) != HAL_BUSY)
	    {
	      g_sequence = (uint8_t)(CRYPTO_GetCounter() & 0xFFu);
	    }
	    /* On BUSY the counter was still consumed (never reuse an IV);
	       next tick re-syncs and the app bridges the gap. */
	  }
	  else
	  {
	    SmartProtocol_BuildPacket(txFrame, &len, g_sequence, &g_values);
	    if (UART_SendDMA(txFrame, len) != HAL_BUSY)
	    {
	      g_sequence++;
	    }
	  }
	}
	/* USER CODE END Application */

