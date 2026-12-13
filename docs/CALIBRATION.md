# CALIBRATION — Sensor Scaling & Calibration Procedures

> **Author:** Jithin Sreenu

The firmware maps ADC voltage to engineering units with simple linear scales
(`Core/Inc/adc_manager.h`). This document explains the current constants, how to
calibrate each channel for your real hardware, and the exact math.

---

## 1. Current scale constants (adc_manager.h)

```c
#define ADC_VREF        3.3f     /* ADC reference (V)          */
#define ADC_MAX_COUNTS  4095.0f  /* 12-bit ADC full scale      */
#define FORCE_SCALE     300.0f   /* force_N   = V_pin × 300    */
#define MOMENT_SCALE     60.0f   /* moment_Nm = V_pin × 60     */
#define KNEE_SCALE       27.0f   /* knee_deg  = V_pin × 27     */
#define BATT_SCALE        1.41f  /* batt_V    = V_pin × 1.41   */
```

Conversion chain: `ADC counts → V = counts × 3.3/4095 → engineering value = V × scale`.

| Channel | Current full-scale (3.3 V pin) | Per count |
|---|---|---|
| Force | 990 N | 0.242 N |
| Moment | 198 Nm (= force × 0.2 m arm) | 0.0484 Nm |
| Knee | 89.1° | 0.0218° |
| Battery | 4.65 V (pin must never exceed 3.3 V) | 1.13 mV |

> The current constants are **placeholder linear mappings** — they assume the sensor
> output is exactly 0 V at zero reading and 3.3 V at full scale. Real sensors need the
> procedures below.

---

## 2. Load cell (force) calibration — required

A load cell needs 3 calibration steps: **excitation**, **amplifier gain**, **zero/span**.

### 2.1 Know your load cell

You need three specs from the datasheet:
- **Sensitivity** (mV/V), typically 1–3 mV/V
- **Rated capacity** (kg or N)
- **Excitation voltage** you will use (battery max 4.2 V, or the regulated 3.3 V rail)

Example: 2 mV/V cell, 100 kg ≈ 981 N, excited at 4.2 V:

```
Full-scale bridge output = sensitivity × Vexc = 2 mV/V × 4.2 V = 8.4 mV
```

### 2.2 Set the amplifier gain

We want **full load → ≈3.3 V** at PC0 (or a chosen fraction, e.g. 2.5 V):

```
Gain = V_target / bridge_full_scale
     = 3.3 V / 8.4 mV ≈ 393    (example cell)
```

- INA122: `G = 5 + 200k/Rg` → for 393: `Rg = 200k/(G−5) ≈ 515 Ω` (use 510 Ω standard)
- AD620: `G = 1 + 49.4k/Rg` → `Rg = 49.4k/(G−1) ≈ 126 Ω`
- INA333 (3.3 V single supply friendly): `G = 1 + 100k/Rg` → `Rg ≈ 255 Ω`

### 2.3 Zero (tare) and span in the firmware

With gain fixed, compute the two firmware constants:

```
FORCE_SCALE = rated_force_N / 3.3      (if full load → 3.3 V at pin)
            = 981 / 3.3 ≈ 297           (example)
```

If the amplifier output at zero load is not exactly 0 V (offset), the firmware needs an
offset term — currently `force = V × scale` has **no offset**. Options:

1. Add a **tare offset** in `ADC_GetForce_N()` (adc_manager.c):
   `return (ADC_GetVoltage(ADC_CH_FORCE) - v_zero) * FORCE_SCALE;`
2. Or adjust the amplifier's own zero trim (many INA boards have one) until PC0 reads
   0 V at no load, measured via the `adc`/`show` CLI output.

### 2.4 Moment

Moment is **derived**, not measured: `moment = force × 0.2` (the assumed 0.2 m lever
arm). If your knee geometry differs, set:

```
MOMENT_SCALE = FORCE_SCALE × arm_meters
```

---

## 3. Knee angle calibration

`KNEE_SCALE = 27` maps 0–3.3 V to 0–89°. If your sensor outputs a different span:

```
KNEE_SCALE = full_angle_deg / 3.3
```

Calibration procedure:
1. Set knee to a known angle (e.g. 30°), note the telemetry value.
2. Set to another known angle (e.g. 60°), note the value.
3. Verify linearity over the range; if offset exists (0° ≠ 0 V), add an offset term in
   `ADC_GetKneeAngle_deg()` as in §2.3.

---

## 4. Battery channel calibration

Hardware: **3.3 kΩ (top) / 8.2 kΩ (bottom)** divider → 4.2 V gives 2.99 V at PC4.

```
BATT_SCALE = V_batt_max / V_pin_at_max = 4.2 / 2.99 = 1.404… → 1.41 (firmware)
```

Verification with a bench supply:

| Supply at divider input | Expected pin V | Telemetry |
|---|---|---|
| 3.0 V | 2.14 V | 3.0 V |
| 3.6 V | 2.57 V | 3.6 V |
| 4.2 V | 2.99 V | 4.2 V |

**If you change the divider resistors**, recompute:
`BATT_SCALE = V_batt_max × (R1+R2) / (V_batt_max × R2)` → simply
`BATT_SCALE = (R1 + R2) / R2` (the pin ratio, since VREF scaling already divides).

Actually: pin = Vbatt × R2/(R1+R2), telemetry = pin × BATT_SCALE → for telemetry = Vbatt:
`BATT_SCALE = (R1 + R2) / R2 = (3.3k + 8.2k) / 8.2k = 1.402` → 1.41 ✓

---

## 5. Valve (slave) — no calibration needed

The slave sends the position already scaled (`angle × 100`). The master validates
**bounds 0–10000** and publishes `angle/100` percent. Only the **sensor fail** threshold
can gate it via the dashboard. No master-side calibration required.

---

## 6. Threshold calibration (dashboard side)

The PC dashboard can send a **45-byte threshold packet** (`A5 31 …` — see
`docs/PROTOCOL.md`) with min/max for force, moment, knee, valve, battery. Fault bits
(thresholds.h:54-69) are OR-ed into the telemetry `faultCode` each frame when values
leave the window. Procedure:

1. Run the system at nominal conditions (`mode real` + pots or real sensors).
2. Set thresholds 10–20% outside the observed range (safety margin).
3. Confirm violations appear as expected fault bits (bit 0 = force over max, etc.).
4. `thr` / `get thresholds` prints the active limits over the console.

---

## 7. Where to put calibrated constants

| Channel | Constant / function | File |
|---|---|---|
| Force | `FORCE_SCALE` (+ optional tare in `ADC_GetForce_N`) | adc_manager.h / adc_manager.c |
| Moment | `MOMENT_SCALE` | adc_manager.h |
| Knee | `KNEE_SCALE` (+ optional offset in `ADC_GetKneeAngle_deg`) | adc_manager.h / adc_manager.c |
| Battery | `BATT_SCALE` | adc_manager.h |
| Valve | none | — |

After changing a scale, rebuild, flash, and re-verify with the procedures in
`docs/TESTING.md`.

---

## 8. Read-back verification (Studio "Check Calibration" button)

Sending values to the board is only half the job — the Studio's
**Check Calibration** button (Coefficients tab) reads back what the board
actually holds and compares it field-by-field. It pauses the stream
(`demo off`), issues the three read commands below, parses the replies,
then resumes (`demo on`). The exact reply formats are part of the parsing
contract — **do not reword these prints without updating the Studio parser**:

### `get coefficients` (`COEFF_Print`, `coefficients.c`)

```
=== Coefficients ===
Force Scale    : 300.000 N/V
Moment Scale   : 60.000 Nm/V
Knee Scale     : 27.000 deg/V
Battery Scale  : 1.410 V/V
ADC VREF       : 3.300 V
ADC Max Counts : 4095
Force Offset   : 0.000 N
Moment Offset  : 0.000 Nm
Knee Offset    : 0.000 deg
Battery Offset : 0.000 V
ADC Sample Cyc : 0 (0-7)
ADC Clock Freq : 4000000 Hz
```

No stored record → single line `Coefficients: not set`. Scales print with
`%.3f`, counts with `%.0f`. Parser keys off the labels left of each colon.

### `get thresholds` (`THR_Print`, `thresholds.c`)

```
Thresholds:
 Force: min=0.00 max=100.00 N
 Moment: min=0.00 max=20.00 Nm
 Knee: min=0.00 max=120.00 deg
 Valve: min=0.00 max=100.00 %
 Battery: min=10.50 max=13.00 V
```

Two decimals (`UART_SendFloat2`). Parser keys off `<Label>: min=<f> max=<f>`.

### `sensors` (`ADC_SensorStatus`, `adc_manager.c`)

```
=== Sensors ===
ch  raw    mV     var     state
A0 force  2048  1650     3.20 OK
A1 moment 2050  1652     3.10 OK
A2 knee    100    80     2.90 OK
A3 valve  2048  1650     0.00 FLATLINE
A4 batt   3300  2659     3.00 OK
A5 extra     0     0     0.00 STUCK-LO
faults=0x0400 (bank=0x0000)
```

Row format (C): `"%s %5u %5lu %7lu.%02lu %s"` — label, raw counts, mV,
variance ×100 with 2 decimals, state word (`OK` / `STUCK-LO` / `STUCK-HI` /
`FLATLINE`). Trailing summary `faults=0x%04X (bank=0x%04X)` carries the
per-channel bits and the bank-level `ADC_CheckStuck()` word. A5 (extra) is
reported but carries no fault bit by design.

Reply transport notes: lines end `\r\n`; each command ends with the `CMD> `
prompt. The Studio tolerates all of this — it matches labeled lines only,
so prompt fragments and binary leftovers cannot produce false matches.
