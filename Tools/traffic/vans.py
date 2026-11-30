"""The traffic's vans: our own designs, no maker's shapes, badges or names (AI traffic plan stage 5).

    van_panel   a medium-wheelbase high-roof panel van, 5.5 m: the tradesman's and the parcel van
    van_small   a small panel van, 4.5 m, a lower roof and a sloping nose
    van_luton   a 3.5 t box van, 6.6 m: the van's cab and a tall box over it (removals, hire)

Each vehicle centred on its length, its wheels left out (the game fits SM_TrafficWheel_* at the json's places). The left
side (+y) is the kerb side: the sliding door is there; the driver sits on the right (-y).
"""
import math

from mathutils import Matrix

import kit
from kit import (box, rbox, loft, arc_band, cut, wheel_cutter, lamp, plate, mirror_arm, seat, steering_wheel,
                 driver, wiper, board, side_strip, glass, rod, sweep, prism)


STEP = (0.14, 0.4, None)     # (the body lofts' stations no further apart than this, by lod)


def _wheels(V, wid="van"):
    V.wheel_list = [(V.fa, V.track, wid), (V.fa, -V.track, wid), (V.ra, V.track, wid), (V.ra, -V.track, wid)]


class Van:
    """A van's numbers: length, half width, roof, front axle x, wheelbase, wheel radius, the cab's lines."""
    def __init__(self, length, hw, roof, wheelbase, front_over, R=0.345, belt=1.2, screen_base=1.92, screen_top=1.17,
                 cab_roof=1.95, sill=0.38, nose_z=0.74, bonnet=(1.13, 1.02, 0.9), cargo_from=0.80, track=0.86):
        self.L, self.hw, self.roof = length, hw, roof
        self.xf = length / 2
        self.xr = -length / 2
        self.fa = self.xf - front_over
        self.ra = self.fa - wheelbase
        self.R = R
        self.belt, self.sb, self.st, self.cab_roof = belt, screen_base, screen_top, cab_roof
        self.sill, self.nose_z, self.bonnet, self.cargo = sill, nose_z, bonnet, cargo_from
        self.track = track


def body_lower(M, V, lod, colour_surface="liveryA"):
    """The van's lower body: from the back to the nose, up to the belt line in the cab and over the bonnet; its wheel
    arches cut out, the arch liners and lips."""
    n = kit.seg(lod, 6, 3, 1)
    hw = V.hw
    b1, b2, b3 = V.bonnet
    st = [
        (V.xr, V.sill + 0.04, V.belt + 0.02, hw - 0.03, hw - 0.02, 0.06, 0.02),
        (V.xr + 0.04, V.sill, V.belt + 0.02, hw - 0.005, hw, 0.08, 0.02),
        (V.sb - 0.02, V.sill, V.belt, hw - 0.005, hw, 0.08, 0.04),
        (V.sb + 0.28, V.sill - 0.02, b1, hw - 0.015, hw - 0.03, 0.08, 0.1),
        (V.xf - 0.3, V.sill + 0.1, b2, hw - 0.04, hw - 0.08, 0.06, 0.16),
        (V.xf - 0.09, V.sill + 0.14, b3, hw - 0.08, hw - 0.14, 0.06, 0.18),
        (V.xf - 0.03, V.sill + 0.16, V.nose_z, hw - 0.16, hw - 0.22, 0.06, 0.14),
    ]
    if lod == 2:
        st = [st[0], st[2], st[4], st[6]]
    lower = loft("lower", st, n, step=STEP[lod])
    for ax in (V.fa, V.ra):
        cut(lower, wheel_cutter(ax, V.R, V.R + 0.075, hw + 0.2, kit.seg(lod, 40, 20, 10)))
    M.add(lower, colour_surface, kit.WHITE, 0.2)
    for ax in (V.fa, V.ra):
        # (the liner inside each arch, and the black plastic lip round it)
        if lod < 2:
            M.add(arc_band("liner", ax, V.R, V.R + 0.06, -0.2, math.pi + 0.2, -hw + 0.12, hw - 0.12, 0.012, kit.seg(lod, 24, 10, 6)), "plastic", kit.BLACK, 0.5)
        for s in (1, -1):
            lip = arc_band("arch_lip", ax, V.R, V.R + 0.075, -0.05, math.pi + 0.05, s * (hw - 0.04), s * (hw + 0.025), 0.05, kit.seg(lod, 24, 10, 6))
            M.add(lip, "plastic", kit.BLACK, 0.4)


def cargo_box(M, V, lod, x0, x1, top, colour_surface="liveryA", z0=None):
    """The van's tall back: x0 (back) to x1 (front, the bulkhead), from the belt to the roof."""
    n = kit.seg(lod, 6, 3, 1)
    hw = V.hw
    z0 = V.belt - 0.06 if z0 is None else z0
    st = [(x0, z0, top - 0.05, hw - 0.02, hw - 0.07, 0.02, 0.12),
          (x0 + 0.04, z0, top, hw, hw - 0.05, 0.02, 0.16),
          (x1 - 0.06, z0, top, hw, hw - 0.05, 0.02, 0.16),
          (x1, z0, top - 0.03, hw - 0.01, hw - 0.06, 0.02, 0.14)]
    M.add(loft("cargo", st, n, step=STEP[lod]), colour_surface, kit.WHITE, 0.15)
    # (a cab roof's fairing from the windscreen's top up to the cargo roof)
    cr = V.cab_roof
    if top - cr > 0.05:
        st = [(x1 - 0.02, cr, top - 0.03, hw - 0.03, hw - 0.08, 0.02, 0.14),
              (x1 + 0.16, cr, cr + (top - cr) * 0.62, hw - 0.04, hw - 0.09, 0.02, 0.12),
              (V.st - 0.02, cr, cr + 0.1, hw - 0.06, hw - 0.1, 0.02, 0.06),
              (V.st + 0.03, cr, cr + 0.05, hw - 0.07, hw - 0.11, 0.02, 0.03)]
        if lod == 2:
            st = [st[0], st[1], st[3]]
        M.add(loft("roof_cap", st, n, step=STEP[lod]), colour_surface, kit.WHITE, 0.15)


def cab_glass_and_pillars(M, V, lod, roof_low=None):
    """The windscreen, its pillars, the door glass, the cab roof (when the van has no tall back over the cab) and the
    rubber seals round them."""
    hw = V.hw
    sb, st, belt, cr = V.sb, V.st, V.belt, V.cab_roof
    py0, py1 = hw - 0.07, hw - 0.1      # (the pillars' y at the bottom and top)
    for s in (1, -1):
        M.add(sweep("a_pillar", [(sb + 0.01, s * py0, belt - 0.02), (st, s * py1, cr + 0.01)], 0.04, 6 if lod == 0 else 4), "liveryA", kit.WHITE, 0.15)
        # (the door glass: from the b pillar to the a pillar, belt to the roof's underside)
        gx0 = V.cargo + 0.04
        gy = s * (hw - 0.035)
        pts = [(gx0, gy, belt + 0.02), (sb - 0.05, gy, belt + 0.02), (st - 0.02, s * (hw - 0.085), cr - 0.03), (gx0, s * (hw - 0.06), cr - 0.03)]
        glass(M, "door_glass", pts if s > 0 else pts[::-1])
        if lod < 2:
            # (the seals: along the belt and up the glass's back edge)
            M.add(box("belt_seal", ((gx0 + sb) * 0.5, s * (hw - 0.01), belt + 0.01), (sb - gx0, 0.025, 0.03)), "rubber", kit.BLACK, 0.2)
            M.add(box("b_seal", (gx0 - 0.01, s * (hw - 0.04), (belt + cr) * 0.5), (0.04, 0.05, cr - belt)), "rubber", kit.BLACK, 0.2)
    # (the windscreen: one pane between the pillars)
    gy0, gy1 = py0 - 0.02, py1 - 0.02
    glass(M, "windscreen", [(sb + 0.012, -gy0, belt), (sb + 0.012, gy0, belt), (st + 0.012, gy1, cr), (st + 0.012, -gy1, cr)], dark=0.05)
    if lod < 2:
        M.add(rod("screen_seal_bot", (sb + 0.012, -gy0, belt + 0.005), (sb + 0.012, gy0, belt + 0.005), 0.01, 4), "rubber", kit.BLACK, 0.2)
        M.add(rod("screen_seal_top", (st + 0.012, -gy1, cr), (st + 0.012, gy1, cr), 0.01, 4), "rubber", kit.BLACK, 0.2)
        # (the scuttle's black plastic grille under the screen, the wipers parked on it)
        M.add(box("scuttle", (sb + 0.1, 0.0, belt - 0.012), (0.2, 2 * (hw - 0.12), 0.012), rot=Matrix.Rotation(math.radians(10), 4, "Y")), "plastic", kit.BLACK, 0.3)
        dx, dz = st - sb, cr - belt
        ln = math.hypot(dx, dz)
        nrm = (dz / ln, -dx / ln)
        nrm = (-nrm[0], -nrm[1]) if nrm[0] < 0 else nrm
        for y0 in (-0.55, 0.05):
            wiper(M, (sb - 0.02, y0, belt + 0.03), 0.6, 8.0, (nrm[0], nrm[1]), lod)
    if roof_low is not None:
        n = kit.seg(lod, 6, 3, 1)
        x0, x1 = roof_low
        st_ = [(x0, cr - 0.04, cr + 0.08, hw - 0.04, hw - 0.12, 0.02, 0.1), (x1 - 0.05, cr - 0.04, cr + 0.06, hw - 0.06, hw - 0.12, 0.02, 0.08),
               (x1 + 0.02, cr - 0.02, cr + 0.03, hw - 0.08, hw - 0.12, 0.02, 0.03)]
        M.add(loft("cab_roof", st_, n), "liveryA", kit.WHITE, 0.15)


def cab_inside(M, V, lod, hivis=False):
    """The cab's inside as seen through its glass: the floor's cover at the belt, the dashboard, two seats (and the
    middle one), the steering wheel on the right, the driver."""
    hw = V.hw
    sb, belt = V.sb, V.belt
    M.add(box("cab_floor", ((V.cargo + sb) * 0.5, 0.0, belt + 0.004), (sb - V.cargo, 2 * (hw - 0.05), 0.01)), "interior", (0.02, 0.02, 0.022), 0.1)
    if lod == 2:
        return
    # (the dashboard: a deep moulding under the screen, its binnacle in front of the driver)
    dz = belt + 0.06
    M.add(rbox("dash", (sb - 0.3, 0.0, belt - 0.02), (0.5, 2 * (hw - 0.09), 0.12), r=0.04 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "interior", (0.09, 0.09, 0.095), 0.1)
    if lod == 0:
        M.add(rbox("binnacle", (sb - 0.46, -0.5, belt + 0.07), (0.16, 0.4, 0.08), r=0.03, n=2), "interior", (0.06, 0.06, 0.065), 0.1)
        M.add(box("dash_vent", (sb - 0.44, 0.05, dz + 0.02), (0.01, 0.3, 0.06)), "interior", kit.BLACK, 0.1)
        M.add(box("mirror_in", (V.st - 0.12, 0.0, V.cab_roof - 0.1), (0.03, 0.24, 0.07)), "plastic", kit.BLACK, 0.1)
    zf = belt - 0.62
    sx = V.cargo + 0.42
    seat(M, sx, -0.5, zf, lod)
    seat(M, sx, 0.52, zf, lod, w=0.48)
    seat(M, sx, 0.05, zf, lod, w=0.36, high=False)
    steering_wheel(M, (sb - 0.48, -0.5, belt + 0.22), 48.0, 0.19, lod)
    driver(M, sx - 0.05, -0.5, zf + 0.42, lod, hands_at=(sb - 0.5, belt + 0.24), hivis=hivis)


def nose(M, V, lod):
    """The front: bumper, grille, headlamps with their indicators, plate, fog lamps; the side repeaters."""
    hw = V.hw
    n = kit.seg(lod, 3, 2, 1)
    xf = V.xf
    # (the bumper: a black moulding wrapping the corners, from the front arches round the nose)
    st = [(V.fa + V.R + 0.1, V.sill - 0.08, V.sill + 0.12, hw + 0.01, hw + 0.01, 0.04, 0.04),
          (xf - 0.3, V.sill - 0.12, V.sill + 0.2, hw - 0.025, hw - 0.025, 0.06, 0.05),
          (xf - 0.05, V.sill - 0.12, V.sill + 0.22, hw - 0.1, hw - 0.12, 0.08, 0.06),
          (xf + 0.05, V.sill - 0.1, V.sill + 0.2, hw - 0.24, hw - 0.26, 0.06, 0.05)]
    bump = loft("bumper", st, n)
    cut(bump, wheel_cutter(V.fa, V.R, V.R + 0.08, hw + 0.2, kit.seg(lod, 32, 16, 8)))
    M.add(bump, "plastic", (0.03, 0.03, 0.033), 0.35)
    zg0, zg1 = V.sill + 0.24, V.nose_z + 0.08
    # (the grille: a dark opening with bars, between the lamps)
    gx = xf - 0.02
    M.add(rbox("grille", (gx - 0.01, 0.0, (zg0 + zg1) * 0.5), (0.06, 2 * (hw - 0.6), zg1 - zg0), r=0.03 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "plastic", kit.BLACK, 0.3)
    if lod == 0:
        for k in range(4):
            z = zg0 + (k + 0.5) * (zg1 - zg0) / 4
            M.add(box("grille_bar", (gx + 0.02, 0.0, z), (0.02, 2 * (hw - 0.62), 0.025)), "plastic", (0.06, 0.06, 0.065), 0.3)
        M.add(box("lower_grille", (xf + 0.04, 0.0, V.sill - 0.02), (0.02, 0.9, 0.12)), "plastic", kit.BLACK, 0.4)
    # (the headlamps: deep units at the nose's corners, raked back; the indicator outboard, a sidelight in each)
    lz = V.nose_z + 0.02
    b3 = V.bonnet[2]
    for s in (1, -1):
        # (the lamp unit sits in the nose's corner under the bonnet's edge, its lens following the corner round)
        ly = s * (hw - 0.36)
        lx = xf - 0.13
        rot = Matrix.Rotation(s * math.radians(18), 4, "Z") @ Matrix.Rotation(math.radians(-12), 4, "Y")
        M.add(rbox("headlamp", (lx, ly, lz + 0.09), (0.16, 0.42, 0.17), r=0.04 if lod == 0 else 0.0, n=3 if lod == 0 else 0, rot=rot), "head", kit.LENS_CLEAR, 0.05)
        if lod < 2:
            M.add(rbox("lamp_back", (lx - 0.035, ly, lz + 0.09), (0.16, 0.44, 0.19), r=0.02 if lod == 0 else 0.0, n=1 if lod == 0 else 0, rot=rot), "plastic", kit.BLACK, 0.1)
        ind = rbox("indicator_f", (lx - 0.2, s * (hw - 0.1), lz + 0.08), (0.12, 0.08, 0.11), r=0.02 if lod == 0 else 0.0, n=1 if lod == 0 else 0, rot=Matrix.Rotation(s * math.radians(50), 4, "Z"))
        M.add(ind, "indL" if s > 0 else "indR", kit.LENS_AMBER, 0.05)
        if lod == 0:
            # (the dipped and main beams' reflectors behind the lens, a sidelight strip)
            for yy in (ly - s * 0.1, ly + s * 0.08):
                kit.round_lamp(M, "reflector", (lx + 0.055, yy, lz + 0.1), 0.055, "head", (0.85, 0.85, 0.85), facing=(1, 0, 0), depth=0.015)
            M.add(box("drl", (lx + 0.06, ly, lz + 0.025), (0.012, 0.3, 0.016), rot=rot), "tail", (0.9, 0.9, 0.88), 0.05)
            kit.round_lamp(M, "fog", (xf + 0.04, s * (hw - 0.3), V.sill - 0.01), 0.045, "head", kit.LENS_CLEAR, facing=(1, 0, 0), depth=0.02)
        # (the side repeater on the front wing)
        M.add(rbox("repeater", (V.fa + V.R + 0.25, s * (hw + 0.004), V.belt - 0.3), (0.07, 0.012, 0.03), r=0.005 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "indL" if s > 0 else "indR", kit.LENS_AMBER, 0.05)
    plate(M, xf + 0.06, V.sill + 0.06, True, lod)


def tail(M, V, lod, high=None):
    """The back: the bumper with its step, lamp clusters up the back corners, the high brake lamp, the plate."""
    hw = V.hw
    xr = V.xr
    n = kit.seg(lod, 3, 2, 1)
    st = [(xr - 0.1, V.sill - 0.08, V.sill + 0.16, hw - 0.04, hw - 0.04, 0.05, 0.04),
          (xr + 0.02, V.sill - 0.1, V.sill + 0.18, hw + 0.005, hw + 0.005, 0.05, 0.04),
          (V.ra - V.R - 0.12, V.sill - 0.08, V.sill + 0.12, hw + 0.005, hw + 0.005, 0.04, 0.04)]
    bump = loft("rear_bumper", st, n)
    cut(bump, wheel_cutter(V.ra, V.R, V.R + 0.08, hw + 0.2, kit.seg(lod, 32, 16, 8)))
    M.add(bump, "plastic", (0.03, 0.03, 0.033), 0.4)
    if lod == 0:
        M.add(box("step", (xr - 0.08, 0.0, V.sill + 0.17), (0.14, 0.9, 0.02)), "plastic", kit.BLACK, 0.5)
    z0 = V.belt - 0.28
    for s in (1, -1):
        y = s * (hw - 0.09)
        x = xr - 0.008
        # (top to bottom: indicator, tail and brake, reversing)
        lamp(M, "rear_ind", (x, y, z0 + 0.5), (0.04, 0.14, 0.13), "indL" if s > 0 else "indR", kit.LENS_AMBER, "-x", lod=lod)
        lamp(M, "rear_tail", (x, y, z0 + 0.27), (0.04, 0.14, 0.3), "tail", kit.LENS_RED, "-x", lod=lod)
        lamp(M, "rear_rev", (x, y, z0 + 0.05), (0.04, 0.14, 0.13), "reverse" if s < 0 else "tail", kit.LENS_CLEAR if s < 0 else kit.LENS_RED, "-x", lod=lod)
    if high:
        M.add(rbox("high_brake", (xr - 0.004, 0.0, high - 0.06), (0.03, 0.3, 0.05), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "brake", kit.LENS_RED, 0.05)
    plate(M, xr - 0.11, V.sill + 0.06, False, lod)


def rear_doors(M, V, lod, top):
    """Twin rear doors: the split down the middle, their shut lines, handles, hinges."""
    if lod == 2:
        return
    xr = V.xr - 0.002
    hw = V.hw
    z0, z1 = V.sill + 0.2, top - 0.08
    M.add(box("door_split", (xr, 0.0, (z0 + z1) * 0.5), (0.006, 0.012, z1 - z0)), "plastic", kit.BLACK, 0.2)
    for y in (hw - 0.2, -(hw - 0.2)):
        M.add(box("door_edge", (xr, y, (z0 + z1) * 0.5), (0.006, 0.008, z1 - z0)), "plastic", kit.BLACK, 0.2)
    M.add(box("door_top", (xr, 0.0, z1), (0.006, 2 * (hw - 0.2), 0.008)), "plastic", kit.BLACK, 0.2)
    M.add(rbox("door_handle", (xr - 0.02, -0.12, V.belt - 0.05), (0.04, 0.16, 0.04), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "plastic", kit.BLACK, 0.3)
    if lod == 0:
        for s in (1, -1):
            for z in (z0 + 0.25, (z0 + z1) * 0.5, z1 - 0.25):
                M.add(rbox("hinge", (xr - 0.012, s * (hw - 0.06), z), (0.03, 0.06, 0.09), r=0.01, n=1), "plastic", kit.BLACK, 0.3)


def side_details(M, V, lod, sliding=True, top=None):
    """Shut lines of the cab doors (and the sliding door on the left), the handles, the slide's rail cover, the fuel
    flap; on both sides the cab door's front edge behind the arch."""
    if lod == 2:
        return
    hw = V.hw + 0.001
    belt, sill = V.belt, V.sill + 0.04
    fx0 = min(V.fa + V.R + 0.1, V.sb - 0.02)    # (the cab door's front edge, behind the arch or at the screen's foot)
    fz0 = sill + 0.06 if fx0 > V.fa + V.R + 0.09 else 2 * V.R + 0.12
    for s in (1, -1):
        y = s * hw
        side_strip(M, "door_front", fx0, fx0 + 0.008, y, fz0, belt - 0.02, "plastic", kit.BLACK, s)
        side_strip(M, "door_rear", V.cargo - 0.006, V.cargo + 0.006, y, sill + 0.03, belt, "plastic", kit.BLACK, s)
        side_strip(M, "door_bottom", V.cargo, min(fx0, V.fa - V.R - 0.1), y, sill + 0.03, sill + 0.04, "plastic", kit.BLACK, s)
        M.add(rbox("door_handle", (V.cargo + 0.2, s * (hw + 0.012), belt - 0.12), (0.18, 0.025, 0.04), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "plastic", kit.BLACK, 0.2)
        if lod == 0:
            # (a rubbing strip along the side at the bumpers' height)
            M.add(box("rub", ((V.ra + V.fa) * 0.5, s * (hw + 0.008), sill + 0.25), (V.fa - V.ra - 2 * V.R - 0.3, 0.016, 0.07)), "plastic", (0.03, 0.03, 0.033), 0.35)
    if sliding and top:
        y = hw
        x0, x1 = V.cargo - 1.25, V.cargo - 0.08
        side_strip(M, "slide_front", x1 - 0.004, x1 + 0.004, y, sill + 0.03, top - 0.25, "plastic", kit.BLACK)
        side_strip(M, "slide_back", x0 - 0.004, x0 + 0.004, y, sill + 0.03, top - 0.25, "plastic", kit.BLACK)
        side_strip(M, "slide_top", x0, x1, y, top - 0.255, top - 0.247, "plastic", kit.BLACK)
        side_strip(M, "slide_rail", V.xr + 0.08, x0, y, belt + 0.02, belt + 0.06, "plastic", kit.BLACK, depth=0.012)
        M.add(rbox("slide_handle", (x1 - 0.15, hw + 0.012, belt - 0.12), (0.18, 0.025, 0.04), r=0.01 if lod == 0 else 0.0, n=1 if lod == 0 else 0), "plastic", kit.BLACK, 0.2)
    # (the fuel flap behind the front door, right side)
    M.add(box("fuel_flap", (V.cargo - 0.25, -(hw + 0.002), belt - 0.25), (0.16, 0.004, 0.16)), "liveryA", (0.92, 0.92, 0.92), 0.2)


def pressings(M, V, lod, x0, x1, top):
    """The panel work's lines: a swage along each flank of the back, ribs across the roof."""
    if lod == 2:
        return
    hw = V.hw
    for s in (1, -1):
        for z in (V.belt + 0.08,):
            ob = rbox("swage", ((x0 + x1) * 0.5, s * (hw - 0.002), z), (x1 - x0 - 0.2, 0.016, 0.05), r=0.007 if lod == 0 else 0.0, n=2 if lod == 0 else 0)
            M.add(ob, "liveryA", (0.97, 0.97, 0.97), 0.15)
    nr = int((x1 - x0) / 0.5)
    for k in range(nr if lod == 0 else 0):
        x = x0 + 0.3 + k * (x1 - x0 - 0.5) / max(nr - 1, 1)
        M.add(rbox("roof_rib", (x, 0.0, top - 0.002), (0.08, 2 * (hw - 0.3), 0.016), r=0.007, n=2), "liveryA", (0.97, 0.97, 0.97), 0.15)


def mudflaps(M, V, lod, rear_only=False):
    if lod == 2:
        return
    for ax, sg in ((V.fa, 1), (V.ra, -1)):
        if rear_only and sg > 0:
            continue
        for s in (1, -1):
            M.add(box("mudflap", (ax - V.R - 0.12, s * (V.track + 0.02), V.R - 0.05), (0.012, 0.22, 0.3)), "rubber", kit.BLACK, 0.5)


def underneath(M, V, lod, exhaust_side=-1):
    """What shows under the body: the chassis' shadow, axles, the exhaust's tail pipe, the fuel tank."""
    hw = V.hw
    M.add(box("under", ((V.xr + V.xf) * 0.5, 0.0, V.sill - 0.02), (V.L - 0.6, 2 * (hw - 0.12), 0.1)), "chassis", kit.DARK, 0.7)
    if lod == 2:
        return
    for ax in (V.fa, V.ra):
        M.add(rod("axle", (ax, -(V.track - 0.08), V.R), (ax, V.track - 0.08, V.R), 0.04, 8 if lod == 0 else 5), "chassis", kit.DARK, 0.7)
        if lod == 0:
            for s in (1, -1):
                M.add(kit.lathe("hub_inner", [(0.0, -0.03), (0.08, -0.03), (0.08, 0.03), (0.0, 0.03)], 10, at=(0, 0, 0)), "chassis", kit.DARK, 0.7)
                M.parts[-1][0].matrix_world = Matrix.Translation((ax, s * (V.track - 0.12), V.R)) @ Matrix.Rotation(math.pi / 2, 4, "X")
    ex = (V.ra - 0.5, exhaust_side * (hw - 0.35), V.sill - 0.08)
    M.add(rod("exhaust", (ex[0] + 1.6, ex[1], ex[2] + 0.02), ex, 0.03, 8 if lod == 0 else 5), "metal", (0.2, 0.2, 0.2), 0.7)
    M.add(box("fuel_tank", ((V.ra + V.fa) * 0.5, -0.35, V.sill - 0.08), (0.8, 0.55, 0.25)), "chassis", kit.DARK, 0.6)


def mirrors(M, V, lod):
    for s in (1, -1):
        mirror_arm(M, (V.sb - 0.05, s * (V.hw - 0.03), V.belt + 0.1), s, lod, reach=0.16, drop=0.0, head=(0.08, 0.2, 0.3), twin=True)


def van_panel(name, lod):
    V = Van(5.53, 1.0, 2.5, 3.3, 1.05)
    M = kit.Model(name, lod)
    body_lower(M, V, lod)
    cargo_box(M, V, lod, V.xr, V.cargo, V.roof)
    cab_glass_and_pillars(M, V, lod)
    cab_inside(M, V, lod)
    nose(M, V, lod)
    tail(M, V, lod, high=V.roof)
    rear_doors(M, V, lod, V.roof)
    side_details(M, V, lod, sliding=True, top=V.roof)
    underneath(M, V, lod)
    mirrors(M, V, lod)
    pressings(M, V, lod, V.xr, V.cargo, V.roof)
    mudflaps(M, V, lod, rear_only=True)
    # (the name boards: each side of the back, and across the doors)
    _boards(M, V, V.xr + 0.25, V.cargo - 1.4, V.belt + 0.35, V.roof - 0.3)
    _wheels(V)
    return M, V


def van_small(name, lod):
    """A small van: lower, shorter, a car-like sloping nose and a long raked screen."""
    V = Van(4.5, 0.92, 1.85, 2.75, 0.85, R=0.345, belt=1.0, screen_base=1.32, screen_top=0.45, cab_roof=1.8, sill=0.34,
            nose_z=0.66, bonnet=(0.96, 0.86, 0.78), cargo_from=0.05, track=0.78)
    M = kit.Model(name, lod)
    body_lower(M, V, lod)
    cargo_box(M, V, lod, V.xr, V.cargo, V.roof)
    cab_glass_and_pillars(M, V, lod)
    cab_inside(M, V, lod)
    nose(M, V, lod)
    tail(M, V, lod, high=V.roof)
    rear_doors(M, V, lod, V.roof)
    side_details(M, V, lod, sliding=True, top=V.roof)
    underneath(M, V, lod)
    mirrors(M, V, lod)
    pressings(M, V, lod, V.xr, V.cargo, V.roof)
    _boards(M, V, V.xr + 0.2, V.cargo - 0.9, V.belt + 0.25, V.roof - 0.25)
    _wheels(V, "van_alloy")
    return M, V


def van_luton(name, lod):
    """A box van: the panel van's cab with a 4.2 m box behind and over it, a roller shutter at the back."""
    V = Van(6.7, 1.0, 3.3, 3.75, 1.05, cargo_from=0.80)
    V.box_hw = 1.08
    M = kit.Model(name, lod)
    # (the cab: only its front part, the box sits on the chassis behind)
    Vc = Van(5.53, 1.0, 2.5, 3.3, 1.05)
    Vc.xr = V.cargo - 0.02
    Vc.xf = V.xf
    Vc.fa, Vc.ra = V.fa, V.ra
    Vc.L = V.L
    n = kit.seg(lod, 6, 3, 1)
    hw = V.hw
    b1, b2, b3 = V.bonnet
    st = [(Vc.xr, V.sill, V.belt + 0.02, hw - 0.03, hw - 0.02, 0.06, 0.02), (V.sb - 0.02, V.sill, V.belt, hw - 0.005, hw, 0.08, 0.04),
          (V.sb + 0.28, V.sill - 0.02, b1, hw - 0.015, hw - 0.03, 0.08, 0.1), (V.xf - 0.3, V.sill + 0.1, b2, hw - 0.04, hw - 0.08, 0.06, 0.16),
          (V.xf - 0.09, V.sill + 0.14, b3, hw - 0.08, hw - 0.14, 0.06, 0.18), (V.xf - 0.03, V.sill + 0.16, V.nose_z, hw - 0.16, hw - 0.22, 0.06, 0.14)]
    if lod == 2:
        st = [st[0], st[1], st[3], st[5]]
    lower = loft("cab_lower", st, n, step=STEP[lod])
    cut(lower, wheel_cutter(V.fa, V.R, V.R + 0.075, hw + 0.2, kit.seg(lod, 40, 20, 10)))
    M.add(lower, "liveryA", kit.WHITE, 0.2)
    for s in (1, -1):
        M.add(arc_band("arch_lip", V.fa, V.R, V.R + 0.075, -0.05, math.pi + 0.05, s * (hw - 0.04), s * (hw + 0.025), 0.05, kit.seg(lod, 24, 10, 6)), "plastic", kit.BLACK, 0.4)
    if lod < 2:
        M.add(arc_band("liner", V.fa, V.R, V.R + 0.06, -0.2, math.pi + 0.2, -hw + 0.12, hw - 0.12, 0.012, kit.seg(lod, 24, 10, 6)), "plastic", kit.BLACK, 0.5)
    # (the cab's back wall and low roof; the box's front overhangs the cab roof)
    M.add(box("cab_back", (V.cargo + 0.03, 0.0, (V.belt + V.cab_roof) * 0.5), (0.08, 2 * (hw - 0.04), V.cab_roof - V.belt + 0.05)), "liveryA", kit.WHITE, 0.15)
    cab_glass_and_pillars(M, V, lod, roof_low=(V.cargo, V.st))
    cab_inside(M, V, lod)
    nose(M, V, lod)
    mirrors(M, V, lod)
    # (the box: a GRP box on a subframe, 4.3 m long, over the cab by 0.65 m, a rounded front; floor at 0.95)
    bx0, bx1 = V.xr, V.cargo + 0.75
    bz0, bz1 = 0.95, V.roof
    bh = V.box_hw
    nb = kit.seg(lod, 4, 2, 1)
    st = [(bx0, bz0, bz1, bh, bh, 0.015, 0.03), (bx1 - 0.25, bz0, bz1, bh, bh, 0.015, 0.03), (bx1 - 0.05, bz0 + 0.05, bz1 - 0.04, bh - 0.04, bh - 0.04, 0.06, 0.08),
          (bx1, bz0 + 0.2, bz1 - 0.12, bh - 0.12, bh - 0.12, 0.08, 0.1)]
    box_ob = loft("box", st, nb, step=STEP[lod])
    cut(box_ob, box("box_cut", ((V.cargo + bx1) * 0.5 + 0.3, 0.0, (bz0 + V.cab_roof) * 0.5 + 0.02), (bx1 - V.cargo + 0.8, 2.6, V.cab_roof - bz0 + 0.1)))
    M.add(box_ob, "liveryA", kit.WHITE, 0.15)
    M.add(box("box_floor", ((bx0 + V.cargo) * 0.5, 0.0, bz0 - 0.08), (V.cargo - bx0, 2 * bh, 0.16)), "chassis", kit.DARK, 0.5)
    if lod < 2:
        # (the box's corner caps and rails top and bottom, the roller shutter's slats at the back)
        for s in (1, -1):
            for z in (bz0 + 0.02, bz1 - 0.02):
                M.add(box("rail", ((bx0 + bx1) * 0.5 - 0.1, s * (bh + 0.004), z), (bx1 - bx0 - 0.3, 0.012, 0.05)), "metal", kit.ALLOY, 0.3)
            M.add(box("corner", (bx0 + 0.02, s * (bh - 0.01), (bz0 + bz1) * 0.5), (0.06, 0.04, bz1 - bz0)), "metal", kit.ALLOY, 0.3)
        nsl = 16 if lod == 0 else 4
        for k in range(nsl):
            z = bz0 + 0.12 + (bz1 - bz0 - 0.3) * (k + 0.5) / nsl
            M.add(box("shutter_slat", (bx0 - 0.006, 0.0, z), (0.012, 2 * bh - 0.16, (bz1 - bz0 - 0.3) / nsl * 0.8)), "metal", (0.6, 0.6, 0.6), 0.3)
        M.add(box("shutter_bar", (bx0 - 0.02, 0.0, bz0 + 0.12), (0.03, 2 * bh - 0.16, 0.06)), "metal", kit.ALLOY, 0.4)
    # (the chassis under the box, its rear wheel arches and mudguards, the under-run bar, the lamps on it)
    ch = box("chassis", ((bx0 + V.cargo) * 0.5 + 0.2, 0.0, 0.72), (V.cargo - bx0 + 0.5, 0.9, 0.2))
    M.add(ch, "chassis", kit.DARK, 0.6)
    for s in (1, -1):
        M.add(arc_band("rear_guard", V.ra, V.R, V.R + 0.1, 0.0, math.pi, s * (V.track - 0.2), s * (V.track + 0.2), 0.012, kit.seg(lod, 20, 10, 6)), "plastic", kit.BLACK, 0.5)
        M.add(box("side_guard", ((V.ra + V.fa) * 0.5 - 0.05, s * (bh - 0.06), 0.62), (V.fa - V.ra - 2 * V.R - 0.4, 0.03, 0.12)), "metal", kit.ALLOY, 0.4)
    M.add(box("underrun", (bx0 + 0.12, 0.0, 0.5), (0.1, 2 * bh - 0.2, 0.12)), "metal", (0.15, 0.15, 0.15), 0.5)
    for s in (1, -1):
        lamp(M, "rear_tail", (bx0 + 0.1, s * (bh - 0.25), 0.5), (0.04, 0.3, 0.1), "tail", kit.LENS_RED, "-x", lod=lod)
        lamp(M, "rear_ind", (bx0 + 0.1, s * (bh - 0.48), 0.5), (0.04, 0.12, 0.1), "indL" if s > 0 else "indR", kit.LENS_AMBER, "-x", lod=lod)
        lamp(M, "rear_rev", (bx0 + 0.1, s * (bh - 0.6), 0.5), (0.04, 0.1, 0.1), "reverse", kit.LENS_CLEAR, "-x", lod=lod)
        M.add(box("marker", (bx0 - 0.01, s * (bh - 0.05), bz1 - 0.08), (0.03, 0.06, 0.05)), "tail", kit.LENS_RED, 0.05)
    plate(M, bx0 + 0.05, 0.42, False, lod)
    side_details(M, V, lod, sliding=False)
    underneath(M, V, lod)
    _boards(M, V, bx0 + 0.3, bx1 - 0.6, bz0 + 0.8, bz1 - 0.35, hw=bh)
    _wheels(V)
    return M, V


def _boards(M, V, x0, x1, z0, z1, hw=None):
    """Name boards on both flanks, reading from the back to the front on the right and front to back on the left."""
    y = (hw or V.hw) + 0.003
    board(M, "board_l", [(x1, y, z0), (x0, y, z0), (x0, y, z1), (x1, y, z1)])
    board(M, "board_r", [(x0, -y, z0), (x1, -y, z0), (x1, -y, z1), (x0, -y, z1)])


MODELS = {"van_panel": van_panel, "van_small": van_small, "van_luton": van_luton}
