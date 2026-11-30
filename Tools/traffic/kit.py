"""The traffic vehicles' shared kit (AI traffic plan stage 5, approved by beenster Nov 30 2026): the surfaces the one
material M_RideTraffic knows, a model of parts, the shapes the vehicles are made of, the common fittings (lamps,
mirrors, seats, a driver, wipers, number plates, name boards) and the writer of the glb files.

Frame (Blender, as the street kit): metres, x along the vehicle with its FRONT to +x, y to its LEFT, z up, the ground at
z = 0. Written to the props' frame (x front, y up, z = -Blender y) as every Ride UK prop is.

The vertex colour is the surface's own colour (RGB) and which surface it is (A = 16 * code + 8). M_RideTraffic
(Tools/ue_traffic_kit.py) reads the code and the component's Custom Primitive Data:

    0-2  the livery's main colour      3-5  its second colour      6  the operator's row on the name boards
    7    headlamps (0 off, 0.5 dipped, 1 main)   8 side and tail lamps   9 brake lamps
    10   left indicator   11 right indicator   12 reversing lamp   13 amber beacon   14 hazards

UV0 is metres (box-projected, for the material's fine grain); UV1 is the name boards' place in T_TrafficNames
(Tools/traffic/names.py) and, everywhere else, (dirt, 0).
"""
import json
import math
import os
import struct
import sys

import bpy  # noqa: F401
import numpy as np
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
sys.path.insert(0, TOOLS)
import blender_street_kit as K  # noqa: E402

ROOT = os.path.dirname(TOOLS)
OUT = os.path.join(ROOT, "Data", "RideUK", "Traffic")

# The surfaces (their codes are M_RideTraffic's; keep in step with Tools/ue_traffic_kit.py TRAFFIC_HLSL).
SURF = {
    "paint": 0,       # painted body panels in their own colour (gloss)
    "liveryA": 1,     # painted in the livery's main colour (the vertex RGB is a shade: 1 = as is)
    "liveryB": 2,     # painted in the livery's second colour
    "plastic": 3,     # black or grey moulded plastic: bumpers, arch liners, mirror backs
    "metal": 4,       # chrome, polished alloy, galvanised steel
    "rubber": 5,      # tyres, seals, mud flaps
    "head": 6,        # headlamp lenses: lit by 7
    "tail": 7,        # red side/tail lamps: lit by 8, brighter by 9
    "brake": 8,       # red brake-only lamps: lit by 9
    "indL": 9,        # amber indicators, the left side: blink by 10 or 14
    "indR": 10,       # the right side: blink by 11 or 14
    "reverse": 11,    # white reversing lamps: lit by 12
    "beacon": 12,     # amber beacons: flash by 13
    "board": 13,      # a name board: the livery's main colour, the operator's name in its second (UV1 in the atlas)
    "interior": 14,   # matt cloth, carpet, dash plastic
    "chassis": 15,    # bare and dirty steel under the vehicle
}
GLASS = "glass"       # a second material slot: M_RideTrafficGlass (see-through)

# (linear colours)
WHITE = (0.8, 0.8, 0.78)
BLACK = (0.018, 0.018, 0.02)
DARK = (0.035, 0.036, 0.04)
GREY = (0.25, 0.26, 0.27)
CHROME = (0.75, 0.75, 0.74)
ALLOY = (0.55, 0.56, 0.57)
STEEL = (0.3, 0.3, 0.3)
TYRE = (0.02, 0.02, 0.021)
LENS_CLEAR = (0.7, 0.7, 0.68)
LENS_RED = (0.5, 0.02, 0.015)
LENS_AMBER = (0.65, 0.25, 0.02)
PLATE_W = (0.78, 0.78, 0.76)
PLATE_Y = (0.78, 0.6, 0.06)
CLOTH = (0.03, 0.032, 0.036)
SKIN = (0.42, 0.27, 0.19)
HIVIS = (0.75, 0.55, 0.02)
GLASS_TINT = (0.30, 0.34, 0.36)      # glass: RGB its tint, A how dark (0 clear .. 1 privacy)


class Model:
    """A model: its parts (object, surface, colour, dirt), the name it is written as."""
    def __init__(self, name, lod):
        self.name, self.lod = name, lod
        self.parts = []

    def add(self, obj, surface, rgb=WHITE, dirt=0.15, uv1=None):
        """Adds a part; uv1 a function of the part's world-space corner -> (u, v) for a name board."""
        self.parts.append((obj, surface, tuple(rgb), dirt, uv1))
        return obj

    def mirror_y(self, objs):
        """Copies of the given objects mirrored left to right (y -> -y), added with the same surfaces;
        an indicator's side is swapped."""
        out = []
        index = {id(p[0]): p for p in self.parts}
        for ob in objs:
            p = index[id(ob)]
            me = ob.data.copy()
            c = bpy.data.objects.new(ob.name + "_m", me)
            bpy.context.scene.collection.objects.link(c)
            for m in ob.modifiers:
                n = c.modifiers.new(m.name, m.type)
                for k in ("width", "segments", "limit_method", "harden_normals", "operation", "solver", "object"):
                    if hasattr(m, k):
                        try:
                            setattr(n, k, getattr(m, k))
                        except Exception:
                            pass
            c.matrix_world = Matrix.Scale(-1, 4, Vector((0, 1, 0))) @ ob.matrix_world
            surf = {"indL": "indR", "indR": "indL"}.get(p[1], p[1])
            self.parts.append((c, surf, p[2], p[3], p[4]))
            out.append(c)
        return out


def seg(lod, hi, mid, lo):
    return (hi, mid, lo)[lod]


# --- shapes -----------------------------------------------------------------------------------------------------------

def obj(name, verts, faces, sharp=35.0):
    return K._object(name, verts, faces, sharp)


def box(name, centre, size, rot=None, bevel=0.0):
    return K.box(name, centre, size, bevel=bevel, rot=rot)


def rbox(name, centre, size, r=0.03, n=3, rot=None):
    """A box with rounded edges (a bevel of radius r in n segments), its faces flat."""
    r = min(r, min(size) * 0.49)
    ob = K.box(name, (0, 0, 0), size)
    if r > 0 and n > 0:
        m = ob.modifiers.new("bevel", "BEVEL")
        m.width = r
        m.segments = n
        m.limit_method = "NONE"
        m.harden_normals = False
    R = rot if rot is not None else Matrix.Identity(4)
    ob.matrix_world = Matrix.Translation(Vector(centre)) @ R
    return ob


lathe = K.lathe


def ring(name, prof, n, at=(0.0, 0.0, 0.0)):
    """A closed profile [(radius, z)] turned about z into a ring (a tyre, a rim's lip): no caps."""
    verts, faces = [], []
    m = len(prof)
    for k in range(n):
        a = 2 * math.pi * k / n
        c, s = math.cos(a), math.sin(a)
        for r, z in prof:
            verts.append((at[0] + r * c, at[1] + r * s, at[2] + z))
    for k in range(n):
        k1 = (k + 1) % n
        for i in range(m):
            i1 = (i + 1) % m
            faces.append((k * m + i, k * m + i1, k1 * m + i1, k1 * m + i))
    return obj(name, verts, faces, 50.0)
sweep = K.sweep
rod = K.rod


def section(zb, zt, hwb, hwt, rb, rt, n, cx=0.0):
    """A rounded-rectangle cross section in (y, z), anticlockwise seen from the front (+x): from the bottom's middle
    round the left side, over the top and down the right side. Half width hwb at the bottom, hwt at the top
    (tumblehome), corner radii rb (bottom) and rt (top), n segments a corner. 4n + 4 points."""
    rb = min(rb, (zt - zb) * 0.49, hwb * 0.98)
    rt = min(rt, (zt - zb) * 0.49, hwt * 0.98)
    pts = []
    # (bottom left corner, from the bottom face to the side)
    for k in range(n + 1):
        a = -math.pi / 2 + (math.pi / 2) * k / n
        pts.append((hwb - rb + rb * math.cos(a), zb + rb + rb * math.sin(a)))
    for k in range(n + 1):
        a = (math.pi / 2) * k / n
        pts.append((hwt - rt + rt * math.cos(a), zt - rt + rt * math.sin(a)))
    for k in range(n + 1):
        a = math.pi / 2 + (math.pi / 2) * k / n
        pts.append((-hwt + rt + rt * math.cos(a), zt - rt + rt * math.sin(a)))
    for k in range(n + 1):
        a = math.pi + (math.pi / 2) * k / n
        pts.append((-hwb + rb + rb * math.cos(a), zb + rb + rb * math.sin(a)))
    return [(cx + y, z) for y, z in pts]


def resample(stations, step):
    """Stations filled in (linearly) so none is more than step apart along x: flat sides then shade evenly."""
    out = [stations[0]]
    for a, b in zip(stations, stations[1:]):
        k = max(1, int(math.ceil((b[0] - a[0]) / step - 1e-6)))
        for i in range(1, k + 1):
            t = i / k
            out.append(tuple(av + (bv - av) * t for av, bv in zip(a, b)))
    return out


def loft(name, stations, n, sharp=40.0, cap0=True, cap1=True, step=None):
    """A solid lofted along x through rounded-rectangle sections: stations [(x, zb, zt, hwb, hwt, rb, rt)] from the
    back to the front (x rising). Ends capped flat. step fills in stations no more than that apart."""
    if step:
        stations = resample(stations, step)
    verts, faces = [], []
    rings = []
    for st in stations:
        x = st[0]
        sec = section(*st[1:], n)
        ring = []
        for y, z in sec:
            ring.append(len(verts))
            verts.append((x, y, z))
        rings.append(ring)
    m = len(rings[0])
    for A, B in zip(rings, rings[1:]):
        for k in range(m):
            faces.append((A[k], A[(k + 1) % m], B[(k + 1) % m], B[k]))
    if cap0:
        faces.append(tuple(rings[0]))
    if cap1:
        faces.append(tuple(reversed(rings[-1])))
    return obj(name, verts, faces, sharp)


def prism(name, pts, y0, y1, sharp=35.0):
    """A side-view outline [(x, z)] (anticlockwise seen from +y) pushed across from y0 to y1."""
    n = len(pts)
    verts = [(x, y0, z) for x, z in pts] + [(x, y1, z) for x, z in pts]
    faces = [tuple(range(n))[::-1], tuple(range(n, 2 * n))]
    for k in range(n):
        k1 = (k + 1) % n
        faces.append((k, k1, n + k1, n + k))
    return obj(name, verts, faces, sharp)


def quad(name, a, b, c, d):
    """A one-sided sheet a b c d (anticlockwise seen from its front)."""
    return obj(name, [a, b, c, d], [(0, 1, 2, 3)])


def poly(name, pts):
    """A one-sided flat polygon (anticlockwise seen from its front)."""
    return obj(name, pts, [tuple(range(len(pts)))])


def arc_band(name, x, zc, R, a0, a1, y0, y1, thick, n):
    """A curved strip (a wheel arch's lip): radius R about (x, zc) from angle a0 to a1 (0 = +x, pi/2 = up), across
    from y0 to y1, thick outward."""
    verts, faces = [], []
    for i in range(n + 1):
        a = a0 + (a1 - a0) * i / n
        c, s = math.cos(a), math.sin(a)
        for r in (R, R + thick):
            for y in (y0, y1):
                verts.append((x + r * c, y, zc + r * s))
    for i in range(n):
        b0, b1 = i * 4, (i + 1) * 4
        # (inner, outer, both ends)
        faces += [(b0 + 0, b0 + 1, b1 + 1, b1 + 0), (b0 + 3, b0 + 2, b1 + 2, b1 + 3),
                  (b0 + 2, b0 + 0, b1 + 0, b1 + 2), (b0 + 1, b0 + 3, b1 + 3, b1 + 1)]
    faces.append((0, 1, 3, 2))
    e = n * 4
    faces.append((e + 2, e + 3, e + 1, e + 0))
    return obj(name, verts, faces, 40.0)


def cut(ob, cutter):
    """Subtracts cutter from ob (exact boolean, applied when the model is written); the cutter is hidden."""
    m = ob.modifiers.new("cut", "BOOLEAN")
    m.operation = "DIFFERENCE"
    m.solver = "EXACT"
    m.object = cutter
    cutter.hide_render = True
    cutter.hide_viewport = True
    return ob


def wheel_cutter(x, zc, r, hw, nseg=32):
    """A cylinder across the vehicle (axis y) for cutting a pair of wheel arches."""
    c = lathe("archcut", [(r, -hw), (r, hw)], nseg)
    c.matrix_world = Matrix.Translation((x, 0, zc)) @ Matrix.Rotation(math.pi / 2, 4, "X")
    return c


# --- fittings ---------------------------------------------------------------------------------------------------------

def lamp(M, name, centre, size, surface, rgb, facing="x", r=0.012, lod=0, bezel=True):
    """A lamp: its lens (a rounded block whose outer face is the lens) and, close up, a dark bezel behind it.
    facing x (front, +x), -x (back), y (left side), -y (right side)."""
    lens = rbox(name, centre, size, r=r if lod == 0 else 0.0, n=2 if lod == 0 else 0)
    M.add(lens, surface, rgb, 0.05)
    if bezel and lod == 0:
        s = list(size)
        c = list(centre)
        ax = {"x": 0, "-x": 0, "y": 1, "-y": 1}[facing]
        sg = -1 if facing in ("x", "y") else 1
        s[ax] *= 0.6
        c[ax] += sg * size[ax] * 0.45
        s[(ax + 1) % 3 if ax != 2 else 0] += 0.02
        s[2] += 0.02
        M.add(box(name + "_bezel", c, s), "plastic", BLACK, 0.1)
    return lens


def round_lamp(M, name, at, r, surface, rgb, facing=(1, 0, 0), depth=0.04, lod=0):
    """A round lamp lens (a shallow dome) facing out along `facing`."""
    n = seg(lod, 20, 10, 6)
    prof = [(0.0, -depth), (r, -depth), (r, 0.0), (r * 0.8, depth * 0.35), (0.0, depth * 0.5)] if lod < 2 else [(0.0, -depth), (r, -depth), (r, 0.0), (0.0, 0.0)]
    ob = lathe(name, prof, n)
    f = Vector(facing).normalized()
    q = Vector((0, 0, 1)).rotation_difference(f)
    ob.matrix_world = Matrix.Translation(Vector(at)) @ q.to_matrix().to_4x4()
    M.add(ob, surface, rgb, 0.05)
    return ob


def plate(M, x, z, front, lod, w=0.52, h=0.11):
    """A blank number plate (white at the front, yellow at the back): no writing."""
    sg = 1 if front else -1
    ob = rbox("plate", (x, 0.0, z), (0.012, w, h), r=0.008 if lod == 0 else 0.0, n=1 if lod == 0 else 0)
    M.add(ob, "paint", PLATE_W if front else PLATE_Y, 0.1)
    return ob


def mirror_arm(M, base, side, lod, reach=0.25, drop=0.0, head=(0.06, 0.2, 0.32), rgb=BLACK, twin=False):
    """A door mirror on an arm: base (x, y, z) on the left side (side 1) or right (-1, y mirrored by the caller's
    base); the head reaches out by reach and down by drop."""
    x, y, z = base
    hx, hy, hz = head
    hc = (x + 0.04, y + side * (reach + hy * 0.5), z - drop)
    if lod < 2:
        M.add(rod("mirror_arm", (x - 0.03, y, z), (hc[0] - 0.02, hc[1] - side * hy * 0.3, hc[2] + hz * 0.3), 0.014, 6), "plastic", rgb, 0.1)
        if drop > 0.1:
            M.add(rod("mirror_arm2", (x - 0.03, y, z - drop * 1.2), (hc[0] - 0.02, hc[1] - side * hy * 0.3, hc[2] - hz * 0.3), 0.012, 6), "plastic", rgb, 0.1)
    M.add(rbox("mirror_head", hc, (hx, hy, hz), r=0.025 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "plastic", rgb, 0.1)
    if lod < 2:
        M.add(box("mirror_glass", (hc[0] - hx * 0.5 - 0.002, hc[1], hc[2]), (0.004, hy * 0.86, hz * 0.88)), "metal", (0.5, 0.55, 0.6), 0.0)
    if twin and lod < 2:
        wc = (hc[0], hc[1], hc[2] - hz * 0.5 - 0.12)
        M.add(rbox("mirror_wide", wc, (hx, hy * 0.9, 0.18), r=0.02 if lod == 0 else 0.0, n=2 if lod == 0 else 0), "plastic", rgb, 0.1)
        M.add(box("mirror_wide_glass", (wc[0] - hx * 0.5 - 0.002, wc[1], wc[2]), (0.004, hy * 0.78, 0.15)), "metal", (0.5, 0.55, 0.6), 0.0)


def seat(M, x, y, zf, lod, w=0.5, back=0.75, rgb=CLOTH, base_h=0.42, high=True):
    """A cab or bus seat: cushion at zf + base_h, a raked back, a head restraint."""
    n = 2 if lod == 0 else 0
    rr = 0.04 if lod == 0 else 0.0
    M.add(rbox("seat_base", (x, y, zf + base_h - 0.06), (0.48, w, 0.13), r=rr, n=n), "interior", rgb, 0.1)
    if lod < 2:
        M.add(box("seat_frame", (x, y, zf + (base_h - 0.12) * 0.5), (0.36, w * 0.7, base_h - 0.12)), "interior", DARK, 0.2)
    rot = Matrix.Rotation(math.radians(-12), 4, "Y")
    M.add(rbox("seat_back", (x - 0.24 - back * 0.5 * math.sin(math.radians(12)), y, zf + base_h + back * 0.5), (0.12, w, back), r=rr, n=n, rot=rot), "interior", rgb, 0.1)
    if high and lod == 0:
        M.add(rbox("seat_head", (x - 0.3 - back * math.sin(math.radians(12)), y, zf + base_h + back + 0.12), (0.1, w * 0.55, 0.2), r=0.04, n=2, rot=rot), "interior", rgb, 0.1)


def steering_wheel(M, at, tilt_deg, r, lod):
    """A steering wheel at `at`, its rim tilted back by tilt_deg from upright, its column down and forward."""
    if lod == 2:
        return
    n = seg(lod, 24, 10, 6)
    pts = [(r * math.cos(2 * math.pi * k / n), r * math.sin(2 * math.pi * k / n), 0.0) for k in range(n + 1)]
    rim = sweep("wheel_rim", pts, 0.017, 6 if lod == 0 else 4, cap=False)
    T = Matrix.Translation(Vector(at)) @ Matrix.Rotation(math.radians(90 - tilt_deg), 4, "Y")
    rim.matrix_world = T
    M.add(rim, "interior", DARK, 0.05)
    hub = lathe("wheel_hub", [(0.0, -0.03), (r * 0.32, -0.03), (r * 0.3, 0.02), (0.0, 0.03)], 12 if lod == 0 else 6)
    hub.matrix_world = T
    M.add(hub, "interior", DARK, 0.05)
    if lod == 0:
        for a in (0.0, math.pi, -math.pi / 2):
            sp = rod("spoke", (0, 0, 0), (r * math.cos(a), r * math.sin(a), 0.0), 0.012, 5)
            sp.matrix_world = T
            M.add(sp, "interior", DARK, 0.05)
    col = rod("column", (0, 0, -0.03), (0, 0, -0.35), 0.03, 8)
    col.matrix_world = T
    M.add(col, "interior", DARK, 0.05)


def driver(M, x, y, zs, lod, hands_at=None, top=(0.06, 0.07, 0.09), hivis=False):
    """A seated driver: hips on the seat at zs (the cushion's top), body upright with a slight rake, arms to the
    wheel at hands_at (x, z). Plain dark clothes (or a hi-vis vest), no face detail: seen through glass."""
    if lod == 2:
        return
    body = HIVIS if hivis else top
    n = 2 if lod == 0 else 0
    rr = 0.05 if lod == 0 else 0.0
    # (thighs forward from the hips, shins down)
    for s in (-1, 1):
        yy = y + s * 0.1
        M.add(rbox("thigh", (x + 0.22, yy, zs + 0.08), (0.44, 0.15, 0.15), r=rr, n=n), "interior", (0.03, 0.035, 0.05), 0.1)
        if lod == 0:
            M.add(rbox("shin", (x + 0.46, yy, zs - 0.18), (0.13, 0.12, 0.44), r=0.04, n=2), "interior", (0.03, 0.035, 0.05), 0.1)
    rot = Matrix.Rotation(math.radians(-10), 4, "Y")
    M.add(rbox("torso", (x - 0.04, y, zs + 0.36), (0.24, 0.42, 0.56), r=0.08 if lod == 0 else 0.0, n=n, rot=rot), "interior", body, 0.1)
    head = lathe("head", [(0.0, -0.11), (0.07, -0.1), (0.095, -0.03), (0.095, 0.04), (0.07, 0.1), (0.0, 0.12)], 12 if lod == 0 else 6, at=(x - 0.06, y, zs + 0.8))
    M.add(head, "interior", SKIN, 0.1)
    if lod == 0:
        M.add(lathe("neck", [(0.045, 0.0), (0.045, 0.1)], 8, at=(x - 0.06, y, zs + 0.64)), "interior", SKIN, 0.1)
        M.add(lathe("hair", [(0.0, 0.03), (0.1, 0.03), (0.098, 0.08), (0.07, 0.125), (0.0, 0.135)], 12, at=(x - 0.075, y, zs + 0.8)), "interior", (0.04, 0.03, 0.02), 0.1)
    if hands_at is not None:
        hx, hz = hands_at
        for s in (-1, 1):
            sh = (x - 0.04, y + s * 0.2, zs + 0.56)
            hand = (hx, y + s * 0.16, hz)
            el = ((sh[0] + hand[0]) * 0.5 - 0.02, y + s * 0.22, (sh[2] + hand[2]) * 0.5 - 0.12)
            M.add(rod("arm_up", sh, el, 0.05, 6 if lod == 0 else 4), "interior", body, 0.1)
            M.add(rod("arm_low", el, hand, 0.042, 6 if lod == 0 else 4), "interior", body, 0.1)
            if lod == 0:
                M.add(lathe("hand", [(0.0, -0.04), (0.035, -0.03), (0.035, 0.03), (0.0, 0.04)], 8, at=hand), "interior", SKIN, 0.1)


def wiper(M, pivot, length, ang_deg, glass_normal, lod):
    """A wiper parked along the bottom of a screen: its arm from the pivot, along the screen's slope."""
    if lod == 2:
        return
    a = math.radians(ang_deg)
    px, py, pz = pivot
    nx, nz = glass_normal
    # (the screen's direction up its slope, in x-z, and along it in y)
    ux, uz = -nz, nx
    end = (px + ux * length * math.sin(a) + nx * 0.02, py + length * math.cos(a), pz + uz * length * math.sin(a) + nz * 0.02)
    M.add(rod("wiper_arm", (px + nx * 0.02, py, pz + nz * 0.02), end, 0.008, 4), "plastic", BLACK, 0.1)
    if lod == 0:
        M.add(rod("wiper_blade", (end[0] - ux * 0.015, end[1] - length * 0.45, end[2] - uz * 0.015),
                  (end[0] + ux * 0.015, end[1] + length * 0.45 * 0.2, end[2] + uz * 0.015), 0.009, 4), "rubber", BLACK, 0.1)


def board(M, name, corners, aspect=None, surface="board", rgb=WHITE, display=False):
    """A name board: one sheet a b c d (anticlockwise from the bottom left, seen from outside), lying on a panel. Its
    UV1 shows the middle of an atlas row as wide as the board's aspect allows (Tools/traffic/names.py ROW_ASPECT); a
    display's v is 4 up (M_RideTraffic draws it lit, the destination's row)."""
    a, b, c, d = [Vector(p) for p in corners]
    w = (b - a).length
    h = (d - a).length
    asp = aspect or (w / max(h, 1e-6))
    import names as NM
    # (a board narrower than the text's 6:1 shows the whole text, letterboxed: v outside 0..1 is plain board)
    half = max(min(asp, NM.ROW_ASPECT), NM.TEXT_ASPECT) / NM.ROW_ASPECT * 0.5
    vh = max(1.0, NM.TEXT_ASPECT / asp)
    ob = quad(name, a, b, c, d)

    def uv1(p):
        p = Vector(p)
        s = (p - a).dot((b - a).normalized()) / w
        t = (p - a).dot((d - a).normalized()) / h
        # (a destination display: v moved up by 4, so the material knows it: lit amber on black, the destination row)
        return (0.5 - half + 2 * half * s, 0.5 + (t - 0.5) * vh + (4.0 if display else 0.0))
    M.add(ob, surface, rgb, 0.05, uv1=uv1)
    return ob


def side_strip(M, name, x0, x1, y, z0, z1, surface, rgb, out=1, depth=0.004, dirt=0.1):
    """A flat strip proud of a flat side (y) by depth: shut lines, rubbing strips, stripes."""
    M.add(box(name, ((x0 + x1) * 0.5, y + out * depth * 0.5, (z0 + z1) * 0.5), (abs(x1 - x0), depth, abs(z1 - z0))), surface, rgb, dirt)


def glass(M, name, pts, tint=GLASS_TINT, dark=0.15):
    """A pane of glass: one sheet (the material is two-sided), pts anticlockwise from outside."""
    ob = poly(name, pts)
    M.add(ob, GLASS, tint, dark)
    return ob


# --- writing ----------------------------------------------------------------------------------------------------------

def _to_frame(a):
    return np.stack([a[:, 0], a[:, 2], -a[:, 1]], 1)


def gather(M):
    """The model's triangles per material slot ('body', 'glass'): positions, normals (props' frame), RGBA bytes, UV0,
    UV1; corners shared where all of them agree."""
    dg = bpy.context.evaluated_depsgraph_get()
    out = {"body": ([], [], [], [], []), "glass": ([], [], [], [], [])}
    for ob, surface, rgb, dirt, uv1f in M.parts:
        if ob.hide_render:
            continue
        ev = ob.evaluated_get(dg)
        me = ev.to_mesh()
        me.calc_loop_triangles()
        mw = ob.matrix_world
        nw = mw.to_3x3().inverted().transposed()
        co = np.array([mw @ v.co for v in me.vertices], np.float64)
        if len(me.loops) == 0:
            ev.to_mesh_clear()
            continue
        cn = np.zeros((len(me.loops), 3))
        me.corner_normals.foreach_get("vector", cn.ravel())
        cn = np.array([nw @ Vector(n) for n in cn])
        cn /= np.maximum(np.linalg.norm(cn, axis=1, keepdims=True), 1e-9)
        slot = "glass" if surface == GLASS else "body"
        P, N, C, U0, U1 = out[slot]
        for lt in me.loop_triangles:
            vi = list(lt.vertices)
            li = list(lt.loops)
            p = co[vi]
            fn = np.cross(p[1] - p[0], p[2] - p[0])
            ax = int(np.argmax(np.abs(fn)))
            uv = p[:, [0, 1]] if ax == 2 else (p[:, [1, 2]] if ax == 0 else p[:, [0, 2]])
            P.append(p); N.append(cn[li]); U0.append(uv)
            rgba = np.zeros((3, 4))
            rgba[:, :3] = rgb
            if slot == "glass":
                rgba[:, 3] = dirt
                U1.append(np.zeros((3, 2)))
            else:
                rgba[:, 3] = (SURF[surface] * 16 + 8) / 255.0
                if uv1f is not None:
                    U1.append(np.array([uv1f(q) for q in p]))
                else:
                    d = np.clip(dirt + 0.5 * np.clip(1.0 - (p[:, 2] + 0.1) / 0.8, 0, 1), 0, 1)
                    U1.append(np.stack([d, np.zeros(3)], 1))
            C.append(rgba)
        ev.to_mesh_clear()
    prims = []
    for slot in ("body", "glass"):
        P, N, C, U0, U1 = out[slot]
        if not P:
            continue
        P = _to_frame(np.concatenate(P)); N = _to_frame(np.concatenate(N))
        C = np.round(np.clip(np.concatenate(C), 0, 1) * 255.0).astype(np.uint8)
        U0 = np.concatenate(U0); U1 = np.concatenate(U1)
        key = np.concatenate([np.round(P, 4), np.round(N, 3), C.astype(np.float64), np.round(U0, 4), np.round(U1, 4)], 1)
        _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
        tris = inv.reshape(-1).astype(np.int64).reshape(-1, 3)
        prims.append((slot, P[first], N[first], C[first], U0[first], U1[first], tris))
    return prims


def write_glb(path, name, prims):
    """A glTF 2.0 binary: one mesh, a primitive per material slot (named materials 'traffic_body', 'traffic_glass',
    which become the mesh's slot names in UE), float positions/normals/UVs, uint8 RGBA colour."""
    blobs, views, accs = [], [], []
    off = 0

    def add(arr, target, comp, typ, count, norm=False, minmax=False):
        nonlocal off
        b = arr.tobytes()
        pad = (-len(b)) % 4
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(b), "target": target})
        a = {"bufferView": len(views) - 1, "componentType": comp, "count": count, "type": typ}
        if norm:
            a["normalized"] = True
        if minmax:
            a["min"] = arr.min(0).tolist(); a["max"] = arr.max(0).tolist()
        accs.append(a)
        blobs.append(b + b"\0" * pad); off += len(b) + pad
        return len(accs) - 1

    materials, primitives = [], []
    for slot, P, N, C, U0, U1, T in prims:
        attrs = {
            "POSITION": add(np.ascontiguousarray(P, np.float32), 34962, 5126, "VEC3", len(P), minmax=True),
            "NORMAL": add(np.ascontiguousarray(N, np.float32), 34962, 5126, "VEC3", len(P)),
            "TEXCOORD_0": add(np.ascontiguousarray(U0, np.float32), 34962, 5126, "VEC2", len(P)),
            "TEXCOORD_1": add(np.ascontiguousarray(U1, np.float32), 34962, 5126, "VEC2", len(P)),
            "COLOR_0": add(np.ascontiguousarray(C, np.uint8), 34962, 5121, "VEC4", len(P), norm=True),
        }
        small = len(P) < 65536
        idx = np.ascontiguousarray(T, np.uint16 if small else np.uint32).ravel()
        ia = add(idx, 34963, 5123 if small else 5125, "SCALAR", len(idx))
        materials.append({"name": "traffic_" + slot, "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1]},
                          "doubleSided": slot == "glass"} | ({"alphaMode": "BLEND"} if slot == "glass" else {}))
        primitives.append({"attributes": attrs, "indices": ia, "mode": 4, "material": len(materials) - 1})
    gl = {
        "asset": {"version": "2.0", "generator": "torque-shed-ue Tools/traffic/kit.py"},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"name": name, "primitives": primitives}], "materials": materials,
        "buffers": [{"byteLength": off}], "bufferViews": views, "accessors": accs,
    }
    js = json.dumps(gl, separators=(",", ":")).encode()
    js += b" " * ((-len(js)) % 4)
    bin_ = b"".join(blobs)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(bin_)))
        f.write(struct.pack("<II", len(js), 0x4E4F534A)); f.write(js)
        f.write(struct.pack("<II", len(bin_), 0x004E4942)); f.write(bin_)


def write(M):
    """Writes the model; returns its triangle count and bounds (props' frame)."""
    os.makedirs(OUT, exist_ok=True)
    prims = gather(M)
    write_glb(os.path.join(OUT, M.name + ".glb"), M.name, prims)
    n = sum(len(p[6]) for p in prims)
    allp = np.concatenate([p[1] for p in prims])
    return n, allp.min(0).tolist(), allp.max(0).tolist()


def clear():
    for ob in list(bpy.data.objects):
        bpy.data.objects.remove(ob, do_unlink=True)
    for me in list(bpy.data.meshes):
        bpy.data.meshes.remove(me)
