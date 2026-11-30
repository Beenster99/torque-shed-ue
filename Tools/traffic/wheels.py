"""The traffic's wheels, each its own mesh so the game turns them (and steers the front ones): SM_TrafficWheel_<id>.glb,
centred on the hub, the axle along y, the wheel's OUTER face to +y (the game mirrors it in y for the vehicle's left
side... its right side, -y, takes it as made turned half round about z). Hand-made _LOD1 and _LOD2.

    van        a van's 16" steel wheel under a plastic trim, 215/65 tyre (r 0.345)
    van_alloy  the same size on a five-spoke alloy
    truck      a lorry's or coach's 22.5" ten-stud steel wheel, 315/80 tyre (r 0.53), dished outward (a steer axle)
    truck_twin a drive axle's twin wheels: two tyres, the outer wheel dished in, the hub's reduction cap
    bus        a bus's 22.5" wheel under a polished hub cover
    trailer    a trailer's 385/65 super-single (r 0.535), the wheel dished in
"""
import math

from mathutils import Matrix

import kit
from kit import lathe, rod, box

# id: (radius, tyre width, rim radius, kind)
WHEELS = {
    "van": (0.345, 0.215, 0.205, "steel_trim"),
    "van_alloy": (0.345, 0.215, 0.205, "alloy"),
    "truck": (0.53, 0.315, 0.29, "truck"),
    "truck_twin": (0.53, 0.29, 0.29, "twin"),
    "bus": (0.53, 0.3, 0.29, "bus"),
    "trailer": (0.535, 0.385, 0.29, "trailer"),
}

TO_Y = Matrix.Rotation(-math.pi / 2, 4, "X")     # (a lathe's z to +y)


def _place(ob, dy=0.0):
    ob.matrix_world = Matrix.Translation((0.0, dy, 0.0)) @ TO_Y @ ob.matrix_world
    return ob


def tyre(M, R, w, Rr, lod, dy=0.0):
    """A road tyre: rounded shoulders, a bulging sidewall, four circumferential grooves (close up), the bead into the
    rim at Rr."""
    hw = w / 2
    n = kit.seg(lod, 44, 24, 12)
    if lod == 0:
        g = 0.008   # (the grooves' depth)
        tread = [(-hw + 0.03, R - 0.012), (-hw * 0.62, R)]
        for k, yc in enumerate((-0.42, -0.14, 0.14, 0.42)):
            y = yc * w
            tread += [(y - 0.007, R), (y - 0.006, R - g), (y + 0.006, R - g), (y + 0.007, R)]
        tread += [(hw * 0.62, R), (hw - 0.03, R - 0.012)]
        side = [(hw, R - 0.05), (hw + 0.008, R - (R - Rr) * 0.45), (hw - 0.004, Rr + 0.03), (hw - 0.012, Rr + 0.005), (hw - 0.02, Rr)]
        prof = [(r, z) for z, r in tread] + [(r, z) for z, r in side]
        prof = [(Rr, -hw + 0.02), (Rr + 0.005, -hw + 0.012), (Rr + 0.03, -hw + 0.004), (R - (R - Rr) * 0.45, -hw - 0.008), (R - 0.05, -hw)] + prof
    elif lod == 1:
        prof = [(Rr, -hw + 0.02), (R - (R - Rr) * 0.45, -hw - 0.006), (R - 0.02, -hw + 0.01), (R, -hw * 0.6), (R, hw * 0.6),
                (R - 0.02, hw - 0.01), (R - (R - Rr) * 0.45, hw + 0.006), (Rr, hw - 0.02)]
    else:
        prof = [(Rr, -hw), (R, -hw * 0.8), (R, hw * 0.8), (Rr, hw)]
    # (a ring: from the inner bead round the tread to the outer bead, closed through the rim's well)
    ob = kit.ring("tyre", prof, n)
    M.add(_place(ob, dy), "rubber", kit.TYRE, 0.45)
    if lod == 0:
        # (the sidewall's raised rim protector and lettering band: a thin ring, no writing)
        ring = kit.ring("tyre_band", [(R - (R - Rr) * 0.3, hw + 0.006), (R - (R - Rr) * 0.25, hw + 0.0095), (R - (R - Rr) * 0.2, hw + 0.006)], n)
        M.add(_place(ring, dy), "rubber", (0.03, 0.03, 0.032), 0.4)


def steel_trim(M, R, w, Rr, lod):
    hw = w / 2
    rim = lathe("rim", [(Rr + 0.012, -hw + 0.02), (Rr - 0.01, -hw + 0.035), (Rr - 0.01, hw - 0.04), (Rr + 0.012, hw - 0.02),
                        (Rr * 0.9, hw - 0.06), (0.0, hw - 0.08)], kit.seg(lod, 40, 16, 8))
    M.add(_place(rim), "metal", (0.3, 0.3, 0.31), 0.4)
    if lod == 2:
        return
    # (the plastic trim: a dished disc, slots between ten spokes moulded in)
    n = kit.seg(lod, 48, 20, 8)
    trim = lathe("trim", [(Rr + 0.02, hw - 0.012), (Rr * 0.92, hw - 0.004), (Rr * 0.55, hw - 0.03), (Rr * 0.3, hw - 0.025), (Rr * 0.2, hw - 0.006), (0.0, hw - 0.004)], n)
    M.add(_place(trim), "plastic", (0.32, 0.33, 0.34), 0.3)
    if lod == 0:
        for k in range(10):
            a = 2 * math.pi * (k + 0.5) / 10
            r = Rr * 0.74
            slot = box("trim_slot", (r * math.cos(a), r * math.sin(a), hw - 0.018), (0.045, 0.02, 0.01), rot=Matrix.Rotation(a, 4, "Z"))
            M.add(_place(slot), "plastic", kit.BLACK, 0.4)
        cap = lathe("trim_cap", [(0.0, hw - 0.006), (0.045, hw - 0.006), (0.04, hw + 0.002), (0.0, hw + 0.004)], 16)
        M.add(_place(cap), "plastic", (0.2, 0.2, 0.21), 0.3)


def alloy(M, R, w, Rr, lod):
    hw = w / 2
    rim = lathe("rim", [(Rr + 0.014, -hw + 0.02), (Rr - 0.01, -hw + 0.035), (Rr - 0.01, hw - 0.035), (Rr + 0.016, hw - 0.02),
                        (Rr + 0.006, hw - 0.008), (Rr - 0.012, hw - 0.012), (Rr - 0.02, hw - 0.05), (0.0, hw - 0.07)], kit.seg(lod, 48, 18, 8))
    M.add(_place(rim), "metal", kit.ALLOY, 0.35)
    if lod == 2:
        return
    # (five split spokes from the hub to the lip, and the dark well between them)
    well = lathe("well", [(0.0, hw - 0.065), (Rr - 0.015, hw - 0.065), (Rr - 0.015, hw - 0.06), (0.0, hw - 0.06)], 24)
    M.add(_place(well), "plastic", kit.BLACK, 0.4)
    for k in range(10 if lod == 0 else 5):
        a = 2 * math.pi * k / (10 if lod == 0 else 5) + (0.09 if lod == 0 and k % 2 else 0.0)
        a0 = 2 * math.pi * (k // 2) / 5 if lod == 0 else a
        aa = a0 + (0.11 if k % 2 else -0.11) if lod == 0 else a
        p0 = (0.06 * math.cos(a0), 0.06 * math.sin(a0), hw - 0.02)
        p1 = ((Rr - 0.02) * math.cos(aa), (Rr - 0.02) * math.sin(aa), hw - 0.03)
        sp = rod("spoke", p0, p1, 0.016 if lod == 0 else 0.03, 6 if lod == 0 else 4)
        M.add(_place(sp), "metal", kit.ALLOY, 0.35)
    hub = lathe("hub", [(0.0, hw - 0.06), (0.075, hw - 0.06), (0.07, hw - 0.02), (0.035, hw - 0.012), (0.0, hw - 0.01)], 20 if lod == 0 else 8)
    M.add(_place(hub), "metal", kit.ALLOY, 0.35)
    if lod == 0:
        for k in range(5):
            a = 2 * math.pi * (k + 0.5) / 5
            nut = lathe("nut", [(0.0, 0.0), (0.011, 0.0), (0.011, 0.012), (0.0, 0.014)], 6, at=(0.052 * math.cos(a), 0.052 * math.sin(a), hw - 0.03))
            M.add(_place(nut), "metal", kit.CHROME, 0.3)


def truck_disc(M, R, w, Rr, lod, dish, dy=0.0, studs=10, rgb=(0.42, 0.42, 0.4)):
    """A lorry's steel wheel: the rim, a disc dished out (dish > 0, a steer wheel) or in, its hand holes, the ten studs
    and nuts round the hub."""
    hw = w / 2
    face = hw - 0.02 + dish   # (the disc's face, out from the tyre's middle)
    rim = lathe("rim", [(Rr + 0.014, -hw + 0.015), (Rr - 0.012, -hw + 0.03), (Rr - 0.012, hw - 0.03), (Rr + 0.014, hw - 0.015),
                        (Rr - 0.005, hw - 0.04), (Rr * 0.75, face - 0.01), (Rr * 0.45, face), (0.0, face)], kit.seg(lod, 48, 18, 8))
    M.add(_place(rim, dy), "metal", rgb, 0.45)
    if lod == 2:
        return
    nh = 10 if lod == 0 else 0
    for k in range(nh):
        a = 2 * math.pi * (k + 0.5) / nh
        r = Rr * 0.66
        hole = lathe("handhole", [(0.0, 0.0), (0.035, 0.0), (0.035, 0.004), (0.0, 0.004)], 10, at=(r * math.cos(a), r * math.sin(a), face - 0.012))
        M.add(_place(hole, dy), "plastic", kit.BLACK, 0.5)
    hub = lathe("hub", [(0.0, face), (0.11, face), (0.1, face + 0.06), (0.06, face + 0.09), (0.0, face + 0.095)], 20 if lod == 0 else 8)
    M.add(_place(hub, dy), "metal", (0.12, 0.12, 0.12), 0.5)
    if lod == 0:
        for k in range(studs):
            a = 2 * math.pi * k / studs
            nut = lathe("nut", [(0.0, 0.0), (0.016, 0.0), (0.016, 0.022), (0.009, 0.04), (0.0, 0.04)], 6, at=(0.143 * math.cos(a), 0.143 * math.sin(a), face))
            M.add(_place(nut, dy), "metal", kit.CHROME, 0.4)


def build(wid, lod):
    R, w, Rr, kind = WHEELS[wid]
    name = "SM_TrafficWheel_" + wid + ("" if lod == 0 else "_LOD%d" % lod)
    M = kit.Model(name, lod)
    if kind == "twin":
        # (two wheels on one hub: the inner at -0.16, the outer at +0.16; the outer's disc dished in towards the hub)
        gap = w + 0.035
        for dy in (-gap / 2, gap / 2):
            tyre(M, R, w, Rr, lod, dy)
        truck_disc(M, R, w, Rr, lod, -0.06, gap / 2)
        if lod < 2:
            # (the hub reduction's cap in the middle)
            cap = lathe("reduction", [(0.0, gap / 2 + w / 2 - 0.08), (0.14, gap / 2 + w / 2 - 0.08), (0.12, gap / 2 + w / 2 - 0.0), (0.0, gap / 2 + w / 2)], 20 if lod == 0 else 8)
            M.add(_place(cap), "metal", (0.1, 0.1, 0.1), 0.5)
        return M
    tyre(M, R, w, Rr, lod)
    if kind == "steel_trim":
        steel_trim(M, R, w, Rr, lod)
    elif kind == "alloy":
        alloy(M, R, w, Rr, lod)
    elif kind == "truck":
        truck_disc(M, R, w, Rr, lod, 0.03)
    elif kind == "trailer":
        truck_disc(M, R, w, Rr, lod, -0.04)
    elif kind == "bus":
        truck_disc(M, R, w, Rr, lod, 0.0, rgb=(0.5, 0.5, 0.5))
        if lod < 2:
            hw = w / 2
            cover = lathe("hubcover", [(0.0, hw - 0.01), (Rr - 0.01, hw - 0.01), (Rr - 0.02, hw + 0.01), (Rr * 0.6, hw + 0.03), (0.12, hw + 0.06), (0.0, hw + 0.065)], kit.seg(lod, 40, 16, 8))
            M.add(_place(cover), "metal", kit.CHROME, 0.25)
    return M


def size(wid):
    R, w, Rr, kind = WHEELS[wid]
    return {"r": R, "w": (2 * w + 0.035) if kind == "twin" else w}
