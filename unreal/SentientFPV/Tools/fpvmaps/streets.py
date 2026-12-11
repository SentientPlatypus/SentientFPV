"""Street detail for the real-city maps (data from Tools/mapgen/streetdetail.py -> Tools/data/<city>_street.json):
sidewalk slabs with curbs (Nanite tiles), street lights, mast-arm traffic signals, street-name blades, stop signs,
storefront signs with the real business names, crosswalks, hydrants, benches, bins, bus stop plates.

Text: one SDF glyph atlas per city (Tools/data/streets/<city>_glyphs.png) and one instanced glyph quad per character
(HISM, per-instance custom data = atlas cell + colour, masked material). Thousands of signs cost a handful of draw
calls per 1 km tile and nothing beyond the cull distance; no per-label textures, no TextRender components.
"""
import array
import json
import math
import os
import zlib

import unreal

from . import assets, materials, streetgeom, ue
from .materials import Graph, MEL

ROOT = assets.ROOT
GEN_TAG = "FpvGenerated"
STREET_TAG = "FpvStreetDetail"
VERSION = "st1"
MAT_VERSION = 1
FOLDER = f"{ROOT}/Generated/Street"

# cull distances (m): (start, end)
CULL = {"glyph": (160, 230), "panel": (420, 600), "blade": (380, 520), "lamp": (900, 1200), "signal": (700, 950),
        "small": (220, 320), "crosswalk": (1300, 1700), "pole": (500, 700), "bush": (500, 750)}

GLYPH_HLSL = r"""
float cols = max(Cols, 1.0);
float cell = floor(Cell + 0.5);
float2 cr = float2(fmod(cell, cols), floor(cell / cols));
return (cr + clamp(UV, 0.002, 0.998)) / cols;
"""


def street_file(cfg):
    base = os.path.splitext(cfg["data"])[0]
    return f"{base}_street.json"


def load(ctx, cfg):
    path = os.path.join(ctx.data_dir, street_file(cfg))
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as f:
        return json.load(f)


# ----------------------------------------------------------------------------- materials

def _custom(g, desc, code, out_type, inputs):
    c = g.node("MaterialExpressionCustom")
    c.set_editor_property("description", desc)
    c.set_editor_property("code", code)
    c.set_editor_property("output_type", out_type)
    cis = []
    for nm, _ in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", nm)
        cis.append(ci)
    c.set_editor_property("inputs", cis)
    for nm, src in inputs:
        g.link(src, c, nm)
    return c


def _master(path):
    folder, name = path.rsplit("/", 1)
    ue.ensure_dir(folder)
    mat = ue.load(path)
    if mat is not None and ue.version_ok(mat, MAT_VERSION):
        return mat, False
    if mat is None:
        mat = ue.asset_tools().create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    else:
        MEL.delete_all_material_expressions(mat)
    return mat, True


def _pic(g, index, vec3=False, default=(0.0, 0.0, 0.0)):
    cls = "MaterialExpressionPerInstanceCustomData3Vector" if vec3 else "MaterialExpressionPerInstanceCustomData"
    e = g.node(cls)
    ue.try_set(e, "data_index", index)
    d = g.vec3(*default) if vec3 else g.const(float(default[0]))
    g.link(d, e, ["DefaultValue", "Default Value"])
    return e


def build_panel_master():
    """Opaque sign panel: colour from per-instance custom data 0..2 (linear), emissive x Glow (lit box signs)."""
    path = f"{FOLDER}/M_FpvSignPanel"
    mat, fresh = _master(path)
    if not fresh:
        return mat
    materials._usage(mat)
    g = Graph(mat)
    col = _pic(g, 0, True, (0.2, 0.2, 0.2))
    g.out(col, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.mul(col, g.sp("Glow", 0.0, "Sign")), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    g.out(g.sp("Roughness", 0.45, "Sign"), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(0.0, unreal.MaterialProperty.MP_METALLIC)
    MEL.recompile_material(mat)
    ue.stamp(mat, MAT_VERSION)
    ue.save(mat)
    ue.log(f"material {path}: {g.n} nodes{'' if not g.failed else f', {g.failed} FAILED links'}")
    return mat


def build_glyph_master(atlas_tex):
    """Masked SDF glyph: custom data 0 = atlas cell, 1..3 = text colour (linear)."""
    path = f"{FOLDER}/M_FpvGlyph"
    mat, fresh = _master(path)
    if not fresh:
        return mat
    materials._usage(mat)
    bm = ue.enum("BlendMode", "BLEND_MASKED")
    if bm is not None:
        mat.set_editor_property("blend_mode", bm)
    ue.try_set(mat, "opacity_mask_clip_value", 0.5)
    g = Graph(mat)
    uv = g.node("MaterialExpressionTextureCoordinate")
    cell = _pic(g, 0, False, (0.0,))
    cols = g.sp("Cols", 32.0, "Atlas")
    c = _custom(g, "FpvGlyphUV", GLYPH_HLSL, unreal.CustomMaterialOutputType.CMOT_FLOAT2,
                [("UV", (uv, "")), ("Cell", (cell, "")), ("Cols", (cols, ""))])
    t = g.tex("Atlas", atlas_tex, "masks", uv=(c, ""), group="Atlas")
    col = _pic(g, 1, True, (0.95, 0.95, 0.95))
    g.out((t, "R"), unreal.MaterialProperty.MP_OPACITY_MASK)
    g.out(col, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.mul(col, g.sp("Glow", 0.0, "Sign")), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    g.out(0.5, unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.recompile_material(mat)
    ue.stamp(mat, MAT_VERSION)
    ue.save(mat)
    ue.log(f"material {path}: {g.n} nodes{'' if not g.failed else f', {g.failed} FAILED links'}")
    return mat


# ----------------------------------------------------------------------------- helpers

def _lin(c):
    return [max(float(v), 0.0) ** 2.2 for v in c]


def _xf(x, y, z, yaw=0.0, sx=1.0, sy=1.0, sz=1.0, pitch=0.0, roll=0.0):
    t = unreal.Transform()
    t.translation = unreal.Vector(x * 100.0, y * 100.0, z * 100.0)
    t.rotation = unreal.Rotator(roll=roll, pitch=pitch, yaw=yaw).quaternion()
    t.scale3d = unreal.Vector(sx, sy, sz)
    return t


def _hism(mesh, xfs, label, mat=None, cull=(0, 0), shadows=True, collision=False, custom=None, slot_materials=None):
    from .levels import scatter_actor
    if not xfs or mesh is None:
        return None
    a = scatter_actor(mesh, xfs, label, "Street", mat, collision=collision, cull_m=cull, shadows=shadows,
                      slot_materials=slot_materials)
    if a is None:
        return None
    ue.add_tags(a, STREET_TAG)
    comp = a.get_editor_property("instances")
    ue.try_set(comp, "evaluate_world_position_offset", False, quiet=True)
    if not shadows:
        ue.try_set(comp, "affect_distance_field_lighting", False, quiet=True)
        ue.try_set(comp, "affect_dynamic_indirect_lighting", False, quiet=True)
    if custom:
        nf = len(custom[0])
        if ue.try_call(comp, "set_num_custom_data_floats", nf, quiet=True) is None:
            ue.try_set(comp, "num_custom_data_floats", nf)
        setter = getattr(comp, "set_custom_data", None)
        for i, vals in enumerate(custom):
            if setter is not None:
                setter(i, [float(v) for v in vals], False)
            else:
                for j, v in enumerate(vals):
                    comp.set_custom_data_value(i, j, float(v), False)
        ue.try_call(comp, "mark_render_state_dirty", quiet=True)
    return a


def _mesh(ctx, key, material, collision=False):
    fn = streetgeom.MESHES[key]
    m = assets.generated_mesh(ctx.work, FOLDER, f"SM_FpvStreet_{key}", ctx.axis, fn,
                              f"{VERSION}_{key}_{ctx.axis.src}{ctx.axis.sign}", material, nanite_full=True)
    if m is not None and not collision:
        assets.no_collision(m)
        ue.save(m)
    return m


def _tile_key(x, y, size=1000.0):
    return (int(math.floor(x / size)), int(math.floor(y / size)))


# ----------------------------------------------------------------------------- sidewalks

def _sidewalk_meshes(ctx, name, data, material, tiles_key="sidewalk_tiles", bin_key="sidewalk_bin", kind="Sidewalk"):
    if not data.get(tiles_key):
        return []
    path = os.path.join(ctx.data_dir, data[bin_key])
    with open(path, "rb") as f:
        blob = f.read()
    out = []
    digest = assets.file_digest(path)
    for t in data[tiles_key]:
        raw = zlib.decompress(blob[t["off"]:t["off"] + t["len"]])
        nv, nt = t["nv"], t["nt"]
        V = array.array("i"); V.frombytes(raw[:nv * 12])
        N = array.array("b"); N.frombytes(raw[nv * 12:nv * 15])
        T = array.array("I"); T.frombytes(raw[nv * 15:nv * 15 + nt * 12])

        def build(V=V, N=N, T=T, nv=nv, nt=nt):
            verts = [(V[3 * i], V[3 * i + 1], V[3 * i + 2]) for i in range(nv)]
            norms = []
            for i in range(nv):
                x, y, z = N[3 * i] / 127.0, N[3 * i + 1] / 127.0, N[3 * i + 2] / 127.0
                l = math.sqrt(x * x + y * y + z * z) or 1.0
                norms.append((x / l, y / l, z / l))
            uvs = [(v[0] / 200.0, v[1] / 200.0) for v in verts]
            tris = [(T[3 * i], T[3 * i + 1], T[3 * i + 2]) for i in range(nt)]
            return verts, norms, uvs, tris
        kx, ky = t["k"]
        m = assets.generated_mesh(ctx.work, f"{ROOT}/Maps/{name}/{kind}", f"SM_{name}_{kind}_{kx}_{ky}", ctx.axis,
                                  build, f"{VERSION}sw{digest}_{ctx.axis.src}{ctx.axis.sign}", material, nanite_full=False)
        if m is not None:
            out.append((kx, ky, m))
    return out


# ----------------------------------------------------------------------------- main

def build(ctx, name, cfg, layout, data):
    from .levels import sm_actor
    night = bool(data.get("night"))
    tex = lambda k: ctx.textures.get(k)
    trip = ctx.masters["triplanar"]

    def kit(key, tid, tint, tile=200.0, metal=0.0, rough=1.0, dirt=0.1):
        t = tex(tid) or tex("concrete_wall_008") or tex("painted_concrete")
        if t is None:
            return None
        return materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_{key}", trip,
                                  {"Base_D": t["color"], "Base_N": t["normal"], "Base_ARM": t["masks"]},
                                  {"Tile": tile, "MossAmount": 0.0, "MetallicScale": metal, "DirtAmount": dirt,
                                   "RoughnessScale": rough}, {"Tint": tint})

    def glow(key, rgb, intensity):
        return materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_{key}", ctx.masters["gate"], {},
                                  {"Intensity": intensity, "PulseSpeed": 0.0}, {"Color": rgb})

    m_sidewalk = kit("sidewalk", "concrete_wall_008", (0.86, 0.85, 0.82), 240.0, dirt=0.15)
    m_metal = kit("polemetal", "rusty_metal_02", (0.42, 0.44, 0.45), 120.0, metal=0.7, rough=0.8, dirt=0.05)
    m_housing = kit("signalhousing", "rusty_painted_metal", (0.12, 0.12, 0.10), 80.0, rough=0.7, dirt=0.0)
    m_hydrant = kit("hydrant", "painted_concrete", (0.72, 0.70, 0.62), 60.0, metal=0.3, dirt=0.1)
    m_bench = kit("benchgreen", "painted_concrete", (0.16, 0.30, 0.20), 60.0, dirt=0.05)
    m_bin = kit("bingreen", "painted_concrete", (0.12, 0.22, 0.15), 60.0)
    m_paint = kit("crosswalkpaint", "painted_concrete", (0.96, 0.96, 0.93), 150.0, dirt=0.05)
    lamp_i = 14.0 if night else 1.5
    m_lamp = glow("streetlamp", (1.0, 0.80, 0.55), lamp_i)
    m_red = glow("signal_red", (1.0, 0.08, 0.03), 30.0 if night else 8.0)
    m_green = glow("signal_green", (0.1, 1.0, 0.55), 30.0 if night else 8.0)

    # sign panel + glyph masters / instances
    atlas_png = os.path.join(ctx.data_dir, data["atlas"]["png"])
    # the atlas name carries its digest, so a regenerated atlas is a new asset (import_texture keeps existing ones)
    atlas_tex = assets.import_texture(atlas_png, f"{ROOT}/Maps/{name}/Glyphs",
                                      f"T_{name}_Glyphs_{assets.file_digest(atlas_png)[:8]}", "masks")
    panel_m = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_SignPanel", build_panel_master(), {},
                                 {"Glow": 0.35 if night else 0.0}, {})
    glyph_m = materials.instance(f"{ROOT}/Maps/{name}/MI_{name}_Glyphs", build_glyph_master(atlas_tex),
                                 {"Atlas": atlas_tex} if atlas_tex else {},
                                 {"Glow": 1.6 if night else 0.0, "Cols": float(data["atlas"]["cols"])}, {})

    prims = {}
    from .realcity import primitives
    prims = primitives(ctx)
    n = {}

    # sidewalks (Nanite, collision)
    tiles = _sidewalk_meshes(ctx, name, data, m_sidewalk)
    for kx, ky, mesh in tiles:
        a = sm_actor(mesh, (0, 0, 0), (0, 0, 0), (1, 1, 1), f"Sidewalk_{kx}_{ky}", "Street/Sidewalks", m_sidewalk, True, True)
        if a is not None:
            ue.add_tags(a, STREET_TAG)
    n["sidewalk_tiles"] = len(tiles)

    # continuous elevated decks (asphalt top + concrete sides / soffit / parapets), road fill, bridge columns
    m_decktop = kit("decktop", "asphalt_02", (0.62, 0.62, 0.64), 600.0, dirt=0.1)
    m_bridge = kit("bridgeconcrete", "concrete_wall_008", (0.70, 0.69, 0.66), 300.0, dirt=0.15)
    m_fill = kit("asphaltfill", "asphalt_02", (0.62, 0.62, 0.64), 600.0, dirt=0.1)
    for tk, bk, kind, mat in (("deck_top_tiles", "deck_top_bin", "DeckTop", m_decktop),
                              ("deck_side_tiles", "deck_side_bin", "DeckSide", m_bridge),
                              ("road_fill_tiles", "road_fill_bin", "RoadFill", m_fill)):
        meshes = _sidewalk_meshes(ctx, name, data, mat, tk, bk, kind)
        for kx, ky, mesh in meshes:
            a = sm_actor(mesh, (0, 0, 0), (0, 0, 0), (1, 1, 1), f"{kind}_{kx}_{ky}", f"Street/{kind}", mat, True, True)
            if a is not None:
                ue.add_tags(a, STREET_TAG)
        n[kind] = len(meshes)
    pm = _mesh(ctx, "pier", m_bridge, collision=True)
    _hism(pm, [_xf(r[0], r[1], r[2], 0.0, 2 * r[4], 2 * r[4], max(r[3] - r[2], 0.5)) for r in data.get("piers", [])],
          "bridge_piers", m_bridge, (0, 0), shadows=True, collision=True)
    _hism(prims["Box"], [_xf(r[0], r[1], r[2], r[3], 2.2, r[4], 1.2) for r in data.get("pier_caps", [])],
          "bridge_pier_caps", m_bridge, (0, 0), shadows=True, collision=True)
    n["piers"] = len(data.get("piers", []))

    # real OSM hedges / shrubs
    m_hedge = kit("hedge", "leafy_grass", (0.30, 0.42, 0.22), 120.0, rough=0.9, dirt=0.0)
    bm = _mesh(ctx, "bush", m_hedge)
    _hism(bm, [_xf(r[0], r[1], r[2], r[3], r[4], r[5], r[6]) for r in data.get("bushes", [])], "osm_bushes", m_hedge,
          CULL["bush"], shadows=False)
    n["bushes"] = len(data.get("bushes", []))

    # street lights
    pole = _mesh(ctx, "lamp_pole", m_metal, collision=True)
    head = _mesh(ctx, "lamp_head", m_lamp)
    xfs = [_xf(r[0], r[1], r[2], r[3]) for r in data["lamps"]]
    _hism(pole, xfs, "street_lamp_poles", m_metal, CULL["lamp"], shadows=True, collision=True)
    _hism(head, xfs, "street_lamp_heads", m_lamp, CULL["lamp"], shadows=False)
    n["lamps"] = len(xfs)

    # traffic signals
    sp = _mesh(ctx, "signal_pole", m_metal, collision=True)
    sh = _mesh(ctx, "signal_head", m_housing)
    ln = _mesh(ctx, "lens", m_red)
    _hism(sp, [_xf(r[0], r[1], r[2], r[3]) for r in data["signals"]], "signal_poles", m_metal, CULL["signal"],
          shadows=True, collision=True)
    horiz = bool(data.get("signal_horizontal"))      # Japan: heads lie along the arm, red outermost

    def lens(r, off):
        if horiz:
            c, s_ = math.cos(math.radians(r[3])), math.sin(math.radians(r[3]))
            return _xf(r[0] + c * off, r[1] + s_ * off, r[2], r[3])
        return _xf(r[0], r[1], r[2] + off, r[3])
    _hism(sh, [_xf(r[0], r[1], r[2], r[3], pitch=90.0 if horiz else 0.0) for r in data["signal_heads"]], "signal_heads",
          m_housing, CULL["signal"], shadows=False)
    _hism(ln, [lens(r, 0.34) for r in data["lens_red"]], "signal_lens_red", m_red, CULL["signal"], shadows=False)
    _hism(ln, [lens(r, -0.34) for r in data["lens_green"]], "signal_lens_green", m_green, CULL["signal"], shadows=False)
    n["signals"] = len(data["signals"])

    # sign / bus stop poles
    spole = _mesh(ctx, "sign_pole", m_metal, collision=True)
    _hism(spole, [_xf(r[0], r[1], r[2], 0.0, 1.0, 1.0, r[4]) for r in data["poles"]], "sign_poles", m_metal,
          CULL["pole"], shadows=True)

    # panels (boxes / stop octagons), split per 1 km tile; custom data = linear colour
    plates = {1: _mesh(ctx, "octagon", None), 2: _mesh(ctx, "triangle", None)}
    groups = {}
    for r in data["panels"]:
        x, y, z, yaw, d, w, h = r[:7]
        is_oct = int(r[10]) if len(r) > 10 else 0       # 0 box, 1 stop octagon, 2 Japanese inverted triangle
        key = (_tile_key(x, y), is_oct)
        if is_oct:
            xf = _xf(x, y, z, yaw, d, h, h)
        else:
            xf = _xf(x, y, z, yaw, d, w, h)
        groups.setdefault(key, ([], []))
        groups[key][0].append(xf)
        groups[key][1].append(_lin(r[7:10]))
    for ((tx, ty), is_oct), (xfs, cd) in sorted(groups.items()):
        _hism(plates[is_oct] if is_oct else prims["Box"], xfs, f"sign_panels_{tx}_{ty}{'_stop%d' % is_oct if is_oct else ''}", panel_m,
              CULL["panel"], shadows=False, custom=cd)
    n["panels"] = len(data["panels"])

    # glyphs
    gq = _mesh(ctx, "glyph", glyph_m)
    at = data["atlas"]
    cells = at["cells"]
    adv = at["adv"]
    cpx, epx, penx, base = at["cell_px"], at["em_px"], at["pen_x"], at["base_y"]
    q_em = cpx / epx
    groups = {}
    count = 0
    for s in data["signs"]:
        font = s["font"]
        a_ = adv[font]
        text = s["t"]
        h = s["h"]
        W = sum(a_.get(ch, 0.0) for ch in text) * h
        col = _lin(s["c"])
        faces = [1, -1] if s["two"] else [1]
        px, py, pz = s["p"]
        for sg in faces:
            fx, fy = s["f"][0] * sg, s["f"][1] * sg
            tx_, ty_ = fy, -fx
            yaw = math.degrees(math.atan2(fy, fx))
            ax, ay = px + fx * s["d"], py + fy * s["d"]
            pen = -W / 2
            zb = pz - 0.35 * h - (cpx - base) / epx * h
            key = _tile_key(px, py)
            lst = groups.setdefault(key, ([], []))
            for ch in text:
                ci = cells.get(f"{font}:{ord(ch)}")
                if ci is not None:
                    left = pen - penx / epx * h
                    lst[0].append(_xf(ax + tx_ * left, ay + ty_ * left, zb, yaw, 1.0, q_em * h, q_em * h))
                    lst[1].append([ci] + col)
                    count += 1
                pen += a_.get(ch, 0.0) * h
    for (tx, ty), (xfs, cd) in sorted(groups.items()):
        _hism(gq, xfs, f"sign_glyphs_{tx}_{ty}", glyph_m, CULL["glyph"], shadows=False, custom=cd)
    n["glyphs"] = count

    # small furniture
    hyd = _mesh(ctx, "hydrant", m_hydrant, collision=True)
    _hism(hyd, [_xf(r[0], r[1], r[2], r[3]) for r in data["hydrants"]], "hydrants", m_hydrant, CULL["small"])
    bn = _mesh(ctx, "bench", m_bench, collision=True)
    _hism(bn, [_xf(r[0], r[1], r[2], r[3]) for r in data["benches"]], "benches", m_bench, CULL["small"])
    bi = _mesh(ctx, "bin", m_bin, collision=True)
    _hism(bi, [_xf(r[0], r[1], r[2], r[3]) for r in data["bins"]], "bins", m_bin, CULL["small"])
    cw = _mesh(ctx, "crosswalk", m_paint)
    L0 = streetgeom.CROSSWALK_LEN_CM / 100.0
    _hism(cw, [_xf(r[0], r[1], r[2], r[3], r[4] / L0, r[5], 1.0) for r in data["crosswalks"]], "crosswalks", m_paint,
          CULL["crosswalk"], shadows=False)
    n.update(hydrants=len(data["hydrants"]), benches=len(data["benches"]), bins=len(data["bins"]),
             crosswalks=len(data["crosswalks"]))
    ue.log(f"{name}: street detail {n}")
    return n
