"""Previews for real-city layouts: a labelled top-down map and ray-marched oblique views of a coloured
DSM (terrain + every box / cylinder / dome / palm / tree). numpy + Pillow only; minutes, not hours."""
import math
import os

import numpy as np
from PIL import Image, ImageDraw

SUN = np.array([-0.55, -0.25, 0.80])   # from the WSW (x east, y south, z up), late afternoon
SUN = SUN / np.linalg.norm(SUN)
HAZE = np.array([222, 196, 168], np.float32)
SKY_TOP, SKY_LOW = np.array([120, 160, 205], np.float32), np.array([235, 205, 170], np.float32)


def mat_rgb(m):
    m = str(m)
    table = [("win", (255, 210, 140)), ("lamp", (255, 220, 160)), ("crown", (255, 240, 210)), ("aviation", (255, 40, 30)),
             ("neon_cyan", (40, 230, 255)), ("neon_pink", (255, 60, 170)), ("metal_plate@glass", (70, 95, 125)),
             ("metal_plate@dome", (80, 100, 90)), ("metal_plate", (60, 60, 64)), ("clay_roof", (185, 95, 65)),
             ("white_stucco@peach", (238, 200, 175)), ("white_stucco@cream", (240, 228, 200)), ("white_stucco", (240, 238, 232)),
             ("beige_wall_001@sand", (225, 200, 160)), ("beige_wall_001", (215, 205, 185)), ("asphalt_02@fwy", (125, 122, 118)),
             ("asphalt", (78, 78, 82)), ("concrete_wall_008@channel", (200, 195, 185)), ("concrete_wall_008", (170, 168, 162)),
             ("concrete_panels@trim", (225, 225, 225)), ("concrete_panels@warm", (210, 195, 170)), ("concrete_panels", (190, 190, 192)),
             ("painted_concrete@pierwood", (150, 115, 85)), ("painted_concrete@sign", (250, 250, 250)),
             ("painted_concrete@white", (245, 245, 245)), ("painted_concrete@grey", (160, 162, 166)), ("painted_concrete", (215, 212, 205)),
             ("rectangular_facade", (200, 205, 212)), ("concrete_tile_facade", (195, 190, 182)), ("dark_brick", (140, 85, 70)),
             ("rusty_metal_02@ride", (235, 235, 240)), ("rusty_metal_02@cable", (40, 40, 42)), ("rusty_metal", (150, 152, 158)),
             ("insul", (180, 200, 220))]
    for k, v in table:
        if m.startswith(k):
            return v
    return (190, 190, 190)


def ground_rgb(c, X, Y, Z):
    lu = c.lu_masks
    gx = np.clip(((X + c.half) / c.sp).astype(int), 0, c.n - 1)
    gy = np.clip(((Y + c.half) / c.sp).astype(int), 0, c.n - 1)
    col = np.empty(X.shape + (3,), np.float32)
    col[:] = (150, 145, 138)                       # urban ground
    col[lu["grass"][gy, gx]] = (110, 140, 75)
    col[lu["dry"][gy, gx]] = (170, 150, 105)
    col[lu["sand"][gy, gx]] = (226, 210, 170)
    sea = Z < 0.0
    col[sea] = (40, 92, 112)
    return col, sea


class DSM:
    def __init__(self, c, layout, x0, y0, size, res):
        self.x0, self.y0, self.res = x0, y0, res
        n = int(size / res)
        self.n = n
        xs = x0 + (np.arange(n) + 0.5) * res
        ys = y0 + (np.arange(n) + 0.5) * res
        X, Y = np.meshgrid(xs, ys)
        Z = c.terr.height(X, Y)
        col, sea = ground_rgb(c, X, Y, Z)
        Z = np.where(sea, 0.0, Z)
        self.z, self.col = Z.astype(np.float32), col
        mats = layout.get("box_materials")
        for b in layout["boxes"]:
            m = mats[b[7]] if mats else b[7]
            self._rect(b[0], b[1], b[3], b[4], b[6], b[2] + b[5] / 2 * (math.cos(math.radians(b[8])) if len(b) > 8 else 1.0), mat_rgb(m))
        for cy_ in layout["cylinders"]:
            x, y, z, r, h, p, yw, m = cy_
            if abs(p) < 5 and r > 0.25:
                self._disc(x, y, max(r, res * 0.6), z + h / 2, mat_rgb(m))
        for x, y, z, r, m in layout.get("spheres", []):
            self._dome(x, y, z, r, mat_rgb(m))
        for p in layout.get("palms", []):
            hh = (16.5 if p[7] % 2 == 0 else 9.5) * p[6]
            self._disc(p[0], p[1], 0.35, p[2] + hh - 1, (120, 95, 70))
            self._disc(p[0], p[1], 3.4 * p[6], p[2] + hh, (70, 115, 50), dome=1.0)
        for g in layout["scatter"].values():
            r_, h_ = {"jacaranda_tree": (4.5, 9.5), "searsia_lucida": (1.4, 2.0)}.get(g["asset"], (3.0, 8.0))
            colr = {"jacaranda_tree": (140, 110, 190), "searsia_lucida": (95, 110, 60)}.get(g["asset"], (75, 120, 55))
            for it in g["items"]:
                s = it[6] / (2.5 if g["asset"] == "island_tree_02" else (0.45 if g["asset"] == "jacaranda_tree" else 1.2))
                self._disc(it[0], it[1], r_ * s, it[2] + h_ * s, colr, dome=r_ * s * 0.6)

    def _win(self, x, y, r):
        i0 = int((x - r - self.x0) / self.res)
        i1 = int((x + r - self.x0) / self.res) + 1
        j0 = int((y - r - self.y0) / self.res)
        j1 = int((y + r - self.y0) / self.res) + 1
        if i1 < 0 or j1 < 0 or i0 >= self.n or j0 >= self.n:
            return None
        i0, j0 = max(i0, 0), max(j0, 0)
        i1, j1 = min(i1, self.n), min(j1, self.n)
        if i1 <= i0 or j1 <= j0:
            return None
        xs = self.x0 + (np.arange(i0, i1) + 0.5) * self.res
        ys = self.y0 + (np.arange(j0, j1) + 0.5) * self.res
        X, Y = np.meshgrid(xs, ys)
        return (slice(j0, j1), slice(i0, i1)), X, Y

    def _put(self, sl, m, z, rgb):
        zz = self.z[sl]
        up = m & (z > zz)
        zz[up] = z if np.isscalar(z) else z[up]
        self.col[sl][up] = rgb

    def _rect(self, cx, cy, sx, sy, yaw, top, rgb):
        w = self._win(cx, cy, 0.5 * math.hypot(sx, sy) + self.res)
        if w is None:
            return
        sl, X, Y = w
        a = math.radians(yaw)
        dx, dy = X - cx, Y - cy
        u = dx * math.cos(a) + dy * math.sin(a)
        v = -dx * math.sin(a) + dy * math.cos(a)
        m = (np.abs(u) <= max(sx, self.res) / 2) & (np.abs(v) <= max(sy, self.res) / 2)
        self._put(sl, m, top, rgb)

    def _disc(self, x, y, r, top, rgb, dome=0.0):
        w = self._win(x, y, r + self.res)
        if w is None:
            return
        sl, X, Y = w
        d2 = (X - x) ** 2 + (Y - y) ** 2
        m = d2 <= max(r, self.res * 0.7) ** 2
        z = top + dome * np.sqrt(np.clip(1 - d2 / max(r * r, 1e-6), 0, 1)) if dome else top
        self._put(sl, m, z, rgb)

    def _dome(self, x, y, z, r, rgb):
        self._disc(x, y, r, z, rgb, dome=r)

    def shade(self):
        gy, gx = np.gradient(self.z, self.res)
        nrm = np.stack([-gx, -gy, np.ones_like(self.z)], -1)
        nrm /= np.linalg.norm(nrm, axis=-1, keepdims=True)
        lam = np.clip(nrm @ SUN, 0, 1)
        # cheap shadows: march towards the sun on the DSM
        sh = np.ones_like(self.z)
        sx, sy, sz = SUN
        hor = math.hypot(sx, sy)
        for k in range(1, 60):
            d = k * self.res * 1.5
            di = int(round(sx / hor * d / self.res))
            dj = int(round(sy / hor * d / self.res))
            zr = np.roll(np.roll(self.z, -dj, 0), -di, 1)
            sh = np.minimum(sh, np.where(zr > self.z + d * sz / hor, 0.45, 1.0))
        k = (0.42 + 0.7 * lam * sh)[..., None]
        warm = np.array([1.06, 0.98, 0.88], np.float32)
        self.lit = np.clip(self.col * k * warm, 0, 255)
        glow = np.all(self.col >= np.array([250, 200, 130]) * 0.98, -1)
        self.lit[glow] = self.col[glow]


def raymarch(dsm, cam, look, fov=70.0, w=1280, h=720, far=9000.0):
    cam = np.array(cam, np.float64)
    fwd = np.array(look, np.float64) - cam
    fwd /= np.linalg.norm(fwd)
    up = np.array([0, 0, 1.0])
    right = np.cross(up, fwd)        # x east / y south / z up is mirror-handed: screen-right = up x forward
    right /= np.linalg.norm(right)
    upv = np.cross(fwd, right)
    f = 1 / math.tan(math.radians(fov) / 2)
    px = (np.arange(w) + 0.5) / w * 2 - 1
    py = 1 - (np.arange(h) + 0.5) / h * 2
    PX, PY = np.meshgrid(px, py * h / w)
    D = fwd[None, None] * f + right[None, None] * PX[..., None] + upv[None, None] * PY[..., None]
    D /= np.linalg.norm(D, axis=-1, keepdims=True)
    D = D.reshape(-1, 3)
    n = len(D)
    t = np.full(n, 1.0)
    hit = np.zeros(n, bool)
    alive = np.ones(n, bool)
    out_t = np.full(n, np.inf)
    zmax = float(dsm.z.max()) + 1
    while alive.any():
        idx = np.nonzero(alive)[0]
        P = cam + D[idx] * t[idx, None]
        i = ((P[:, 0] - dsm.x0) / dsm.res).astype(int)
        j = ((P[:, 1] - dsm.y0) / dsm.res).astype(int)
        inside = (i >= 0) & (j >= 0) & (i < dsm.n) & (j < dsm.n)
        zz = np.full(len(idx), -1e9)
        zz[inside] = dsm.z[j[inside], i[inside]]
        h_ = P[:, 2] <= zz
        hit[idx[h_]] = True
        out_t[idx[h_]] = t[idx[h_]]
        gone = h_ | (t[idx] > far) | ((P[:, 2] > zmax) & (D[idx, 2] > 0))
        alive[idx[gone]] = False
        t[idx] += np.maximum(dsm.res * 0.6, t[idx] * 0.0035)
    img = np.empty((n, 3), np.float32)
    el = np.clip(D[:, 2] * 3, 0, 1)[:, None]
    img[:] = SKY_LOW * (1 - el) + SKY_TOP * el
    hh = np.nonzero(hit)[0]
    P = cam + D[hh] * out_t[hh, None]
    i = np.clip(((P[:, 0] - dsm.x0) / dsm.res).astype(int), 0, dsm.n - 1)
    j = np.clip(((P[:, 1] - dsm.y0) / dsm.res).astype(int), 0, dsm.n - 1)
    col = dsm.lit[j, i]
    fog = (1 - np.exp(-out_t[hh] / 5500.0))[:, None]
    img[hh] = col * (1 - fog) + HAZE * fog
    return Image.fromarray(np.clip(img.reshape(h, w, 3), 0, 255).astype(np.uint8)), (cam, fwd, right, upv, f, w, h)


def project(view, pts):
    cam, fwd, right, upv, f, w, h = view
    out = []
    for p in pts:
        d = np.array(p) - cam
        z = d @ fwd
        if z <= 1:
            out.append(None)
            continue
        x = (d @ right) / z * f
        y = (d @ upv) / z * f
        out.append(((x + 1) / 2 * w, (1 - y * w / h) / 2 * h))
    return out


def draw_gates(img, view, gates):
    dr = ImageDraw.Draw(img)
    import gen_map_data as G
    for g in gates:
        x, y, z, yaw, pitch, w, h = g[:7]
        m = G.geom_rot(pitch, yaw)
        corners = []
        for (a, b) in ((-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2)):
            corners.append((x + m[0][1] * a + m[0][2] * b, y + m[1][1] * a + m[1][2] * b, z + m[2][1] * a + m[2][2] * b))
        pp = project(view, corners)
        if all(p is not None for p in pp):
            dr.line(pp + [pp[0]], fill=(0, 255, 255) if not pitch else (255, 0, 255), width=3)


def topdown(c, layout, path, px=2048):
    k = px / c.size
    h = c.terr.h
    gy, gx = np.gradient(h, c.sp)
    nrm = np.stack([-gx, -gy, np.ones_like(h)], -1)
    nrm /= np.linalg.norm(nrm, axis=-1, keepdims=True)
    sh = np.clip(nrm @ SUN, 0, 1)
    X, Y = np.meshgrid(np.arange(c.n) * c.sp - c.half, np.arange(c.n) * c.sp - c.half)
    col, sea = ground_rgb(c, X, Y, h)
    col = col * (0.5 + 0.6 * sh[..., None])
    col[sea] = (40, 92, 112)
    im = Image.fromarray(np.clip(col, 0, 255).astype(np.uint8)).resize((px, px), Image.BILINEAR)
    dr = ImageDraw.Draw(im)
    mats = layout.get("box_materials")

    def P(x, y):
        return (x + c.half) * k, (y + c.half) * k
    for b in layout["boxes"]:
        m = mats[b[7]] if mats else b[7]
        if b[3] * b[4] < 4 and not str(m).startswith(("win", "lamp")):
            continue
        a = math.radians(b[6])
        ca, sa = math.cos(a), math.sin(a)
        pts = [P(b[0] + dx * ca - dy * sa, b[1] + dx * sa + dy * ca) for dx, dy in
               ((-b[3] / 2, -b[4] / 2), (b[3] / 2, -b[4] / 2), (b[3] / 2, b[4] / 2), (-b[3] / 2, b[4] / 2))]
        top = b[2] + b[5] / 2
        rgb = mat_rgb(m)
        if top > 60 and not str(m).startswith(("asphalt", "win")):
            rgb = (int(rgb[0] * 0.6 + 60), int(rgb[1] * 0.6 + 80), int(rgb[2] * 0.6 + 110))
        dr.polygon(pts, fill=rgb)
    for p in layout["palms"]:
        x, y = P(p[0], p[1])
        dr.point((x, y), fill=(40, 200, 60))
    for g in layout["gates"]:
        x, y = P(g[0], g[1])
        dr.rectangle([x - 4, y - 4, x + 4, y + 4], outline=(0, 255, 255), width=2)
    sx, sy = P(layout["spawn"][0], layout["spawn"][1])
    dr.ellipse([sx - 8, sy - 8, sx + 8, sy + 8], outline=(255, 0, 255), width=3)
    for label, key in (("pier + wheel", "wheel"), ("observatory", "observatory")):
        if key in c.focus:
            x, y = P(c.focus[key][0], c.focus[key][1])
            dr.text((x + 8, y - 8), label, fill=(255, 255, 255))
    if "sign" in c.focus:
        x, y = P(*c.focus["sign"]["centres"][0][:2])
        dr.text((x + 8, y - 14), "SENTIENT sign", fill=(255, 255, 255))
    dr.text((10, 10), f"{c.name}: {c.size / 1000:.1f} km in game ({c.cfg['real_size_km']} km real), north up. cyan = gates, "
                      f"magenta = spawn. {len(layout['gates'])} gates, {c.stats.get('buildings')} buildings, "
                      f"{len(layout['boxes'])} boxes", fill=(255, 255, 255))
    im.save(path)


def render(c, layout, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    pre = c.name.lower()
    pre = {"losangeles": "la"}.get(pre, pre)
    topdown(c, layout, os.path.join(out_dir, f"{pre}_topdown.png"))
    hm = c.terr.h
    Image.fromarray(((hm - hm.min()) / (hm.max() - hm.min()) * 255).astype(np.uint8)).resize((1024, 1024)).save(
        os.path.join(out_dir, f"{pre}_heightmap.png"))
    views = c.mod.preview_views(c) if hasattr(c.mod, "preview_views") else []
    for name, (cx, cy, size, res), cam, look, fov in views:
        dsm = DSM(c, layout, cx - size / 2, cy - size / 2, size, res)
        dsm.shade()
        img, view = raymarch(dsm, cam, look, fov, far=size * 1.2)
        draw_gates(img, view, layout["gates"])
        img.save(os.path.join(out_dir, f"{pre}_{name}.png"))
        print("  preview", f"{pre}_{name}.png")
