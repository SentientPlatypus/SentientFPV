"""Master materials, built node by node with MaterialEditingLibrary.

Only basic, long-stable expression classes are used (Multiply/Add/Lerp/ComponentMask/...), and
every texture sampler uses shared wrap samplers so no material hits the 16-sampler limit.
"""
import unreal

from . import ue

MEL = unreal.MaterialEditingLibrary
VERSION = 7  # bump to force masters to be rebuilt on the next run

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


# ----------------------------------------------------------------------------- render upgrade helpers (v5)
# Procedural value noise, detail normals, roughness / AO breakup, Fresnel, subsurface, caustics and the
# planar-reflection input for water. All driven by scalar parameters so instances can tune them.

F1 = None
F3 = None

def _types():
    global F1, F3
    if F1 is None:
        F1 = ue.enum("CustomMaterialOutputType", "CMOT_FLOAT1")
        F3 = ue.enum("CustomMaterialOutputType", "CMOT_FLOAT3")


def _custom(g, desc, code, out_type, inputs):
    """inputs: list of (pin name, source). Returns the Custom node."""
    c = g.node("MaterialExpressionCustom")
    c.set_editor_property("description", desc)
    c.set_editor_property("code", code)
    c.set_editor_property("output_type", out_type)
    pins = []
    for nm, _ in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", nm)
        pins.append(ci)
    c.set_editor_property("inputs", pins)
    for nm, src in inputs:
        g.link(src, c, nm)
    return c


NOISE_HLSL = r"""
// 3 octaves of value noise in ~[0,1]
float3 p = Pos / max(Scale, 1.0);
float sum = 0.0, amp = 0.5, norm = 0.0;
[unroll] for (int o = 0; o < 3; ++o)
{
    float3 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float3 h = float3(127.1, 311.7, 74.7);
    float n000 = frac(sin(dot(i, h)) * 43758.5453);
    float n100 = frac(sin(dot(i + float3(1, 0, 0), h)) * 43758.5453);
    float n010 = frac(sin(dot(i + float3(0, 1, 0), h)) * 43758.5453);
    float n110 = frac(sin(dot(i + float3(1, 1, 0), h)) * 43758.5453);
    float n001 = frac(sin(dot(i + float3(0, 0, 1), h)) * 43758.5453);
    float n101 = frac(sin(dot(i + float3(1, 0, 1), h)) * 43758.5453);
    float n011 = frac(sin(dot(i + float3(0, 1, 1), h)) * 43758.5453);
    float n111 = frac(sin(dot(i + float3(1, 1, 1), h)) * 43758.5453);
    float nx00 = lerp(n000, n100, f.x), nx10 = lerp(n010, n110, f.x);
    float nx01 = lerp(n001, n101, f.x), nx11 = lerp(n011, n111, f.x);
    float n = lerp(lerp(nx00, nx10, f.y), lerp(nx01, nx11, f.y), f.z);
    sum += n * amp; norm += amp; amp *= 0.5;
    p = p * 2.03 + 17.1;
}
return sum / norm;
"""

DETAIL_HLSL = r"""
// tangent-space detail normal blended onto the base normal (reoriented-ish, cheap whiteout blend)
float3 b = normalize(Base);
float3 d = Detail;
return normalize(float3(b.xy * DetailStrength + d.xy * DetailAmount, b.z * max(d.z, 0.2)));
"""

CAUSTIC_HLSL = r"""
// dual-layer animated procedural caustic network (sine interference, sharpened ridges)
float2 p = WP.xy / max(Scale, 1.0);
float t = T * Speed;
float2 a = p + 0.35 * float2(sin(p.y * 1.7 + t * 0.9), cos(p.x * 1.3 - t * 0.7));
float c1 = sin(a.x * 3.1 + t) + sin(a.y * 2.7 - t * 0.8) + sin((a.x + a.y) * 2.2 + t * 0.6);
float2 q = float2(p.x * 0.8 - p.y * 0.6, p.x * 0.6 + p.y * 0.8) * 1.9 + float2(-t * 0.5, t * 0.35);
float c2 = sin(q.x * 2.9 - t * 1.1) + sin(q.y * 3.3 + t * 0.7) + sin((q.x - q.y) * 2.5 - t * 0.4);
float k1 = pow(saturate(1.0 - abs(c1) / 3.0), 6.0);
float k2 = pow(saturate(1.0 - abs(c2) / 3.0), 6.0);
return saturate(k1 * 0.65 + k2 * 0.55 + k1 * k2 * 1.5);
"""

PLANAR_HLSL = r"""
// screen-space sample of the mirrored reflection capture, perturbed by the wave normal
float2 uv = float2(ScreenUV.x, 1.0 - ScreenUV.y) + Nrm.xy * Distort;   // mirrored capture is upside down (camera up stays +Z)
float edge = saturate(min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y)) * 12.0);
float3 r = Texture2DSample(Refl, ReflSampler, saturate(uv)).rgb;
return float4(r, edge * Amount);
"""


def _noise(g, pos, scale_cm, name=None):
    src = pos
    if name:
        src = g.div(pos, g.sp(name, scale_cm, "Noise"))
        scale = 1.0
    else:
        scale = scale_cm
    _types()
    return _custom(g, "FpvNoise", NOISE_HLSL, F1, [("Pos", src), ("Scale", scale)])


def _fresnel(g, exponent=5.0, base=0.04):
    return g.node("MaterialExpressionFresnel", exponent=float(exponent), base_reflect_fraction=float(base))


def _screen_uv(g):
    return g.node("MaterialExpressionScreenPosition")


def _time(g):
    return g.node("MaterialExpressionTime")


def _detail_normal(g, base_n, detail_tex_node, amount_param, strength=1.0):
    _types()
    return _custom(g, "FpvDetailNormal", DETAIL_HLSL, F3, [
        ("Base", base_n), ("Detail", detail_tex_node),
        ("DetailAmount", amount_param), ("DetailStrength", strength)])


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

    # procedural noise breakup: macro (tens of metres) + meso patches kill visible tiling
    n_macro = _noise(g, wp, 6500.0)
    n_meso = _noise(g, wp, 1400.0)
    n_micro = _noise(g, wp, 220.0)
    brk = g.add(g.mul(g.sub(n_macro, 0.5), g.sp("NoiseMacro", 0.22, "Noise")),
                g.mul(g.sub(n_meso, 0.5), g.sp("NoiseMeso", 0.16, "Noise")))
    col = g.mul(col, g.add(1.0, brk))
    # subtle hue drift between warm / cool patches
    hue = g.lerp(g.vp("NoiseTintA", (1.04, 1.0, 0.93), "Noise"), g.vp("NoiseTintB", (0.95, 1.02, 0.97), "Noise"), n_meso)
    col = g.mul(col, g.lerp(g.vec3(1, 1, 1), hue, g.sp("NoiseHue", 0.6, "Noise")))

    nrm = g.lerp((a_n, "RGB"), (b_n, "RGB"), b_mask)
    nrm = g.lerp(nrm, (d_n, "RGB"), d_mask)
    nrm = g.lerp(nrm, c_n, c_mask)
    nrm = g.lerp(nrm, g.vec3(0, 0, 1), g.sp("NormalFlatten", 0.25, "Blend"))
    # detail normal: the base layer normal sampled ~4x finer, faded with distance-free strength parameter
    det_t = g.tex("A_N", tex["normal"], "normal", g.div(wpxy, g.div(g.sp("A_Tile", 400.0, "Tiling"), g.sp("DetailTiling", 4.0, "Noise"))))
    nrm = _detail_normal(g, nrm, det_t, g.sp("DetailNormal", 0.45, "Noise"))

    arm = g.lerp((a_arm, "RGB"), (b_arm, "RGB"), b_mask)
    arm = g.lerp(arm, (d_arm, "RGB"), d_mask)
    arm = g.lerp(arm, c_arm, c_mask)

    rough = g.sat(g.mul(g.mask(arm, g=True), g.sp("RoughnessScale", 1.0)))
    rough = g.sat(g.add(rough, g.mul(g.sub(n_micro, 0.5), g.sp("RoughnessNoise", 0.18, "Noise"))))
    ao = g.mask(arm, r=True)
    # crevice darkening from the meso noise valleys + micro normal cavities
    cav = g.sat(g.add(g.mul(n_meso, 0.7), g.mul(g.mask(nrm, b=True), 0.3)))
    ao = g.mul(ao, g.lerp(1.0, cav, g.sp("CreviceAO", 0.35, "Noise")))

    g.out(col, MP.MP_BASE_COLOR)
    g.out(nrm, MP.MP_NORMAL)
    g.out(ao, MP.MP_AMBIENT_OCCLUSION)
    g.out(rough, MP.MP_ROUGHNESS)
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

    # procedural noise breakup (macro staining + meso blotches), world space so adjacent boxes match
    n_macro = _noise(g, wp, 3200.0)
    n_meso = _noise(g, wp, 650.0)
    n_micro = _noise(g, wp, 90.0)
    brk = g.add(g.mul(g.sub(n_macro, 0.5), g.sp("NoiseMacro", 0.16, "Noise")),
                g.mul(g.sub(n_meso, 0.5), g.sp("NoiseMeso", 0.10, "Noise")))
    col = g.mul(col, g.add(1.0, brk))
    # detail normal: base normal sampled finer on the dominant projection (top uses XY, sides use the vertical planes)
    det_tile = g.div(tile, g.sp("DetailTiling", 3.5, "Noise"))
    det_top = g.tex("Base_N", tex["normal"], "normal", g.div(g.append(x, y), det_tile))
    det_side = g.tex("Base_N", tex["normal"], "normal", g.div(g.append(g.add(x, y), z), det_tile))
    det = g.lerp((det_side, "RGB"), (det_top, "RGB"), wz)
    nrm = _detail_normal(g, nrm, det, g.sp("DetailNormal", 0.35, "Noise"))

    rough = g.sat(g.mul(g.mask(arm, g=True), g.sp("RoughnessScale", 1.0)))
    # damp / dry and weathering breakup
    rough = g.sat(g.add(rough, g.add(g.mul(g.sub(n_meso, 0.5), g.sp("RoughnessNoise", 0.16, "Noise")),
                                    g.mul(g.sub(n_micro, 0.5), 0.06))))
    metal = g.mul(g.mask(arm, b=True), g.sp("MetallicScale", 1.0))
    fres = _fresnel(g, 5.0, 0.04)
    # Fresnel rim: grazing angles get a slightly glossier, brighter specular edge (glass / metal / wet stone)
    rough = g.sat(g.sub(rough, g.mul(fres, g.sp("FresnelGloss", 0.12, "Fresnel"))))
    ao = g.mask(arm, r=True)
    ao = g.mul(ao, g.lerp(1.0, g.sat(g.add(g.mul(n_meso, 0.6), 0.4)), g.sp("CreviceAO", 0.25, "Noise")))

    g.out(col, MP.MP_BASE_COLOR)
    g.out(nrm, MP.MP_NORMAL)
    g.out(ao, MP.MP_AMBIENT_OCCLUSION)
    g.out(rough, MP.MP_ROUGHNESS)
    g.out(metal, MP.MP_METALLIC)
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
    wp = g.world_pos()
    nz = _noise(g, wp, 180.0)
    col = g.mul(g.mul((d, "RGB"), g.vp("Tint", (1, 1, 1))), g.add(1.0, g.mul(g.sub(nz, 0.5), g.sp("NoiseMeso", 0.10, "Noise"))))
    rough = g.sat(g.add(g.sat(g.mul((arm, "G"), g.sp("RoughnessScale", 1.0))), g.mul(g.sub(nz, 0.5), g.sp("RoughnessNoise", 0.12, "Noise"))))
    fres = _fresnel(g, 4.0, 0.04)
    rough = g.sat(g.sub(rough, g.mul(fres, g.sp("FresnelGloss", 0.15, "Fresnel"))))
    g.out(col, MP.MP_BASE_COLOR)
    g.out((n, "RGB"), MP.MP_NORMAL)
    g.out((arm, "R"), MP.MP_AMBIENT_OCCLUSION)
    g.out(rough, MP.MP_ROUGHNESS)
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
    sm = ue.enum("MaterialShadingModel", "MSM_TWO_SIDED_FOLIAGE", "MSM_TwoSidedFoliage")
    if sm is not None:
        ue.try_set(mat, "shading_model", sm)
    _usage(mat, foliage=True)
    g = Graph(mat)
    d = g.tex("Base_D", tex["color"], "color")
    n = g.tex("Base_N", tex["normal"], "normal")
    arm = g.tex("Base_ARM", tex["masks"], "masks")
    alpha = g.tex("Alpha", tex["masks"], "masks")
    rnd = g.node("MaterialExpressionPerInstanceRandom")
    tint = g.lerp(g.vp("Tint", (1, 1, 1)), g.vp("TintB", (0.85, 0.9, 0.7)), rnd)
    bright = g.lerp(0.82, 1.12, rnd)
    base = g.mul(g.mul((d, "RGB"), tint), bright)
    g.out(base, MP.MP_BASE_COLOR)
    g.out((n, "RGB"), MP.MP_NORMAL)
    g.out((arm, "R"), MP.MP_AMBIENT_OCCLUSION)
    fres = _fresnel(g, 3.0, 0.04)
    rough = g.sat(g.mul((arm, "G"), g.sp("RoughnessScale", 1.0)))
    # backlit rim: grazing leaves get a slightly glossier edge
    g.out(g.sat(g.sub(rough, g.mul(fres, 0.2))), MP.MP_ROUGHNESS)
    g.out(0.0, MP.MP_METALLIC)
    g.out((alpha, "R"), MP.MP_OPACITY_MASK)
    # subsurface: warm yellow-green transmission, modulated by the leaf texture so veins read through
    sss = g.mul(g.mul(base, g.vp("SubsurfaceTint", (0.75, 1.0, 0.35), "Subsurface")), g.sp("SubsurfaceAmount", 0.9, "Subsurface"))
    g.out(sss, MP.MP_SUBSURFACE_COLOR)
    # opacity (transmission thickness) for two-sided foliage: thinner where the mask is leaf
    g.out(g.sp("Transmission", 0.6, "Subsurface"), MP.MP_OPACITY)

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
    # micro ripples: third, fine scrolling normal layer + procedural gust noise that roughens patches
    uv3 = g.div(wpxy, g.sp("WaveScale3", 230.0))
    p3 = g.node("MaterialExpressionPanner", speed_x=0.021, speed_y=-0.017)
    g.link(uv3, p3, "Coordinate")
    n3 = g.tex("WaterN", normal_tex, "normal", p3)
    nrm = _detail_normal(g, nrm, n3, g.sp("MicroRipple", 0.35, "Waves"))
    gust = _noise(g, wp, 2600.0)
    ripple = _noise(g, wp, 380.0)

    fres = _fresnel(g, 5.0, 0.02)
    water_col = g.vp("WaterColor", (0.015, 0.045, 0.05))
    # Fresnel: grazing views pick up a lighter sky-tinted sheen in the base colour
    col = g.lerp(water_col, g.mul(water_col, g.vp("GrazeTint", (2.2, 2.4, 2.6), "Fresnel")),
                 g.mul(fres, g.sp("GrazeAmount", 0.6, "Fresnel")))
    col = g.mul(col, g.add(1.0, g.mul(g.sub(gust, 0.5), 0.25)))

    # animated dual-layer caustics, faded at grazing angles (they live on the bed seen from above)
    _types()
    caus = _custom(g, "FpvCaustics", CAUSTIC_HLSL, F1, [
        ("WP", wp), ("T", _time(g)), ("Scale", g.sp("CausticScale", 260.0, "Caustics")),
        ("Speed", g.sp("CausticSpeed", 0.6, "Caustics"))])
    caus_w = g.mul(g.mul(caus, g.sub(1.0, g.mul(fres, 0.8))), g.sp("CausticAmount", 0.35, "Caustics"))
    caus_col = g.mul(g.vp("CausticTint", (0.55, 0.85, 0.8), "Caustics"), caus_w)

    # planar reflection (runtime mirrored SceneCapture2D render target; PlanarAmount 0 = off)
    refl_p = g.node("MaterialExpressionTextureObjectParameter", parameter_name=unreal.Name("PlanarRefl"),
                    group=unreal.Name("Planar"))
    white = unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture")
    if white is not None:
        ue.try_set(refl_p, "texture", white, quiet=True)
    f4 = ue.enum("CustomMaterialOutputType", "CMOT_FLOAT4")
    planar = _custom(g, "FpvPlanarReflection", PLANAR_HLSL, f4, [
        ("Refl", refl_p), ("ScreenUV", _screen_uv(g)), ("Nrm", nrm),
        ("Distort", g.sp("PlanarDistort", 0.035, "Planar")), ("Amount", g.sp("PlanarAmount", 0.0, "Planar"))])
    refl_rgb = g.mask(planar, r=True, g=True, b=True)
    refl_w = g.mul(g.mask(planar, a=True), g.add(0.35, g.mul(fres, 0.65)))
    col = g.lerp(col, g.mul(refl_rgb, g.vp("PlanarTint", (0.9, 0.97, 1.0), "Planar")), refl_w)

    rough = g.sat(g.add(g.sp("Roughness", 0.03), g.mul(g.sub(ripple, 0.5), g.sp("RoughnessNoise", 0.05, "Waves"))))
    g.out(col, MP.MP_BASE_COLOR)
    g.out(caus_col, MP.MP_EMISSIVE_COLOR)
    g.out(nrm, MP.MP_NORMAL)
    g.out(rough, MP.MP_ROUGHNESS)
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
