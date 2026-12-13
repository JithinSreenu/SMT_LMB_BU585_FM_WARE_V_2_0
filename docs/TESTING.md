# TESTING — Bench Test Procedures

> **Author:** Jithin Sreenu

Complete test plan for the firmware on the B-U585I-IOT02A. Order matters — run T1
first, and fix any failure before continuing.

Required equipment: USB cable, serial monitor (115200-8N1), a few jumper wires,
10 kΩ potentiometers ×3 (or a bench supply 0–3.3 V), 3.3 V USB-TTL adapter (slave
test), optionally a 3.3 kΩ/8.2 kΩ divider pair.

---

## T1 — Boot test (no sensors, nothing connected)

1. **Full power cycle** (unplug and replug USB — GPDMA flags persist across debugger
   resets; cold boot is the definitive test of the GPDMA fix).
2. Open the console. Expected: the **100 Hz telemetry stream starts immediately**
   (auto-started). Boot default is now `MODE_REAL`, so with no sensors connected the
   force/knee/battery readings are **floating-pin noise** (and may show `0x4000`
   stuck-zero if the pins happen to sit at 0 V). Type `mode demo` for a clean
   simulated gait stream where battery falls slowly from **4.20 V**.
3. `help` prints the command list. `status`/`show` respond.
4. **Failures to look for:**
   - No output at all / boot hang → likely init fault; check `Fault_Dump()` output
     (CFSR/PC printed over USART1) and the exact stage (console prints nothing until
     after `osKernelStart` — a hang before that means an init path failed).
   - Faulty values never updating → see T2/T3.
5. `demo off` stops the stream; `demo on` restarts it at 100 Hz.

## T2 — ADC pipeline test (no sensors, floating pins)

1. `mode real` — telemetry now uses the ADC path.
2. Expected: force/moment/knee/battery show **non-zero, slightly fluctuating values**
   (floating analog pins read noise, typically 1–2.5 V).
3. If all values are **exactly 0** and `faultCode` shows `0x4000` (stuck-zero), the
   ADC→DMA→FIR pipeline may be dead OR the pins truly sit at 0 V. Go to T4 to
   distinguish.

## T3 — ADC tracking test (with voltage source)

1. 10 kΩ pot across 3V3/GND, wiper → PC0.
2. `mode real`. Rotate the pot slowly.
3. Expected: force tracks 0 → ~990 N (current placeholder scale), `faultCode` = 0x0000
   while mid-scale.
4. Repeat for PC2 (knee → 0–89°) and PC4 (battery → 0–4.6 V — **only feed ≤3.3 V**,
   or use the 3.3k/8.2k divider with a real battery for a true 4.2 V reading).
5. Quick-signal test: connect a wire to PC0 and tap it to GND repeatedly → value
   should drop and recover each tap (DMA + FIR reacting, no hang).

## T4 — ADC stuck-fault test (exercises ADC_CheckStuck)

1. `mode real`.
2. Tie **all three** ADC pins (PC0/PC2/PC4) to GND → `faultCode` should show
   `0x4000` (stuck zero) within ~1 s.
3. Tie all three to **3.3 V** → `0x8000` (stuck VREF).
4. Release one channel mid-scale (pot at 1.65 V) → fault clears to 0x0000.
5. Note: `THR_CheckTelemetry` ORs threshold faults on top; with no threshold packet
   sent from the PC, only the ADC-stuck bits appear.

## T5 — Slave link test (USART2, valve data)

1. 3.3 V USB-TTL: `TTL TX → PD6` (STMOD+.2 CN2 pin 2), `TTL GND → board GND`.
2. Send a 7-byte frame. Verified test frames (angle little-endian, CRC-16/MODBUS):

| Valve | Frame (hex, send as bytes) |
|---|---|
| 0% | `A5 01 02 00 00 C8 25` |
| 10% | `A5 01 02 E8 03 C6 24` |
| 45% | `A5 01 02 94 11 66 E9` |
| 100% | `A5 01 02 10 27 85 FF` |

3. Expected: the telemetry `valve` field jumps to the frame's value **within ~1 ms
   (idle-line DMA)**; repeated identical frames keep it stable (median-of-3).
4. **Freshness test:** stop sending. Within **25 ms** the valve drops to 0 (freshness
   gate, adc_manager.c) and stays 0.
5. **Corruption test:** send a garbage byte then a valid frame — parser re-syncs on
   `A5`; the value still appears. Send `A5 01 02 94 11 00 00` (bad CRC) — value must
   NOT change.
6. **Bound test:** `A5 01 02 10 27 85 FF` (100.00%) accepted; a crafted angle > 10000
   must be rejected (bounds check).

## T6 — Console CLI + telemetry format test

1. `data` → prints the current values (force/moment/knee/valve/battery/state/fault).
2. `set force 500` → telemetry force becomes 500 N (demo-mode override).
3. Watch a raw 25-byte frame in the serial monitor (hex view): must start `AA 55`,
   end with a CRC that validates, and contain: force×100 (int16 LE), moment×100,
   knee×100, valve (u16), battery×100, state, fault. Layout in `docs/PROTOCOL.md`.
4. `mode demo` → simulated gait returns; battery falls from 4.20 V.

## T7 — Threshold test (fault bits)

1. Send the 45-byte threshold packet (see `docs/PROTOCOL.md` §4) setting
   `batt_max = 3.5`.
2. `get thresholds` / `thr` prints the limits.
3. `mode demo` — battery starts at 4.20 V > 3.5 V → `faultCode` gains bit 11
   (`0x0800`, battery over max).
4. `set batt 3.0` → bit clears.

## T8 — Slave link recovery test (error path)

1. Run T5 successfully (valve tracks).
2. While streaming, briefly short PD6 to GND repeatedly (simulated line noise) → an
   ORE/FE error flags `g_slaveLinkError`; `SLAVE_RxService()` (called every 10 ms)
   re-arms the idle-DMA.
3. Expected: link recovers automatically within ~10–50 ms — valve updates resume
   without reboot.

## T9 — Long-run stability test

1. Run `mode real` with pots set mid-scale for ≥ 1 hour.
2. Expected: stable values, no HardFault, no `Fault_Dump`, telemetry never stops.
3. Watch console for the first frame after power-on to confirm clean boot.

---

## Expected failure signatures (quick reference)

| Symptom | Likely cause | Action |
|---|---|---|
| No output at all after cold boot | Init HardFault (GPDMA/ADC) | Check Fault_Dump CFSR/PC; see EDIT_LOG.md |
| All ADC values exactly 0 + fault 0x4000 | ADC chain dead or pins at 0 V | Run T3/T4 |
| Valve always 0 | No valid frame in 25 ms | Send test frames (T5); check wiring PD6 |
| Valve stuck at old value | Frames stopped arriving | T5 freshness + T8 recovery |
| Battery reads > 4.6 V | Input > 3.3 V or wrong divider | Check divider + BATT_SCALE |
| Demo stream missing | Timer not running | `demo on`; check app_freertos.c auto-start |
| CRC errors on console frames | Baud mismatch | Confirm 115200-8N1 both ends |
