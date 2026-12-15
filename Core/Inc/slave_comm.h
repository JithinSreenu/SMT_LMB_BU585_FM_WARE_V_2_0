/******************************************************************************
 * @file    slave_comm.h
 * @author  Jithin Sreenu
 * @brief   B-U585I-IOT02A <-> DMC inter-board link (USART3 PD8/PD9 @ 115200)
 ******************************************************************************/
#ifndef __SLAVE_COMM_H__
#define __SLAVE_COMM_H__

#include <stdint.h>
#include "main.h"

/* ========================================================================== */
/* PROTOCOL CONSTANTS                                                         */
/* ========================================================================== */
#define SLAVE_SYNC_BYTE        0xA5
#define SLAVE_TYPE_SPOOL       0x01    /* DMC -> MCC: spool angle (2B, x100)  */
#define SLAVE_TYPE_STATE       0x02    /* MCC -> DMC: gait state (1B)         */
#define SLAVE_TYPE_DUAL_CMD    0x03    /* MCC -> DMC: dual target (4B, 2xi16) */
#define SLAVE_TYPE_EXT_STATUS  0x05    /* DMC -> MCC: extended dual telemetry */
#define SLAVE_TYPE_CLI_TUNNEL  0x10U   /* Bidirectional ASCII GUI tunnel      */
#define SLAVE_PAYLOAD_LEN      2
#define SLAVE_FRAME_SIZE       7
#define SLAVE_MAX_PAYLOAD      116
#define SLAVE_UART_BAUD        115200
#define SLAVE_DMA_RX_BUF_SIZE  128

#define SLAVE_FRESH_MS         25      /* Max age of last valid frame (ms)    */
#define SLAVE_ANGLE_MIN        0
#define SLAVE_ANGLE_MAX        10000

typedef struct {
    int16_t  spool1_x100;
    int16_t  spool2_x100;
    int16_t  cmd1_x100;
    int16_t  cmd2_x100;
    int16_t  i1_x10;
    int16_t  i2_x10;
    uint8_t  nfault;
    uint8_t  flags;
    uint32_t last_tick;
    uint8_t  valid;
} SlaveExtStatus_t;

/* ========================================================================== */
/* GLOBAL STATE                                                               */
/* ========================================================================== */
extern volatile uint16_t g_slaveSpoolAngle_x100;
extern volatile uint8_t  g_slaveDataValid;
extern volatile uint32_t g_slaveLastValidTick;
extern volatile uint8_t  g_slaveLinkError;
extern volatile uint8_t  g_dmcStreamEnabled;
extern SlaveExtStatus_t  g_slaveExt;

typedef struct {
    uint32_t tx_frames;
    uint32_t rx_frames;
    uint32_t crc_errors;
    uint32_t bad_len_drops;
    uint32_t uart_errors;
    uint32_t last_rx_tick;
} SlaveCommStats_t;

/* ========================================================================== */
/* PUBLIC API                                                                 */
/* ========================================================================== */
void    SLAVE_Init(void);
uint8_t SLAVE_GetLinkMode(void);
void    SLAVE_GetStats(SlaveCommStats_t *out);
void    SLAVE_ResetStats(void);
uint32_t SLAVE_TunnelDrainCount(void);
void    SLAVE_RxService(void);
void    SLAVE_TunnelDrain(void);
void    SLAVE_Send(uint8_t *data, uint16_t len);
void    SLAVE_SendState(uint8_t state);
void    SLAVE_SendDualCmd(float angle1_pct, float angle2_pct);
void    SLAVE_SendTunnelCmd(const char *cmd);
void    SLAVE_BuildDmcPacket(uint8_t *buf25, uint8_t seq);
uint8_t SLAVE_GetLastSentState(void);
void    SLAVE_RxEvent(uint16_t size);

#endif /* __SLAVE_COMM_H__ */
