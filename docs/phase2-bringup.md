# Phase 2: bring-up sketch

`pio run -e bringup -t upload` (Wi-Fi), then `pio device monitor -e bringup`.

## Driver settings and working (not verified on the motor)

| Setting | Value | Why |
| --- | --- | --- |
| Run current | 600 mA RMS requested | Agreed starting value. The motor's rating is unknown (old printer NEMA17, 1.8 Ω per coil). |
| Hold current | 50 % of run | Reduces heat at standstill |
| Current reference | Internal (`I_scale_analog = 0`) | Makes the current independent of the board's VREF trimmer |
| Microsteps | 1/16 from the register (`mstep_reg_select = 1`) | Changeable with `m <n>` when stopped |
| Chopper | stealthChop (`en_spreadCycle = 0`, SPREAD pin low) | The SPREAD pin inverts the register bit, so it's held low to leave the register in control |
| Sense resistor in firmware | 0.11 Ω | The schematic shows 0.12 Ω. Assuming 0.11 Ω errs low (see below). |

How the 600 mA request becomes a current setting (TMCStepper's formula, Rsense + 0.02 Ω for the
internal resistance):

1. Coarse scale (`vsense = 0`): CS = 32·√2·0.6·0.13/0.325 − 1 = 9.9, which truncates to 9.
   That's below 16, so the library switches to the fine scale.
2. Fine scale (`vsense = 1`): CS = 32·√2·0.6·0.13/0.180 − 1 = 18.6, which truncates to 18.
3. Run current: (18 + 1)/32 × 0.180 V / 0.13 Ω / √2 = **0.58 A RMS** if the board has 0.11 Ω,
   or 0.54 A RMS if it has 0.12 Ω.
4. Hold current: CS 9, so (9 + 1)/32 × 0.180 / 0.13 / √2 ≈ 0.31 A RMS.
5. Coil heat at the run current: 2 × 0.58² × 1.8 Ω ≈ **1.2 W**.

On the board (2026-12-20), the driver read back `run 581 mA RMS, vsense 1`, which matches step 3.

The firmware has no command for changing the current. Changing it means editing
`RUN_CURRENT_MA` in `src/bringup/main.cpp`, which is deliberate.

## Encoder: needs a magnet

The MT6816 reads a **diametrically magnetised** disc magnet on the end of the motor shaft,
centred over the chip, typically 1–3 mm away. On the first run it reported `NO MAGNET`, and the
angle drifted with the motor still. Most printer NEMA17s only have a shaft on the front, so
there's nothing on the back for the board to read. The options are:

- a motor with a rear shaft (dual-shaft NEMA17), with the magnet glued to it and the board
  mounted on the back;
- mounting the board, or the chip, so it faces a magnet on the front shaft or on the worm
  shaft.

Until a magnet is in place, ignore the encoder readings. The motion tests below still work by
eye.

## Test procedure

Start with the motor clamped down, and a strip of tape on the shaft as a pointer.

1. `driver`: check the run current reads about 581 mA and there are no fault flags. If
   `open-load-A` or `open-load-B` appears **while the motor is running**, suspect the wiring.
   (Open-load can also appear at standstill or low speed, which is harmless.)
2. `on`: the motor should hold, quietly and firmly. `off` releases it.
3. `s 1`: 1 rpm, so the pointer should turn once per minute, smoothly and silently. Then `stop`.
4. `s -5`, then `r`: 5 rpm in each direction, with smooth ramps between them.
5. `s 30`, then `s 60`: listen for rough patches or resonance, and check it doesn't stall.
6. **One-revolution check (once the encoder works):**
   1. `zero`, then `s 6`.
   2. Wait about 10 s (one revolution), then `stop` and `status`.
   3. `commanded` and `encoder` should agree to within about 1°. If `encoder` reads
      −`commanded`, type `invert` and repeat.
   4. If the encoder shows half the commanded angle, the motor is 0.9° (400 steps), not the
      assumed 200: change `MOTOR_FULL_STEPS`.
   **Result (2026-12-20, magnet fitted, motor unloaded):**
   - It ran 449.55° commanded against 448.81° measured.
   - The offset was −0.90° straight after `on`, when the rotor settles onto the driver's
     microstep position. After 1.25 revolutions it was −0.74°, so the net drift was 0.16°,
     well under one full step (1.8°). No lost steps.
   - The encoder counts the same way as the steps, and 200 full steps per revolution is
     confirmed.
   - Mid-run, one sample was −3.5° off near 200° of rotation. It could be a single glitch, or
     a once-per-turn encoder error from an off-centre magnet. That isn't confirmed yet: a slow
     sweep would show which.
7. **Heat soak:** run `s 2` for 30 minutes and check the motor case is warm but not hot, and
   the driver shows no `overtemp-warning`.

If the motor misses steps under the mount's real load, the current can go up in 0.1 A steps,
each one agreed first.

## Commands

`on`, `off`, `s <rpm>`, `r`, `stop`, `zero`, `invert`, `m <8..256>`, `mode stealth|spread`,
`status`, `driver`, `watch` (status every second), `help`. Speeds are at the motor shaft,
limited to 60 rpm, and ramped at 20 rpm/s.

**Faults:** overtemperature or a short sets the driver to disabled straight away.
