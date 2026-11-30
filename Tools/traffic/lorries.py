"""The traffic's lorries: our own designs, no maker's shapes, badges or names (AI traffic plan stage 5).

    lorry_rigid    an 18 t two-axle rigid: a day cab, a 7.2 m curtain-sided body
    artic_unit     a 4x2 tractor unit: a high sleeper cab with its roof deflector, the fifth wheel
    artic_trailer  a 13.6 m tri-axle curtain-sider, standing on its landing legs when it is alone

The cab is forward over the front axle (UK lorries): the driver on the right (-y). An articulated lorry is one entry in
traffic.json, the unit and the trailer, with the kingpin's place on each (the trailer turns about it).
"""
import math

from mathutils import Matrix

import kit
from kit import (box, rbox, loft, arc_band, cut, wheel_cutter, lamp, plate, mirror_arm, seat, steering_wheel,
                 driver, wiper, board, side_strip, glass, rod, sweep)

STEP = (0.2, 0.5, None)
HW = 1.25            # the cab's half width
BODY_HW = 1.275      # a body's (2.55 m)
CAB_FLOOR = 1.35


def cab(M, xf, depth, roof, lod, deflector=False, hivis=True):
    """A forward-control cab from xf back by depth: the lower panel with the grille and the step well, the glass band
    with the screen and door windows, the roof; the bumper and its lamps, the mirrors, steps, a sun visor."""
    xb = xf - depth
    n = kit.seg(lod, 5, 3, 1)
    z_lo, z_win, z_top = 0.95, 1.98, 2.88
    # (the lower cab: up to the window line, rounded corners in plan at the front)
    st = [(xb, z_lo, z_win + 0.02, HW, HW, 0.05, 0.03), (xf - 0.3, z_lo, z_win + 0.02, HW, HW, 0.05, 0.03),
          (xf - 0.08, z_lo, z_win + 0.02, HW - 0.06, HW - 0.06, 0.05, 0.03), (xf, z_lo + 0.02, z_win + 0.02, HW - 0.2, HW - 0.2, 0.05, 0.03)]
    lower = loft("cab_lower", st, n, step=STEP[lod])
    M.add(lower, "liveryA", kit.WHITE, 0.25)
    # (the roof: from the window's top to the roof, a little rake at the front)
    st = [(xb, z_top - 0.02, roof, HW, HW - 0.04, 0.03, 0.16), (xf - 0.35, z_top - 0.02, roof, HW, HW - 0.04, 0.03, 0.16),
          (xf - 0.12, z_top - 0.02, roof - 0.03, HW - 0.07, HW - 0.1, 0.03, 0.14), (xf - 0.06, z_top - 0.02, roof - 0.1, HW - 0.2, HW - 0.24, 0.03, 0.1)]
    M.add(loft("cab_roof", st, n, step=STEP[lod]), "liveryA", kit.WHITE, 0.2)
    # (the glass band: a solid back part, the door windows, the corner pillars and the screen)
    xd = xf - 1.25
    M.add(box("cab_back_band", ((xb + xd) * 0.5, 0.0, (z_win + z_top) * 0.5), (xd - xb, 2 * HW, z_top - z_win + 0.02)), "liveryA", kit.WHITE, 0.2)
    for s in (1, -1):
        y = s * (HW - 0.015)
        pts = [(xd, y, z_win + 0.02), (xf - 0.2, y, z_win + 0.02), (xf - 0.2, y, z_top - 0.03), (xd + 0.2, y, z_top - 0.03)]
        glass(M, "door_glass", pts if s > 0 else pts[::-1])
        M.add(box("b_post", (xd + 0.04, s * (HW - 0.04), (z_win + z_top) * 0.5), (0.1, 0.08, z_top - z_win)), "liveryA", kit.WHITE, 0.2)
        M.add(box("a_post", (xf - 0.12, s * (HW - 0.12), (z_win + z_top) * 0.5), (0.2, 0.22, z_top - z_win)), "plastic", kit.BLACK, 0.2)
        if lod < 2:
            M.add(box("door_seal", ((xd + xf) * 0.5 - 0.1, s * (HW - 0.005), z_win + 0.01), (xf - xd - 0.2, 0.02, 0.03)), "rubber", kit.BLACK, 0.2)
            # (the door's shut lines down the lower cab, its handle)
            for x in (xd, xf - 0.32):
                side_strip(M, "door_line", x - 0.004, x + 0.004, s * HW, 1.05, z_win, "plastic", kit.BLACK, s)
            M.add(rbox("handle", (xd + 0.25, s * (HW + 0.012), 1.85), (0.2, 0.025, 0.05), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "plastic", kit.BLACK, 0.2)
    gy = HW - 0.22
    glass(M, "windscreen", [(xf + 0.005, -gy, z_win + 0.02), (xf + 0.005, gy, z_win + 0.02), (xf - 0.05, gy, z_top - 0.02), (xf - 0.05, -gy, z_top - 0.02)], dark=0.05)
    if lod < 2:
        M.add(box("screen_seal", (xf + 0.01, 0.0, z_win + 0.02), (0.03, 2 * gy, 0.03)), "rubber", kit.BLACK, 0.2)
        M.add(box("visor", (xf + 0.08, 0.0, z_top + 0.03), (0.32, 2 * HW - 0.1, 0.04), rot=Matrix.Rotation(math.radians(-8), 4, "Y")), "liveryA", kit.WHITE, 0.2)
        for y0 in (-gy + 0.15, 0.1):
            wiper(M, (xf + 0.01, y0, z_win + 0.08), 0.85, 70.0, (1.0, 0.0), lod)
    # (the grille: a dark panel of slats across the lower cab's face, the badge plinth left plain)
    M.add(box("grille_back", (xf + 0.002, 0.0, 1.55), (0.02, 2 * HW - 0.6, 0.62)), "plastic", kit.BLACK, 0.3)
    if lod < 2:
        nsl = 7 if lod == 0 else 3
        for k in range(nsl):
            M.add(rbox("grille_slat", (xf + 0.018, 0.0, 1.28 + k * 0.088), (0.025, 2 * HW - 0.62, 0.035), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "liveryA", (0.6, 0.6, 0.6), 0.3)
    # (the bumper: a deep moulding with the lamps in it, the step under each door)
    st = [(xf - 0.55, 0.42, 1.0, HW + 0.01, HW + 0.01, 0.04, 0.04), (xf - 0.15, 0.42, 1.0, HW, HW, 0.05, 0.05), (xf + 0.04, 0.44, 0.98, HW - 0.12, HW - 0.12, 0.05, 0.05)]
    M.add(loft("bumper", st, kit.seg(lod, 3, 2, 1)), "plastic", (0.05, 0.05, 0.055), 0.4)
    for s in (1, -1):
        y = s * (HW - 0.4)
        M.add(rbox("headlamp", (xf + 0.03, y, 0.83), (0.04, 0.44, 0.14), r=0.02 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "head", kit.LENS_CLEAR, 0.05)
        if lod == 0:
            for yy in (y - 0.12, y + 0.08):
                kit.round_lamp(M, "reflector", (xf + 0.052, yy, 0.83), 0.05, "head", (0.85, 0.85, 0.85), facing=(1, 0, 0), depth=0.01)
            kit.round_lamp(M, "fog", (xf + 0.04, s * (HW - 0.25), 0.58), 0.05, "head", kit.LENS_CLEAR, facing=(1, 0, 0), depth=0.02)
        M.add(rbox("indicator_f", (xf + 0.0, s * (HW - 0.08), 0.83), (0.06, 0.12, 0.14), r=0.02 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "indL" if s > 0 else "indR", kit.LENS_AMBER, 0.05)
        M.add(rbox("repeater", (xf - 0.6, s * (HW + 0.01), 1.1), (0.09, 0.012, 0.04), r=0.005 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "indL" if s > 0 else "indR", kit.LENS_AMBER, 0.05)
        M.add(box("roof_marker", (xf - 0.2, s * (HW - 0.15), roof - 0.02), (0.05, 0.08, 0.05)), "head", kit.LENS_AMBER, 0.05)
        # (the steps under the door, set into the cab's corner)
        if lod < 2:
            for k, z in enumerate((0.45, 0.82)):
                M.add(box("step", (xd + 0.55, s * (HW - 0.12), z), (0.45, 0.24, 0.03)), "metal", kit.ALLOY, 0.5)
            M.add(rod("grab", (xd + 0.03, s * (HW + 0.03), 1.3), (xd + 0.03, s * (HW + 0.03), 2.4), 0.016, 6), "metal", kit.ALLOY, 0.3)
        mirror_arm(M, (xf - 0.15, s * (HW - 0.05), 2.4), s, lod, reach=0.25, drop=0.25, head=(0.08, 0.24, 0.45), twin=True)
    if lod < 2:
        # (the kerb mirror over the passenger's door, the front view mirror over the screen)
        M.add(rbox("kerb_mirror", (xf + 0.15, HW - 0.35, z_top + 0.05), (0.12, 0.28, 0.2), r=0.03 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "plastic", kit.BLACK, 0.1)
    plate(M, xf + 0.05, 0.6, True, lod)
    if deflector:
        # (the roof deflector: a raked fairing over a sleeper's high roof, flaring out to the body's width)
        st = [(xb - 0.05, roof - 0.02, roof + 0.85, HW - 0.02, HW - 0.1, 0.02, 0.18), (xb + 0.6, roof - 0.02, roof + 0.8, HW - 0.04, HW - 0.12, 0.02, 0.2),
              (xf - 0.6, roof - 0.02, roof + 0.18, HW - 0.12, HW - 0.2, 0.02, 0.1), (xf - 0.35, roof - 0.02, roof + 0.02, HW - 0.2, HW - 0.25, 0.02, 0.02)]
        M.add(loft("deflector", st, n, step=STEP[lod]), "liveryA", kit.WHITE, 0.2)
        for s in (1, -1):
            M.add(box("side_fairing", (xb - 0.15, s * (HW - 0.02), 2.4), (0.3, 0.04, 1.8)), "liveryA", kit.WHITE, 0.2)
    # (inside: the dash, the seats, the wheel, the driver, the bunk's curtain behind)
    M.add(box("cab_floor", (xf - 0.75, 0.0, z_win + 0.015), (1.4, 2 * HW - 0.1, 0.01)), "interior", (0.03, 0.03, 0.032), 0.1)
    M.add(box("back_wall", (xb + 0.08, 0.0, (z_win + z_top) * 0.5), (0.05, 2 * HW - 0.1, z_top - z_win)), "interior", (0.06, 0.06, 0.07), 0.1)
    if lod < 2:
        M.add(rbox("dash", (xf - 0.32, 0.0, z_win + 0.02), (0.45, 2 * HW - 0.4, 0.16), r=0.04 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "interior", (0.08, 0.08, 0.085), 0.1)
        zf = z_win - 0.6
        seat(M, xf - 1.05, -(HW - 0.55), zf, lod, w=0.55, back=0.85)
        seat(M, xf - 1.05, HW - 0.55, zf, lod, w=0.55, back=0.85)
        steering_wheel(M, (xf - 0.55, -(HW - 0.55), z_win + 0.12), 60.0, 0.24, lod)
        driver(M, xf - 1.1, -(HW - 0.55), zf + 0.42, lod, hands_at=(xf - 0.6, z_win + 0.15), hivis=hivis)
    return xb


def chassis(M, x0, x1, lod, tank_x=None):
    """The chassis rails from x0 to x1, the fuel tank and battery box on the right, the air tanks."""
    for s in (1, -1):
        M.add(box("rail", ((x0 + x1) * 0.5, s * 0.43, 0.95), (x1 - x0, 0.09, 0.28)), "chassis", kit.DARK, 0.6)
    if lod == 2:
        return
    tx = tank_x if tank_x is not None else (x0 + x1) * 0.5
    t = kit.lathe("fuel_tank", [(0.0, -0.7), (0.3, -0.7), (0.3, 0.7), (0.0, 0.7)], kit.seg(lod, 20, 10, 6))
    t.matrix_world = Matrix.Translation((tx, -(HW - 0.35), 0.78)) @ Matrix.Rotation(math.pi / 2, 4, "Y")
    M.add(t, "metal", kit.ALLOY, 0.4)
    M.add(box("battery_box", (tx, HW - 0.35, 0.8), (0.9, 0.5, 0.5)), "plastic", kit.BLACK, 0.5)
    if lod == 0:
        for s in (1, -1):
            a = kit.lathe("air_tank", [(0.0, -0.4), (0.11, -0.4), (0.11, 0.4), (0.0, 0.4)], 12)
            a.matrix_world = Matrix.Translation((tx - 1.2, s * 0.65, 0.75)) @ Matrix.Rotation(math.pi / 2, 4, "Y")
            M.add(a, "chassis", kit.DARK, 0.5)


def guards(M, x0, x1, lod, hw=BODY_HW, z=0.65):
    """Side under-run guards between the axles: two rails each side on brackets."""
    if lod == 2:
        return
    for s in (1, -1):
        for dz in (0.0, 0.25):
            M.add(box("guard", ((x0 + x1) * 0.5, s * (hw - 0.05), z + dz), (x1 - x0, 0.03, 0.1)), "metal", (0.55, 0.55, 0.55), 0.4)


def curtain_body(M, x0, x1, lod, floor=1.25, top=4.0, hw=BODY_HW, doors=True, front=True):
    """A curtain-sided box: the bed, the curtain each side (straps and buckles), the roof, the bulkhead at the front,
    the rear doors with their hinges and bars."""
    n = kit.seg(lod, 3, 2, 1)
    M.add(box("bed", ((x0 + x1) * 0.5, 0.0, floor - 0.08), (x1 - x0, 2 * hw, 0.16)), "chassis", (0.12, 0.12, 0.12), 0.5)
    for s in (1, -1):
        M.add(box("rave", ((x0 + x1) * 0.5, s * (hw + 0.006), floor + 0.0), (x1 - x0, 0.03, 0.1)), "metal", kit.ALLOY, 0.3)
    st = [(x0, floor, top, hw - 0.005, hw - 0.005, 0.01, 0.05), (x1, floor, top, hw - 0.005, hw - 0.005, 0.01, 0.05)]
    curtain = loft("curtain", st, n)
    M.add(curtain, "liveryA", kit.WHITE, 0.2)
    for s in (1, -1):
        M.add(box("roof_rail", ((x0 + x1) * 0.5, s * (hw + 0.005), top - 0.05), (x1 - x0, 0.04, 0.11)), "metal", kit.ALLOY, 0.3)
    if lod < 2:
        for k in range(int((x1 - x0) / 0.9)):
            M.add(box("roof_bow", (x0 + 0.45 + k * 0.9, 0.0, top + 0.004), (0.04, 2 * hw - 0.1, 0.01)), "liveryA", (0.9, 0.9, 0.9), 0.2)
    if lod < 2:
        nstrap = int((x1 - x0) / 0.6) if lod == 0 else int((x1 - x0) / 1.8)
        for k in range(nstrap):
            x = x0 + 0.3 + k * (x1 - x0 - 0.6) / max(nstrap - 1, 1)
            for s in (1, -1):
                M.add(box("strap", (x, s * (hw + 0.004), floor + 0.25), (0.045, 0.008, 0.5)), "plastic", (0.08, 0.08, 0.09), 0.3)
                if lod == 0:
                    M.add(box("buckle", (x, s * (hw + 0.01), floor + 0.12), (0.06, 0.012, 0.08)), "metal", (0.4, 0.4, 0.4), 0.4)
        # (the curtain's folds: soft verticals at the poles)
        for k in range(int((x1 - x0) / 2.4)):
            x = x0 + 1.2 + k * 2.4
            for s in (1, -1):
                M.add(box("pole", (x, s * (hw + 0.002), (floor + top) * 0.5), (0.03, 0.006, top - floor - 0.1)), "liveryA", (0.88, 0.88, 0.88), 0.2)
    # (the corner posts and the rear doors)
    for s in (1, -1):
        M.add(box("post_r", (x0 + 0.04, s * (hw - 0.03), (floor + top) * 0.5), (0.09, 0.08, top - floor)), "metal", kit.ALLOY, 0.3)
        if front:
            M.add(box("post_f", (x1 - 0.04, s * (hw - 0.03), (floor + top) * 0.5), (0.09, 0.08, top - floor)), "metal", kit.ALLOY, 0.3)
    if doors:
        M.add(box("doors", (x0 - 0.01, 0.0, (floor + top) * 0.5), (0.03, 2 * hw - 0.1, top - floor - 0.05)), "liveryA", (0.9, 0.9, 0.9), 0.25)
        if lod < 2:
            M.add(box("door_split", (x0 - 0.026, 0.0, (floor + top) * 0.5), (0.006, 0.02, top - floor - 0.1)), "plastic", kit.BLACK, 0.2)
            for y in (-0.55, -0.15, 0.15, 0.55):
                M.add(rod("lock_bar", (x0 - 0.05, y, floor + 0.1), (x0 - 0.05, y, top - 0.1), 0.018, 6 if lod == 0 else 4), "metal", (0.55, 0.55, 0.55), 0.4)
            for s in (1, -1):
                for z in (floor + 0.4, (floor + top) * 0.5, top - 0.4):
                    M.add(box("hinge", (x0 - 0.04, s * (hw - 0.08), z), (0.05, 0.12, 0.07)), "metal", (0.5, 0.5, 0.5), 0.4)
            # (the reflective red outline round the doors)
            for s in (1, -1):
                M.add(box("reflector_v", (x0 - 0.028, s * (hw - 0.06), (floor + top) * 0.5), (0.004, 0.05, top - floor - 0.2)), "tail", kit.LENS_RED, 0.1)
            M.add(box("reflector_h", (x0 - 0.028, 0.0, top - 0.08), (0.004, 2 * hw - 0.16, 0.05)), "tail", kit.LENS_RED, 0.1)


def rear_end(M, x0, lod, hw=BODY_HW, z=0.65):
    """The under-run bar with its lamp clusters, the plate, the marker lamps at the top corners."""
    M.add(box("underrun", (x0 + 0.08, 0.0, z - 0.1), (0.12, 2 * hw - 0.2, 0.14)), "metal", (0.15, 0.15, 0.15), 0.5)
    for s in (1, -1):
        y = s * (hw - 0.35)
        x = x0 + 0.01
        lamp(M, "rear_ind", (x, s * (hw - 0.6), z + 0.1), (0.04, 0.14, 0.12), "indL" if s > 0 else "indR", kit.LENS_AMBER, "-x", lod=lod)
        lamp(M, "rear_tail", (x, y, z + 0.1), (0.04, 0.3, 0.12), "tail", kit.LENS_RED, "-x", lod=lod)
        lamp(M, "rear_rev", (x, s * (hw - 0.8), z + 0.1), (0.04, 0.12, 0.12), "reverse", kit.LENS_CLEAR, "-x", lod=lod)
        lamp(M, "rear_brake", (x, s * (hw - 0.15), z + 0.1), (0.04, 0.12, 0.12), "brake", kit.LENS_RED, "-x", lod=lod)
        if lod < 2:
            # (the red and yellow rear marker boards)
            M.add(box("marker_board", (x0 - 0.01, s * (hw - 0.45), z + 0.3), (0.01, 0.6, 0.13)), "paint", (0.75, 0.55, 0.02), 0.2)
    plate(M, x0 + 0.06, z - 0.1, False, lod)


def mudguard(M, ax, R, lod, y0, y1, a0=0.15, a1=math.pi - 0.15):
    M.add(arc_band("mudguard", ax, R, R + 0.07, a0, a1, y0, y1, 0.012, kit.seg(lod, 18, 9, 5)), "plastic", kit.BLACK, 0.5)


def lorry_rigid(name, lod):
    L = 10.0
    xf, xr = L / 2, -L / 2
    fa = xf - 1.4
    ra = fa - 5.4
    M = kit.Model(name, lod)
    xb = cab(M, xf, 1.9, 3.3, lod)
    chassis(M, xr + 0.3, xf - 0.2, lod, tank_x=fa - 1.8)
    curtain_body(M, xr, xb - 0.15, lod)
    # (the front wheels' arches cut in the cab's lower panel)
    for s in (1, -1):
        mudguard(M, fa, 0.53, lod, s * (HW - 0.3), s * (HW + 0.02), a0=0.3, a1=math.pi - 0.1)
        mudguard(M, ra, 0.53, lod, s * (HW - 0.55), s * (HW - 0.05))
    guards(M, fa - 0.8, ra + 0.75, lod)
    rear_end(M, xr, lod)
    board(M, "board_l", [(xb - 0.5, BODY_HW + 0.008, 2.4), (xr + 0.5, BODY_HW + 0.008, 2.4), (xr + 0.5, BODY_HW + 0.008, 3.4), (xb - 0.5, BODY_HW + 0.008, 3.4)])
    board(M, "board_r", [(xr + 0.5, -BODY_HW - 0.008, 2.4), (xb - 0.5, -BODY_HW - 0.008, 2.4), (xb - 0.5, -BODY_HW - 0.008, 3.4), (xr + 0.5, -BODY_HW - 0.008, 3.4)])
    V = type("V", (), {})()
    V.fa, V.ra, V.L = fa, ra, L
    V.wheel_list = [(fa, 1.0, "truck"), (fa, -1.0, "truck"), (ra, 0.84, "truck_twin"), (ra, -0.84, "truck_twin")]
    return M, V


def artic_unit(name, lod):
    L = 6.1
    xf, xr = L / 2, -L / 2
    fa = xf - 1.45
    ra = fa - 3.8
    M = kit.Model(name, lod)
    xb = cab(M, xf, 2.3, 3.45, lod, deflector=True)
    chassis(M, xr + 0.1, xf - 0.2, lod, tank_x=fa - 1.6)
    # (the fifth wheel's plate over the drive axle, its ramps; the catwalk behind the cab; the air and electric lines)
    kp = ra + 0.35
    M.add(kit.lathe("fifth_wheel", [(0.0, 1.1), (0.95 * 0.5 + 0.2, 1.1), (0.95 * 0.5 + 0.2, 1.24), (0.0, 1.24)], kit.seg(lod, 32, 14, 8), at=(kp, 0.0, 0.0)), "chassis", (0.1, 0.1, 0.1), 0.6)
    if lod < 2:
        M.add(box("catwalk", (xb - 0.3, 0.0, 1.15), (0.6, 1.0, 0.04)), "metal", kit.ALLOY, 0.5)
        for k, col in enumerate(((0.6, 0.05, 0.02), (0.05, 0.2, 0.6), (0.05, 0.05, 0.05))):
            M.add(sweep("suzie", [(xb - 0.05, -0.3 + k * 0.15, 2.2), (xb - 0.6, -0.3 + k * 0.15, 1.9), (xb - 0.5, -0.3 + k * 0.15, 1.5), (xb - 0.3, -0.3 + k * 0.15, 1.3)], 0.015, 6), "rubber", col, 0.3)
    for s in (1, -1):
        mudguard(M, fa, 0.53, lod, s * (HW - 0.3), s * (HW + 0.02), a0=0.3, a1=math.pi - 0.1)
        mudguard(M, ra, 0.53, lod, s * (HW - 0.55), s * (HW - 0.05), a0=0.0, a1=math.pi * 0.6)
        if lod < 2:
            M.add(box("mudflap", (ra - 0.62, s * (HW - 0.3), 0.45), (0.012, 0.55, 0.6)), "rubber", kit.BLACK, 0.5)
    # (the unit's own rear lamps on the chassis' end)
    for s in (1, -1):
        lamp(M, "rear_tail", (xr + 0.12, s * 0.75, 0.75), (0.04, 0.2, 0.1), "tail", kit.LENS_RED, "-x", lod=lod)
        lamp(M, "rear_ind", (xr + 0.12, s * 0.95, 0.75), (0.04, 0.1, 0.1), "indL" if s > 0 else "indR", kit.LENS_AMBER, "-x", lod=lod)
    board(M, "board_l", [(xf - 0.4, HW + 0.006, 3.05), (xb + 0.2, HW + 0.006, 3.05), (xb + 0.2, HW + 0.006, 3.35), (xf - 0.4, HW + 0.006, 3.35)])
    board(M, "board_r", [(xb + 0.2, -HW - 0.006, 3.05), (xf - 0.4, -HW - 0.006, 3.05), (xf - 0.4, -HW - 0.006, 3.35), (xb + 0.2, -HW - 0.006, 3.35)])
    V = type("V", (), {})()
    V.fa, V.ra, V.L, V.kingpin = fa, ra, L, kp
    V.wheel_list = [(fa, 1.0, "truck"), (fa, -1.0, "truck"), (ra, 0.84, "truck_twin"), (ra, -0.84, "truck_twin")]
    return M, V


def artic_trailer(name, lod):
    L = 13.6
    xf, xr = L / 2, -L / 2
    kp = xf - 1.6
    axles = [xr + 1.35 + 1.31 * k for k in range(3)][::-1]   # (front to back)
    axles = sorted(axles)
    M = kit.Model(name, lod)
    curtain_body(M, xr, xf, lod)
    # (the front wall, its marker lamps; the kingpin's plate; the landing legs; the chassis' rails)
    M.add(box("front_wall", (xf + 0.01, 0.0, 2.62), (0.03, 2 * BODY_HW - 0.04, 2.7)), "liveryA", kit.WHITE, 0.2)
    M.add(box("kp_plate", (kp, 0.0, 1.16), (1.6, 2.2, 0.04)), "chassis", kit.DARK, 0.6)
    M.add(rod("kingpin", (kp, 0.0, 1.16), (kp, 0.0, 1.05), 0.045, 8), "chassis", kit.DARK, 0.6)
    for s in (1, -1):
        M.add(box("t_rail", ((xr + xf) * 0.5 - 0.3, s * 0.5, 0.98), (L - 1.0, 0.1, 0.3)), "chassis", kit.DARK, 0.6)
        if lod < 2:
            M.add(box("leg", (kp - 2.3, s * 0.85, 0.75), (0.14, 0.14, 0.75)), "chassis", kit.DARK, 0.6)
            M.add(box("leg_foot", (kp - 2.3, s * 0.85, 0.32), (0.25, 0.25, 0.06)), "chassis", kit.DARK, 0.6)
        M.add(box("marker_f", (xf - 0.01, s * (BODY_HW - 0.05), 3.9), (0.03, 0.06, 0.06)), "head", kit.LENS_CLEAR, 0.05)
        for k in range(4):
            M.add(box("side_marker", (xr + 1.0 + k * 3.6, s * (BODY_HW + 0.01), 0.95), (0.06, 0.02, 0.04)), "indL" if s > 0 else "indR", kit.LENS_AMBER, 0.05)
    if lod < 2:
        M.add(box("leg_brace", (kp - 2.3, 0.0, 0.85), (0.08, 1.7, 0.08)), "chassis", kit.DARK, 0.6)
    for ax in axles:
        M.add(rod("axle", (ax, -1.0, 0.535), (ax, 1.0, 0.535), 0.06, 8 if lod < 2 else 4), "chassis", kit.DARK, 0.7)
    for s in (1, -1):
        mudguard(M, axles[0], 0.535, lod, s * (BODY_HW - 0.42), s * (BODY_HW - 0.05), a0=0.3, a1=math.pi)
        mudguard(M, axles[-1], 0.535, lod, s * (BODY_HW - 0.42), s * (BODY_HW - 0.05), a0=0.0, a1=math.pi - 0.3)
        if lod < 2:
            M.add(box("guard_over", ((axles[0] + axles[-1]) * 0.5, s * (BODY_HW - 0.22), 1.12), (axles[-1] - axles[0], 0.42, 0.02)), "plastic", kit.BLACK, 0.5)
            M.add(box("mudflap", (axles[0] - 0.65, s * (BODY_HW - 0.25), 0.45), (0.012, 0.5, 0.6)), "rubber", kit.BLACK, 0.5)
    guards(M, axles[-1] + 0.7, kp - 2.6, lod)
    rear_end(M, xr, lod)
    board(M, "board_l", [(xf - 1.2, BODY_HW + 0.008, 2.3), (xr + 1.2, BODY_HW + 0.008, 2.3), (xr + 1.2, BODY_HW + 0.008, 3.5), (xf - 1.2, BODY_HW + 0.008, 3.5)])
    board(M, "board_r", [(xr + 1.2, -BODY_HW - 0.008, 2.3), (xf - 1.2, -BODY_HW - 0.008, 2.3), (xf - 1.2, -BODY_HW - 0.008, 3.5), (xr + 1.2, -BODY_HW - 0.008, 3.5)])
    board(M, "board_back", [(xr - 0.03, 0.9, 2.9), (xr - 0.03, -0.9, 2.9), (xr - 0.03, -0.9, 3.4), (xr - 0.03, 0.9, 3.4)])
    V = type("V", (), {})()
    V.L, V.kingpin, V.axles = L, kp, axles
    V.wheel_list = [(ax, s * 0.95, "trailer") for ax in axles for s in (1, -1)]
    return M, V


MODELS = {"lorry_rigid": lorry_rigid, "artic_unit": artic_unit, "artic_trailer": artic_trailer}
