# Open problem: tracking rate far off

**Likely fix: Direction Reversed, Belt ratio 4.** Both have been set on the tracker since 2026-12-30. Not tested on the sky yet.

What was tried outside, as remembered on 2026-12-30:

| | Direction | Belt ratio | App's correction | Expected for real 4:1 gears |
|---|---|---|---|---|
| First | Normal | 4 | about -200 % | -200 % |
| Last | Reversed | 5 | about -20 % (not certain) | -20 % |

Both readings match 4:1 gears that need Direction Reversed. Changing Direction fixed the -200 %. Changing Belt ratio from 4 to 5
then added the -20 %. Reversed with 4 doesn't seem to have been tried.

## Settings on the tracker (read 2026-12-30, after the report)

Belt ratio has since been changed from 5 to 4, which makes the star rate 342.27 steps/s. The rest is unchanged.

| Setting | When read | Expected | |
|---|---|---|---|
| Belt ratio | **5** | **4** (48-tooth gear ÷ 12-tooth gear) | Wrong for the gears in `hardware/gears` |
| Direction | Reversed (`dir` -1) | Reversed | Fits the readings below |
| Worm teeth / starts | 144 / 1 | 144 / 1 | Measured: 10 worm turns = 1 h 40 m on the RA circle |
| Motor steps / microsteps | 200 / 256 | 200 / 256 | |
| Trim | 0 ppm | 0 until this is fixed | |
| Star rate | 427.83 steps/s | 342.27 steps/s | Follows from Belt ratio |
| Motor | 1200 mA, High torque off | | 0 skips, no driver fault |
| Following | Stars | Stars | |
| Firmware | Dec 24 2026 13:48:02 | | Same source as this repo |

Calibration results are only held in memory, and a restart or saving the gearing clears them. The tracker had none when read, so
the last reading can't be recovered.

## What the percentage means

`cal finish` in `src/tracker/main.cpp` works out:

    correction = (steps made / elapsed time) / star rate - 1

Steps made are the net steps, tracking plus nudges, counted as positive in the tracking direction. So with real gearing of 4:1:

| Belt ratio set | Direction right | Direction wrong |
|---|---|---|
| 4 | 0 % | **-200 %** |
| 5 | -20 % | **-180 %** |
| 1 | +300 % | -500 % |

## If it's still wrong with Reversed and 4

1. **The calibration was short, or started off-centre.** Any nudge counts as an error. In a 2-minute run, 0.1 degrees of nudging
   reads as 20 %. Centre the star **before** tapping Start, then run for 30 minutes or more.
2. **Something is slipping** between the motor and the RA axis: the RA clutch, or a gear's screw off the shaft's flat. The encoder
   is on the motor, so the app can't see this.
3. **Polar alignment.** This makes the star drift too, but by far less than 20 %.

## Test it indoors in two minutes

1. In the app, set Belt ratio to 4 and Save. Tighten the RA clutch. Choose Stars and start tracking.
2. Choose the **fast** nudge speed, note the RA setting circle, and hold `>>` for 60 seconds. `>>` always adds to tracking.
3. **Direction:** in the Northern Hemisphere, a telescope pointing south must swing towards the **west**. If it goes east, flip
   Direction and repeat.
4. **Speed:** the RA circle should move by about **33 minutes** (8.3 degrees): 33 x 15.041 degrees per hour / 60. About
   41 minutes means Belt ratio is still 5. If the big gear turns but the circle doesn't, something is slipping.
5. Then check on a star, and only calibrate once it stays roughly in view.

Useful console commands (`pio device monitor -e tracker`): `status`, `rate`, `dir normal`, `dir reversed`, `set belt 4`.
Everything in the snapshot also comes from `http://telescope-tracker.local/api/status`.
