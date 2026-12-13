/******************************************************************************
 * @file    crypto.c
 * @author  Jithin Sreenu
 ******************************************************************************/
/*
 * crypto.c — AES-256-GCM link encryption (hardware-accelerated).
 *
 * Matches Telemetry Studio SECURE block (index.html):
 *   v2 frame: AA 55 seq | CT[20] | TAG[8]   (31 B)
 *   hello:    A5 5A 10 | nonce[16]          (19 B)
 *   SK = ECB_PSK(N) || ECB_PSK(N ^ 01h)
 *   IV = nonce[0..8] || counter-BE32, AAD = AA 55 seq
 *   PT = telemetry[3..22] (20 B), tag = MSB-8 of GCM-128 tag
 *
 * Design: the AES *round function* always runs in the STM32U5 AES
 * peripheral (register level, no HAL_CRYP needed). GCM mode (CTR + GHASH)
 * is assembled in software on top of that HW block primitive — 20 bytes
 * per frame, so CPU cost is negligible and the construction stays
 * bit-exact with WebCrypto. A software AES-256 fallback is compiled in
 * and auto-selected if the HW self-test fails, so the build never bricks.
 */

#include "crypto.h"
#include "main.h"
#include "adc.h"
#include "stm32u5xx.h"
#include "stm32u5xx_hal_flash.h"
#include "stm32u5xx_hal_flash_ex.h"
#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------------ */
/* Persistent record                                                   */
/* ------------------------------------------------------------------ */

typedef struct
{
    uint32_t magic;
    uint16_t crc;        /* CRC-16/MODBUS over psk+armed */
    uint8_t  version;
    uint8_t  armed;      /* 0 = plaintext (default), 1 = v2 frames */
    uint8_t  psk[CRYPTO_PSK_LEN];
    uint8_t  reserved[14];
} CryptoFlashRecord_t;
/* 4+2+1+1+32+14 = 54 bytes -> padded to 64-byte quadword image */

static uint8_t s_flashBuf[64] __attribute__((aligned(16)));

static uint16_t crc16_modbus(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++)
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001u) : (uint16_t)(crc >> 1);
    }
    return crc;
}

/* ------------------------------------------------------------------ */
/* Runtime state                                                       */
/* ------------------------------------------------------------------ */

static uint8_t  s_armed = 0;
static uint8_t  s_psk[CRYPTO_PSK_LEN];
static uint8_t  s_hasPsk = 0;
static uint8_t  s_nonce[CRYPTO_NONCE_LEN];
static uint8_t  s_sk[32];
static uint32_t s_counter = 0;
static uint8_t  s_hwAes = 0;   /* 1 = HW block fn verified */
static uint8_t  s_hwRng = 0;   /* 1 = nonce came from HW RNG */
static uint8_t  s_ready = 0;

/* ------------------------------------------------------------------ */
/* Software AES-256, encrypt-only (fallback + reference)               */
/* FIPS-197, big-endian byte order throughout.                         */
/* ------------------------------------------------------------------ */

static const uint8_t s_sbox[256] =
{
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t s_rcon[8] = { 0x00,0x01,0x02,0x04,0x08,0x10,0x20,0x40 };

static uint8_t xtime_sw(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1Bu : 0x00u)); }

static void aes256_expand(const uint8_t *key, uint8_t *rk) /* rk[240] */
{
    memcpy(rk, key, 32);
    uint8_t tmp[4];
    for (int i = 8; i < 60; i++)
    {
        tmp[0] = rk[(i - 1) * 4 + 0];
        tmp[1] = rk[(i - 1) * 4 + 1];
        tmp[2] = rk[(i - 1) * 4 + 2];
        tmp[3] = rk[(i - 1) * 4 + 3];
        if ((i % 8) == 0)
        {
            uint8_t t = tmp[0]; tmp[0] = tmp[1]; tmp[1] = tmp[2]; tmp[2] = tmp[3]; tmp[3] = t;
            tmp[0] = s_sbox[tmp[0]]; tmp[1] = s_sbox[tmp[1]];
            tmp[2] = s_sbox[tmp[2]]; tmp[3] = s_sbox[tmp[3]];
            tmp[0] ^= s_rcon[i / 8];
        }
        else if ((i % 8) == 4)
        {
            tmp[0] = s_sbox[tmp[0]]; tmp[1] = s_sbox[tmp[1]];
            tmp[2] = s_sbox[tmp[2]]; tmp[3] = s_sbox[tmp[3]];
        }
        rk[i * 4 + 0] = (uint8_t)(rk[(i - 8) * 4 + 0] ^ tmp[0]);
        rk[i * 4 + 1] = (uint8_t)(rk[(i - 8) * 4 + 1] ^ tmp[1]);
        rk[i * 4 + 2] = (uint8_t)(rk[(i - 8) * 4 + 2] ^ tmp[2]);
        rk[i * 4 + 3] = (uint8_t)(rk[(i - 8) * 4 + 3] ^ tmp[3]);
    }
}

static void aes256_encrypt_sw(const uint8_t *key, const uint8_t *in, uint8_t *out)
{
    uint8_t rk[240];
    uint8_t st[16];
    aes256_expand(key, rk);
    memcpy(st, in, 16);
    for (int i = 0; i < 16; i++) st[i] ^= rk[i];
    for (int round = 1; round <= 14; round++)
    {
        for (int i = 0; i < 16; i++) st[i] = s_sbox[st[i]];
        /* ShiftRows */
        uint8_t t;
        t = st[1];  st[1]  = st[5];  st[5]  = st[9];  st[9]  = st[13]; st[13] = t;
        t = st[2];  st[2]  = st[10]; st[10] = t; t = st[6]; st[6] = st[14]; st[14] = t;
        t = st[15]; st[15] = st[11]; st[11] = st[7];  st[7]  = st[3];  st[3]  = t;
        if (round != 14)
        {
            for (int c = 0; c < 4; c++)
            {
                uint8_t a0 = st[4*c+0], a1 = st[4*c+1], a2 = st[4*c+2], a3 = st[4*c+3];
                uint8_t x0 = (uint8_t)(xtime_sw(a0) ^ xtime_sw(a1) ^ a1 ^ a2 ^ a3);
                uint8_t x1 = (uint8_t)(a0 ^ xtime_sw(a1) ^ xtime_sw(a2) ^ a2 ^ a3);
                uint8_t x2 = (uint8_t)(a0 ^ a1 ^ xtime_sw(a2) ^ xtime_sw(a3) ^ a3);
                uint8_t x3 = (uint8_t)(xtime_sw(a0) ^ a0 ^ a1 ^ a2 ^ xtime_sw(a3));
                st[4*c+0] = x0; st[4*c+1] = x1; st[4*c+2] = x2; st[4*c+3] = x3;
            }
        }
        for (int i = 0; i < 16; i++) st[i] ^= rk[round * 16 + i];
    }
    memcpy(out, st, 16);
    memset(rk, 0, sizeof(rk));
    memset(st, 0, sizeof(st));
}

/* ------------------------------------------------------------------ */
/* HW AES-256 ECB block (register level)                               */
/* ------------------------------------------------------------------ */

static uint32_t be32(const uint8_t *b)
{
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8)  | ((uint32_t)b[3]);
}

static void be32_put(uint8_t *b, uint32_t w)
{
    b[0] = (uint8_t)(w >> 24); b[1] = (uint8_t)(w >> 16);
    b[2] = (uint8_t)(w >> 8);  b[3] = (uint8_t)w;
}

/* order: 0 = BE words straight, 1 = LE words (self-test picks) */
static int hw_ecb256_once(const uint8_t *key, const uint8_t *in, uint8_t *out, int order)
{
    uint32_t to = 1000000u;

    RCC->AHB2ENR1 |= RCC_AHB2ENR1_AESEN;
    (void)RCC->AHB2ENR1;

    AES->CR &= ~AES_CR_EN;
    to = 100000u;
    while ((AES->CR & AES_CR_EN) && to--) { __NOP(); }
    AES->ICR = AES_ICR_CCF | AES_ICR_RWEIF | AES_ICR_KEIF | AES_ICR_RNGEIF;

    /* MODE=encrypt(00) CHMOD=ECB(000) DATATYPE=none(00) KEYSIZE=256 KMOD=normal */
    AES->CR = AES_CR_KEYSIZE;

    /* Load 256-bit key. KEYR4..7 = bits[255..128], KEYR0..3 = bits[127..0]. */
    for (int i = 0; i < 8; i++)
    {
        uint32_t w = (order == 0) ? be32(&key[i * 4])
                                  : ((uint32_t)key[i*4] | ((uint32_t)key[i*4+1] << 8) |
                                     ((uint32_t)key[i*4+2] << 16) | ((uint32_t)key[i*4+3] << 24));
        switch (i)
        {
            case 0: AES->KEYR0 = w; break;
            case 1: AES->KEYR1 = w; break;
            case 2: AES->KEYR2 = w; break;
            case 3: AES->KEYR3 = w; break;
            case 4: AES->KEYR4 = w; break;
            case 5: AES->KEYR5 = w; break;
            case 6: AES->KEYR6 = w; break;
            default: AES->KEYR7 = w; break;
        }
    }

    AES->CR |= AES_CR_EN;

    for (int i = 0; i < 4; i++)
    {
        uint32_t w = (order == 0) ? be32(&in[i * 4])
                                  : ((uint32_t)in[i*4] | ((uint32_t)in[i*4+1] << 8) |
                                     ((uint32_t)in[i*4+2] << 16) | ((uint32_t)in[i*4+3] << 24));
        AES->DINR = w;
    }

    to = 100000u;
    while (!((AES->SR & AES_SR_CCF) || (AES->ISR & AES_ISR_CCF)))
    {
        if (--to == 0u)
        {
            AES->CR &= ~AES_CR_EN;
            return 0;
        }
    }
    if (AES->SR & (AES_SR_RDERR | AES_SR_WRERR)) { AES->CR &= ~AES_CR_EN; return 0; }

    for (int i = 0; i < 4; i++)
    {
        uint32_t w = AES->DOUTR;
        if (order == 0) be32_put(&out[i * 4], w);
        else { out[i*4] = (uint8_t)w; out[i*4+1] = (uint8_t)(w >> 8);
               out[i*4+2] = (uint8_t)(w >> 16); out[i*4+3] = (uint8_t)(w >> 24); }
    }

    AES->ICR = AES_ICR_CCF;
    AES->CR &= ~AES_CR_EN;
    return 1;
}

static int s_hwOrder = 0;

static int sw_selftest(void)
{
    /* OpenSSL-verified AES-256-ECB vectors (BE byte order). */
    static const uint8_t k0[32] = {0};
    static const uint8_t p0[16] = {0};
    static const uint8_t c0[16] =
        {0xdc,0x95,0xc0,0x78,0xa2,0x40,0x89,0x89,0xad,0x48,0xa2,0x14,0x92,0x84,0x20,0x87};
    static const uint8_t k1[32] =
        {0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,
         0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f};
    static const uint8_t p1[16] =
        {0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    static const uint8_t c1[16] =
        {0x8e,0xa2,0xb7,0xca,0x51,0x67,0x45,0xbf,0xea,0xfc,0x49,0x90,0x4b,0x49,0x60,0x89};
    uint8_t out[16];
    aes256_encrypt_sw(k0, p0, out);
    if (memcmp(out, c0, 16) != 0) return 0;
    aes256_encrypt_sw(k1, p1, out);
    if (memcmp(out, c1, 16) != 0) return 0;
    memset(out, 0, sizeof(out));
    return 1;
}

static int hw_selftest(void)
{
    /* Same vectors through the HW peripheral; picks the working word order. */
    static const uint8_t k0[32] = {0};
    static const uint8_t p0[16] = {0};
    static const uint8_t c0[16] =
        {0xdc,0x95,0xc0,0x78,0xa2,0x40,0x89,0x89,0xad,0x48,0xa2,0x14,0x92,0x84,0x20,0x87};
    static const uint8_t k1[32] =
        {0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f,
         0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f};
    static const uint8_t p1[16] =
        {0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    static const uint8_t c1[16] =
        {0x8e,0xa2,0xb7,0xca,0x51,0x67,0x45,0xbf,0xea,0xfc,0x49,0x90,0x4b,0x49,0x60,0x89};
    uint8_t out[16];
    for (int order = 0; order < 2; order++)
    {
        if (!hw_ecb256_once(k0, p0, out, order)) continue;
        if (memcmp(out, c0, 16) != 0) continue;
        if (!hw_ecb256_once(k1, p1, out, order)) continue;
        if (memcmp(out, c1, 16) != 0) continue;
        s_hwOrder = order;
        memset(out, 0, sizeof(out));
        return 1;
    }
    memset(out, 0, sizeof(out));
    return 0;
}

static void block_encrypt(const uint8_t *key, const uint8_t *in, uint8_t *out)
{
    if (s_hwAes)
    {
        if (hw_ecb256_once(key, in, out, s_hwOrder))
            return;
        /* HW hiccup mid-run: fall through to SW for this block only */
    }
    aes256_encrypt_sw(key, in, out);
}

/* ------------------------------------------------------------------ */
/* GCM (CTR + GHASH) on top of the block function                      */
/* ------------------------------------------------------------------ */

static void inc32_be(uint8_t *b) /* increment low 32 bits, big-endian */
{
    uint32_t v = ((uint32_t)b[12] << 24) | ((uint32_t)b[13] << 16) |
                 ((uint32_t)b[14] << 8)  | ((uint32_t)b[15]);
    v++;
    b[12] = (uint8_t)(v >> 24); b[13] = (uint8_t)(v >> 16);
    b[14] = (uint8_t)(v >> 8);  b[15] = (uint8_t)v;
}

/* GF(2^128) multiply, big-endian (NIST SP800-38D). */
static void gfmul(const uint8_t *x, const uint8_t *y, uint8_t *z)
{
    uint8_t v[16], zz[16];
    memcpy(v, y, 16);
    memset(zz, 0, 16);
    for (int i = 0; i < 128; i++)
    {
        int bit = (x[i / 8] >> (7 - (i % 8))) & 1;
        if (bit)
            for (int j = 0; j < 16; j++) zz[j] ^= v[j];
        int lsb = v[15] & 1;
        for (int j = 15; j > 0; j--) v[j] = (uint8_t)((v[j] >> 1) | ((v[j-1] & 1) << 7));
        v[0] >>= 1;
        if (lsb) v[0] ^= 0xE1;
    }
    memcpy(z, zz, 16);
}

static void ghash(const uint8_t *h, const uint8_t *aad, uint16_t aad_len,
                  const uint8_t *ct, uint16_t ct_len, uint8_t *out16)
{
    uint8_t x[16], blk[16];
    memset(x, 0, 16);

    uint16_t off = 0;
    while (off < aad_len)
    {
        uint16_t n = (uint16_t)((aad_len - off > 16) ? 16 : (aad_len - off));
        memset(blk, 0, 16);
        memcpy(blk, &aad[off], n);
        for (int i = 0; i < 16; i++) x[i] ^= blk[i];
        gfmul(x, h, x);
        off += n;
    }
    off = 0;
    while (off < ct_len)
    {
        uint16_t n = (uint16_t)((ct_len - off > 16) ? 16 : (ct_len - off));
        memset(blk, 0, 16);
        memcpy(blk, &ct[off], n);
        for (int i = 0; i < 16; i++) x[i] ^= blk[i];
        gfmul(x, h, x);
        off += n;
    }
    memset(blk, 0, 16);
    uint32_t aadb = (uint32_t)aad_len * 8u, ctb = (uint32_t)ct_len * 8u;
    /* lengths are tiny (<2^32) so high words are zero */
    blk[4] = (uint8_t)(aadb >> 24); blk[5] = (uint8_t)(aadb >> 16);
    blk[6] = (uint8_t)(aadb >> 8);  blk[7] = (uint8_t)aadb;
    blk[12] = (uint8_t)(ctb >> 24); blk[13] = (uint8_t)(ctb >> 16);
    blk[14] = (uint8_t)(ctb >> 8);  blk[15] = (uint8_t)ctb;
    for (int i = 0; i < 16; i++) x[i] ^= blk[i];
    gfmul(x, h, x);
    memcpy(out16, x, 16);
}

/* ------------------------------------------------------------------ */
/* RNG: HW first, UID/tick fallback                                    */
/* ------------------------------------------------------------------ */

static void rng_hw_enable(void)
{
    RCC->CR |= RCC_CR_HSI48ON;
    uint32_t to = 200000u;
    while (!(RCC->CR & RCC_CR_HSI48RDY) && to--) { __NOP(); }

    RCC->AHB2ENR1 |= RCC_AHB2ENR1_RNGEN;
    (void)RCC->AHB2ENR1;

    RNG->CR |= RNG_CR_RNGEN;
}

static int rng_hw_word(uint32_t *w)
{
    uint32_t to = 200000u;
    while (!(RNG->SR & RNG_SR_DRDY))
    {
        if (RNG->SR & (RNG_SR_SEIS | RNG_SR_CEIS))
        {
            RNG->SR &= ~(RNG_SR_SEIS | RNG_SR_CEIS);
            return 0;
        }
        if (--to == 0u) return 0;
    }
    if (RNG->SR & (RNG_SR_SECS | RNG_SR_CECS)) return 0;
    *w = RNG->DR;
    return 1;
}

static void make_nonce(void)
{
    uint8_t ok = 1;
    rng_hw_enable();
    for (int i = 0; i < 4; i++)
    {
        uint32_t w;
        if (!rng_hw_word(&w)) { ok = 0; break; }
        s_nonce[i*4+0] = (uint8_t)(w >> 24); s_nonce[i*4+1] = (uint8_t)(w >> 16);
        s_nonce[i*4+2] = (uint8_t)(w >> 8);  s_nonce[i*4+3] = (uint8_t)w;
    }
    s_hwRng = ok;
    if (ok) return;

    /* Fallback: UID + tick + ADC DR xorshift (unique per boot, weaker). */
    const uint32_t *uid = (const uint32_t *)UID_BASE;
    uint32_t s = uid[0] ^ uid[1] ^ uid[2] ^ (uint32_t)HAL_GetTick() ^ (uint32_t)(ADC1->DR);
    if (s == 0u) s = 0x9E3779B9u;
    for (int i = 0; i < 16; i++)
    {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        s += uid[i % 3] + (uint32_t)(i * 0x85EBCA6Bu);
        s_nonce[i] = (uint8_t)(s >> ((i % 4) * 8));
    }
}

/* ------------------------------------------------------------------ */
/* Session key                                                         */
/* ------------------------------------------------------------------ */

static void derive_sk(void)
{
    uint8_t n2[16];
    if (!s_hasPsk) { memset(s_sk, 0, sizeof(s_sk)); return; }
    memcpy(n2, s_nonce, 16);
    n2[15] ^= 0x01;
    block_encrypt(s_psk, s_nonce, s_sk);
    block_encrypt(s_psk, n2, s_sk + 16);
    memset(n2, 0, sizeof(n2));
}

/* ------------------------------------------------------------------ */
/* Flash                                                               */
/* ------------------------------------------------------------------ */

static uint8_t flash_save(void)
{
    const CryptoFlashRecord_t *stored = (const CryptoFlashRecord_t *)CRYPTO_FLASH_ADDR;
    CryptoFlashRecord_t rec;
    uint8_t hdr[CRYPTO_PSK_LEN + 1];
    memset(&rec, 0, sizeof(rec));
    rec.magic   = CRYPTO_FLASH_MAGIC;
    rec.version = CRYPTO_FLASH_VERSION;
    rec.armed   = s_armed;
    memcpy(rec.psk, s_psk, sizeof(rec.psk));
    memcpy(hdr, rec.psk, sizeof(rec.psk));
    hdr[sizeof(rec.psk)] = rec.armed;
    rec.crc = crc16_modbus(hdr, sizeof(hdr));

    if (stored->magic == rec.magic && stored->version == rec.version &&
        stored->armed == rec.armed && memcmp(stored->psk, rec.psk, sizeof(rec.psk)) == 0 &&
        stored->crc == rec.crc)
        return 1;

    memset(s_flashBuf, 0xFF, sizeof(s_flashBuf));
    memcpy(s_flashBuf, &rec, sizeof(rec));

    HAL_FLASH_Unlock();
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t pageError = 0;
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks     = CRYPTO_FLASH_BANK;
    erase.Page      = CRYPTO_FLASH_PAGE;
    erase.NbPages   = 1;
    HAL_StatusTypeDef st = HAL_FLASHEx_Erase(&erase, &pageError);
    if (st == HAL_OK)
    {
        for (uint32_t off = 0; off < sizeof(s_flashBuf); off += 16)
        {
            st = HAL_FLASH_Program(FLASH_TYPEPROGRAM_QUADWORD,
                                   CRYPTO_FLASH_ADDR + off,
                                   (uint32_t)&s_flashBuf[off]);
            if (st != HAL_OK) break;
        }
    }
    HAL_FLASH_Lock();
    return (st == HAL_OK);
}

static void flash_load(void)
{
    const CryptoFlashRecord_t *rec = (const CryptoFlashRecord_t *)CRYPTO_FLASH_ADDR;
    uint8_t hdr[CRYPTO_PSK_LEN + 1];
    if (rec->magic != CRYPTO_FLASH_MAGIC || rec->version != CRYPTO_FLASH_VERSION)
        return;
    memcpy(hdr, rec->psk, sizeof(rec->psk));
    hdr[sizeof(rec->psk)] = rec->armed;
    if (rec->crc != crc16_modbus(hdr, sizeof(hdr)))
        return;
    if (rec->armed > 1) return;
    s_armed = rec->armed;
    /* all-zero PSK = "no key yet" */
    uint8_t nz = 0;
    for (int i = 0; i < 32; i++) nz |= rec->psk[i];
    if (nz)
    {
        memcpy(s_psk, rec->psk, sizeof(s_psk));
        s_hasPsk = 1;
    }
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

void CRYPTO_Init(void)
{
    flash_load();
    if (!sw_selftest())
    {
        /* SW reference broken (should never happen) — fail safe to plaintext. */
        s_hwAes = 0;
        s_armed = 0;
    }
    else
    {
        s_hwAes = (uint8_t)hw_selftest();
    }
    make_nonce();
    s_counter = 0;
    derive_sk();
    s_ready = 1;
}

uint8_t CRYPTO_IsArmed(void) { return (uint8_t)(s_ready && s_armed && s_hasPsk); }
uint8_t CRYPTO_UseHw(void)   { return s_hwAes; }
uint8_t CRYPTO_RngIsHw(void) { return s_hwRng; }
uint32_t CRYPTO_GetCounter(void) { return s_counter; }
const uint8_t *CRYPTO_GetNonce(void) { return s_nonce; }

uint8_t CRYPTO_BuildHello(uint8_t *out19)
{
    out19[0] = CRYPTO_HELLO_0;
    out19[1] = CRYPTO_HELLO_1;
    out19[2] = CRYPTO_HELLO_2;
    memcpy(&out19[3], s_nonce, CRYPTO_NONCE_LEN);
    return CRYPTO_HELLO_LEN;
}

uint8_t CRYPTO_EncryptFrame(const uint8_t *plain25, uint8_t *out31)
{
    uint8_t pt[CRYPTO_PLAIN_LEN];
    uint8_t aad[3];
    uint8_t iv[12];
    uint8_t j0[16], ctr[16], stream[16];
    uint8_t h[16], zero[16], s[16], t[16];
    uint8_t ct[CRYPTO_PLAIN_LEN];

    memcpy(pt, &plain25[3], CRYPTO_PLAIN_LEN);
    aad[0] = plain25[0]; aad[1] = plain25[1]; aad[2] = plain25[2];

    /* IV must be unique per frame: nonce[0..8] || counter-BE32.
       Counter advances ONLY here (one call = one transmitted frame). */
    uint32_t c = s_counter++;
    memcpy(iv, s_nonce, 8);
    iv[8] = (uint8_t)(c >> 24); iv[9] = (uint8_t)(c >> 16);
    iv[10] = (uint8_t)(c >> 8); iv[11] = (uint8_t)c;

    memcpy(j0, iv, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;

    memset(zero, 0, 16);
    block_encrypt(s_sk, zero, h);

    /* CTR encrypt: 20 bytes = 2 blocks */
    memcpy(ctr, j0, 16);
    inc32_be(ctr);
    block_encrypt(s_sk, ctr, stream);
    for (int i = 0; i < 16; i++) ct[i] = (uint8_t)(pt[i] ^ stream[i]);
    inc32_be(ctr);
    block_encrypt(s_sk, ctr, stream);
    for (int i = 16; i < 20; i++) ct[i] = (uint8_t)(pt[i] ^ stream[i - 16]);

    ghash(h, aad, 3, ct, CRYPTO_PLAIN_LEN, s);
    block_encrypt(s_sk, j0, t);
    for (int i = 0; i < 16; i++) t[i] ^= s[i];

    out31[0] = plain25[0]; out31[1] = plain25[1]; out31[2] = plain25[2];
    memcpy(&out31[3], ct, CRYPTO_PLAIN_LEN);
    memcpy(&out31[23], t, CRYPTO_TAG_LEN); /* MSB-8 */

    memset(pt, 0, sizeof(pt)); memset(stream, 0, sizeof(stream));
    memset(h, 0, sizeof(h));   memset(s, 0, sizeof(s)); memset(t, 0, sizeof(t));
    return CRYPTO_FRAME_LEN;
}

uint8_t CRYPTO_SetArmed(uint8_t armed)
{
    s_armed = armed ? 1u : 0u;
    return flash_save();
}

uint8_t CRYPTO_SetPsk(const uint8_t *psk32)
{
    memcpy(s_psk, psk32, CRYPTO_PSK_LEN);
    s_hasPsk = 1;
    derive_sk(); /* new SK immediately; takes effect after reboot's fresh nonce too */
    return flash_save();
}

int CRYPTO_ParseHex64(const char *s, uint8_t *out32)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n-1] == '\r' || s[n-1] == '\n' || s[n-1] == ' ' || s[n-1] == '\t')) n--;
    if (n != 64) return 0;
    for (int i = 0; i < 32; i++)
    {
        char hi = s[2*i], lo = s[2*i+1];
        int h, l;
        if (hi >= '0' && hi <= '9') h = hi - '0';
        else if (hi >= 'a' && hi <= 'f') h = hi - 'a' + 10;
        else if (hi >= 'A' && hi <= 'F') h = hi - 'A' + 10;
        else return 0;
        if (lo >= '0' && lo <= '9') l = lo - '0';
        else if (lo >= 'a' && lo <= 'f') l = lo - 'a' + 10;
        else if (lo >= 'A' && lo <= 'F') l = lo - 'A' + 10;
        else return 0;
        out32[i] = (uint8_t)((h << 4) | l);
    }
    return 1;
}

void CRYPTO_PrintStatus(void)
{
    char line[96];
    UART_SendString("=== Crypto ===\r\n");
    sprintf(line, "Armed   : %s\r\n", CRYPTO_IsArmed() ? "ON (v2 31B)" : "OFF (v1 25B plaintext)");
    UART_SendString(line);
    sprintf(line, "Key     : %s\r\n", s_hasPsk ? "set" : "NOT SET (use: set key <64hex>)");
    UART_SendString(line);
    sprintf(line, "AES     : %s\r\n", s_hwAes ? "HW peripheral" : "SW fallback");
    UART_SendString(line);
    sprintf(line, "RNG     : %s\r\n", s_hwRng ? "HW TRNG" : "UID/tick fallback");
    UART_SendString(line);
    sprintf(line, "Counter : %lu\r\n", (unsigned long)s_counter);
    UART_SendString(line);
    sprintf(line, "Nonce   : %02X%02X%02X%02X...%02X%02X%02X%02X\r\n",
            s_nonce[0], s_nonce[1], s_nonce[2], s_nonce[3],
            s_nonce[12], s_nonce[13], s_nonce[14], s_nonce[15]);
    UART_SendString(line);
}
