# PROTOCOL — Frame Formats & CLI Reference

> **Author:** Jithin Sreenu

All multi-byte integers are **little-endian**. All CRC fields are **CRC-16/MODBUS**:
init `0xFFFF`, poly `0x8005` (reflected `0xA001`), no final XOR.

---

## 1. Slave ↔ Master frames (`USART3` `PD8/PD9` @ 115200-8N1)

All inter-board frames share the `0xA5` envelope (`[0]=0xA5, [1]=TYPE, [2]=LEN, [3..2+LEN]=PAYLOAD, [3+LEN..4+LEN]=CRC16/MODBUS`):

| TYPE | Dir | LEN | Payload & Purpose |
|---|---|---|---|
| `0x01` | DMC → Master | 2 | Spool angle (`uint16 × 100`, 0..10000 = 0.00–100.00%). Median-of-3 filtered, 25 ms freshness gate. |
| `0x02` | Master → DMC | 1 | Gait state (`0 = SWING`, `1 = STANCE`) emitted on every transition. |
| `0x03` | Master → DMC | 4 | Dual motor target (`int16 angle1×100`, `int16 angle2×100`) sent by `dmc dual <c1> <c2>`. |
| `0x05` | DMC → Master | 14 | Extended DMC status: `spool1_x100`, `spool2_x100`, `cmd1_x100`, `cmd2_x100`, `i1_x10`, `i2_x10`, `nfault`, `flags`. |
| `0x10` | Bidirectional | 1..116 | ASCII CLI tunnel payload (`dmc <cmd>` → Slave, Slave replies queued into `SLAVE_TunnelDrain()` → PC). |

**25-byte Interleaved DMC Telemetry Frame (`0xAA 0x57`, Master → PC @ 20 Hz when `dmc stream on`):**
* `[0..1]`: `0xAA 0x57`, `[2]`: `seq`, `[3..4]`: `cmd1_x100`, `[5..6]`: `cmd2_x100`, `[7..8]`: `spool1_x100`, `[9..10]`: `spool2_x100`, `[11..12]`: `i1_x10`, `[13..14]`: `i2_x10`, `[15]`: `nfault`, `[16]`: `flags | (alive ? 0x08 : 0)`, `[17..18]`: `err1`, `[19..20]`: `err2`, `[21]`: `lastState`, `[22]`: `0` (UART link), `[23..24]`: `CRC-16/MODBUS`.

**Verified `0x01` test frames** (CRC independently computed):

| Valve | Frame |
|---|---|
| 0% | `A5 01 02 00 00 C8 25` |
| 10% | `A5 01 02 E8 03 C6 24` |
| 45% | `A5 01 02 94 11 66 E9` |
| 100% | `A5 01 02 10 27 85 FF` |

## 2. Telemetry frame — Master → PC (USART1, 25 bytes, 100 Hz)

```
Byte: 0     1     2     3-4      5-6      7-8      9-10     11-12    13      14-15    16-22   23-24
     ┌─────┬─────┬─────┬────────┬────────┬────────┬─────────┬────────┬───────┬────────┬───────┬─────────┐
     │ 0xAA│0x55 │ seq │ force  │ moment │ knee   │ valve   │ battery│ state │ fault  │ 0x00  │ CRC     │
     └─────┴─────┴─────┴────────┴────────┴────────┴─────────┴────────┴───────┴────────┴───────┴─────────┘
```

| Offset | Size | Field | Encoding | Example (45°) |
|---|---|---|---|---|
| 0-1 | 2 | Sync | `0xAA 0x55` | — |
| 2 | 1 | Sequence | counter, wraps | — |
| 3-4 | 2 | Force | **int16**, N×100 | 49510 → 495.10 N |
| 5-6 | 2 | Moment | **int16**, Nm×100 | 3300 → 33.00 Nm |
| 7-8 | 2 | Knee | **int16**, deg×100 | 4458 → 44.58° |
| 9-10 | 2 | Valve | **uint16**, percent | 45 → 45% |
| 11-12 | 2 | Battery | **uint16**, V×100 | 420 → 4.20 V |
| 13 | 1 | System state | uint8 | 0-3 |
| 14-15 | 2 | Fault code | uint16 bitmask (§5) | 0x0000 |
| 16-22 | 7 | Reserved | zero | — |
| 23-24 | 2 | CRC | CRC-16/MODBUS over **bytes 0–22** | — |

## 3. Threshold packet — PC → Master (USART1, 45 bytes)

```
Byte 0      : 0xA5          sync
Byte 1      : 0x31          type
Byte 2      : 0x2A          length (42)
Bytes 3-42  : 10 × float32 LE min/max: force, moment, knee, valve, battery
              (force_min, force_max, moment_min, moment_max, knee_min, knee_max,
               valve_min, valve_max, batt_min, batt_max)
Bytes 43-44 : CRC-16/MODBUS over bytes 0–42
```

Once a valid packet is received, `g_thresholdsActive = 1` and
`THR_CheckTelemetry()` ORs violation bits into `faultCode` every frame.

## 4. CRC-16/MODBUS reference implementation

```c
uint16_t crc16_modbus(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++)
    {
        crc ^= data[i];
        for (uint8_t j = 0; j < 8; j++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}
```

## 5. Fault code bit assignments (thresholds.h)

| Bit | Value | Meaning |
|---|---|---|
| 0 | 0x0001 | Force over max |
| 1 | 0x0002 | Force under min |
| 2 | 0x0004 | Force sensor fail |
| 3 | 0x0008 | Moment over max |
| 4 | 0x0010 | Moment under min |
| 5 | 0x0020 | Knee over max |
| 6 | 0x0040 | Knee under min |
| 7 | 0x0080 | Knee sensor fail |
| 8 | 0x0100 | Valve over max |
| 9 | 0x0200 | Valve under min |
| 10 | 0x0400 | Valve sensor fail |
| 11 | 0x0800 | Battery over max |
| 12 | 0x1000 | Battery under min |
| 13 | 0x2000 | Battery sensor fail |
| 14 | 0x4000 | ADC stuck at zero |
| 15 | 0x8000 | ADC stuck at VREF |

Sensor-fail bits (2/7/10/13) are driven per-channel by `ADC_CheckSensors()`
(`adc_manager.c`): stuck ≤ 2 counts for ~0.5 s, stuck at 4093+ for ~0.5 s,
or flatline variance < 0.25 counts² for ~1.5 s. Mapping: A0/A1 (either load
cell — moment derives from both) → `0x0004`; A2 knee → `0x0080`; A3 valve →
`0x0400` (only when the slave link is stale/absent, i.e. A3 is the live
source); A4 battery → `0x2000`; A5 reserved (readout only, no bit). Faults
auto-clear when the signal returns. Console `sensors` prints per-channel
raw/mV/variance/state. NOTE: a floating pin (no pull) wanders with high
variance and is indistinguishable from live signal — wire pull-downs so
disconnects park at 0 and trip stuck-zero.

## 6. CLI commands (USART1 console)

| Command | Effect |
|---|---|
| `help` | Restricted pointer (list needs `help <developer-key>`) |
| `status` | System status |
| `show` / `smart` | Print current telemetry values |
| `data` | Print sensor data |
| `crc` | CRC self-test |
| `dmatest` | USART1 TX DMA test |
| `sensors` | Per-channel raw/mV/variance/state + fault summary |
| `adc debug` | ADC register/bank dump |
| `mode real` | Switch to live ADC data |
| `mode demo` | Switch to simulated data |
| `demo on` | Start 100 Hz stream (already auto-started at boot) |
| `demo off` | Stop stream |
| `set force x` | Override force (N) |
| `set moment x` | Override moment (Nm) |
| `set knee x` | Override knee (deg) |
| `set valve x` | Override valve (%) |
| `set batt x` | Override battery (V) |
| `set state x` | Override system state |
| `set fault x` | Override fault code |
| `set lmode N` | Load-cell combine (`0=SUM 1=AVG 2=MAX 3=MIN 4=DIRECT`) |
| `set mmode N` | Moment mode (`0=FORCE_ARM 1=DIFF 2=ABSDIFF 3=DIRECT`) |
| `dmc stream on\|off` | Enable/disable 20 Hz interleaved `0xAA 0x57` DMC telemetry stream |
| `dmc status` | Print cached DMC extended status as JSON |
| `dmc dual c1 c2` | Send dual motor target percentages (`0..100%`) to Slave |
| `dmc <cmd>` | Forward arbitrary ASCII command to Slave via `0x10` tunnel |
| `dmc link` | Print active inter-board link (`USART3 PD8/PD9 @ 115200`) |
| `knee dual 0\|1` | Switch knee sensor between single-ch `A2` (`0`) and dual `A2+A5` (`1`) |
| `board` | Print testbed identity, links, knee mode, and run mode |
| `get thresholds` / `thr` | Print active thresholds |
| `red on/off`, `green on/off`, `all on/off` | On-board LEDs |
| `reboot` | Software reset (fresh nonce/session; used by Studio crypto auto-setup) |

## 7. Serial settings

| Link | Pins | Baud | Format |
|---|---|---|---|
| Console (USART1) | PA9 TX / PA10 RX | 115200 | 8N1 |
| Slave (USART3, code truth) | PD8 TX / PD9 RX | 115200 | 8N1 |

> NOTE: §7 slave row previously said USART2/PD5/PD6 (stale). Code uses
> USART3/PD8/PD9 (`usart.c`, `slave_comm.c`, `main.c`).

## 8. Encrypted telemetry — AES-256-GCM v2 (opt-in, `crypto.c`)

Default is plaintext §2. When armed (`crypto on` + PSK set), each
telemetry tick sends a 31-byte v2 frame instead:

```
Byte: 0     1     2     3-22                 23-30
     ┌─────┬─────┬─────┬────────────────────┬──────────────┐
     │ 0xAA│0x55 │ seq │ CT[20] (AES-GCM)    │ TAG[8] (MSB) │
     └─────┴─────┴─────┴────────────────────┴──────────────┘
```

| Field | Value |
|---|---|
| `seq` | low byte of the 32-bit frame counter (also AAD) |
| `CT` | `plaintext = §2 bytes 3-22` encrypted, `IV = nonce[0..8] \|\| counter-BE32`, `AAD = AA 55 seq` |
| `TAG` | MSB 8 bytes of the 16-byte GCM tag (matches app `tagLength:64`) |
| Key | `SK = AES256-ECB(PSK,N) \|\| AES256-ECB(PSK,N^01h)`, `N` = 16-byte boot nonce |

Session hello (board → PC, raw bytes, `crypto hello` or app `Set+Request`):

```
A5 5A 10 | nonce[16]      (19 bytes)
```

CLI: `crypto status` / `crypto on` / `crypto off` / `crypto hello` /
`set key <64hex>` (USB, persists to flash bank 2 page 126, reboot to
re-nonce). `crypto hello` waits up to 30 ms for active DMA TX completion so it
never drops under 100 Hz streaming. AES round function runs in the U5 AES peripheral; SW
fallback auto-engages if the boot self-test fails (see `crypto status`).
