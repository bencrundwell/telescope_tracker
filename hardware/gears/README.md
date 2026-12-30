# Printed 4:1 gears for the RA drive

A 12-tooth pinion on the motor drives a 48-tooth gear on the RA worm shaft. They replace the
flexible coupler and its sleeve. Made by `make_gears.py`. **Built, and turning the mount (reported
2026-12-30).** The tracking rate is still wrong: see [tracking-rate-problem.md](../../docs/tracking-rate-problem.md).

- **First set (2026-12-24):** it drove, but the gears only overlapped for about half their width.
- **Current set:** the bracket is 5 mm shorter (52 mm) with sunk motor screw heads, and the big gear's hub is 4 mm longer.

**Set Belt ratio to 4 in the app** (Settings > Gearing), or it won't track at the right speed.

| File | What it is |
|---|---|
| `pinion-12T-motor-D.stl` | Motor gear for a 5 mm shaft with a flat (4.5 mm across the flat) |
| `pinion-12T-motor-round.stl` | The same for a plain round 5 mm shaft |
| `gear-48T-worm.stl` | Gear for the 6 mm worm shaft, 49 mm across, with a 16 mm round boss that turns in the bracket |
| `gear-bracket-A.stl`, `gear-bracket-B.stl` | Replaces the motor bracket. Print **one**: the motor sits beside the post on side A or side B |
| `gear-update-H3C-v2.3mf` | **The current parts, for the H3C.** Both updated parts (shorter bracket A with sunk screw heads, longer-hub gear) on one plate for the H3C |
| `gear-update-H3C.3mf` | The same without the sunk screw heads |
| `gear-bracket-A-short.3mf` | Bambu project with just the 5 mm shorter side A bracket, without the sunk screw heads |
| `gear-48T-long-hub.3mf` | Bambu project with just the longer-hub big gear |
| `gear-drive-side-A.3mf` | First full set, with the old 57 mm bracket and shorter-hub big gear. **Only its motor gears are current** |
| `preview.html` | 3D view of the first version (57 mm bracket) |
| `eq2-ra-motor-bracket-v5.stl` | Copy of the existing bracket, used as the starting point |

## Where the sizes come from

- **Worm shaft, 6 mm:** the coupler sleeve (`eq2-worm-shaft-sleeve.stl`) has a 6.10 mm bore.
- **Mount bolt and worm axis:** measured from the v5 bracket model, which is 57 mm tall.
- **5 mm shorter:** the worm shaft's flat runs 9.93 to 15.06 mm from the end face of the worm housing (measured), so the
  gear's screw can only sit about 12.5 mm out. The 5 mm is estimated from a photo (5 to 6 mm out of line). To check it,
  measure the gap from the bracket's rim to the big gear's teeth: with the 57 mm bracket it should be about 6.75 mm, and
  6 to 9 mm is fine. `SHORTEN` in `make_gears.py` should be that gap minus 1.75 mm.
- **Gear position:** the gear and hub sit 14.75 to 41.25 mm from the motor face.
- **Motor screws:** the heads sink 2 mm into the 6 mm plate, so 4 mm is clamped. An M3 x 8 puts 4 mm in the motor and an
  M3 x 10 puts 6 mm in, which may be too deep: check the motor's holes.
- **Hub 4 mm longer, towards the mount:** the screws and teeth haven't moved. It needs at least 5 mm between the old hub's
  end and the mount, with a screw on the flat (about 6 to 7 mm calculated from the flat's measurements).

## What stops it rotating

The bracket has one mounting bolt, so it is held in two other ways:

- **The gear's boss** turns in a 16.6 mm hole in the bracket, 37 mm from the bolt, so the bracket can't swing
  round the bolt. It also sets the gear spacing.
- **The motor sits beside the post** (34 mm from the bolt, not 67 mm), so the gear's push passes close to the bolt.
  Estimated worst twist on the bolt: 0.47 N·m, against 1.65 N·m with the motor on the far side.
  Working: 0.65 N·m / 24 mm = 27 N tooth force plus tan 20° sideways, times its distance from the bolt.

## Check before printing the bracket

1. **Side A or B.** Pick the side where the 42 mm motor clears the mount through a full turn.
2. **Worm shaft flat.** A big gear screw must land on the flat.
3. **Motor shaft length.** At least 20 mm from the motor face.

## Printing

- 0.2 mm layers or finer, 0.4 mm nozzle. Print everything as the files are laid out.
- **Big gear: supports on**, under the teeth only. It prints hub down so the boss comes out round.
- Pinion and bracket: no supports.
- Pinion: solid, PETG if possible. PLA softens at about 60 °C and the motor shaft gets warm.
- Big gear and bracket: 5 walls, 40 % infill.

## Fitting

1. Power off before touching the motor wiring.
2. Slide an M3 nut into each hub slot and an M3 x 8 or x 10 screw in from the side: one in the pinion, two in
   the big gear. Tighten one onto the shaft's flat, if it has one.
3. On the bench, bolt the motor on loosely with four M3 x 8 screws and fit the pinion. Drop the big gear's boss
   into the bracket and slide the motor until there is just a trace of play all the way round. Tighten the two
   screws you can reach, lift the big gear out, then tighten the other two.
4. Put a little grease on the boss. Put the big gear on the worm shaft, boss outwards, then slide the bracket on so
   the boss goes into its hole, and tighten the mounting bolt. The driver goes through the plate and up the post.
   Turn it by hand: if a bent worm makes the boss bind, open the hole up slightly.
5. Keep the motor's encoder magnet in place, or the app can't detect skips.
6. In the app: **Settings > Gearing > Belt ratio = 4**, then Save. Gears reverse the drive, so
   **Settings > Direction** needs the opposite of what worked with direct drive. Check it with the test in the link above.
7. **Motor current:** it was set to 1200 mA when last checked (2026-12-30). The estimates below say 700 mA should be enough,
   and the motor and its gear would run cooler, so try turning it down.

## Working (estimates, for checking)

- Assumes a motor like the listed 42HD4027-01: 0.4 N·m with both coils at 1.5 A (vector 2.12 A), torque
  proportional to current, and 90 % gear efficiency. All assumed, none measured.
- Direct at 1160 mA RMS: 0.4 x (1.16 x 1.414 / 2.12) = 0.31 N·m at the worm.
- 4:1 at 673 mA RMS (the 700 setting): 0.4 x (0.673 x 1.414 / 2.12) x 4 x 0.9 = 0.65 N·m, about twice as
  much, with about a third of the motor heat (0.673² / 1.16² = 0.34).
- Tooth load at 0.4 N·m on the 6 mm pinion radius: 67 N. Lewis bending stress, 11 mm face, module 1,
  form factor 0.28 (assumed): 67 / (11 x 1 x 0.28) = 22 MPa. At 700 mA it is about 10 MPa. Printed PLA is
  typically 30 to 50 MPa, less between layers.
- Star speed 85.57 x 4 = 342.3 steps/s. The 40 kHz step engine's 80 % limit caps the fastest nudge at
  32000 / 342.3 = x93 instead of x128.
