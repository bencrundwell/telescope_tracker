# Phase 3: sidereal tracking

Gemma's Telescope Tracker. To upload and connect: `pio run -e tracker -t upload`, then `pio device monitor -e tracker`.

**Status (2026-12-30):** the motor turns the mount through the printed 4:1 gears in
[hardware/gears](../hardware/gears/README.md), but the tracking rate is far off. See
[tracking-rate-problem.md](tracking-rate-problem.md). The working is set out below so you can check it.

## Inputs and assumptions

| Quantity | Value | Source / status |
| --- | --- | --- |
| RA worm wheel | 144 teeth | Measured: 10 worm turns moved the RA setting circle 1 h 40 m (24 h ÷ 10 min per turn). |
| Worm starts | 1 | Typical. **Check the worm has a single thread.** |
| Gears between motor and worm | 4 (printed, 12 teeth to 48) | From the gear design. The app calls this **Belt ratio**. 4 is the firmware's default. |
| Motor full steps per revolution | 200 | Confirmed by the Phase 2 encoder check |
| Microsteps | 256 | Set by the firmware over UART |
| Run current | 700 mA RMS requested by default (673 mA expected) | Raised from 600 mA after skipped steps on the mount. Adjustable in the app, and set to 1200 mA on the tracker when last checked (2026-12-30). Motor rating unknown. |
| Sidereal day | 86 164.09 s | Your figure |

The microstepping in your notes (16 with an A4988, 32 with a DRV8825, set by jumpers) doesn't
apply to this board. The TMC2209 microstep setting is written over UART by the firmware, and
SW1 only sets the UART address.

## Working

1. **Steps per RA revolution** = 200 × 256 × (144 / 1) × 4 = **29 491 200**.
2. **Step rate** = 29 491 200 / 86 164.09 s = **342.268 Hz**, one microstep every 2 921.7 µs.
3. **Resolution:** one microstep = 1 296 000″ / 29 491 200 = **0.0439″** on the RA axis. As a
   check, 15.041″/s ÷ 0.0439″ = 342 Hz, which agrees.
4. **Motor speed:** 144 worm turns and 576 motor turns per sidereal day, so the motor runs at 0.401 rpm and
   the worm turns once every 598.4 s (about 10 min). Periodic error from the worm repeats on this period.
5. **Direct drive, for comparison:** 7 372 800 steps/rev = 85.567 Hz, 0.176″ per microstep.
6. **Rate error to arc:** an error of 1 ppm in rate is 1 296 000″ × (86 400 / 86 164.09) × 10⁻⁶
   = **1.3″ per day**.

The firmware recalculates all of this from the constants at the top of `src/tracker/main.cpp`
and prints it with the `rate` command.

## Why timer-driven stepping and not AccelStepper

**AccelStepper `runSpeed()`** steps when `micros()` shows the interval has passed.
- **The interval is a whole number of microseconds:** 2 921.69 µs becomes 2 921 µs, so the
  rate runs **236 ppm fast**. That's about 306″ per day before any other effect.
- **Late steps aren't caught up.** Each step is timed from when the previous one actually
  happened, so every late poll (Wi-Fi, console, OLED, flash writes) pushes all later steps
  back. The error builds up over hours rather than averaging out.
- **Advantages:** it's simple and it's already used in Phase 2.

**Hardware timer with a phase accumulator** (what `tracker` uses):
- **How it works:** a 40 kHz timer interrupt adds a fixed 32-bit increment each tick, and each
  overflow is one microstep. The increment is (rate / 40 000) × 2³² = 36 750 733.26, which
  rounds to 36 750 733.
- **Rounding error:** **0.007 ppm**, about 0.01″ per day.
- **Jitter:** one tick, 25 µs, against a step period of 2.9 ms. Late code elsewhere can't
  accumulate into the rate, because the count comes from the timer clock.
- **Accuracy then rests on the ESP32's 40 MHz crystal.** Modules are typically specified at
  ±10 ppm, which would be up to about ±13″ per day. That's typical, not measured on this board.
  The `trim <ppm>` command corrects it once measured.
- **Interrupt load:** 40 000 interrupts a second, a small but constant CPU load.
- **No stall during flash operations:** the interrupt runs from IRAM, so it keeps going while
  the flash is busy. During a Wi-Fi update the driver is switched off anyway.
- **Double-edge stepping:** the TMC2209 is set to step on both STEP edges (`dedge`), so one
  overflow gives one toggle and one step. The maximum is 40 000 steps/s, which is ×117
  sidereal with the 4:1 gears. Nudges are held to 80 % of that, so the fastest is about ×93, not ×128.

In practice, an EQ2's periodic error and the polar alignment error will probably be much
larger than any of these rate errors. That's typical, not measured on this mount.

## Checking the rate and gearing on the mount

1. **Confirm the ratio:**
   1. `track` in Stars mode, without nudging, and mark the big gear.
   2. Time one full turn of it: it should take 598 s, just under 10 minutes. About 479 s means Belt ratio
      is set to 5 instead of 4.
   3. Then check the RA axis moves 2.5° (10 min on the setting circle) per worm turn, over several turns.
2. **Engine check:** `track` for a few minutes. Then `status` should show the step count
   rising at about 342.3 a second, and an RA error of a few arcseconds at most.
3. **On the sky:** track a star at high magnification for 10–20 minutes. Steady drift in RA
   after careful polar alignment points to a rate error. Trim it with `trim <ppm>`: if the
   star drifts *east* by D″ in T seconds, the needed trim is about +(D / 15.041 T) × 10⁶ ppm
   (the sign depends on which way `dir` is set).
4. **Direction:** if tracking makes the star run away twice as fast, flip it on the
   Direction page (tap `>>` until it appears, then hold B) or type `dir`. It's saved.

### Bench results (2026-12-20)

These were run with the gearing set to 100 teeth and direct drive, so the expected rate was 59.42 Hz.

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

The buttons are labelled **`<<`** (GPIO35), **B** with a recycling-arrows symbol (GPIO34,
start/pause) and **`>>`** (GPIO36). `<<` is GPIO35, the reverse of the LilyGO pin diagram's top/bottom
order, so the firmware names the buttons by their labels. On screen, B's symbol is a 9×8 bitmap
downscaled from Benjam's reference image.

| Input | Action |
| --- | --- |
| Power on / reset | Start-up animation: stars, a shooting star, "Gemma's Telescope Tracker", then a heart and "Love Benjam". Any button skips it. |
| B tap | Start / pause tracking ("Following the stars" or "Paused"). Pausing switches the motor off so the telescope can be moved by hand |
| `<<` hold / `>>` hold | Nudge the view that way while held, on top of tracking, ramped |
| `<<` tap | Nudge speed: gentle (×2), slow (×8), fast (×32), zoom (×128 sidereal) |
| `>>` tap | Pages, in order: **Following** (Stars / Moon), **Phone** (how to open the app), **Direction**, then tips 1–5. Returns after 20 s (30 s on Phone, 10 s on tips). |
| B hold, on the Following page | Switch between Stars and Moon. Saved in flash. |
| B hold, on the Direction page | Flip the tracking direction (Normal ↔ Reversed). Saved in flash. |
| No press for 60 s | Screen dims for night vision. The next press only wakes it. |
| RST with `<<` held | OTA recovery mode (driver off, waits for a Wi-Fi upload) |

Setting the direction on the sky: start tracking on a star. If it drifts away faster than it
does with tracking paused, go to the Direction page and hold B.

On a driver fault the screen shows "Oops! The motor stopped. Ask Benjam"; the details are
on the console. The Polaris tip assumes the Northern Hemisphere.

Console commands (for Benjam): `track`, `stop`, `toggle`, `on`, `off`, `slew <N>`, `mode stars|moon`, `planet <name> <rate>`,
`speed <0-3>`, `dir [normal|reversed]`, `trim <ppm>`, `cal start|finish|apply|cancel`,
`set teeth|starts|belt|motor <v>`, `defaults`, `rate`, `status`, `zero`, `watch`, `oled`, `help`.
Everything marked saved survives power-off. The missed-step check (RA arcseconds) is on `status`
only.

`on` keeps the motor holding while paused, until `off` or the next start or pause. `torque [normal|high]` switches the motor mode.

## Moon mode

The Moon moves east against the stars by one turn per sidereal month (27.321661 days), so its
mean tracking rate is:

    sidereal x (1 - sidereal day / sidereal month)
    = 1 - 86164.09 / (27.321661 x 86400) = 1 - 0.036501 = x0.963499
    = 15.041"/s x 0.963499 = 14.49"/s

That's the *mean* rate. The Moon's real rate varies through the month with its orbit, so expect
a slow drift and an occasional nudge. The trim applies to the Moon rate too, because it corrects
the mount, not the target. Calibration is only allowed in Stars mode.

## Planets

Only in the phone app; the tracker's own screen still offers Stars and Moon, and says "the stars"
while following a planet. Planets drift against the stars by up to about 2 degrees a day, and
sometimes backwards, so the rate depends on the date:

    rate = sidereal x (1 - daily change in right ascension / 360.98565)

The board has no clock, so the phone works the rate out from its own date, using JPL's approximate
orbits (Standish, valid 1800-2050), and sends `planet <name> <rate>`. The board accepts 0.99 to
1.01. The rate is worked out again each time tracking starts from the app. It isn't saved: after a
restart the tracker goes back to Stars or Moon. The app shows a picture of the chosen planet (not
to scale) and, for every target, the rate in degrees per hour (stars 15.041), before any trim. Calibration is refused while on a planet.

## Phone app

The tracker serves a web app on port 80. Open it in Safari:

- **At home:** with the phone on the same Wi-Fi, go to `http://telescope-tracker.local` or the
  IP address shown on the tracker's Phone page.
- **Away from home Wi-Fi:** if the tracker can't find home Wi-Fi within 20 s of power-on, it
  starts its own hotspot (`hotspot_ssid` / `hotspot_password` in `secrets.ini`, shown on the
  Phone page). Join it, then open `http://192.168.4.1`. It stays a hotspot until the next
  power-on. Uploads and the console also work over the hotspot.
- **Add to Home Screen** (Share, then Add to Home Screen) gives it an icon and full-screen view.

It's laid out for an iPhone 12 mini (375 × 812 pt, notch and home bar allowed for), with 44 pt
or bigger touch targets and a red night-light mode that's remembered on the phone.

**Telescope tab (Gemma):** status with an animated sky, Stars / Moon / Planets, a big Start/Pause button,
press-and-hold `<<` `>>` nudge buttons and the four nudge speeds. **Safety:** a phone nudge
must be repeated every 250 ms, and the tracker stops it by itself 0.7 s after the last one, so a
dropped Wi-Fi link or a closed page can't leave the mount slewing. Tested: stopped within 1.8 s.

**Settings tab (hold to unlock):**
- **Calibrate to the stars.** Centre a bright star at high magnification, start tracking, tap
  Start, keep the star centred with gentle nudges, and tap Finish after 30 minutes or more.
  Because the star is centred at both ends, the steps actually made (tracking plus nudges) over
  that time are what the mount needs:

      rate needed = steps made / elapsed time
      correction (ppm) = (rate needed / nominal sidereal rate - 1) x 10^6

  Elapsed time comes from the ESP32's own clock, the same crystal as the step timer, so crystal
  error is calibrated out with everything else. The app shows the accuracy as ±ppm for 10″ of
  centring error: 10 / (15.041 × T) × 10⁶, which is ±370 ppm after 30 minutes and ±185 ppm after
  an hour. Run it over at least two worm turns (2 × 10 min), or the worm's periodic error
  dominates. Pausing, switching to the Moon, flipping direction or changing the gearing cancels
  a calibration. A result beyond ±2000 ppm can be used, but
  the app warns first: it usually means a wrong gearing setting or something slipping, and shows the
  tooth count or Belt ratio that would fit. A result below −100 % means the mount was going the wrong
  way, so using it also flips the direction. Changing the gearing resets a trim beyond ±2000 ppm to 0.
- **Fine-tune speed:** trim in ppm (±1, ±10, or a typed value), from −80 % to +400 %. The app asks before setting more than ±2000 ppm.
- **Direction:** Normal / Reversed.
- **Gearing:** worm teeth (10–1000), worm starts (1–4), belt ratio (0.1–20, **4 for the printed gears**), motor steps (200 or
  400), with a live preview of the step rate. Gearing that would need more than 80 % of the
  40 kHz step engine for a ×2 nudge is refused, and the fastest nudge is capped to fit.
- **Motor current:** 300 to 1200 mA RMS in steps of 50 or 100, saved on the board and applied
  straight away. The default is 700 mA. The driver only has coarse settings, so the app also shows
  the actual value. The 1200 mA limit is a judgement, not a rating: the motor's rating is unknown
  and nothing measures its temperature. Coil heat is about 2 x I^2 x 1.8 ohm: 1.6 W at 673 mA and
  about 5 W at 1200 mA. The app warns if the driver chip (not the motor) gets too hot. This replaces
  the earlier decision to keep the current fixed in the firmware.
- **High torque:** switches the driver from stealthChop (quiet, the default) to spreadCycle, which
  regulates the coil current directly but is noisier. Saved on the board, and refused unless the
  motor is still. Added because the motor skipped once per worm turn at 1200 mA, probably on a
  bent worm. **Not shown to help:** the 4:1 gears
  were fitted instead, and it was off when the drive was last checked (2026-12-30).
- **About:** network, address, step rate, Moon factor, firmware build.

**Skipped-steps warning:** the encoder is compared with the commanded steps, and the app shows a
banner if the motor loses its place. A skip moves the rotor by 4 full steps (7.2 degrees), so it
counts one at 5.4 degrees held for 0.3 s. The count is under Motor current. It resets when
tracking starts, the current or motor mode changes, or the banner is tapped. A skip also cancels a calibration.
It only sees the motor shaft, so a slipping gear or RA clutch won't show, and it can't check
if the encoder loses its magnet. Confirmed on real skips on the mount (2026-12-24).

The page polls `/api/status` (JSON) once a second and sends commands to `/api/cmd` (form field
`c`), the same commands as the console. Nothing is password-protected: anyone on the same Wi-Fi
or hotspot can use it.

## Known limitations

- **One microstep is skipped when the direction reverses** (0.25″). This only happens at the
  start of a reverse slew.
- **The encoder sits on the motor shaft**, so it catches missed steps but can't see
  worm-gear periodic error.
