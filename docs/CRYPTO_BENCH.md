# CRYPTO BENCH — Exact Step-by-Step Encryption Test Procedure

> **Author:** Jithin Sreenu

Bench script for the AES-256-GCM link encryption (`docs/CRYPTO.md`).
Do it in order — stop at the first step that mismatches and record what
you see (step number + `crypto status` output + app parser-log lines).
Strategy and theory: `docs/CRYPTO_TESTING.md`. General bench suite:
`docs/TESTING.md` (run first with crypto **off**).

---

## Phase 0 — Build & flash (STM32CubeIDE)

1. Open the project in STM32CubeIDE, **Build** (`Ctrl+B`).
   EXPECT: zero errors. If errors appear, copy the first one verbatim.
2. Flash to the B-U585I-IOT02A, open the ST-Link VCP at **115200-8N1**.
3. Press reset. EXPECT within ~1 s:
   ```
   UART Terminal Ready
   Commands: ... sensors ... crypto status, crypto on, crypto off, crypto hello, set key <64hex>
   ```

## Phase 1 — Crypto self-check (console only, no app)

4. Type `crypto status`. EXPECT:
   ```
   Armed   : OFF (v1 25B plaintext)
   Key     : NOT SET (use: set key <64hex>)
   AES     : HW peripheral        <- or SW fallback (note which, continue anyway)
   RNG     : HW TRNG              <- or UID/tick fallback (note it)
   Counter : 0
   Nonce   : <8 hex>...<8 hex>
   ```
5. Type `crypto hello`. In a hex-view terminal EXPECT 19 bytes starting
   `A5 5A 10` (16 more nonce bytes follow). In plain ASCII view it looks
   like garbage — that is fine.
6. Type `show`. EXPECT a live telemetry line. Frames are still 25-byte
   plaintext — normal behavior must be untouched.

## Phase 2 — Key, arm, reboot

7. Pick a test PSK (64 hex chars; generate a fresh one per deployment
   later). Type, e.g.:
   ```
   set key 000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f
   ```
   EXPECT: `PSK stored — reboot for fresh nonce/session, then Set+Request in app`
8. Type `crypto on`.
   EXPECT: `Crypto ARMED — telemetry sends 31B v2 frames`.
   If it says `NO PSK SET` instead, step 7 did not stick — retry step 7.
9. Press reset. Type `crypto status`.
   EXPECT: `Armed: ON (v2 31B)`, `Key: set`, and a **different nonce**
   than Phase 1 (proves re-nonceing).

## Phase 3 — Encrypted session (Telemetry Studio v1.1.0)

10. Connect USB in the app, paste the **same** 64-hex PSK into
    Encryption → **Set + Request**.
11. EXPECT within seconds: badge **`Encrypted`**, `AES-256-GCM session
    live`, packet rate ≈ 100 Hz, live KPIs, Frame Inspector showing
    **31-byte** frames starting `AA 55`.
12. Compare values against Phase 1 plaintext (same sensors, same bench):
    numbers must match — decryption is transparent.
13. Let it run **10 minutes**.
    EXPECT: `tagFails = 0`, no `GCM tag mismatch` lines, no seq-gap storms.

## Phase 4 — Negative tests (do all three)

14. **Wrong PSK**: change one hex char in the app field → Set + Request.
    EXPECT: `GCM tag mismatch` warnings, KPIs frozen, **no garbage values**.
    Change it back → Set + Request → session recovers.
15. **Disarm mid-session**: console `crypto off`.
    EXPECT: app drops to `Plaintext` after a few frames, stream continues
    as 25 B. Re-arm (`crypto on`) → `Set + Request` → encrypted again.
16. **Reboot mid-session**: press reset.
    EXPECT: brief errors then `Plaintext` badge (never garbage).
    `Set + Request` → encrypted with the new nonce.

## Phase 5 — Accept

17. `crypto status` → note the final counter (≈ 36000 after ~6 min of
    streaming — proves monotonic advance, no stall).
18. Sign off only if: clean build, `HW peripheral` (or acknowledged SW
    fallback), 10-minute zero-tag soak, and all three negative tests
    behaved as above.

---

## Failure signatures (what to report)

| App log | Likely layer |
|---|---|
| `GCM tag mismatch` every frame | Wrong PSK, or stale session after reboot → re-`Set+Request` |
| Silence / `Plaintext` badge, 25 B frames | Board disarmed or no key (`crypto status`) |
| `Sequence gap` only, no tag errors | Transport drops (BUSY) — benign, clock bridges honestly |
| `AES: SW fallback` | HW word-order/clock mismatch — functional, report the status text |
| `RNG: UID/tick fallback` | HSI48/RNG clock — enable per `CRYPTO.md` §7 |
