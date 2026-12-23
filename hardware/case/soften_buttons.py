"""Make Shell-soft-buttons.stl from LilyGO's Shell.stl: softer arms on the A, B, C buttons.

Each button hangs on an arm cut out of the 1.5 mm lid. This lengthens the arm (longer slots)
and thins it from underneath. The A/B/C labels sit where the arms now run, so they are filled
in and re-cut shallower, centred on the arms. Nothing else changes.

    pip install trimesh manifold3d numpy
    python soften_buttons.py
"""
from pathlib import Path

import trimesh

HERE = Path(__file__).parent
ARM_THICKNESS = 1.0  # mm, was 1.5
ROOT_X = -11.5       # mm, where the arms join the lid, was about -15.1
LABEL_DEPTH = 0.2    # mm, was 0.5

LID_BOTTOM, LID_TOP = 7.5, 9.0
OLD_SLOT_END = -15.3  # start inside the old slots so the cuts join up
BUTTON_EDGE = -17.7

# Measured from Shell.stl. arm: y range between the slots. slots: y ranges of the two slots.
# label: y range of the box around the engraved letter.
BUTTONS = {
    "A": dict(arm=(5.60, 8.03), slots=((5.10, 5.60), (8.03, 8.80)), label=(5.65, 7.98)),
    "B": dict(arm=(-2.11, 0.00), slots=((-2.56, -2.11), (0.00, 0.50)), label=(-1.20, 1.30)),
    "C": dict(arm=(-7.98, -6.01), slots=((-8.56, -7.98), (-6.01, -5.54)), label=(-8.30, -5.60)),
}
LABEL_X = (-14.90, -11.40)


def box(x, y, z):
    return trimesh.creation.box(bounds=[[x[0], y[0], z[0]], [x[1], y[1], z[1]]])


shell = trimesh.load(HERE / "Shell.stl", file_type="stl")
fills, cuts, labels = [], [], []
for name, b in BUTTONS.items():
    # The letter is whatever is missing from the lid's top 0.5 mm inside its box
    letter = trimesh.boolean.difference([box(LABEL_X, b["label"], (8.5, LID_TOP)), shell])
    print(name, "letter", letter.bounds.round(2).tolist())
    fills.append(box(LABEL_X, b["label"], (8.4, LID_TOP)))
    centre = sum(b["arm"]) / 2
    letter.apply_translation([0, centre - letter.bounds[:, 1].mean(), LID_TOP - LABEL_DEPTH - 8.5])
    labels.append(letter)  # now pokes out of the top, leaving LABEL_DEPTH in the lid
    for y in b["slots"]:
        cuts.append(box((OLD_SLOT_END, ROOT_X), y, (LID_BOTTOM - 0.5, LID_TOP + 0.5)))
    # Thin the arm from below; overlap the slots slightly so no slivers are left
    y = (b["arm"][0] - 0.05, b["arm"][1] + 0.05)
    cuts.append(box((BUTTON_EDGE, ROOT_X), y, (LID_BOTTOM - 0.5, LID_TOP - ARM_THICKNESS)))

soft = trimesh.boolean.union([shell] + fills)
soft = trimesh.boolean.difference([soft] + cuts + labels)
print("watertight", soft.is_watertight, "bodies", soft.body_count)
print("size before", shell.extents.round(2), "after", soft.extents.round(2))
assert soft.is_watertight and soft.body_count == 1
soft.export(HERE / "Shell-soft-buttons.stl")
