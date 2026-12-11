"""Anime / cartoon post-process material: ink outlines + cel shading, built node by node.

Creates /Game/Rendering/PP_FpvToon, a Post Process material (blendable location: After Tonemapping) that the
game adds at runtime (UFpvDisplaySubsystem, Settings > DISPLAY > Render Style = Anime). Screen-space only, so it
works the same on every map, including the real-city ones with hundreds of thousands of instances.

Per pixel, one Custom HLSL node:
  * outlines: second-difference of SceneDepth (silhouettes, drawn on the nearer side) plus world-normal
    differences (creases), sampled at LineWidth pixels, with the width shrinking with distance and the lines
    fading out between FadeStart and FadeEnd (cm) so far-away cities do not turn into black mush;
  * cel shading: tonemapped luminance snapped to Bands flat levels with soft (anti-aliased) steps, hue kept,
    a little extra saturation; fades out with distance (fog / haze stay smooth) and skips the sky.
Scene texture reads use the engine's own SceneTextureFetch(), so UV scaling is correct with TSR / screen
percentage; three SceneTexture nodes feed the Custom node so the renderer binds the GBuffer, depth and input.

Material parameters (also tunable on the asset): OutlineStrength, Bands, LineWidth, LineColor, Saturation,
FadeStart, FadeEnd, DepthThresh, NormalThresh, Softness, SkyDepth.
"""
import unreal

from . import ue
from .materials import Graph, MEL

PATH = "/Game/Rendering/PP_FpvToon"
VERSION = 1

HLSL = r"""
// FpvToon: ink outlines + cel shading (post tonemap).
float3 col = SceneTextureFetch(PPI_PostProcessInput0, float2(0.0, 0.0)).rgb;
float dC = SceneTextureFetch(PPI_SceneDepth, float2(0.0, 0.0)).r;

// Distance-aware width: full width inside ~30 m, thinning to 45% beyond ~65 m.
float w = LineWidth * clamp(3000.0 / max(dC, 1.0), 0.45, 1.0);

float dL = SceneTextureFetch(PPI_SceneDepth, float2(-w, 0.0)).r;
float dR = SceneTextureFetch(PPI_SceneDepth, float2( w, 0.0)).r;
float dU = SceneTextureFetch(PPI_SceneDepth, float2(0.0, -w)).r;
float dD = SceneTextureFetch(PPI_SceneDepth, float2(0.0,  w)).r;
float dMin = max(min(min(dC, dL), min(min(dR, dU), dD)), 1.0);

// Silhouettes: second difference ignores smooth slopes; draw on the nearer side only.
float relD = (abs(dL + dR - 2.0 * dC) + abs(dU + dD - 2.0 * dC)) / dMin;
float edgeD = saturate((relD - DepthThresh) / max(DepthThresh * 2.0, 0.0001));
edgeD *= step(dC, dMin * 1.02);

// Creases: world normals either side of the pixel.
float3 nL = SceneTextureFetch(PPI_WorldNormal, float2(-w, 0.0)).xyz;
float3 nR = SceneTextureFetch(PPI_WorldNormal, float2( w, 0.0)).xyz;
float3 nU = SceneTextureFetch(PPI_WorldNormal, float2(0.0, -w)).xyz;
float3 nD = SceneTextureFetch(PPI_WorldNormal, float2(0.0,  w)).xyz;
float edgeN = saturate((length(nL - nR) + length(nU - nD) - NormalThresh) / 0.6);

// Distance fades: creases die out first (dense far geometry), silhouettes last.
float fadeD = 1.0 - smoothstep(FadeStart, FadeEnd, dMin);
float fadeN = 1.0 - smoothstep(FadeStart * 0.3, FadeEnd * 0.4, dMin);
float edge = saturate(max(edgeD * fadeD, edgeN * fadeN)) * OutlineStrength;

// Cel shading: Bands flat luminance levels with soft steps at the band borders.
bool sky = dC > SkyDepth;
float lum = dot(col, float3(0.2126, 0.7152, 0.0722));
float n = clamp(Bands, 2.0, 4.0);
float t = saturate(lum) * n;
float level = 0.0;
level += smoothstep(1.0 - Softness, 1.0 + Softness, t);
level += smoothstep(2.0 - Softness, 2.0 + Softness, t);
level += (n > 2.5) ? smoothstep(3.0 - Softness, 3.0 + Softness, t) : 0.0;
level += (n > 3.5) ? smoothstep(4.0 - Softness, 4.0 + Softness, t) : 0.0;
float lq = (level + 0.5) / n;
// Keep dark scenes dark: never lift or crush by more than the ratio limits.
float ratio = clamp(lq / max(lum, 0.02), 0.65, 1.6);
float3 toon = col * ratio;
float lumT = dot(toon, float3(0.2126, 0.7152, 0.0722));
toon = lerp(float3(lumT, lumT, lumT), toon, Saturation);

// Fade cel shading out with distance so haze stays smooth; sky keeps its own gradient.
float celMix = sky ? 0.0 : (1.0 - smoothstep(FadeEnd * 0.5, FadeEnd * 3.0, dC));
float3 outc = lerp(col, toon, celMix);
outc = lerp(outc, LineColor, edge);
return outc;
"""

# (name, default) scalar parameters, in the order they become Custom inputs.
SCALARS = [
    ("OutlineStrength", 1.0), ("Bands", 3.0), ("LineWidth", 1.0), ("Saturation", 1.18),
    ("FadeStart", 40000.0), ("FadeEnd", 450000.0), ("DepthThresh", 0.03), ("NormalThresh", 0.45),
    ("Softness", 0.07), ("SkyDepth", 6000000.0),
]
LINE_COLOR = (0.015, 0.012, 0.03)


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
    loc = ue.enum("BlendableLocation", "BL_AFTER_TONEMAPPING", "BL_AfterTonemapping")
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

    names = [n for n, _ in SCALARS] + ["LineColor", "SceneColorRef", "DepthRef", "NormalRef"]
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
                     ("NormalRef", ("PPI_WORLD_NORMAL", "PPI_WorldNormal"))):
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
