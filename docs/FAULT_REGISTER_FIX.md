# Fault Register 8→16 Bit Migration — Complete Fix Documentation

> **Author:** Jithin Sreenu

## Overview

The fault register in the telemetry protocol was upgraded from 8-bit (`uint8_t`, range 0–255) to 16-bit (`uint16_t`, range 0–65535) to support a richer fault-reporting scheme. Each bit in the 16-bit register represents a specific fault condition, allowing multiple simultaneous faults to be reported in a single telemetry packet.

This document details every change required across the firmware (STM32U585) and the PC dashboard (Electron) to complete the migration.

---

## Why the Change Was Needed

### Before (8-bit fault code)
The original fault register was a single `uint8_t` byte at offset 14 in the 25-byte telemetry packet. It used a simple enumerated scheme:

| Code | Meaning |
|------|---------|
| 0 | No fault |
| 1 | Sensor warning |
| 2 | Comm fault |
| 3 | Actuator fault |
| 4 | Critical fault |

**Problems:**
- Only one fault could be reported at a time (no bitwise OR)
- No way to distinguish which specific sensor or threshold was violated
- ADC stuck-at faults (disconnected/shorted sensor) could not be reported alongside threshold violations
- Limited to 256 possible fault states

### After (16-bit fault bitmask)
The new register is a `uint16_t` spanning bytes 14–15 with individual bit assignments:

| Bits | Mask | Meaning |
|------|------|---------|
| 0 | `0x0001` | Force exceeds maximum threshold |
| 1 | `0x0002` | Force below minimum threshold |
| 2 | `0x0004` | Force sensor fault |
| 3 | `0x0008` | Moment exceeds maximum threshold |
| 4 | `0x0010` | Moment below minimum threshold |
| 5 | `0x0020` | Knee angle exceeds maximum threshold |
| 6 | `0x0040` | Knee angle below minimum threshold |
| 7 | `0x0080` | Knee sensor fault |
| 8 | `0x0100` | Valve position exceeds maximum threshold |
| 9 | `0x0200` | Valve position below minimum threshold |
| 10 | `0x0400` | Valve sensor fault |
| 11 | `0x0800` | Battery voltage exceeds maximum threshold |
| 12 | `0x1000` | Battery voltage below minimum threshold |
| 13 | `0x2000` | Battery sensor fault |
| 14 | `0x4000` | ADC channel stuck at zero (shorted/disconnected) |
| 15 | `0x8000` | ADC channel stuck at VREF (shorted to supply) |

**Benefits:**
- Multiple faults can be reported simultaneously (OR'd together)
- Each sensor's min/max threshold has its own bit
- ADC stuck-at faults (bits 14–15) are independent of threshold violations (bits 0–13)
- The dashboard can display precise fault information

---

## Firmware Changes (STM32U585 — `STM32B-U585IIOTA02_IDEAL`)

### 1. `Core/Inc/smart_protocol.h` — Data structure

**Before:**
```c
uint8_t faultCode;  // 0–255
```

**After:**
```c
uint16_t faultCode;  // 16-bit fault register bitmask
```

The `TelemetryValues_t` struct now stores a 16-bit fault bitmask. The struct already had correct header comments showing `[14-15] Fault code uint16`.

---

### 2. `Core/Inc/thresholds.h` — Bit definitions (already correct)

All 16-bit fault bit definitions were already defined:

```c
#define STATUS_FORCE_OVER_MAX       0x0001
#define STATUS_FORCE_UNDER_MIN      0x0002
// ... through ...
#define STATUS_ADC_STUCK_ZERO       0x4000
#define STATUS_ADC_STUCK_VREF       0x8000
```

These cover bits 0–13 for per-sensor threshold violations (force, moment, knee, valve, battery × min/max) plus bits 14–15 for ADC stuck-at faults.

---

### 3. `Core/Src/smart_protocol.c` — Packet builder (already correct)

The packet builder already writes `faultCode` as 16-bit little-endian at bytes 14–15:

```c
put_u16_le(&buf[14], values->faultCode);
```

This was correct — no change needed. CRC is computed over bytes 0–22 (inclusive), which covers the new byte 15.

---

### 4. `Core/Src/adc_manager.c` — ADC stuck detection (already correct)

`ADC_CheckStuck()` already returns the proper 16-bit codes using bits 14–15:

```c
#define STATUS_ADC_STUCK_ZERO   0x4000
#define STATUS_ADC_STUCK_VREF   0x8000

uint16_t ADC_CheckStuck(void) { ... }
```

This was correct — no change needed.

---

### 5. `Core/Src/thresholds.c` — Threshold check (already correct)

`THR_CheckTelemetry()` already returns `uint16_t` and ORs individual violation bits:

```c
uint16_t THR_CheckTelemetry(const TelemetryValues_t *v)
{
    uint16_t status = 0;
    if (v->force_N < g_thresholds.force_min)
        status |= STATUS_FORCE_UNDER_MIN;
    // ... etc ...
    return status;
}
```

This was correct — no change needed.

---

### 6. `Core/Src/app_freertos.c` — Telemetry assembly (already correct)

The `DemoStreamCallback()` function properly ORs both ADC stuck and threshold check results into the 16-bit fault code:

```c
g_values.faultCode = ADC_CheckStuck();        // REAL mode only
// ...
g_values.faultCode |= THR_CheckTelemetry(&g_values);  // Both modes
```

This was correct — no change needed.

---

### 7. `Core/Src/main.c` — CLI fault commands (FIXED)

**Problem:** The CLI commands `set fault <n>` and the multi-step `data` entry mode both validated the fault code against range 0–255 and cast to `uint8_t`, truncating any value ≥ 256.

**Before (`set fault`):**
```c
else if (strncmp(cmd, "set fault ", 10) == 0)
{
    int v = atoi(&cmd[10]);
    if (v >= 0 && v <= 255)               // Wrong range
    {
        g_values.faultCode = (uint8_t)v;   // Truncates to 8 bits!
        UART_SendString("Fault code updated\r\n");
    }
    else
    {
        UART_SendString("Fault must be 0..255\r\n");
    }
}
```

**After:**
```c
else if (strncmp(cmd, "set fault ", 10) == 0)
{
    long v = atol(&cmd[10]);
    if (v >= 0 && v <= 65535)             // Correct 16-bit range
    {
        g_values.faultCode = (uint16_t)v;  // No truncation
        UART_SendString("Fault code updated\r\n");
    }
    else
    {
        UART_SendString("Fault must be 0..65535\r\n");
    }
}
```

Same fix applied to the multi-step `data` entry `MODE_WAIT_FAULT` handler (lines 438–461).

---

## PC Dashboard Changes (Electron — `prosthetic-telemetry-electron`)

### 1. `src/index.html` — Protocol field definition

**Before (line 2121):**
```javascript
fault: { offset: 14, type: 'uint8', scale: 1, unit: '' }
```

**After:**
```javascript
fault: { offset: 14, type: 'uint16', scale: 1, unit: '' }
```

This tells the JavaScript parser to read bytes 14–15 as a 16-bit little-endian value instead of just byte 14.

---

### 2. `src/index.html` — Fault label system

**Before:** A static dictionary mapping fault codes to labels:
```javascript
const FAULT_LABELS = { 0: 'Normal', 1: 'Sensor warning', 2: 'Comm fault', 3: 'Actuator fault', 4: 'Critical fault' };
```

**After:** A dynamic `decodeFault(code)` function that decodes the bitmask:
```javascript
function decodeFault(code) {
  if (code === 0) return { text: 'No faults', level: 'ok' };
  const parts = [];
  let level = 'warn';
  if (code & 0x8000) { parts.push('ADC2 stuck'); level = 'fault'; }
  if (code & 0x4000) { parts.push('ADC1 stuck'); level = 'fault'; }
  const thresholdBits = code & 0x3FFF;
  if (thresholdBits) {
    const names = ['force_min','force_max','moment_min','moment_max','knee_min','knee_max','valve_min','valve_max','batt_min','batt_max','reserved1','reserved2','reserved3','reserved4'];
    const active = [];
    for (let i = 0; i < 14; i++) { if (thresholdBits & (1 << i)) active.push(names[i]); }
    parts.push('Threshold: ' + active.join(', '));
  }
  return { text: parts.join('; ') || 'Fault 0x' + code.toString(16), level };
}
```

---

### 3. `src/index.html` — Dashboard fault display

**Before (updateDashboard function):**
```javascript
const fc = $('kpi-fault-card');
fc.classList.remove('badge-ok', 'badge-warn', 'badge-fault');
if (d.faultCode === 0) fc.classList.add('badge-ok');
else if (d.faultCode === 1) fc.classList.add('badge-warn');
else fc.classList.add('badge-fault');
$('kpi-fault').textContent = d.faultLabel;
$('kpi-fault-code').textContent = `Code ${d.faultCode}`;
```

**After:**
```javascript
const faultInfo = decodeFault(d.faultCode);
const fc = $('kpi-fault-card');
fc.classList.remove('badge-ok', 'badge-warn', 'badge-fault');
fc.classList.add(faultInfo.level === 'ok' ? 'badge-ok' : faultInfo.level === 'fault' ? 'badge-fault' : 'badge-warn');
$('kpi-fault').textContent = faultInfo.text;
$('kpi-fault-code').textContent = `0x${d.faultCode.toString(16).toUpperCase().padStart(4, '0')}`;
```

The fault alarm banner was also updated to show hex:
```javascript
$('fault-alarm-text').textContent = `Fault 0x${d.faultCode.toString(16).toUpperCase().padStart(4, '0')}: ${faultInfo.text}`;
```

---

### 4. `src/index.html` — Packet parser

**Before:**
```javascript
out.faultLabel = FAULT_LABELS[out.faultCode] || `Unknown (${out.faultCode})`;
```

**After:**
```javascript
out.faultLabel = decodeFault(out.faultCode).text;
```

---

### 5. `src/index.html` — Health display

**Before:**
```javascript
$('health-fault').value = d ? `${d.faultLabel} (${d.faultCode})` : '—';
```

**After:**
```javascript
$('health-fault').value = d ? `${d.faultLabel} (0x${d.faultCode.toString(16).toUpperCase().padStart(4, '0')})` : '—';
```

---

### 6. `src/index.html` — JSON export

**Before:**
```javascript
state_labels: STATE_LABELS, fault_labels: FAULT_LABELS,
```

**After:**
```javascript
state_labels: STATE_LABELS,
```

The old `FAULT_LABELS` dictionary was removed from the export since fault labels are now dynamically decoded. Fault codes are still exported as raw numeric values in each sample record.

---

### 7. `src/index.html` — Demo mode fault generation

**Before (demoGaitSample):**
```javascript
const fault = (Math.floor(t) % 45 === 30 && phase < 0.2) ? 1 : 0;
```

**After:**
```javascript
const fault = (Math.floor(t) % 45 === 30 && phase < 0.2) ? 0x4001 : 0;
```

The demo now generates `0x4001` (bit 14 = ADC stuck at zero + bit 0 = force over max) to exercise multiple simultaneous fault bits.

**Before (buildDemoPacket):**
```javascript
dv.setUint8(F.fault.offset, v.fault & 0xFF);
```

**After:**
```javascript
dv.setUint16(F.fault.offset, v.fault & 0xFFFF, le);
```

The demo packet builder now writes the full 16-bit fault value with proper endianness.

---

### 8. `src/index.html` — Protocol field table

**Before (HTML table, line 1796):**
```html
<tr><td style="padding:8px">fault</td><td style="padding:8px">14</td><td style="padding:8px">uint8</td><td style="padding:8px">1</td><td style="padding:8px">—</td></tr>
```

**After:**
```html
<tr><td style="padding:8px">fault</td><td style="padding:8px">14</td><td style="padding:8px">uint16</td><td style="padding:8px">1</td><td style="padding:8px">—</td></tr>
```

---

### 9. `src/index.html` — Plotly modebar suppression

While not directly related to the fault register, the Waveforms tab's Plotly charts were showing unwanted '+' (zoom/pan) icons. The chart config was reinforced:

**Before:**
```javascript
const cfg = { responsive: true, displayModeBar: false };
```

**After:**
```javascript
const cfg = { responsive: true, displayModeBar: false, displaylogo: false,
  modeBarButtonsToRemove: ['zoomIn', 'zoomOut', 'autoScale', 'resetScale', 'pan', 'zoom', 'select2d', 'lasso2d'] };
```

---

### 10. `src/index.html` — Battery chart margin

The battery chart's y2 axis (Valve %) was overlapping the chart-card border. The right margin was increased:

**Before:** `margin: { l: 50, r: 14, t: 8, b: 32 }`
**After:** `margin: { l: 50, r: 50, t: 8, b: 32 }`

---

## Protocol Byte Layout (Updated)

The 25-byte telemetry packet with the updated fault register:

| Offset | Size | Field | Type | Scale | Notes |
|--------|------|-------|------|-------|-------|
| 0 | 1 | Sync byte 1 | `uint8_t` | — | `0xAA` |
| 1 | 1 | Sync byte 2 | `uint8_t` | — | `0x55` |
| 2 | 1 | Sequence | `uint8_t` | 1 | 0–255 |
| 3–4 | 2 | Force | `int16` LE | ×100 | N |
| 5–6 | 2 | Moment | `int16` LE | ×100 | Nm |
| 7–8 | 2 | Knee angle | `int16` LE | ×100 | deg |
| 9–10 | 2 | Valve position | `uint16` LE | 1 | % |
| 11–12 | 2 | Battery voltage | `uint16` LE | ×100 | V |
| 13 | 1 | System state | `uint8_t` | 1 | 0=Idle, 1=Stance, 2=Swing, 3=Assist |
| **14–15** | **2** | **Fault code** | **`uint16` LE** | **1** | **Bitmask (see §Fault Bits)** |
| 16–22 | 7 | (reserved) | — | — | Zero-filled |
| 23–24 | 2 | CRC-16/MODBUS | `uint16` LE | — | Over bytes 0–22 |

---

## Verification Checklist

- [x] Firmware `TelemetryValues_t.faultCode` is `uint16_t`
- [x] Firmware `SmartProtocol_BuildPacket()` writes 16-bit fault at bytes 14–15
- [x] Firmware `THR_CheckTelemetry()` returns `uint16_t` bitmask
- [x] Firmware `ADC_CheckStuck()` returns `uint16_t` using bits 14–15
- [x] Firmware `app_freertos.c` OR's stuck + threshold faults into faultCode
- [x] Firmware `main.c` CLI validates fault range 0–65535 (was 0–255)
- [x] Firmware `main.c` CLI uses `(uint16_t)` cast (was `(uint8_t)`)
- [x] Dashboard `PROTOCOL.FIELDS.fault` type is `uint16`
- [x] Dashboard `decodeFault()` handles all 16 bits
- [x] Dashboard displays fault code in hex `0xXXXX`
- [x] Dashboard demo generates 16-bit fault codes
- [x] Dashboard demo packet builder uses `setUint16`
- [x] Dashboard protocol field table shows `uint16`
- [x] Documentation updated to reflect new fault scheme
