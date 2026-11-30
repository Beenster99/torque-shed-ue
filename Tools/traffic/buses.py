"""The traffic's buses and coaches: our own designs, no maker's shapes, badges or names (AI traffic plan stage 5).

    bus_single   a low-floor single-deck service bus, 10.8 m: doors ahead of the front axle and in the middle
    bus_double   a low-floor double-deck bus, 10.6 m, 4.3 m tall
    coach        a touring coach, 12.2 m, a high floor over its luggage lockers, tinted glass

The operator's name goes in boards on both flanks (and the coach's back); the destination display over the windscreen
(and on the side by the door, and the back) shows the destination row picked by Custom Primitive Data 6's tenths
(Tools/traffic/names.py). Doors and the driver on the left and right as UK buses: entrance on the left (+y), the
driver on the right (-y).
"""
import math
import random

from mathutils import Matrix

import kit
from kit import (box, rbox, loft, arc_band, cut, wheel_cutter, lamp, plate, mirror_arm, seat, steering_wheel,
                 driver, wiper, board, side_strip, glass, rod, sweep, quad)

STEP = (0.25, 0.6, None)
YELLOW = (0.75, 0.5, 0.02)


class Bus:
    def __init__(self, length, hw, roof, fa, ra, R=0.53, skirt=0.28, decks=((1.12, 2.5),), floors=(0.36,), pitch=1.25,
                 doors=(), rake=0.06, wheels=("bus", "truck_twin"), tint=0.18, screen_top=None):
        self.L, self.hw, self.roof = length, hw, roof
        self.xf, self.xr = length / 2, -length / 2
        self.fa, self.ra, self.R = fa, ra, R
        self.skirt, self.decks, self.floors, self.pitch, self.doors = skirt, decks, floors, pitch, doors
        self.rake, self.wheels, self.tint = rake, wheels, tint
        self.screen_top = screen_top or decks[-1][1]
        self.track = hw - 0.42


def _solid(name, B, z0, z1, lod, rt=0.03, rb=0.03, front_round=0.25, back_round=0.2, rake=0.0, xr=None, xf=None):
    """A slab of the body the full length, z0 to z1, its corners rounded in plan at the front and back."""
    n = kit.seg(lod, 5, 3, 1)
    hw = B.hw
    xr = B.xr if xr is None else xr
    xf = B.xf if xf is None else xf
    fr, br = front_round, back_round
    st = [(xr, z0, z1, hw - br, hw - br, rb, rt),
          (xr + br * 0.3, z0, z1, hw - br * 0.29, hw - br * 0.29, rb, rt),
          (xr + br, z0, z1, hw, hw, rb, rt),
          (xf - fr - rake, z0, z1, hw, hw, rb, rt),
          (xf - fr * 0.3 - rake, z0, z1, hw - fr * 0.29, hw - fr * 0.29, rb, rt),
          (xf - rake, z0, z1, hw - fr, hw - fr, rb, rt)]
    if lod == 2:
        st = [st[0], st[2], st[3], st[5]]
    return loft(name, st, n, step=STEP[lod])


def shell(M, B, lod, coach=False):
    """The body's solid parts: the skirt up to the first window line, the bands between decks, the roof; the wheel
    arches cut out, their lips; the door openings cut from the skirt."""
    hw = B.hw
    lower = _solid("lower", B, B.skirt, B.decks[0][0] + 0.02, lod, rb=0.08)
    for ax in (B.fa, B.ra):
        cut(lower, wheel_cutter(ax, B.R, B.R + 0.08, hw + 0.3, kit.seg(lod, 40, 20, 10)))
    for x0, x1 in B.doors:
        cut(lower, box("door_cut", ((x0 + x1) * 0.5, hw, 1.0), (x1 - x0, 0.6, 2.0)))
    M.add(lower, "liveryA", kit.WHITE, 0.2)
    for (a0, a1), (b0, b1) in zip(B.decks, B.decks[1:]):
        band = _solid("band", B, a1 - 0.02, b0 + 0.02, lod, rake=B.rake * 0.5)
        for x0, x1 in B.doors:
            pass
        M.add(band, "liveryA", kit.WHITE, 0.15)
    top = B.decks[-1][1]
    roof = _solid("roof", B, top - 0.02, B.roof, lod, rt=0.22, rake=B.rake)
    M.add(roof, "liveryB" if coach else "liveryA", kit.WHITE, 0.15)
    for ax in (B.fa, B.ra):
        for s in (1, -1):
            M.add(arc_band("arch_lip", ax, B.R, B.R + 0.08, 0.0, math.pi, s * (hw - 0.03), s * (hw + 0.012), 0.035, kit.seg(lod, 24, 10, 6)), "plastic", kit.BLACK, 0.4)
        if lod < 2:
            M.add(arc_band("liner", ax, B.R, B.R + 0.07, -0.1, math.pi + 0.1, -hw + 0.1, hw - 0.1, 0.012, kit.seg(lod, 24, 10, 6)), "plastic", kit.BLACK, 0.5)
    # (the chassis' shadow under the skirt)
    M.add(box("under", (0.0, 0.0, B.skirt - 0.04), (B.L - 0.8, 2 * (hw - 0.15), 0.1)), "chassis", kit.DARK, 0.7)
    return lower


def windows(M, B, lod, deck, pillar_w=0.09, skip=()):
    """One deck's side windows: black pillars at the pitch, flush glass between, a black frame band round them."""
    z0, z1 = deck
    hw = B.hw
    xr0, xf0 = B.xr + 0.35, B.xf - 0.45
    n = max(2, int(round((xf0 - xr0) / B.pitch)))
    xs = [xr0 + (xf0 - xr0) * k / n for k in range(n + 1)]
    for s in (1, -1):
        y = s * (hw - 0.012)
        for x in xs:
            if any(a - 0.05 <= x <= b + 0.05 for a, b in skip if s > 0):
                continue
            M.add(box("pillar", (x, s * (hw - 0.03), (z0 + z1) * 0.5), (pillar_w, 0.05, z1 - z0 + 0.02)), "plastic", kit.BLACK, 0.1)
        for xa, xb in zip(xs, xs[1:]):
            if s > 0 and any(xa < b and xb > a for a, b in skip):
                # (a door: only the part of the pane outside it)
                for a, b in skip:
                    if xa < a < xb:
                        xb = a
                    if xa < b < xb:
                        xa = b
                if xb - xa < 0.2:
                    continue
            pts = [(xa, y, z0 + 0.01), (xb, y, z0 + 0.01), (xb, y, z1 - 0.01), (xa, y, z1 - 0.01)]
            glass(M, "side_glass", pts if s > 0 else pts[::-1], dark=B.tint)
        if lod < 2:
            # (the black bands round the glazing, top and bottom)
            M.add(box("glaze_bot", ((xr0 + xf0) * 0.5, s * (hw - 0.005), z0 + 0.015), (xf0 - xr0 + 0.1, 0.02, 0.05)), "rubber", kit.BLACK, 0.2)
            M.add(box("glaze_top", ((xr0 + xf0) * 0.5, s * (hw - 0.005), z1 - 0.015), (xf0 - xr0 + 0.1, 0.02, 0.05)), "rubber", kit.BLACK, 0.2)
    # (the corners front and back between the side glass and the screens: black)
    for x, w in ((xf0 + 0.05, 0.25), (xr0 - 0.05, 0.25)):
        for s in (1, -1):
            M.add(box("corner_post", (x + (0.08 if x > 0 else -0.08), s * (hw - 0.12), (z0 + z1) * 0.5), (0.22, 0.24, z1 - z0 + 0.02)), "plastic", kit.BLACK, 0.1)
    return xs


def deck_inside(M, B, lod, deck, floor, rng, x0, x1, passengers=0.35, rails=True, skip=()):
    """A deck's inside seen through the glass: the cover at the window line, pairs of seats facing forward, yellow
    poles, a few passengers."""
    z0, z1 = deck
    hw = B.hw
    M.add(box("deck_cover", ((x0 + x1) * 0.5, 0.0, z0 + 0.023), (x1 - x0, 2 * (hw - 0.06), 0.01)), "interior", (0.03, 0.03, 0.033), 0.1)
    M.add(box("ceiling", ((x0 + x1) * 0.5, 0.0, z1 + 0.02), (x1 - x0, 2 * (hw - 0.06), 0.02)), "interior", (0.5, 0.5, 0.48), 0.1)
    if lod == 2:
        return
    rows = int((x1 - x0) / 0.82)
    for r in range(rows):
        x = x0 + 0.4 + r * 0.82
        for s in (1, -1):
            yc = s * (hw - 0.5)
            if s > 0 and any(a - 0.4 < x < b + 0.4 for a, b in skip):
                continue
            if floor < 1.0 and any(abs(x - ax) < B.R + 0.45 for ax in (B.fa, B.ra)):
                continue   # (over the wheel arches: the seats there sit on the arch boxes, hidden by the skirt)
            seat(M, x, yc, floor, lod, w=0.9, back=0.68, rgb=(0.05, 0.07, 0.16), base_h=0.45, high=False)
            for k, dy in enumerate((-0.22, 0.22)):
                if rng.random() < passengers:
                    driver(M, x - 0.04, yc + dy, floor + 0.45, lod, hands_at=None, top=rng.choice([(0.08, 0.02, 0.02), (0.02, 0.04, 0.1), (0.25, 0.25, 0.24), (0.04, 0.06, 0.03), (0.3, 0.2, 0.08)]))
        if rails and r % 2 == 0 and lod == 0:
            for s in (1, -1):
                M.add(rod("pole", (x - 0.45, s * (hw - 1.0), z0 - 0.4), (x - 0.45, s * (hw - 1.0), z1), 0.017, 6), "paint", YELLOW, 0.1)
    if rails and lod == 0:
        for s in (1, -1):
            M.add(rod("rail", (x0, s * (hw - 1.0), z1 - 0.08), (x1, s * (hw - 1.0), z1 - 0.08), 0.017, 6), "paint", YELLOW, 0.1)


def front(M, B, lod, display=True, coach=False):
    """The front: the big screen (split down the middle), the display over it, the lamps, the bumper, the mirrors."""
    hw = B.hw
    xf = B.xf
    z0 = B.decks[0][0]
    zt = B.screen_top
    gx0, gx1 = xf + 0.005, xf - B.rake + 0.005
    gy = hw - 0.22
    if display:
        zd = zt - 0.3
        glass(M, "windscreen", [(gx0, -gy, z0), (gx0, gy, z0), (gx1 + 0.02, gy, zd - 0.02), (gx1 + 0.02, -gy, zd - 0.02)], dark=0.05)
        # (the destination display behind the screen's top: black, the destination lit amber)
        xd = gx1 + 0.01
        M.add(box("display_back", (xd - 0.02, 0.0, zd + 0.13), (0.02, 2 * gy, 0.28)), "plastic", kit.BLACK, 0.05)
        board(M, "display", [(xd, -gy + 0.15, zd + 0.02), (xd, gy - 0.15, zd + 0.02), (xd, gy - 0.15, zd + 0.24), (xd, -gy + 0.15, zd + 0.24)], display=True)
        glass(M, "display_glass", [(xd + 0.012, -gy, zd), (xd + 0.012, gy, zd), (xd + 0.012, gy, zt), (xd + 0.012, -gy, zt)], dark=0.3)
    else:
        glass(M, "windscreen", [(gx0, -gy, z0), (gx0, gy, z0), (gx1, gy, zt), (gx1, -gy, zt)], dark=0.05)
    if lod < 2:
        M.add(box("screen_split", ((gx0 + gx1) * 0.5 + 0.01, 0.0, (z0 + zt) * 0.5), (0.02, 0.04, zt - z0)), "rubber", kit.BLACK, 0.2)
        for s in (1, -1):
            M.add(box("screen_post", (xf - 0.1, s * (hw - 0.14), (z0 + zt) * 0.5), (0.18, 0.2, zt - z0 + 0.02)), "plastic", kit.BLACK, 0.1)
        for y0 in (-gy + 0.15, 0.1):
            wiper(M, (gx0, y0, z0 + 0.05), 0.9, 75.0, (1.0, 0.0), lod)
    # (the lamps: dipped and main in a cluster at each lower corner, an indicator outboard, a fog lamp in the bumper)
    for s in (1, -1):
        y = s * (hw - 0.42)
        M.add(rbox("headlamp", (xf - 0.03, y, 0.72), (0.08, 0.42, 0.16), r=0.03 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "head", kit.LENS_CLEAR, 0.05)
        if lod == 0:
            for yy in (y - 0.1, y + 0.1):
                kit.round_lamp(M, "reflector", (xf + 0.012, yy, 0.72), 0.055, "head", (0.85, 0.85, 0.85), facing=(1, 0, 0), depth=0.012)
            M.add(box("drl", (xf + 0.012, y, 0.83), (0.01, 0.38, 0.018)), "tail", (0.9, 0.9, 0.88), 0.05)
        M.add(rbox("indicator_f", (xf - 0.1, s * (hw - 0.12), 0.72), (0.1, 0.1, 0.12), r=0.02 if lod == 0 else 0.0, n=1 if lod == 0 else 0, rot=Matrix.Rotation(s * math.radians(45), 4, "Z")), "indL" if s > 0 else "indR", kit.LENS_AMBER, 0.05)
        M.add(rbox("repeater", (B.fa + B.R + 0.3, s * (hw + 0.005), 0.9), (0.08, 0.012, 0.035), r=0.005 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "indL" if s > 0 else "indR", kit.LENS_AMBER, 0.05)
        M.add(box("marker_f", (xf - 0.2, s * (hw - 0.05), B.roof - 0.1), (0.05, 0.04, 0.04)), "head", kit.LENS_CLEAR, 0.05)
    # (the bumper and the grille between the lamps)
    n = kit.seg(lod, 3, 2, 1)
    st = [(xf - 0.6, B.skirt - 0.02, 0.5, hw + 0.012, hw + 0.012, 0.03, 0.03), (xf - 0.25, B.skirt - 0.02, 0.52, hw - 0.02, hw - 0.02, 0.05, 0.04),
          (xf + 0.04, B.skirt, 0.5, hw - 0.2, hw - 0.22, 0.06, 0.05)]
    M.add(loft("bumper", st, n), "plastic", (0.03, 0.03, 0.033), 0.35)
    M.add(box("grille", (xf + 0.005, 0.0, 0.7), (0.02, 2 * (hw - 0.7), 0.2)), "plastic", kit.BLACK, 0.3)
    plate(M, xf + 0.05, 0.4, True, lod)
    # (the mirrors: on arms from the roof's front corners, hanging forward and down to the screen's corners)
    for s in (1, -1):
        base = (xf - 0.2, s * (hw - 0.05), (z0 + zt) * 0.5 + 0.6)
        if lod < 2:
            M.add(sweep("mirror_arm", [base, (xf + 0.25, s * (hw + 0.12), base[2] + 0.05), (xf + 0.45, s * (hw + 0.1), base[2] - 0.25)], 0.022, 6 if lod == 0 else 4), "plastic", kit.BLACK, 0.1)
        hc = (xf + 0.47, s * (hw + 0.1), base[2] - 0.5)
        M.add(rbox("mirror_head", hc, (0.08, 0.26, 0.42), r=0.04 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "plastic", kit.BLACK, 0.1)
        if lod < 2:
            M.add(box("mirror_glass", (hc[0] - 0.042, hc[1], hc[2]), (0.004, 0.22, 0.38)), "metal", (0.5, 0.55, 0.6), 0.0)


def cab(M, B, lod):
    """The driver's place behind the screen on the right: a dash, the wheel nearly flat, the driver, the cab's screen."""
    xf = B.xf
    z0 = B.decks[0][0]
    floor = B.floors[0] + 0.15
    M.add(rbox("dash", (xf - 0.35, -0.3, z0 - 0.02), (0.5, 2 * B.hw - 0.7, 0.14), r=0.04 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "interior", (0.08, 0.08, 0.085), 0.1)
    if lod == 2:
        return
    seat(M, xf - 1.25, -(B.hw - 0.55), floor, lod, w=0.5, back=0.75)
    steering_wheel(M, (xf - 0.75, -(B.hw - 0.55), z0 + 0.05), 70.0, 0.25, lod)
    driver(M, xf - 1.3, -(B.hw - 0.55), floor + 0.42, lod, hands_at=(xf - 0.8, z0 + 0.08), top=(0.6, 0.6, 0.62))
    # (the cab's screen behind the driver)
    glass(M, "cab_screen", [(xf - 1.75, -(B.hw - 0.05), z0 - 0.1), (xf - 1.75, -(B.hw - 1.05), z0 - 0.1), (xf - 1.75, -(B.hw - 1.05), z0 + 0.8), (xf - 1.75, -(B.hw - 0.05), z0 + 0.8)], dark=0.05)


def door(M, B, lod, x0, x1, z1):
    """A pair of glazed folding doors on the left side from the skirt up to z1, their black frames and the step."""
    hw = B.hw
    y = hw - 0.02
    zb = B.skirt + 0.02
    xm = (x0 + x1) * 0.5
    for a, b in ((x0 + 0.04, xm - 0.01), (xm + 0.01, x1 - 0.04)):
        glass(M, "door_glass", [(b, y, zb + 0.15), (a, y, zb + 0.15), (a, y, z1 - 0.05), (b, y, z1 - 0.05)], dark=0.05)
        if lod < 2:
            for xx in (a, b):
                M.add(box("door_frame", (xx, y - 0.005, (zb + z1) * 0.5), (0.05, 0.03, z1 - zb)), "plastic", kit.BLACK, 0.2)
            M.add(box("door_rail", ((a + b) * 0.5, y - 0.005, zb + 0.08), (b - a, 0.03, 0.16)), "plastic", kit.BLACK, 0.2)
            M.add(box("door_rail_mid", ((a + b) * 0.5, y - 0.005, 1.1), (b - a, 0.03, 0.05)), "plastic", kit.BLACK, 0.2)
    M.add(box("door_head", (xm, y - 0.01, z1 - 0.02), (x1 - x0, 0.04, 0.06)), "plastic", kit.BLACK, 0.2)
    # (the inside of the doorway: the floor at the step, the dark of the vestibule)
    M.add(box("step", (xm, hw - 0.35, B.floors[0] - 0.05), (x1 - x0, 0.7, 0.1)), "interior", (0.05, 0.05, 0.05), 0.4)
    M.add(box("vestibule", (xm, hw - 0.9, (zb + z1) * 0.5), (x1 - x0, 0.02, z1 - zb)), "interior", (0.08, 0.08, 0.085), 0.1)


def back(M, B, lod, window=True, display=True):
    """The back: lamp clusters up each corner, the engine's grille, a rear window (or not), the plate, a small display."""
    hw = B.hw
    xr = B.xr
    for s in (1, -1):
        y = s * (hw - 0.14)
        for z, h, surf, col in ((1.25, 0.14, "indL" if s > 0 else "indR", kit.LENS_AMBER), (1.0, 0.3, "tail", kit.LENS_RED),
                                (0.78, 0.13, "reverse", kit.LENS_CLEAR), (0.62, 0.13, "brake", kit.LENS_RED)):
            lamp(M, "rear_lamp", (xr - 0.008, y, z), (0.04, 0.16, h), surf, col, "-x", lod=lod)
        M.add(box("marker_r", (xr + 0.15, s * (hw - 0.05), B.roof - 0.1), (0.05, 0.04, 0.04)), "tail", kit.LENS_RED, 0.05)
    M.add(rbox("high_brake", (xr - 0.004, 0.0, B.roof - 0.2), (0.03, 0.4, 0.05), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "brake", kit.LENS_RED, 0.05)
    if lod < 2:
        M.add(box("engine_door", (xr - 0.003, 0.0, 0.85), (0.006, 2 * hw - 0.7, 0.9)), "plastic", (0.02, 0.02, 0.02), 0.3)
        nsl = 9 if lod == 0 else 3
        for k in range(nsl):
            M.add(box("louvre", (xr - 0.008, 0.0, 0.5 + k * 0.075), (0.012, 2 * hw - 0.9, 0.035)), "plastic", (0.06, 0.06, 0.065), 0.4)
    n = kit.seg(lod, 3, 2, 1)
    st = [(xr - 0.06, B.skirt - 0.04, 0.45, hw - 0.2, hw - 0.2, 0.05, 0.04), (xr + 0.25, B.skirt - 0.04, 0.45, hw + 0.012, hw + 0.012, 0.04, 0.04)]
    M.add(loft("rear_bumper", st, n), "plastic", (0.03, 0.03, 0.033), 0.4)
    plate(M, xr - 0.07, 0.32, False, lod)
    for i, (z0, z1) in enumerate(B.decks):
        if window and i == len(B.decks) - 1:
            continue
        M.add(box("rear_wall", (xr + 0.06, 0.0, (z0 + z1) * 0.5), (0.12, 2 * (hw - 0.12), z1 - z0 + 0.06)), "liveryA", kit.WHITE, 0.2)
    if window:
        z0, z1 = B.decks[-1]
        glass(M, "rear_glass", [(xr - 0.005, hw - 0.25, z0 + 0.1), (xr - 0.005, -(hw - 0.25), z0 + 0.1), (xr - 0.005, -(hw - 0.25), z1 - 0.05), (xr - 0.005, hw - 0.25, z1 - 0.05)], dark=B.tint)
    if display:
        z1 = B.decks[-1][1]
        M.add(box("display_back_r", (xr + 0.02, 0.0, z1 - 0.15), (0.02, 0.9, 0.22)), "plastic", kit.BLACK, 0.05)
        board(M, "display_r", [(xr + 0.005, 0.4, z1 - 0.24), (xr + 0.005, -0.4, z1 - 0.24), (xr + 0.005, -0.4, z1 - 0.06), (xr + 0.005, 0.4, z1 - 0.06)], display=True)


def boards(M, B, x0, x1, z0, z1):
    y = B.hw + 0.004
    board(M, "board_l", [(x1, y, z0), (x0, y, z0), (x0, y, z1), (x1, y, z1)])
    board(M, "board_r", [(x0, -y, z0), (x1, -y, z0), (x1, -y, z1), (x0, -y, z1)])


def skirt_details(M, B, lod, panels):
    """The skirt's panel joins and a rubbing strip, both sides."""
    if lod == 2:
        return
    hw = B.hw + 0.001
    z0, z1 = B.skirt + 0.04, B.decks[0][0] - 0.02
    for s in (1, -1):
        for x in panels:
            if any(a - 0.05 < x < b + 0.05 for a, b in B.doors) and s > 0:
                continue
            side_strip(M, "join", x - 0.004, x + 0.004, s * hw, z0, z1, "plastic", kit.BLACK, s)
        M.add(box("rub", (0.0, s * (hw + 0.008), 0.62), (B.L - 1.2, 0.016, 0.06)), "plastic", (0.03, 0.03, 0.033), 0.4)


def bus_single(name, lod):
    B = Bus(10.8, 1.275, 3.05, 2.75, -2.65, decks=((1.12, 2.55),), floors=(0.36,), pitch=1.3, doors=((3.15, 4.25), (-0.3, 0.9)),
            rake=0.05)
    M = kit.Model(name, lod)
    rng = random.Random(11)
    shell(M, B, lod)
    windows(M, B, lod, B.decks[0], skip=B.doors)
    deck_inside(M, B, lod, B.decks[0], B.floors[0], rng, B.xr + 0.8, B.xf - 2.0, skip=B.doors)
    front(M, B, lod)
    cab(M, B, lod)
    for x0, x1 in B.doors:
        door(M, B, lod, x0, x1, B.decks[0][1] - 0.15)
    back(M, B, lod, window=True)
    skirt_details(M, B, lod, (-3.9, -1.5, 1.6, 4.6))
    # (the roof's pod at the back over the engine, the air-con unit forward)
    if lod < 2:
        M.add(rbox("roof_pod", (B.xr + 1.3, 0.0, B.roof + 0.12), (2.4, 2 * B.hw - 0.4, 0.28), r=0.1 if lod == 0 else 0.0, n=3 if lod == 0 else 0), "liveryA", kit.WHITE, 0.2)
        M.add(rbox("aircon", (0.5, 0.0, B.roof + 0.1), (2.2, 1.6, 0.22), r=0.08 if lod == 0 else 0.0, n=3 if lod == 0 else 0), "plastic", (0.5, 0.5, 0.5), 0.3)
    boards(M, B, -2.2, 2.0, B.skirt + 0.3, B.decks[0][0] - 0.15)
    B.wheel_list = [(B.fa, B.track, "bus"), (B.fa, -B.track, "bus"), (B.ra, B.track - 0.16, "truck_twin"), (B.ra, -(B.track - 0.16), "truck_twin")]
    return M, B


def bus_double(name, lod):
    B = Bus(10.6, 1.275, 4.3, 2.7, -3.1, decks=((1.12, 2.2), (2.62, 3.85)), floors=(0.36, 2.42), pitch=1.3,
            doors=((3.1, 4.2), (-0.1, 1.0)), rake=0.08, screen_top=2.2)
    M = kit.Model(name, lod)
    rng = random.Random(12)
    shell(M, B, lod)
    windows(M, B, lod, B.decks[0], skip=B.doors)
    windows(M, B, lod, B.decks[1])
    deck_inside(M, B, lod, B.decks[0], B.floors[0], rng, B.xr + 1.0, B.xf - 2.0, skip=B.doors)
    deck_inside(M, B, lod, B.decks[1], B.floors[1], rng, B.xr + 0.4, B.xf - 0.5, passengers=0.3, rails=False)
    front(M, B, lod)
    cab(M, B, lod)
    # (the upper deck's front screen: two big panes)
    z0, z1 = B.decks[1]
    xf = B.xf - B.rake * 0.6
    gy = B.hw - 0.22
    glass(M, "upper_screen", [(xf + 0.005, -gy, z0), (xf + 0.005, gy, z0), (xf - 0.03, gy, z1), (xf - 0.03, -gy, z1)], dark=0.05)
    M.add(box("upper_split", (xf, 0.0, (z0 + z1) * 0.5), (0.03, 0.05, z1 - z0)), "plastic", kit.BLACK, 0.1)
    for x0, x1 in B.doors:
        door(M, B, lod, x0, x1, B.decks[0][1] - 0.1)
    back(M, B, lod, window=True)
    skirt_details(M, B, lod, (-3.9, -1.5, 1.6, 4.6))
    boards(M, B, -2.6, 2.4, B.decks[0][1] + 0.06, B.decks[1][0] - 0.06)
    B.wheel_list = [(B.fa, B.track, "bus"), (B.fa, -B.track, "bus"), (B.ra, B.track - 0.16, "truck_twin"), (B.ra, -(B.track - 0.16), "truck_twin")]
    return M, B


def coach(name, lod):
    B = Bus(12.2, 1.275, 3.55, 3.55, -2.75, skirt=0.42, decks=((1.75, 3.15),), floors=(1.2,), pitch=1.45, doors=((4.3, 5.25),),
            rake=0.45, tint=0.55, screen_top=3.2, wheels=("truck", "truck_twin"))
    M = kit.Model(name, lod)
    rng = random.Random(13)
    shell(M, B, lod, coach=True)
    windows(M, B, lod, B.decks[0], pillar_w=0.12, skip=B.doors)
    deck_inside(M, B, lod, B.decks[0], B.floors[0], rng, B.xr + 0.6, B.xf - 1.9, passengers=0.45, rails=False, skip=B.doors)
    # (the coach's raked front: its screen from the skirt's top to the roof, the display behind its top)
    front(M, B, lod, display=True, coach=True)
    cab(M, B, lod)
    door(M, B, lod, *B.doors[0], B.decks[0][1] - 0.1)
    back(M, B, lod, window=False, display=False)
    # (the luggage lockers: two big doors a side between the axles, their joins and handles)
    if lod < 2:
        for s in (1, -1):
            for x0, x1 in ((B.ra + B.R + 0.2, (B.ra + B.fa) * 0.5 - 0.02), ((B.ra + B.fa) * 0.5 + 0.02, B.fa - B.R - 0.2)):
                y = s * (B.hw + 0.001)
                for x in (x0, x1):
                    side_strip(M, "locker_edge", x - 0.004, x + 0.004, y, B.skirt + 0.06, 1.35, "plastic", kit.BLACK, s)
                side_strip(M, "locker_top", x0, x1, y, 1.35, 1.358, "plastic", kit.BLACK, s)
                M.add(rbox("locker_handle", ((x0 + x1) * 0.5, s * (B.hw + 0.01), 1.2), (0.25, 0.02, 0.05), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "metal", kit.CHROME, 0.2)
        # (a stripe of the second colour sweeping along the flanks)
        for s in (1, -1):
            y = s * (B.hw + 0.002)
            pts = [(B.xr + 0.3, y, 1.45), (B.xf - 1.0, y, 1.45), (B.xf - 0.6, y, 1.62), (B.xr + 0.3, y, 1.62)]
            ob = kit.poly("stripe", pts[::-1] if s > 0 else pts)
            M.add(ob, "liveryB", kit.WHITE, 0.1)   # (wound to face out: the left's points run back to front)
        # (a rear window high up, the engine's vents low down)
        M.add(box("rear_vent", (B.xr - 0.005, 0.0, 2.6), (0.01, 1.6, 0.4)), "plastic", (0.02, 0.02, 0.02), 0.3)
    board(M, "board_back", [(B.xr - 0.006, 0.8, 1.9), (B.xr - 0.006, -0.8, 1.9), (B.xr - 0.006, -0.8, 2.25), (B.xr - 0.006, 0.8, 2.25)])
    boards(M, B, -3.0, 3.0, 2.0, 2.35) if False else None
    y = B.hw + 0.004
    board(M, "board_l", [(B.fa - B.R - 0.4, y, 0.8), (B.ra + B.R + 0.4, y, 0.8), (B.ra + B.R + 0.4, y, 1.25), (B.fa - B.R - 0.4, y, 1.25)])
    board(M, "board_r", [(B.ra + B.R + 0.4, -y, 0.8), (B.fa - B.R - 0.4, -y, 0.8), (B.fa - B.R - 0.4, -y, 1.25), (B.ra + B.R + 0.4, -y, 1.25)])
    B.wheel_list = [(B.fa, B.track, "truck"), (B.fa, -B.track, "truck"), (B.ra, B.track - 0.16, "truck_twin"), (B.ra, -(B.track - 0.16), "truck_twin")]
    return M, B


MODELS = {"bus_single": bus_single, "bus_double": bus_double, "coach": coach}
