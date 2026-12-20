# Phase 1: diagnosing the clicking motor

Reference: LilyGO T-Motor repo at commit `a867ce9` (2026-08-10). Schematic and TMC2209
datasheet copies are in `docs/reference/`. Anything below marked **check** is my reading of
the vendor files and hasn't been confirmed on the board.

## 1. What the factory firmware actually does

### The UART configuration never reaches the driver

`factory.ino` uses `DRIVER_ADDRESS 0b00`. On this board, MS1/MS2 come from DIP switch **SW1**
with 100 k pull-ups to 3.3 V (RW1/RW2). With both switches off, the address is **0b11**, which
is the address the vendor's own `tmc2209` log finds. So every UART write in `motor_init()` goes
to a node that doesn't exist and is silently dropped:

| Intended (code) | Applied? |
| --- | --- |
| `rms_current(2000)` (2 A RMS) | No |
| `microsteps(16)` | No (the pins give 1/16 anyway) |
| `toff(5)`, `ihold(1)`, `pdn_disable(true)` | No |
| `en_spreadCycle(true)`, `pwm_autoscale(true)` | No |

You can confirm this on your board. The factory sketch prints `TMC2209 IOIN : 0X0` at boot if
the read failed.

### So the driver runs standalone on its power-on defaults (check)

- **Microsteps: 1/16**, from MS1 = MS2 = high.
- **Chopper: spreadCycle.** The SPREAD pin (GPIO4) is driven high and the OTP default is
  `en_spreadCycle = 0`. The SPREAD pin inverts that bit, so the result is spreadCycle.
  (Had the UART write worked, `en_spreadCycle = 1` XOR SPREAD high would have given
  *stealthChop*: the opposite of what the code reads as. See GCONF in the datasheet.)
- **Run current:** IRUN = 31, scaled by the VREF pin (`I_scale_analog = 1` by default). I
  couldn't read the VREF network reliably from the schematic, so the actual current is unknown.
- **Standstill current: full.** PDN_UART idles high (it's tied to the ESP32 TX), which in
  standalone mode disables automatic standstill current reduction. The motor gets warm while
  holding.

### Motion

- The speed starts at **0**, so the motor just holds until you press a button.
- **NEXT** (GPIO36) adds 1440 µsteps/s, **ENTER** (GPIO34) subtracts 1440 µsteps/s and
  **MENU** (GPIO35) stops.
- At 1/16 on a 200-step motor, one press is 1440 / 3200 = **0.45 rev/s (27 rpm)**. The cap is
  14 400 µsteps/s = **4.5 rev/s (270 rpm)**.
- **There is no ramp.** `loop()` calls `runSpeed()`, which jumps straight to the new speed, and
  the `setAcceleration()` value is never used. Each press is an instant speed step.

### Closed loop

There isn't one. The MT6816 is only read for the OLED: a raw count from 0 to 16383, plus an
"r/s" figure. That figure is really degrees moved per 100 ms × 0.1, so ignore it.

### Other behaviour

- A Wi-Fi task tries to join the vendor's hard-coded network, then prints dots forever. That
  doesn't affect the motor. (That's why this sketch isn't copied into the project.)
- GPIO25/32/33 (the opto-isolated external STEP/DIR/EN inputs) are blinked once at start-up.

### Board current limits (check)

- R7/R8, the BRA/BRB sense resistors, are marked **120 mΩ** on the schematic. All the LilyGO
  code assumes 0.11 Ω. R1 is also labelled 110 mΩ, so read the markings on the two sense
  resistors beside the driver (`R120` or `R110`).
- With `vsense = 0` and CS = 31, Irms(max) ≈ 0.325 V / (Rsense + 0.02 Ω) / √2:
  - 0.12 Ω gives ≈ 1.64 A RMS
  - 0.11 Ω gives ≈ 1.77 A RMS
- The factory's "2000 mA" request is therefore beyond what the board can deliver. TMCStepper
  would clamp it to the maximum.
- If the firmware assumes 0.11 Ω but the board has 0.12 Ω, the real current is about 7 % *below*
  the requested value, which errs on the safe side.

## 2. Does the demo suit a printer NEMA17? (judgement, not verified)

- **Speed:** the first press (27 rpm) is gentle enough for a healthy motor to start from rest.
  After about 4–5 presses, an instant step change with no ramp can exceed the motor's pull-in
  speed at 12 V, especially in spreadCycle with untuned defaults. It will then stall and buzz.
- **Current:** this is unknown in standalone mode (it depends on VREF), and there's no
  standstill reduction. Printer NEMA17s vary widely (roughly 0.8–2.0 A rated). Phase 2 sets
  the current explicitly from your motor's rating.
- **Clicking with no button pressed:** if the motor clicks and vibrates before you've pressed
  NEXT, the firmware isn't commanding any steps. Suspect wiring (below) or the supply.

## 3. Confirm the coil pairs with a meter

**Never plug or unplug the motor with 9–12 V applied.** A TMC2209 can be destroyed by the
inductive spike.

From the schematic, the board's 4-pin MOTOR1 connector is:

| Board pin | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- |
| Driver output | OB2 | OB1 | OA1 | OA2 |
| Coil | B | B | A | A |

So **pins 1+2 must be one coil and pins 3+4 the other.**

1. Power off and unplug the motor cable from the board.
2. Set the meter to its lowest resistance range. Short the probes and note the lead resistance
   (often 0.2–0.5 Ω) to subtract.
3. On the **board end of the cable**, measure:
   - 1–2: should read a coil, typically about 1–4 Ω for a printer NEMA17
   - 3–4: should read a coil, roughly equal to 1–2 (within about 10 %)
   - 1–3, 1–4, 2–3 and 2–4: should all read **open** (OL)
4. If the coils are on other pins, the pairs are crossed. That's the classic cause of
   click-and-vibrate. Move the wires in the board-end housing so the pairs sit on 1+2 and 3+4:
   - coils on 1+3 and 2+4: swap the wires in positions 2 and 3
   - coils on 1+4 and 2+3: swap the wires in positions 2 and 4

   Then re-measure.
5. If either coil reads open or much higher than the other, there's a broken wire or crimp,
   or a failed winding. Check at the motor's own socket to tell cable from motor.
6. No meter? Twist two wires together and turn the shaft by hand. If it gets noticeably
   stiffer, those two wires are one coil.

Polarity *within* a coil only sets the direction, so swapping 1↔2 or 3↔4 is harmless.

## 4. TMC2209 UART link test

Build and upload, then open the monitor (Run button: `pio run -e tmc2209_test -t upload -t monitor`):

1. With power off, **unplug the motor** for this test. The driver holds at standstill current
   until the sketch writes `toff = 0`, and if the link fails it never does.
2. Set SW1 both **off** (address 0b11). The sketch scans all four addresses anyway.
3. **Connect a USB-serial adapter.** The board has no USB port. You program it through the
   2.54 mm P3 header (TX, RX, IO0, EN, GND, VDD) with a **3.3 V logic** USB-serial adapter
   (CP2102, CH340 or FTDI).
   - Wire adapter TX to board RX, adapter RX to board TX, and GND to GND.
   - **Leave VDD unconnected** while the board is on 9–12 V. Its own regulator powers the
     3.3 V rail, and feeding that rail from the adapter as well back-feeds two supplies.
   - Connect EN and IO0 only if the adapter has auto-reset (DTR/RTS). Otherwise use the
     on-board IO0 and RST buttons.
4. Apply 9–12 V to the 6-pin JST V+/GND, then upload. If the upload doesn't start, hold IO0,
   tap RST, release IO0 and retry.
5. Press RESET once VM is on. The address scan runs only once, at boot.

**Pass:** `Address 0b11: ... VERSION=0x21 ... FOUND`, then repeated `VERSION: 0x21 OK`, an
`IFCNT` that keeps increasing, and `Result: PASS`.

### If every address reads `VERSION=0x0`

1. **Motor supply:** measure 9–12 V at the JST V+/GND on the board. The red LED1 runs from the
   TMC2209's internal 5 V regulator, so if it's off, the driver isn't powered.
2. **Common ground:** the PSU negative must go to the JST GND. A floating supply with only the
   USB ground connected won't work.
3. **Boot order:** VM must be up before the scan. Apply 12 V, then press RESET.
4. **`UART_RX idle level`** in the log should be `HIGH`. `LOW` means PDN_UART is being pulled
   down: look for a short or a solder bridge near R9 or the driver.
5. **Wiring:** GPIO27 → R9 (1 kΩ) → PDN_UART, and GPIO26 direct to PDN_UART. Check continuity
   with the board unpowered.
6. **Address:** if the device is found at an address other than 0b11, SW1 isn't where you
   think it is. Use the reported address.
7. **Still 0x0 with all of the above good?** Suspect the driver itself, for example from an
   earlier hot-plug of the motor.

Once this passes and the coils check out, Phase 2 sets the current explicitly over UART.
