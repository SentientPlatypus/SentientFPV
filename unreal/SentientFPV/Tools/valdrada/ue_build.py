"""Build /Game/Maps/Manhattan from the converted Valdrada data (run inside the Unreal editor).

  UnrealEditor-Cmd.exe SentientFPV.uproject -ExecutePythonScript="<this file>" -unattended -RenderOffScreen

Inputs: <project>/Saved/Valdrada/out  (build_geo.py and convert_assets.mjs)
Env: FPV_VD_FORCE=1 reimports meshes and textures that already exist.
"""
import hashlib
import json
import math
import os
import random
import sys
import time

import unreal

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
from fpvmaps import levels, ue  # noqa: E402

sys.path.insert(0, HERE)
import importlib  # noqa: E402

import shaders  # noqa: E402
import typology  # noqa: E402

importlib.reload(shaders)
importlib.reload(typology)

PROJECT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
OUT = os.path.join(PROJECT, "Saved", "Valdrada", "out")
ROOT = "/Game/Environment/Valdrada"
MAP = "/Game/Maps/Manhattan"
FORCE = os.environ.get("FPV_VD_FORCE") == "1"
MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary
SMES = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
AXIS = (math.sin(math.radians(29.0)), -math.cos(math.radians(29.0)))   # uptown in (east, south)


def log(msg):
    ue.log("valdrada: " + msg)


# ----------------------------------------------------------------------------- imports

def texture(src, name, kind="color"):
    path = f"{ROOT}/Textures/{name}"
    if FORCE or not ue.exists(path):
        ue.import_file(src, f"{ROOT}/Textures", name)
        t = ue.load(path)
        if t is None:
            raise RuntimeError(f"texture import failed: {src}")
        if kind == "normal":
            t.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            t.set_editor_property("srgb", False)
            t.set_editor_property("flip_green_channel", False)
        elif kind == "masks":
            t.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
            t.set_editor_property("srgb", False)
        ue.save(t)
    return ue.load(path)


def find_mesh(folder):
    meshes = ue.find_assets(folder, unreal.StaticMesh)
    return meshes[0] if meshes else None


def import_mesh(glb, folder, nanite=True, collision="complex", full_uv=False):
    mesh = None if FORCE else find_mesh(folder)
    if mesh is not None:
        return mesh
    ue.import_file(glb, folder)
    mesh = find_mesh(folder)
    if mesh is None:
        ue.warn(f"no static mesh from {glb}")
        return None
    try:
        bs = SMES.get_lod_build_settings(mesh, 0)
        bs.set_editor_property("use_full_precision_u_vs", full_uv)
        bs.set_editor_property("generate_lightmap_u_vs", False)
        if os.path.basename(glb).startswith(("det_", "kit_")):
            bs.set_editor_property("distance_field_resolution_scale", 0.0)
        SMES.set_lod_build_settings(mesh, 0, bs)
    except Exception as e:  # noqa: BLE001
        ue.warn(f"build settings {folder}: {e}")
    try:
        ns = mesh.get_editor_property("nanite_settings")
        ns.set_editor_property("enabled", nanite)
        ns.set_editor_property("fallback_relative_error", 0.0 if collision == "complex" else 1.0)
        SMES.set_nanite_settings(mesh, ns, True)
    except Exception as e:  # noqa: BLE001
        ue.warn(f"nanite {folder}: {e}")
    body = mesh.get_editor_property("body_setup")
    if collision == "box":
        SMES.remove_collisions(mesh)
        SMES.add_simple_collisions(mesh, unreal.ScriptCollisionShapeType.BOX)
        body = mesh.get_editor_property("body_setup")
    if body is not None and collision == "complex":
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    for p in EAL.list_assets(folder, recursive=True):
        ue.save(str(p).split(".")[0])
    return mesh


def set_slots(mesh, mapping):
    """mapping: material slot name (the glTF material name) -> material."""
    for i, sm in enumerate(mesh.get_editor_property("static_materials")):
        name = str(sm.get_editor_property("material_slot_name"))
        imported = str(sm.get_editor_property("imported_material_slot_name"))
        mat = mapping.get(name) or mapping.get(imported)
        if mat is None:
            for k, v in mapping.items():
                if name.startswith(k) or imported.startswith(k):
                    mat = v
                    break
        if mat is not None:
            mesh.set_material(i, mat)
        else:
            ue.warn(f"{mesh.get_name()}: no material for slot {name}/{imported}")
    ue.save(mesh)


# ----------------------------------------------------------------------------- material graph

class Graph:
    def __init__(self, name, masked=False, two_sided=False):
        path = f"{ROOT}/Materials/{name}"
        self.mat = ue.load(path)
        if self.mat is None:
            self.mat = ue.asset_tools().create_asset(name, f"{ROOT}/Materials", unreal.Material, unreal.MaterialFactoryNew())
        MEL.delete_all_material_expressions(self.mat)
        self.mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED if masked else unreal.BlendMode.BLEND_OPAQUE)
        self.mat.set_editor_property("two_sided", two_sided)
        for flag in ("used_with_instanced_static_meshes", "used_with_nanite"):
            ue.try_set(self.mat, flag, True, quiet=True)
        self.y = 0

    def node(self, cls, **props):
        self.y += 90
        n = MEL.create_material_expression(self.mat, getattr(unreal, "MaterialExpression" + cls), -700, self.y)
        for k, v in props.items():
            n.set_editor_property(k, v)
        return n

    def link(self, src, dst, pin, out=""):
        if isinstance(src, tuple):
            src, out = src
        if not MEL.connect_material_expressions(src, out, dst, pin):
            ue.warn(f"{self.mat.get_name()}: link to {pin} failed")

    def out(self, src, prop):
        name = ""
        if isinstance(src, tuple):
            src, name = src
        MEL.connect_material_property(src, name, getattr(unreal.MaterialProperty, "MP_" + prop))

    def scalar(self, name, v):
        return self.node("ScalarParameter", parameter_name=name, default_value=float(v))

    def vector(self, name, v):
        return self.node("VectorParameter", parameter_name=name, default_value=ue.color(*v))

    def uv(self, i=0):
        return self.node("TextureCoordinate", coordinate_index=i)

    def tex(self, name, default, uv, kind="color"):
        sampler = {"color": unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, "normal": unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL,
                   "masks": unreal.MaterialSamplerType.SAMPLERTYPE_MASKS}[kind]
        n = self.node("TextureSampleParameter2D", parameter_name=name, texture=default, sampler_type=sampler)
        if uv is not None:
            self.link(uv, n, "UVs")
        return n

    def custom(self, code, inputs, out_type="CMOT_FLOAT3", extra=()):
        c = self.node("Custom", code=code, output_type=getattr(unreal.CustomMaterialOutputType, out_type))
        pins = []
        for nm, _ in inputs:
            ci = unreal.CustomInput()
            ci.set_editor_property("input_name", nm)
            pins.append(ci)
        c.set_editor_property("inputs", pins)
        outs = []
        for nm, ty in extra:
            co = unreal.CustomOutput()
            co.set_editor_property("output_name", nm)
            co.set_editor_property("output_type", getattr(unreal.CustomMaterialOutputType, ty))
            outs.append(co)
        if outs:
            c.set_editor_property("additional_outputs", outs)
        for nm, src in inputs:
            self.link(src, c, nm)
        return c

    def done(self):
        MEL.recompile_material(self.mat)
        ue.save(self.mat)
        return self.mat


def instance(name, parent, textures=None, scalars=None, vectors=None):
    path = f"{ROOT}/Materials/{name}"
    mi = ue.load(path)
    if mi is None:
        mi = ue.asset_tools().create_asset(name, f"{ROOT}/Materials", unreal.MaterialInstanceConstant,
                                           unreal.MaterialInstanceConstantFactoryNew())
    MEL.set_material_instance_parent(mi, parent)
    for k, v in (textures or {}).items():
        MEL.set_material_instance_texture_parameter_value(mi, k, v)
    for k, v in (scalars or {}).items():
        MEL.set_material_instance_scalar_parameter_value(mi, k, float(v))
    for k, v in (vectors or {}).items():
        MEL.set_material_instance_vector_parameter_value(mi, k, ue.color(*v))
    MEL.update_material_instance(mi)
    ue.save(mi)
    return mi


NOISE = """
struct FN { static float h(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
  static float n(float2 p) { float2 i = floor(p), f = frac(p); f = f*f*(3-2*f);
    return lerp(lerp(h(i), h(i+float2(1,0)), f.x), lerp(h(i+float2(0,1)), h(i+float2(1,1)), f.x), f.y); }
  static float fbm(float2 p) { return n(p)*0.55 + n(p*2.7+13)*0.3 + n(p*7.3+41)*0.15; } };
"""

# ground: UV0 = metres (east, south)
SURFACE = NOISE + """
float2 m = UV;
float2 a = float2(dot(m, float2(0.8746, 0.4848)), dot(m, float2(0.4848, -0.8746)));   // street-aligned metres
float macro = FN::fbm(m / 14.0);
float3 c = Tex * Tint.rgb * (1.0 - Macro + 2.0 * Macro * macro);
float wear = smoothstep(0.55, 0.8, FN::fbm(m / 3.1 + 7));
c = lerp(c, c * 0.72, wear * Patches);
// hairline cracks: the zero crossings of warped noise, only in places
float w = FN::fbm(m * 0.45 + 3);
float k = abs(FN::n(m * 0.55 + float2(w * 3, w * 2)) - 0.5);
float crack = (1.0 - smoothstep(0.004, 0.018, k)) * smoothstep(0.55, 0.7, FN::n(m * 0.09 + 19));
c *= 1.0 - 0.6 * crack * Cracks;
if (Joint > 0.0) {
  float2 g = abs(frac(a / Joint) - 0.5) * Joint;
  float e = fwidth(a.x) + 0.008;
  float line_ = 1.0 - smoothstep(0.008, 0.008 + e, min(Joint * 0.5 - g.x, Joint * 0.5 - g.y));
  float2 cell = floor(a / Joint);
  c *= (0.9 + 0.2 * FN::h(cell)) * (1.0 - 0.35 * line_);
  c *= 1.0 - 0.25 * step(0.965, FN::n(a * 7.0));   // gum spots
}
return c;
"""

FACADE = NOISE + """
float u = UV0.x, h = UV0.y;
float mod_ = max(UV1.x, 0.5), fh = max(UV1.y, 2.4);
float store = UV2.x, seed = UV2.y;
float bay = floor(u / mod_), fx = frac(u / mod_);
float fl = floor((h - store) / fh), fy = frac((h - store) / fh);
float aaU = clamp(fwidth(u) / mod_, 0.001, 1.0), aaV = clamp(fwidth(h) / fh, 0.001, 1.0);
float far_ = saturate(max(aaU, aaV) * 3.0 - 0.35);
#define BOX(x, lo, hi, w) (smoothstep((lo) - (w), (lo) + (w), x) * (1.0 - smoothstep((hi) - (w), (hi) + (w), x)))
float rnd = FN::h(float2(bay + seed * 91.0, fl * 7.0 + seed * 13.0));
float lum = dot(Wall, float3(0.3, 0.59, 0.11)) / max(dot(Tex.SampleLevel(TexSampler, float2(0.5, 0.5), 14).rgb, float3(0.3, 0.59, 0.11)), 0.02);
float3 tint = Tint.rgb;
float3 wall = lerp(tint * lum, Wall * tint * 3.0, 0.25);
wall *= 0.88 + 0.24 * FN::fbm(float2(u, h) / 6.0 + seed * 40);
wall *= lerp(0.72, 1.0, saturate(h / 2.5));                     // street grime
float rough = WallRough, metal = 0.0;
float3 col = wall, emis = 0.0;
float glass = 0.0, room = 0.0, lit = 0.0;
float3 frameCol = rnd > 0.6 ? float3(0.45, 0.44, 0.41) : float3(0.025, 0.025, 0.028);
if (seed > 0.55) frameCol = float3(0.02, 0.02, 0.022);
if (h >= store) {
  if (Curtain > 0.5) {
    float mull = 1.0 - BOX(frac(u / mod_ * 2.0), 0.03, 0.97, aaU * 2.0);
    float spandrel = 1.0 - BOX(fy, 0.2, 0.985, aaV);
    glass = (1.0 - mull) * (1.0 - spandrel);
    float3 mcol = seed > 0.5 ? float3(0.35, 0.37, 0.39) : float3(0.03, 0.035, 0.04);
    col = lerp(mcol, tint * 0.35 + float3(0.02, 0.04, 0.05), spandrel * (1.0 - mull));
    rough = 0.3; metal = lerp(0.8, 0.5, spandrel);
  } else {
    float wx = WinW * 0.5, lo = Sill, hi = Sill + WinH;
    float open_ = BOX(fx, 0.5 - wx, 0.5 + wx, aaU) * BOX(fy, lo, hi, aaV);
    float fw = 0.07 / mod_, fvh = 0.07 / fh;
    float inner = BOX(fx, 0.5 - wx + fw, 0.5 + wx - fw, aaU) * BOX(fy, lo + fvh, hi - fvh, aaV);
    float midbar = BOX(fy, lo + WinH * 0.5 - fvh * 0.5, lo + WinH * 0.5 + fvh * 0.5, aaV);
    float lintel = BOX(fx, 0.5 - wx - fw, 0.5 + wx + fw, aaU) * BOX(fy, hi, hi + 0.3 / fh, aaV);
    float sill = BOX(fx, 0.5 - wx - fw, 0.5 + wx + fw, aaU) * BOX(fy, lo - 0.14 / fh, lo, aaV);
    float shadow = BOX(fx, 0.5 - wx, 0.5 + wx, aaU) * BOX(fy, lo - 0.45 / fh, lo - 0.14 / fh, aaV);
    col *= 1.0 - 0.25 * shadow;
    col = lerp(col, saturate(tint * 1.4 + 0.12), max(lintel, sill));
    col = lerp(col, frameCol, open_);
    glass = inner * (1.0 - midbar);
    // window air conditioners
    float ac = step(0.82, FN::h(float2(bay * 3.1 + seed, fl * 1.7))) * BOX(fx, 0.5 - wx * 0.55, 0.5 + wx * 0.55, aaU) * BOX(fy, lo, lo + 0.34 / fh, aaV);
    col = lerp(col, float3(0.3, 0.31, 0.31), ac); glass *= 1.0 - ac;
  }
} else {
  // shop fronts: piers, bulkhead, plate glass, sign band
  float sb = floor(u / (mod_ * 3.0)), sx = frac(u / (mod_ * 3.0));
  float r2 = FN::h(float2(sb + seed * 57.0, seed * 31.0));
  float pier = 1.0 - BOX(sx, 0.03, 0.97, aaU / 3.0);
  float sign_ = BOX(h, store - 1.0, store - 0.2, fwidth(h)) * (1.0 - pier);
  float bulk = 1.0 - smoothstep(0.35, 0.42, h);
  float3 base = tint * 0.55 * lum;
  float3 pal[6] = { float3(0.3, 0.015, 0.012), float3(0.008, 0.04, 0.12), float3(0.006, 0.06, 0.035),
                    float3(0.012, 0.012, 0.014), float3(0.55, 0.53, 0.47), float3(0.45, 0.2, 0.012) };
  float3 sc = pal[(int)(r2 * 5.999)];
  col = base; glass = 0.0; rough = 0.55;
  if (pier < 0.5) { col = float3(0.02, 0.02, 0.022); metal = 0.6; rough = 0.3;
    glass = BOX(h, 0.42, store - 1.1, fwidth(h)) * BOX(frac(u / 1.6), 0.035, 0.965, fwidth(u) / 1.6); }
  col = lerp(col, base * 0.7, bulk);
  // lettering: blocky glyphs on the middle of the sign
  float2 gc = float2(floor(u / 0.34), floor((h - (store - 0.82)) / 0.09));
  float letter = step(0.5, FN::h(gc + r2 * 77.0)) * BOX(sx, 0.2 + 0.2 * r2, 0.8 - 0.1 * r2, aaU) * BOX(h, store - 0.82, store - 0.37, fwidth(h)) * step(0.18, frac(u / 0.34));
  float3 lc = r2 * 5.999 >= 4.0 ? float3(0.02, 0.02, 0.02) : float3(0.7, 0.68, 0.6);
  col = lerp(col, lerp(sc, lc, letter * (1.0 - far_)), sign_);
  metal *= 1.0 - sign_;
  lit = 1.0;
}
// interior mapping: a box room behind each pane
float3 V = normalize(WP - Cam);
float3 dp1 = ddx(WP), dp2 = ddy(WP);
float du1 = ddx(u), du2 = ddy(u);
float3 T = dp1 * du1 + dp2 * du2;
T = dot(T, T) > 1e-12 ? normalize(T) : float3(1, 0, 0);
float3 N = normalize(Nrm);
float rw = lit > 0.5 ? mod_ * 3.0 : mod_, rh = lit > 0.5 ? max(store, 3.0) : fh, rd = lit > 0.5 ? 7.0 : 4.0;
float3 p = float3((lit > 0.5 ? frac(u / rw) : fx) * rw, (lit > 0.5 ? h / rh : fy) * rh, 0.0);
float3 d = float3(dot(V, T), V.z, max(dot(V, -N), 0.02));
d.x = abs(d.x) < 1e-4 ? 1e-4 : d.x; d.y = abs(d.y) < 1e-4 ? 1e-4 : d.y;
float tx = ((d.x > 0 ? rw : 0.0) - p.x) / d.x, ty = ((d.y > 0 ? rh : 0.0) - p.y) / d.y, tz = rd / d.z;
float t = min(tx, min(ty, tz));
float3 q = p + d * t;
float rr = FN::h(float2((lit > 0.5 ? floor(u / rw) : bay) * 5.3 + seed * 7.0, (lit > 0.5 ? -1.0 : fl) * 3.7));
float3 paint = lerp(float3(0.35, 0.3, 0.22), float3(0.18, 0.24, 0.3), FN::h(float2(rr * 19.0, 3.0)));
float3 inside = paint;
if (t == ty) inside = d.y > 0 ? float3(0.55, 0.54, 0.5) : float3(0.09, 0.055, 0.03);
else if (t == tx) inside = paint * 0.7;
else {
  // shelves and furniture on the back wall
  float2 cell = floor(q.xy / float2(0.55, 0.7));
  float item = step(lit > 0.5 ? 0.35 : 0.72, FN::h(cell + rr * 31.0)) * step(q.y, lit > 0.5 ? 2.3 : 1.2);
  inside = lerp(paint, paint * float3(FN::h(cell + 1), FN::h(cell + 2), FN::h(cell + 3)) * 1.6, item);
}
inside *= 1.0 - 0.45 * saturate(q.z / rd);
float lamp = (t == ty && d.y > 0) ? step(abs(frac(q.x / 2.0) - 0.5), 0.12) * step(abs(frac(q.z / 2.0) - 0.5), 0.2) : 0.0;
float on = lit > 0.5 ? 1.0 : step(0.8, rr);
float blind = lit > 0.5 ? 0.0 : step(1.0 - FN::h(float2(rr * 41.0, 1.0)) * 0.7, fy);
float3 see = lerp(inside * (lit > 0.5 ? 0.42 : 0.06 + 0.3 * on) + lamp * on * 1.6, float3(0.22, 0.2, 0.17), blind);
float fres = pow(1.0 - saturate(dot(-V, N)), 4.0);
float3 refl = Curtain > 0.5 ? lerp(float3(0.16, 0.22, 0.27), tint * 0.6 + 0.08, 0.35) * (0.93 + 0.14 * rnd) : float3(0.1, 0.12, 0.14);
float3 gcol = lit > 0.5 ? float3(0.03, 0.035, 0.04) : refl;
float gmetal = lit > 0.5 ? 0.0 : (Curtain > 0.5 ? 1.0 : 0.85);
float avg = Curtain > 0.5 ? 0.72 : (h < store ? glass : WinW * WinH * 0.8);
if (h >= store) glass = lerp(glass, avg, far_);
col = lerp(col, gcol, glass);
rough = lerp(rough, 0.045 + 0.05 * step(0.9, rnd), glass);
metal = lerp(metal, gmetal, glass);
emis = see * glass * (1.0 - far_) * (1.0 - fres) * (lit > 0.5 ? 1.0 : (Curtain > 0.5 ? 0.22 : 0.45)) * InteriorGain;
Rough = rough; Metal = metal; Emis = emis;
return col;
"""


def build_materials():
    A = json.load(open(os.path.join(OUT, "assets", "assets_manifest.json")))
    pbr = {}
    for name, e in A["pbr"].items():
        pbr[name] = {"D": texture(os.path.join(OUT, "assets", e["albedo"]), f"T_{name}_D"),
                     "N": texture(os.path.join(OUT, "assets", e["normal"]), f"T_{name}_N", "normal"),
                     "ORM": texture(os.path.join(OUT, "assets", e["orm"]), f"T_{name}_ORM", "masks")}
    d = pbr["asphalt"]

    g = Graph("M_VD_Ground")
    uv = g.uv(0)
    div = g.node("Divide")
    g.link(uv, div, "A")
    g.link(g.scalar("TileM", 4), div, "B")
    tex = g.tex("Albedo", d["D"], div)
    nrm = g.tex("Normal", d["N"], div, "normal")
    orm = g.tex("ORM", d["ORM"], div, "masks")
    col = g.custom(SURFACE, [("UV", uv), ("Tex", (tex, "RGB")), ("Tint", g.vector("Tint", (1, 1, 1))),
                             ("Macro", g.scalar("Macro", 0.18)), ("Patches", g.scalar("Patches", 0.0)),
                             ("Cracks", g.scalar("Cracks", 0.0)), ("Joint", g.scalar("Joint", 0.0))])
    g.out(col, "BASE_COLOR")
    g.out((nrm, "RGB"), "NORMAL")
    mul = g.node("Multiply")
    g.link((orm, "G"), mul, "A")
    g.link(g.scalar("RoughScale", 1.0), mul, "B")
    g.out(mul, "ROUGHNESS")
    g.out((orm, "R"), "AMBIENT_OCCLUSION")
    ground = g.done()

    g = Graph("M_VD_Facade", two_sided=False)
    uv0 = g.uv(0)
    div = g.node("Divide")
    g.link(uv0, div, "A")
    g.link(g.scalar("TileM", 3.0), div, "B")
    tex = g.tex("Albedo", pbr["brick_red"]["D"], div)
    nrm = g.tex("Normal", pbr["brick_red"]["N"], div, "normal")
    texobj = g.node("TextureObjectParameter", parameter_name="Albedo", texture=pbr["brick_red"]["D"])
    inputs = [("UV0", uv0), ("UV1", g.uv(1)), ("UV2", g.uv(2)), ("Wall", (tex, "RGB")), ("Tex", texobj),
              ("Tint", g.node("VertexColor")), ("WP", g.node("WorldPosition")), ("Cam", g.node("CameraPositionWS")),
              ("Nrm", g.node("VertexNormalWS"))]
    inputs += [(k, g.scalar(k, v)) for k, v in (("WinW", 0.5), ("WinH", 0.56), ("Sill", 0.24), ("Curtain", 0.0),
                                                ("WallRough", 0.85), ("InteriorGain", 1.0))]
    fc = g.custom(FACADE, inputs, extra=(("Rough", "CMOT_FLOAT1"), ("Metal", "CMOT_FLOAT1"), ("Emis", "CMOT_FLOAT3")))
    g.out(fc, "BASE_COLOR")
    g.out((fc, "Rough"), "ROUGHNESS")
    g.out((fc, "Metal"), "METALLIC")
    g.out((fc, "Emis"), "EMISSIVE_COLOR")
    g.out((nrm, "RGB"), "NORMAL")
    facade = g.done()

    # flat vertex-colour materials (furniture, roof plant, painted trim)
    def vc_material(name, rough, metal, emissive=0.0, two_sided=False):
        g = Graph(name, two_sided=two_sided)
        vc = g.node("VertexColor")
        g.out((vc, ""), "BASE_COLOR")
        g.out(g.scalar("Rough", rough), "ROUGHNESS")
        g.out(g.scalar("Metal", metal), "METALLIC")
        if emissive:
            mul = g.node("Multiply")
            g.link((vc, ""), mul, "A")
            g.link(g.scalar("Glow", emissive), mul, "B")
            g.out(mul, "EMISSIVE_COLOR")
        return g.done()

    g = Graph("M_VD_Trim")
    wp = g.node("WorldPosition")
    uvw = g.custom("return float2(P.x + P.y, P.z) / 250.0;", [("P", wp)], "CMOT_FLOAT2")
    tex = g.tex("Albedo", pbr["stone_lime"]["D"], uvw)
    col = g.custom("float l = dot(T, float3(0.3, 0.59, 0.11)); return C * (0.45 + 1.1 * l);",
                   [("T", (tex, "RGB")), ("C", g.node("VertexColor"))])
    g.out(col, "BASE_COLOR")
    g.out(g.scalar("Rough", 0.8), "ROUGHNESS")
    trim = g.done()

    # the streamed landmarks (vd_landmarks.mjs): their own facade textures, set at runtime, times a per-vertex tint
    g = Graph("M_VD_Landmark", two_sided=True)
    uv = g.uv(0)
    col = g.custom("return T * pow(max(C.rgb, 0.0), 2.2);",
                   [("T", (g.tex("Albedo", pbr["stone_lime"]["D"], uv), "RGB")), ("C", g.node("VertexColor"))])
    g.out(col, "BASE_COLOR")
    orm = g.tex("ORM", pbr["stone_lime"]["ORM"], uv, "masks")
    for chan, name, prop in (("G", "Rough", "ROUGHNESS"), ("B", "Metal", "METALLIC")):
        mul = g.node("Multiply")
        g.link((orm, chan), mul, "A")
        g.link(g.scalar(name, 1.0), mul, "B")
        g.out(mul, prop)
    g.done()

    def surf(name, tex, tile, tint=(1, 1, 1), **kw):
        t = pbr[tex]
        return instance(name, ground, {"Albedo": t["D"], "Normal": t["N"], "ORM": t["ORM"]},
                        {"TileM": tile, **kw}, {"Tint": (*tint, 1)})

    grass_d = texture(os.path.join(PROJECT, "Saved", "Valdrada", "cache", "textures", "grass_col.jpg"), "T_grass_D")
    grass_n = texture(os.path.join(PROJECT, "Saved", "Valdrada", "cache", "textures", "grass_nrm.jpg"), "T_grass_N", "normal")

    paint = {}
    for n, c in (("paintW", (0.55, 0.55, 0.53)), ("paintY", (0.62, 0.38, 0.02)), ("paintG", (0.02, 0.2, 0.08)),
                 ("busred", (0.28, 0.035, 0.02)), ("warn", (0.45, 0.24, 0.02))):
        paint[n] = instance(f"MI_VD_{n}", ground, {"Albedo": pbr["concrete_smooth"]["D"], "Normal": d["N"], "ORM": d["ORM"]},
                            {"TileM": 3, "Macro": 0.25, "Patches": 0.5, "Cracks": 0.7}, {"Tint": (c[0] * 2.0, c[1] * 2.0, c[2] * 2.0, 1)})
    slots = {
        "g_asphalt": surf("MI_VD_asphalt", "asphalt", 5.0, (0.95, 0.96, 1.0), Macro=0.22, Patches=0.55, Cracks=1.0),
        "g_gutter": surf("MI_VD_gutter", "asphalt", 3.0, (0.7, 0.7, 0.7), Cracks=0.5),
        "g_sidewalk": surf("MI_VD_sidewalk", "sidewalk", 3.0, (1.0, 0.98, 0.95), Macro=0.14, Joint=1.52, Cracks=0.3),
        "g_curb": surf("MI_VD_curb", "concrete_smooth", 2.0, (1.1, 1.1, 1.08)),
        "g_path": surf("MI_VD_path", "paving_brick", 2.5, (0.9, 0.85, 0.8)),
        "g_brick": surf("MI_VD_paver", "paving_brick", 2.5),
        "g_rwall": surf("MI_VD_rwall", "granite", 3.0),
        "g_terrain": surf("MI_VD_terrain", "concrete_smooth", 6.0, (0.55, 0.53, 0.5), Macro=0.2),
        "g_grass": instance("MI_VD_grass", ground, {"Albedo": grass_d, "Normal": grass_n, "ORM": pbr["mulch"]["ORM"]},
                            {"TileM": 3.0, "Macro": 0.3}, {"Tint": (0.8, 0.85, 0.65, 1)}),
    }
    slots.update({"g_" + k: v for k, v in paint.items()})

    def fac(name, tex, tile=3.0, rough=0.85, **kw):
        t = pbr[tex]
        return instance(name, facade, {"Albedo": t["D"], "Normal": t["N"]}, {"TileM": tile, "WallRough": rough, **kw})

    slots.update({
        "f_brick": fac("MI_VD_f_brick", "brick_red", 2.6, WinW=0.46, WinH=0.58),
        "f_tan": fac("MI_VD_f_tan", "brick_tan", 2.6, WinW=0.52, WinH=0.56),
        "f_brownstone": fac("MI_VD_f_brownstone", "brownstone", 3.0, WinW=0.48, WinH=0.64, Sill=0.2),
        "f_lime": fac("MI_VD_f_lime", "stone_lime", 3.0, 0.75, WinW=0.5, WinH=0.66, Sill=0.18),
        "f_granite": fac("MI_VD_f_granite", "granite", 3.0, 0.6, WinW=0.44, WinH=0.6),
        "f_concrete": fac("MI_VD_f_concrete", "concrete_precast", 3.0, WinW=0.7, WinH=0.5),
        "f_painted": fac("MI_VD_f_painted", "panel_paint", 3.0, 0.7, WinW=0.6, WinH=0.6),
        "f_glass": fac("MI_VD_f_glass", "concrete_smooth", 3.0, 0.4, Curtain=1.0),
        "f_glassblue": fac("MI_VD_f_glassblue", "concrete_smooth", 3.0, 0.4, Curtain=1.0),
        "roof": surf("MI_VD_roof", "roof_gravel", 3.0, (0.8, 0.8, 0.8)),
        "trim": trim,
        "metal": vc_material("M_VD_Metal", 0.55, 0.35, two_sided=True),
        "p_metal": vc_material("M_VD_Prop", 0.5, 0.25, two_sided=True),
        "p_light": vc_material("M_VD_Lamp", 0.4, 0.0, emissive=1.2),
        "p_glass": vc_material("M_VD_PropGlass", 0.05, 0.8, two_sided=True),
    })

    slots.update(building_materials(pbr, surf))

    g = Graph("M_VD_Ped")
    tex = g.tex("Albedo", d["D"], None)
    g.out((tex, "RGB"), "BASE_COLOR")
    g.out(g.scalar("Rough", 0.75), "ROUGHNESS")
    ped = g.done()
    g = Graph("M_VD_PedHair", masked=True, two_sided=True)
    tex = g.tex("Albedo", d["D"], None)
    g.out((tex, "RGB"), "BASE_COLOR")
    g.out((tex, "A"), "OPACITY_MASK")
    g.out(g.scalar("Rough", 0.6), "ROUGHNESS")
    hair = g.done()
    return A, slots, ped, hair


def building_materials(pbr, surf):
    """Materials of the 3D core facades: glazing with rooms, masonry relief, painted metal, signs."""
    g = Graph("M_VD_Window")
    inputs = [("UV0", g.uv(0)), ("UV1", g.uv(1)), ("UV2", g.uv(2)), ("Tint", g.node("VertexColor")),
              ("WP", g.node("WorldPosition")), ("Cam", g.node("CameraPositionWS")), ("Nrm", g.node("VertexNormalWS"))]
    inputs += [(k, g.scalar(k, v)) for k, v in (("WinW", 0.5), ("WinH", 0.6), ("Sill", 0.22), ("Curtain", 0.0),
                                                ("Resi", 1.0), ("InteriorGain", 1.0), ("Mirror", 0.3), ("TintMix", 0.35), ("Gamma", 2.2))]
    fc = g.custom(shaders.WINDOW, inputs, extra=(("Rough", "CMOT_FLOAT1"), ("Metal", "CMOT_FLOAT1"),
                                                 ("Emis", "CMOT_FLOAT3"), ("Nor", "CMOT_FLOAT3")))
    g.out(fc, "BASE_COLOR")
    g.out((fc, "Rough"), "ROUGHNESS")
    g.out((fc, "Metal"), "METALLIC")
    g.out((fc, "Emis"), "EMISSIVE_COLOR")
    g.out((fc, "Nor"), "NORMAL")
    window = g.done()

    g = Graph("M_VD_Masonry")
    div = g.node("Divide")
    g.link(g.uv(0), div, "A")
    g.link(g.scalar("TileM", 3.0), div, "B")
    d = pbr["brick_red"]
    tex = g.tex("Albedo", d["D"], div)
    nrm = g.tex("Normal", d["N"], div, "normal")
    orm = g.tex("ORM", d["ORM"], div, "masks")
    texobj = g.node("TextureObjectParameter", parameter_name="Albedo", texture=d["D"])
    col = g.custom(shaders.MASONRY, [("Wall", (tex, "RGB")), ("Tex", texobj), ("Tint", g.node("VertexColor")),
                                     ("WP", g.node("WorldPosition")), ("Gamma", g.scalar("Gamma", 2.2))])
    g.out(col, "BASE_COLOR")
    g.out((nrm, "RGB"), "NORMAL")
    mul = g.node("Multiply")
    g.link((orm, "G"), mul, "A")
    g.link(g.scalar("RoughScale", 1.0), mul, "B")
    g.out(mul, "ROUGHNESS")
    g.out((orm, "R"), "AMBIENT_OCCLUSION")
    masonry = g.done()

    def painted(name, rough, metal, glow=0.0, two_sided=False):
        g = Graph(name, two_sided=two_sided)
        col = g.custom("return pow(max(C.rgb, 0.0), 2.2) * (0.9 + 0.2 * frac(sin(dot(floor(P.xy / 90.0 + P.z / 130.0), float2(12.9898, 78.233))) * 43758.5453));",
                       [("C", g.node("VertexColor")), ("P", g.node("WorldPosition"))])
        g.out(col, "BASE_COLOR")
        g.out(g.scalar("Rough", rough), "ROUGHNESS")
        g.out(g.scalar("Metal", metal), "METALLIC")
        if glow:
            m = g.node("Multiply")
            g.link(col, m, "A")
            g.link(g.scalar("Glow", glow), m, "B")
            g.out(m, "EMISSIVE_COLOR")
        return g.done()

    atlas = texture(os.path.join(OUT, "assets", "signs.png"), "T_signs")
    atlas.set_editor_property("never_stream", True)   # streaming left the lettering on a low mip
    ue.save(atlas)
    g = Graph("M_VD_Sign")
    # the sign quads run right-to-left as seen from the street: mirror u inside each atlas column
    flip = g.custom("return float2((floor(UV.x * 2.0) + 1.0 - frac(UV.x * 2.0)) * 0.5, UV.y);",
                    [("UV", g.uv(0))], out_type="CMOT_FLOAT2")
    tex = g.tex("Albedo", atlas, flip)
    for prop, k in (("BASE_COLOR", 0.75), ("EMISSIVE_COLOR", 0.22)):
        m = g.node("Multiply")
        g.link((tex, "RGB"), m, "A")
        g.link(g.scalar(prop.title().replace("_", ""), k), m, "B")
        g.out(m, prop)
    g.out(g.scalar("Rough", 0.45), "ROUGHNESS")
    sign = g.done()

    slots = {"sign": sign, "mtl": painted("M_VD_Mtl", 0.42, 0.5), "spandrel": painted("M_VD_Spandrel", 0.1, 0.75),
             "lamp": painted("M_VD_ShedLamp", 0.4, 0.0, glow=3.0), "cloth": painted("M_VD_Cloth", 0.85, 0.0, two_sided=True)}
    for name, t in typology.TYPO.items():
        slots["w_" + name] = instance(f"MI_VD_w_{name}", window, None,
                                      {"WinW": t["WinW"], "WinH": t["WinH"], "Sill": t["Sill"], "Resi": t["Resi"],
                                       "Curtain": t.get("Curtain", 0), "Mirror": 0.48 if name == "glassblue" else (0.4 if t.get("Curtain") else 0.28)})
    # the Valdrada tower kit's surfaces (vd_export.mjs)
    slots["kglass"] = instance("MI_VD_kglass", window, None, {"Curtain": 1, "Resi": 0, "Mirror": 0.45, "TintMix": 0.8})
    slots["kwin"] = instance("MI_VD_kwin", window, None, {"Curtain": 1, "Resi": 1, "Mirror": 0.2, "TintMix": 0.6})
    g = Graph("M_VD_Kit")
    kit = g.custom(shaders.KIT, [("Col", g.node("VertexColor")), ("WP", g.node("WorldPosition")), ("Nrm", g.node("VertexNormalWS"))]
                   + [(k, g.scalar(k, v)) for k, v in (("CourseH", 0.0), ("UnitW", 1.0), ("Joint", 0.01), ("Vary", 0.0),
                                                       ("MortarGain", 0.8))])
    g.out(kit, "BASE_COLOR")
    g.out(g.scalar("Rough", 0.82), "ROUGHNESS")
    g.out(g.scalar("Metal", 0.0), "METALLIC")
    base = g.done()
    for name, p in (("kbrick", {"CourseH": 0.075, "UnitW": 0.215, "Vary": 0.3, "MortarGain": 1.35}),
                    ("kstone", {"CourseH": 0.45, "UnitW": 1.3, "Joint": 0.012, "Vary": 0.1}),
                    ("kmetal", {"Rough": 0.34, "Metal": 0.65}), ("kroof", {"Rough": 0.92})):
        slots[name] = instance("MI_VD_" + name, base, None, p)
    looks = {"brick": ("brick_red", 2.6), "tan": ("brick_tan", 2.6), "brownstone": ("brownstone", 3.0),
             "lime": ("stone_lime", 3.0), "granite": ("granite", 3.0), "concrete": ("concrete_precast", 3.0),
             "painted": ("panel_paint", 3.0), "stone": ("stone_lime", 2.0), "wood": ("concrete_smooth", 1.5)}
    for name, (tex_name, tile) in looks.items():
        t = pbr[tex_name]
        slots["m_" + name] = instance(f"MI_VD_m_{name}", masonry, {"Albedo": t["D"], "Normal": t["N"], "ORM": t["ORM"]},
                                      {"TileM": tile})
    return slots


# ----------------------------------------------------------------------------- level

LIGHT = {
    "sun": {"pitch": -38.0, "yaw": 62.0, "lux": 7.0, "temperature": 5400.0, "source_angle": 0.6, "volumetric": 1.0},
    "sky": {"skylight": 1.25, "mie_scale": 0.004, "mie_anisotropy": 0.8},
    "fog": {"density": 0.006, "falloff": 0.08, "start_m": 150, "volumetric": False, "scattering": 0.6,
            "extinction": 0.6, "albedo": (200, 215, 235), "z_m": 0.0},
    "clouds": {"bottom_km": 4.0, "height_km": 3.0},
    "post": {"exposure_bias": 0.5, "bloom": 0.5, "saturation": 1.0, "contrast": 1.04, "white_temp": 6300,
             "vignette": 0.25, "tint": (1.0, 1.0, 1.0), "motion_blur": 0.12},
}


def xf(x, y, z, yaw=0.0, s=1.0):
    return unreal.Transform(unreal.Vector(x * 100, y * 100, z * 100), unreal.Rotator(pitch=0, yaw=yaw, roll=0),
                            unreal.Vector(s, s, s))


def build():
    t0 = time.time()
    ue.set_log_file(os.path.join(PROJECT, "Saved", "Logs", "FpvValdrada.log"))
    A, slots, ped_mat, hair_mat = build_materials()
    layout = json.load(open(os.path.join(OUT, "layout.json")))
    adir = os.path.join(OUT, "assets")

    meshes = {}
    # city geometry is regenerated by every build_geo run, so never reuse the old import
    stamp_file = os.path.join(OUT, "imported.json")
    stamps = json.load(open(stamp_file)) if os.path.exists(stamp_file) else {}
    for m in layout["meshes"]:
        name = m["name"]
        with open(os.path.join(OUT, "geo", name + ".glb"), "rb") as f:
            digest = hashlib.sha1(f.read()).hexdigest()
        if stamps.get(name) != digest and EAL.does_directory_exist(f"{ROOT}/City/{name}"):
            EAL.delete_directory(f"{ROOT}/City/{name}")
        mesh = import_mesh(os.path.join(OUT, "geo", name + ".glb"), f"{ROOT}/City/{name}",
                           collision="none" if m["kind"] in ("far", "det", "kit") else "complex", full_uv=True)
        if mesh:
            set_slots(mesh, slots)
            if m["kind"] in ("det", "kit"):
                # facade relief is visual only; the bld shell behind it carries collision. Its imported
                # convex hull stayed queryable even with the actor set to NoCollision, and War Mode
                # ground probes hit it (0 buildings placed, 13/30).
                SMES.remove_collisions(mesh)
                body = mesh.get_editor_property("body_setup")
                if body is not None:
                    body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
                ue.save(mesh)
            meshes[name] = (mesh, m["kind"])
            stamps[name] = digest
            json.dump(stamps, open(stamp_file, "w"))
    log(f"{len(meshes)} city meshes ({time.time() - t0:.0f}s)")

    props = {}
    for f in os.listdir(os.path.join(OUT, "geo")):
        if f.startswith("prop_"):
            n = f[5:-4]
            mesh = import_mesh(os.path.join(OUT, "geo", f), f"{ROOT}/Props/{n}", nanite=True,
                               collision="none" if n.startswith(("flowers", "awning")) else "complex")
            if mesh:
                set_slots(mesh, slots)
                props[n] = mesh
    vehicles = {}
    for n, e in A["vehicles"].items():
        mesh = import_mesh(os.path.join(adir, e["glb"]), f"{ROOT}/Vehicles/{n}", collision="box")
        if mesh:
            vehicles[n] = mesh
    log(f"{len(vehicles)} vehicles ({time.time() - t0:.0f}s)")
    trees = {}
    for n, e in A["trees"]["models"].items():
        mesh = import_mesh(os.path.join(adir, e["glb"]), f"{ROOT}/Trees/{n}", collision="none")
        if mesh:
            trees[n] = (mesh, e["height"])
    log(f"{len(trees)} tree species ({time.time() - t0:.0f}s)")
    peds = 0
    for body, e in A["peds"]["bodies"].items():
        alb = texture(os.path.join(adir, e["albedo"]), f"T_ped_{body}_D")
        mats = {"opaque": instance(f"MI_VD_ped_{body}", ped_mat, {"Albedo": alb})}
        if e.get("hair"):
            mats["hair"] = instance(f"MI_VD_hair_{body}", hair_mat,
                                    {"Albedo": texture(os.path.join(adir, e["hair"]), f"T_ped_{body}_H")})
        for k, rel in enumerate(e["frames"]):
            mesh = import_mesh(os.path.join(adir, rel), f"{ROOT}/Peds/{body}/f{k}", nanite=False, collision="none")
            if mesh:
                set_slots(mesh, mats)
        peds += 1
    log(f"{peds} pedestrian bodies ({time.time() - t0:.0f}s)")

    levels.open_clean_level(MAP)
    levels.build_lighting(LIGHT)
    for name, (mesh, kind) in meshes.items():
        a = levels.sm_actor(mesh, (0, 0, 0), label=name, folder="City/" + kind, collision=kind not in ("far", "det", "kit"))
        comp = a.get_editor_property("static_mesh_component")
        comp.set_mobility(unreal.ComponentMobility.STATIC)
        if kind in ("det", "kit"):
            # relief is too fine for distance fields; Lumen traces the shell behind it
            ue.try_set(comp, "affect_distance_field_lighting", False)

    rng = random.Random(29)
    # street furniture
    FURN = {2: "lamp_cobra", 3: "lamp_crook", 4: "hydrant", 5: "signal_mast", 6: "signal_ped", 7: "street_sign",
            8: "litter", 9: "mailbox", 10: "bus_shelter", 11: "subway", 12: "linknyc", 13: "newsstand", 14: "scaffold",
            15: "bench", 16: "awning", 17: "bike_rack", 19: "planter", 27: "cone", 28: "flag", 32: "meter"}
    groups = {}
    for x, y, z, rot, kind, p0, p1 in layout["furn"]:
        n = FURN.get(kind)
        if n == "awning":
            n = "awning_" + ["red", "green", "blue", "black"][(p0 + p1 + int(x)) % 4]
        if n in props:
            groups.setdefault(n, []).append(xf(x, y, z, 90.0 - math.degrees(rot)))
    for n, tr in groups.items():
        small = n in ("hydrant", "litter", "bike_rack", "meter", "cone", "bench", "planter", "mailbox")
        levels.scatter_actor(props[n], tr, "Furn_" + n, "Street/Furniture", cull_m=(0, 260) if small else (0, 900),
                             collision=not n.startswith("awning"))
    # flower beds
    beds = {}
    for x, y, z, col in layout["flowers"]:
        beds.setdefault(col, []).append(xf(x, y, z, rng.uniform(0, 360), rng.uniform(0.8, 1.25)))
    for col, tr in beds.items():
        levels.scatter_actor(props["flowers_" + col], tr, "Flowers_" + col, "Street/Flowers", collision=False,
                             cull_m=(0, 220), shadows=False)
    # trees, species by the census mix; a thin hidden trunk carries the collision so the crowns stay flyable
    mix = A["trees"]["census_species_mix"]
    cyl = ue.load("/Engine/BasicShapes/Cylinder")
    tgroups, trunks = {}, []
    for x, y, z, rot, p0, p1, p2 in layout["trees"]:
        opts = mix.get(str(p0)) or mix.get("0") or [{"model": next(iter(trees)), "weight": 1}]
        r, pick = rng.random() * sum(o["weight"] for o in opts), opts[-1]["model"]
        for o in opts:
            r -= o["weight"]
            if r <= 0:
                pick = o["model"]
                break
        if pick not in trees:
            pick = next(iter(trees))
        h = min(max(5.0 + p1 * 0.25, 5.5), 8.5 if p2 & 4 else 13.0)
        if p2 & 2:
            h *= 0.8
        s = h / trees[pick][1]
        tgroups.setdefault(pick, []).append(xf(x, y, z, math.degrees(-rot), s))
        t = xf(x, y, z + 1.6)
        t.scale3d = unreal.Vector(0.28, 0.28, 3.2)
        trunks.append(t)
    for n, tr in tgroups.items():
        levels.scatter_actor(trees[n][0], tr, "Trees_" + n, "Street/Trees", collision=False, cull_m=(0, 1200))
    levels.scatter_actor(cyl, trunks, "TreeTrunks", "Street/Trees", visible=False)
    # parked cars
    fleet = [("suv", 22), ("model3", 10), ("impala", 8), ("lincoln", 8), ("mercedes", 8), ("mini", 5), ("charger", 6),
             ("van", 6), ("cargovan", 5), ("taxi", 7), ("nypd", 2), ("boxtruck26", 3), ("stepvan", 2), ("uspsllv", 1),
             ("foodtruck", 1)]
    fleet = [(n, w) for n, w in fleet if n in vehicles]
    cars = {}
    for x, y, z, yaw in layout["parked"]:
        n = rng.choices([f[0] for f in fleet], [f[1] for f in fleet])[0]
        # the vehicle glTFs face +Z, which arrives as UE +Y
        cars.setdefault(n, []).append(xf(x, y, z, math.degrees(yaw) - 90.0))
    for n, tr in cars.items():
        levels.scatter_actor(vehicles[n], tr, "Parked_" + n, "Street/Parked", cull_m=(0, 800))

    # spawn: east sidewalk of Park Avenue just north of E 53rd, looking uptown; z = 0 is the asphalt.
    # The avenue median is 34 m west of the world origin (uptown u, east-perpendicular n, metres).
    yaw = math.degrees(math.atan2(AXIS[1], AXIS[0]))
    nx, ny = -AXIS[1], AXIS[0]
    su, sn = 6.0, -15.5
    levels.build_spawn({"spawn": (AXIS[0] * su + nx * sn, AXIS[1] * su + ny * sn, 1.0, yaw), "hard_floor_z_m": -12.0})
    if not ue.level_save():
        raise RuntimeError("saving " + MAP + " failed")
    ue.save_dirty()
    log(f"saved {MAP} in {(time.time() - t0) / 60:.1f} min, {len(ue.WARNINGS)} warnings")
    for w in ue.WARNINGS[:40]:
        ue.log("  - " + w.splitlines()[0])


try:
    build()
    print("FPV_VALDRADA OK")
except Exception:  # noqa: BLE001
    ue.log_exception("valdrada build")
    print("FPV_VALDRADA FAILED")
unreal.SystemLibrary.quit_editor()
