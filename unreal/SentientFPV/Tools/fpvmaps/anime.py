"""Anime world materials: painted sky, pastel procedural facades, cel-friendly ground / foliage / water.

Built by Tools/build_anime.py into /Game/Rendering/Anime. They are separate masters (the realistic masters are not
touched): when Render Style = Anime, UFpvDisplaySubsystem swaps every mesh slot whose material derives from
M_FpvTriplanar / M_FpvProp / M_FpvTerrain(VC) / M_FpvFoliage / M_FpvWater to a dynamic instance of the matching
anime master (copying Tint / textures / tiling, and picking the facade "Kind" from the kit material name), spawns
the painted sky dome, and moves the sun to a warm afternoon. Switching back restores the original materials.
So no map rebuild is needed, and the anime masters are cheaper than the realistic ones (one texture fetch, no
normal maps).

v8: facade hash from the instance position only and a one-storey shop band (War Mode window alignment).
v6: ground pavement and road markings use the same filtered patterns, readable to ~2 km.
v5: light, airy street pastels (between v2 and v4 brightness), realistic window proportions (floors ~3.3-3.7 m,
bays 3-4 m) drawn with box-filtered periodic pulses, so windows stay visible out to ~1.5-2 km and converge to their
average colour instead of shimmering. Natural terrain is restyled per layer (grass / rock / snow / sand keep their
hue, get a clean even value, smooth low-frequency blends) and natural rock / props use Kind 7 (low-frequency colour
only); together with the CustomStencil soft path in PP_FpvToon this replaces the camouflage banding.
Tuning knobs ("Look" group): PaletteSat on every master, PinkFraction + BlossomGlow (foliage), RimGlow (tree).

M_FpvAnimeSurface  Kind: 0 generic (flattened texture colour), 1 facade (palette per building; punched windows with
                   frames / mullions / curtains, shutters, ribbon windows, balconies, AC units, storefronts with
                   awnings; roofs with parapets and units), 2 road, 3 roof, 4 foliage, 5 glass tower (curtain wall),
                   6 bark, 7 natural rock (low-frequency texture colour). Building size from screen-space derivatives of local vs world position; palette from
                   PerInstanceRandom.
M_FpvAnimeGround   VC (real-city) mode: grey tile / muted brick pavement, natural grass, sand, dry grass.
                   Natural mode: each layer's average texture colour (high mip) x tint.
M_FpvAnimeFoliage  natural greens per instance, PinkFraction soft cherry pink.
M_FpvAnimeWater    muted blue with a sky fresnel and soft ripple highlights.
M_FpvAnimeSky      unlit "Is Sky" dome: gradient + two-tone cumulus (unchanged since v2).
M_FpvAnimeTree / SM_FpvAnimeTree_<Round|Columnar|Conifer|Broad|Bush|Cherry>  stylized trees for the runtime swap
                   (variant per instance by hash, weighted per map biome in C++; conifer sources -> conifers).
"""
import unreal

from . import ue
from .materials import Graph, MEL, MP

ROOT = "/Game/Rendering/Anime"
VERSION = 9
WHITE = "/Engine/EngineResources/WhiteSquareTexture"

SURFACE_HLSL = r"""
#ifndef FPV_FP_DEFINED
#define FPV_FP_DEFINED 1
// box-filtered periodic pulse (x wrapped with frac first, so large world coordinates keep full precision): x in periods, pulse width a (0..1) centred at 0.5, filter width w (periods).
// Exact pixel-footprint integral, so windows stay crisp up close and converge to their average far away (no moire).
#define FPV_PI(x, a) (floor(x) * (a) + clamp(frac(x) - (0.5 - 0.5 * (a)), 0.0, (a)))
// coverage of the interval [lo, hi] by the pixel footprint [a - f/2, a + f/2]
#define FPV_IV(a, lo, hi, f) saturate((min((hi), (a) + 0.5 * (f)) - max((lo), (a) - 0.5 * (f))) / max((f), 1e-3))
#define FPV_FP(x, a, w) ((FPV_PI(frac(x) + 0.5 * (w), (a)) - FPV_PI(frac(x) - 0.5 * (w), (a))) / max((w), 1e-4))
#endif
float3 n = normalize(VN + float3(0.0, 0.0, 1e-4));
float3 dWx = ddx(WP); float3 dWy = ddy(WP);
float3 dLx = ddx(LP); float3 dLy = ddy(LP);
float fw = max(max(length(dWx), length(dWy)), 0.5);
float aa = fw * 0.75;
float sz = sqrt((dWx.z * dWx.z + dWy.z * dWy.z) / max(dLx.z * dLx.z + dLy.z * dLy.z, 1e-10));
if (!(sz > 0.01 && sz < 5000.0)) sz = 25.0;
float det = dLx.x * dLy.y - dLx.y * dLy.x;
float idet = abs(det) > 1e-10 ? 1.0 / det : 0.0;
float sx = length((dWx.xy * dLy.y - dWy.xy * dLx.y) * idet);
float sy = length((dWy.xy * dLx.x - dWx.xy * dLy.x) * idet);
if (!(sx > 0.01)) sx = 10.0;
if (!(sy > 0.01)) sy = 10.0;

float3 an = abs(n);
float2 uvw = (an.z > max(an.x, an.y)) ? WP.xy : ((an.x > an.y) ? WP.yz : WP.xz);
float2 uv = UseUV > 0.5 ? UVm : uvw / max(Tile, 1.0);
float3 tex = Texture2DSample(Tex, TexSampler, uv).rgb;

// v8: deterministic per-building hash from the instance position (10 cm cells, exact integer arithmetic), so War Mode
// can rebuild the same window grid in C++ (AFpvWarBuilding real windows line up with the painted ones).
float2 hq = floor(ObjPos.xy * 0.1 + 0.05);
float ha = fmod(abs(hq.x * 7.0 + hq.y * 13.0), 4093.0);
float rr = frac(ha / 4093.0 + 0.5 * R * 0.0);
float h1 = frac(rr * 13.137 + 0.171);
float h2 = frac(rr * 71.93 + 0.413);
float h3 = frac(rr * 191.71 + 0.737);
float h4 = frac(rr * 457.3 + 0.291);
float3 tn = Tint / max(max(Tint.r, max(Tint.g, Tint.b)), 0.05);
float3 c = float3(0.8, 0.8, 0.8);
float gloss = 0.0;
bool top = n.z > 0.7;
bool bottom = n.z < -0.7;

// v5: light, airy pastels (sRGB, converted to linear at the end), real window spacing, distance-stable windows.
if ((Kind > 0.5 && Kind < 1.5) || (Kind > 4.5 && Kind < 5.5))
{
    bool tower = Kind > 4.5;
    float H = 100.0 * sz;
    float hz = (LP.z + 50.0) * sz;
    if (top)
    {
        c = h2 < 0.4 ? float3(0.80, 0.80, 0.79) : (h2 < 0.7 ? float3(0.72, 0.76, 0.75) : float3(0.84, 0.80, 0.74));
        float2 ed = (50.0 - abs(LP.xy)) * float2(sx, sy);
        float parapet = 1.0 - smoothstep(35.0 - aa, 35.0 + aa, min(ed.x, ed.y));
        c = lerp(c, float3(0.90, 0.89, 0.87), parapet);
        float2 gq = WP.xy / 450.0;
        float2 gi = floor(gq);
        float2 gf = frac(gq) * 450.0;
        float gh = frac(sin(dot(gi, float2(12.9898, 78.233)) + rr * 31.0) * 43758.5453);
        float2 bd = abs(gf - 225.0) - float2(90.0 + 60.0 * frac(gh * 7.0), 70.0 + 50.0 * frac(gh * 13.0));
        float sbd = max(bd.x, bd.y);
        float unit = (1.0 - smoothstep(-aa, aa, sbd)) * step(gh, 0.18) * (1.0 - parapet);
        float unitTop = 1.0 - smoothstep(-aa, aa, sbd + 10.0);
        c = lerp(c, lerp(float3(0.60, 0.61, 0.63), float3(0.90, 0.90, 0.89), unitTop), unit * (1.0 - smoothstep(15.0, 40.0, fw)));
    }
    else if (bottom)
    {
        c = float3(0.40, 0.40, 0.42);
    }
    else
    {
        float3 t = normalize(float3(-n.y, n.x, 0.0) + float3(1e-5, 0.0, 0.0));
        float u = dot(WP.xy, t.xy);
        if (tower)
        {
            // curtain wall: pale blue-grey / white glass; panels 150 x 380 cm, filtered so it never shimmers
            float floorH = 380.0;
            float bay = 150.0;
            float3 g0 = h1 < 0.55 ? float3(0.80, 0.85, 0.90) : (h1 < 0.82 ? float3(0.88, 0.90, 0.93) : float3(0.64, 0.70, 0.77));
            float up = saturate(hz / max(H, 1.0));
            float3 glass = lerp(g0 * 0.93, min(g0 * 1.05 + 0.03, 0.95), up);
            glass *= 0.975 + 0.04 * sin(u / 1900.0 + hz / 2600.0 + h4 * 6.2832);
            float gx = FPV_FP(u / bay, 1.0 - 6.0 / bay, fw / bay);
            float gy = FPV_FP(hz / floorH - 0.066, 1.0 - 50.0 / floorH, fw / floorH);
            float3 mullC = float3(0.90, 0.91, 0.92);
            float3 spanC = g0 * 0.90;
            c = lerp(mullC, lerp(spanC, glass, gy), gx);
            gloss = 0.7 * gx;
        }
        else
        {
            float pk = floor(h1 * 11.0);
            float3 wall = pk < 1.0 ? float3(0.95, 0.91, 0.82) :      // cream
                          pk < 2.0 ? float3(0.87, 0.84, 0.93) :      // lavender
                          pk < 3.0 ? float3(0.95, 0.85, 0.85) :      // pale pink
                          pk < 4.0 ? float3(0.85, 0.92, 0.86) :      // pale mint
                          pk < 5.0 ? float3(0.84, 0.88, 0.93) :      // light blue-grey
                          pk < 6.0 ? float3(0.93, 0.92, 0.89) :      // off-white
                          pk < 7.0 ? float3(0.94, 0.83, 0.76) :      // soft salmon
                          pk < 8.0 ? float3(0.95, 0.92, 0.78) :      // pale yellow
                          pk < 9.0 ? float3(0.81, 0.78, 0.73) :      // warm grey tile
                          pk < 10.0 ? float3(0.80, 0.63, 0.56) :     // muted brick
                                      float3(0.70, 0.60, 0.51);      // brown siding
            wall = lerp(wall, saturate(tn * 0.9), 0.08) * (0.96 + 0.06 * h4);
            float near = 1.0 - smoothstep(2.0, 6.0, fw);
            if (pk > 9.5) wall *= 1.0 - 0.07 * step(frac(hz / 18.0), 0.14) * near;   // siding
            if (pk > 7.5 && pk < 8.5) wall *= 1.0 - 0.05 * saturate(step(frac(hz / 30.0), 0.06) + step(frac(u / 30.0), 0.06)) * near;
            bool tall = H > 4500.0;
            float floorH = tall ? 370.0 : lerp(330.0, 360.0, h2);
            float bay = tall ? lerp(320.0, 380.0, h3) : lerp(300.0, 400.0, h3);
            float detail = 1.0 - smoothstep(floorH * 0.025, floorH * 0.07, fw);   // small parts (shutters, rails, AC)
            float winVar = 1.0 - smoothstep(floorH * 0.04, floorH * 0.12, fw);   // per-window variation
            float style = floor(frac(rr * 5.17 + 0.3) * 4.0);   // 0 punched, 1 shutters, 2 ribbon, 3 balconies
            if (tall && style > 2.5) style = 0.0;
            float ribbon = (style > 1.5 && style < 2.5) ? 1.0 : 0.0;
            float2 whs = ribbon > 0.5 ? float2(bay * 0.5 - 14.0, floorH * 0.22) : float2(bay * lerp(0.26, 0.33, h2), floorH * lerp(0.26, 0.30, h4));
            float ground = H > 800.0 ? floorH : 0.0;   // v8: the shop band is exactly one storey
            float3 avgGlass = float3(0.56, 0.62, 0.69);
            float3 col = wall;
            if (hz < ground)
            {
                float bayS = bay * 1.5;
                float3 awn = h3 < 0.2 ? float3(0.82, 0.42, 0.40) : (h3 < 0.45 ? float3(0.56, 0.68, 0.62) : (h3 < 0.7 ? float3(0.58, 0.66, 0.78) : float3(0.93, 0.91, 0.86)));
                float stripe = step(0.5, frac(u / 60.0)) * step(h4, 0.4) * detail;
                float awning = smoothstep(310.0 - aa, 310.0 + aa, hz) * (1.0 - smoothstep(370.0 - aa, 370.0 + aa, hz));
                float shop = FPV_FP(u / bayS, 0.80, fw / bayS) * smoothstep(40.0 - aa, 40.0 + aa, hz) * (1.0 - smoothstep(290.0 - aa, 290.0 + aa, hz));
                float3 shopGlass = lerp(float3(0.34, 0.37, 0.42), float3(0.74, 0.80, 0.86), saturate((hz - 40.0) / 250.0));
                col = lerp(wall * 0.94, shopGlass, shop);
                col = lerp(col, lerp(awn, float3(0.95, 0.94, 0.92), stripe * 0.8), awning);
                gloss = shop * 0.6;
            }
            else
            {
                float yc = (hz - ground) / floorH - 0.02;
                float wx = fw / bay;
                float wy = fw / floorH;
                float ax = 2.0 * whs.x / bay;
                float ay = 2.0 * whs.y / floorH;
                float win = FPV_FP(u / bay, ax, wx) * FPV_FP(yc, ay, wy);
                float outer = FPV_FP(u / bay, ax + 12.0 / bay, wx) * FPV_FP(yc, ay + 12.0 / floorH, wy);
                float frm = saturate(outer - win);
                float2 cg = float2(u / bay, (hz - ground) / floorH);
                float2 fc = frac(cg) * float2(bay, floorH);
                float ch = frac(sin(dot(floor(cg), float2(12.9898, 78.233)) + rr * 43.0) * 43758.5453);
                float2 wc = float2(bay * 0.5, floorH * 0.52);
                float gy = saturate((fc.y - (wc.y - whs.y)) / (2.0 * whs.y));
                float3 glassN = lerp(float3(0.32, 0.35, 0.40), float3(0.78, 0.84, 0.90), saturate(gy * 0.9 + (ch - 0.5) * 0.4));
                if (ch > 0.86) glassN = lerp(glassN, float3(0.93, 0.91, 0.86), step(gy, 0.6));
                float3 glass = lerp(avgGlass, glassN, winVar);
                float3 frameC = h4 > 0.5 ? float3(0.95, 0.95, 0.93) : float3(0.46, 0.46, 0.48);
                float midM = FPV_FP(u / bay + 0.5, 5.0 / bay, wx) * step(whs.x, 140.0) * (1.0 - ribbon);
                float3 w2 = wall;
                if (style > 0.5 && style < 1.5)
                {
                    float2 ds = abs(fc - wc) - float2(whs.x + bay * 0.11, whs.y);
                    float shut = (1.0 - smoothstep(-aa, aa, max(ds.x, ds.y))) * saturate(1.0 - win - frm) * detail;
                    float3 sc = h3 < 0.33 ? float3(0.66, 0.74, 0.68) : (h3 < 0.66 ? float3(0.94, 0.94, 0.92) : float3(0.66, 0.56, 0.47));
                    w2 = lerp(w2, sc, shut);
                }
                col = lerp(w2, frameC, frm);
                col = lerp(col, glass, win);
                col = lerp(col, frameC, midM * win * winVar);
                gloss = win * 0.7;
                if (style > 2.5)
                {
                    float span = 1.0 - smoothstep(-aa, aa, abs(fc.x - wc.x) - bay * 0.46);
                    float slab = (1.0 - smoothstep(-aa, aa, abs(fc.y - 12.0) - 12.0)) * span * detail;
                    float railZone = smoothstep(24.0 - aa, 24.0 + aa, fc.y) * (1.0 - smoothstep(112.0 - aa, 112.0 + aa, fc.y)) * span * detail;
                    float bars = step(frac(fc.x / 12.0), 0.25) * near;
                    float topRail = 1.0 - smoothstep(-aa, aa, abs(fc.y - 106.0) - 4.0);
                    col = lerp(col, float3(0.93, 0.93, 0.91), slab);
                    col = lerp(col, float3(0.52, 0.54, 0.56), saturate(max(bars * 0.7, topRail)) * railZone);
                    gloss *= 1.0 - railZone;
                }
                float2 acp = float2(wc.x + whs.x * 0.55, wc.y - whs.y - 34.0);
                float2 ac = abs(fc - acp) - float2(36.0, 24.0);
                float acm = (1.0 - smoothstep(-aa, aa, max(ac.x, ac.y))) * step(ch, 0.12) * (1.0 - ribbon) * detail;
                col = lerp(col, float3(0.92, 0.92, 0.91), acm);
                col = lerp(col, wall * 1.04 + 0.03, smoothstep(H - 70.0 - aa, H - 70.0 + aa, hz));
            }
            c = col;
        }
    }
}
else if (Kind > 1.5 && Kind < 2.5)
{
    // v6: markings are box-filtered line coverages (FPV_IV / FPV_FP), widened to ~a third of the pixel footprint, so
    // they stay readable to ~2 km and converge smoothly (no shimmer, no hard fade)
    float wear = 0.5 + 0.5 * sin(WP.x / 1900.0 + sin(WP.y / 1300.0) * 1.6);
    float3 asphalt = float3(0.52, 0.52, 0.54) * (0.97 + 0.06 * h1) * (0.95 + 0.08 * wear);
    c = asphalt;
    if (top)
    {
        bool alongX = sx >= sy;
        float along = alongX ? LP.x * sx : LP.y * sy;
        float across = alongX ? LP.y * sy : LP.x * sx;
        float len = 100.0 * (alongX ? sx : sy);
        float wid = 100.0 * (alongX ? sy : sx);
        float ff = max(fw, 1.0);
        float hwMin = 0.3 * ff;
        float m = 0.0;
        if (wid > 550.0 && len > 600.0)
        {
            float dash = FPV_FP(along / 900.0 + 0.25, 0.5, ff / 900.0);
            m = max(m, FPV_IV(across, -max(8.0, hwMin), max(8.0, hwMin), ff) * dash);
            float ea = abs(across);
            float eh = max(6.0, hwMin);
            m = max(m, FPV_IV(ea, wid * 0.5 - 40.0 - eh, wid * 0.5 - 40.0 + eh, ff));
            if (wid > 1300.0) m = max(m, FPV_IV(ea, wid * 0.25 - eh, wid * 0.25 + eh, ff) * dash);
            float endD = len * 0.5 - abs(along);
            float zz = FPV_IV(endD, 150.0, 450.0, ff) * FPV_IV(across, -(wid * 0.5 - 60.0), wid * 0.5 - 60.0, ff);
            m = max(m, zz * FPV_FP(across / 90.0 + 0.25, 0.5, ff / 90.0) * step(1800.0, len) * Crossings);
        }
        m *= 1.0 - 0.3 * smoothstep(400.0, 1800.0, fw);
        c = lerp(asphalt, float3(0.95, 0.95, 0.93), m);
    }
    else
    {
        c = float3(0.78, 0.78, 0.76);
    }
}
else if (Kind > 2.5 && Kind < 3.5)
{
    float3 rp = h1 < 0.3 ? float3(0.74, 0.74, 0.73) : (h1 < 0.5 ? float3(0.62, 0.68, 0.66) : (h1 < 0.7 ? float3(0.70, 0.62, 0.57) : (h1 < 0.85 ? float3(0.78, 0.60, 0.54) : float3(0.84, 0.83, 0.80))));
    c = lerp(rp, saturate(tn * 0.85), 0.08);
    c *= 0.96 + 0.04 * step(0.5, frac(dot(WP.xy, float2(0.7071, 0.7071)) / 40.0)) * (1.0 - smoothstep(8.0, 20.0, fw));
}
else if (Kind > 3.5 && Kind < 4.5)
{
    c = lerp(float3(0.42, 0.58, 0.30), float3(0.58, 0.72, 0.40), h1);
    c *= 0.88 + 0.18 * saturate(n.z * 0.5 + 0.5);
}
else if (Kind > 5.5 && Kind < 6.5)
{
    c = lerp(float3(0.48, 0.38, 0.30), saturate(tn * 0.6), 0.3);
}
else if (Kind > 7.5)
{
    // sidewalk slabs (street detail): 5 ft score-line grid, filtered like the pavement; curb faces a cooler grey
    if (top)
    {
        float2 q = WP.xy / 152.4;
        float sl = FPV_FP(q.x, 0.975, fw / 152.4) * FPV_FP(q.y, 0.975, fw / 152.4);
        float sh = frac(sin(dot(floor(q), float2(41.7, 289.3))) * 43758.5453);
        float3 base = float3(0.84, 0.83, 0.80) * (1.0 + (sh - 0.5) * 0.06 * (1.0 - smoothstep(40.0, 150.0, fw)));
        c = lerp(base * 0.84, base, sl);
    }
    else
    {
        c = float3(0.70, 0.70, 0.69);
    }
}
else if (Kind > 6.5)
{
    // natural rock / boulders / arches: low-frequency texture colour only (no per-pixel albedo noise for the cel pass)
    float3 avg = Texture2DSampleLevel(Tex, TexSampler, uv, 8.0).rgb * Tint;
    float3 s = pow(saturate(avg), 1.0 / 2.2);
    float mx = max(s.r, max(s.g, s.b));
    float sat = (mx - min(s.r, min(s.g, s.b))) / max(mx, 1e-3);
    float l = dot(s, float3(0.3, 0.59, 0.11));
    float3 rockGrey = lerp(float3(0.62, 0.59, 0.55), float3(0.74, 0.71, 0.66), saturate((l - 0.2) * 2.0));
    float3 hued = (s / max(mx, 1e-3)) * lerp(0.62, 0.84, saturate((l - 0.15) * 2.0));
    c = lerp(rockGrey, hued, saturate((sat - 0.12) * 3.0));
    float2 q = WP.xy / 2400.0 + WP.z / 3100.0;
    c *= 0.94 + 0.1 * (0.5 + 0.5 * sin(q.x * 3.1 + sin(q.y * 2.3) * 1.7));
}
else
{
    float3 base = tex * Tint;
    c = lerp(base, Tint * 0.75, UseUV > 0.5 ? 0.15 : 0.55);
}
if (Kind > 0.5) c = pow(saturate(c), 2.2);   // procedural palettes are authored in sRGB
float lc = dot(c, float3(0.2126, 0.7152, 0.0722));
c = max(lerp(float3(lc, lc, lc), c, PaletteSat), 0.0);
return float4(c, gloss);
"""

GROUND_HLSL = r"""
#ifndef FPV_FP_DEFINED
#define FPV_FP_DEFINED 1
#define FPV_PI(x, a) (floor(x) * (a) + clamp(frac(x) - (0.5 - 0.5 * (a)), 0.0, (a)))
#define FPV_FP(x, a, w) ((FPV_PI(frac(x) + 0.5 * (w), (a)) - FPV_PI(frac(x) - 0.5 * (w), (a))) / max((w), 1e-4))
#endif
float3 n = normalize(VN + float3(0.0, 0.0, 1e-4));
float fw = max(length(fwidth(WP)), 0.5);
float aa = fw * 0.75;
float2 p = WP.xy / 2600.0;
float2 i = floor(p);
float2 f = frac(p);
f = f * f * (3.0 - 2.0 * f);
float na = frac(sin(dot(i, float2(127.1, 311.7))) * 43758.5453);
float nb = frac(sin(dot(i + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
float nc = frac(sin(dot(i + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float nd = frac(sin(dot(i + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float vn = lerp(lerp(na, nb, f.x), lerp(nc, nd, f.x), f.y);
float2 p2 = WP.xy / 9000.0 + 3.7;
float2 i2 = floor(p2);
float2 f2 = frac(p2);
f2 = f2 * f2 * (3.0 - 2.0 * f2);
float ma = frac(sin(dot(i2, float2(127.1, 311.7))) * 43758.5453);
float mb = frac(sin(dot(i2 + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
float mc = frac(sin(dot(i2 + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float md = frac(sin(dot(i2 + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float vm = lerp(lerp(ma, mb, f2.x), lerp(mc, md, f2.x), f2.y);
float steep = 1.0 - n.z;
float3 col;
if (UseVC > 0.5)
{
    // v6 pavement: box-filtered tile / brick joints, slab tone variation, expansion joints and a 30 m paving grid. Every
    // pattern is an exact footprint average (FPV_FP), so detail stays up close and converges to its mean far away.
    float brickW = smoothstep(0.60, 0.72, vn);
    float2 t60 = WP.xy / 60.0;
    float wT = fw / 60.0;
    float tileM = FPV_FP(t60.x, 0.965, wT) * FPV_FP(t60.y, 0.965, wT);
    float2 szB = float2(40.0, 20.0);
    float2 bq = WP.xy / szB;
    bq.x += 0.5 * step(0.5, frac(bq.y * 0.5));
    float brickM = FPV_FP(bq.x, 0.95, fw / szB.x) * FPV_FP(bq.y, 0.90, fw / szB.y);
    float jointM = lerp(tileM, brickM, brickW);
    float tvar = 1.0 - smoothstep(0.3, 1.0, fw / 60.0);
    float bh = frac(sin(dot(lerp(floor(t60), floor(bq), brickW), float2(12.9898, 78.233))) * 43758.5453);
    float3 base = lerp(float3(0.84, 0.83, 0.80), float3(0.76, 0.66, 0.61), brickW);   // muted brick, not red
    base *= 0.94 + 0.12 * vm;                                                        // district-scale tone, distance stable
    float3 tileC = base * (1.0 + (bh - 0.5) * 0.08 * tvar);
    float3 pave = lerp(base * 0.80, tileC, jointM);
    // slab tone (6 m) and expansion joints, then a 30 m paving band grid (readable from far away)
    float2 s6 = WP.xy / 600.0;
    float sh = frac(sin(dot(floor(s6), float2(41.7, 289.3))) * 43758.5453);
    pave *= 1.0 + (sh - 0.5) * 0.07 * (1.0 - smoothstep(0.25, 1.0, fw / 600.0));
    pave *= lerp(0.90, 1.0, FPV_FP(s6.x, 0.99, fw / 600.0) * FPV_FP(s6.y, 0.99, fw / 600.0));
    float2 s30 = WP.xy / 3000.0 + 0.37;
    pave *= lerp(0.88, 1.0, FPV_FP(s30.x, 0.96, fw / 3000.0) * FPV_FP(s30.y, 0.96, fw / 3000.0));
    float g = saturate(1.0 - VC.r);
    float s = saturate(1.0 - VC.g);
    float d = saturate(1.0 - VC.b);
    float3 grassV = lerp(float3(0.56, 0.72, 0.44), float3(0.64, 0.78, 0.50), smoothstep(0.4, 0.7, vn));
    grassV *= 0.96 + 0.08 * FPV_FP(WP.x / 380.0 + 0.5 * WP.y / 380.0, 0.5, fw / 380.0);   // soft mowing stripes
    col = lerp(pave, lerp(grassV, float3(0.78, 0.74, 0.58), saturate(d * 2.0)), saturate(g + d));
    col = lerp(col, float3(0.90, 0.86, 0.74), s);
    col = pow(saturate(col), 2.2);   // sRGB palette -> linear
}
else
{
    // natural terrain: each layer's average texture colour restyled into a clean anime colour (grass / rock / snow /
    // sand keep their hue but get a light, even value), blended with smooth low-frequency masks only. No per-pixel
    // texture detail, so the cel pass sees large clean planes instead of camouflage blotches.
    float3 avg[4];
    avg[0] = Texture2DSampleLevel(TexA, TexASampler, WP.xy / max(ATile, 1.0), 10.0).rgb * ATint;
    avg[1] = Texture2DSampleLevel(TexB, TexBSampler, WP.xy / max(BTile, 1.0), 10.0).rgb * BTint;
    avg[2] = Texture2DSampleLevel(TexC, TexCSampler, WP.xy / 1600.0, 10.0).rgb * CTint;
    avg[3] = Texture2DSampleLevel(TexD, TexDSampler, WP.xy / 800.0, 10.0).rgb * DTint;
    float3 sty[4];
    [unroll] for (int k = 0; k < 4; k++)
    {
        float3 s = pow(saturate(avg[k]), 1.0 / 2.2);
        float l = dot(s, float3(0.3, 0.59, 0.11));
        float mx = max(s.r, max(s.g, s.b));
        float sat = (mx - min(s.r, min(s.g, s.b))) / max(mx, 1e-3);
        bool green = s.g >= s.r * 0.98 && s.g > s.b * 1.05 && sat > 0.08;
        float3 o;
        if (l > 0.60 && sat < 0.2) o = float3(0.95, 0.96, 0.98);                                     // snow
        else if (green && k != 2) o = lerp(float3(0.44, 0.64, 0.28), float3(0.58, 0.76, 0.36), saturate((l - 0.15) * 2.5));   // grass
        else if (green) o = float3(0.60, 0.64, 0.54);                                                  // mossy rock
        else if (sat < 0.16) o = lerp(float3(0.62, 0.60, 0.57), float3(0.75, 0.72, 0.67), saturate((l - 0.2) * 2.0));        // grey rock
        else o = (s / max(mx, 1e-3)) * lerp(0.64, 0.86, saturate((l - 0.15) * 2.0));                // sand / soil / leaves
        if (k == 2 && sat < 0.16) o = lerp(o, float3(0.68, 0.64, 0.59), 0.5);                        // rock: warm grey
        sty[k] = o;
    }
    float bm = smoothstep(BLow, max(BHigh, BLow + 0.01), vn) * BAmount;
    float cm = smoothstep(CStart, max(CEnd, CStart + 0.01), steep + (vm - 0.5) * CNoise);
    float dm = smoothstep(DHeight, DHeight + max(DBlend, 1.0), WP.z + (vm - 0.5) * DNoise)
             * (1.0 - smoothstep(DSlopeMax, DSlopeMax + 0.12, steep));
    col = lerp(sty[0], sty[1], bm);
    col = lerp(col, sty[2], cm);
    col = lerp(col, sty[3], dm);
    col *= 0.95 + 0.08 * vm;
    col = pow(saturate(col), 2.2);
}
float lc = dot(col, float3(0.2126, 0.7152, 0.0722));
return max(lerp(float3(lc, lc, lc), col, PaletteSat), 0.0);
"""

FOLIAGE_HLSL = r"""
float h1 = frac(R * 13.137 + 0.171);
float3 c = lerp(float3(0.40, 0.56, 0.28), float3(0.56, 0.70, 0.36), h1);
float l = dot(TexC, float3(0.299, 0.587, 0.114));
c *= 0.82 + 0.40 * saturate(l * 1.6);
c *= 0.88 + 0.18 * saturate(VN.z * 0.5 + 0.5);
float3 tn = Tint / max(max(Tint.r, max(Tint.g, Tint.b)), 0.05);
c = lerp(c, c * tn, 0.25);
float bloom = (Blossom > 0.5 && frac(R * 7.77 + 0.31) > 1.0 - PinkFraction) ? 1.0 : 0.0;
c = lerp(c, lerp(float3(0.92, 0.76, 0.82), float3(0.97, 0.87, 0.90), saturate(l * 1.5)), bloom);
c = pow(saturate(c), 2.2);
float lc = dot(c, float3(0.2126, 0.7152, 0.0722));
return float4(max(lerp(float3(lc, lc, lc), c, PaletteSat), 0.0), bloom);
"""

WATER_HLSL = r"""
float3 V = normalize(CamPos - WP);
float fres = pow(1.0 - saturate(abs(V.z)), 3.0);
float3 col = lerp(float3(0.22, 0.36, 0.46), float3(0.74, 0.81, 0.87), fres * 0.8);
float2 p = WP.xy / 900.0;
float w = sin(p.x * 3.1 + T * 0.6 + sin(p.y * 2.3 + T * 0.4) * 1.5) * sin(p.y * 2.7 - T * 0.5 + sin(p.x * 1.7) * 1.3);
float fw = max(length(fwidth(WP)), 0.5);
float hl = smoothstep(0.84, 0.87, w) * (1.0 - smoothstep(40.0, 150.0, fw));
return pow(saturate(lerp(col, float3(0.90, 0.94, 0.97), hl * 0.6)), 2.2);
"""

SKY_HLSL = r"""
float3 d = normalize(WP - CamPos);
float h = d.z;
float3 col = lerp(float3(0.72, 0.86, 0.98), float3(0.30, 0.58, 0.95), smoothstep(0.0, 0.25, h));
col = lerp(col, float3(0.10, 0.34, 0.82), smoothstep(0.25, 0.9, h));
if (h < 0.0) col = float3(0.70, 0.84, 0.96);
float2 uv = d.xy / max(h + 0.12, 0.06) * 1.2 + float2(T * 0.004, T * 0.0015);
float n1 = 0.0;
float n2 = 0.0;
float amp = 0.5;
float2 q1 = uv;
float2 q2 = uv + float2(0.05, 0.035);
for (int o = 0; o < 5; o++)
{
    float2 i1 = floor(q1); float2 f1 = frac(q1); f1 = f1 * f1 * (3.0 - 2.0 * f1);
    float2 i2 = floor(q2); float2 f2 = frac(q2); f2 = f2 * f2 * (3.0 - 2.0 * f2);
    float a1 = frac(sin(dot(i1, float2(127.1, 311.7))) * 43758.5453);
    float b1 = frac(sin(dot(i1 + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
    float c1 = frac(sin(dot(i1 + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
    float e1 = frac(sin(dot(i1 + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
    float a2 = frac(sin(dot(i2, float2(127.1, 311.7))) * 43758.5453);
    float b2 = frac(sin(dot(i2 + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
    float c2 = frac(sin(dot(i2 + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
    float e2 = frac(sin(dot(i2 + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
    n1 += amp * lerp(lerp(a1, b1, f1.x), lerp(c1, e1, f1.x), f1.y);
    n2 += amp * lerp(lerp(a2, b2, f2.x), lerp(c2, e2, f2.x), f2.y);
    q1 = q1 * 2.03 + 17.0;
    q2 = q2 * 2.03 + 17.0;
    amp *= 0.5;
}
float cov = lerp(0.50, 0.60, smoothstep(0.05, 0.6, h)) + (0.5 - Coverage) * 0.3;
float cl = smoothstep(cov, cov + 0.025, n1) * smoothstep(-0.02, 0.08, h);
float lit = smoothstep(cov + 0.045, cov + 0.07, n2);
float3 cloud = lerp(float3(0.80, 0.83, 0.95), float3(1.0, 1.0, 1.0), lit);
col = lerp(col, cloud, cl);
return col * Bright;
"""


def _material(path):
    folder, name = path.rsplit("/", 1)
    ue.ensure_dir(folder)
    mat = ue.load(path)
    if mat is not None and ue.version_ok(mat, VERSION):
        return mat, False
    if mat is None:
        mat = ue.asset_tools().create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    else:
        MEL.delete_all_material_expressions(mat)
    return mat, True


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


def _texobj(g, name, tex):
    e = g.node("MaterialExpressionTextureObjectParameter", parameter_name=unreal.Name(name), group=unreal.Name("Textures"))
    ue.try_set(e, "texture", tex)
    return e


def _usage(mat):
    for prop in ("used_with_instanced_static_meshes", "used_with_nanite", "used_with_static_lighting"):
        ue.try_set(mat, prop, True, quiet=True)


def _finish(mat, g, path):
    try:
        MEL.layout_material_expressions(mat)
    except Exception:
        pass
    MEL.recompile_material(mat)
    ue.stamp(mat, VERSION)
    ue.save(mat)
    ue.log(f"anime material {path}: {g.n} nodes{'' if not g.failed else f', {g.failed} FAILED links'}")
    return g.failed == 0


F3 = unreal.CustomMaterialOutputType.CMOT_FLOAT3
F4 = unreal.CustomMaterialOutputType.CMOT_FLOAT4


def build_surface(white, force):
    path = f"{ROOT}/M_FpvAnimeSurface"
    mat, fresh = _material(path)
    if not fresh and not force:
        return True
    _usage(mat)
    g = Graph(mat)
    c = _custom(g, "FpvAnimeSurface", SURFACE_HLSL, F4, [
        ("WP", g.world_pos()), ("VN", g.vertex_normal()), ("LP", g.node("MaterialExpressionLocalPosition")),
        ("R", g.node("MaterialExpressionPerInstanceRandom")), ("ObjPos", g.node("MaterialExpressionObjectPositionWS")),
        ("Kind", g.sp("Kind", 0.0, "Anime")), ("Tint", g.mask(g.vp("Tint", (1, 1, 1), "Anime"), r=True, g=True, b=True)),
        ("UVm", g.node("MaterialExpressionTextureCoordinate")), ("UseUV", g.sp("UseUV", 0.0, "Anime")),
        ("Tile", g.sp("Tile", 300.0, "Anime")), ("Tex", _texobj(g, "Base_D", white)),
        ("PaletteSat", g.sp("PaletteSat", 1.08, "Look")), ("Crossings", g.sp("Crossings", 1.0, "Anime"))])
    gloss = g.mask(c, a=True)
    g.out(g.mask(c, r=True, g=True, b=True), MP.MP_BASE_COLOR)
    g.out(g.lerp(0.9, 0.3, gloss), MP.MP_ROUGHNESS)
    g.out(g.lerp(0.3, 0.6, gloss), MP.MP_SPECULAR)
    g.out(0.0, MP.MP_METALLIC)
    return _finish(mat, g, path)


def build_ground(white, force):
    path = f"{ROOT}/M_FpvAnimeGround"
    mat, fresh = _material(path)
    if not fresh and not force:
        return True
    ue.try_set(mat, "two_sided", True)
    _usage(mat)
    g = Graph(mat)
    v3 = lambda nm, d: g.mask(g.vp(nm, d, "Anime"), r=True, g=True, b=True)
    c = _custom(g, "FpvAnimeGround", GROUND_HLSL, F3, [
        ("WP", g.world_pos()), ("VN", g.vertex_normal()), ("VC", g.node("MaterialExpressionVertexColor")),
        ("UseVC", g.sp("UseVC", 0.0, "Anime")), ("ATint", v3("A_Tint", (1, 1, 1))), ("BTint", v3("B_Tint", (1, 1, 1))),
        ("CTint", v3("C_Tint", (1, 1, 1))), ("DTint", v3("D_Tint", (1, 1, 1))),
        ("DHeight", g.sp("D_HeightStart", 1.0e7, "Anime")), ("ATile", g.sp("A_Tile", 400.0, "Anime")),
        ("BTile", g.sp("B_Tile", 500.0, "Anime")), ("TexA", _texobj(g, "A_D", white)), ("TexB", _texobj(g, "B_D", white)),
        ("TexC", _texobj(g, "C_D", white)), ("TexD", _texobj(g, "D_D", white)),
        ("BLow", g.sp("B_Low", 0.4, "Anime")), ("BHigh", g.sp("B_High", 0.6, "Anime")),
        ("BAmount", g.sp("B_Amount", 0.8, "Anime")), ("CStart", g.sp("C_SlopeStart", 0.15, "Anime")),
        ("CEnd", g.sp("C_SlopeEnd", 0.25, "Anime")), ("CNoise", g.sp("C_SlopeNoise", 0.1, "Anime")),
        ("DBlend", g.sp("D_HeightBlend", 3000.0, "Anime")), ("DNoise", g.sp("D_HeightNoise", 4000.0, "Anime")),
        ("DSlopeMax", g.sp("D_SlopeMax", 0.35, "Anime")),
        ("PaletteSat", g.sp("PaletteSat", 1.08, "Look"))])
    g.out(c, MP.MP_BASE_COLOR)
    g.out(0.92, MP.MP_ROUGHNESS)
    g.out(0.0, MP.MP_METALLIC)
    return _finish(mat, g, path)


def build_foliage(white, force):
    path = f"{ROOT}/M_FpvAnimeFoliage"
    mat, fresh = _material(path)
    if not fresh and not force:
        return True
    ue.try_set(mat, "blend_mode", unreal.BlendMode.BLEND_MASKED)
    ue.try_set(mat, "two_sided", True)
    ue.try_set(mat, "opacity_mask_clip_value", 0.4)
    ue.try_set(mat, "max_world_position_offset_displacement", 60.0, quiet=True)
    _usage(mat)
    g = Graph(mat)
    d = g.tex("Base_D", white, "color")
    alpha = g.tex("Alpha", white, "color")  # WhiteSquareTexture is a colour texture: Masks sampler fails to compile
    rnd = g.node("MaterialExpressionPerInstanceRandom")
    c = _custom(g, "FpvAnimeFoliage", FOLIAGE_HLSL, F4, [
        ("R", rnd), ("TexC", (d, "RGB")), ("VN", g.vertex_normal()),
        ("Tint", g.mask(g.vp("Tint", (1, 1, 1), "Anime"), r=True, g=True, b=True)),
        ("Blossom", g.sp("Blossom", 1.0, "Anime")), ("PinkFraction", g.sp("PinkFraction", 0.08, "Look")),
        ("PaletteSat", g.sp("PaletteSat", 1.0, "Look"))])
    rgb = g.mask(c, r=True, g=True, b=True)
    g.out(rgb, MP.MP_BASE_COLOR)
    g.out(g.mul(g.mul(rgb, g.mask(c, a=True)), g.sp("BlossomGlow", 0.08, "Look")), MP.MP_EMISSIVE_COLOR)
    g.out(0.85, MP.MP_ROUGHNESS)
    g.out((alpha, "R"), MP.MP_OPACITY_MASK)
    # same wind as M_FpvFoliage (the parameters are copied from the original instance)
    wp = g.world_pos()
    obj = g.node("MaterialExpressionObjectPositionWS")
    weight = g.sat(g.div(g.mask(g.sub(wp, obj), b=True), g.sp("WindHeight", 800.0, "Wind")))
    weight = g.mul(weight, weight)
    t = g.node("MaterialExpressionTime")
    phase = g.add(g.add(g.mul(g.mask(wp, r=True), 0.0031), g.mul(g.mask(wp, g=True), 0.0023)),
                  g.mul(t, g.sp("WindSpeed", 1.3, "Wind")))
    sway = g.add(g.sine(phase), g.mul(g.sine(g.mul(phase, 2.7)), 0.35))
    amp = g.mul(g.mul(sway, weight), g.sp("WindAmount", 12.0, "Wind"))
    g.out(g.append(g.append(amp, g.mul(amp, 0.6)), 0.0), MP.MP_WORLD_POSITION_OFFSET)
    return _finish(mat, g, path)


def build_water(force):
    path = f"{ROOT}/M_FpvAnimeWater"
    mat, fresh = _material(path)
    if not fresh and not force:
        return True
    _usage(mat)
    g = Graph(mat)
    c = _custom(g, "FpvAnimeWater", WATER_HLSL, F3, [
        ("WP", g.world_pos()), ("CamPos", g.node("MaterialExpressionCameraPositionWS")),
        ("T", g.node("MaterialExpressionTime"))])
    g.out(c, MP.MP_BASE_COLOR)
    g.out(0.12, MP.MP_ROUGHNESS)
    g.out(0.6, MP.MP_SPECULAR)
    g.out(0.0, MP.MP_METALLIC)
    return _finish(mat, g, path)


def build_sky(force):
    path = f"{ROOT}/M_FpvAnimeSky"
    mat, fresh = _material(path)
    if not fresh and not force:
        return True
    unlit = ue.enum("MaterialShadingModel", "MSM_UNLIT", "MSM_Unlit")
    if unlit is not None:
        ue.try_set(mat, "shading_model", unlit)
    ue.try_set(mat, "two_sided", True)
    ue.try_set(mat, "is_sky", True)
    g = Graph(mat)
    c = _custom(g, "FpvAnimeSky", SKY_HLSL, F3, [
        ("WP", g.world_pos()), ("CamPos", g.node("MaterialExpressionCameraPositionWS")),
        ("T", g.node("MaterialExpressionTime")), ("Bright", g.sp("SkyBrightness", 3.0, "Anime")),
        ("Coverage", g.sp("CloudCoverage", 0.5, "Anime"))])
    g.out(c, MP.MP_EMISSIVE_COLOR)
    return _finish(mat, g, path)


# ----------------------------------------------------------------------------- stylized trees

TREE_HLSL = r"""
// vertex colour: R canopy (0 = trunk / branches), G cherry, B canopy occlusion (0 under / inside), A 1 broadleaf, 0.5 conifer
float h1 = frac(R * 13.137 + 0.171);
float h2 = frac(R * 71.93 + 0.413);
bool pink = VC.g > 0.5;
bool conifer = VC.a < 0.75;
float trunk = 1.0 - saturate(VC.r);
float occ = saturate(VC.b);
float3 n = normalize(VN + float3(0.0, 0.0, 1e-4));
float3 V = normalize(CamPos - WP);
float2 p = WP.xy / 110.0 + WP.z / 150.0;
float2 i = floor(p);
float2 f = frac(p);
f = f * f * (3.0 - 2.0 * f);
float na = frac(sin(dot(i, float2(127.1, 311.7))) * 43758.5453);
float nb = frac(sin(dot(i + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
float nc = frac(sin(dot(i + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float nd = frac(sin(dot(i + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float vn = lerp(lerp(na, nb, f.x), lerp(nc, nd, f.x), f.y);
float fw = max(length(fwidth(WP)), 0.5);
float clump = lerp(0.5, smoothstep(0.45, 0.6, vn + n.z * 0.35), 1.0 - smoothstep(20.0, 60.0, fw));
float3 dark = conifer ? lerp(float3(0.20, 0.36, 0.27), float3(0.26, 0.42, 0.28), h1) : lerp(float3(0.32, 0.48, 0.22), float3(0.42, 0.56, 0.24), h1);
float3 lite = conifer ? lerp(float3(0.34, 0.52, 0.36), float3(0.42, 0.58, 0.38), h1) : lerp(float3(0.52, 0.68, 0.32), float3(0.64, 0.76, 0.38), h1);
float3 c = lerp(dark, lite, clump);
c *= float3(1.0 + 0.08 * (h2 - 0.5), 1.0, 1.0 - 0.10 * (h2 - 0.5));
if (pink) c = lerp(float3(0.90, 0.72, 0.80), float3(0.97, 0.86, 0.90), clump);
c *= lerp(0.62, 1.0, occ);
c = lerp(c, float3(0.46, 0.36, 0.28), trunk);
float rim = pow(1.0 - saturate(dot(n, V)), 3.0) * (1.0 - trunk) * occ;
c = pow(saturate(c), 2.2);
float lc = dot(c, float3(0.2126, 0.7152, 0.0722));
return float4(max(lerp(float3(lc, lc, lc), c, PaletteSat), 0.0), rim);
"""

TREE_VARIANTS = ("Round", "Columnar", "Conifer", "Broad", "Bush", "Cherry")
TREE_MESH_VERSION = "atree5"


def _tree_variant_geometry(kind, seed=1):
    """Unreal cm, base at the origin. Returns V, N, C (RGBA), T. Colour: R canopy, G cherry, B occlusion, A 1 broadleaf /
    0.5 conifer. Canopies are clusters of ellipsoid lumps whose normals are bent toward the crown centre (big soft cel
    planes) plus visible trunk / branch cylinders."""
    import math
    import random
    rnd = random.Random(sum(ord(ch) * (k + 1) for k, ch in enumerate(kind)) ^ seed)
    V, N, C, T = [], [], [], []
    cherry = 1.0 if kind == "Cherry" else 0.0
    alpha = 0.5 if kind == "Conifer" else 1.0

    def tri(a, b, c, hint):
        ax, ay, az = V[a]; bx, by, bz = V[b]; cx, cy, cz = V[c]
        ux, uy, uz = bx - ax, by - ay, bz - az
        wx, wy, wz = cx - ax, cy - ay, cz - az
        nx, ny, nz = uy * wz - uz * wy, uz * wx - ux * wz, ux * wy - uy * wx
        mx = (ax + bx + cx) / 3 - hint[0]; my = (ay + by + cy) / 3 - hint[1]; mz = (az + bz + cz) / 3 - hint[2]
        T.append((a, b, c) if nx * mx + ny * my + nz * mz >= 0 else (a, c, b))

    def cyl(p0, p1, r0, r1, seg=7):
        dx, dy, dz = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
        ln = max(math.sqrt(dx * dx + dy * dy + dz * dz), 1e-3)
        ax = (dx / ln, dy / ln, dz / ln)
        ref = (0.0, 0.0, 1.0) if abs(ax[2]) < 0.9 else (1.0, 0.0, 0.0)
        e1 = (ax[1] * ref[2] - ax[2] * ref[1], ax[2] * ref[0] - ax[0] * ref[2], ax[0] * ref[1] - ax[1] * ref[0])
        l1 = math.sqrt(sum(v * v for v in e1)); e1 = tuple(v / l1 for v in e1)
        e2 = (ax[1] * e1[2] - ax[2] * e1[1], ax[2] * e1[0] - ax[0] * e1[2], ax[0] * e1[1] - ax[1] * e1[0])
        base = len(V)
        for k in range(seg):
            a = 2 * math.pi * k / seg
            d = tuple(math.cos(a) * e1[j] + math.sin(a) * e2[j] for j in range(3))
            for p, r in ((p0, r0), (p1, r1)):
                V.append(tuple(p[j] + d[j] * r for j in range(3)))
                N.append(d)
                C.append((0.0, cherry, 1.0, alpha))
        for k in range(seg):
            a0, a1 = base + 2 * k, base + 2 * ((k + 1) % seg)
            mid0 = tuple((V[a0][j] + V[a1][j]) * 0.5 for j in range(3))
            hint = tuple(p0[j] + ax[j] * sum((mid0[i] - p0[i]) * ax[i] for i in range(3)) for j in range(3))
            tri(a0, a1, a1 + 1, hint)
            tri(a0, a1 + 1, a0 + 1, hint)

    def lump(cx, cy, cz, r, zs, centre, bend=0.5, su=12, sv=8):
        base = len(V)
        for j in range(sv + 1):
            th = math.pi * j / sv
            for k in range(su):
                ph = 2 * math.pi * k / su + rnd.random() * 0.15
                lx, ly, lz = math.sin(th) * math.cos(ph), math.sin(th) * math.sin(ph), math.cos(th)
                jit = 1.0 + (rnd.random() - 0.5) * 0.12
                px, py, pz = cx + r * lx * jit, cy + r * ly * jit, cz + r * lz * zs * jit
                dx, dy, dz = px - centre[0], py - centre[1], (pz - centre[2]) * 1.2
                dl = max(math.sqrt(dx * dx + dy * dy + dz * dz), 1e-3)
                nx = (1 - bend) * lx + bend * dx / dl
                ny = (1 - bend) * ly + bend * dy / dl
                nz = (1 - bend) * lz + bend * dz / dl
                nl = max(math.sqrt(nx * nx + ny * ny + nz * nz), 1e-6)
                occ = max(0.0, min(1.0, 0.30 + 0.70 * (0.5 + 0.5 * nz / nl)))
                V.append((px, py, pz)); N.append((nx / nl, ny / nl, nz / nl)); C.append((1.0, cherry, occ, alpha))
        for j in range(sv):
            for k in range(su):
                a = base + j * su + k; b = base + j * su + (k + 1) % su
                if j > 0:
                    tri(a, b, b + su, (cx, cy, cz))
                if j < sv - 1:
                    tri(a, b + su, a + su, (cx, cy, cz))

    def cone(z0, z1, r0, r1, centre, seg=14, jag=0.16, phase=0.0):
        base = len(V)
        for z, r, top in ((z0, r0, 0), (z1, r1, 1)):
            for k in range(seg):
                a = 2 * math.pi * k / seg + phase
                rr = r * (1.0 + (jag * (1 if k % 2 else -1) if not top else 0.0))
                slope = (r0 - r1) / max(z1 - z0, 1.0)
                nx, ny, nz = math.cos(a), math.sin(a), slope
                nl = math.sqrt(nx * nx + ny * ny + nz * nz)
                V.append((rr * math.cos(a), rr * math.sin(a), z)); N.append((nx / nl, ny / nl, nz / nl))
                C.append((1.0, 0.0, 0.45 if not top else 1.0, alpha))
        for k in range(seg):
            a0, a1 = base + k, base + (k + 1) % seg
            tri(a0, a1, a1 + seg, (0.0, 0.0, (z0 + z1) * 0.5 - 1e4 * 0))
            tri(a0, a1 + seg, a0 + seg, (0.0, 0.0, (z0 + z1) * 0.5))
        # underside cap (dark)
        cb = len(V)
        V.append((0.0, 0.0, z0 + (z1 - z0) * 0.15)); N.append((0.0, 0.0, -1.0)); C.append((1.0, 0.0, 0.25, alpha))
        for k in range(seg):
            tri(base + k, base + (k + 1) % seg, cb, (0.0, 0.0, z0 + 1e4))

    if kind == "Round":
        cyl((0, 0, 0), (0, 0, 560), 30, 20)
        ctr = (0.0, 0.0, 720.0)
        lump(0, 0, 720, 280, 0.9, ctr)
        for k in range(6):
            a = 2 * math.pi * k / 6 + rnd.random() * 0.4
            px, py = 220 * math.cos(a), 220 * math.sin(a)
            cyl((0, 0, 430), (px * 0.7, py * 0.7, 620), 12, 6)
            lump(px, py, 620 + 120 * rnd.random(), 175 + 25 * rnd.random(), 0.85, ctr)
        for k in range(7):
            a = 2 * math.pi * k / 7 + 0.3
            lump(300 * math.cos(a), 300 * math.sin(a), 700 + 160 * rnd.random(), 105, 0.9, ctr)
        lump(20, -10, 930, 180, 0.85, ctr)
    elif kind == "Columnar":
        cyl((0, 0, 0), (0, 0, 520), 26, 16)
        ctr = (0.0, 0.0, 950.0)
        for j in range(6):
            z = 560 + j * 150
            r = 200 - abs(j - 2.2) * 25
            for k in range(3):
                a = 2 * math.pi * k / 3 + j * 0.9
                lump(70 * math.cos(a), 70 * math.sin(a), z + 40 * rnd.random(), r * 0.75, 1.1, ctr, bend=0.55, su=10, sv=7)
        lump(0, 0, 1420, 110, 1.2, ctr)
    elif kind == "Conifer":
        cyl((0, 0, 0), (0, 0, 1350), 26, 8)
        ctr = (0.0, 0.0, 700.0)
        tiers = 7
        for j in range(tiers):
            z0 = 180 + j * 165
            r0 = 340 - j * 42
            cone(z0, z0 + 330, r0, r0 * 0.18, ctr, phase=j * 0.4)
        cone(180 + tiers * 165, 180 + tiers * 165 + 260, 70, 2, ctr)
    elif kind == "Broad":
        cyl((0, 0, 0), (0, 0, 380), 38, 30)
        ctr = (0.0, 0.0, 640.0)
        for k in range(5):
            a = 2 * math.pi * k / 5 + 0.2
            cyl((0, 0, 360), (260 * math.cos(a), 260 * math.sin(a), 600), 16, 7)
        lump(0, 0, 700, 260, 0.7, ctr)
        for k in range(8):
            a = 2 * math.pi * k / 8 + rnd.random() * 0.3
            rr = 300 + 90 * rnd.random()
            lump(rr * math.cos(a), rr * math.sin(a), 600 + 110 * rnd.random(), 200 + 30 * rnd.random(), 0.7, ctr)
        for k in range(4):
            a = 2 * math.pi * k / 4 + 0.7
            lump(150 * math.cos(a), 150 * math.sin(a), 820, 180, 0.75, ctr)
    elif kind == "Bush":
        ctr = (0.0, 0.0, 90.0)
        lump(0, 0, 110, 120, 0.85, ctr)
        for k in range(4):
            a = 2 * math.pi * k / 4 + 0.5
            lump(90 * math.cos(a), 90 * math.sin(a), 80 + 30 * rnd.random(), 85 + 15 * rnd.random(), 0.85, ctr)
        lump(10, 10, 190, 80, 0.9, ctr)
    else:  # Cherry: low wide spread, visible branches
        cyl((0, 0, 0), (0, 0, 300), 34, 26)
        ctr = (0.0, 0.0, 560.0)
        for k in range(6):
            a = 2 * math.pi * k / 6 + 0.3
            cyl((0, 0, 280), (330 * math.cos(a), 330 * math.sin(a), 520), 14, 5)
        for k in range(10):
            a = 2 * math.pi * k / 10 + rnd.random() * 0.3
            rr = 180 + 260 * rnd.random()
            lump(rr * math.cos(a), rr * math.sin(a), 480 + 170 * rnd.random(), 160 + 40 * rnd.random(), 0.65, ctr)
        lump(0, 0, 640, 220, 0.6, ctr)
    return V, N, C, T


def _import_generated_mesh(name, V, N, C, T, material, version):
    import os
    from . import assets, geom
    project = str(unreal.Paths.project_dir())
    work = os.path.join(project, "Intermediate", "FpvMaps")
    os.makedirs(work, exist_ok=True)
    axis = assets.calibrate_axes(work)
    target = f"{ROOT}/{name}"
    folder = f"{ROOT}/Trees/{name}"
    for m in ue.find_assets(folder, unreal.StaticMesh):
        ue.delete(m.get_path_name().split(".")[0])
    P, NN, UV, I, COL = [], [], [], [], []
    for (x, y, z) in V:
        P.extend(axis.to_gltf(x, y, z))
    for (x, y, z) in N:
        NN.extend(axis.dir_to_gltf(x, y, z))
    for _ in V:
        UV.extend((0.0, 0.0))
    for c in C:
        COL.extend(c)
    flip = axis.flips_handedness()
    for a, b, c in T:
        I.extend((a, c, b) if flip else (a, b, c))
    glb = os.path.join(work, "generated", "anime", f"{name}.glb")
    os.makedirs(os.path.dirname(glb), exist_ok=True)
    geom.write_glb(glb, P, NN, UV, I, name, colors=COL)
    imported, _ = assets.import_mesh_file(glb, folder)
    if imported is None:
        ue.error(f"anime mesh import failed: {name}")
        return False
    if ue.load(target) is not None:
        ue.delete(target)
    try:
        unreal.EditorAssetLibrary.rename_asset(imported.get_path_name().split(".")[0], target)
    except Exception as e:
        ue.error(f"could not move {name} to {target}: {e}")
        return False
    mesh = ue.load(target)
    if mesh is None:
        return False
    assets.enable_nanite(mesh)
    assets.no_collision(mesh)
    try:
        mesh.set_material(0, material)
    except Exception as e:
        ue.warn(f"{name} set_material failed: {e}")
    ue.stamp(mesh, version)
    ue.save(mesh)
    ue.log(f"anime mesh {target}: {len(V)} verts, {len(T)} tris")
    return True


def build_tree_mesh(material, force):
    """SM_FpvAnimeTree_<Variant> for the runtime tree swap (variant picked per instance / per map biome in C++)."""
    ok = True
    for kind in TREE_VARIANTS:
        name = f"SM_FpvAnimeTree_{kind}"
        mesh = ue.load(f"{ROOT}/{name}")
        if mesh is not None and ue.version_ok(mesh, TREE_MESH_VERSION) and not force:
            continue
        V, N, C, T = _tree_variant_geometry(kind)
        ok = _import_generated_mesh(name, V, N, C, T, material, TREE_MESH_VERSION) and ok
    return ok


def build_tree(force):
    path = f"{ROOT}/M_FpvAnimeTree"
    mat, fresh = _material(path)
    ok = True
    if fresh or force:
        _usage(mat)
        g = Graph(mat)
        vc = g.node("MaterialExpressionVertexColor")
        c = _custom(g, "FpvAnimeTree", TREE_HLSL, F4, [
            ("R", g.node("MaterialExpressionPerInstanceRandom")), ("VC", g.append((vc, ""), (vc, "A"))),
            ("VN", g.vertex_normal()), ("WP", g.world_pos()), ("CamPos", g.node("MaterialExpressionCameraPositionWS")),
            ("PaletteSat", g.sp("PaletteSat", 1.05, "Look"))])
        rgb = g.mask(c, r=True, g=True, b=True)
        g.out(rgb, MP.MP_BASE_COLOR)
        g.out(g.mul(g.mul(rgb, g.mask(c, a=True)), g.sp("RimGlow", 0.3, "Look")), MP.MP_EMISSIVE_COLOR)
        g.out(0.9, MP.MP_ROUGHNESS)
        g.out(0.0, MP.MP_METALLIC)
        ok = _finish(mat, g, path)
    return build_tree_mesh(ue.load(path), force or fresh) and ok


def build(force=False):
    white = ue.load(WHITE)
    if white is None:
        ue.error(f"{WHITE} not found")
        return False
    ok = True
    for label, fn in (("surface", lambda: build_surface(white, force)), ("ground", lambda: build_ground(white, force)),
                      ("foliage", lambda: build_foliage(white, force)), ("water", lambda: build_water(force)),
                      ("sky", lambda: build_sky(force)), ("tree", lambda: build_tree(force))):
        try:
            ok &= bool(fn())
        except Exception:
            ue.log_exception(f"anime {label} material")
            ok = False
    return ok
