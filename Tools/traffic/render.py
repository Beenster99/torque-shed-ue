"""Pictures of the traffic models for checking them (Cycles on the CPU, studio light): not a review sheet for beenster,
only the thread's own look at what it made. Liveries shown in a given main/second colour, lamps optionally lit."""
import math
import os

import bpy
from mathutils import Vector

import kit

_MATS = {}


def _mat(surface, rgb, livery, lit):
    key = (surface, rgb, livery, tuple(sorted(lit)))
    if key in _MATS:
        return _MATS[key]
    m = bpy.data.materials.new("m%d" % len(_MATS))
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    col = rgb
    rough, metal, emit = 0.45, 0.0, 0.0
    if surface == "liveryA":
        col = tuple(c * s for c, s in zip(livery[0], rgb))
        rough = 0.25
    elif surface == "liveryB":
        col = tuple(c * s for c, s in zip(livery[1], rgb))
        rough = 0.25
    elif surface == "board":
        col = livery[0]
        rough = 0.3
    elif surface == "paint":
        rough = 0.3
    elif surface == "metal":
        rough, metal = 0.2, 1.0
    elif surface in ("rubber", "interior", "chassis"):
        rough = 0.85
    elif surface == "plastic":
        rough = 0.6
    elif surface in ("head", "tail", "brake", "indL", "indR", "reverse", "beacon"):
        rough = 0.1
        if surface in lit:
            emit = 6.0
    elif surface == kit.GLASS:
        b.inputs["Base Color"].default_value = (*rgb, 1.0)
        b.inputs["Roughness"].default_value = 0.03
        b.inputs["Transmission Weight"].default_value = 0.92
        b.inputs["IOR"].default_value = 1.5
        _MATS[key] = m
        return m
    b.inputs["Base Color"].default_value = (*col, 1.0)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    if surface == "liveryA" or surface == "liveryB" or surface == "paint":
        b.inputs["Coat Weight"].default_value = 0.6
    if emit:
        b.inputs["Emission Color"].default_value = (*col, 1.0)
        b.inputs["Emission Strength"].default_value = emit
    _MATS[key] = m
    return m


def dress(M, livery=((0.8, 0.8, 0.78), (0.05, 0.1, 0.3)), lit=(), offset=(0, 0, 0)):
    """Gives a model's objects their look in the pictures."""
    for ob, surface, rgb, dirt, uv1 in M.parts:
        ob.data.materials.clear()
        ob.data.materials.append(_mat(surface, rgb, livery, lit))
        if offset != (0, 0, 0):
            ob.matrix_world.translation += Vector(offset)


def bounds(objs):
    lo = Vector((1e9, 1e9, 1e9)); hi = -lo
    for ob in objs:
        if ob.hide_render:
            continue
        for c in ob.bound_box:
            w = ob.matrix_world @ Vector(c)
            lo = Vector(map(min, lo, w)); hi = Vector(map(max, hi, w))
    return lo, hi


def scene(samples=24):
    sc = bpy.context.scene
    for n in ("Cube", "Light", "Camera"):
        if n in bpy.data.objects:
            bpy.data.objects.remove(bpy.data.objects[n], do_unlink=True)
    sc.render.engine = "CYCLES"
    sc.cycles.device = "CPU"
    sc.cycles.samples = samples
    sc.cycles.use_denoising = True
    world = bpy.data.worlds.new("w") if not sc.world else sc.world
    sc.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes["Background"]
    bg.inputs["Color"].default_value = (0.62, 0.66, 0.72, 1.0)
    bg.inputs["Strength"].default_value = 0.8
    if "sun" not in bpy.data.objects:
        sd = bpy.data.lights.new("sun", "SUN")
        sd.energy = 3.5
        sd.angle = math.radians(8)
        sun = bpy.data.objects.new("sun", sd)
        sun.rotation_euler = (math.radians(50), math.radians(10), math.radians(-35))
        sc.collection.objects.link(sun)
        gm = bpy.data.meshes.new("ground")
        gm.from_pydata([(-80, -80, 0), (80, -80, 0), (80, 80, 0), (-80, 80, 0)], [], [(0, 1, 2, 3)])
        g = bpy.data.objects.new("ground", gm)
        mat = bpy.data.materials.new("groundm"); mat.use_nodes = True
        mat.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.22, 0.22, 0.22, 1)
        mat.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.9
        gm.materials.append(mat)
        sc.collection.objects.link(g)
    sc.view_settings.view_transform = "AgX" if "AgX" in [i.identifier for i in sc.view_settings.bl_rna.properties["view_transform"].enum_items] else "Filmic"
    return sc


def shoot(objs, path, yaw=35.0, pitch=12.0, size=(900, 560), lens=50.0, zoom=1.0, focus=None, dist=None):
    sc = bpy.context.scene
    lo, hi = bounds(objs)
    c = (lo + hi) * 0.5 if focus is None else Vector(focus)
    rad = (hi - lo).length * 0.5 / zoom
    cd = bpy.data.cameras.new("cam"); cd.lens = lens; cd.clip_end = 2000
    cam = bpy.data.objects.new("cam", cd)
    sc.collection.objects.link(cam)
    fov = 2 * math.atan(36.0 / 2 / lens)
    d = dist or rad / math.sin(fov / 2) * 0.82
    y, p = math.radians(yaw), math.radians(pitch)
    cam.location = c + Vector((math.cos(y) * math.cos(p), math.sin(y) * math.cos(p), math.sin(p))) * d
    cam.rotation_euler = (c - cam.location).to_track_quat("-Z", "Y").to_euler()
    sc.camera = cam
    sc.render.resolution_x, sc.render.resolution_y = size
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam, do_unlink=True)
