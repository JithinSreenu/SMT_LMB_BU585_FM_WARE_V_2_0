/******************************************************************************
 * @file    slave_comm.c
 * @author  Jithin Sreenu
 * @brief   B-U585I-IOT02A <-> DMC inter-board link (USART3 PD8/PD9 idle-DMA)
 ******************************************************************************/
#include "slave_comm.h"
#include "usart.h"
#include "crc.h"
#include <string.h>

extern void UART_SendString(const char *s);

volatile uint16_t g_slaveSpoolAngle_x100 = 0;
volatile uint8_t  g_slaveDataValid = 0;
volatile uint32_t g_slaveLastValidTick = 0;
volatile uint8_t  g_slaveLinkError = 0;
volatile uint8_t  g_dmcStreamEnabled = 0;
static   uint8_t  g_slaveLastSentState = 0xFF;

SlaveExtStatus_t  g_slaveExt = {0};
static SlaveCommStats_t s_stats = {0};

static uint8_t slave_rx_dma_buf[SLAVE_DMA_RX_BUF_SIZE];

#define SLAVE_CARRY_MAX        128U
#define SLAVE_TUNNEL_RING_SIZE 512U

static uint8_t  carry[SLAVE_CARRY_MAX];
static uint16_t carry_len = 0;

static char     s_tunnel_ring[SLAVE_TUNNEL_RING_SIZE];
static volatile uint16_t s_ring_head = 0;
static volatile uint16_t s_ring_tail = 0;

#define SLAVE_HIST_DEPTH    3
static uint16_t angle_hist[SLAVE_HIST_DEPTH];
static uint8_t  hist_count = 0;
static uint8_t  hist_index = 0;

static uint16_t slave_crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (uint8_t j = 0; j < 8; j++)
        {
            if (crc & 1U)
                crc = (crc >> 1) ^ 0xA001U;
            else
                crc >>= 1;
        }
    }
    return crc;
}

static int16_t get_i16_le(const uint8_t *b)
{
    return (int16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
}

static void put_u16_le(uint8_t *b, uint16_t v)
{
    b[0] = (uint8_t)(v & 0xFFU);
    b[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void put_i16_le(uint8_t *b, int16_t v)
{
    b[0] = (uint8_t)(v & 0xFF);
    b[1] = (uint8_t)((v >> 8) & 0xFF);
}

static uint16_t angle_median(void)
{
    if (hist_count < 2)
        return angle_hist[(hist_index + SLAVE_HIST_DEPTH - 1) % SLAVE_HIST_DEPTH];

    uint16_t a = angle_hist[0];
    uint16_t b = angle_hist[1];
    uint16_t c = angle_hist[2];

    if (hist_count == 2)
        return (uint16_t)(((uint32_t)a + b) / 2);

    if (a > b) { uint16_t t = a; a = b; b = t; }
    if (b > c) { uint16_t t = b; b = c; c = t; }
    if (a > b) { uint16_t t = a; a = b; b = t; }
    return b;
}

static void angle_push(uint16_t value)
{
    angle_hist[hist_index] = value;
    hist_index = (hist_index + 1) % SLAVE_HIST_DEPTH;
    if (hist_count < SLAVE_HIST_DEPTH)
        hist_count++;
}

static void tunnel_ring_push(const uint8_t *buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++)
    {
        uint16_t next = (uint16_t)((s_ring_head + 1U) % SLAVE_TUNNEL_RING_SIZE);
        if (next != s_ring_tail)
        {
            s_tunnel_ring[s_ring_head] = (char)buf[i];
            s_ring_head = next;
        }
    }
}

static void SLAVE_ParseFrame(const uint8_t *frame, uint16_t len)
{
    if (len < 6U || frame[0] != SLAVE_SYNC_BYTE)
        return;

    uint8_t type = frame[1];
    uint8_t plen = frame[2];
    if ((uint16_t)(3U + plen + 2U) > len)
        return;

    uint16_t crc_rx   = (uint16_t)frame[3U + plen] | ((uint16_t)frame[4U + plen] << 8);
    uint16_t crc_calc = slave_crc16(frame, (uint16_t)(3U + plen));
    if (crc_rx != crc_calc)
    {
        s_stats.crc_errors++;
        return;
    }
    s_stats.rx_frames++;
    s_stats.last_rx_tick = HAL_GetTick();

    if (type == SLAVE_TYPE_SPOOL && plen == SLAVE_PAYLOAD_LEN)
    {
        uint16_t angle = (uint16_t)frame[3] | ((uint16_t)frame[4] << 8);
        if (angle <= SLAVE_ANGLE_MAX)
        {
            angle_push(angle);
            g_slaveSpoolAngle_x100 = angle_median();
            g_slaveLastValidTick   = HAL_GetTick();
            g_slaveDataValid       = 1;
        }
    }
    else if (type == SLAVE_TYPE_EXT_STATUS && plen == 14U)
    {
        g_slaveExt.spool1_x100 = get_i16_le(&frame[3]);
        g_slaveExt.spool2_x100 = get_i16_le(&frame[5]);
        g_slaveExt.cmd1_x100   = get_i16_le(&frame[7]);
        g_slaveExt.cmd2_x100   = get_i16_le(&frame[9]);
        g_slaveExt.i1_x10      = get_i16_le(&frame[11]);
        g_slaveExt.i2_x10      = get_i16_le(&frame[13]);
        g_slaveExt.nfault      = frame[15];
        g_slaveExt.flags       = frame[16];
        g_slaveExt.last_tick   = HAL_GetTick();
        g_slaveExt.valid       = 1U;
        if (g_slaveExt.spool1_x100 >= 0 && g_slaveExt.spool1_x100 <= SLAVE_ANGLE_MAX)
        {
            g_slaveLastValidTick = g_slaveExt.last_tick;
            g_slaveDataValid     = 1U;
        }
    }
    else if (type == SLAVE_TYPE_CLI_TUNNEL && plen > 0U)
    {
        tunnel_ring_push(&frame[3], plen);
    }
}

void SLAVE_RxChunk(uint8_t *data, uint16_t size)
{
    uint16_t i = 0;

    while (i < size)
    {
        if (carry_len == 0U)
        {
            if (data[i] == SLAVE_SYNC_BYTE)
                carry[carry_len++] = data[i];
            i++;
        }
        else if (carry_len <= 2U)
        {
            carry[carry_len++] = data[i++];
            if (carry_len == 3U && carry[2] > (SLAVE_CARRY_MAX - 6U))
            {
                s_stats.bad_len_drops++;
                carry_len = 0U;
            }
        }
        else
        {
            uint16_t expected_total = (uint16_t)(3U + carry[2] + 2U);
            carry[carry_len++] = data[i++];

            if (carry_len >= expected_total)
            {
                SLAVE_ParseFrame(carry, carry_len);
                carry_len = 0U;
            }
            else if (carry_len >= SLAVE_CARRY_MAX)
            {
                carry_len = 0U;
            }
        }
    }
}

uint8_t SLAVE_GetLinkMode(void)
{
    return 0U; /* USART3 fixed on B-U585I-IOT02A */
}

void SLAVE_RxEvent(uint16_t size)
{
    SLAVE_RxChunk(slave_rx_dma_buf, size);

    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart3, slave_rx_dma_buf,
                                     SLAVE_DMA_RX_BUF_SIZE) != HAL_OK)
    {
        g_slaveLinkError = 1;
    }
}

void SLAVE_RxService(void)
{
    if (g_slaveLinkError)
    {
        s_stats.uart_errors++;
        if (HAL_UARTEx_ReceiveToIdle_DMA(&huart3, slave_rx_dma_buf,
                                         SLAVE_DMA_RX_BUF_SIZE) == HAL_OK)
        {
            g_slaveLinkError = 0;
        }
    }
}

void SLAVE_GetStats(SlaveCommStats_t *out)
{
    if (out != NULL) *out = s_stats;
}

void SLAVE_ResetStats(void)
{
    memset(&s_stats, 0, sizeof(s_stats));
}

uint32_t SLAVE_TunnelDrainCount(void)
{
    uint32_t drained = 0U;
    static char line[256];
    static uint16_t idx = 0;

    while (s_ring_tail != s_ring_head)
    {
        char c = s_tunnel_ring[s_ring_tail];
        s_ring_tail = (uint16_t)((s_ring_tail + 1U) % SLAVE_TUNNEL_RING_SIZE);
        drained++;
        if (idx < (sizeof(line) - 2U))
            line[idx++] = c;

        if (c == '\n' || idx >= (sizeof(line) - 2U))
        {
            line[idx] = '\0';
            UART_SendString(line);
            idx = 0U;
        }
    }
    return drained;
}

void SLAVE_TunnelDrain(void)
{
    (void)SLAVE_TunnelDrainCount();
}

void SLAVE_Init(void)
{
    carry_len = 0U;
    g_slaveLinkError = 0U;
    if (HAL_UARTEx_ReceiveToIdle_DMA(&huart3, slave_rx_dma_buf, SLAVE_DMA_RX_BUF_SIZE) != HAL_OK)
        g_slaveLinkError = 1U;
}

static void slave_send_bytes(const uint8_t *data, uint16_t len, uint8_t wait_if_busy)
{
    if (data == NULL || len == 0U) return;
    static uint8_t s_uart_tx[128];
    if (len > sizeof(s_uart_tx)) len = sizeof(s_uart_tx);

    uint32_t t0 = HAL_GetTick();
    while (HAL_UART_GetState(&huart3) & HAL_UART_STATE_BUSY_TX)
    {
        if (!wait_if_busy || (HAL_GetTick() - t0) > 15U) return;
    }
    memcpy(s_uart_tx, data, len);
    if (HAL_UART_Transmit_DMA(&huart3, s_uart_tx, len) == HAL_OK)
        s_stats.tx_frames++;
}

void SLAVE_Send(uint8_t *data, uint16_t len)
{
    slave_send_bytes(data, len, 0U);
}

void SLAVE_SendState(uint8_t state)
{
    uint8_t frame[6];

    frame[0] = SLAVE_SYNC_BYTE;
    frame[1] = SLAVE_TYPE_STATE;
    frame[2] = 0x01;
    frame[3] = state;

    uint16_t crc = slave_crc16(frame, 4);
    frame[4] = (uint8_t)(crc & 0xFF);
    frame[5] = (uint8_t)(crc >> 8);

    g_slaveLastSentState = state;
    slave_send_bytes(frame, sizeof(frame), 0U);
}

void SLAVE_SendDualCmd(float angle1_pct, float angle2_pct)
{
    uint8_t frame[9];
    if (angle1_pct < 0.0f) angle1_pct = 0.0f;
    if (angle1_pct > 100.0f) angle1_pct = 100.0f;
    if (angle2_pct < 0.0f) angle2_pct = 0.0f;
    if (angle2_pct > 100.0f) angle2_pct = 100.0f;

    int16_t a1 = (int16_t)(angle1_pct * 100.0f);
    int16_t a2 = (int16_t)(angle2_pct * 100.0f);

    frame[0] = SLAVE_SYNC_BYTE;
    frame[1] = SLAVE_TYPE_DUAL_CMD;
    frame[2] = 0x04;
    frame[3] = (uint8_t)(a1 & 0xFF);
    frame[4] = (uint8_t)((a1 >> 8) & 0xFF);
    frame[5] = (uint8_t)(a2 & 0xFF);
    frame[6] = (uint8_t)((a2 >> 8) & 0xFF);

    uint16_t crc = slave_crc16(frame, 7);
    frame[7] = (uint8_t)(crc & 0xFF);
    frame[8] = (uint8_t)(crc >> 8);

    slave_send_bytes(frame, sizeof(frame), 1U);
}

void SLAVE_SendTunnelCmd(const char *cmd)
{
    if (cmd == NULL) return;
    size_t clen = strlen(cmd);
    if (clen == 0U || clen > 110U) return;

    uint8_t frame[120];
    frame[0] = SLAVE_SYNC_BYTE;
    frame[1] = SLAVE_TYPE_CLI_TUNNEL;
    frame[2] = (uint8_t)clen;
    memcpy(&frame[3], cmd, clen);
    uint16_t crc = slave_crc16(frame, (uint16_t)(3U + clen));
    frame[3U + clen] = (uint8_t)(crc & 0xFFU);
    frame[4U + clen] = (uint8_t)(crc >> 8);

    slave_send_bytes(frame, (uint16_t)(5U + clen), 1U);
}

void SLAVE_BuildDmcPacket(uint8_t *buf25, uint8_t seq)
{
    memset(buf25, 0, 25U);
    uint8_t alive = (g_slaveExt.valid && (HAL_GetTick() - g_slaveExt.last_tick <= 250U)) ? 1U : 0U;
    int16_t err1 = (int16_t)(g_slaveExt.cmd1_x100 - g_slaveExt.spool1_x100);
    int16_t err2 = (int16_t)(g_slaveExt.cmd2_x100 - g_slaveExt.spool2_x100);

    buf25[0] = 0xAAU;
    buf25[1] = 0x57U;
    buf25[2] = seq;
    put_i16_le(&buf25[3],  g_slaveExt.cmd1_x100);
    put_i16_le(&buf25[5],  g_slaveExt.cmd2_x100);
    put_i16_le(&buf25[7],  g_slaveExt.spool1_x100);
    put_i16_le(&buf25[9],  g_slaveExt.spool2_x100);
    put_i16_le(&buf25[11], g_slaveExt.i1_x10);
    put_i16_le(&buf25[13], g_slaveExt.i2_x10);
    buf25[15] = g_slaveExt.nfault;
    buf25[16] = (uint8_t)((g_slaveExt.flags & 0x07U) | (alive ? 0x08U : 0x00U));
    put_i16_le(&buf25[17], err1);
    put_i16_le(&buf25[19], err2);
    buf25[21] = (g_slaveLastSentState == 0xFFU) ? 0U : g_slaveLastSentState;
    buf25[22] = 0U; /* USART3 UART link */

    uint16_t crc = slave_crc16(buf25, 23U);
    put_u16_le(&buf25[23], crc);
}

uint8_t SLAVE_GetLastSentState(void)
{
    return g_slaveLastSentState;
}
