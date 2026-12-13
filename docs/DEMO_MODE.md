# DEMO MODE — Simulated Data Sources & Bench Feeding

> **Author:** Jithin Sreenu

The firmware has two data-source modes (main.c:71, app_freertos.c):

| Mode | Source | Sensors needed |
|---|---|---|
| `MODE_REAL` (**default**) | Live ADC1 conversions + slave link | Sensors (or bench mimics) |
| `MODE_DEMO` | Built-in simulated gait waveform | **None** |

Command: `mode demo` / `mode real` (main.c:675-684). The 100 Hz stream runs in both.

---

## 1. DEMO mode — simulated gait cycle

`DemoStreamCallback()` (app_freertos.c:420-438) synthesizes a **1.1 s gait cycle**
(`phase = fmod(t, 1.1)/1.1`):

| Field | Formula | Range |
|---|---|---|
| Force | `100 + 600·sin(π·phase)` | 100 → 700 N (peak at mid-stance) |
| Moment | `20·sin(2π·phase)` | ±20 Nm |
| Knee angle | `10°` then `10 + 50·(phase−0.6)/0.4` | 10 → 60° (stance → swing ramp) |
| Valve | `30 + 40·phase` | 30 → 70 % |
| Battery | `4.20 − t·0.0002` | slow discharge from 4.20 V |
| System state | phase windows | 0 (0-4%), 1 (4-58%), 2 (58-92%), 3 (92-100%) |
| Fault code | forced 0 | — |

DEMO mode is fully self-contained: boot → telemetry → console, **zero wiring** beyond
the USB cable.

## 2. REAL mode — what feeds each channel

```
force_N       ← ADC1 PC0 (load cell amplifier output)
moment_Nm     ← derived: force × 0.2 m
kneeAngle_deg ← ADC1 PC2 (knee sensor)
valvePercent  ← USART2 slave frames (7-byte, median-validated, 25 ms freshness)
batteryVoltage← ADC1 PC4 (divider for 4.2 V max)
faultCode     ← ADC_CheckStuck() | THR_CheckTelemetry()
```

## 3. Bench "sensor" feeding (no real sensors)

### 3.1 Potentiometer (per channel)

```
3V3 (CN17 pin 4) ──┬── 10 kΩ pot ──┐
                    │               ├── wiper → PC0/PC2/PC4 (CN17 pins A0/A1/A2)
                   GND ─────────────┘
```

| Channel | Pin | Full CCW | Full CW |
|---|---|---|---|
| Force | PC0 | 0 N | ~990 N |
| Knee | PC2 | 0° | ~89° |
| Battery | PC4 | 0 V | ~4.65 V (scale 1.41) — stay ≤ 3.3 V at pin |

### 3.2 Bench supply

Drive PC0/PC2/PC4 with **0–3.3 V** through a small series resistor (1–10 kΩ) with a
common ground.

### 3.3 Battery mimic (real 4.2 V pack)

```
Batt+ ──┬── 3.3 kΩ ──┬── PC4
        │            │
       GND ── 8.2 kΩ ┘
```

## 4. Feeding the valve channel without the slave board

3.3 V USB-TTL: `TTL TX → PD6` (CN2 pin 2), `TTL GND → GND`. Send 7-byte frames:

| Valve | Frame |
|---|---|
| 0% | `A5 01 02 00 00 C8 25` |
| 10% | `A5 01 02 E8 03 C6 24` |
| 45% | `A5 01 02 94 11 66 E9` |
| 100% | `A5 01 02 10 27 85 FF` |

The slave is expected to send **≥ 3 redundant frames per 10 ms** (median-of-3 design);
a single frame still updates the value but one bad outlier is not filtered out until
more arrive. Value goes stale (0%) 25 ms after the last valid frame.

## 5. Demo-data overrides via CLI

| Command | Effect |
|---|---|
| `set force x` | Override force in telemetry (demo value) |
| `set moment x` | Override moment |
| `set knee x` | Override knee angle |
| `set valve x` | Override valve |
| `set batt x` | Override battery |
| `set state x` | Override system state |
| `set fault x` | Override fault code |
| `smart` | Show current telemetry values (human readable) |

These work in both modes and are handy for testing the dashboard without moving pots.

## 6. Fault/demo status bits

Stuck-bank detection (adc_manager.c:131-147) averages the whole DMA buffer:
- all ≈ 0 V → `0x4000` (stuck zero)
- all ≈ 3.3 V → `0x8000` (stuck VREF)

Keep **at least one channel mid-scale** to keep the bank nominal while sweeping others.
Threshold faults (bits 0-13) only appear after a threshold packet is loaded from the PC.
