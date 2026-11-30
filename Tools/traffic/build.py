"""The traffic's vehicles (AI traffic plan stage 5, approved by beenster Nov 30 2026): builds every model and wheel at its
three levels of detail into Data/RideUK/Traffic, the names atlas, and traffic.json, which World/TorqueTraffic reads
(its kinds are TrafficCore.h's EKind names). Our own designs and made-up operators only; no maker's name anywhere.

    python3 Tools/traffic/build.py                 everything (bpy from pip, Blender 4.2 or later)
    python3 Tools/traffic/build.py van_panel coach just these models (traffic.json keeps the others' rows)
    python3 Tools/traffic/build.py --render DIR    and a picture of each model (for checking, not a review sheet)

Each model: SM_Traffic_<id>.glb with hand-made _LOD1 and _LOD2 (Tools/ue_traffic_kit.py sets them as its LODs); each
wheel: SM_TrafficWheel_<id>.glb, the same. Two material slots: traffic_body (M_RideTraffic) and traffic_glass
(M_RideTrafficGlass).
"""
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import numpy as np  # noqa: E402

import kit  # noqa: E402
import names  # noqa: E402
import wheels  # noqa: E402
import vans  # noqa: E402
import buses  # noqa: E402
import lorries  # noqa: E402
import tractors  # noqa: E402

BUILDERS = {**vans.MODELS, **buses.MODELS, **lorries.MODELS, **tractors.MODELS}
OP = {n: i for i, n in enumerate(names.OPERATORS)}


def L(name, a, b, op=None, w=1.0):
    """A livery: its name, main and second colour (linear), the operator's row (or none), how often it is seen."""
    return {"name": name, "a": list(a), "b": list(b), "operator": OP[op] if op else -1, "weight": w}


WHITE = (0.78, 0.78, 0.76)
SILVER = (0.45, 0.46, 0.47)
NAVY = (0.02, 0.04, 0.14)
RED = (0.45, 0.02, 0.02)
GREEN = (0.02, 0.14, 0.05)
CREAM = (0.72, 0.62, 0.42)
MAROON = (0.2, 0.015, 0.02)
BLUE = (0.02, 0.09, 0.32)
TEAL = (0.02, 0.15, 0.17)
YELLOW = (0.75, 0.5, 0.02)
GREY = (0.18, 0.19, 0.2)
BLACK = (0.02, 0.02, 0.022)

LIVERIES = {
    "van_small": [L("white", WHITE, NAVY, w=3), L("silver", SILVER, BLACK, w=1.5), L("red", RED, WHITE),
                  L("Fellgarth Plumbing", WHITE, NAVY, "Fellgarth Plumbing"), L("Kettlesing Joinery", GREEN, CREAM, "Kettlesing Joinery")],
    "van_panel": [L("white", WHITE, NAVY, w=4), L("silver", SILVER, BLACK, w=1.5), L("navy", NAVY, WHITE),
                  L("Pikestone Parcels", WHITE, RED, "Pikestone Parcels", 1.5), L("Hagg Lane Hire", WHITE, GREEN, "Hagg Lane Hire"),
                  L("Greystang Builders", YELLOW, BLACK, "Greystang Builders"), L("Swinsty Dale Dairies", WHITE, BLUE, "Swinsty Dale Dairies", 0.6)],
    "van_luton": [L("white", WHITE, NAVY, w=2), L("Brackenfold Removals", CREAM, MAROON, "Brackenfold Removals"),
                  L("Hagg Lane Hire", WHITE, GREEN, "Hagg Lane Hire")],
    "lorry_rigid": [L("white", WHITE, NAVY, w=1.5), L("Swinsty Dale Dairies", WHITE, BLUE, "Swinsty Dale Dairies"),
                    L("Foldside Farm Supplies", GREEN, YELLOW, "Foldside Farm Supplies"), L("Niddholme Fresh Foods", WHITE, GREEN, "Niddholme Fresh Foods"),
                    L("Curlewmoor Freight", BLUE, WHITE, "Curlewmoor Freight")],
    "artic": [L("white", WHITE, NAVY, w=1.5), L("Tarnbrook Logistics", NAVY, WHITE, "Tarnbrook Logistics"),
              L("Ribble & Lune Haulage", RED, WHITE, "Ribble & Lune Haulage"), L("Curlewmoor Freight", BLUE, WHITE, "Curlewmoor Freight"),
              L("Niddholme Fresh Foods", WHITE, GREEN, "Niddholme Fresh Foods")],
    "coach": [L("Throstlenest Coaches", WHITE, MAROON, "Throstlenest Coaches"), L("Hollinbeck Travel", WHITE, TEAL, "Hollinbeck Travel"),
              L("plain", SILVER, NAVY, w=0.5)],
    "bus_single": [L("Ghyllside Rider", GREEN, CREAM, "Ghyllside Rider"), L("Scarthwaite Buses", RED, WHITE, "Scarthwaite Buses")],
    "bus_double": [L("Ghyllside Rider", GREEN, CREAM, "Ghyllside Rider"), L("Scarthwaite Buses", RED, WHITE, "Scarthwaite Buses")],
    "tractor": [L("teal", tractors.T.LIVERIES[0][0], tractors.T.LIVERIES[0][1]), L("burgundy", tractors.T.LIVERIES[1][0], tractors.T.LIVERIES[1][1]),
                L("slate", tractors.T.LIVERIES[2][0], tractors.T.LIVERIES[2][1])],
}

# The kinds (TrafficCore.h EKind's json keys) and the models of each, as one or more parts (an artic is its unit and
# trailer; a tractor sometimes pulls its trailer).
KINDS = {
    "van_small": [["van_small"]],
    "van_panel": [["van_panel"]],
    "van_luton": [["van_luton"]],
    "lorry_rigid": [["lorry_rigid"]],
    "artic": [["artic_unit", "artic_trailer"]],
    "coach": [["coach"]],
    "bus_single": [["bus_single"]],
    "bus_double": [["bus_double"]],
    "tractor": [["tractor"], ["tractor", "tractor_trailer"]],
}

# Driving numbers the traffic reads (m/s, m/s2): top speed (UK limiters and limits), how briskly it pulls away and
# brakes, and how much of its speed it keeps up a steep hill (1 all of it).
HANDLING = {
    "van_small": {"top_speed": 31.0, "accel": 2.2, "brake": 4.5, "hill": 0.85},
    "van_panel": {"top_speed": 31.0, "accel": 1.8, "brake": 4.0, "hill": 0.75},
    "van_luton": {"top_speed": 28.0, "accel": 1.3, "brake": 3.5, "hill": 0.6},
    "lorry_rigid": {"top_speed": 25.0, "accel": 0.8, "brake": 3.0, "hill": 0.45},
    "artic": {"top_speed": 25.0, "accel": 0.6, "brake": 2.8, "hill": 0.35},
    "coach": {"top_speed": 27.5, "accel": 0.8, "brake": 3.0, "hill": 0.55},
    "bus_single": {"top_speed": 22.0, "accel": 1.0, "brake": 3.0, "hill": 0.55},
    "bus_double": {"top_speed": 20.0, "accel": 0.9, "brake": 3.0, "hill": 0.5},
    "tractor": {"top_speed": 11.0, "accel": 0.8, "brake": 3.0, "hill": 0.5},
}
SOUNDS = {
    "van_small": ("traffic_van", "traffic_tyres_car"), "van_panel": ("traffic_van", "traffic_tyres_car"),
    "van_luton": ("traffic_van", "traffic_tyres_car"), "lorry_rigid": ("traffic_lorry", "traffic_tyres_heavy"),
    "artic": ("traffic_lorry", "traffic_tyres_heavy"), "coach": ("traffic_coach", "traffic_tyres_heavy"),
    "bus_single": ("traffic_bus", "traffic_tyres_heavy"), "bus_double": ("traffic_bus", "traffic_tyres_heavy"),
    "tractor": ("traffic_tractor", "traffic_tyres_heavy"),
}
# The bodies' own widths (no mirrors): for solidity and gaps.
BODY_WIDTH = {"van_small": 1.84, "van_panel": 2.0, "van_luton": 2.16, "bus_single": 2.55, "bus_double": 2.55, "coach": 2.55,
              "lorry_rigid": 2.55, "artic_unit": 2.5, "artic_trailer": 2.55, "tractor": 2.45, "tractor_trailer": 2.45}
STEER_WHEELS = {"van_small", "van_panel", "van_luton", "lorry_rigid", "artic_unit", "coach", "bus_single", "bus_double", "tractor"}


def mesh_name(mid, lod):
    return "SM_Traffic_" + mid + ("" if lod == 0 else "_LOD%d" % lod)


def _vec(v):
    return [round(float(c), 3) for c in v]


def lamps_of(M):
    """Where the lamps are (vehicle frame): each headlamp's centre (for the real beams at night), each tail lamp's."""
    from mathutils import Vector
    out = {"head": [], "tail": []}
    for ob, s, rgb, dirt, uv1 in M.parts:
        if s not in ("head", "tail") or ob.hide_render:
            continue
        if not ob.name.startswith(("headlamp", "rear_tail", "rear_lamp", "trailer_brake", "lens")):
            continue
        c = ob.matrix_world @ (sum((Vector(v) for v in ob.bound_box), Vector()) / 8.0)
        out[s].append(c)
    res = {}
    for k, pts in out.items():
        if not pts:
            continue
        # (the front-most heads, the rear-most tails; one per side)
        xs = [p.x for p in pts]
        edge = max(xs) if k == "head" else min(xs)
        pick = [p for p in pts if abs(p.x - edge) < 0.6]
        sides = []
        for sg in (1, -1):
            ps = [p for p in pick if p.y * sg > 0]
            if ps:
                sides.append(_vec(sum(ps, Vector()) / len(ps)))
        res[k] = sides
    return res


def build_model(mid, render_dir=None):
    rows = {}
    for lod in (0, 1, 2):
        kit.clear()
        M, V = BUILDERS[mid](mesh_name(mid, lod), lod)
        n, lo, hi = kit.write(M)
        print("%-28s %6d triangles" % (mesh_name(mid, lod), n))
        if lod == 0:
            # (bounds back to the vehicle's frame: the props' frame is x, z up, -y)
            row = {"mesh": mesh_name(mid, 0), "triangles": [n],
                   "box": {"min": _vec((lo[0], -hi[2], lo[1])), "max": _vec((hi[0], -lo[2], hi[1]))},
                   "length": round(hi[0] - lo[0], 2), "width": BODY_WIDTH[mid], "width_mirrors": round(hi[2] - lo[2], 2),
                   "height": round(hi[1], 2)}
            row["wheels"] = [{"x": round(x, 3), "y": round(y, 3), "z": round(_wheel_r(w), 3), "wheel": w,
                              "steer": bool(mid in STEER_WHEELS and x == max(q[0] for q in V.wheel_list))} for x, y, w in V.wheel_list]
            row["lamps"] = lamps_of(M)
            if hasattr(V, "kingpin"):
                row["kingpin_x"] = round(V.kingpin, 3)
            if hasattr(V, "hitch"):
                row["hitch_x"] = round(V.hitch, 3)
            rows = row
            if render_dir:
                _render(M, V, mid, render_dir)
        else:
            rows["triangles"].append(n)
    return rows


def _wheel_r(w):
    if w in wheels.WHEELS:
        return wheels.WHEELS[w][0]
    return tractors.WHEEL_SIZES[w][0]


def build_wheel(wid):
    row = {}
    for lod in (0, 1, 2):
        kit.clear()
        if wid in wheels.WHEELS:
            M = wheels.build(wid, lod)
            size = wheels.size(wid)
        else:
            M, R = tractors.wheel_model(wid, lod)
            size = {"r": tractors.WHEEL_SIZES[wid][0], "w": tractors.WHEEL_SIZES[wid][1]}
        n, lo, hi = kit.write(M)
        print("%-28s %6d triangles" % (M.name, n))
        if lod == 0:
            row = {"mesh": M.name, "r": round(size["r"], 3), "w": round(size["w"], 3), "triangles": [n]}
        else:
            row["triangles"].append(n)
    return row


def _render(M, V, mid, out):
    import render
    render.scene(16)
    render.dress(M, livery=((0.75, 0.75, 0.73), (0.05, 0.12, 0.35)))
    objs = [p[0] for p in M.parts]
    render.shoot(objs, os.path.join(out, mid + ".png"), yaw=35, pitch=12, size=(800, 500))


def main(argv):
    render_dir = None
    if "--render" in argv:
        i = argv.index("--render")
        render_dir = argv[i + 1]
        os.makedirs(render_dir, exist_ok=True)
        argv = argv[:i] + argv[i + 2:]
    only = [a for a in argv if not a.startswith("-")]
    names.main()
    path = os.path.join(kit.OUT, "traffic.json")
    old = json.load(open(path)) if os.path.exists(path) else {}
    models = old.get("models", {})
    wheel_rows = old.get("wheels", {})
    for mid in BUILDERS:
        if only and mid not in only:
            continue
        models[mid] = build_model(mid, render_dir)
    used = sorted({w["wheel"] for m in models.values() for w in m["wheels"]})
    for wid in used:
        if only and wid in wheel_rows:
            continue
        wheel_rows[wid] = build_wheel(wid)
    kinds = {}
    for kind, entries in KINDS.items():
        kinds[kind] = {
            "models": [{"id": "+".join(e), "parts": e} for e in entries],
            "liveries": LIVERIES[kind],
            "sound": {"engine": SOUNDS[kind][0], "tyres": SOUNDS[kind][1]},
            "handling": HANDLING[kind],
        }
    doc = {
        "about": "Ride UK's traffic vehicles (AI traffic plan stage 5), made by Tools/traffic/build.py: our own designs, made-up operators. "
                 "World/TorqueTraffic reads it. Do not edit by hand.",
        "frame": "metres; x forward, y to the vehicle's left, z up; each model's origin mid-length on its centre line at the ground. "
                 "A wheel mesh is centred on its hub, its outer face +y: a wheel with y < 0 is turned half round about z.",
        "content_path": "/Game/RideUK/Traffic",
        "custom_data": ["livery main r", "g", "b", "livery second r", "g", "b",
                        "operator row + destination/10 (operator -1: no name)", "headlamps 0 off 0.5 dipped 1 main", "side and tail lamps",
                        "brake", "left indicator", "right indicator", "reversing", "amber beacon", "hazards"],
        "names": {"atlas": "names.png", "rows": names.ROWS, "row_aspect": names.ROW_ASPECT, "operators": names.OPERATORS,
                  "destinations": names.DESTINATIONS, "destination_row0": names.DEST_ROW0},
        "kinds": kinds,
        "models": models,
        "wheels": wheel_rows,
        "hand_lods": [0.25, 0.06],
    }
    with open(path, "w") as f:
        json.dump(doc, f, indent=1)
    print("traffic.json:", len(models), "models,", len(wheel_rows), "wheels")


if __name__ == "__main__":
    main(sys.argv[1:])
