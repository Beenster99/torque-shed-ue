"""The traffic's tractor and its trailer (AI traffic plan stage 5): the farm pack's own detailed tractor
(Tools/blender_tractor.py farm_tractor, our design) and twin-axle tipper (Tools/blender_farm_machines.py tipper), taken
here as they are made with their wheels lifted out (the game turns those) and their surfaces put into M_RideTraffic's:
the body in the livery's main colour, the wheels' centres and the stripe in its second, the lamps lit by the game.

    tractor          the four-wheel-drive tractor with its cab, front weight and linkage
    tractor_trailer  the twin-axle tipping trailer it pulls on the road, hitched at the tractor's drawbar

Wheels: SM_TrafficWheel_tractor_front, _tractor_rear and _farm_trailer, made with the same wheel makers.
"""
import math

import bpy  # noqa: F401
from mathutils import Matrix, Vector

import kit
import blender_tractor as T
import blender_farm_machines as F

LIV = T.LIVERIES[0]           # (body, wheels, roof, stripe): the game recolours them
HITCH_X = -2.25               # the tractor's drawbar pin (behind its rear linkage)


def _close(a, b):
    return all(abs(x - y) < 1e-4 for x, y in zip(a, b))


def _convert(src, name, lod, livery, front_x=2.0):
    """A farm pack model (street kit surfaces) as a traffic model."""
    body, rim, roof, stripe = livery
    M = kit.Model(name, lod)
    for p in src.parts:
        ob, s, rgb, dirt = p.obj, p.surface, tuple(p.rgb), p.dirt
        if getattr(p, "_wheel", False):
            ob.hide_render = True
            continue
        c = ob.matrix_world @ (sum((Vector(v) for v in ob.bound_box), Vector()) / 8.0)
        if s == "enamel":
            if _close(rgb, body) or _close(rgb, roof):
                s, rgb = "liveryA", kit.WHITE
            elif _close(rgb, rim) or _close(rgb, stripe):
                s, rgb = "liveryB", kit.WHITE
            else:
                s = "paint"
        elif s == "paint":
            s = "rubber" if _close(rgb, T.TYRE) or _close(rgb, F.TYRE) else "paint"
        elif s in ("steel", "galv"):
            s = "metal"
        elif s in ("glaze", "glass"):
            s = kit.GLASS
            rgb, dirt = kit.GLASS_TINT, 0.08
        elif s == "lens":
            if ob.name.startswith("beacon"):
                s = "beacon"
            elif rgb[0] > 0.5 and rgb[1] > 0.15 and rgb[2] < 0.1:      # amber
                s = "indL" if c.y > 0 else "indR"
            elif rgb[1] < 0.1:                                       # red
                s = "tail"
            else:
                s = "head" if c.x > front_x else "paint"
        elif s in ("timber", "concrete"):
            s = "paint"
        M.parts.append((ob, s, rgb, dirt, None))
    return M


def _mark_wheels(mod, fn_name):
    """Wraps a module's wheel maker so the parts it adds are marked (and left out of the body)."""
    orig = getattr(mod, fn_name)

    def wrapped(M, *a, **k):
        n0 = len(M.parts)
        r = orig(M, *a, **k)
        for p in M.parts[n0:]:
            p._wheel = True
        return r
    setattr(mod, fn_name, wrapped)
    return orig


_T_WHEEL = _mark_wheels(T, "wheel")
_F_WHEEL = _mark_wheels(F, "wheel")


def tractor(name, lod):
    src = T.tractor(name, 0, lod)
    M = _convert(src, name, lod, LIV)
    # (the driver in the cab, hands on the wheel; the cab: x -1.95 .. -0.15 from its floor at 1.32)
    kit.driver(M, -1.95 + 1.8 * 0.42 - 0.05, 0.0, 1.32 + 0.38 + 0.08, lod, hands_at=(-0.15 - 0.5, 1.32 + 0.8), top=(0.1, 0.12, 0.08))
    # (the drawbar's hitch behind the linkage)
    M.add(kit.box("hitch", (HITCH_X + 0.2, 0.0, 0.62), (0.4, 0.14, 0.08)), "chassis", kit.DARK, 0.6)
    V = type("V", (), {})()
    xr, hr, Rr, wr = T.REAR
    xf, hf, Rf, wf = T.FRONT
    V.wheel_list = [(xf, hf, "tractor_front"), (xf, -hf, "tractor_front"), (xr, hr, "tractor_rear"), (xr, -hr, "tractor_rear")]
    V.hitch = HITCH_X
    return M, V


TRAILER_WHEELS = [(-0.95, 0.92), (0.1, 0.92)]


def tractor_trailer(name, lod):
    src = F.tipper(name, lod)
    M = _convert(src, name, lod, (F.TIPPER, (0.42, 0.42, 0.4), F.TIPPER, (0.5, 0.29, 0.04)), front_x=99.0)
    # (its lamps at the back: tail, brake, indicators, which the farm pack draws as plain red)
    for s in (1, -1):
        kit.lamp(M, "trailer_ind", (-3.14, s * 1.05, 1.25), (0.03, 0.1, 0.08), "indL" if s > 0 else "indR", kit.LENS_AMBER, "-x", lod=lod)
        kit.lamp(M, "trailer_brake", (-3.14, s * 0.82, 1.25), (0.03, 0.1, 0.08), "brake", kit.LENS_RED, "-x", lod=lod)
    kit.plate(M, -3.15, 0.85, False, lod)
    V = type("V", (), {})()
    V.wheel_list = [(x, s * y, "farm_trailer") for x, y in TRAILER_WHEELS for s in (1, -1)]
    V.hitch = 4.1          # (the drawbar's eye, at the front)
    return M, V


def wheel_model(wid, lod):
    """The tractor's and trailer's wheels as traffic wheels: centred, axle along y, outer face +y."""
    name = "SM_TrafficWheel_" + wid + ("" if lod == 0 else "_LOD%d" % lod)
    src = T.K.Model(name) if hasattr(T.K, "Model") else None
    src = T.K.Model(name)
    if wid == "tractor_front":
        x, half, R, w = T.FRONT
        _T_WHEEL(src, (0.0, 0.0, R, w), 1, LIV[1], lod)
    elif wid == "tractor_rear":
        x, half, R, w = T.REAR
        _T_WHEEL(src, (0.0, 0.0, R, w), 1, LIV[1], lod)
    else:
        R = 0.52
        _F_WHEEL(src, 0.0, 0.0, R, R, 0.42, (0.42, 0.42, 0.4), lod, 12, out=1)
    for p in src.parts:
        p.obj.matrix_world = Matrix.Translation((0.0, 0.0, -R if wid != "farm_trailer" else -R)) @ p.obj.matrix_world
    M = _convert(src, name, lod, (LIV[0], LIV[1], LIV[0], LIV[3]) if wid != "farm_trailer" else ((9, 9, 9), (0.42, 0.42, 0.4), (9, 9, 9), (9, 9, 9)))
    return M, R


WHEEL_SIZES = {"tractor_front": (T.FRONT[2], T.FRONT[3]), "tractor_rear": (T.REAR[2], T.REAR[3]), "farm_trailer": (0.52, 0.42)}
MODELS = {"tractor": tractor, "tractor_trailer": tractor_trailer}
