# CONNECTIONS — Complete Wiring Reference

> **Author:** Jithin Sreenu

Board: **ST B-U585I-IOT02A Discovery kit** (reference manual UM2839).
All sensor inputs are **0–3.3 V** (ADC VREF = 3.3 V). All logic is 3.3 V.

---

## 1. System overview

```
                  ┌────────────────────────────────────┐
  USB-C / USB ────► B-U585I-IOT02A (ST-LINK = power    │
  ST-LINK USB ────► + flash + VCP console)             │
                  │                                    │
  Load cell 1 ────► PC0 (force,    ADC1_IN1,  CN17 A0) │
  Load cell 2/Mom ► PC2 (moment,   ADC1_IN3,  CN17 A1) │
  Knee sensor A ──► PC4 (knee,     ADC1_IN13, CN17 A2) │
  Valve backup ───► PC5 (valve,    ADC1_IN14, CN17 A3) │
  Batt divider ───► PA7 (battery,  ADC1_IN12, CN17 A4) │
  Extra / Knee B ─► PB0 (extra/KB, ADC1_IN15, CN17 A5) │
  Slave TX ───────► PD9 (USART3 RX)                    │
  Slave RX  ◄────── PD8 (USART3 TX)                    │
  Console    ◄────► PA9/PA10 (USART1) 115200-8N1       │
                  └────────────────────────────────────┘
```

## 2. Physical pin locations on the board

| Firmware function | MCU pin | Where to connect on the board |
|---|---|---|
| Force / Cell 1 ADC (`ADC1_IN1`) | PC0 | Arduino header **CN17 pin A0** |
| Moment / Cell 2 ADC (`ADC1_IN3`) | PC2 | Arduino header **CN17 pin A1** |
| Knee A ADC (`ADC1_IN13`) | PC4 | Arduino header **CN17 pin A2** |
| Analog Valve Backup (`ADC1_IN14`) | PC5 | Arduino header **CN17 pin A3** |
| Battery ADC (`ADC1_IN12`) | PA7 | Arduino header **CN17 pin A4** |
| Extra / Dual Knee B (`ADC1_IN15`) | PB0 | Arduino header **CN17 pin A5** |
| GND (sensors) | GND | Arduino header **CN17** (any GND pin) |
| Console TX | PA9 | ST-LINK VCP (on-board) or USB-TTL RX |
| Console RX | PA10 | ST-LINK VCP (on-board) or USB-TTL TX |
| Slave TX (master → slave) | PD8 | **USART3_TX** (`115200-8N1`) |
| Slave RX (slave → master) | PD9 | **USART3_RX** (`115200-8N1`) |
| Status LEDs | PH6 / PH7 | On-board Red (`PH6`) / Green (`PH7`), active-low |
| 3.3 V rail (pots, amp) | 3V3 | Arduino header CN17 pin 4 |

> The three analog inputs are the **Arduino A0/A1/A2** pins on header **CN17**
> (MCU pins PC0/PC2/PC4 = ADC1_IN1/IN3/IN5 — see `adc_manager.h` and the `.ioc`).
> Earlier revisions wired these to the STMOD+ CN3 connector on PA0/PA1/PA3;
> that mapping is no longer used. The STMOD+ labels are standard board names;
> the MCU functions are what the firmware configures.

## 3. Serial console (USART1)

| Item | Value |
|---|---|
| Peripherals | USART1 (PCLK2 = 160 MHz) |
| Pins | PA9 = TX, PA10 = RX (AF7) |
| Settings | 115200, 8 data bits, 1 stop bit, no parity (8N1) |
| Logic level | 3.3 V |

- Preferred: the board's **ST-LINK Virtual COM port** (if your board revision wires it to
  USART1). Open it in a serial monitor at 115200-8N1.
- Fallback: 3.3 V USB-TTL adapter → `PA9 → USB-TTL RX`, `PA10 → USB-TTL TX`,
  `USB-TTL GND → board GND`.

## 4. Slave link (`USART3`)

| Item | Value |
|---|---|
| Peripherals | USART3 (`PD8 TX / PD9 RX`, AF7) |
| Settings | 115200, 8N1 |
| Protocol | Multi-packet `0xA5` (`0x01/0x02/0x03/0x05/0x10`, see `docs/PROTOCOL.md`) |

```
Slave board           Master (B-U585I-IOT02A)
  TX ────────────────► PD9 (USART3_RX)
  RX ◄──────────────── PD8 (USART3_TX)
  GND ──────────────── GND
```

To bench-test without the slave: 3.3 V USB-TTL → `TTL TX → PD9`, `TTL GND → board GND`,
and send the 7-byte test frames from `docs/PROTOCOL.md`.

## 5. Sensors

### 5.1 Force — load cell (PC0)

A bare load cell is a Wheatstone bridge with **mV-level output** — it needs an
**instrumentation amplifier** before PC0:

```
Load cell ──► INA122/AD620/INA333 ──► PC0 (0–3.3 V, single-ended)
Bridge excitation: 4.2 V rail (or 3.3 V) — battery source is max 4.2 V
Typical: 2 mV/V cell × 4.2 V = 8.4 mV full-scale → gain ≈ 390 for 3.3 V out
```

### 5.2 Knee angle (PC2)

Any 0–3.3 V analog source (potentiometer, Hall encoder output, gyro filter output).
A 10 kΩ pot across 3V3/GND with wiper → PC2 is the standard bench setup.

### 5.3 Battery (PC4)

The battery channel expects **0–3.3 V at the pin**. Battery source is **max 4.2 V**
(single Li-ion/LiPo), so use a divider:

```
4.2 V battery ──┬── R1 3.3 kΩ ──┬── PC4        pin = 4.2 × 8.2k/(3.3k+8.2k) ≈ 2.99 V
                │               │              BATT_SCALE = 1.41 (firmware)
               GND ── R2 8.2 kΩ ┘
```

| Battery voltage | Pin voltage | Telemetry shows |
|---|---|---|
| 3.0 V (empty) | 2.14 V | ~3.0 V |
| 3.7 V | 2.64 V | ~3.7 V |
| 4.2 V (full) | 2.99 V | ~4.2 V |

**Never apply more than 3.3 V to PC4** (or any ADC pin).

## 6. Power

- The board runs from **one USB cable** (ST-LINK USB, 5 V) — that is the only supply
  needed for bench work.
- The final system battery is **max 4.2 V** (single cell). The ADC reference stays
  3.3 V; sensors are scaled to the 0–3.3 V window.
- All sensor wiring shares the board **GND**.

## 7. Board configuration cautions (UM2839)

- The firmware **does** use **Arduino header A0/A1/A2** on connector **CN17**
  (MCU pins **PC0/PC2/PC4** = ADC1_IN1/IN3/IN5) for force / knee / battery.
  Keep those pins free of other shields that drive them.
- **No sub-GHz (SPSGRF) module** mounted in the wireless socket: PA0 and PA3 are
  stubbed to that socket (`WRLS.WKUP_B`, `WRLS.UART4_TX`); a mounted module drives
  them — but the firmware no longer reads PA0/PA1/PA3, so this does not affect the
  ADC channels.
- **Pmod connector (CN4) and STMod+ (CN3) share signals** — never use both at once
  (UM2839 §7.12-7.13).
- The Arduino header analog pins A0–A5 are independent of the STMod+ UART/SPI
  switch (PH13); using A0/A1/A2 as ADC inputs is unaffected.
