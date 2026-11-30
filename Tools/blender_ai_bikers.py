"""The AI bikers' bikes and riders (AI traffic stage 6, beenster Nov 30 2026: "we do want them to wave or nod at us as
we pass them"). Plan: https://claude.ai/code/artifact/bc25348b-c815-43c7-93a5-f8fb4235845d

Our own V2 bikes (Data/BikesV2/<brand>_<family>.glb) ridden by our own rider
(Data/Rider/rider.glb and helmet.glb, Tools/make_rider.py), each cut into the few rigid pieces the game moves, so a
road of AI bikers is drawn as instances with no skinned meshes:

  SM_Prop_ai_bike_<n>      the bike without its wheels (its finishes as the street kit's: M_RideStreetKit), upright,
                           the middle of its wheelbase over the origin, its tyres' feet at 0;
  SM_Prop_ai_wheel_<2n>    its front wheel (rim, spokes or cast, disc, tyre) about its axle, to spin;
  SM_Prop_ai_wheel_<2n+1>  its rear wheel;
  SM_Prop_ai_rider_<n>     the rider sat on bike n (the body without the head and the left arm): hips on its seat,
                           hands on its grips, feet on its pegs, leant to suit (posed here from the rider's skeleton);
  SM_Prop_ai_arm_<n>       the left arm, about the shoulder (it comes off the bar for a wave);
  SM_Prop_ai_head_0        the head in its helmet, about the top of the neck (it nods);

each with hand-made distance versions _LOD1 and _LOD2 (Blender's collapse decimation; the far ones are a cheap bike
and rider for distance). The rider's pieces take M_RideFacade: the jacket, helmet and trousers coloured per instance
(its three per-instance colours: paint the jacket, trim the helmet, third the trousers), so each AI biker is dressed
differently from the same few models; the gloves, boots and visor keep their own.

Writes the bikes and wheels to Data/RideUK/Props, the rider's pieces to Data/RideUK/Facade, their rows in
Data/RideUK/prop_kit.json (Tools/ue_build_rideuk.py imports them), and Data/RideUK/Traffic/ai_bikers.json: where on
each bike its wheels' axles, the shoulder and the neck are (World/TorqueAIBikers.cpp puts the pieces there).

    python Tools/blender_ai_bikers.py                # the models
    python Tools/blender_ai_bikers.py --render DIR   # and a review sheet of the close-up and far versions in DIR
    BIKES_ONLY=2 python Tools/blender_ai_bikers.py   # (the first two only: quicker, for trying)

[178] beenster, Nov 30: AI bikers ride only V2 and V3 bikes. The V3 bikes (the bought ones, Data/BikesV2/bought.json) are
never committed, so their AI versions aren't either: on the PC, after Tools/bought_bikes.py, with the bought bikes' game
glbs in a folder,

    python Tools/blender_ai_bikers.py --bought "G:/CGTrader Models/game"

writes the same pieces for every V3 bike found there, numbered on from ours (SM_Prop_ai_bike_8 ...): the models into
BoughtAI/Props and BoughtAI/Facade at the top of the repository (git-ignored, and outside Data so the packaged game never
carries them as plain files: they go in cooked, as the bought bikes' licence wants), their places on each bike into
Data/RideUK/Bought/ai_bikers_bought.json (git-ignored; the game reads it). Tools/ue_build_rideuk.py imports them with
ours when they're there, and the game puts half its bikers on them.
The head is ours (ai_head_0). With no V3 bike found it writes nothing and says so (the game rides V2 bikes only).
"""
import json
import math
import os
import struct
import sys

import bpy
import bmesh  # noqa: E402 (after bpy)
import numpy as np
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import blender_house_bikes as H   # noqa: E402
import blender_street_kit as K    # noqa: E402

ROOT = os.path.dirname(HERE)
BIKES = os.path.join(ROOT, "Data", "BikesV2")
RIDER = os.path.join(ROOT, "Data", "Rider")
PROPS = os.path.join(ROOT, "Data", "RideUK", "Props")
FACADE = os.path.join(ROOT, "Data", "RideUK", "Facade")
TRAFFIC = os.path.join(ROOT, "Data", "RideUK", "Traffic")
GLBS = BIKES        # (where the bikes' glbs are: ours in Data/BikesV2, the bought ones where --bought says)
FIRST = 0           # (the first model's number: the bought ones go on from ours)
BOUGHT = False

# (our own V2 designs, a road's mix: naked, sport, adventure, cruiser, cafe, classic; two repainted)
LINEUP_ALL = [
    ("hartwell_naked", None), ("varga_sport", None), ("rheinhart_adventure", None), ("lodestar_cruiser", None),
    ("hartwell_cafe", None), ("kazeda_classic", None), ("kazeda_sport", (0.02, 0.06, 0.32)), ("kazeda_naked", (0.35, 0.012, 0.01)),
]
LINEUP = LINEUP_ALL[:int(os.environ.get("BIKES_ONLY", len(LINEUP_ALL)))]

# Triangles per level (before the bike's back faces): close, middle, far.
BODY_FACES = (18000, 5000, 1100)
WHEEL_FACES = (3500, 900, 160)
RIDER_FACES = (9000, 2400, 450)
ARM_FACES = (1600, 420, 70)
HEAD_FACES = (2600, 700, 120)
LOD_SCREENS = [0.3, 0.07]   # (the prop kit's hand_lods: LOD1 and LOD2 from these screen sizes)

WHEEL_NODES = {"front": ("front_wheel", "front_hub"), "rear": ("rear_wheel",)}

# The facade material's vertex alpha codes (Tools/make_facade_kit.py): own colour, paint, trim, third.
OWN, PAINT, TRIM, THIRD = 1.0, 0.66, 0.33, 0.0


# --- the bike ------------------------------------------------------------------------------------------------

def bike_piece(model, paint, n, lod, piece):
    """One piece of an AI bike: "body" (all but the wheels), "front" or "rear" (that wheel about its axle)."""
    j = json.load(open(os.path.join(BIKES, model + ".json")))
    P, T, mats = H.read_glb(os.path.join(GLBS, model + ".glb"))
    V = np.stack([P[:, 0], -P[:, 2], P[:, 1]], 1)   # (to the bike's frame: x forward from the rear axle, y left, z up)
    surf = j["surfaces"]
    pts = j["points_mm"]
    wheel_nodes = set(WHEEL_NODES["front"] + WHEEL_NODES["rear"])
    keep_nodes = None if piece == "body" else set(WHEEL_NODES[piece])
    keep = []
    for t, m in zip(T, mats):
        node = surf.get(m, {}).get("node", "")
        keep.append(node not in wheel_nodes if keep_nodes is None else node in keep_nodes)
    keep = np.array(keep)
    if piece != "body" and lod == 2:
        keep[:] = False   # (far off a wheel is its tyre round a plain disc: the spokes would only shimmer)
    T = T[keep]
    mats = [m for m, k in zip(mats, keep) if k]
    names = sorted(set(mats))
    table = [H.finish(surf.get(m, {}), paint) for m in names]
    index = {m: k for k, m in enumerate(names)}
    me = bpy.data.meshes.new(model + piece)
    used = np.unique(T)
    remap = np.full(len(V), -1, np.int64)
    remap[used] = np.arange(len(used))
    me.from_pydata([tuple(v) for v in V[used]], [], [tuple(t) for t in remap[T]])
    me.validate()
    for poly, m in zip(me.polygons, mats):
        poly.material_index = index[m]
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0004)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(model + piece, me)
    bpy.context.scene.collection.objects.link(ob)
    for k in range(len(table)):
        me.materials.append(bpy.data.materials.new("m%d" % k))
    if lod != 0:
        # (the far versions lose the small loose bits first: bolts, cables, levers, lamps' insides)
        bm = bmesh.new()
        bm.from_mesh(me)
        bm.verts.ensure_lookup_table()
        seen, drop = set(), []
        small = 0.09 if lod == 1 else 0.16
        for v0 in bm.verts:
            if v0.index in seen:
                continue
            stack, isl = [v0], []
            seen.add(v0.index)
            while stack:
                v = stack.pop()
                isl.append(v)
                for e in v.link_edges:
                    o = e.other_vert(v)
                    if o.index not in seen:
                        seen.add(o.index)
                        stack.append(o)
            co = np.array([v.co for v in isl])
            if np.linalg.norm(co.max(0) - co.min(0)) < small:
                drop += isl
        bmesh.ops.delete(bm, geom=drop, context="VERTS")
        bm.to_mesh(me)
        bm.free()
    target = (BODY_FACES if piece == "body" else WHEEL_FACES)[lod]
    decimate(ob, target)
    if BOUGHT:
        # (the bought models are made of many more loose parts; a second and third go gets their far versions down)
        for _ in range(2):
            decimate(ob, target)
    stats = pts["stats"]
    # (the tyre added after the cut-down, so it stays round)
    if piece != "body":
        # (the tyre: the game fits them at run time, so the glbs have none)
        tyre_k = len(table)
        table.append(("paint", H.TYRE, 0.45))
        me.materials.append(bpy.data.materials.new("tyre"))
        key = "front" if piece == "front" else "rear"
        ax = np.array(pts[key + "_axle"]) / 1000.0
        t = H.tyre("tyre", Vector(ax), stats[key + "_radius"] / 1000.0, stats[key + "_width"] / 1000.0, stats[key + "_rim"] / 1000.0,
                   36 if lod == 0 else (14 if lod == 1 else 8))
        t.data.materials.append(me.materials[tyre_k])
        for poly in t.data.polygons:
            poly.material_index = 0
        if lod == 2:
            # (the plain disc inside the tyre, both faces, the wheel's dark finish)
            table.append(("paint", (0.03, 0.03, 0.032), 0.3))
            me.materials.append(bpy.data.materials.new("disc"))
            t.data.materials.append(me.materials[len(table) - 1])
            r = stats[key + "_rim"] / 1000.0
            seg = 10
            # (in the tyre's own frame: its axle along z)
            ring = [(r * math.cos(2 * math.pi * k / seg), r * math.sin(2 * math.pi * k / seg), 0.0) for k in range(seg)]
            base = len(t.data.vertices)
            bm = bmesh.new()
            bm.from_mesh(t.data)
            vs = [bm.verts.new(p) for p in ring]
            back = [bm.verts.new(p) for p in reversed(ring)]
            for f in (bm.faces.new(vs), bm.faces.new(back)):
                f.material_index = 1
            bm.to_mesh(t.data)
            bm.free()
            del base
        bpy.context.view_layer.objects.active = ob
        with bpy.context.temp_override(active_object=ob, selected_editable_objects=[ob, t], object=ob):
            bpy.ops.object.join()
    # (the body: its middle over the origin; a wheel: its axle at the origin)
    if piece == "body":
        mid = (pts["front_axle"][0] + pts["rear_axle"][0]) / 2000.0
        ob.matrix_world = Matrix.Translation((-mid, 0.0, 0.0))
    else:
        ax = np.array(pts[piece + "_axle"]) / 1000.0
        ob.matrix_world = Matrix.Translation(Vector(-ax))
    for poly in me.polygons:
        poly.use_smooth = True
    me.set_sharp_from_angle(angle=math.radians(40))
    if piece == "body":
        back_faces(me)
    name = "SM_Prop_ai_bike_%d" % n if piece == "body" else "SM_Prop_ai_wheel_%d" % (2 * n + (0 if piece == "front" else 1))
    M = K.Model(name + ("" if lod == 0 else "_LOD%d" % lod))
    M.parts.append(H.Tagged(ob, table))
    M.title = "%s%s, %s" % (model.replace("_", " ").title(), "" if paint is None else " repainted", piece)
    return M


def lamps(model, mid):
    """Where its headlamp and tail lamp are (the middle of their lenses), for the glow the game puts there."""
    j = json.load(open(os.path.join(BIKES, model + ".json")))
    P, T, mats = H.read_glb(os.path.join(GLBS, model + ".glb"))
    V = np.stack([P[:, 0], -P[:, 2], P[:, 1]], 1)
    out = {}
    for key, slot, lens in (("headlamp", "headlight", ("lens_clear", "v2glass")), ("taillamp", "tail", ("lens_red",))):
        sel = [t for t, m in zip(T, mats) if j["surfaces"].get(m, {}).get("slot") == slot and j["surfaces"].get(m, {}).get("ue") in lens]
        if not sel:
            sel = [t for t, m in zip(T, mats) if j["surfaces"].get(m, {}).get("slot") == slot]
        if sel:
            c = V[np.unique(np.array(sel).ravel())]
            at = c.mean(0)
            # (on its face: the front of the headlamp's glass, the back of the tail lamp's)
            at[0] = c[:, 0].max() if key == "headlamp" else c[:, 0].min()
            out[key] = [round(float(at[0] - mid), 4), round(float(at[1]), 4), round(float(at[2]), 4)]
    return out


def decimate(ob, target):
    me = ob.data
    now = sum(len(p.vertices) - 2 for p in me.polygons)
    if now > target:
        d = ob.modifiers.new("cut", "DECIMATE")
        d.decimate_type = "COLLAPSE"
        d.ratio = target / now
        d.use_collapse_triangulate = True
        with bpy.context.temp_override(object=ob, active_object=ob):
            bpy.ops.object.modifier_apply(modifier="cut")


def back_faces(me):
    """Every face again, turned round and lifted a hair off, so open sheets show from both sides (as the house bikes)."""
    bm = bmesh.new()
    bm.from_mesh(me)
    bm.normal_update()
    faces = list(bm.faces)
    dup = bmesh.ops.duplicate(bm, geom=faces)
    new_faces = [g for g in dup["geom"] if isinstance(g, bmesh.types.BMFace)]
    bmesh.ops.reverse_faces(bm, faces=new_faces)
    for v in set(v for f in new_faces for v in f.verts):
        v.co -= v.normal * 0.0006
    bm.to_mesh(me)
    bm.free()


# --- the rider: read, posed on a bike, cut into pieces ------------------------------------------------------------

def read_skinned(path):
    """Positions, normals, colours (0..1), joints, weights per vertex; triangles; each triangle's material; the skin's
    joints' names in order."""
    b = open(path, "rb").read()
    jl = struct.unpack("<I", b[12:16])[0]
    js = json.loads(b[20:20 + jl])
    binary = b[20 + jl + 8:]

    def acc(i):
        a = js["accessors"][i]
        bv = js["bufferViews"][a["bufferView"]]
        n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
        dt = np.dtype({5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}[a["componentType"]])
        off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = bv.get("byteStride", 0) or n * dt.itemsize
        raw = np.frombuffer(binary, np.uint8, (a["count"] - 1) * stride + n * dt.itemsize, off)
        out = np.lib.stride_tricks.as_strided(raw, (a["count"], n * dt.itemsize), (stride, 1)).copy().view(dt).reshape(a["count"], n)
        if a.get("normalized"):
            out = out.astype(np.float64) / float(np.iinfo(dt).max)
        return out
    out = {k: [] for k in ("P", "N", "C", "J", "W", "T", "M")}
    base = 0
    for mesh in js["meshes"]:
        for pr in mesh["primitives"]:
            at = pr["attributes"]
            p = acc(at["POSITION"]).astype(np.float64)
            out["P"].append(p)
            out["N"].append(acc(at["NORMAL"]).astype(np.float64))
            out["C"].append(acc(at["COLOR_0"])[:, :3].astype(np.float64) if "COLOR_0" in at else np.ones((len(p), 3)))
            if "JOINTS_0" in at:
                out["J"].append(acc(at["JOINTS_0"]).astype(np.int64))
                out["W"].append(acc(at["WEIGHTS_0"]).astype(np.float64))
            i = acc(pr["indices"]).reshape(-1, 3).astype(np.int64)
            out["T"].append(i + base)
            out["M"] += [js["materials"][pr["material"]]["name"]] * len(i)
            base += len(p)
    joints = [js["nodes"][i]["name"] for i in js["skins"][0]["joints"]] if js.get("skins") else []
    r = {k: (np.concatenate(v) if v and k != "M" else v) for k, v in out.items()}
    r["joints"] = joints
    return r


def to_rh(p_file):
    """The glbs' model frame (m: x forward, y up, z right) to the posing frame (m: x forward, y left, z up)."""
    return np.stack([p_file[:, 0], -p_file[:, 2], p_file[:, 1]], 1)


def to_file(p_rh):
    return np.stack([p_rh[:, 0], p_rh[:, 2], -p_rh[:, 1]], 1)


def rot_y(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, 0.0, s], [0.0, 1.0, 0.0], [-s, 0.0, c]])


def rot_between(a, b):
    """The least rotation turning direction a onto direction b."""
    a = a / np.linalg.norm(a)
    b = b / np.linalg.norm(b)
    v = np.cross(a, b)
    c = float(np.dot(a, b))
    if c < -0.9999:
        axis = np.cross(a, [1.0, 0.0, 0.0])
        if np.linalg.norm(axis) < 1e-6:
            axis = np.cross(a, [0.0, 1.0, 0.0])
        axis /= np.linalg.norm(axis)
        return 2.0 * np.outer(axis, axis) - np.eye(3)
    vx = np.array([[0.0, -v[2], v[1]], [v[2], 0.0, -v[0]], [-v[1], v[0], 0.0]])
    return np.eye(3) + vx + vx @ vx * (1.0 / (1.0 + c))


def two_bone(root, target, l1, l2, pole):
    """The middle joint of a two-bone limb from root reaching for target, bending towards pole."""
    d = target - root
    dist = np.linalg.norm(d)
    u = d / max(dist, 1e-9)
    dist = min(dist, (l1 + l2) * 0.999)
    a = (l1 * l1 - l2 * l2 + dist * dist) / (2.0 * dist)
    h = math.sqrt(max(l1 * l1 - a * a, 0.0))
    p = pole - np.dot(pole, u) * u
    p /= max(np.linalg.norm(p), 1e-9)
    return root + a * u + h * p, root + u * dist


class Skeleton:
    def __init__(self):
        rj = json.load(open(os.path.join(RIDER, "rider.json")))
        self.json = rj
        self.rest = {}
        self.parent = {}
        for b in rj["bones"]:
            p = np.array(b["rest"], np.float64) / 100.0
            self.rest[b["name"]] = np.array([p[0], -p[1], p[2]])   # (pawn cm x fwd, y right, z up -> m, y left)
            self.parent[b["name"]] = b["parent"]
        self.names = [b["name"] for b in rj["bones"]]
        self.grip = {h["side"]: np.array([h["grip"][0], -h["grip"][1], h["grip"][2]]) / 100.0 for h in rj["hands"]}


def pose_rider(sk, mesh, bike_json):
    """The rider's vertices posed on a bike (posing frame, m, origin under the middle of its wheelbase on the ground),
    and each bone's place and turn there: hips on its seat, hands on its grips, feet on its pegs."""
    pts = bike_json["points_mm"]
    mid = (pts["front_axle"][0] + pts["rear_axle"][0]) / 2000.0

    def bp(v, side=1.0):
        return np.array([v[0] / 1000.0 - mid, side * abs(v[1]) / 1000.0, v[2] / 1000.0])
    rest = sk.rest
    P = mesh["rest_rh"]
    # (how far the pelvis joint sits above the seat it's sat on: the lowest of the seat of the pants under it)
    near = (np.abs(P[:, 0] - rest["pelvis"][0]) < 0.08) & (np.abs(P[:, 1]) < 0.08)
    contact = P[near, 2].min() if near.any() else rest["pelvis"][2] - 0.12
    above = rest["pelvis"][2] - contact
    pelvis_at = bp(pts["hip"]) + np.array([0.0, 0.0, above])
    grips = {"l": bp(pts["grip"], 1.0), "r": bp(pts["grip"], -1.0)}
    pegs = {"l": bp(pts["peg"], 1.0), "r": bp(pts["peg"], -1.0)}
    lengths = sk.json["lengths"]
    reach = (lengths["upper_arm"] + lengths["forearm"]) / 100.0 * 0.9

    def solve(theta):
        R, at = {}, {}
        share = {"pelvis": 0.35, "spine_01": 0.6, "spine_02": 0.85, "spine_03": 1.0, "neck_01": 0.55, "head": 0.25,
                 "clavicle_l": 1.0, "clavicle_r": 1.0}
        for name in sk.names:
            par = sk.parent[name]
            if name in share:
                R[name] = rot_y(theta * share[name])
            elif par is not None and par in R:
                R[name] = R[par]
            else:
                R[name] = np.eye(3)
            at[name] = pelvis_at if par is None else at[par] + R[par] @ (rest[name] - rest[par])
        return R, at

    # (the back leant as riders sit on that kind of bike, then a little more if the grips are still out of reach)
    best = math.radians(FAMILY_LEAN.get(bike_json.get("family", ""), 6.0))
    for _ in range(60):
        R, at = solve(best)
        if max(np.linalg.norm(grips[s] - at["upperarm_" + s]) for s in "lr") <= reach * 1.08:
            break
        best += math.radians(1.0)
    R, at = solve(best)

    def limb(a, b, c, target, pole, end_rot=None):
        l1 = np.linalg.norm(rest[b] - rest[a])
        l2 = np.linalg.norm(rest[c] - rest[b])
        mid_at, end_at = two_bone(at[a], target, l1, l2, pole)
        pa = R[sk.parent[a]]
        Ra = rot_between(pa @ (rest[b] - rest[a]), mid_at - at[a]) @ pa
        Rb = rot_between(Ra @ (rest[c] - rest[b]), end_at - mid_at) @ Ra
        R[a], R[b] = Ra, Rb
        at[b], at[c] = mid_at, end_at
        R[c] = Rb if end_rot is None else end_rot
        for name in sk.names:   # (the bones beyond: fingers, the ball of the foot)
            par = sk.parent[name]
            if par is not None and (par == c or (sk.parent.get(par) == c) or (sk.parent.get(sk.parent.get(par) or "") == c)):
                R[name] = R[par]
                at[name] = at[par] + R[par] @ (rest[name] - rest[par])

    for s, out in (("l", 1.0), ("r", -1.0)):
        # (arms: the hand's grip centre onto the bar's grip; elbows out and down)
        target = grips[s]
        for _ in range(3):
            hand_to_grip = (R.get("hand_" + s, np.eye(3))) @ (sk.grip[s] - rest["hand_" + s])
            limb("upperarm_" + s, "lowerarm_" + s, "hand_" + s, target - hand_to_grip, np.array([-0.25, 0.75 * out, -0.6]))
        # (legs: the ball of the foot on the peg, the foot kept level; knees forward and a little out)
        ball_off = rest["ball_" + s] - rest["foot_" + s]
        ankle = pegs[s] + np.array([0.0, 0.0, 0.035]) - ball_off
        limb("thigh_" + s, "calf_" + s, "foot_" + s, ankle, np.array([1.0, 0.25 * out, 0.3]), end_rot=np.eye(3))
    # (skinned: each vertex by its bones' weights)
    J, W = mesh["J"], mesh["W"]
    names = mesh["joints"]
    out = np.zeros_like(P)
    for k in range(4):
        jk = J[:, k]
        wk = W[:, k][:, None]
        for ji, name in enumerate(names):
            sel = jk == ji
            if not sel.any() or name not in R:
                continue
            out[sel] += wk[sel] * ((P[sel] - rest[name]) @ R[name].T + at[name])
    ws = W.sum(1, keepdims=True)
    out /= np.maximum(ws, 1e-9)
    return out, R, at, math.degrees(best)


# The back's lean forward of upright by the kind of bike (degrees): tucked on a sports bike, sat up on an adventure bike,
# leant back a touch on a cruiser.
FAMILY_LEAN = {"Sport": 34.0, "Cafe": 26.0, "Naked": 10.0, "Classic": 6.0, "Adventure": 4.0, "MX": 8.0, "Cruiser": -4.0, "Chopper": -6.0}

ARM_BONES = ("upperarm_l", "lowerarm_l", "hand_l", "index_01_l", "index_02_l", "middle_01_l", "middle_02_l")
HEAD_BONES = ("head",)


def piece_of_triangles(mesh, bones):
    """Which triangles belong mostly to those bones."""
    names = mesh["joints"]
    ids = [i for i, n in enumerate(names) if n in bones]
    share = np.zeros(len(mesh["J"]))
    for k in range(4):
        share += np.isin(mesh["J"][:, k], ids) * mesh["W"][:, k]
    share /= np.maximum(mesh["W"].sum(1), 1e-9)
    return share[mesh["T"]].mean(1) > 0.5


def rider_colours(mesh_mats, colours, which):
    """Each triangle corner's RGBA for the facade material: the jacket the instance's paint, the trousers its third,
    the helmet's shell its trim (RGB half the shade); gloves, boots, visor their own colour."""
    rj = json.load(open(os.path.join(RIDER, "rider.json")))
    fin = rj["finishes"]
    code = {"jacket": PAINT, "jeans": THIRD, "helmet": TRIM}
    rows = []
    for m, c in zip(mesh_mats, colours):
        shade = round(float(np.clip(c.mean(), 0.2, 1.0)) * 10.0) / 10.0   # (a few steps: each a material while cut down)
        if m in code:
            rows.append((0.5 * shade, 0.5 * shade, 0.5 * shade, code[m]))
        else:
            col = fin.get(m, {}).get("color", [0.02, 0.02, 0.02])
            rows.append((col[0], col[1], col[2], OWN))
    return rows


def rider_piece(name, P, N, T, rgba, faces, pivot):
    """A rider piece as its own model: about its pivot, decimated, coloured per triangle corner."""
    used = np.unique(T)
    remap = np.full(len(P), -1, np.int64)
    remap[used] = np.arange(len(used))
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in (P[used] - pivot)], [], [tuple(t) for t in remap[T]])
    me.validate()
    # (the colour code per face, kept through the cut-down as a material index)
    keys = sorted(set(rgba))
    for k in range(len(keys)):
        me.materials.append(bpy.data.materials.new("c%d" % k))
    for poly, c in zip(me.polygons, rgba):
        poly.material_index = keys.index(c)
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=0.0005)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    decimate(ob, faces)
    for poly in me.polygons:
        poly.use_smooth = True
    me.set_sharp_from_angle(angle=math.radians(50))
    return ob, keys


def write_rider_piece(path_name, ob, keys):
    """Writes a rider piece (posing frame) as a facade-kit glb (file frame), its corners welded."""
    dg = bpy.context.evaluated_depsgraph_get()
    ev = ob.evaluated_get(dg)
    me = ev.to_mesh()
    me.calc_loop_triangles()
    co = np.array([v.co for v in me.vertices], np.float64)
    cn = np.zeros((len(me.loops), 3))
    me.corner_normals.foreach_get("vector", cn.ravel())
    Pp, Nn, Cc = [], [], []
    for lt in me.loop_triangles:
        Pp.append(co[list(lt.vertices)])
        Nn.append(cn[list(lt.loops)])
        r = keys[min(lt.material_index, len(keys) - 1)]
        Cc.append([r, r, r])
    ev.to_mesh_clear()
    pos = to_file(np.concatenate(Pp))
    nrm = to_file(np.concatenate(Nn))
    col = np.round(np.clip(np.concatenate(Cc).reshape(-1, 4), 0, 1) * 255.0).astype(np.uint8)
    uv = np.zeros((len(pos), 2))
    key = np.concatenate([np.round(pos, 5), np.round(nrm, 3), col.astype(np.float64)], 1)
    _, first, inverse = np.unique(key, axis=0, return_index=True, return_inverse=True)
    pos, nrm, col, uv = pos[first], nrm[first], col[first], uv[first]
    tris = inverse.reshape(-1, 3)
    K.write_glb(os.path.join(FACADE, path_name + ".glb"), pos, tris, nrm, col, path_name, uv)
    return len(tris)


def riders(lineup, info):
    sk = Skeleton()
    mesh = read_skinned(os.path.join(RIDER, "rider.glb"))
    mesh["rest_rh"] = to_rh(mesh["P"])
    tri_rgba = rider_colours(mesh["M"], mesh["C"][mesh["T"]].mean(1), None)
    arm = piece_of_triangles(mesh, ARM_BONES)
    head = piece_of_triangles(mesh, HEAD_BONES)
    body = ~(arm | head)
    helmet = read_skinned(os.path.join(RIDER, "helmet.glb"))
    helmet_rh = to_rh(helmet["P"])
    helmet_rgba = rider_colours(helmet["M"], helmet["C"][helmet["T"]].mean(1), None)
    written = {}
    for i, (model, _paint) in enumerate(lineup):
        n = info[i]["n"]
        bj = json.load(open(os.path.join(BIKES, model + ".json")))
        if model in V3_STYLE:
            bj["family"] = V3_STYLE[model]   # (a V3 bike's "family" is its model's name: its style for the lean)
        posed, R, at, lean = pose_rider(sk, mesh, bj)
        shoulder = at["upperarm_l"]
        neck = at["head"]
        info[i].update({"lean_deg": round(lean, 1),
                        "shoulder": [round(float(v), 4) for v in shoulder],
                        "neck": [round(float(v), 4) for v in neck],
                        "head_pitch_deg": round(math.degrees(math.atan2(R["head"][0, 2], R["head"][0, 0])), 2)})
        for lod in range(3):
            sfx = "" if lod == 0 else "_LOD%d" % lod
            K.clear()
            T = mesh["T"][body]
            ob, keys = rider_piece("rider", posed, None, T, [tri_rgba[i] for i in np.where(body)[0]], RIDER_FACES[lod], np.zeros(3))
            written["SM_Prop_ai_rider_%d%s" % (n, sfx)] = write_rider_piece("SM_Prop_ai_rider_%d%s" % (n, sfx), ob, keys)
            K.clear()
            T = mesh["T"][arm]
            ob, keys = rider_piece("arm", posed, None, T, [tri_rgba[i] for i in np.where(arm)[0]], ARM_FACES[lod], shoulder)
            written["SM_Prop_ai_arm_%d%s" % (n, sfx)] = write_rider_piece("SM_Prop_ai_arm_%d%s" % (n, sfx), ob, keys)
        print("rider on %-22s leant %5.1f deg" % (model, lean), flush=True)
    # (the head in its helmet: one for every bike, about the head joint at rest; the game turns it by the bike's
    # head_pitch_deg and the nod; the V3 bikes' riders wear ours)
    for lod in range(3 if not BOUGHT else 0):
        sfx = "" if lod == 0 else "_LOD%d" % lod
        K.clear()
        rest = mesh["rest_rh"]
        P = np.concatenate([rest, helmet_rh])
        T = np.concatenate([mesh["T"][head], helmet["T"] + len(rest)])
        rgba = [tri_rgba[i] for i in np.where(head)[0]] + helmet_rgba
        ob, keys = rider_piece("head", P, None, T, rgba, HEAD_FACES[lod], sk.rest["head"])
        written["SM_Prop_ai_head_0%s" % sfx] = write_rider_piece("SM_Prop_ai_head_0%s" % sfx, ob, keys)
    return written


# --- out --------------------------------------------------------------------------------------------------------

def write_rows():
    """The kit rows: the bikes and wheels the street kit's (as modelled, near reach, shadows), the rider's pieces the
    facade kit's (height 0); all with their hand-made distance versions. RideWorld places none of these kinds itself:
    World/TorqueAIBikers.cpp draws them."""
    rows = {
        "ai_bike": {"words": [], "reach": 400, "height": 1.2, "shadow": True, "credit": "", "hand_lods": LOD_SCREENS},
        "ai_wheel": {"words": [], "reach": 400, "height": 0.6, "shadow": True, "credit": "", "hand_lods": LOD_SCREENS},
        "ai_rider": {"words": [], "reach": 400, "height": 0, "shadow": True, "credit": "", "hand_lods": LOD_SCREENS},
        "ai_arm": {"words": [], "reach": 400, "height": 0, "shadow": True, "credit": "", "hand_lods": LOD_SCREENS},
        "ai_head": {"words": [], "reach": 400, "height": 0, "shadow": True, "credit": "", "hand_lods": LOD_SCREENS},
    }
    lines = open(K.KIT).read().split("\n")
    for kind, row in rows.items():
        head = '  "%s": ' % kind
        for i, ln in enumerate(lines):
            if ln.startswith(head):
                lines[i] = head + json.dumps(row) + ("," if ln.rstrip().endswith(",") else "")
                break
        else:
            at = max(i for i, ln in enumerate(lines) if ln.startswith('  "') and ln.rstrip().endswith("},"))
            lines.insert(at + 1, head + json.dumps(row) + ",")
    open(K.KIT, "w").write("\n".join(lines))
    json.load(open(K.KIT))


# [178] The V3 bikes' styles (BikesV2/foundry/bought_models.py's "style"; the Multistrada bought_multistrada.py's): the
# rider's lean on each is its style's, as on ours.
V3_STYLE = {"ducati_multistrada": "Adventure", "ducati_panigale": "Sport", "indian_scout": "Cruiser", "triumph_trident": "Naked",
            "ducati_monster": "Naked", "honda_cb1000gt": "Adventure", "kawasaki_eliminator": "Cruiser", "kawasaki_kle500": "Adventure",
            "kawasaki_klr650": "Adventure", "kawasaki_ninja7": "Sport", "kawasaki_z650s": "Naked", "kawasaki_z900": "Naked",
            "kawasaki_z1100": "Naked", "kawasaki_zh2": "Naked", "kawasaki_zx4rr": "Sport", "kawasaki_zx6r": "Sport",
            "ktm_1390sa": "Adventure", "yamaha_tracer9": "Adventure"}


def bought_lineup(folder):
    """[178] The V3 bikes whose game glbs are in folder (bought.json's, by model name), in bought.json's order."""
    rows = json.load(open(os.path.join(BIKES, "bought.json")))
    out = []
    for model in rows:
        if model.startswith("_"):
            continue
        if os.path.exists(os.path.join(folder, model + ".glb")) and os.path.exists(os.path.join(BIKES, model + ".json")):
            out.append((model, None))
        else:
            print("V3 bike %s: no %s.glb in %s, left out" % (model, model, folder), flush=True)
    return out


def main():
    global GLBS, FIRST, BOUGHT, PROPS, FACADE, TRAFFIC, LINEUP
    args = sys.argv[1:]
    out_json = "ai_bikers.json"
    if "--bought" in args:
        BOUGHT = True
        GLBS = args[args.index("--bought") + 1]
        FIRST = len(LINEUP_ALL)
        LINEUP = bought_lineup(GLBS)[:int(os.environ.get("BIKES_ONLY", 99))]
        base = os.path.join(ROOT, "BoughtAI")
        PROPS, FACADE, TRAFFIC = os.path.join(base, "Props"), os.path.join(base, "Facade"), os.path.join(ROOT, "Data", "RideUK", "Bought")
        out_json = "ai_bikers_bought.json"
        if not LINEUP:
            print("no V3 bikes' glbs in %s: nothing written (the AI bikers ride our V2 bikes only)" % GLBS)
            return
    os.makedirs(PROPS, exist_ok=True)
    os.makedirs(FACADE, exist_ok=True)
    os.makedirs(TRAFFIC, exist_ok=True)
    info = []
    sheet = []
    for i, (model, paint) in enumerate(LINEUP):
        n = FIRST + i
        j = json.load(open(os.path.join(BIKES, model + ".json")))
        pts = j["points_mm"]
        mid = (pts["front_axle"][0] + pts["rear_axle"][0]) / 2000.0
        st = pts["stats"]
        info.append({"n": n, "model": model, "family": j["family"], "v3": BOUGHT,
                     "front_axle": [round(pts["front_axle"][0] / 1000.0 - mid, 4), 0.0, round(pts["front_axle"][2] / 1000.0, 4)],
                     "rear_axle": [round(pts["rear_axle"][0] / 1000.0 - mid, 4), 0.0, round(pts["rear_axle"][2] / 1000.0, 4)],
                     "front_radius": st["front_radius"] / 1000.0, "rear_radius": st["rear_radius"] / 1000.0,
                     "wheelbase": st["wheelbase"] / 1000.0})
        info[-1].update(lamps(model, mid))
        for lod in range(3):
            for piece in ("body", "front", "rear"):
                K.clear()
                M = bike_piece(model, paint, n, lod, piece)
                old = K.OUT
                K.OUT = PROPS
                try:
                    nt = H.write(M)[0]
                finally:
                    K.OUT = old
                print("%-26s %-40s %6d triangles" % (M.name, M.title, nt), flush=True)
    written = riders(LINEUP, info)
    for k, v in sorted(written.items()):
        print("%-26s %6d triangles" % (k, v))
    about = ("Made by Tools/blender_ai_bikers.py. Per AI bike model n (SM_Prop_ai_bike_<n>, its wheels ai_wheel_<2n> and "
             "<2n+1>, its rider ai_rider_<n> and arm ai_arm_<n>, the head ai_head_0): places on the bike in metres, x forward from "
             "the middle of the wheelbase, y left, z up from the ground. The wheels are about their axles, the arm about "
             "the shoulder, the head about the head joint.")
    if BOUGHT:
        about += (" [178] These are the V3 (bought) bikes' AI versions, made on the PC from their game glbs (--bought): never "
                  "committed; numbered on from ours.")
    json.dump({"about": about, "bikes": info}, open(os.path.join(TRAFFIC, out_json), "w"), indent=1)
    if not BOUGHT:
        write_rows()
    if "--render" in args:
        render(args[args.index("--render") + 1], info)


def render(out_dir, info):
    """A review sheet: each bike assembled (body, wheels, rider, arm, head) close up and its far version."""
    os.makedirs(out_dir, exist_ok=True)
    R = H._R()
    from types import SimpleNamespace
    from PIL import Image, ImageDraw
    shots = []
    for lod in (0, 2):
        for b in info:
            n = b["n"]
            K.clear()
            sfx = "" if lod == 0 else "_LOD%d" % lod
            parts = []

            def load(path, at, surface_table=None):
                pos, tris, cols = read_plain(path)
                p = to_rh(pos) + np.array(at)
                me = bpy.data.meshes.new(os.path.basename(path))
                me.from_pydata([tuple(v) for v in p], [], [tuple(t) for t in tris])
                me.validate()
                ob = bpy.data.objects.new(me.name, me)
                bpy.context.scene.collection.objects.link(ob)
                ca = me.color_attributes.new("c", "BYTE_COLOR", "CORNER")
                lc = cols[tris.ravel()] / 255.0
                ca.data.foreach_set("color", lc.ravel())
                for poly in me.polygons:
                    poly.use_smooth = True
                parts.append(SimpleNamespace(obj=ob, surface="paint", rgb=(0.5, 0.5, 0.5), dirt=0.0, lod=2))
            load(os.path.join(PROPS, "SM_Prop_ai_bike_%d%s.glb" % (n, sfx)), (0, 0, 0))
            load(os.path.join(PROPS, "SM_Prop_ai_wheel_%d%s.glb" % (2 * n, sfx)), b["front_axle"])
            load(os.path.join(PROPS, "SM_Prop_ai_wheel_%d%s.glb" % (2 * n + 1, sfx)), b["rear_axle"])
            load(os.path.join(FACADE, "SM_Prop_ai_rider_%d%s.glb" % (n, sfx)), (0, 0, 0))
            load(os.path.join(FACADE, "SM_Prop_ai_arm_%d%s.glb" % (n, sfx)), b["shoulder"])
            load(os.path.join(ROOT, "Data", "RideUK", "Facade", "SM_Prop_ai_head_0%s.glb" % sfx), b["neck"])
            U = SimpleNamespace(name="ai_%d_%d" % (n, lod), parts=parts, title=b["model"])
            sc = R._scene([U])
            mat = bpy.data.materials.new("vc")
            mat.use_nodes = True
            nt = mat.node_tree
            attr = nt.nodes.new("ShaderNodeVertexColor")
            attr.layer_name = "c"
            bsdf = nt.nodes.get("Principled BSDF")
            nt.links.new(attr.outputs["Color"], bsdf.inputs["Base Color"])
            for p in parts:
                p.obj.data.materials.clear()
                p.obj.data.materials.append(mat)
            a = os.path.join(out_dir, "ai_bike_%d_lod%d.png" % (n, lod))
            R._shoot(sc, U, 32, 10, (480, 320) if lod == 0 else (240, 160), a, lens=50.0)
            shots.append((b["model"], lod, a))
    W = 4 * 488 + 8
    rows = (len(info) + 3) // 4
    sheet = Image.new("RGB", (W, 60 + rows * 350 + 40 + ((len(info) + 7) // 8) * 190), (245, 245, 242))
    d = ImageDraw.Draw(sheet)
    d.text((8, 16), "AI bikers: our own bikes and rider, as the game draws them (close up; then far versions)", fill=(20, 20, 20), font=R._font(22))
    y0 = 60
    k = 0
    for model, lod, a in shots:
        if lod != 0:
            continue
        x, y = 8 + (k % 4) * 488, y0 + (k // 4) * 350
        d.text((x, y), model.replace("_", " "), fill=(20, 20, 20), font=R._font(15))
        sheet.paste(Image.open(a).convert("RGB"), (x, y + 22))
        k += 1
    y0 += rows * 350 + 20
    k = 0
    for model, lod, a in shots:
        if lod == 0:
            continue
        x, y = 8 + (k % 8) * 244, y0 + (k // 8) * 190
        sheet.paste(Image.open(a).convert("RGB"), (x, y + 18))
        k += 1
    path = os.path.join(out_dir, "ai_bikers.png")
    sheet.save(path)
    print("sheet:", path)


def read_plain(path):
    """Positions (file frame), triangles and RGBA bytes of one of our own glbs."""
    b = open(path, "rb").read()
    jl = struct.unpack("<I", b[12:16])[0]
    js = json.loads(b[20:20 + jl])
    binary = b[20 + jl + 8:]

    def acc(i):
        a = js["accessors"][i]
        bv = js["bufferViews"][a["bufferView"]]
        n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
        dt = np.dtype({5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}[a["componentType"]])
        off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        return np.frombuffer(binary, dt, a["count"] * n, off).reshape(a["count"], n)
    pr = js["meshes"][0]["primitives"][0]
    return (acc(pr["attributes"]["POSITION"]).astype(np.float64), acc(pr["indices"]).reshape(-1, 3).astype(np.int64),
            acc(pr["attributes"]["COLOR_0"]).astype(np.float64))


if __name__ == "__main__":
    main()
