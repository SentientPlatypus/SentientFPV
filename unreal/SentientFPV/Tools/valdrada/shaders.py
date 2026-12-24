"""HLSL for the core-tile building materials (bodies of UE Custom nodes)."""

NOISE = """
struct FN { static float h(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
  static float n(float2 p) { float2 i = floor(p), f = frac(p); f = f*f*(3-2*f);
    return lerp(lerp(h(i), h(i+float2(1,0)), f.x), lerp(h(i+float2(0,1)), h(i+float2(1,1)), f.x), f.y); }
  static float fbm(float2 p) { return n(p) * 0.55 + n(p * 2.03) * 0.3 + n(p * 4.11) * 0.15; }
  static float box(float x, float lo, float hi, float w) { return smoothstep(lo - w, lo + w, x) * (1.0 - smoothstep(hi - w, hi + w, x)); }
};
"""

# The glass plane of every core facade: sashes, blinds and a parallax room behind each window.
# UV0 = (metres along the wall, metres above the base), UV1 = (bay width, floor height),
# UV2 = (shopfront height; negative = no shop on this side, seed).
WINDOW = NOISE + """
float u = UV0.x, h = UV0.y;
float mod_ = max(UV1.x, 0.5), fh = max(UV1.y, 2.2);
float store = abs(UV2.x), seed = UV2.y;
float shop = (UV2.x > 0.5 && h < store) ? 1.0 : 0.0;
float bay = floor(u / mod_), fx = frac(u / mod_);
float fl = floor((h - store) / fh), fy = frac((h - store) / fh);
float aaU = clamp(fwidth(u) / mod_, 0.0005, 1.0), aaV = clamp(fwidth(h) / fh, 0.0005, 1.0);
float far_ = saturate(max(fwidth(u), fwidth(h)) * 1.6 - 0.25);
float rnd = FN::h(float2(bay + seed * 91.0, fl * 7.0 + seed * 13.0));
float3 tint = pow(max(Tint.rgb, 0.0), Gamma);

float3 N = normalize(Nrm);
float3 T = normalize(float3(-N.y, N.x, 0.0));
float3 V = normalize(WP - Cam);
float cosv = saturate(dot(-V, N));
float F = 0.04 + 0.96 * pow(1.0 - cosv, 5.0);

float3 frameCol = seed > 0.55 ? float3(0.015, 0.015, 0.018) : (seed > 0.25 ? float3(0.42, 0.41, 0.38) : float3(0.07, 0.035, 0.02));
float glass = 0.0, frame = 0.0, wallMask = 0.0;
if (shop > 0.5) {
  float fr = 1.0 - FN::box(frac(u / 1.5), 0.02, 0.98, fwidth(u) / 1.5);
  float sill = 1.0 - smoothstep(0.34, 0.4, h);
  float head = smoothstep(store - 1.15, store - 1.05, h);
  float transom = FN::box(h, 2.45, 2.53, fwidth(h));
  frame = saturate(max(max(fr, sill), max(head, transom)));
  glass = 1.0 - frame;
  frameCol = float3(0.018, 0.019, 0.022);
} else if (Curtain > 0.5) {
  frame = 1.0 - FN::box(fx, 0.02, 0.98, aaU);
  glass = 1.0 - frame;
  frameCol = float3(0.05, 0.055, 0.06);
} else if (h >= store) {
  float wx = WinW * 0.5, lo = Sill, hi = Sill + WinH;
  float open_ = FN::box(fx, 0.5 - wx, 0.5 + wx, aaU) * FN::box(fy, lo, hi, aaV);
  float fw = 0.075 / mod_, fvh = 0.075 / fh;
  float inner = FN::box(fx, 0.5 - wx + fw, 0.5 + wx - fw, aaU) * FN::box(fy, lo + fvh, hi - fvh, aaV);
  float meet = FN::box(fy, lo + WinH * 0.5 - fvh * 0.4, lo + WinH * 0.5 + fvh * 0.4, aaV);
  float cols = WinW * mod_ > 1.5 ? 1.0 : 0.0;
  float vbar = cols * FN::box(frac((fx - 0.5 + wx) / (WinW / max(1.0, floor(WinW * mod_ / 0.8)))), 0.0, 0.05, aaU) * (WinW * mod_ > 2.0 ? 1.0 : 0.0)
             + cols * (WinW * mod_ <= 2.0 ? FN::box(fx, 0.5 - fw * 0.35, 0.5 + fw * 0.35, aaU) : 0.0);
  glass = inner * (1.0 - meet) * (1.0 - saturate(vbar));
  frame = saturate(open_ - glass);
  wallMask = 1.0 - open_;
} else {
  float open_ = FN::box(fx, 0.2, 0.8, aaU) * FN::box(h, 0.95, store - 0.75, fwidth(h));
  float inner = FN::box(fx, 0.2 + 0.09 / mod_, 0.8 - 0.09 / mod_, aaU) * FN::box(h, 1.04, store - 0.84, fwidth(h));
  glass = inner * (1.0 - FN::box(fx, 0.5 - 0.035 / mod_, 0.5 + 0.035 / mod_, aaU));
  frame = saturate(open_ - glass);
  wallMask = 1.0 - open_;
}

// ---- the room: ray-box exit from the pane into a box behind it (interior mapping)
float3 d = float3(dot(V, T), V.z, max(dot(V, -N), 0.03));
d.x = abs(d.x) < 1e-4 ? 1e-4 : d.x; d.y = abs(d.y) < 1e-4 ? 1e-4 : d.y;
float rw = shop > 0.5 ? 6.2 : (Curtain > 0.5 ? mod_ * 4.0 : mod_ * (Resi > 0.5 ? 2.0 : 3.0));
float rh = shop > 0.5 ? store : fh;
float cell = floor(u / rw);
float floorId = shop > 0.5 ? -1.0 : fl;
float rr = FN::h(float2(cell * 5.3 + seed * 71.0, floorId * 3.7 + seed * 17.0));
float rr2 = FN::h(float2(rr * 91.0, 3.1)), rr3 = FN::h(float2(rr * 37.0, 9.7));
float rd = shop > 0.5 ? 6.0 : lerp(4.0, 7.5, rr2);
float py = shop > 0.5 ? h : fy * fh;
float3 p = float3(frac(u / rw) * rw, clamp(py, 0.02, rh - 0.02), 0.0);
float tx = ((d.x > 0 ? rw : 0.0) - p.x) / d.x, ty = ((d.y > 0 ? rh : 0.0) - p.y) / d.y, tz = rd / d.z;
float t = min(tx, min(ty, tz));
// two pieces of furniture / display islands standing on the floor
float hit = 0.0, hitSide = 0.0;
for (int k = 0; k < 3; k++) {
  float a = FN::h(float2(rr * 53.0 + k, 1.7)), b = FN::h(float2(rr * 29.0 + k, 5.1));
  float3 mn = float3((k + a * 0.45) * rw / 3.0 + 0.15, 0.0, rd * (0.22 + 0.5 * b));
  float3 mx = mn + float3(rw / 3.0 * (0.35 + 0.35 * b), shop > 0.5 ? 0.9 + a * 0.8 : 0.65 + a * 0.55, 0.75);
  float3 t0 = (mn - p) / d, t1 = (mx - p) / d;
  float3 lo3 = min(t0, t1), hi3 = max(t0, t1);
  float en = max(max(lo3.x, lo3.y), lo3.z), ex = min(min(hi3.x, hi3.y), hi3.z);
  if (en > 0.0 && en < ex && en < t) { t = en; hit = 1.0 + k; hitSide = en == lo3.y ? 1.0 : (en == lo3.x ? 0.6 : 0.8); }
}
float3 q = p + d * t;

float3 paints[5] = { float3(0.62, 0.55, 0.42), float3(0.36, 0.44, 0.52), float3(0.66, 0.66, 0.63), float3(0.4, 0.46, 0.34), float3(0.52, 0.28, 0.19) };
float3 paint = paints[(int)(rr * 4.999)];
if (Resi < 0.5 && shop < 0.5) paint = lerp(paint, float3(0.6, 0.62, 0.63), 0.7);
float3 flo = Resi > 0.5 ? float3(0.22, 0.12, 0.055) : float3(0.12, 0.13, 0.15);
if (shop > 0.5) flo = float3(0.34, 0.3, 0.24);
float3 inside = paint;
float ceilLight = 0.0;
if (hit > 0.5) {
  float3 fc = float3(FN::h(float2(hit, rr)), FN::h(float2(hit + 3.0, rr)), FN::h(float2(hit + 7.0, rr)));
  inside = lerp(float3(0.12, 0.08, 0.05), lerp(dot(fc, 0.333).xxx, fc, 0.25) * 0.4, shop > 0.5 ? 0.7 : 0.3) * hitSide;
} else if (t == ty) {
  if (d.y > 0) {
    inside = float3(0.72, 0.71, 0.68);
    float2 g = float2(q.x, q.z);
    ceilLight = (Resi > 0.5 && shop < 0.5) ? smoothstep(0.34, 0.24, length(g - float2(rw * 0.5, rd * 0.45)))
              : FN::box(frac(g.x / 1.8), 0.34, 0.66, 0.02) * FN::box(frac(g.y / 1.5), 0.15, 0.85, 0.02);
  } else {
    inside = flo * (0.85 + 0.3 * FN::h(floor(float2(q.x / 0.18, q.z / 1.4))));
  }
} else {
  float2 w = t == tz ? float2(q.x, q.y) : float2(q.z, q.y);
  if (t == tx) inside = paint * 0.72;
  if (shop > 0.5) {
    // shop fittings: timber shelves in 1.6 m bays, small muted stock of varying height
    float aw = max(fwidth(u), fwidth(h)) * 1.5;
    float near_ = 1.0 - saturate(aw * 14.0 - 0.3);
    float sy = frac(w.y / 0.46) * 0.46, ix = floor(w.x / 0.13), iy = floor(w.y / 0.46);
    float a = FN::h(float2(ix, iy)), b = FN::h(float2(ix + 7.0, iy + 3.0));
    float item = FN::box(frac(w.x / 0.13), 0.08, 0.92, clamp(aw / 0.13, 0.01, 0.5)) * FN::box(sy, 0.04, 0.12 + 0.24 * a, clamp(aw, 0.004, 0.2)) * step(0.18, b);
    float3 stock = lerp(paint * 0.8, b > 0.6 ? float3(0.55, 0.47, 0.36) : float3(0.3, 0.33, 0.36), 0.6) * (0.75 + 0.45 * a);
    float plank = FN::box(sy, 0.0, 0.035, clamp(aw, 0.004, 0.2));
    float upright = FN::box(frac(w.x / 1.6), 0.0, 0.03, clamp(aw / 1.6, 0.005, 0.5));
    float3 fit = lerp(lerp(paint * 0.6, stock, item * near_), float3(0.16, 0.1, 0.055), saturate(plank + upright));
    inside = lerp(paint * 0.7, fit, step(0.25, w.y) * step(w.y, 2.3));
  } else {
    float2 c = floor(w / float2(1.15, 3.0));
    float pick = FN::h(c + rr * 31.0);
    float2 f = frac(w / float2(1.15, 3.0)) * float2(1.15, 3.0);
    if (pick > 0.72) inside = lerp(inside, float3(0.09, 0.05, 0.03), FN::box(f.x, 0.12, 1.0, 0.01) * step(w.y, 2.1));        // door or bookcase
    else if (pick > 0.42) inside = lerp(inside, lerp(0.3.xxx, float3(FN::h(c + 4.0), FN::h(c + 5.0), FN::h(c + 6.0)), 0.25) * 0.6, FN::box(f.x, 0.25, 0.9, 0.01) * FN::box(w.y, 1.2, 2.0, 0.01));  // picture
  }
}
float ao = 1.0;
ao *= lerp(0.55, 1.0, saturate(min(q.x, rw - q.x) / 0.7 + (t == tx ? 1.0 : 0.0)));
ao *= lerp(0.6, 1.0, saturate((rh - q.y) / 0.6 + (t == ty ? 1.0 : 0.0)));
ao *= lerp(1.0, 0.55, saturate(q.z / rd));
float on = shop > 0.5 ? 1.0 : step(Resi > 0.5 ? 0.74 : 0.5, rr3);
float3 lampCol = rr2 > 0.5 ? float3(1.0, 0.78, 0.52) : float3(0.86, 0.93, 1.0);
if (shop > 0.5) lampCol = rr2 > 0.35 ? float3(1.0, 0.86, 0.66) : float3(0.95, 0.97, 1.0);
float daylight = 0.16 * exp(-q.z / 2.6) + 0.035;
float lampI = on * (shop > 0.5 ? 0.62 : 0.42) * (0.55 + 0.45 * saturate(q.y / rh));
float3 room = inside * ao * (daylight + lampI * lampCol) + ceilLight * on * lampCol * 1.5;

// ---- blinds and curtains at the pane
float blind = 0.0;
float3 blindCol = float3(0.5, 0.47, 0.4);
if (shop < 0.5 && h >= store) {
  float bh = FN::h(float2(rnd * 41.0, 1.0));
  if (Curtain > 0.5) {
    blind = step(0.72, bh) * step(1.0 - (bh - 0.72) * 2.8, fy);
    blindCol = float3(0.42, 0.44, 0.45);
  } else {
    float top = Sill + WinH;
    blind = step(0.35, bh) * step(top - WinH * (bh - 0.35) * 1.15, fy);
    float cur = Resi > 0.5 && FN::h(float2(rnd * 17.0, 2.0)) > 0.72 ? step(WinW * 0.3, abs(fx - 0.5)) : 0.0;
    if (cur > blind) blindCol = lerp(float3(0.5, 0.12, 0.08), float3(0.65, 0.62, 0.52), step(0.35, FN::h(float2(rnd, 8.0))));
    blind = max(blind, cur);
    blindCol *= 0.82 + 0.18 * step(0.25, frac((h - store) / 0.07));
  }
}
float3 see = lerp(room, blindCol * (0.14 + 0.12 * on), blind);
float3 avg = lerp(float3(0.05, 0.05, 0.05), float3(0.13, 0.11, 0.08), rnd) * (shop > 0.5 ? 2.2 : 1.0);
see = lerp(see, avg, far_) * (shop > 0.5 ? 0.34 : 0.55);

// ---- surface response: tinted mirror at grazing angles, the room straight on
float3 wallCol = tint * 0.85;
float3 col = wallCol;
float rough = 0.82, metal = 0.0;
col = lerp(col, frameCol, frame);
rough = lerp(rough, 0.35, frame);
metal = lerp(metal, 0.55, frame);
float mir = Curtain > 0.5 && shop < 0.5 ? saturate(Mirror + (1.0 - Mirror) * pow(1.0 - cosv, 3.0)) : saturate(0.04 + 0.7 * pow(1.0 - cosv, 4.0));
float3 glassTint = Curtain > 0.5 ? lerp(float3(0.55, 0.68, 0.78), tint * 0.9 + 0.22, TintMix) * (0.9 + 0.2 * rnd) : float3(0.6, 0.66, 0.72);
if (shop > 0.5) mir *= 0.45;
col = lerp(col, lerp(float3(0.012, 0.015, 0.018), glassTint, mir), glass);
rough = lerp(rough, 0.035 + 0.05 * step(0.93, rnd), glass);
metal = lerp(metal, mir, glass);
Emis = see * glass * (1.0 - mir * 0.85) * (1.0 - F) * InteriorGain;
Rough = rough;
Metal = metal;
// every pane sits very slightly out of true, which breaks up reflections like real glazing
float2 tilt = (float2(FN::h(float2(bay * 1.3 + seed, fl)), FN::h(float2(fl * 2.1 + seed, bay))) - 0.5) * 0.03 * glass * (1.0 - far_);
Nor = normalize(float3(tilt, 1.0));
return col;
"""

# Brick and stone relief. UV0 in metres; vertex colour carries the building's own colour.
MASONRY = NOISE + """
float3 tint = pow(max(Tint.rgb, 0.0), Gamma);
float lum = dot(Wall, float3(0.3, 0.59, 0.11)) / max(dot(Tex.SampleLevel(TexSampler, float2(0.5, 0.5), 14).rgb, float3(0.3, 0.59, 0.11)), 0.02);
float3 c = lerp(tint * lum, Wall * tint * 3.0, 0.2);
float along = WP.x * 0.01 + WP.y * 0.01, up = WP.z * 0.01;
c *= 0.84 + 0.3 * FN::fbm(float2(along, up) / 5.0);
c *= lerp(0.66, 1.0, saturate(up / 3.2 + 0.25 * FN::n(float2(along * 1.7, up * 1.3))));       // street grime
c *= 1.0 - 0.16 * smoothstep(0.55, 0.85, FN::n(float2(along * 2.3, up * 0.12)));              // rain streaks
return c;
"""

# The tower kit's walls and parts: Valdrada's facade colour per vertex, with coursing drawn in world space.
KIT = NOISE + """
float3 c = pow(max(Col.rgb, 0.0), 2.2);
float3 N = normalize(Nrm);
float along = dot(WP.xy, float2(-N.y, N.x)) * 0.01, up = WP.z * 0.01;
float wall = 1.0 - step(0.6, abs(N.z));
if (CourseH > 0.0) {
  float row = floor(up / CourseH);
  float2 q = float2(along / UnitW + 0.5 * fmod(abs(row), 2.0), up / CourseH);
  float2 fw = clamp(fwidth(q), 0.001, 1.0);
  float2 f = frac(q);
  float2 j = smoothstep(float2(0, 0), fw + Joint / float2(UnitW, CourseH), f);
  float fade = saturate(1.0 - fw.y * 1.6);
  float mortar = (1.0 - j.x * j.y) * fade * wall;
  float v = 1.0 + (FN::h(floor(q)) - 0.5) * Vary * fade;
  c = lerp(c * v, c * MortarGain + 0.02, mortar);
}
c *= 0.9 + 0.2 * FN::fbm(float2(along, up) / 6.0);
c *= lerp(0.7, 1.0, saturate(up / 3.0 + 0.3 * FN::n(float2(along * 1.7, up))));
return c;
"""
