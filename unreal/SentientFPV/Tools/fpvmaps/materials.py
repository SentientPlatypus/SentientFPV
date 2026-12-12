"""Master materials, built node by node with MaterialEditingLibrary.

Only basic, long-stable expression classes are used (Multiply/Add/Lerp/ComponentMask/...), and
every texture sampler uses shared wrap samplers so no material hits the 16-sampler limit.
"""
import unreal

from . import ue

MEL = unreal.MaterialEditingLibrary
VERSION = 4  # bump to force masters to be rebuilt on the next run

MP = unreal.MaterialProperty


class Graph:
    def __init__(self, mat):
        self.m = mat
        self.n = 0
        self.consts = {}
        self.params = {}
        self.failed = 0

    # -- node creation
    def node(self, cls_name, **props):
        cls = getattr(unreal, cls_name)
        col, row = divmod(self.n, 24)
        e = MEL.create_material_expression(self.m, cls, -400 - 260 * col, -900 + 90 * row)
        self.n += 1
        for k, v in props.items():
            ue.try_set(e, k, v)
        return e

    def ref(self, x):
        if isinstance(x, tuple):
            return x
        if isinstance(x, (int, float)):
            return (self.const(float(x)), "")
        return (x, "")

    def link(self, src, dst, dst_inputs):
        e, out = self.ref(src)
        names = dst_inputs if isinstance(dst_inputs, (list, tuple)) else [dst_inputs]
        for nm in names:
            try:
                if MEL.connect_material_expressions(e, out, dst, nm):
                    return True
            except Exception:
                pass
        self.failed += 1
        ue.warn(f"{self.m.get_name()}: could not connect {type(e).__name__}.{out or '<0>'} -> "
                f"{type(dst).__name__}.{names}")
        return False

    def out(self, src, prop):
        e, o = self.ref(src)
        try:
            ok = MEL.connect_material_property(e, o, prop)
        except Exception:
            ok = False
        if not ok:
            self.failed += 1
            ue.warn(f"{self.m.get_name()}: could not connect {type(e).__name__} -> {prop}")

    # -- leaves
    def const(self, v):
        if v not in self.consts:
            self.consts[v] = self.node("MaterialExpressionConstant", r=float(v))
        return self.consts[v]

    def vec3(self, r, g, b):
        return self.node("MaterialExpressionConstant3Vector", constant=ue.color(r, g, b))

    def sp(self, name, default, group="Params"):
        if name not in self.params:
            self.params[name] = self.node("MaterialExpressionScalarParameter", parameter_name=unreal.Name(name),
                                          default_value=float(default), group=unreal.Name(group))
        return self.params[name]

    def vp(self, name, rgb, group="Params"):
        if name not in self.params:
            self.params[name] = self.node("MaterialExpressionVectorParameter", parameter_name=unreal.Name(name),
                                          default_value=ue.color(*rgb), group=unreal.Name(group))
        return self.params[name]

    def tex(self, name, texture, kind, uv=None, group="Textures"):
        """kind: color | normal | masks. Returns the sample node (outputs RGB, R, G, B, A)."""
        st = {"color": ue.enum("MaterialSamplerType", "SAMPLERTYPE_COLOR"),
              "normal": ue.enum("MaterialSamplerType", "SAMPLERTYPE_NORMAL"),
              "masks": ue.enum("MaterialSamplerType", "SAMPLERTYPE_MASKS", "SAMPLERTYPE_LINEAR_COLOR")}[kind]
        e = self.node("MaterialExpressionTextureSampleParameter2D", parameter_name=unreal.Name(name),
                      group=unreal.Name(group))
        ue.try_set(e, "texture", texture)
        ue.try_set(e, "sampler_type", st)
        src = ue.enum("SamplerSourceMode", "SSM_WRAP_WORLD_GROUP_SETTINGS")
        if src is not None:
            ue.try_set(e, "sampler_source", src)
        if uv is not None:
            self.link(uv, e, ["UVs", "Coordinates"])
        return e

    # -- math
    def bin(self, cls, a, b):
        e = self.node(cls)
        self.link(a, e, "A")
        self.link(b, e, "B")
        return e

    def mul(self, a, b):
        return self.bin("MaterialExpressionMultiply", a, b)

    def add(self, a, b):
        return self.bin("MaterialExpressionAdd", a, b)

    def sub(self, a, b):
        return self.bin("MaterialExpressionSubtract", a, b)

    def div(self, a, b):
        return self.bin("MaterialExpressionDivide", a, b)

    def append(self, a, b):
        return self.bin("MaterialExpressionAppendVector", a, b)

    def lerp(self, a, b, alpha):
        e = self.node("MaterialExpressionLinearInterpolate")
        self.link(a, e, "A")
        self.link(b, e, "B")
        self.link(alpha, e, "Alpha")
        return e

    def unary(self, cls, x, **props):
        e = self.node(cls, **props)
        self.link(x, e, ["", "Input"])
        return e

    def sat(self, x):
        return self.unary("MaterialExpressionSaturate", x)

    def abs(self, x):
        return self.unary("MaterialExpressionAbs", x)

    def sine(self, x):
        # Sine node computes sin(2*pi*x / Period); Period = 2*pi makes it a plain sin(x).
        return self.unary("MaterialExpressionSine", x, period=6.283185)

    def mask(self, x, r=False, g=False, b=False, a=False):
        return self.unary("MaterialExpressionComponentMask", x, r=r, g=g, b=b, a=a)

    def ramp(self, lo, hi, v):
        """saturate((v - lo) / (hi - lo)) -- a linear smoothstep."""
        return self.sat(self.div(self.sub(v, lo), self.sub(hi, lo)))

    def world_pos(self):
        return self.node("MaterialExpressionWorldPosition")

    def vertex_normal(self):
        return self.node("MaterialExpressionVertexNormalWS")


# ----------------------------------------------------------------------------- material asset helpers

def _get_or_create_material(path):
    folder, name = path.rsplit("/", 1)
    ue.ensure_dir(folder)
    mat = ue.load(path)
    if mat is not None and ue.version_ok(mat, VERSION):
        return mat, False
    if mat is None:
        mat = ue.asset_tools().create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    else:
        try:
            MEL.delete_all_material_expressions(mat)
        except Exception as e:
            ue.warn(f"clearing {path} failed ({e}); rebuilding in place")
    return mat, True


def _finish(mat, g, path):
    try:
        MEL.layout_material_expressions(mat)
    except Exception:
        pass
    MEL.recompile_material(mat)
    ue.stamp(mat, VERSION)
    ue.save(mat)
    ue.log(f"material {path}: {g.n} nodes{'' if not g.failed else f', {g.failed} FAILED links'}")


def _usage(mat, foliage=False):
    ue.try_set(mat, "used_with_instanced_static_meshes", True, quiet=True)
    ue.try_set(mat, "used_with_nanite", True, quiet=True)
    if foliage:
        ue.try_set(mat, "used_with_static_lighting", False, quiet=True)


def _tile_uv(g, wpxy, tile_param, default_cm):
    return g.div(wpxy, g.sp(tile_param, default_cm, "Tiling"))


def _sample_set(g, prefix, tex, uv):
    d = g.tex(prefix + "_D", tex["color"], "color", uv)
    n = g.tex(prefix + "_N", tex["normal"], "normal", uv)
    arm = g.tex(prefix + "_ARM", tex["masks"], "masks", uv)
    return d, n, arm


def build_terrain(path, tex, vc=False):
    """4-layer world-projected terrain: A base, B patches (noise), C rock on slopes (biplanar), D high/flat
    (snow / plateau tops). Strata banding on rock for sandstone canyons.
    vc=True (real-city maps): masks come from vertex colours instead of noise/height, white = layer A:
    1-R -> B (grass / parks), 1-G -> D (sand / beach), 1-B -> B tinted by DryTint (dry chaparral)."""
    mat, fresh = _get_or_create_material(path)
    if not fresh:
        return mat
    ue.try_set(mat, "two_sided", True)
    _usage(mat)
    g = Graph(mat)
    wp = g.world_pos()
    wpxy = g.mask(wp, r=True, g=True)
    wz = g.mask(wp, b=True)
    vn = g.vertex_normal()
    nz = g.mask(vn, b=True)
    steep = g.sub(1.0, nz)

    a_d, a_n, a_arm = _sample_set(g, "A", tex, _tile_uv(g, wpxy, "A_Tile", 400.0))
    b_d, b_n, b_arm = _sample_set(g, "B", tex, _tile_uv(g, wpxy, "B_Tile", 500.0))
    d_d, d_n, d_arm = _sample_set(g, "D", tex, _tile_uv(g, wpxy, "D_Tile", 600.0))
    # rock: two side projections, blended by which way the slope faces
    c_tile = g.sp("C_Tile", 1200.0, "Tiling")
    uv_xz = g.div(g.append(g.mask(wp, r=True), wz), c_tile)
    uv_yz = g.div(g.append(g.mask(wp, g=True), wz), c_tile)
    c1d, c1n, c1arm = _sample_set(g, "C", tex, uv_xz)
    c2d = g.tex("C_D", tex["color"], "color", uv_yz)
    c2n = g.tex("C_N", tex["normal"], "normal", uv_yz)
    c2arm = g.tex("C_ARM", tex["masks"], "masks", uv_yz)
    ax = g.abs(g.mask(vn, r=True))
    ay = g.abs(g.mask(vn, g=True))
    w_yz = g.sat(g.add(g.mul(g.sub(ax, ay), 3.0), 0.5))
    c_d = g.lerp((c1d, "RGB"), (c2d, "RGB"), w_yz)
    c_n = g.lerp((c1n, "RGB"), (c2n, "RGB"), w_yz)
    c_arm = g.lerp((c1arm, "RGB"), (c2arm, "RGB"), w_yz)

    # macro noise (large-scale sample of layer A) drives patch breakup and brightness variation
    macro_t = g.tex("A_D", tex["color"], "color", g.div(wpxy, g.sp("MacroScale", 9000.0, "Blend")))
    macro = g.mask((macro_t, "RGB"), g=True)
    macro = g.sat(g.mul(g.sub(macro, g.sp("MacroMid", 0.35, "Blend")), g.sp("MacroContrast", 3.0, "Blend")))
    b_noise_t = g.tex("B_D", tex["color"], "color", g.div(wpxy, g.sp("BNoiseScale", 4000.0, "Blend")))
    b_noise = g.add(g.mask((b_noise_t, "RGB"), r=True), g.mul(g.sub(macro, 0.5), 0.4))
    dry = None
    if vc:
        vcol = g.node("MaterialExpressionVertexColor")
        grass = g.sub(1.0, g.mask(vcol, r=True))
        sand = g.sub(1.0, g.mask(vcol, g=True))
        dry = g.sub(1.0, g.mask(vcol, b=True))
        # a little noise on the edges so park / beach outlines are not 11 m stair steps
        edge = g.mul(g.sub(g.mask((b_noise_t, "RGB"), r=True), 0.5), g.sp("EdgeNoise", 0.5, "Blend"))
        b_mask = g.mul(g.sat(g.add(g.add(grass, dry), edge)), g.sp("B_Amount", 1.0, "Blend"))
        d_mask = g.sat(g.add(sand, edge))
    else:
        b_mask = g.mul(g.ramp(g.sp("B_Low", 0.35, "Blend"), g.sp("B_High", 0.55, "Blend"), b_noise), g.sp("B_Amount", 1.0, "Blend"))
        d_mask = g.mul(g.ramp(g.sp("D_HeightStart", 1.0e7, "Blend"),
                              g.add(g.sp("D_HeightStart", 1.0e7, "Blend"), g.sp("D_HeightBlend", 3000.0, "Blend")),
                              g.add(wz, g.mul(g.sub(macro, 0.5), g.sp("D_HeightNoise", 4000.0, "Blend")))),
                       g.sub(1.0, g.ramp(g.sp("D_SlopeMax", 0.35, "Blend"), g.add(g.sp("D_SlopeMax", 0.35, "Blend"), 0.12), steep)))
    rock_noise = g.mul(g.sub(macro, 0.5), g.sp("C_SlopeNoise", 0.12, "Blend"))
    c_mask = g.ramp(g.sp("C_SlopeStart", 0.22, "Blend"), g.sp("C_SlopeEnd", 0.34, "Blend"), g.add(steep, rock_noise))

    # strata bands on rock (sandstone)
    strata = g.add(g.mul(g.sine(g.add(g.mul(wz, g.sp("StrataFreq", 0.004, "Strata")), g.mul(macro, 2.0))), 0.5), 0.5)
    strata_tint = g.lerp(g.vec3(1, 1, 1), g.vp("StrataTint", (1.0, 0.75, 0.6), "Strata"), g.mul(strata, g.sp("StrataStrength", 0.0, "Strata")))

    col_a = g.mul((a_d, "RGB"), g.vp("A_Tint", (1, 1, 1)))
    col_b = g.mul((b_d, "RGB"), g.vp("B_Tint", (1, 1, 1)))
    if dry is not None:
        col_b = g.mul(col_b, g.lerp(g.vec3(1, 1, 1), g.vp("DryTint", (1.25, 0.95, 0.6)), g.sat(g.mul(dry, 1.5))))
    col_c = g.mul(g.mul(c_d, g.vp("C_Tint", (1, 1, 1))), strata_tint)
    col_d = g.mul((d_d, "RGB"), g.vp("D_Tint", (1, 1, 1)))
    col = g.lerp(col_a, col_b, b_mask)
    col = g.lerp(col, col_d, d_mask)
    col = g.lerp(col, col_c, c_mask)
    col = g.mul(col, g.lerp(g.sub(1.0, g.sp("MacroStrength", 0.15, "Blend")), g.add(1.0, g.sp("MacroStrength", 0.15, "Blend")), macro))

    nrm = g.lerp((a_n, "RGB"), (b_n, "RGB"), b_mask)
    nrm = g.lerp(nrm, (d_n, "RGB"), d_mask)
    nrm = g.lerp(nrm, c_n, c_mask)
    nrm = g.lerp(nrm, g.vec3(0, 0, 1), g.sp("NormalFlatten", 0.25, "Blend"))

    arm = g.lerp((a_arm, "RGB"), (b_arm, "RGB"), b_mask)
    arm = g.lerp(arm, (d_arm, "RGB"), d_mask)
    arm = g.lerp(arm, c_arm, c_mask)

    g.out(col, MP.MP_BASE_COLOR)
    g.out(nrm, MP.MP_NORMAL)
    g.out(g.mask(arm, r=True), MP.MP_AMBIENT_OCCLUSION)
    g.out(g.sat(g.mul(g.mask(arm, g=True), g.sp("RoughnessScale", 1.0))), MP.MP_ROUGHNESS)
    g.out(0.0, MP.MP_METALLIC)
    _finish(mat, g, path)
    return mat


def build_triplanar(path, tex):
    """World-space box mapping (no UVs needed, scale-independent) with a moss/grime overlay on top faces."""
    mat, fresh = _get_or_create_material(path)
    if not fresh:
        return mat
    _usage(mat)
    g = Graph(mat)
    wp = g.world_pos()
    tile = g.sp("Tile", 300.0, "Tiling")
    x = g.mask(wp, r=True)
    y = g.mask(wp, g=True)
    z = g.mask(wp, b=True)
    uv_xy = g.div(g.append(x, y), tile)
    uv_xz = g.div(g.append(x, z), tile)
    uv_yz = g.div(g.append(y, z), tile)
    vn = g.vertex_normal()
    wx = g.abs(g.mask(vn, r=True))
    wy = g.abs(g.mask(vn, g=True))
    wz = g.abs(g.mask(vn, b=True))
    # sharpen: w^4
    wx = g.mul(g.mul(wx, wx), g.mul(wx, wx))
    wy = g.mul(g.mul(wy, wy), g.mul(wy, wy))
    wz = g.mul(g.mul(wz, wz), g.mul(wz, wz))
    tot = g.add(g.add(wx, wy), g.add(wz, 0.0001))
    wx = g.div(wx, tot)
    wy = g.div(wy, tot)
    wz = g.div(wz, tot)

    def tri(param, kind, t):
        sxy = g.tex(param, t, kind, uv_xy)
        sxz = g.tex(param, t, kind, uv_xz)
        syz = g.tex(param, t, kind, uv_yz)
        return g.add(g.add(g.mul((syz, "RGB"), wx), g.mul((sxz, "RGB"), wy)), g.mul((sxy, "RGB"), wz))

    col = g.mul(tri("Base_D", "color", tex["color"]), g.vp("Tint", (1, 1, 1)))
    nrm = tri("Base_N", "normal", tex["normal"])
    arm = tri("Base_ARM", "masks", tex["masks"])

    # moss / grime on upward faces, broken up by a large-scale sample
    moss_uv = g.div(g.append(x, y), g.sp("MossTile", 250.0, "Moss"))
    m_d = g.tex("Moss_D", tex["color"], "color", moss_uv)
    m_n = g.tex("Moss_N", tex["normal"], "normal", moss_uv)
    m_arm = g.tex("Moss_ARM", tex["masks"], "masks", moss_uv)
    br = g.tex("Moss_D", tex["color"], "color", g.div(g.append(x, y), 2500.0))
    up = g.mask(vn, b=True)
    m_mask = g.mul(g.ramp(0.55, 0.85, g.add(up, g.mul(g.sub(g.mask((br, "RGB"), g=True), 0.4), 1.2))),
                   g.sp("MossAmount", 0.0, "Moss"))
    # rust streaks / dirt toward the ground
    dirt = g.mul(g.ramp(g.sp("DirtHeight", 300.0, "Moss"), 0.0, z), g.sp("DirtAmount", 0.0, "Moss"))
    col = g.mul(col, g.sub(1.0, g.mul(dirt, 0.45)))
    col = g.lerp(col, (m_d, "RGB"), m_mask)
    nrm = g.lerp(g.lerp(nrm, (m_n, "RGB"), m_mask), g.vec3(0, 0, 1), 0.2)
    arm = g.lerp(arm, (m_arm, "RGB"), m_mask)
    g.out(col, MP.MP_BASE_COLOR)
    g.out(nrm, MP.MP_NORMAL)
    g.out(g.mask(arm, r=True), MP.MP_AMBIENT_OCCLUSION)
    g.out(g.sat(g.mul(g.mask(arm, g=True), g.sp("RoughnessScale", 1.0))), MP.MP_ROUGHNESS)
    g.out(g.mul(g.mask(arm, b=True), g.sp("MetallicScale", 1.0)), MP.MP_METALLIC)
    _finish(mat, g, path)
    return mat


def build_prop(path, tex):
    mat, fresh = _get_or_create_material(path)
    if not fresh:
        return mat
    _usage(mat)
    g = Graph(mat)
    d = g.tex("Base_D", tex["color"], "color")
    n = g.tex("Base_N", tex["normal"], "normal")
    arm = g.tex("Base_ARM", tex["masks"], "masks")
    g.out(g.mul((d, "RGB"), g.vp("Tint", (1, 1, 1))), MP.MP_BASE_COLOR)
    g.out((n, "RGB"), MP.MP_NORMAL)
    g.out((arm, "R"), MP.MP_AMBIENT_OCCLUSION)
    g.out(g.sat(g.mul((arm, "G"), g.sp("RoughnessScale", 1.0))), MP.MP_ROUGHNESS)
    g.out(g.mul((arm, "B"), g.sp("MetallicScale", 1.0)), MP.MP_METALLIC)
    _finish(mat, g, path)
    return mat


def build_foliage(path, tex):
    """Masked, two-sided, per-instance tint variation and a cheap procedural wind sway."""
    mat, fresh = _get_or_create_material(path)
    if not fresh:
        return mat
    ue.try_set(mat, "blend_mode", unreal.BlendMode.BLEND_MASKED)
    ue.try_set(mat, "two_sided", True)
    ue.try_set(mat, "opacity_mask_clip_value", 0.4)
    ue.try_set(mat, "max_world_position_offset_displacement", 60.0, quiet=True)
    _usage(mat, foliage=True)
    g = Graph(mat)
    d = g.tex("Base_D", tex["color"], "color")
    n = g.tex("Base_N", tex["normal"], "normal")
    arm = g.tex("Base_ARM", tex["masks"], "masks")
    alpha = g.tex("Alpha", tex["masks"], "masks")
    rnd = g.node("MaterialExpressionPerInstanceRandom")
    tint = g.lerp(g.vp("Tint", (1, 1, 1)), g.vp("TintB", (0.85, 0.9, 0.7)), rnd)
    bright = g.lerp(0.82, 1.12, rnd)
    g.out(g.mul(g.mul((d, "RGB"), tint), bright), MP.MP_BASE_COLOR)
    g.out((n, "RGB"), MP.MP_NORMAL)
    g.out((arm, "R"), MP.MP_AMBIENT_OCCLUSION)
    g.out(g.sat(g.mul((arm, "G"), g.sp("RoughnessScale", 1.0))), MP.MP_ROUGHNESS)
    g.out(0.0, MP.MP_METALLIC)
    g.out((alpha, "R"), MP.MP_OPACITY_MASK)

    # wind: sway grows with height above the instance origin, phase varies across the world
    wp = g.world_pos()
    obj = g.node("MaterialExpressionObjectPositionWS")
    local_z = g.mask(g.sub(wp, obj), b=True)
    weight = g.sat(g.div(local_z, g.sp("WindHeight", 800.0, "Wind")))
    weight = g.mul(weight, weight)
    t = g.node("MaterialExpressionTime")
    phase = g.add(g.add(g.mul(g.mask(wp, r=True), 0.0031), g.mul(g.mask(wp, g=True), 0.0023)),
                  g.mul(t, g.sp("WindSpeed", 1.3, "Wind")))
    sway = g.add(g.sine(phase), g.mul(g.sine(g.mul(phase, 2.7)), 0.35))
    amp = g.mul(g.mul(sway, weight), g.sp("WindAmount", 12.0, "Wind"))
    wpo = g.append(g.append(amp, g.mul(amp, 0.6)), 0.0)
    g.out(wpo, MP.MP_WORLD_POSITION_OFFSET)
    _finish(mat, g, path)
    return mat


def build_water(path, normal_tex):
    mat, fresh = _get_or_create_material(path)
    if not fresh:
        return mat
    _usage(mat)
    g = Graph(mat)
    wp = g.world_pos()
    wpxy = g.mask(wp, r=True, g=True)
    uv1 = g.div(wpxy, g.sp("WaveScale", 1800.0))
    uv2 = g.div(wpxy, g.sp("WaveScale2", 700.0))
    p1 = g.node("MaterialExpressionPanner", speed_x=0.012, speed_y=0.006)
    g.link(uv1, p1, "Coordinate")
    p2 = g.node("MaterialExpressionPanner", speed_x=-0.009, speed_y=0.014)
    g.link(uv2, p2, "Coordinate")
    n1 = g.tex("WaterN", normal_tex, "normal", p1)
    n2 = g.tex("WaterN", normal_tex, "normal", p2)
    nrm = g.lerp(g.add((n1, "RGB"), (n2, "RGB")), g.vec3(0, 0, 1), g.sp("Calm", 0.55))
    # slightly lighter toward glancing angles is handled by the reflections; keep the body dark
    g.out(g.vp("WaterColor", (0.015, 0.045, 0.05)), MP.MP_BASE_COLOR)
    g.out(nrm, MP.MP_NORMAL)
    g.out(g.sp("Roughness", 0.03), MP.MP_ROUGHNESS)
    g.out(1.0, MP.MP_SPECULAR)
    g.out(0.0, MP.MP_METALLIC)
    _finish(mat, g, path)
    return mat


def build_gate(path):
    mat, fresh = _get_or_create_material(path)
    if not fresh:
        return mat
    _usage(mat)
    g = Graph(mat)
    t = g.node("MaterialExpressionTime")
    pulse = g.add(0.8, g.mul(g.sine(g.mul(t, g.sp("PulseSpeed", 3.0))), 0.2))
    emis = g.mul(g.mul(g.vp("Color", (0.0, 0.8, 1.0)), g.sp("Intensity", 30.0)), pulse)
    g.out(g.vec3(0.02, 0.02, 0.02), MP.MP_BASE_COLOR)
    g.out(emis, MP.MP_EMISSIVE_COLOR)
    g.out(0.35, MP.MP_ROUGHNESS)
    _finish(mat, g, path)
    return mat


# ----------------------------------------------------------------------------- instances

def instance(path, parent, textures=None, scalars=None, vectors=None):
    folder, name = path.rsplit("/", 1)
    ue.ensure_dir(folder)
    mi = ue.load(path)
    if mi is None:
        mi = ue.asset_tools().create_asset(name, folder, unreal.MaterialInstanceConstant,
                                           unreal.MaterialInstanceConstantFactoryNew())
    MEL.set_material_instance_parent(mi, parent)
    for k, v in (textures or {}).items():
        if v is not None:
            MEL.set_material_instance_texture_parameter_value(mi, unreal.Name(k), v)
    for k, v in (scalars or {}).items():
        MEL.set_material_instance_scalar_parameter_value(mi, unreal.Name(k), float(v))
    for k, v in (vectors or {}).items():
        MEL.set_material_instance_vector_parameter_value(mi, unreal.Name(k), ue.color(*v))
    try:
        MEL.update_material_instance(mi)
    except Exception:
        pass
    ue.save(mi)
    return mi
