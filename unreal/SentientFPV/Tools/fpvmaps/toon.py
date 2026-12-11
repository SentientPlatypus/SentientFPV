"""Anime post-process: real cel shading + coloured ink outlines, built node by node.

Creates /Game/Rendering/PP_FpvToon, a Post Process material at blendable location "Scene Color After DOF" (linear
HDR, before bloom and tonemapping) that UFpvDisplaySubsystem adds at runtime when Render Style = Anime.
Screen-space only, so it works the same on every map.

Per pixel, one Custom HLSL node:
  * cel shading: light = scene colour (exposure removed) / GBuffer diffuse albedo, snapped to 2-4 flat bands
    (ShadowThresh / LitThresh, absolute luminance units for the anime 9 lux sun), recomposed as albedo x band light
    with blue-violet shadows and a warm lit band; emissive / reflections the albedo cannot explain are kept; fades
    out with distance (CelFadeStart..CelFadeEnd cm) and skips the sky;
  * outlines: second difference of depth (silhouettes, nearer side) + world-normal creases (close range only),
    whole-pixel offsets so they never vanish, coloured as the darkened surface colour;
  * NaN / Inf / invalid depth guards (anything bad falls back to the untouched scene colour).
Four SceneTexture nodes feed the Custom node so the renderer binds the input, depth, normals and diffuse colour.
"""
import unreal

from . import ue
from .materials import Graph, MEL

PATH = "/Game/Rendering/PP_FpvToon"
VERSION = 3

HLSL = r"""
// FpvToon v3, blendable location "Scene Color After DOF": linear HDR, pre-exposed, before bloom / tonemapping.
// Real cel shading: light = scene colour / GBuffer diffuse albedo (exposure removed), snapped to flat bands,
// recomposed as albedo x band light (blue-violet shadows, warm lit band). Emissive / reflections the albedo
// cannot explain are kept on top. Every fetch is clamped by SceneTextureFetch; NaN / Inf / sky are rejected.
float3 sc = SceneTextureFetch(PPI_PostProcessInput0, float2(0.0, 0.0)).rgb;
if (!all(isfinite(sc))) sc = float3(0.0, 0.0, 0.0);
sc = max(sc, 0.0);
float dC = SceneTextureFetch(PPI_SceneDepth, float2(0.0, 0.0)).r;
if (!(dC > 0.0) || !isfinite(dC) || dC > SkyDepth) return sc;

float3 lw = float3(0.2126, 0.7152, 0.0722);
float3 dif = saturate(SceneTextureFetch(PPI_DiffuseColor, float2(0.0, 0.0)).rgb);
if (!all(isfinite(dif))) dif = float3(0.0, 0.0, 0.0);
float Ld = dot(dif, lw);
float invPre = View.OneOverPreExposure;
float light = dot(sc, lw) * invPre / max(Ld, 0.03);
float ll = log2(max(light * LightScale, 1e-4));
float s = max(Softness, 0.001);
float b1 = smoothstep(-s, s, ll - log2(max(ShadowThresh, 1e-3)));
float b2 = Bands > 2.5 ? smoothstep(-s, s, ll - log2(max(LitThresh, 1e-3))) : b1;
float b3 = Bands > 3.5 ? smoothstep(-s, s, ll - log2(max(LitThresh * 1.8, 1e-3))) : 0.0;
float3 Ls = ShadowLevel * float3(0.80, 0.82, 1.20);
float3 Lm = MidLevel * float3(0.97, 0.97, 1.04);
float3 Ll = LitLevel * float3(1.07, 1.0, 0.90);
float3 L = Bands > 2.5 ? lerp(lerp(Ls, Lm, b1), Ll, b2) : lerp(Ls, Ll, b1);
L = lerp(L, Ll * 1.18, b3);
float3 cel = dif * L * (LitThresh * 1.2) * CelBright;   // absolute units: lit band ~ real sunlit level
// what the albedo cannot explain: emissive, glass / specular highlights (kept, in pre-exposed units)
float3 extra = max(sc - dif * min(light, LitThresh * 1.5) / max(invPre, 1e-8), 0.0) * invPre;
float3 toon = cel + extra;
float lt = dot(toon, lw);
float chroma = max(toon.r, max(toon.g, toon.b)) - min(toon.r, min(toon.g, toon.b));
toon = max(lerp(float3(lt, lt, lt), toon, Saturation + Vibrance * (1.0 - saturate(chroma / max(lt * 2.0, 1e-3)))), 0.0);
// back to pre-exposed units so the tonemapper sees what it expects
toon /= max(invPre, 1e-8);
float celMix = (Ld > 0.004 ? 1.0 : 0.0) * (1.0 - smoothstep(CelFadeStart, CelFadeEnd, dC));
float3 outc = lerp(sc, toon, celMix);

// Outlines: whole-pixel offsets (never < 1 px, so they cannot vanish), wider up close.
float w = max(1.0, floor(LineWidth * clamp(4000.0 / dC, 0.75, 1.6) + 0.5));
float dL = SceneTextureFetch(PPI_SceneDepth, float2(-w, 0.0)).r;
float dR = SceneTextureFetch(PPI_SceneDepth, float2( w, 0.0)).r;
float dU = SceneTextureFetch(PPI_SceneDepth, float2(0.0, -w)).r;
float dD = SceneTextureFetch(PPI_SceneDepth, float2(0.0,  w)).r;
dL = isfinite(dL) ? max(dL, 1.0) : dC; dR = isfinite(dR) ? max(dR, 1.0) : dC;
dU = isfinite(dU) ? max(dU, 1.0) : dC; dD = isfinite(dD) ? max(dD, 1.0) : dC;
float dMin = max(min(min(dC, dL), min(min(dR, dU), dD)), 1.0);
float relD = (abs(dL + dR - 2.0 * dC) + abs(dU + dD - 2.0 * dC)) / dMin;
float edgeD = saturate((relD - DepthThresh) / max(DepthThresh * 0.5, 1e-4)) * step(dC, dMin * 1.02);
float3 nL = SceneTextureFetch(PPI_WorldNormal, float2(-w, 0.0)).xyz;
float3 nR = SceneTextureFetch(PPI_WorldNormal, float2( w, 0.0)).xyz;
float3 nU = SceneTextureFetch(PPI_WorldNormal, float2(0.0, -w)).xyz;
float3 nD = SceneTextureFetch(PPI_WorldNormal, float2(0.0,  w)).xyz;
float nDiff = length(nL - nR) + length(nU - nD);
float edgeN = isfinite(nDiff) ? saturate((nDiff - NormalThresh) / 0.3) : 0.0;
float fadeD = 1.0 - smoothstep(FadeStart, FadeEnd, dMin);
float fadeN = 1.0 - smoothstep(FadeStart * 0.15, FadeStart * 0.6, dMin);
float edge = saturate(max(edgeD * fadeD, edgeN * fadeN * NormalWeight)) * OutlineStrength;
// ink = the surface colour, darkened and a bit more saturated, mixed with LineColor
float li = dot(dif, lw);
float3 ink = max(lerp(float3(li, li, li), dif, 1.3), 0.0) * InkDarken;
ink = lerp(ink, LineColor * 0.25, LineColorMix) * LitThresh / max(invPre, 1e-8);
float3 res = lerp(outc, ink, edge);
return all(isfinite(res)) ? res : sc;
"""

# (name, default) scalar parameters, in the order they become Custom inputs.
SCALARS = [
    ("OutlineStrength", 1.0), ("Bands", 3.0), ("LineWidth", 1.0), ("Saturation", 1.2), ("Vibrance", 0.3),
    ("FadeStart", 30000.0), ("FadeEnd", 250000.0), ("DepthThresh", 0.02), ("NormalThresh", 0.45),
    ("Softness", 0.06), ("SkyDepth", 6000000.0), ("NormalWeight", 0.6), ("InkDarken", 0.22),
    ("LineColorMix", 0.2), ("LightScale", 1.0), ("ShadowThresh", 1.35), ("LitThresh", 2.3),
    ("ShadowLevel", 0.5), ("MidLevel", 0.78), ("LitLevel", 1.0), ("CelBright", 1.0),
    ("CelFadeStart", 60000.0), ("CelFadeEnd", 250000.0),
]
LINE_COLOR = (0.06, 0.04, 0.12)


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

    names = [n for n, _ in SCALARS] + ["LineColor", "SceneColorRef", "DepthRef", "NormalRef", "DiffuseRef"]
    inputs = []
    for nm in names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", nm)
        inputs.append(ci)
    custom.set_editor_property("inputs", inputs)

    for nm, default in SCALARS:
        g.link(g.sp(nm, default, "Toon"), custom, nm)
    lc = g.vp("LineColor", LINE_COLOR, "Toon")
    g.link(g.mask(lc, r=True, g=True, b=True), custom, "LineColor")

    # Unused in the HLSL, but they make the renderer bind the post-process input, depth and GBuffer.
    for pin, ids in (("SceneColorRef", ("PPI_POST_PROCESS_INPUT0", "PPI_PostProcessInput0")),
                     ("DepthRef", ("PPI_SCENE_DEPTH", "PPI_SceneDepth")),
                     ("NormalRef", ("PPI_WORLD_NORMAL", "PPI_WorldNormal")),
                     ("DiffuseRef", ("PPI_DIFFUSE_COLOR", "PPI_DiffuseColor"))):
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
