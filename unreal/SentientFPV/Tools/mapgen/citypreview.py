"""Software previews for the real-city layouts (no Unreal needed): top-down map + painter's-algorithm 3D views."""
import math

import numpy as np
from PIL import Image, ImageDraw

SKY = {"day": ((150, 185, 220), (225, 230, 235)), "dusk": ((40, 60, 110), (230, 150, 110)),
       "night": ((8, 12, 30), (40, 45, 80)), "haze": ((175, 185, 195), (235, 215, 185)),
       "overcast": ((150, 158, 168), (200, 205, 210))}


def box_corners(b):
    cx, cy, cz, sx, sy, sz, yaw = b[:7]
    pitch = b[8] if len(b) > 8 else 0.0
    p, y = math.radians(pitch), math.radians(yaw)
    cp, sp_, cy_, sy_ = math.cos(p), math.sin(p), math.cos(y), math.sin(y)
    R = np.array([[cp * cy_, -sy_, -sp_ * cy_], [cp * sy_, cy_, -sp_ * sy_], [sp_, 0.0, cp]])
    loc = np.array([[i * sx / 2, j * sy / 2, k * sz / 2] for i in (-1, 1) for j in (-1, 1) for k in (-1, 1)])
    return loc @ R.T + np.array([cx, cy, cz])


FACES = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]


def cyl_box(c):
    cx, cy, cz, r, h, pitch, yaw = c[:7]
    # a cylinder's axis is local Z; approximate as a square prism
    b = [cx, cy, cz, 2 * r, 2 * r, h, yaw, c[7], 0.0]
    if abs(pitch) > 0.1:
        # rotate the prism: box helper pitches local X up; cylinder pitch tilts local Z toward +X
        b = [cx, cy, cz, h, 2 * r, 2 * r, yaw, c[7], 90.0 - pitch]
    return b


def render(layout, Z, half, mask, path, cam, target, colors, glow, sky="day", size=(1600, 900), fov=70.0,
           water=(40, 80, 110), sun=(-0.4, -0.3, 0.85), max_dist=6000.0, title=""):
    W, H = size
    cam = np.array(cam, float)
    tgt = np.array(target, float)
    fwd = tgt - cam
    fwd /= np.linalg.norm(fwd)
    up0 = np.array([0, 0, 1.0])
    right = np.cross(fwd, up0)   # world is left-handed in x/y-south... we just need a consistent image
    right /= np.linalg.norm(right)
    up = np.cross(right, fwd)
    f = (W / 2) / math.tan(math.radians(fov / 2))
    sun = np.array(sun, float)
    sun /= np.linalg.norm(sun)

    def proj(P):
        d = P - cam
        zc = d @ fwd
        xc = d @ right
        yc = d @ up
        # y-south world mirrored: flip x so the image matches what you see in game
        return np.stack([W / 2 - f * xc / np.maximum(zc, 1e-3), H / 2 - f * yc / np.maximum(zc, 1e-3)], -1), zc

    polys = []   # (depth, pts, color)
    # terrain
    n = Z.shape[0]
    step = max(1, n // 220)
    zz = Z[::step, ::step]
    mm = mask[::step, ::step] if mask is not None else np.zeros_like(zz)
    m = zz.shape[0]
    c = np.linspace(-half, half, m)
    X, Y = np.meshgrid(c, c)
    P = np.stack([X, Y, np.maximum(zz, -0.3)], -1)
    S, D = proj(P.reshape(-1, 3))
    S = S.reshape(m, m, 2)
    D = D.reshape(m, m)
    gy, gx = np.gradient(zz, c[1] - c[0])
    nrm = np.stack([-gx, gy, np.ones_like(zz)], -1)   # y-south: flip the y slope
    nrm /= np.linalg.norm(nrm, axis=-1, keepdims=True)
    shade = np.clip(nrm @ np.array([sun[0], -sun[1], sun[2]]), 0.2, 1.0)
    pal = {0: (128, 126, 122), 1: (90, 125, 70), 3: (200, 185, 150), 5: (60, 90, 55)}
    for i in range(m - 1):
        for j in range(m - 1):
            d = D[i:i + 2, j:j + 2]
            if d.min() < 2 or d.max() > max_dist:
                continue
            if zz[i, j] < 0:
                col = np.array(water)
            else:
                k = int(round(mm[i, j]))
                col = np.array(pal.get(k, pal[0]), float) * shade[i, j]
                if 0 < mm[i, j] < 1:
                    col = (np.array(pal[0]) * (1 - mm[i, j]) + np.array(pal[1]) * mm[i, j]) * shade[i, j]
            pts = [tuple(S[i, j]), tuple(S[i, j + 1]), tuple(S[i + 1, j + 1]), tuple(S[i + 1, j])]
            polys.append((float(d.mean()), pts, tuple(int(v) for v in col)))
    # boxes + cylinders
    items = list(layout["boxes"]) + [cyl_box(cc) for cc in layout["cylinders"]]
    # water slabs as flat boxes
    for s in layout.get("water_slabs", []):
        items.append([s[0], s[1], s[2] - 0.05, s[3], s[4], 0.1, s[5], "__water"])
    if items:
        ctr = np.array([[b[0], b[1], b[2]] for b in items])
        dist = np.linalg.norm(ctr - cam, axis=1)
        fwdok = (ctr - cam) @ fwd > -50
        for idx in np.where((dist < max_dist) & fwdok)[0]:
            b = items[idx]
            mat = str(b[7])
            if b[3] * b[4] * b[5] < 0.05 and mat not in glow:
                continue
            C = box_corners(b)
            S2, D2 = proj(C)
            if D2.min() < 1.0:
                continue
            if S2[:, 0].max() < 0 or S2[:, 0].min() > W or S2[:, 1].max() < 0 or S2[:, 1].min() > H:
                continue
            bc = C.mean(0)
            for fi, face in enumerate(FACES):
                F = C[list(face)]
                fc = F.mean(0)
                nv = fc - bc
                ln = np.linalg.norm(nv)
                if ln < 1e-6:
                    continue
                nv /= ln
                if np.dot(nv, cam - fc) <= 0:
                    continue
                if mat == "__water":
                    col = water
                elif mat in glow:
                    col = glow[mat]
                else:
                    base = np.array(colors.get(mat, (150, 150, 150)), float)
                    lam = 0.35 + 0.65 * max(0.0, float(np.dot([nv[0], -nv[1], nv[2]], [sun[0], -sun[1], sun[2]])))
                    if sky == "night":
                        lam *= 0.45
                        # lit windows impression on walls
                        if abs(nv[2]) < 0.5 and mat.startswith("fac"):
                            base = base * 0.6 + np.array([255, 190, 110]) * 0.25
                    col = tuple(int(min(255, v * lam)) for v in base)
                polys.append((float(np.linalg.norm(fc - cam)), [tuple(p) for p in S2[list(face)]], col))
    # gates
    for g in layout["gates"]:
        x, y, z, yaw, pitch, w, h = g[:7]
        a = math.radians(yaw + 90)
        if pitch:
            a2 = math.radians(yaw)
            pts3 = np.array([[x + math.cos(a) * u + math.cos(a2) * v, y + math.sin(a) * u + math.sin(a2) * v, z]
                             for u, v in ((-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2))])
        else:
            pts3 = np.array([[x + math.cos(a) * u, y + math.sin(a) * u, z + v]
                             for u, v in ((-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2))])
        S3, D3 = proj(pts3)
        if D3.min() < 1:
            continue
        polys.append((float(D3.mean()) - 0.5, [tuple(p) for p in S3], "gate"))
    polys.sort(key=lambda p: -p[0])
    top, bot = SKY.get(sky, SKY["day"])
    grad = np.linspace(0, 1, H)[:, None, None]
    img = (np.array(top)[None, None] * (1 - grad) + np.array(bot)[None, None] * grad) * np.ones((1, W, 1))
    im = Image.fromarray(img.astype(np.uint8))
    d = ImageDraw.Draw(im)
    for dep, pts, col in polys:
        if col == "gate":
            d.polygon(pts, outline=(0, 230, 255), width=3)
        else:
            if sky in ("haze", "overcast", "dusk", "day"):
                fogc = np.array(SKY[sky][1])
                fa = min(0.85, dep / (max_dist * 1.1)) * (0.9 if sky == "haze" else 0.6)
                col = tuple(int(v) for v in np.array(col) * (1 - fa) + fogc * fa)
            d.polygon(pts, fill=col)
    if title:
        d.text((10, 10), title, fill=(255, 255, 255))
    im.save(path)


def topdown(layout, Z, half, mask, path, colors, glow, px=2048):
    s = px / (2 * half)
    pal = {0: (120, 118, 114), 1: (85, 125, 65), 3: (205, 190, 150), 5: (55, 85, 50)}
    n = Z.shape[0]
    img = np.zeros((n, n, 3))
    for k, cval in pal.items():
        img[np.round(mask).astype(int) == k] = cval
    fr = (mask > 0) & (mask < 1)
    img[fr] = np.array(pal[0]) * (1 - mask[fr, None]) + np.array(pal[1]) * mask[fr, None]
    img[Z < 0] = (40, 75, 105)
    gy, gx = np.gradient(Z)
    shade = np.clip(1.0 - 0.08 * gx + 0.08 * gy, 0.6, 1.3)
    img = np.clip(img * shade[..., None], 0, 255).astype(np.uint8)
    im = Image.fromarray(img).resize((px, px), Image.BILINEAR)
    d = ImageDraw.Draw(im)

    def P(x, y):
        return ((x + half) * s, (y + half) * s)

    for sl in layout.get("water_slabs", []):
        x, y, z, L, w, yaw = sl
        d.rectangle([P(x - L / 2, y - w / 2), P(x + L / 2, y + w / 2)], fill=(50, 95, 130))
    items = sorted(layout["boxes"], key=lambda b: b[2] + b[5] / 2)
    for b in items:
        cx, cy, cz, sx, sy, sz, yaw = b[:7]
        mat = str(b[7])
        a = math.radians(yaw)
        ca, sa = math.cos(a), math.sin(a)
        pts = [P(cx + u * ca - v * sa, cy + u * sa + v * ca) for u, v in
               ((-sx / 2, -sy / 2), (sx / 2, -sy / 2), (sx / 2, sy / 2), (-sx / 2, sy / 2))]
        if mat in glow:
            col = glow[mat]
        else:
            top = cz + sz / 2
            base = np.array(colors.get(mat, (160, 160, 160)), float)
            col = tuple(int(min(255, v)) for v in base * (0.6 + min(0.8, top / 250.0)))
        d.polygon(pts, fill=col)
    for c in layout["cylinders"]:
        x, y = P(c[0], c[1])
        r = max(1.0, c[3] * s)
        d.ellipse([x - r, y - r, x + r, y + r], fill=colors.get(c[7], (200, 200, 200)))
    for g in layout["scatter"].values():
        for it in g["items"][::max(1, len(g["items"]) // 20000)]:
            x, y = P(it[0], it[1])
            d.point((x, y), fill=(30, 160, 60))
    for i, g in enumerate(layout["gates"]):
        x, y = P(g[0], g[1])
        d.rectangle([x - 5, y - 5, x + 5, y + 5], outline=(0, 230, 255), width=2)
        d.text((x + 6, y - 6), str(i), fill=(0, 255, 255))
    sx, sy = P(layout["spawn"][0], layout["spawn"][1])
    yaw = math.radians(layout["spawn"][3])
    d.ellipse([sx - 9, sy - 9, sx + 9, sy + 9], outline=(255, 0, 255), width=3)
    d.line([sx, sy, sx + 40 * math.cos(yaw), sy + 40 * math.sin(yaw)], fill=(255, 0, 255), width=3)
    d.text((10, 10), f"{layout['name']}  {2 * half:.0f} m square, north up  (cyan = gates, magenta = spawn)",
           fill=(255, 255, 255))
    im.save(path)
