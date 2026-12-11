"""Anime world materials: painted sky, pastel procedural facades, cel-friendly ground / foliage / water.

Built by Tools/build_anime.py into /Game/Rendering/Anime. They are separate masters (the realistic masters are not
touched): when Render Style = Anime, UFpvDisplaySubsystem swaps every mesh slot whose material derives from
M_FpvTriplanar / M_FpvProp / M_FpvTerrain(VC) / M_FpvFoliage / M_FpvWater to a dynamic instance of the matching
anime master (copying Tint / textures / tiling, and picking the facade "Kind" from the kit material name), spawns
the painted sky dome, and moves the sun to a warm afternoon. Switching back restores the original materials.
So no map rebuild is needed, and the anime masters are cheaper than the realistic ones (one texture fetch, no
normal maps).

v4 art direction (Initial D / Shinkai street reference): muted, slightly dusty pastels, realistic window
proportions (floors ~3.3-3.7 m, bays 3-4 m), pale blue-grey curtain walls, grey asphalt, grey-tile / muted-brick
pavement, natural greens, ~8% soft cherry pink. Detail collapses to a matching average colour at range so a big
city never gets busy. Tuning knobs ("Look" group): PaletteSat on every master, PinkFraction + BlossomGlow
(foliage), PinkFraction + RimGlow (tree).

M_FpvAnimeSurface  Kind: 0 generic (flattened texture colour), 1 facade (palette per building; punched windows with
                   frames / mullions / curtains, shutters, ribbon windows, balconies, AC units, storefronts with
                   awnings; roofs with parapets and units), 2 road, 3 roof, 4 foliage, 5 glass tower (curtain wall),
                   6 bark. Building size from screen-space derivatives of local vs world position; palette from
                   PerInstanceRandom.
M_FpvAnimeGround   VC (real-city) mode: grey tile / muted brick pavement, natural grass, sand, dry grass.
                   Natural mode: each layer's average texture colour (high mip) x tint.
M_FpvAnimeFoliage  natural greens per instance, PinkFraction soft cherry pink.
M_FpvAnimeWater    muted blue with a sky fresnel and soft ripple highlights.
M_FpvAnimeSky      unlit "Is Sky" dome: gradient + two-tone cumulus (unchanged since v2).
M_FpvAnimeTree / SM_FpvAnimeTree  stylized round tree for the runtime tree swap.
"""
import unreal

from . import ue
from .materials import Graph, MEL, MP

ROOT = "/Game/Rendering/Anime"
VERSION = 4
WHITE = "/Engine/EngineResources/WhiteSquareTexture"

SURFACE_HLSL = r"""
float3 n = normalize(VN + float3(0.0, 0.0, 1e-4));
float3 dWx = ddx(WP); float3 dWy = ddy(WP);
float3 dLx = ddx(LP); float3 dLy = ddy(LP);
float fw = max(max(length(dWx), length(dWy)), 0.5);
float aa = fw * 0.75;
// world cm per local cm: along Z on walls, along local X / Y on top faces (2x2 solve)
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

float rr = frac(R + frac(sin(dot(ObjPos.xy, float2(0.0137, 0.0191))) * 43758.5453));
float h1 = frac(rr * 13.137 + 0.171);
float h2 = frac(rr * 71.93 + 0.413);
float h3 = frac(rr * 191.71 + 0.737);
float h4 = frac(rr * 457.3 + 0.291);
float3 tn = Tint / max(max(Tint.r, max(Tint.g, Tint.b)), 0.05);
float3 c = float3(0.8, 0.8, 0.8);
float gloss = 0.0;
bool top = n.z > 0.7;
bool bottom = n.z < -0.7;

// v4 palette: muted, slightly dusty street colours (sRGB, converted to linear at the end).
if ((Kind > 0.5 && Kind < 1.5) || (Kind > 4.5 && Kind < 5.5))
{
    bool tower = Kind > 4.5;
    float H = 100.0 * sz;
    float hz = (LP.z + 50.0) * sz;
    if (top)
    {
        c = h2 < 0.4 ? float3(0.62, 0.62, 0.61) : (h2 < 0.7 ? float3(0.52, 0.55, 0.54) : float3(0.68, 0.64, 0.58));
        float2 ed = (50.0 - abs(LP.xy)) * float2(sx, sy);
        float parapet = 1.0 - smoothstep(35.0 - aa, 35.0 + aa, min(ed.x, ed.y));
        c = lerp(c, float3(0.80, 0.79, 0.77), parapet);
        float2 gq = WP.xy / 450.0;
        float2 gi = floor(gq);
        float2 gf = frac(gq) * 450.0;
        float gh = frac(sin(dot(gi, float2(12.9898, 78.233)) + rr * 31.0) * 43758.5453);
        float2 bd = abs(gf - 225.0) - float2(90.0 + 60.0 * frac(gh * 7.0), 70.0 + 50.0 * frac(gh * 13.0));
        float sbd = max(bd.x, bd.y);
        float unit = (1.0 - smoothstep(-aa, aa, sbd)) * step(gh, 0.18) * (1.0 - parapet);
        float unitTop = 1.0 - smoothstep(-aa, aa, sbd + 10.0);
        c = lerp(c, lerp(float3(0.46, 0.47, 0.49), float3(0.82, 0.82, 0.81), unitTop), unit);
        float tank = (1.0 - smoothstep(110.0 - aa, 110.0 + aa, length(gf - 225.0))) * step(0.95, gh) * (1.0 - parapet);
        c = lerp(c, float3(0.56, 0.48, 0.42), tank);
        c = lerp(lerp(c, float3(0.62, 0.62, 0.61), 0.5), c, 1.0 - smoothstep(15.0, 40.0, fw));
    }
    else if (bottom)
    {
        c = float3(0.30, 0.30, 0.31);
    }
    else
    {
        float3 t = normalize(float3(-n.y, n.x, 0.0) + float3(1e-5, 0.0, 0.0));
        float u = dot(WP.xy, t.xy);
        if (tower)
        {
            // curtain wall: pale blue-grey / white glass, thin light mullions, low-frequency sky reflection
            float floorH = 380.0;
            float bay = 150.0;
            float3 g0 = h1 < 0.55 ? float3(0.70, 0.76, 0.82) : (h1 < 0.82 ? float3(0.80, 0.83, 0.86) : float3(0.52, 0.58, 0.64));
            float up = saturate(hz / max(H, 1.0));
            float3 glass = lerp(g0 * 0.92, min(g0 * 1.06 + 0.04, 0.95), up);
            glass *= 0.975 + 0.04 * sin(u / 1900.0 + hz / 2600.0 + h4 * 6.2832);
            float2 cg = float2(u / bay, hz / floorH);
            float2 ff = frac(cg) * float2(bay, floorH);
            float mull = 1.0 - smoothstep(-aa, aa, min(min(ff.x, bay - ff.x), min(ff.y, floorH - ff.y)) - 3.0);
            float spandrel = 1.0 - smoothstep(-aa, aa, ff.y - 50.0);
            float3 mullC = float3(0.84, 0.86, 0.88);
            float3 spanC = g0 * 0.88;
            float dT = 1.0 - smoothstep(3.0, 9.0, fw);
            float3 nearC = lerp(lerp(glass, spanC, spandrel), mullC, mull);
            c = lerp(lerp(glass, mullC, 0.10), nearC, dT);
            gloss = 0.7 * (1.0 - mull * dT);
        }
        else
        {
            float pk = floor(h1 * 10.0);
            float3 wall = pk < 1.0 ? float3(0.90, 0.86, 0.76) :      // cream
                          pk < 2.0 ? float3(0.78, 0.85, 0.79) :      // pale mint
                          pk < 3.0 ? float3(0.76, 0.80, 0.84) :      // light blue-grey
                          pk < 4.0 ? float3(0.88, 0.77, 0.71) :      // soft salmon
                          pk < 5.0 ? float3(0.87, 0.86, 0.83) :      // off-white concrete
                          pk < 6.0 ? float3(0.71, 0.68, 0.63) :      // warm grey tile
                          pk < 7.0 ? float3(0.57, 0.47, 0.39) :      // brown siding
                          pk < 8.0 ? float3(0.67, 0.50, 0.44) :      // muted brick
                          pk < 9.0 ? float3(0.90, 0.87, 0.73) :      // pale yellow
                                     float3(0.67, 0.67, 0.66);       // grey concrete
            wall = lerp(wall, saturate(tn * 0.85), 0.10) * (0.95 + 0.08 * h4);
            float near = 1.0 - smoothstep(2.0, 6.0, fw);
            if (pk > 5.5 && pk < 6.5) wall *= 1.0 - 0.07 * step(frac(hz / 18.0), 0.14) * near;   // siding
            if (pk > 4.5 && pk < 5.5) wall *= 1.0 - 0.05 * saturate(step(frac(hz / 30.0), 0.06) + step(frac(u / 30.0), 0.06)) * near;   // tile joints
            bool tall = H > 4500.0;
            float floorH = tall ? 370.0 : lerp(330.0, 360.0, h2);
            float bay = tall ? lerp(320.0, 380.0, h3) : lerp(300.0, 400.0, h3);
            float detail = 1.0 - smoothstep(floorH * 0.025, floorH * 0.07, fw);   // ~90..250 m at 1080p
            float style = floor(frac(rr * 5.17 + 0.3) * 4.0);   // 0 punched, 1 shutters, 2 ribbon, 3 balconies
            if (tall && style > 2.5) style = 0.0;
            float ribbon = (style > 1.5 && style < 2.5) ? 1.0 : 0.0;
            float2 whs = ribbon > 0.5 ? float2(bay * 0.5 - 14.0, floorH * 0.22) : float2(bay * lerp(0.26, 0.33, h2), floorH * lerp(0.26, 0.30, h4));
            float winFrac = (4.0 * whs.x * whs.y) / (bay * floorH);
            float3 avgWin = float3(0.44, 0.48, 0.53);
            float3 farC = lerp(wall, avgWin, winFrac * 0.75);
            float ground = H > 800.0 ? 430.0 : 0.0;
            float3 col = wall;
            if (hz < ground)
            {
                float bayS = bay * 1.5;
                float fx = frac(u / bayS) * bayS;
                float3 awn = h3 < 0.2 ? float3(0.70, 0.30, 0.28) : (h3 < 0.45 ? float3(0.40, 0.50, 0.45) : (h3 < 0.7 ? float3(0.42, 0.48, 0.58) : float3(0.84, 0.82, 0.76)));
                float stripe = step(0.5, frac(u / 60.0)) * step(h4, 0.4);
                float awning = smoothstep(310.0 - aa, 310.0 + aa, hz) * (1.0 - smoothstep(370.0 - aa, 370.0 + aa, hz));
                float shop = (1.0 - smoothstep(-aa, aa, abs(fx - bayS * 0.5) - bayS * 0.40))
                           * smoothstep(40.0 - aa, 40.0 + aa, hz) * (1.0 - smoothstep(290.0 - aa, 290.0 + aa, hz));
                float3 shopGlass = lerp(float3(0.22, 0.24, 0.26), float3(0.60, 0.66, 0.72), saturate((hz - 40.0) / 250.0));
                col = lerp(wall * 0.93, shopGlass, shop);
                col = lerp(col, lerp(awn, float3(0.92, 0.91, 0.88), stripe * 0.8), awning);
                gloss = shop * 0.6;
                farC = lerp(wall * 0.93, shopGlass * 0.8, 0.45);
            }
            else
            {
                float2 cg = float2(u / bay, (hz - ground) / floorH);
                float2 fc = frac(cg) * float2(bay, floorH);
                float ch = frac(sin(dot(floor(cg), float2(12.9898, 78.233)) + rr * 43.0) * 43758.5453);
                float2 wc = float2(bay * 0.5, floorH * 0.52);
                float2 dw = abs(fc - wc) - whs;
                float sdw = max(dw.x, dw.y);
                float win = 1.0 - smoothstep(-aa, aa, sdw);
                float frm = saturate((1.0 - smoothstep(-aa, aa, sdw - 6.0)) - win);
                float gy = saturate((fc.y - (wc.y - whs.y)) / (2.0 * whs.y));
                // glass: dark interior low, pale sky reflection high; per-window mix kept gentle (no speckle at range)
                float3 glass = lerp(float3(0.22, 0.24, 0.27), float3(0.66, 0.73, 0.80), saturate(gy * 0.9 + (ch - 0.5) * 0.4));
                if (ch > 0.86) glass = lerp(glass, float3(0.86, 0.84, 0.78), step(gy, 0.6));   // curtains
                float3 frameC = h4 > 0.5 ? float3(0.90, 0.90, 0.88) : float3(0.34, 0.34, 0.35);
                float midM = (1.0 - smoothstep(-aa, aa, abs(fc.x - wc.x) - 2.5)) * step(whs.x, 140.0) * (1.0 - ribbon);
                float tranM = (1.0 - smoothstep(-aa, aa, abs(fc.y - (wc.y + whs.y * 0.45)) - 2.5)) * step(style, 0.5);
                float3 w2 = wall * (1.0 - 0.06 * (1.0 - smoothstep(-aa, aa, abs(fc.y - (wc.y - whs.y - 8.0)) - 4.0)) * step(abs(fc.x - wc.x), whs.x + 8.0));   // sill shadow
                if (style > 0.5 && style < 1.5)
                {
                    float2 ds = abs(fc - wc) - float2(whs.x + bay * 0.11, whs.y);
                    float shut = (1.0 - smoothstep(-aa, aa, max(ds.x, ds.y))) * saturate(1.0 - win - frm);
                    float3 sc = h3 < 0.33 ? float3(0.52, 0.58, 0.53) : (h3 < 0.66 ? float3(0.86, 0.86, 0.84) : float3(0.50, 0.41, 0.33));
                    sc *= 0.94 + 0.08 * step(0.5, frac(fc.y / 11.0)) * near;
                    w2 = lerp(w2, sc, shut);
                }
                col = lerp(w2, frameC, frm);
                col = lerp(col, glass, win);
                col = lerp(col, frameC, saturate(midM + tranM) * win);
                gloss = win * 0.7;
                if (style > 2.5)
                {
                    float span = 1.0 - smoothstep(-aa, aa, abs(fc.x - wc.x) - bay * 0.46);
                    float slab = (1.0 - smoothstep(-aa, aa, abs(fc.y - 12.0) - 12.0)) * span;
                    float railZone = smoothstep(24.0 - aa, 24.0 + aa, fc.y) * (1.0 - smoothstep(112.0 - aa, 112.0 + aa, fc.y)) * span;
                    float bars = step(frac(fc.x / 12.0), 0.25) * near;
                    float topRail = 1.0 - smoothstep(-aa, aa, abs(fc.y - 106.0) - 4.0);
                    col = lerp(col, float3(0.86, 0.86, 0.84), slab);
                    col = lerp(col, float3(0.40, 0.42, 0.44), saturate(max(bars * 0.7, topRail)) * railZone);
                    gloss *= 1.0 - railZone;
                }
                float2 acp = float2(wc.x + whs.x * 0.55, wc.y - whs.y - 34.0);
                float2 ac = abs(fc - acp) - float2(36.0, 24.0);
                float acm = (1.0 - smoothstep(-aa, aa, max(ac.x, ac.y))) * step(ch, 0.12) * (1.0 - ribbon);
                col = lerp(col, float3(0.84, 0.84, 0.83), acm);
                col = lerp(col, wall * 1.05 + 0.03, smoothstep(H - 70.0 - aa, H - 70.0 + aa, hz));
            }
            c = lerp(farC, col, detail);
            gloss *= detail;
        }
    }
}
else if (Kind > 1.5 && Kind < 2.5)
{
    float3 asphalt = float3(0.40, 0.40, 0.42) * (0.97 + 0.06 * h1);
    c = asphalt;
    if (top)
    {
        bool alongX = sx >= sy;
        float along = alongX ? LP.x * sx : LP.y * sy;
        float across = alongX ? LP.y * sy : LP.x * sx;
        float len = 100.0 * (alongX ? sx : sy);
        float wid = 100.0 * (alongX ? sy : sx);
        float m = 0.0;
        if (wid > 550.0 && len > 600.0)
        {
            float dash = step(frac(along / 900.0), 0.5);
            m = max(m, (1.0 - smoothstep(-aa, aa, abs(across) - 8.0)) * dash);
            m = max(m, 1.0 - smoothstep(-aa, aa, abs(abs(across) - (wid * 0.5 - 40.0)) - 6.0));
            if (wid > 1300.0) m = max(m, (1.0 - smoothstep(-aa, aa, abs(abs(across) - wid * 0.25) - 6.0)) * dash);
            float endD = len * 0.5 - abs(along);
            float zz = smoothstep(150.0 - aa, 150.0 + aa, endD) * (1.0 - smoothstep(450.0 - aa, 450.0 + aa, endD));
            m = max(m, zz * step(frac(across / 90.0), 0.5) * step(abs(across), wid * 0.5 - 60.0) * step(1800.0, len));
        }
        m *= 1.0 - smoothstep(20.0, 50.0, fw);
        c = lerp(asphalt, float3(0.92, 0.92, 0.90), m);
    }
    else
    {
        c = float3(0.66, 0.66, 0.64);
    }
}
else if (Kind > 2.5 && Kind < 3.5)
{
    float3 rp = h1 < 0.3 ? float3(0.56, 0.56, 0.55) : (h1 < 0.5 ? float3(0.44, 0.49, 0.47) : (h1 < 0.7 ? float3(0.52, 0.45, 0.40) : (h1 < 0.85 ? float3(0.62, 0.46, 0.40) : float3(0.72, 0.71, 0.68))));
    c = lerp(rp, saturate(tn * 0.8), 0.10);
    c *= 0.96 + 0.04 * step(0.5, frac(dot(WP.xy, float2(0.7071, 0.7071)) / 40.0)) * (1.0 - smoothstep(8.0, 20.0, fw));
}
else if (Kind > 3.5 && Kind < 4.5)
{
    c = lerp(float3(0.30, 0.42, 0.22), float3(0.46, 0.56, 0.30), h1);
    c *= 0.88 + 0.18 * saturate(n.z * 0.5 + 0.5);
}
else if (Kind > 5.5)
{
    c = lerp(float3(0.42, 0.34, 0.27), saturate(tn * 0.6), 0.3);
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
float steep = 1.0 - n.z;
float2 uvA = WP.xy / max(ATile, 1.0);
float2 uvB = WP.xy / max(BTile, 1.0);
float3 avgA = Texture2DSampleLevel(TexA, TexASampler, uvA, 10.0).rgb * ATint;
float3 avgB = Texture2DSampleLevel(TexB, TexBSampler, uvB, 10.0).rgb * BTint;
float lA = dot(Texture2DSample(TexA, TexASampler, uvA).rgb, float3(0.3, 0.59, 0.11));
float3 col;
if (UseVC > 0.5)
{
    // pavement: grey 60 cm tiles, muted red brick in some districts; joints only up close
    float near = 1.0 - smoothstep(3.0, 9.0, fw);
    bool brickD = vn > 0.62;
    float2 sz2 = brickD ? float2(40.0, 20.0) : float2(60.0, 60.0);
    float2 bq = WP.xy / sz2;
    if (brickD) bq.x += 0.5 * step(0.5, frac(bq.y * 0.5));
    float2 bf = frac(bq) * sz2;
    float joint = 1.0 - smoothstep(-aa, aa, min(min(bf.x, sz2.x - bf.x), min(bf.y, sz2.y - bf.y)) - 1.0);
    float bh = frac(sin(dot(floor(bq), float2(12.9898, 78.233))) * 43758.5453);
    float3 base = brickD ? float3(0.62, 0.46, 0.41) : float3(0.68, 0.67, 0.64);
    float3 tileC = base * (0.95 + 0.07 * bh);
    float3 pave = lerp(base, lerp(tileC, base * 0.82, joint), near);
    float g = saturate(1.0 - VC.r);
    float s = saturate(1.0 - VC.g);
    float d = saturate(1.0 - VC.b);
    float3 grassV = lerp(float3(0.38, 0.49, 0.27), float3(0.46, 0.55, 0.31), step(0.55, vn));
    col = lerp(pave, lerp(grassV, float3(0.66, 0.62, 0.46), saturate(d * 2.0)), saturate(g + d));
    col = lerp(col, float3(0.82, 0.77, 0.64), s);
    col = pow(saturate(col), 2.2);   // sRGB palette -> linear
}
else
{
    float la = dot(avgA, float3(0.3, 0.59, 0.11));
    float lb = dot(avgB, float3(0.3, 0.59, 0.11));
    float3 a = saturate(lerp(float3(la, la, la), avgA, 1.1)) * (0.95 + 0.1 * step(0.5, frac(vn * 3.0)));
    float3 b = saturate(lerp(float3(lb, lb, lb), avgB, 1.1));
    float3 rock = lerp(float3(0.50, 0.50, 0.52), CTint * 0.6, 0.3);
    col = lerp(a, b, step(0.55, vn));
    col = lerp(col, rock, smoothstep(0.30, 0.36, steep));
    float dm = smoothstep(DHeight, DHeight + 800.0, WP.z + (vn - 0.5) * 3000.0) * (1.0 - smoothstep(0.35, 0.45, steep));
    col = lerp(col, float3(0.92, 0.94, 0.97) * DTint, dm);
    col *= 0.93 + 0.14 * saturate(lA * 1.5) * (1.0 - smoothstep(2.0, 8.0, fw));
}
float lc = dot(col, float3(0.2126, 0.7152, 0.0722));
return max(lerp(float3(lc, lc, lc), col, PaletteSat), 0.0);
"""

FOLIAGE_HLSL = r"""
float h1 = frac(R * 13.137 + 0.171);
float3 c = lerp(float3(0.28, 0.40, 0.20), float3(0.46, 0.56, 0.30), h1);
float l = dot(TexC, float3(0.299, 0.587, 0.114));
c *= 0.80 + 0.45 * saturate(l * 1.6);
c *= 0.88 + 0.18 * saturate(VN.z * 0.5 + 0.5);
float3 tn = Tint / max(max(Tint.r, max(Tint.g, Tint.b)), 0.05);
c = lerp(c, c * tn, 0.3);
float bloom = (Blossom > 0.5 && frac(R * 7.77 + 0.31) > 1.0 - PinkFraction) ? 1.0 : 0.0;
c = lerp(c, lerp(float3(0.90, 0.74, 0.80), float3(0.96, 0.86, 0.89), saturate(l * 1.5)), bloom);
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
        ("PaletteSat", g.sp("PaletteSat", 1.0, "Look"))])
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
        ("PaletteSat", g.sp("PaletteSat", 1.0, "Look"))])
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
    alpha = g.tex("Alpha", white, "masks")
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
float h1 = frac(R * 13.137 + 0.171);
bool pink = frac(R * 7.77 + 0.31) > 1.0 - PinkFraction;
float trunk = 1.0 - saturate(VC.r);
float3 n = normalize(VN + float3(0.0, 0.0, 1e-4));
float3 V = normalize(CamPos - WP);
float2 p = WP.xy / 170.0 + WP.z / 240.0;
float2 i = floor(p);
float2 f = frac(p);
f = f * f * (3.0 - 2.0 * f);
float na = frac(sin(dot(i, float2(127.1, 311.7))) * 43758.5453);
float nb = frac(sin(dot(i + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
float nc = frac(sin(dot(i + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float nd = frac(sin(dot(i + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float vn = lerp(lerp(na, nb, f.x), lerp(nc, nd, f.x), f.y);
float clump = step(0.55, vn + n.z * 0.3);
float3 c = lerp(lerp(float3(0.24, 0.36, 0.18), float3(0.32, 0.44, 0.22), h1),
                lerp(float3(0.38, 0.48, 0.26), float3(0.48, 0.57, 0.31), h1), clump);
if (pink) c = lerp(float3(0.88, 0.72, 0.78), float3(0.95, 0.85, 0.88), clump);
c = lerp(c, float3(0.40, 0.32, 0.26), trunk);
float rim = pow(1.0 - saturate(dot(n, V)), 3.0) * (1.0 - trunk);
c = pow(saturate(c), 2.2);
float lc = dot(c, float3(0.2126, 0.7152, 0.0722));
return float4(max(lerp(float3(lc, lc, lc), c, PaletteSat), 0.0), rim);
"""

TREE_MESH = f"{ROOT}/SM_FpvAnimeTree"
TREE_MESH_VERSION = "atree1"


def _tree_geometry():
    """Unreal cm, base at the origin: trunk cylinder (colour R=0) + 7-lump canopy (R=1) whose normals are bent
    toward the canopy centre so it shades as one soft blob. ~1100 cm tall, ~410 cm canopy radius."""
    import math
    V, N, C, T = [], [], [], []

    def tri(a, b, c, outward_hint):
        ax, ay, az = V[a]; bx, by, bz = V[b]; cx, cy, cz = V[c]
        ux, uy, uz = bx - ax, by - ay, bz - az
        wx, wy, wz = cx - ax, cy - ay, cz - az
        nx, ny, nz = uy * wz - uz * wy, uz * wx - ux * wz, ux * wy - uy * wx
        mx, my, mz = (ax + bx + cx) / 3 - outward_hint[0], (ay + by + cy) / 3 - outward_hint[1], (az + bz + cz) / 3 - outward_hint[2]
        T.append((a, b, c) if nx * mx + ny * my + nz * mz >= 0 else (a, c, b))

    # trunk
    seg, r0, r1, h = 8, 34.0, 22.0, 640.0
    base = len(V)
    for k in range(seg):
        a = 2 * math.pi * k / seg
        for z, r in ((0.0, r0), (h, r1)):
            V.append((r * math.cos(a), r * math.sin(a), z))
            N.append((math.cos(a), math.sin(a), 0.0))
            C.append((0.0, 0.0, 0.0, 1.0))
    for k in range(seg):
        a0, a1 = base + 2 * k, base + 2 * ((k + 1) % seg)
        tri(a0, a1, a1 + 1, (0.0, 0.0, V[a0][2]))
        tri(a0, a1 + 1, a0 + 1, (0.0, 0.0, V[a0][2]))

    centre = (0.0, 0.0, 720.0)
    lumps = [((0.0, 0.0, 720.0), 300.0), ((10.0, 30.0, 930.0), 200.0)]
    for k in range(5):
        a = 2 * math.pi * k / 5 + 0.4
        lumps.append(((215.0 * math.cos(a), 215.0 * math.sin(a), 640.0 + 60.0 * (k % 2)), 190.0 + 15.0 * (k % 3)))
    su, sv = 12, 8
    for (cx, cy, cz), r in lumps:
        base = len(V)
        for j in range(sv + 1):
            th = math.pi * j / sv
            for k in range(su):
                ph = 2 * math.pi * k / su
                lx, ly, lz = math.sin(th) * math.cos(ph), math.sin(th) * math.sin(ph), math.cos(th)
                px, py, pz = cx + r * lx, cy + r * ly, cz + r * lz * 0.85
                dx, dy, dz = px - centre[0], py - centre[1], pz - centre[2]
                dl = max(math.sqrt(dx * dx + dy * dy + dz * dz), 1e-3)
                nx, ny, nz = 0.35 * lx + 0.65 * dx / dl, 0.35 * ly + 0.65 * dy / dl, 0.35 * lz + 0.65 * dz / dl
                nl = max(math.sqrt(nx * nx + ny * ny + nz * nz), 1e-6)
                V.append((px, py, pz))
                N.append((nx / nl, ny / nl, nz / nl))
                C.append((1.0, 1.0, 1.0, 1.0))
        for j in range(sv):
            for k in range(su):
                a = base + j * su + k
                b = base + j * su + (k + 1) % su
                c2 = a + su
                d = b + su
                if j > 0:
                    tri(a, b, d, (cx, cy, cz))
                if j < sv - 1:
                    tri(a, d, c2, (cx, cy, cz))
    return V, N, C, T


def build_tree_mesh(material, force):
    """Static mesh for the anime tree swap; imported through glTF like every generated mesh in the repo."""
    import os
    from . import assets, geom
    mesh = ue.load(TREE_MESH)
    if mesh is not None and ue.version_ok(mesh, TREE_MESH_VERSION) and not force:
        return True
    project = str(unreal.Paths.project_dir())
    work = os.path.join(project, "Intermediate", "FpvMaps")
    os.makedirs(work, exist_ok=True)
    axis = assets.calibrate_axes(work)
    folder = f"{ROOT}/Trees"
    for m in ue.find_assets(folder, unreal.StaticMesh):
        ue.delete(m.get_path_name().split(".")[0])
    V, N, C, T = _tree_geometry()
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
    glb = os.path.join(work, "generated", "anime", "SM_FpvAnimeTree.glb")
    os.makedirs(os.path.dirname(glb), exist_ok=True)
    geom.write_glb(glb, P, NN, UV, I, "SM_FpvAnimeTree", colors=COL)
    imported, _ = assets.import_mesh_file(glb, folder)
    if imported is None:
        ue.error("anime tree mesh import failed")
        return False
    # keep a stable path for the game: move it to /Game/Rendering/Anime/SM_FpvAnimeTree
    if ue.load(TREE_MESH) is not None:
        ue.delete(TREE_MESH)
    try:
        unreal.EditorAssetLibrary.rename_asset(imported.get_path_name().split(".")[0], TREE_MESH)
    except Exception as e:
        ue.error(f"could not move the tree mesh to {TREE_MESH}: {e}")
        return False
    mesh = ue.load(TREE_MESH)
    if mesh is None:
        return False
    assets.enable_nanite(mesh)
    assets.no_collision(mesh)
    try:
        mesh.set_material(0, material)
    except Exception as e:
        ue.warn(f"tree mesh set_material failed: {e}")
    ue.stamp(mesh, TREE_MESH_VERSION)
    ue.save(mesh)
    ue.log(f"anime tree mesh {TREE_MESH}: {len(V)} verts, {len(T)} tris")
    return True


def build_tree(force):
    path = f"{ROOT}/M_FpvAnimeTree"
    mat, fresh = _material(path)
    ok = True
    if fresh or force:
        _usage(mat)
        g = Graph(mat)
        c = _custom(g, "FpvAnimeTree", TREE_HLSL, F4, [
            ("R", g.node("MaterialExpressionPerInstanceRandom")), ("VC", g.node("MaterialExpressionVertexColor")),
            ("VN", g.vertex_normal()), ("WP", g.world_pos()), ("CamPos", g.node("MaterialExpressionCameraPositionWS")),
            ("PinkFraction", g.sp("PinkFraction", 0.08, "Look")), ("PaletteSat", g.sp("PaletteSat", 1.0, "Look"))])
        rgb = g.mask(c, r=True, g=True, b=True)
        g.out(rgb, MP.MP_BASE_COLOR)
        g.out(g.mul(g.mul(rgb, g.mask(c, a=True)), g.sp("RimGlow", 0.35, "Look")), MP.MP_EMISSIVE_COLOR)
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
