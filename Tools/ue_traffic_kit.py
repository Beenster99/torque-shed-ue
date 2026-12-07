"""Ride UK's traffic vehicles into the editor (AI traffic plan stage 5): Data/RideUK/Traffic/*.glb (Tools/traffic/build.py)
imported to /Game/RideUK/Traffic with their hand-made _LOD1 and _LOD2 as LODs (traffic.json hand_lods: screen sizes),
Nanite off and no collision (World/TorqueTraffic makes vehicles solid from traffic.json's boxes); the name atlas as
T_TrafficNames; and the two materials:

  M_RideTraffic       the bodies (slot traffic_body). The vertex colour is the surface's colour (RGB) and which surface
                      it is (A = 16 * code + 8: Tools/traffic/kit.py SURF). Each instance's Custom Data picks the livery's
                      two colours (0-2, 3-5), the operator and destination (6: row + destination / 10; below 0 no name)
                      and lights the lamps: 7 headlamps (0.5 dipped, 1 main), 8 side and tail lamps, 9 brake lamps,
                      10 / 11 the left / right indicators, 12 reversing, 13 the amber beacon, 14 hazards. The indicators,
                      hazards and beacons blink here, on the material's clock, so the game only switches them.
  M_RideTrafficGlass  the glass (slot traffic_glass): see-through, its vertex RGB the tint and A how dark.

Run on its own (UnrealEditor-Cmd ... -ExecutePythonScript=Tools/ue_traffic_kit.py) or from Tools/ue_build_rideuk.py's
build() (traffic_kit(L)). Never fails the build: it logs and leaves the traffic drawing boxes.
"""
import json
import os
import sys

import unreal

DEST = "/Game/RideUK/Traffic"
MAT_DIR = "/Game/RideUK/Materials"
DATA_FLOATS = 15


def log(msg):
    unreal.log("[Torque] traffic: " + msg)


# The surfaces' looks; keep the codes in step with Tools/traffic/kit.py SURF.
PRELUDE = r"""
float code = floor(VC.a * 255.0 / 16.0 + 0.01);
float3 c = VC.rgb;
float3 A = float3(D0, D1, D2);
float3 B = float3(D3, D4, D5);
float dirt = saturate(UV1.x);
float isBoard = abs(code - 13.0) < 0.5 ? 1.0 : 0.0;
float display = (isBoard > 0.5 && UV1.y > 3.0) ? 1.0 : 0.0;
float op = floor(D6 + 0.001);
float hasName = (display > 0.5 || D6 >= -0.001) ? 1.0 : 0.0;
float blink = step(0.5, frac(T * 1.5));
float flash = pow(saturate(sin(T * 12.566)), 6.0);
"""

ATLAS_UV = PRELUDE + r"""
float dest = floor(frac(max(D6, 0.0)) * 10.0 + 0.5);
float row = display > 0.5 ? (ROW0 + dest) : op;
float v = display > 0.5 ? UV1.y - 4.0 : UV1.y;
return float2(UV1.x, (max(row, 0.0) + 1.0 - saturate(v)) / ROWS);
"""

BASE = PRELUDE + r"""
float v = display > 0.5 ? UV1.y - 4.0 : UV1.y;
float inside = (v >= 0.0 && v <= 1.0) ? 1.0 : 0.0;
float m = Mask * inside * hasName;
float3 col = c;
if (abs(code - 1.0) < 0.5) col = A * c;
else if (abs(code - 2.0) < 0.5) col = B * c;
else if (isBoard > 0.5) col = display > 0.5 ? float3(0.01, 0.01, 0.01) : lerp(A, B, m);
else if (code >= 5.5 && code <= 12.5) col = c * 0.35;
float lamp = (code >= 5.5 && code <= 12.5) ? 1.0 : 0.0;
return col * (1.0 - (1.0 - lamp) * 0.4 * dirt);
"""

EMISSIVE = PRELUDE + r"""
float v = display > 0.5 ? UV1.y - 4.0 : UV1.y;
float inside = (v >= 0.0 && v <= 1.0) ? 1.0 : 0.0;
float3 e = 0;
float3 red = float3(1.0, 0.03, 0.01);
float3 amber = float3(1.0, 0.38, 0.02);
if (abs(code - 6.0) < 0.5) e = c * (D7 > 0.75 ? 90.0 : (D7 > 0.01 ? 40.0 : 0.0));
else if (abs(code - 7.0) < 0.5) e = (c.g > 0.5 ? c * 12.0 * saturate(D8 + D7) : red * (D8 * 6.0 + D9 * 28.0));
else if (abs(code - 8.0) < 0.5) e = red * D9 * 28.0;
else if (abs(code - 9.0) < 0.5) e = amber * saturate(D10 + D14) * blink * 30.0;
else if (abs(code - 10.0) < 0.5) e = amber * saturate(D11 + D14) * blink * 30.0;
else if (abs(code - 11.0) < 0.5) e = float3(1.0, 1.0, 0.95) * D12 * 25.0;
else if (abs(code - 12.0) < 0.5) e = amber * D13 * flash * 40.0;
else if (display > 0.5) e = amber * Mask * inside * 8.0;
return e;
"""

SURFACE = PRELUDE + r"""
// roughness, metallic, specular
float3 r = float3(0.3 + 0.35 * dirt, 0.0, 0.5);
if (abs(code - 3.0) < 0.5) r = float3(0.6, 0.0, 0.4);
else if (abs(code - 4.0) < 0.5) r = float3(0.22 + 0.3 * dirt, 1.0, 0.5);
else if (abs(code - 5.0) < 0.5) r = float3(0.85, 0.0, 0.3);
else if (code >= 5.5 && code <= 12.5) r = float3(0.08, 0.0, 0.7);
else if (abs(code - 14.0) < 0.5) r = float3(0.9, 0.0, 0.3);
else if (abs(code - 15.0) < 0.5) r = float3(0.75, 0.3, 0.4);
else if (display > 0.5) r = float3(0.1, 0.0, 0.6);
return r;
"""


def _custom(L, g, code, out_type, inputs):
    e = g.node(unreal.MaterialExpressionCustom, -400)
    L.try_set(e, "code", code)
    L.try_set(e, "output_type", out_type)
    ins = []
    for n, _ in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", n)
        ins.append(ci)
    L.try_set(e, "inputs", ins)
    for n, src in inputs:
        if isinstance(src, tuple):
            g.link(src[0], e, n, src[1])
        else:
            g.link(src, e, n)
    return e


def names_texture(folder):
    f = os.path.join(folder, "names.png")
    if not os.path.exists(f):
        return None
    t = unreal.AssetImportTask()
    for k, v in (("filename", f), ("destination_path", DEST), ("destination_name", "T_TrafficNames"),
                 ("automated", True), ("replace_existing", True), ("save", False)):
        t.set_editor_property(k, v)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([t])
    tex = unreal.load_asset(DEST + "/T_TrafficNames")
    if tex:
        tex.set_editor_property("srgb", True)
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
        unreal.EditorAssetLibrary.save_loaded_asset(tex)
    return tex


def body_material(L, tex, rows, row0):
    g = L.Graph(L.new_material("M_RideTraffic", MAT_DIR))
    L.instanced_usage(g.m)
    L.try_set(g.m, "used_with_static_lighting", False)
    E = unreal
    vc = g.node(E.MaterialExpressionVertexColor)
    uv1 = g.node(E.MaterialExpressionTextureCoordinate, coordinate_index=1)
    t = g.node(E.MaterialExpressionTime)
    data = [g.node(E.MaterialExpressionPerInstanceCustomData, data_index=i, const_default_value=(-1.0 if i == 6 else 0.0))
            for i in range(DATA_FLOATS)]
    O = E.CustomMaterialOutputType
    # [179] The vertex colour as a float4 (its plain output is RGB only, and the code reads VC.a: M_RideTraffic failed to
    # compile on SM5/SM6 in 178 and every vehicle drew in the default checkerboard).
    vc4 = g.op(E.MaterialExpressionAppendVector, vc, vc, a_out="", b_out="A")   # (its unnamed output is RGB)
    common = [("VC", vc4), ("UV1", uv1), ("T", t)] + [("D%d" % i, data[i]) for i in range(DATA_FLOATS)]
    atlas = _custom(L, g, ATLAS_UV.replace("ROWS", "%.1f" % rows).replace("ROW0", "%.1f" % row0), O.CMOT_FLOAT2, common)
    if tex is not None:
        s = g.node(E.MaterialExpressionTextureSample, -900, texture=tex, sampler_type=E.MaterialSamplerType.SAMPLERTYPE_COLOR)
        g.link(atlas, s, "UVs")
        mask = g.node(E.MaterialExpressionComponentMask, r=False, g=False, b=False, a=True)
        g.link(s, mask, "", "RGBA")
    else:
        mask = g.const(0.0)
    full = common + [("Mask", mask)]
    base = _custom(L, g, BASE, O.CMOT_FLOAT3, full)
    emis = _custom(L, g, EMISSIVE, O.CMOT_FLOAT3, full)
    surf = _custom(L, g, SURFACE, O.CMOT_FLOAT3, full)
    def pin(n, p):
        m = g.node(E.MaterialExpressionComponentMask, r=(p == 0), g=(p == 1), b=(p == 2), a=False)
        g.link(n, m)
        return m
    mel = L.mel
    mel.connect_material_property(base, "", E.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(emis, "", E.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.connect_material_property(pin(surf, 0), "", E.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(pin(surf, 1), "", E.MaterialProperty.MP_METALLIC)
    mel.connect_material_property(pin(surf, 2), "", E.MaterialProperty.MP_SPECULAR)
    mel.recompile_material(g.m)
    unreal.EditorAssetLibrary.save_loaded_asset(g.m)
    return g.m


def glass_material(L):
    m = L.new_material("M_RideTrafficGlass", MAT_DIR)
    L.instanced_usage(m)
    L.try_set(m, "used_with_static_lighting", False)
    L.try_set(m, "blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mode = getattr(unreal.TranslucencyLightingMode, "TLM_SURFACE_PER_PIXEL_LIGHTING", unreal.TranslucencyLightingMode.TLM_SURFACE)
    L.try_set(m, "translucency_lighting_mode", mode)
    L.try_set(m, "two_sided", True)
    L.try_set(m, "screen_space_reflections", True)
    g = L.Graph(m)
    E = unreal
    vc = g.node(E.MaterialExpressionVertexColor)
    fres = g.node(E.MaterialExpressionFresnel)
    L.try_set(fres, "exponent", 4.0)
    # (opacity: the glass's own darkness, more at a glancing angle)
    op = g.lerp(g.const(0.28), g.const(0.9), vc, alpha_out="A")
    op = g.op(E.MaterialExpressionAdd, op, g.op(E.MaterialExpressionMultiply, fres, const_b=0.5))
    mel = L.mel
    mel.connect_material_property(vc, "RGB", E.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(g.op(E.MaterialExpressionSaturate, op), "", E.MaterialProperty.MP_OPACITY)
    mel.connect_material_property(g.const(0.04), "", E.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(g.const(1.0), "", E.MaterialProperty.MP_SPECULAR)
    mel.recompile_material(m)
    unreal.EditorAssetLibrary.save_loaded_asset(m)
    return m


def _set_slots(mesh, body, glass):
    mats = list(mesh.get_editor_property("static_materials"))
    for i, sm in enumerate(mats):
        slot = str(sm.get_editor_property("material_slot_name"))
        sm.set_editor_property("material_interface", glass if "glass" in slot.lower() else body)
        mats[i] = sm
    mesh.set_editor_property("static_materials", mats)


def traffic_kit(L):
    """Imports the traffic's models; returns a line for the log."""
    try:
        folder = os.path.join(os.path.dirname(L.data_dir()), "RideUK", "Traffic")
        spec_file = os.path.join(folder, "traffic.json")
        if not os.path.exists(spec_file):
            return "no traffic models (python3 Tools/traffic/build.py)"
        spec = json.load(open(spec_file))
        hand = spec.get("hand_lods", [0.25, 0.06])
        tex = names_texture(folder)
        nm = spec.get("names", {})
        body = body_material(L, tex, float(nm.get("rows", 24)), float(nm.get("destination_row0", 16)))
        glass = glass_material(L)
        meshes = L.import_glbs(folder, DEST)
        sme = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
        for name, mesh in meshes.items():
            L.nanite_off(mesh)
            try:
                sme.remove_collisions(mesh)
            except Exception:
                pass
            _set_slots(mesh, body, glass)
            if name.endswith("_LOD1") or name.endswith("_LOD2"):
                unreal.EditorAssetLibrary.save_loaded_asset(mesh)
                continue
            if (name + "_LOD1") in meshes:
                try:
                    if sme.get_lod_count(mesh) > 1:
                        sme.remove_lods(mesh)
                    sme.set_lod_from_static_mesh(mesh, 1, meshes[name + "_LOD1"], 0, True)
                    screens = [1.0, float(hand[0])]
                    if (name + "_LOD2") in meshes:
                        sme.set_lod_from_static_mesh(mesh, 2, meshes[name + "_LOD2"], 0, True)
                        screens.append(float(hand[1]))
                    sme.set_lod_screen_sizes(mesh, screens)
                except Exception as e:
                    unreal.log_warning("[Torque] traffic: hand-made LODs of %s not set (%s)" % (name, e))
            # [179] set_lod_from_static_mesh adds the LOD meshes' own (importer) material slots: point every slot,
            # LOD1/LOD2's too, at M_RideTraffic / M_RideTrafficGlass (178: far LODs and bus wheels drew grey checks).
            _set_slots(mesh, body, glass)
            unreal.EditorAssetLibrary.save_loaded_asset(mesh)
        # [round 177] The glTF importer nests each mesh (DEST/SM_X/StaticMeshes/SM_X); World/TorqueTraffic loads
        # DEST/SM_X.SM_X, so each whole model (its LODs set) is copied up to that flat path.
        flat = 0
        for name, mesh in meshes.items():
            if "_LOD" in name:
                continue
            src = mesh.get_path_name().split(".")[0]
            path = DEST + "/" + name
            if src == path:
                flat += 1
                # [179] The import landed flat this time: an older nested copy (DEST/SM_X/StaticMeshes/SM_X, from an
                # earlier build) is loaded first by World/TorqueTraffic and still has the importer's LOD materials, so
                # it goes (the game then loads this flat one).
                nested = DEST + "/" + name + "/StaticMeshes/" + name
                if unreal.EditorAssetLibrary.does_asset_exist(nested):
                    unreal.EditorAssetLibrary.delete_asset(nested)
                    unreal.log("[Torque] traffic: removed the stale nested copy %s" % nested)
                continue
            if unreal.EditorAssetLibrary.does_asset_exist(path):
                unreal.EditorAssetLibrary.delete_asset(path)
            copy = unreal.EditorAssetLibrary.duplicate_asset(src, path)
            if copy is None:
                unreal.log_warning("[Torque] traffic: couldn't copy %s to %s" % (src, path))
                continue
            unreal.EditorAssetLibrary.save_loaded_asset(copy)
            flat += 1
        # (the importer's frame: traffic.json's (x, y, z) metres should be the mesh's (100x, -100y, 100z))
        first = sorted(n for n in meshes if n.startswith("SM_Traffic_") and "_LOD" not in n)
        frame = L.find_frame(meshes[first[0]], os.path.join(folder, first[0] + ".glb")) if first else None
        if frame and (frame[0] % 360 != 0 or frame[1] != 1 or abs(frame[2] - 1.0) > 1e-3):
            unreal.log_warning("[Torque] traffic: the importer's frame is %s, not the plain one World/TorqueTraffic expects" % (frame,))
        return "traffic: %d meshes, %d at %s/SM_*, frame %s" % (len(meshes), flat, DEST, frame)
    except Exception as e:
        unreal.log_warning("[Torque] traffic: not built (%s)" % e)
        return "traffic: not built (%s)" % e


if __name__ == "__main__":
    # (on its own: Tools/ue_build_level.py as a library, as ue_build_rideuk.py's level_lib() takes it)
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    sys.torque_build_level_as_library = True
    try:
        import ue_build_level as _L  # noqa: E402
    finally:
        sys.torque_build_level_as_library = False
    log(traffic_kit(_L))
