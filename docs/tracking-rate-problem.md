# Open problem: tracking rate far off

**Reported 2026-12-30:** the gears turn the mount, but the app's calibration shows a correction of about **-200 %**
(about -2 000 000 ppm). Not solved yet. Nothing on the tracker has been changed since the snapshot below.

## Settings on the tracker (read 2026-12-30, after the report)

| Setting | On the tracker | Expected | |
|---|---|---|---|
| Belt ratio | **5** | **4** (48-tooth gear ÷ 12-tooth gear) | Wrong for the gears in `hardware/gears` |
| Direction | Reversed (`dir` -1) | Unknown | **Main suspect** |
| Worm teeth / starts | 144 / 1 | 144 / 1 | Measured: 10 worm turns = 1 h 40 m on the RA circle |
| Motor steps / microsteps | 200 / 256 | 200 / 256 | |
| Trim | 0 ppm | 0 until this is fixed | |
| Star rate | 427.83 steps/s | 342.27 steps/s | Follows from Belt ratio |
| Motor | 1200 mA, High torque off | | 0 skips, no driver fault |
| Following | Stars | Stars | |
| Firmware | Dec 24 2026 13:48:02 | | Same source as this repo |

It isn't known whether Belt ratio and Direction had these values during the calibration.
No result was left on the tracker: saving the gearing or restarting clears it.

## What the percentage means

`cal finish` in `src/tracker/main.cpp` works out:

    correction = (steps made / elapsed time) / star rate - 1

Steps made are the net steps, tracking plus nudges, counted as positive in the tracking direction. So with real gearing of 4:1:

| Belt ratio set | Direction right | Direction wrong |
|---|---|---|
| 4 | 0 % | **-200 %** |
| 5 | -20 % | **-180 %** |
| 1 | +300 % | -500 % |

## Leads, most likely first

1. **Direction is the wrong way round.** That gives about -180 to -200 %. Gears reverse the drive, so it needed flipping once
   when they were fitted. It may have been flipped twice, or was already Reversed.
2. **Belt ratio is 5, not 4.** This makes it track 25 % fast. It can't cause -200 % by itself.
3. **The calibration was short, or started off-centre.** Any nudge counts as an error. In a 2-minute run, one backwards nudge of
   about 1 degree reads as -200 %. Centre the star **before** tapping Start, then run for 30 minutes or more.
4. **Something is slipping** between the motor and the RA axis: the RA clutch, or a gear's screw off the shaft's flat. The encoder
   is on the motor, so the app can't see this.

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
