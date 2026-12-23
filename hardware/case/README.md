# T-Motor case files

Unmodified copies of LilyGO's enclosure files for the T-Motor board, taken on 2026-12-20 from
<https://github.com/Xinyuan-LilyGO/T-Motor/tree/HEAD/case>. That repository is MIT-licensed.

| File | Contents |
|---|---|
| `Shell.stl` | Binary STL mesh of the case, about 45.0 × 42.0 × 9.5 mm (units assumed mm) |
| `T-Motor.DXF` | 2D drawing from the same folder (not yet reviewed) |

`Shell.stl` starts with the text `solid` but is binary. If an importer shows it as empty, force binary import.

## Softer buttons

`Shell-soft-buttons.stl` is our modified copy, made by `soften_buttons.py`. **Not printed or tested yet.**
The A, B and C buttons were stiff because each hung on an arm only about 3 mm long and as thick as the lid.

| | Original | Softer version |
|---|---|---|
| Arm, from button edge to root | about 2.7 mm | 6.2 mm |
| Arm thickness | 1.5 mm | 1.0 mm (thinned from underneath) |
| Estimated arm stiffness at the button centre | 86 N/mm | 3.6 N/mm |
| Estimated arm force for 0.25 mm of travel | 21 N | 0.9 N |

The estimate treats each arm as a simple cantilever: k = 3EI / (a^3 - b^3), I = w t^3 / 12, with
E = 3000 MPa (assumed, typical PLA), w = 2.1 mm, b = 1.3 mm (button centre to edge) and a = 4.0 mm
originally or 7.6 mm now (button centre to root). The arm is so short in the original that the lid
bends too, so its real stiffness will be lower than shown. The switch's own force comes on top, and
the 0.25 mm travel is assumed.

The A/B/C labels were re-cut 0.2 mm deep, so they don't weaken the arms. The outside size, the
button positions and the BOOT and RESET buttons are unchanged. If the buttons are too soft or still
too stiff, change `ARM_THICKNESS` or `ROOT_X` in the script and run it again.
