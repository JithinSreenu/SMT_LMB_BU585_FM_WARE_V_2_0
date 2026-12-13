/******************************************************************************
 * @file    crypto.h
 * @author  Jithin Sreenu
 ******************************************************************************/
#ifndef __CRYPTO_H__
#define __CRYPTO_H__

#include <stdint.h>

/*
 * Link encryption â€” AES-256-GCM, mirrors Telemetry Studio SECURE block.
 *
 *   v2 frame: AA 55 seq | CT[20] | TAG[8]      (31 bytes)
 *   hello:    A5 5A 10 | nonce[16]             (19 bytes)
 *   SK = AES256-ECB(PSK, N) || AES256-ECB(PSK, N ^ 01h)
 *   IV = nonce[0..8] || counter-BE32, AAD = AA 55 seq
 *   plaintext = telemetry bytes 3..22 (20 bytes)
 *   tag = MSB-8 of the 16-byte GCM tag (matches WebCrypto tagLength:64)
 *
 * AES block function runs on the STM32U5 AES peripheral (register level,
 * no HAL_CRYP dependency â€” Drivers/ only ships a subset of HAL). A tiny
 * software AES-256 fallback is compiled in and auto-selected if the HW
 * self-test fails, so the build always boots and stays app-compatible.
 */

#define CRYPTO_FRAME_LEN        31u
#define CRYPTO_PLAIN_LEN        20u   /* telemetry[3..22] */
#define CRYPTO_TAG_LEN          8u
#define CRYPTO_NONCE_LEN        16u
#define CRYPTO_HELLO_LEN        19u
#define CRYPTO_PSK_LEN          32u

#define CRYPTO_HELLO_0          0xA5u
#define CRYPTO_HELLO_1          0x5Au
#define CRYPTO_HELLO_2          0x10u

/* Flash record (own 8 KB page, must NOT share COEFF page 127) */
#define CRYPTO_FLASH_MAGIC      0x43525950UL  /* "CRYP" */
#define CRYPTO_FLASH_ADDR       0x081FC000UL  /* bank 2, page 126, 8 KB */
#define CRYPTO_FLASH_PAGE       126U
#define CRYPTO_FLASH_BANK       0x00000002U   /* FLASH_BANK_2 */
#define CRYPTO_FLASH_VERSION    1U

void     CRYPTO_Init(void);              /* RNG+AES clocks, nonce, SK derive */
uint8_t  CRYPTO_IsArmed(void);           /* 1 = send v2 frames */
uint8_t  CRYPTO_UseHw(void);             /* 1 = HW AES, 0 = SW fallback */
uint8_t  CRYPTO_RngIsHw(void);           /* 1 = HW RNG nonce */
uint32_t CRYPTO_GetCounter(void);
const uint8_t *CRYPTO_GetNonce(void);

/* Build a 31-byte v2 frame from a 25-byte plaintext frame. Returns 31. */
uint8_t  CRYPTO_EncryptFrame(const uint8_t *plain25, uint8_t *out31);

/* Build the 19-byte hello (A5 5A 10 + nonce). Returns 19. */
uint8_t  CRYPTO_BuildHello(uint8_t *out19);

/* CLI helpers */
uint8_t  CRYPTO_SetArmed(uint8_t armed); /* persists armed flag to flash */
uint8_t  CRYPTO_SetPsk(const uint8_t *psk32); /* persists PSK, re-derives SK */
void     CRYPTO_PrintStatus(void);
int      CRYPTO_ParseHex64(const char *s, uint8_t *out32); /* 1 = ok */

#endif
