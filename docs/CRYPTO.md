# CRYPTO — AES-256-GCM Link Encryption (detailed specification)

> **Author:** Jithin Sreenu

Opt-in encrypted telemetry for the prosthetic-knee firmware + Telemetry
Studio. Default is **plaintext** (the §2 frame in `PROTOCOL.md`); nothing
changes on the bench until `crypto on` + a PSK are set.

Implementation: `Core/Inc/crypto.h`, `Core/Src/crypto.c`, wired into
`main.c` (init + CLI) and `app_freertos.c` (`DemoStreamCallback`).
App decrypt side: `src/index.html` `SECURE` block (already shipped).
Test plan: `docs/CRYPTO_TESTING.md`.

---

## 1. Threat model — what this protects and what it does not

| Protected | Not protected |
|---|---|
| Passive sniffing of the telemetry stream (BLE air, shared USB tap): force / moment / knee / valve / battery / state / fault | Active attackers (injection, replay beyond the freshness window, MITM on first connect) |
| Casual disclosure of gait data in field demos | Key extraction from a captured board (PSK lives in internal flash, §4) |
| Accidental cross-talk between two rigs on the same bench | Firmware authenticity (no secure boot), CLI/threshold/coeff packets (intentionally plaintext, §8) |

This is **engineering-grade confidentiality**, not a medical-device
security claim. See §10 for hardening steps before any clinical use.

---

## 2. Wire protocol

### 2.1 Encrypted telemetry frame — v2, 31 bytes @ 100 Hz

```
Byte: 0     1     2     3-22                      23-30
     ┌─────┬─────┬─────┬─────────────────────────┬──────────────┐
     │0xAA │0x55 │ seq │ CT[20] (AES-256-GCM)     │ TAG[8]       │
     └─────┴─────┴─────┴─────────────────────────┴──────────────┘
```

| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0–1 | 2 | Sync | `AA 55` (same as plaintext, so the app framer finds v2 frames) |
| 2 | 1 | seq | Low byte of the 32-bit frame counter; also the GCM AAD (§3) |
| 3–22 | 20 | CT | `plaintext = §2-PROTOCOL bytes 3–22` (force…reserved) encrypted |
| 23–30 | 8 | TAG | **MSB 8 bytes** of the 16-byte GCM tag (matches app `tagLength: 64`) |

The 25-byte plaintext CRC bytes (offsets 23–24) are **not** transmitted
in v2 mode — integrity comes from the GCM tag. The app zeroes them after
decrypt (`plain25[23..24] = 0`).

### 2.2 Session hello — 19 bytes, board → PC

```
A5 5A 10 | nonce[16]                  (19 bytes total)
```

* Sent on demand via CLI `crypto hello` (and requested by the app's
  `Set+Request` / auto-hello after connect when a PSK is stored).
* The app scans for it **before** framing (`scanHello`), so it can arrive
  interleaved with telemetry without breaking the parser.
* Same `nonce` for the whole boot (fresh random per boot, §5). Re-requests
  in one session return the same nonce and are harmless.

### 2.3 Coexistence with plaintext

* Disarmed board → 25-byte plaintext frames only (§2-PROTOCOL).
* Armed board → 31-byte v2 frames only.
* Armed app (`sessionReady`) tries v2 first, falls back to a v1 CRC check
  per frame (`enqueueV2`), so a mixed capture still parses. After 5
  consecutive plaintext frames the app drops the session and badges
  `Plaintext` again (`notePlainWhileArmed`).

---

## 3. Cryptographic construction (exact, both ends must match)

All multi-byte integers big-endian unless noted. Byte index 0 = most
significant / first transmitted.

### 3.1 Pre-shared key and session key

* `PSK`: 32 bytes, provisioned via `set key <64hex>` (§4).
* `N`: 16-byte boot nonce (§5).
* `N2 = N` with last byte XOR `0x01`.
* `SK = AES256-ECB(PSK, N) || AES256-ECB(PSK, N2)` (32 bytes).

The app derives the identical value with two single-block
`AES-CBC-zero-IV` encrypts (= raw ECB) in `deriveSessionKey`.

### 3.2 Per-frame encryption

```
counter  : uint32, starts 0 at boot, +1 per transmitted v2 frame, never reused
seq      : counter & 0xFF                       (frame byte 2, AAD)
IV  (12) : nonce[0..8] || counter-BE32
AAD (3)  : AA 55 seq
PT  (20) : plaintext frame bytes 3..22
J0  (16) : IV || 0x00000001
H  (16)  : AES256(SK, 0^128)
CTR blocks: C0 = inc32(J0), C1 = inc32(C0)      (inc32 = big-endian +1 on low word)
CT[i]    : PT[i] XOR AES256(SK, C_{i/16})[i%16] (20 bytes = 2 blocks, second partial)
S  (16)  : GHASH(H, AAD, CT)                    (NIST SP800-38D, §3.3)
T  (16)  : AES256(SK, J0) XOR S
TAG (8)  : T[0..8]                              (most-significant bytes)
```

`inc32` increments only the low 32-bit word, big-endian — standard GCM.
Counter overflow (2³² frames ≈ 497 days @ 100 Hz) is a non-event: reboot
re-nonces first.

### 3.3 GHASH reference

`GHASH(H, AAD, CT)`: `X = 0`; for each 16-byte big-endian block of
`AAD‖pad16 ‖ CT‖pad16` (zero-padded): `X = (X ⊕ block) • H` in GF(2¹²⁸)
with reducing polynomial `x¹²⁸ + x⁷ + x² + x + 1` (`R = 0xE1‖0¹²⁰`);
then `X = (X ⊕ lenblock) • H` where
`lenblock = bitlen(AAD)₆₄ ‖ bitlen(CT)₆₄`. Firmware `gfmul`/`ghash`
implement exactly this, MSB-first.

### 3.4 Why seq/counter sync matters

The app reconstructs the full counter from the seq byte
(`unwrapCounter`: smallest counter `> last` with matching low byte) and
then derives the IV. Firmware therefore forces
`g_sequence = counter & 0xFF` **before** building the plaintext frame, so
AAD-seq and IV-counter always agree. A dropped frame (UART `BUSY`) still
consumes its counter value — the app sees a seq gap, advances its clock,
and decrypts the next frame normally. Reusing an IV is catastrophic in
GCM; consuming-then-dropping is the safe direction.

---

## 4. Key management

### 4.1 Provisioning

```
set key <64 hex chars>     (USB console; trailing CR/LF tolerated)
crypto on                  (arm; persists)
<reboot>                   (fresh nonce + session key)
app: paste same 64hex → Set + Request
```

* `set key` stores the PSK, re-derives the session key immediately, and
  persists to flash. It prints no key material back.
* Arming without a PSK is allowed but inert: `crypto on` then reports
  `armed but NO PSK SET`, and `CRYPTO_IsArmed()` stays false so traffic
  remains plaintext until a key exists.
* Reboot is required after (re)keying so the nonce — and therefore the
  session key — is fresh. The app must `Set+Request` again (it auto-tries
  on connect when a PSK is stored).

### 4.2 Flash layout

Own 8 KB page — **bank 2, page 126, `0x081FC000`** — never shared with the
coefficient record (bank 2, page 127, `0x081FE000`).

```
magic u32 = "CRYP" (0x43525950) | crc16 u16 (MODBUS over psk+armed)
version u8 = 1 | armed u8 | psk[32] | reserved[14]   (54 B → 64 B quadword image)
```

Writes skip erase/program when the stored record is identical (flash
wear). Corrupt magic/version/CRC → boot as disarmed with no key.

### 4.3 Erasure

There is no `forget key` command yet: to rotate, `set key <new>`; to fully
remove, reflash the page (or a full chip erase). See §10 for production
requirements (lock pages, zeroize RAM — `block_encrypt` temporaries and
`set key` buffers are already wiped with `memset`).

---

## 5. Randomness (nonce)

1. **HW TRNG first**: enables `HSI48` → `RNG` clock → `RNG_CR_RNGEN`,
   reads 4 words with bounded waits, aborts on `SEIS/CEIS/SECS/CECS`.
2. **Fallback**: `UID(0x0BFA0700) ⊕ tick ⊕ ADC DR` through xorshift —
   unique per boot on distinct boards, but **not** cryptographic strength.

`crypto status` reports which source was used (`RNG: HW TRNG` vs
`UID/tick fallback`). Field use with the fallback is discouraged; fix the
`HSI48`/RNG clock instead (see §7).

---

## 6. Firmware implementation

### 6.1 AES block function (the only HW/SW decision point)

* **Primary — U5 AES peripheral, register level** (`hw_ecb256_once`):
  `RCC->AHB2ENR1.AESEN`, `MODE=encrypt`, `CHMOD=ECB`, `KEYSIZE=256`,
  normal key from `KEYR0..7`, polled `CCF` with bounded timeout, errors
  via `RDERR/WRERR`, flags cleared in `ICR`. No `HAL_CRYP` dependency
  (the vendored HAL subset does not ship it).
* **Word order**: big-endian words straight (`order 0`) vs byte-swapped
  (`order 1`); `hw_selftest` tries both against two OpenSSL-verified
  AES-256-ECB vectors and latches the winner:

| # | Key | Plaintext | Ciphertext |
|---|---|---|---|
| V0 | `00×32` | `00×16` | `dc95c078 a2408989 ad48a214 92842087` |
| V1 | `000102…1e1f` | `001122…eeff` | `8ea2b7ca 516745bf eafc4990 4b496089` |

* **Fallback — software AES-256 encrypt-only** (FIPS-197, same byte
  order): `sw_selftest` runs the same vectors at every boot. HW fail →
  SW transparently (`CRYPTO_UseHw()==0`, still app-compatible). SW fail
  (should never happen) → fail safe to **plaintext** (`s_armed = 0` RAM-only).

GCM (`inc32_be`, `gfmul`, `ghash`, `CRYPTO_EncryptFrame`) sits on top of
`block_encrypt` and is therefore identical in both paths. It was
cross-checked against pycryptodome `AES.MODE_GCM` on 20 random
key/nonce/counter/AAD/plaintext cases — full 16-byte tags **and**
`mac_len=8` truncation both match, confirming the MSB-8 rule (§2.1).

### 6.2 Transmit path (`app_freertos.c`)

```
THR_CheckTelemetry()
if (CRYPTO_IsArmed()) { g_sequence = counter&0xFF; BuildPacket(); EncryptFrame(); SendDMA(31B) }
else                  { BuildPacket(); SendDMA(25B) }
```

Static 31-byte scratch buffer; no heap; ~6 AES blocks/frame (KDF cached).
`crypto.c` never blocks: all peripheral waits are counter-bounded, so a
stuck AES/RNG degrades to fallback/plaintext rather than hanging the
100 Hz tick.

### 6.3 CLI (`main.c`)

| Command | Effect |
|---|---|
| `crypto status` | armed/key/AES-source/RNG-source/counter/nonce-prefix (key never printed) |
| `crypto on` / `crypto off` | persist armed flag (page 126) |
| `crypto hello` | transmit the 19-byte hello immediately (`HAL_BUSY` → `TX busy`) |
| `set key <64hex>` | validate → store → re-derive SK → `reboot` reminder |
| `help` / banner | list the above |

---

## 7. Clocks / CubeMX (optional, recommended)

`crypto.c` enables what it needs at runtime, so **no `.ioc` change is
required** to run. For a clean CubeMX tree, enable:

* `AES → Activated` (256-bit, GCM-capable)
* `RNG → Activated`, RNG clock `HSI48 @ 48 MHz` (`RCC_CR_HSI48ON` + ready
  wait — RNG is dead without it)
* Regenerate, then restore the hand-kept `adc.c`/`usart.c` (project golden
  rule — regeneration overwrites the register-level ADC init and DMA MSP).

---

## 8. What stays plaintext (deliberate)

Threshold (`A5 31`) and coefficient (`A5 32`) packets, all CLI text, and
the slave link (`USART3`) are unchanged plaintext. Rationale: the app
sends thresholds/coeffs as plaintext binary today; encrypting them is a
protocol change on both ends with no prototype benefit. Revisit with §10.

---

## 9. Bench bring-up and troubleshooting

Bring-up (5 min):

1. Flash, connect 115200, `crypto status` → expect `OFF`, `Key: NOT SET`,
   `AES: HW peripheral` (or `SW fallback` — still fine, report it).
2. `set key <64hex>` → `crypto on` → reboot → `crypto status` →
   `Armed: ON (v2 31B)`, counter advancing once streaming.
3. App: paste same PSK → `Set + Request` → badge `Encrypted`, rate
   ≈ 100 Hz, Frame Inspector shows 31 B frames.
4. `crypto hello` re-syncs after any `GCM tag mismatch` storm.

| Symptom | Cause → fix |
|---|---|
| App `GCM tag mismatch` every frame | Wrong PSK, or stale session after reboot → re-`Set+Request`; `crypto hello` |
| Badge flaps Encrypted↔Plaintext | Board disarmed / no key (`crypto status`), or 5-frame plaintext run (`plainStreak`) → arm + key + reboot |
| `AES: SW fallback` | HW word-order/clock mismatch — functional, just report the status text |
| `RNG: UID/tick fallback` | `HSI48`/RNG clock — enable per §7 |
| `TX busy` on `crypto hello` | 100 Hz stream owns the DMA — retry; telemetry itself is unaffected |
| `crypto on` but still 25 B frames | No PSK set — `set key` first (`IsArmed = ready && armed && hasPsk`) |

Analytics note: the app's force/moment interpolation, seq-gap clock, and
stale/CRC panels behave identically on v2 frames (CRC panel is bypassed —
integrity is the tag).

---

## 10. Limitations and production hardening (not done)

1. **PSK at rest**: internal flash, no wrapping — add `RDP` + `WRP` on
   page 126, consider `SAES` with the hardware-unique key instead of plain
   `AES`+flash PSK.
2. **No mutual authentication / hello signing**: first-connect hello can
   be spoofed into a desync (DoS only — no key recovery). Add a hello MAC
   under the PSK if this matters.
3. **8-byte tag**: 64-bit forgery resistance is prototype-adequate at
   100 Hz short sessions; use the full 16-byte tag (39-byte frame) for
   production and update both ends.
4. **No replay protection beyond the counter window**: app accepts any
   `counter > last`; enforce a tight window + session timeout.
5. **No forward secrecy**: one PSK protects all sessions — rotate per
   deployment; consider an ECDH handshake (`PKA` peripheral exists).
6. **Plaintext management plane** (§8): encrypt or at least MAC
   threshold/coeff packets; gate `set key` behind the existing
   password+`halt` flow (currently any USB console can rekey).
7. **Side channels**: no DPA countermeasures enabled; `SAES` + shielding
   guidance applies for a product.
8. Re-audit after any CubeMX regeneration (`adc.c`/`usart.c` restore) and
   re-run §6.1 vectors + the §9 bench on every release.

---

## 11. API quick reference (`crypto.h`)

`CRYPTO_Init / IsArmed / UseHw / RngIsHw / GetCounter / GetNonce /
EncryptFrame(plain25 → out31) / BuildHello(out19) / SetArmed /
SetPsk / PrintStatus / ParseHex64`. Constants: `CRYPTO_FRAME_LEN 31`,
`CRYPTO_PLAIN_LEN 20`, `CRYPTO_TAG_LEN 8`, `CRYPTO_NONCE_LEN 16`,
`CRYPTO_HELLO_{0,1,2} = A5 5A 10`, flash `MAGIC "CRYP" @ 0x081FC000
p126 b2 v1`.
