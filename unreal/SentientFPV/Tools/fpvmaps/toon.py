"""Anime post-process: real cel shading + coloured ink outlines, built node by node.

Creates /Game/Rendering/PP_FpvToon, a Post Process material at blendable location "Scene Color After DOF" (linear
HDR, before bloom and tonemapping) that UFpvDisplaySubsystem adds at runtime when Render Style = Anime.
Screen-space only, so it works the same on every map.

Per pixel, one Custom HLSL node:
  * cel shading: light = scene colour (exposure removed) / GBuffer diffuse albedo, snapped to 2-4 flat bands
    (default 2; ShadowThresh / LitThresh in absolute luminance units for the anime 9 lux sun), recomposed as
    albedo x band light (ShadowLevel x ShadowTint, slightly cool; LitTint); emissive / reflections the albedo cannot explain are kept; fades
    out with distance (CelFadeStart..CelFadeEnd cm) and skips the sky;
  * outlines: second difference of inverse depth (silhouettes, nearer side; 0 on planes) + world-normal creases
    (close range only), whole-pixel offsets, thin dark-neutral ink (LineColor, LineColorMix, LineDarkness),
    full strength to FadeEnd then a faint DistantLine floor so a far city is not busy;
  * soft path for natural terrain / rock (CustomStencil == SoftStencil, set at runtime): one wide lit -> cool shadow
    transition, no crease lines, silhouettes only;
  * aerial haze: HazeColor x HazeBright beyond HazeStart (exponential, HazeScale), capped at HazeMax;
  * NaN / Inf / invalid depth guards (anything bad falls back to the untouched scene colour).
Five SceneTexture nodes feed the Custom node so the renderer binds the input, depth, normals, diffuse colour and
custom stencil.
"""
import unreal

from . import ue
from .materials import Graph, MEL

PATH = "/Game/Rendering/PP_FpvToon"
VERSION = 6

HLSL = r"""
// FpvToon v4, blendable location "Scene Color After DOF": linear HDR, pre-exposed, before bloom / tonemapping.
// Real cel shading: light = scene colour / GBuffer diffuse albedo (exposure removed), snapped to flat bands
// (default 2: lit / cool shadow), recomposed as albedo x band light. Emissive / reflections the albedo cannot
// explain are kept on top. Every fetch is clamped by SceneTextureFetch; NaN / Inf / sky are rejected.
float3 sc = SceneTextureFetch(PPI_PostProcessInput0, float2(0.0, 0.0)).rgb;
if (!all(isfinite(sc))) sc = float3(0.0, 0.0, 0.0);
sc = max(sc, 0.0);
float dC = SceneTextureFetch(PPI_SceneDepth, float2(0.0, 0.0)).r;
if (!(dC > 0.0) || !isfinite(dC) || dC > SkyDepth) return sc;

float3 lw = float3(0.2126, 0.7152, 0.0722);
float3 dif = saturate(SceneTextureFetch(PPI_DiffuseColor, float2(0.0, 0.0)).rgb);
if (!all(isfinite(dif))) dif = float3(0.0, 0.0, 0.0);
float Ld = dot(dif, lw);
// Natural terrain / rock is tagged with CustomStencil = SoftStencil by the display subsystem (anime mode only):
// it gets one wide, smooth lit -> shadow transition and no crease lines, instead of hard bands over rugged normals.
float stn = SceneTextureFetch(PPI_CustomStencil, float2(0.0, 0.0)).r;
bool soft = isfinite(stn) && abs(stn - SoftStencil) < 0.5;
float invPre = View.OneOverPreExposure;
float light = dot(sc, lw) * invPre / max(Ld, 0.03);
float ll = log2(max(light * LightScale, 1e-4));
float s = max(Softness, 0.001);
float b1 = smoothstep(-s, s, ll - log2(max(ShadowThresh, 1e-3)));
float b2 = Bands > 2.5 ? smoothstep(-s, s, ll - log2(max(LitThresh, 1e-3))) : b1;
float b3 = Bands > 3.5 ? smoothstep(-s, s, ll - log2(max(LitThresh * 1.8, 1e-3))) : 0.0;
float3 Ls = ShadowLevel * ShadowTint;
float3 Ll = LitLevel * LitTint;
float3 Lm = lerp(Ls, Ll, 0.6);
float3 L = Bands > 2.5 ? lerp(lerp(Ls, Lm, b1), Ll, b2) : lerp(Ls, Ll, b1);
L = lerp(L, Ll * 1.15, b3);
if (soft)
{
    float bs = smoothstep(-TerrainSoft, TerrainSoft, ll - log2(max(ShadowThresh, 1e-3)));
    L = lerp(TerrainShadowLevel * TerrainShadowTint, Ll, bs);
}
float3 cel = dif * L * (LitThresh * 1.2) * CelBright;   // absolute units: lit band ~ real sunlit level
float3 extra = max(sc - dif * min(light, LitThresh * 1.5) / max(invPre, 1e-8), 0.0) * invPre;
float3 toon = cel + extra;
float lt = dot(toon, lw);
float chroma = max(toon.r, max(toon.g, toon.b)) - min(toon.r, min(toon.g, toon.b));
toon = max(lerp(float3(lt, lt, lt), toon, Saturation + Vibrance * (1.0 - saturate(chroma / max(lt * 2.0, 1e-3)))), 0.0);
toon /= max(invPre, 1e-8);
float celMix = (Ld > 0.004 ? 1.0 : 0.0) * (1.0 - smoothstep(CelFadeStart, CelFadeEnd, dC));
float3 outc = lerp(sc, toon, celMix);

// Outlines. Whole-pixel offsets (never < 1 px). Silhouettes from the second difference of INVERSE depth, which is
// exactly 0 on any plane (plain depth is not, which drew lines on roads / roofs at grazing angles).
float w = max(1.0, floor(LineWidth * clamp(3000.0 / dC, 0.75, 1.5) + 0.5));
float dL = SceneTextureFetch(PPI_SceneDepth, float2(-w, 0.0)).r;
float dR = SceneTextureFetch(PPI_SceneDepth, float2( w, 0.0)).r;
float dU = SceneTextureFetch(PPI_SceneDepth, float2(0.0, -w)).r;
float dD = SceneTextureFetch(PPI_SceneDepth, float2(0.0,  w)).r;
dL = isfinite(dL) ? max(dL, 1.0) : dC; dR = isfinite(dR) ? max(dR, 1.0) : dC;
dU = isfinite(dU) ? max(dU, 1.0) : dC; dD = isfinite(dD) ? max(dD, 1.0) : dC;
float dMin = max(min(min(dC, dL), min(min(dR, dU), dD)), 1.0);
float relD = dC * (abs(1.0 / dL + 1.0 / dR - 2.0 / dC) + abs(1.0 / dU + 1.0 / dD - 2.0 / dC));
float dth = soft ? DepthThresh * 3.0 : DepthThresh;
float edgeD = saturate((relD - dth) / max(dth, 1e-4)) * step(dC, dMin * 1.02);
float3 nL = SceneTextureFetch(PPI_WorldNormal, float2(-w, 0.0)).xyz;
float3 nR = SceneTextureFetch(PPI_WorldNormal, float2( w, 0.0)).xyz;
float3 nU = SceneTextureFetch(PPI_WorldNormal, float2(0.0, -w)).xyz;
float3 nD = SceneTextureFetch(PPI_WorldNormal, float2(0.0,  w)).xyz;
float nDiff = length(nL - nR) + length(nU - nD);
float edgeN = (isfinite(nDiff) && !soft) ? saturate((nDiff - NormalThresh) / 0.3) : 0.0;
// full lines up close, a faint DistantLine floor further out, nothing on the far skyline
float fadeD = max(1.0 - smoothstep(FadeStart, FadeEnd, dMin), DistantLine * (1.0 - smoothstep(FadeEnd, FadeEnd * 4.0, dMin)));
float fadeN = 1.0 - smoothstep(FadeStart * 0.2, FadeStart, dMin);
float edge = saturate(max(edgeD * fadeD, edgeN * fadeN * NormalWeight)) * OutlineStrength * LineDarkness;
// ink: dark neutral LineColor with a hint of the darkened surface colour (LineColorMix = 1 -> pure LineColor)
float3 ink = lerp(dif * InkDarken, LineColor, LineColorMix) * LitThresh / max(invPre, 1e-8);
float3 res = lerp(outc, ink, edge);
// anime-background aerial perspective: far terrain / buildings fade into a pale blue haze (HazeBright is set by the
// display subsystem to match the painted sky's horizon at the current exposure)
float hz = HazeMax * (1.0 - exp(-max(dC - HazeStart, 0.0) / max(HazeScale, 1.0)));
res = lerp(res, HazeColor * HazeBright / max(invPre, 1e-8), saturate(hz));
return all(isfinite(res)) ? res : sc;
"""

# (name, default) scalar parameters, in the order they become Custom inputs.
SCALARS = [
    ("OutlineStrength", 1.0), ("Bands", 2.0), ("LineWidth", 1.0), ("Saturation", 1.0), ("Vibrance", 0.0),
    ("FadeStart", 15000.0), ("FadeEnd", 150000.0), ("DepthThresh", 0.05), ("NormalThresh", 0.5),
    ("Softness", 0.04), ("SkyDepth", 6000000.0), ("NormalWeight", 0.5), ("InkDarken", 0.3),
    ("LineColorMix", 0.75), ("LightScale", 1.0), ("ShadowThresh", 1.35), ("LitThresh", 2.3),
    ("ShadowLevel", 0.68), ("MidLevel", 0.8), ("LitLevel", 1.0), ("CelBright", 1.0),
    ("CelFadeStart", 100000.0), ("CelFadeEnd", 350000.0), ("LineDarkness", 0.9), ("DistantLine", 0.45),
    ("SoftStencil", 77.0), ("TerrainSoft", 0.4), ("TerrainShadowLevel", 0.62),
    ("HazeStart", 80000.0), ("HazeScale", 700000.0), ("HazeMax", 0.85), ("HazeBright", 3.9),
]
# (name, default) vector parameters (linear), after the scalars.
VECTORS = [("ShadowTint", (0.85, 0.91, 1.10)), ("LitTint", (1.02, 1.0, 0.97)),
           ("TerrainShadowTint", (0.80, 0.88, 1.12)), ("HazeColor", (0.70, 0.82, 0.96))]
LINE_COLOR = (0.035, 0.03, 0.028)   # dark warm grey (sRGB ~0.2)


def _material():
    folder, name = PATH.rsplit("/", 1)
    ue.ensure_dir(folder)
    mat = ue.load(PATH)
    if mat is not None and ue.version_ok(mat, VERSION):
        return mat, False
    if mat is None:
        mat = ue.asset_tools().create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    else:
        MEL.delete_all_material_expressions(mat)
    return mat, True


def build(force=False):
    """Create / refresh /Game/Rendering/PP_FpvToon. Returns True if the asset is usable."""
    mat, rebuild = _material()
    if mat is None:
        ue.error("could not create " + PATH)
        return False
    if not rebuild and not force:
        ue.log(f"{PATH} is up to date (version {VERSION})")
        return True

    domain = ue.enum("MaterialDomain", "MD_POST_PROCESS", "MD_PostProcess")
    loc = ue.enum("BlendableLocation", "BL_SCENE_COLOR_AFTER_DOF", "BL_SceneColorAfterDOF", "BL_BEFORE_TONEMAPPING")
    if domain is None or loc is None:
        ue.error("this engine build does not expose MaterialDomain / BlendableLocation to Python")
        return False
    mat.set_editor_property("material_domain", domain)
    mat.set_editor_property("blendable_location", loc)

    g = Graph(mat)
    custom = g.node("MaterialExpressionCustom")
    custom.set_editor_property("description", "FpvToon")
    custom.set_editor_property("code", HLSL)
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)

    names = [n for n, _ in SCALARS] + [n for n, _ in VECTORS] + ["LineColor", "SceneColorRef", "DepthRef", "NormalRef", "DiffuseRef", "StencilRef"]
    inputs = []
    for nm in names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", nm)
        inputs.append(ci)
    custom.set_editor_property("inputs", inputs)

    for nm, default in SCALARS:
        g.link(g.sp(nm, default, "Toon"), custom, nm)
    for nm, default in VECTORS:
        g.link(g.mask(g.vp(nm, default, "Toon"), r=True, g=True, b=True), custom, nm)
    lc = g.vp("LineColor", LINE_COLOR, "Toon")
    g.link(g.mask(lc, r=True, g=True, b=True), custom, "LineColor")

    # Unused in the HLSL, but they make the renderer bind the post-process input, depth and GBuffer.
    for pin, ids in (("SceneColorRef", ("PPI_POST_PROCESS_INPUT0", "PPI_PostProcessInput0")),
                     ("DepthRef", ("PPI_SCENE_DEPTH", "PPI_SceneDepth")),
                     ("NormalRef", ("PPI_WORLD_NORMAL", "PPI_WorldNormal")),
                     ("DiffuseRef", ("PPI_DIFFUSE_COLOR", "PPI_DiffuseColor")),
                     ("StencilRef", ("PPI_CUSTOM_STENCIL", "PPI_CustomStencil"))):
        st = g.node("MaterialExpressionSceneTexture")
        tid = ue.enum("SceneTextureId", *ids)
        if tid is None:
            ue.error("SceneTextureId " + ids[0] + " not found")
            return False
        st.set_editor_property("scene_texture_id", tid)
        g.link((st, ""), custom, pin)

    g.out(custom, unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    try:
        MEL.layout_material_expressions(mat)
    except Exception:
        pass
    MEL.recompile_material(mat)
    ue.stamp(mat, VERSION)
    ue.save(mat)
    ok = g.failed == 0
    ue.log(f"{PATH}: {g.n} nodes, {g.failed} failed links. Check the editor log for 'FpvToon' shader errors.")
    return ok
