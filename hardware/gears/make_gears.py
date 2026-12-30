"""Printable 4:1 spur gears and motor bracket for the RA worm shaft. All sizes in mm.

    pip install numpy scipy networkx shapely trimesh manifold3d
    python make_gears.py [--motor-angle 60]

Built round eq2-ra-motor-bracket-v5.stl: z = 0 is the motor face, +z points at the mount, and
the gears sit where the flexible coupler was. DRAFT, not printed yet: see README.md.
"""
import argparse
import math
from pathlib import Path

import numpy as np
import trimesh
from shapely.affinity import rotate, translate
from shapely.geometry import LineString, Point, Polygon, box
from shapely.ops import unary_union

MODULE = 1.0
PRESSURE = math.radians(20)
PINION_TEETH = 12
SHIFT = 0.35           # profile shift: + on the pinion (avoids undercut), - on the gear
BACKLASH = 0.10        # taken off each gear's tooth thickness at the pitch line
GEAR_TEETH = 48
FACE_GEAR = 11.0       # tooth width
FACE_PINION = 12.5
HUB_D = 20.0
PINION_HUB_H = 7.5
GEAR_SCREW_H = 5.75     # big gear's screws, above its teeth: they must land on the worm shaft's flat
GEAR_HUB_H = 15.5       # was 11.5: 4 mm longer towards the mount, to grip more of the shaft
WORM_BORE = 6.0        # the coupler sleeve has a 6.1 mm bore
# Heights above the motor face
PINION_Z, GEAR_Z = 6.5, 14.75
MOTOR_BORE, MOTOR_FLAT = 5.0, 4.5  # NEMA 17 D shaft: diameter, and flat to far side
BORE_CLEARANCE = 0.2   # on diameter
NUT_AF, NUT_T, SCREW_D = 5.8, 2.8, 3.4  # M3 nut (5.5 x 2.4) and screw, with clearance
NEMA_PITCH = 31.0
PLATE_T, RIB_H = 6.0, 7.0
HEAD_RECESS = 2.0      # motor screw heads sink this far into the plate, for more thread in the motor
SLOT = 1.5             # motor can slide this far each way to set the mesh
POST_TOP_Z = 44.0      # above here (in v5) the post is v5's, unchanged
# Post shortened after the first test: the worm shaft's flat puts the big gear nearer the mount
# than the coupler was. Estimated from a photo of the gears (5 to 6 mm out of line).
SHORTEN = 5.0
# Round boss under the big gear, turning in a hole in the bracket. With the bolt it holds the
# bracket at two points. The hole is loose because the worm shaft may not run true.
BOSS_D, BOSS_HOLE_D, BOSS_BOTTOM_Z = 16.0, 16.6, 2.0
V5 = Path(__file__).with_name("eq2-ra-motor-bracket-v5.stl")


def gear_profile(teeth, shift):
    """Cut the teeth by rolling a rack round the blank, like a hobbing machine."""
    m, r = MODULE, MODULE * teeth / 2
    tip_r = r + m * (1 + shift)
    pitch = math.pi * m
    # Cutter tooth, pointing at the gear centre (-y). y = 0 is the cutter's reference line.
    half = pitch / 4 + BACKLASH / 2
    t = math.tan(PRESSURE)
    ded, up = 1.25 * m, 2.0 * m
    cutter = Polygon([(-half - up * t, up), (half + up * t, up), (half - ded * t, -ded), (-half + ded * t, -ded)])
    cutter = cutter.buffer(-0.2).buffer(0.2, quad_segs=6)  # rounded tip = root fillet
    sweep = math.radians(75) if teeth < 20 else math.radians(28)
    cuts = []
    for a in np.linspace(-sweep, sweep, 361):
        c = translate(cutter, r * a, r + shift * m)
        cuts.append(rotate(c, math.degrees(a), origin=(0, 0)))
    space = unary_union(cuts)
    blank = Point(0, 0).buffer(tip_r, quad_segs=180)
    spaces = unary_union([rotate(space, 360 * i / teeth, origin=(0, 0)) for i in range(teeth)])
    g = blank.difference(spaces).simplify(0.004)
    if g.geom_type != "Polygon":
        g = max(g.geoms, key=lambda p: p.area)
    return g  # a tooth SPACE is centred on +y


def extrude(poly, h, z=0.0):
    m = trimesh.creation.extrude_polygon(poly, h)
    m.apply_translation([0, 0, z])
    return m


def screw_and_nut(angle_deg, z, bore_r):
    """Radial M3 hole into the bore, with a nut slot open at the top of the hub."""
    screw = trimesh.creation.cylinder(radius=SCREW_D / 2, height=HUB_D, sections=48)
    screw.apply_transform(trimesh.transformations.rotation_matrix(math.pi / 2, [0, 1, 0]))
    screw.apply_translation([HUB_D / 2, 0, z])
    x0 = bore_r + 1.8
    slot = trimesh.creation.box([NUT_T, NUT_AF, 40])
    slot.apply_translation([x0 + NUT_T / 2, 0, z - NUT_AF / 2 / math.cos(math.pi / 6) + 20])
    out = [screw, slot]
    for s in out:
        s.apply_transform(trimesh.transformations.rotation_matrix(math.radians(angle_deg), [0, 0, 1]))
    return out


def solid_gear(profile, face, hub_h, bore, screws, screw_h=None):
    foot = 0.4  # relief so a squashed first layer doesn't jam the teeth
    top = face + hub_h
    hub = Point(0, 0).buffer(HUB_D / 2, quad_segs=48)
    body = trimesh.boolean.union([
        extrude(profile.buffer(-0.25), foot + 0.05), extrude(profile, face - foot, foot),
        extrude(hub, hub_h + 0.02, face - 0.02)])
    cut = [extrude(bore, top + 2, -1)]
    bore_r = bore.bounds[2]
    for a in screws:
        cut += screw_and_nut(a, face + (screw_h or hub_h / 2), bore_r)
    return trimesh.boolean.difference([body] + cut)


def d_bore(d, flat):
    r = (d + BORE_CLEARANCE) / 2
    c = Point(0, 0).buffer(r, quad_segs=32)
    return c.intersection(box(-r, -r, flat - d / 2 + BORE_CLEARANCE / 2, r))  # flat faces +x


def solid_pinion(profile, bore):
    """Hub (with its nut slot) at the motor end, teeth beyond it. Printed hub down."""
    m = solid_gear(profile, FACE_PINION, PINION_HUB_H, bore, [0])
    m.apply_transform(trimesh.transformations.rotation_matrix(math.pi, [1, 0, 0]))
    m.apply_translation([0, 0, FACE_PINION + PINION_HUB_H])
    return m


def worm_gear(profile):
    """Printed hub down with supports under the teeth, so the boss is clean and round."""
    bore = Point(0, 0).buffer((WORM_BORE + BORE_CLEARANCE) / 2, quad_segs=32)
    m = solid_gear(profile, FACE_GEAR, GEAR_HUB_H, bore, [0, 90], GEAR_SCREW_H)
    length, c = GEAR_Z - BOSS_BOTTOM_Z, 0.8
    full, tip = Point(0, 0).buffer(BOSS_D / 2, quad_segs=64), Point(0, 0).buffer(BOSS_D / 2 - 0.5, quad_segs=64)
    boss = trimesh.boolean.union([extrude(full.difference(bore), length - c + 0.02, c - length), extrude(tip.difference(bore), c + 0.02, -length)])
    m = trimesh.boolean.union([m, boss])
    m.apply_transform(trimesh.transformations.rotation_matrix(math.pi, [1, 0, 0]))
    m.apply_translation([0, 0, FACE_GEAR + GEAR_HUB_H])
    return m


def flat_section(mesh, z):
    t = np.eye(4)
    t[2, 3] = -z
    return mesh.section([0, 0, 1], [0, 0, z]).to_2D(to_2D=t)[0].polygons_full


def bracket(centre, from_bolt_deg):
    """v5's mount end on a straight post, with the motor beside it.

    from_bolt_deg is the angle at the worm between the bolt and the motor. Near 50 to 60 the
    gear's push passes close to the bolt, so it hardly twists the bracket. The boss under the
    big gear turns in the bracket and stops any rotation about the bolt.

    The post is a tube, so the bolt is reached with a driver from the motor side.
    Returns the bracket, the worm axis and the motor axis.
    """
    v5 = trimesh.load(V5)
    big = max((Polygon(h) for h in flat_section(v5, 3)[0].interiors), key=lambda h: h.area)
    worm = np.array(big.centroid.coords[0])
    post = flat_section(v5, POST_TOP_Z)[0]
    outer, channel = Polygon(post.exterior), Polygon(post.interiors[0])
    bolt = np.array(channel.centroid.coords[0])
    away = math.degrees(math.atan2(*(bolt - worm)[::-1])) + from_bolt_deg
    u = np.array([math.cos(math.radians(away)), math.sin(math.radians(away))])
    motor = worm + centre * u

    def place(shape):  # drawn with the motor at the origin and the worm on -x
        return translate(rotate(shape, away, origin=(0, 0)), *motor)

    h = NEMA_PITCH / 2
    pad = place(box(-23.5, -23.5, 23.5, 23.5).buffer(-3).buffer(3))
    base = unary_union([outer.buffer(4), pad, Point(worm).buffer(12)]).convex_hull
    rim = base.difference(base.buffer(-4.0))
    holes = []
    for x in (-h, h):
        for y in (-h, h):
            holes.append(place(LineString([(x - SLOT, y), (x + SLOT, y)]).buffer(SCREW_D / 2)))
    heads = [q.buffer(1.8) for q in holes]
    holes.append(place(LineString([(-SLOT, 0), (SLOT, 0)]).buffer(11.4, quad_segs=32)))
    # Leave the rib off the far edge so a screwdriver can reach the pinion's screw
    gap = place(box(15, -6, 40, 6))

    big_box = trimesh.creation.box([300, 300, 100])
    big_box.apply_translation([0, 0, POST_TOP_Z - 0.5 + 50])
    top = trimesh.boolean.intersection([v5, big_box])
    top.apply_translation([0, 0, -SHORTEN])
    join = POST_TOP_Z - SHORTEN
    body = trimesh.boolean.union([
        extrude(base, PLATE_T), extrude(rim, PLATE_T + RIB_H), extrude(outer, join), top,
        extrude(Point(worm).buffer(12, quad_segs=48), PLATE_T + RIB_H)])
    cut = [extrude(q, PLATE_T + 2, -1) for q in holes]
    cut += [extrude(q, RIB_H + 2 + HEAD_RECESS, PLATE_T - HEAD_RECESS) for q in heads]
    cut.append(extrude(gap, RIB_H + 2, PLATE_T))
    cut.append(extrude(channel, join + 1, -1))
    cut.append(extrude(Point(worm).buffer(BOSS_HOLE_D / 2, quad_segs=64), 20, -1))
    tip = MODULE * GEAR_TEETH / 2 + MODULE * (1 - SHIFT)
    cut.append(extrude(Point(worm).buffer(tip + 1.5, quad_segs=64), GEAR_Z + FACE_GEAR + 1.5 - (PLATE_T + RIB_H), PLATE_T + RIB_H))
    body = trimesh.boolean.difference([body] + cut)
    wall = outer.difference(Point(worm).buffer(tip + 1.5)).exterior.distance(channel)
    print(f"bolt to worm {np.linalg.norm(bolt - worm):.1f} mm, thinnest post wall {wall:.1f} mm")
    return body, worm, motor, away


def check_mesh(pinion, gear, zp, zg, centre):
    """Roll the pair through one tooth: they must never overlap. Returns worst overlap and gap."""
    overlap, gaps = 0.0, []
    for k in np.linspace(0, 1, 25):
        # Gear tooth space faces the pinion (-x); pinion tooth faces the gear (+x)
        g = translate(rotate(gear, 90 + 360 / zg * k, origin=(0, 0)), centre, 0)
        p = rotate(pinion, -90 + 180 / zp - 360 / zp * k, origin=(0, 0))
        overlap = max(overlap, p.intersection(g).area)
        gaps.append(p.distance(g))
    return overlap, min(gaps), max(gaps)


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--motor-angle", type=float, default=60,
                    help="degrees at the worm between the mounting bolt and the motor")
    a = ap.parse_args(argv)
    out = Path(__file__).parent
    zp, zg = PINION_TEETH, GEAR_TEETH
    centre = MODULE * (zp + zg) / 2
    pp, gp = gear_profile(zp, SHIFT), gear_profile(zg, -SHIFT)
    overlap, gmin, gmax = check_mesh(pp, gp, zp, zg, centre)
    print(f"ratio {zg / zp:g}:1, shaft spacing {centre:g} mm, mesh overlap {overlap:.4f} mm2, gap {gmin:.3f}-{gmax:.3f} mm")

    def round_bore(d):
        return Point(0, 0).buffer((d + BORE_CLEARANCE) / 2, quad_segs=32)

    sides = {k: bracket(centre, d) for k, d in (("A", a.motor_angle), ("B", -a.motor_angle))}
    parts = {
        f"pinion-{zp}T-motor-D.stl": solid_pinion(pp, d_bore(MOTOR_BORE, MOTOR_FLAT)),
        f"pinion-{zp}T-motor-round.stl": solid_pinion(pp, round_bore(MOTOR_BORE)),
        f"gear-{zg}T-worm.stl": worm_gear(gp),
        **{f"gear-bracket-{k}.stl": v[0] for k, v in sides.items()},
    }
    for name, m in parts.items():
        assert m.is_watertight and m.body_count == 1, name
        m.export(out / name)
        print(f"{name}: {' x '.join(f'{v:.1f}' for v in m.extents)} mm, {m.volume / 1000:.1f} cm3")
    return parts, sides


if __name__ == "__main__":
    main()
