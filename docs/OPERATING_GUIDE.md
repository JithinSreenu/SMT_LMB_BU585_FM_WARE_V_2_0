# Operating Guide — B-U585I-IOT02A Gait Sensor Firmware

> **Author:** Jithin Sreenu

How to run the firmware **with or without real sensors**. Because no hardware is
on hand, bench power sources / potentiometers are used to *mimic* the force, knee,
and battery sensors. Two data paths exist:

| Mode | Sensors needed | Source of live data |
|---|---|---|
| `MODE_REAL` (**default**) | Mimicked with pots / PSU or real sensors | Real ADC1 conversion on CN17 A0–A5 (`PC0/PC2/PC4/PC5/PA7/PB0`) |
| `MODE_DEMO` | **None** | Built-in simulated gait waveform (type `mode demo`) |

The board needs **one USB cable** for power + flashing. All sensor inputs sit on
the 3.3 V rail, so the entire sensor harness is 0–3.3 V. See [`../OPERATION_MANUAL.md`](../OPERATION_MANUAL.md) for the full Unified GUI v1.4.0 & DMC bench guide.

---

## 1. System wiring (all-in-one)

```
                          ┌──────────────────────────────┐
  USB-C / USB (5 V) ─────►  B-U585I-IOT02A               │  → ALL power the
  ST-LINK USB ────────►  51  (ST-LINK = power + flash)    │    board needs
                          │                              │
   Sensor pins A0–A5 (`PC0/PC2/PC4/PC5/PA7/PB0`) — ADC 0..3.3 V       │
   Console  USART1  PA9 (TX) / PA10 (RX)  115200-8N1     │
   Slave    USART3  PD8 (TX) / PD9 (RX)   115200-8N1     │
                          └──────────────────────────────┘
```

**Reference ground:** all ADC channels, the USB-TTL, and the slave UART must share
board **GND**. The 3.3 V pin used for the pots is the ADC reference rail
(`ADC_VREF = 3.3 V`).

## 2. Console (serial monitor)

| Item | Value |
|---|---|
| Periph | USART1 |
| Pins | **PA9 = TX**, **PA10 = RX** (AF7) |
| Bitrate | **115200**, 8 data bits, 1 stop, no parity |
| Volt | 3.3 V logic |

**How to open it:**
- Preferred: the board's **ST-LINK Virtual COM** if it is wired to USART1 on your
  board revision (ST serial monitor / putty / any terminal).
- Fallback: 3.3 V USB-TTL adapter → `PA9 → TTL RX`, `PA10 → TTL TX`,
  `TTL GND → board GND`.

**Boot output you *must* see** (guaranteed even without sensors — the firmware
has no boot markers; success = prompt + data):

```
100 Hz telemetry starts immediately (auto-started)
...force.moment.knee.batt.valve.status...  ← streams at 100 Hz
```

If nothing appears: check the console wiring/baud, then re-flash. A boot-stage
HardFault prints `Fault_Dump()` (CFSR/PC) over USART1 — report that output.

## 3. Path A — zero hardware (recommended first boot)

The **boot default is `MODE_REAL`**, so with no sensors connected the analog pins
float and the telemetry shows **noise** on force/knee/battery (and possibly the
`0x4000` stuck-zero fault if the pins happen to sit at 0 V). To get a clean,
self-contained demo with **only power + a console**:

1. Power the board (ST-LINK USB).
2. Open the console at 115200.
3. Type `mode demo` and watch the 100 Hz simulated gait telemetry stream
   (battery falls slowly from 4.20 V).

Commands (typed in the console):
- `mode demo` → simulated wave — **no sensors needed**
- `mode real` → switch back to real ADC readings (default at boot)
- `smart` / `show` → print current telemetry values
- `thr` / `get thresholds` → print the active fault thresholds
- `demo off` / `demo on` → stop / restart the 100 Hz stream
- `help` → full command list

No extra wiring required — this is the simplest fully-safe demo.

## 4. Path B — mimicked sensors with potentiometers (MODE_REAL)

Mimic each sensor with a **10 kΩ rotary potentiometer wired as a voltage divider**
across the 3.3 V rail:

```
          3.3 V pin (board)
             │
          ┌──┴───┐
      10k  │  pot  │   wiper  ───► PC0  (Force,    ADC1_IN1)
           │      │
           └──┬───┘               (repeat the same circuit per channel)
              │
             GND Pin
```

| Mimicked sensor | ADC pin | Wiper→ reads |
|---|---|---|
| Force (load cell) | **PC0** (IN1) | 0 → ~990 N |
| Knee angle | **PC2** (IN3) | 0 → ~89° |
| Battery voltage | **PC4** (IN5) | 0 → ~4.65 V |

Fully counter-clockwise ≈ 0 V (≈ 0 counts); fully clockwise ≈ 3.28 V (≈ 4095
counts / full scale).

Toggle with `mode real` (the boot default), then **rotate the pots** and watch
the telemetry track 0→100% of each scale live.

### Alternative: fixed bench supply
Drive the ADC pins with 0–3.3 V from a lab PSU through a small series resistor
(≈ 1–10 kΩ). Grounding an input = 0; feeding 3.29 V = full scale.

## 5. Mimicking a real 4.2 V battery on PC4

`BATT_SCALE = 1.41` ⇒ the firmware multiplies the pin voltage ×1.41
(divider 3.3 kΩ top / 8.2 kΩ bottom). For a real 4.2 V Li-ion pack:

```
        4.2 V ──3.3kΩ──┐── PC4   (pin ≈ 2.99 V @ 4.2 V pack)
                       │        (pin = 4.2 × 8.2/(3.3+8.2))
         GND ──8.2kΩ───┘
```

Telemetry reads ≈ 4.2 V × 1.41 × 8.2/11.5 = 4.22 V. Keep the divider output in
the 0–3.3 V window at all times (max pack ≈ 4.2 V ⇒ pin ≈ 2.99 V ✓).

## 6. Mimicking the SLAVE VALVE (0-100 %) without the slave board

The valve is *received* from the slave MCU on **USART2** (slave RX = **PD6**).
Send it from a PC using any 3.3 V USB-TTL:

```
USB-TTL TX ──► PD6 (USART2 slave-RX)      ← send the 7-byte frames below
USB-TTL GND ─► board GND
```

Frame format (7 bytes): `SYNC TYPE LEN angle_lo angle_hi csum_lo csum_hi` —
16-bit angle×100, CRC-16/MODBUS over the first 5 bytes. Ready-to-send test frames
(angle = percent×100, CRC pre-calculated):

| Angle | Hex frame (send exactly, little-endian angle, CRC low byte first) |
|---|---|
| 0% | `A5 01 02 00 00 C8 25` |
| 10% | `A5 01 02 E8 03 C6 24` |
| 45% | `A5 01 02 94 11 66 E9` |
| 100% | `A5 01 02 10 27 85 FF` |

Send one frame → the telemetry `valve` field jumps to that value. This exercises
the full slave→master parser (carry parser, median-of-3, 25 ms freshness)
without a second MCU on the bench. Stop sending → valve reads 0 within 25 ms.

## 7. Exercising the fault / stuck-sensor system (status bits)

The firmware detects a **stuck** ADC bank (adc_manager.c):
- Dead-zero (all 3 channel averages ≈ 0 V) ⇒ status `0x4000`
- Full-scale (≈ 3.3 V) on all ⇒ status `0x8000`

To watch this live, in `MODE_REAL`:
1. Tie all three inputs to GND → status shows the stuck-zero bit.
2. Tie them to 3.3 V → status shows the stuck-full bit.
3. Set one pot mid-scale → fault clears.

> Because the fault check averages the whole bank, keeping **at least one**
> channel mid-scale keeps operation nominal while the others rotate.

Threshold faults (bits 0–13) only appear after a threshold packet is loaded from
the PC — see `docs/PROTOCOL.md` §3/§5.

## 8. Boot safety notes

- The **100 Hz stream starts automatically** at boot (auto-started 10 ms timer);
  `demo off` stops it, `demo on` restarts it.
- No sensor is required to boot — `MODE_REAL` boots fine with floating analog
  pins (telemetry shows noise / possibly `0x4000` stuck-zero); send `mode demo`
  for a clean simulated stream without any wiring. Only the 5 V ST-LINK rail is
  needed in either case.
- ADC failure is **non-fatal**: boot continues, UART + telemetry + valve still
  run (ADC-disrupted channels read 0, faults 0x4000/0x8000 may appear).
- Fault data survives resets (SRAM4 + GPDMA flags) — after a reset, clean boot
  requires the stream to re-initialize; this is the GPDMA round-1 fix target
  (see `EDIT_LOG.md`).

---

*Derived from `adc_manager.h`, `adc.c`, `usart.c`, `main.c`, `slave_comm.h/.c`,
`smart_protocol.c`, and the computed CRC-16/MODBUS frames.*
