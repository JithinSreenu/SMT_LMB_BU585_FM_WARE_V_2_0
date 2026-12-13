# CRYPTO TESTING — Test plan for AES-256-GCM link encryption

> **Author:** Jithin Sreenu

How to prove the crypto works, from algorithms on the PC down to overnight
soaks on the board. Companion to `docs/CRYPTO.md` (the spec) and
`docs/TESTING.md` (the general bench suite — run that first with crypto
**off** so plaintext regressions are caught before crypto is involved).

Conventions: `EXPECT` = must hold, otherwise stop and file the failure.
`[P0]` = blocking, `[P1]` = should pass before field use, `[P2]` = nice.

---

## Level 0 — Algorithm reference (PC, no board) [P0]

Proves the construction in `crypto.c` (SW AES + CTR + GHASH) is correct
against independent implementations. Already executed once during
development (all pass); re-run after any change to `crypto.c` crypto math.

### T0.1 SW AES-256-ECB vs OpenSSL

```powershell
$K0 = '00' * 32; $P0 = '00' * 16
# EXPECT ciphertext = dc95c078a2408989ad48a21492842087
'00' * 16 | python3 -c "import sys; sys.stdout.buffer.write(bytes(16))" | `
  C:\msys64\ucrt64\bin\openssl.exe enc -aes-256-ecb `
    -K ('00' * 32) -iv 0 -nopad -nosalt | Format-Hex
```

| # | Key | Plaintext | EXPECT ciphertext |
|---|---|---|---|
| V0 | `00…00` (32 B) | `00…00` (16 B) | `dc95c078a2408989ad48a21492842087` |
| V1 | `000102…1e1f` | `001122…eeff` | `8ea2b7ca516745bfeafc49904b496089` |

These are the exact vectors in `sw_selftest()` / `hw_selftest()`
(`Core/Src/crypto.c`). Any edit to the S-box, key schedule, rounds, or
Hw word packing must still reproduce both.

### T0.2 GCM construction vs pycryptodome (independent implementation)

```powershell
py -3 -m pip install pycryptodome   # once
py -3 tools/check_crypto_gcm.py     # 20 random key/nonce/counter/AAD/PT cases
# EXPECT: full 16 B tags AND mac_len=8 truncation both match, KDF matches OpenSSL
```

What it checks: CTR layer, `GHASH`, length block, `TAG = MSB-8`
(`Core/Src/crypto.c` `CRYPTO_EncryptFrame` logic ported 1:1), and
`SK = ECB(PSK,N) || ECB(PSK,N^01)`. If this passes, any app-side
`GCM tag mismatch` is a key/nonce/counter problem, never the math.

> If `tools/check_crypto_gcm.py` is missing from your checkout, the
> procedure is fully described here: random 32 B SK, 16 B nonce, 32-bit
> counter, 3 B AAD, 20 B PT → compare against
> `Crypto.Cipher.AES.MODE_GCM(nonce=nonce[:8]+counter, mac_len=16 and 8)`.

---

## Level 1 — On-target self-tests (board, USB console) [P0]

Flash the firmware, open USART1 115200-8N1, no app connected.

### T1.1 Boot self-test reporting

| Step | EXPECT |
|---|---|
| Power on, read banner | `UART Terminal Ready` (no crypto errors, boot never hangs on crypto) |
| `crypto status` | `Armed: OFF`, `Key: NOT SET`, `AES: HW peripheral` (or `SW fallback` — record which), `RNG: HW TRNG` (or fallback — record), `Counter: 0`-ish, nonce prefix printed |

`AES: SW fallback` is functional (identical frames, ~10× CPU, still
trivial at 100 Hz) but report it — it means the HW word order did not
match and should be investigated, not ignored.

### T1.2 CLI validation

| Command | EXPECT |
|---|---|
| `set key zzz` | `Usage: set key <64 hex chars>`, nothing stored |
| `set key <63 hex>` / `<65 hex>` | same usage error |
| `set key <64 zeros>` | accepted (zeros are a legal test key; uniqueness comes from the nonce) |
| `crypto on` (no key ever set) | `armed but NO PSK SET — still plaintext` |
| `crypto hello` (disarmed) | 19 raw bytes out; serial monitor in hex shows `A5 5A 10 …` (16 more) |
| `crypto status` after each | reflects armed/key state truthfully; key value **never** printed |

### T1.3 Flash persistence

1. `set key <K1>` → `crypto on` → reboot → `crypto status`
   EXPECT: `Armed: ON`, `Key: set`, **new nonce** (prefix differs from pre-reboot).
2. `crypto off` → reboot → EXPECT: `Armed: OFF`, key still `set`, stream plaintext.
3. Re-flash same key twice → second write is a no-op (wear skip; no observable
   difference expected — code inspection item, `flash_save` early return).

---

## Level 2 — Plaintext regression (crypto OFF) [P0]

With `crypto off`, run the full `docs/TESTING.md` suite unchanged:
boot, `adc`/`adc debug`, slave frame (`A5 01 02 94 11 66 E9` → valve 45%),
threshold packet, coefficient packet + `halt` flow, `mode demo/real`,
`crc`, `dmatest`, `show`. EXPECT: byte-identical behavior to pre-crypto
firmware — the encrypted branch is never entered (`CRYPTO_IsArmed()==0`).

---

## Level 3 — Encrypted session with Telemetry Studio [P0]

Setup: board keyed + armed + rebooted; app PSK field = same 64 hex.

### T3.1 Happy path

1. App connect USB → `Set + Request` (or auto-hello if PSK was stored).
   EXPECT: badge `Encrypted`, `AES-256-GCM session live`, rate ≈ 100 Hz,
   KPIs live, Frame Inspector shows **31 B** frames starting `AA 55`.
2. `crypto hello` from console mid-session.
   EXPECT: session survives (same nonce), no `tag mismatch` burst.
3. Compare values: same sensors in plaintext vs encrypted.
   EXPECT: identical engineering values (decrypt is transparent).

### T3.2 Wrong PSK

Set app PSK to a different 64-hex value, `Set + Request`.
EXPECT: `GCM tag mismatch (1) — wrong PSK or desync` then every ~100th
frame logged, badge stays as-is, **no garbage samples injected**
(app drops tag-failed frames; `stats.invalid` climbs, KPIs freeze — that
is correct behavior, not a bug).

### T3.3 Reboot / resync

1. Reboot board mid-session. EXPECT: app logs plaintext-run → drops
   session → badges `Plaintext` (the `plainStreak ≥ 5` rule) OR tag
   failures if board re-armed with a new nonce — either way, no garbage
   data. Then `Set + Request` → `Encrypted` again.
2. Board `crypto off` mid-session. EXPECT: same graceful downgrade.

### T3.4 Counter gaps (BUSY drops)

Short the TX path artificially (send `dmatest` rapidly / `crc` + `show`
bursts during streaming) to force occasional `HAL_BUSY` drops.
EXPECT: app logs `Sequence gap: +N lost`, clock bridges honestly, next
frames still decrypt (counter was consumed, never reused — §3.4 of
`CRYPTO.md`). EXPECT **no** `tag mismatch` from gaps alone.

---

## Level 4 — Negative / robustness [P1]

| # | Test | EXPECT |
|---|---|---|
| N1 | Rekey without reboot (`set key <K2>`, no reboot, app still on K1) | Tag failures (SK changed, nonce same); `Set+Request` does **not** fix (same nonce, new SK both ends only after app PSK updated too) → documented flow is key+reboot+Set+Request |
| N2 | `set key` while streaming | No crash, no hang; at most a tag-failure burst until both ends realign |
| N3 | Power-cut during `set key` flash write | Boot shows `NOT SET` or old key (magic/CRC gate); never a half key |
| N4 | 1-hour encrypted soak | `tagFails == 0`, rate 100 ± 2 Hz, no counter stall (`crypto status` counter ≈ 360k) |
| N5 | Overnight plaintext soak (armed=off) | Zero crypto-related log lines; memory/leak behavior identical to baseline |

---

## Level 5 — Performance [P1]

* Per-frame cost: ~6 AES-256 blocks + GHASH over ≤ 3 blocks. HW path is
  single-digit µs; SW fallback low-hundreds µs. Either is < 1 ms budget
  inside the 10 ms tick.
* Measure: toggle `crypto on/off` at fixed sensors, compare app packet
  rate + `kpi-age` over 5 min each. EXPECT: no statistically significant
  rate difference, no extra `seqGaps` on the encrypted leg.
* Worst case: SW fallback + maximum CLI chatter. EXPECT: still 100 Hz;
  if not, the fallback (not the protocol) is the bottleneck — record and
  fix HW order instead of slowing the tick.

---

## Level 6 — Acceptance checklist (sign-off)

Copy into the release note / `EDIT_LOG.md`:

```
[ ] L0 host vectors pass after final crypto.c (ECB x2, GCM xcheck)
[ ] L1 status/CLI/flash behavior as tabled; AES + RNG sources recorded
[ ] L2 full TESTING.md green with crypto OFF
[ ] L3 happy-path encrypted @100 Hz, values match plaintext
[ ] L3 wrong-PSK → drops, no garbage; reboot/off → graceful downgrade
[ ] L3 gaps decrypt cleanly (no tag-mismatch-from-gap)
[ ] L4 rekey/power-cut/soak rows pass; counter monotonic over soak
[ ] L5 no rate regression vs plaintext
[ ] CRYPTO.md + PROTOCOL.md §8 + CHANGELOG match shipped behavior
```

Known accepted gaps (do not hold the release for these; tracked in
`CRYPTO.md` §10): 8-byte tags, plaintext management plane, no hello
authentication, PSK-at-rest strength, no secure boot. Any *new* failure
outside this list blocks sign-off.
