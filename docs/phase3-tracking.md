# Phase 3: sidereal tracking

Gemma's Telescope Tracker. To upload and connect: `pio run -e tracker -t upload`, then `pio device monitor -e tracker`.

**Nothing here is verified on the mount.** The gearing figures came from you, and the 100-tooth
figure is a forum value, not a Sky-Watcher specification. The working is set out below so you
can check it.

## Inputs and assumptions

| Quantity | Value | Source / status |
| --- | --- | --- |
| RA worm wheel | 100 teeth | Forum figure for the EQ2. **Not confirmed.** |
| Worm starts | 1 | Typical. **Check the worm has a single thread.** |
| Belt / pulley reduction | 1 (direct drive, flexible coupler) | Your plan. A 20T→60T GT2 belt would be 3. |
| Motor full steps per revolution | 200 | Confirmed by the Phase 2 encoder check |
| Microsteps | 256 | Set by the firmware over UART |
| Sidereal day | 86 164.09 s | Your figure |

The microstepping in your notes (16 with an A4988, 32 with a DRV8825, set by jumpers) doesn't
apply to this board. The TMC2209 microstep setting is written over UART by the firmware, and
SW1 only sets the UART address.

## Working

1. **Steps per RA revolution** = 200 × 256 × (100 / 1) × 1 = **5 120 000**.
2. **Step rate** = 5 120 000 / 86 164.09 s = **59.4215 Hz**, one microstep every 16 828.9 µs.
3. **Resolution:** one microstep = 1 296 000″ / 5 120 000 = **0.253″** on the RA axis. As a
   check, 15.041″/s ÷ 0.253″ = 59.4 Hz, which agrees.
4. **Motor speed:** 100 turns per sidereal day = 0.0696 rpm, so one worm turn every 861.6 s
   (about 14.4 min). Periodic error from the worm repeats on this period.
5. **With the 3:1 belt:** 15 360 000 steps/rev = 178.26 Hz, 0.084″ per microstep.
6. **Rate error to arc:** an error of 1 ppm in rate is 1 296 000″ × (86 400 / 86 164.09) × 10⁻⁶
   = **1.3″ per day**.

The firmware recalculates all of this from the constants at the top of `src/tracker/main.cpp`
and prints it with the `rate` command.

## Why timer-driven stepping and not AccelStepper

**AccelStepper `runSpeed()`** steps when `micros()` shows the interval has passed.
- **The interval is a whole number of microseconds:** 16 828.92 µs becomes 16 828 µs, so the
  rate runs **55 ppm fast**. That's about 71″ per day before any other effect.
- **Late steps aren't caught up.** Each step is timed from when the previous one actually
  happened, so every late poll (Wi-Fi, console, OLED, flash writes) pushes all later steps
  back. The error builds up over hours rather than averaging out.
- **Advantages:** it's simple and it's already used in Phase 2.

**Hardware timer with a phase accumulator** (what `tracker` uses):
- **How it works:** a 40 kHz timer interrupt adds a fixed 32-bit increment each tick, and each
  overflow is one microstep. The increment is (rate / 40 000) × 2³² = 6 380 335.6, which
  rounds to 6 380 336.
- **Rounding error:** **0.1 ppm**, about 0.13″ per day.
- **Jitter:** one tick, 25 µs, against a step period of 16.8 ms. Late code elsewhere can't
  accumulate into the rate, because the count comes from the timer clock.
- **Accuracy then rests on the ESP32's 40 MHz crystal.** Modules are typically specified at
  ±10 ppm, which would be up to about ±13″ per day. That's typical, not measured on this board.
  The `trim <ppm>` command corrects it once measured.
- **Interrupt load:** 40 000 interrupts a second, a small but constant CPU load.
- **No stall during flash operations:** the interrupt runs from IRAM, so it keeps going while
  the flash is busy. During a Wi-Fi update the driver is switched off anyway.
- **Double-edge stepping:** the TMC2209 is set to step on both STEP edges (`dedge`), so one
  overflow gives one toggle and one step. The maximum is 40 000 steps/s, which is ×673
  sidereal. Slews are capped at ×128.

In practice, an EQ2's periodic error and the polar alignment error will probably be much
larger than any of these rate errors. That's typical, not measured on this mount.

## Checking the rate and gearing on the mount

1. **Count the teeth or confirm the ratio:**
   1. `track`, then `slew 128`.
   2. Time one full turn of the worm shaft: at ×129 it should take 861.6 / 129 = 6.68 s.
   3. Then check the RA axis moves 3.6° per worm turn, using the setting circle, over several
      turns.
   4. If it moves 3.75°, the wheel has 96 teeth. If it moves 2.77°, it has 130.
2. **Engine check:** `track` for a few minutes. Then `status` should show the step count
   rising at about 59.42 a second, and an RA error of a few arcseconds at most.
3. **On the sky:** track a star at high magnification for 10–20 minutes. Steady drift in RA
   after careful polar alignment points to a rate error. Trim it with `trim <ppm>`: if the
   star drifts *east* by D″ in T seconds, the needed trim is about +(D / 15.041 T) × 10⁶ ppm
   (the sign depends on which way `dir` is set).
4. **Direction:** if tracking makes the star run away twice as fast, type `dir` (hemisphere or
   mounting side).

### Bench results (2026-12-20)

**First run: sign bug.** The encoder saw the motor turn at the right speed but the opposite
way to the step count. The ISR counted forward steps with DIR low, while Phase 2 (AccelStepper)
used DIR high. The ISR now uses DIR high for forward. The physical tracking direction still has
to be set with `dir` on the sky.

**After the fix:** 120 s of tracking gave 7166 steps.
- **Step rate:** 59.4267 Hz measured against 59.4215 Hz expected, a difference of +88 ppm. The
  timing came from the PC over Wi-Fi, which only resolves to about ±0.1 %, so this confirms the
  rate is right to that level only. It says nothing about the crystal's ppm error, which needs
  a longer or external reference (on the sky, or NTP).
- **Missed steps:** none. The RA error stayed within −7.6″ to +2.7″, which is about 0.2° of
  motor shaft: the rotor settling when the driver switched on, plus encoder noise.

## Controls (Gemma's Telescope Tracker)

The buttons are labelled **A** (top, NEXT), **B** (middle, ENTER) and **C** (bottom, MENU).

| Input | Action |
| --- | --- |
| Power on / reset | Start-up animation: stars, a shooting star, "Gemma's Telescope Tracker", then a heart and "Love Ben". Any button skips it. |
| B tap | Start / pause tracking ("Following the stars" or "Paused") |
| A or C hold | Nudge the view one way or the other while held, on top of tracking, ramped |
| A tap | Nudge speed: gentle (×2), slow (×8), fast (×32), zoom (×128 sidereal) |
| C tap | Tips 1–5 (Polaris, B, A/C, nudge speed, "Clear skies Gemma!"); returns after 10 s |
| No press for 60 s | Screen dims for night vision. The next press only wakes it. |
| RST with C held | OTA recovery mode (unchanged) |

On a driver fault the screen shows "Oops! The motor stopped. Ask Ben for help"; the details are
on the console. The Polaris tip assumes the Northern Hemisphere.

Console commands (for Ben): `track`, `stop`, `on`, `off`, `slew <N>`, `dir`, `trim <ppm>`,
`rate`, `status`, `zero`, `watch`, `help`. The missed-step check (RA arcseconds) is on
`status` only.

## Known limitations

- **The trim isn't saved.** It resets to 0 on reboot. Saving it to flash (NVS) is a small
  addition once you've measured a value worth keeping.
- **One microstep is skipped when the direction reverses** (0.25″). This only happens at the
  start of a reverse slew.
- **The encoder sits on the motor shaft**, so it catches missed steps but can't see
  worm-gear periodic error.
