"""3D NYC architecture for the core tiles.

Three meshes per tile:
  bld_  the shell: footprint walls (the window plane the glass shader draws on), roofs, parapets, penthouses,
        water tanks and bulkheads. This is the only building collision besides the sidewalk sheds.
  det_  relief with no collision: piers, floor bands, sills, lintels, cornices, mullions, storefronts, signs,
        awnings, fire escapes, balconies, roof plant.
  shed_ sidewalk sheds and facade scaffolds (collision).
Coordinates are map glTF metres: x east, y up, z south.
"""
import math
import random
import struct

import numpy as np

import signs
from typology import MASONRY, STYLE_TYPO, TYPO

BF_WATERTOWER, BF_CORNICE, BF_FIRE_ESCAPE, BF_STOREFRONT = 1, 2, 4, 8
UP, DOWN = (0.0, 1.0, 0.0), (0.0, -1.0, 0.0)


def lin(r, g, b):
    return ((r / 255.0) ** 2.2, (g / 255.0) ** 2.2, (b / 255.0) ** 2.2, 1.0)


def mul(c, k):
    return (min(c[0] * k, 0.85), min(c[1] * k, 0.85), min(c[2] * k, 0.85), 1.0)


WHITE = (1.0, 1.0, 1.0, 1.0)
IRON, GALV, DARK = lin(34, 34, 36), lin(150, 154, 156), lin(52, 54, 56)
SHED_GREEN = lin(38, 82, 56)
WOOD, PLANK = lin(112, 86, 66), lin(128, 104, 74)
AWNINGS = [lin(*c) for c in ((110, 22, 26), (20, 58, 42), (22, 40, 78), (30, 30, 32), (168, 120, 40), (120, 40, 30),
                             (200, 190, 170))]


class Mesh:
    """Triangle soup with the same interface write_glb expects from build_geo.Prim."""

    def __init__(self):
        self.p, self.n, self.uv, self.c, self.i, self.nv = [], [], [], [], [], 0

    def quad(self, v, nrm, col, uv=None, uvs=None):
        """v: four corners in order. uv: 4 x (u, v) for set 0. uvs: 4 x 8 floats for sets 0-3."""
        a, b, c = v[0], v[1], v[2]
        ex, ey, ez = b[0] - a[0], b[1] - a[1], b[2] - a[2]
        fx, fy, fz = c[0] - a[0], c[1] - a[1], c[2] - a[2]
        d = (ey * fz - ez * fy) * nrm[0] + (ez * fx - ex * fz) * nrm[1] + (ex * fy - ey * fx) * nrm[2]
        k = self.nv
        self.i.extend((k, k + 1, k + 2, k, k + 2, k + 3) if d > 0 else (k, k + 2, k + 1, k, k + 3, k + 2))
        for j in range(4):
            self.p.extend(v[j])
            self.n.extend(nrm)
            self.c.extend(col)
            if uvs is not None:
                self.uv.extend(uvs[j])
            else:
                s = uv[j] if uv is not None else (v[j][0] + v[j][2], -v[j][1])
                self.uv.extend((s[0], s[1], 0, 0, 0, 0, 0, 0))
        self.nv += 4

    def add(self, pos, nrm, idx, uvs=None, col=WHITE):
        pos = np.asarray(pos, float).reshape(-1, 3)
        k = len(pos)
        self.p.extend(pos.ravel().tolist())
        self.n.extend(np.broadcast_to(np.asarray(nrm, float), (k, 3)).ravel().tolist())
        self.uv.extend((np.zeros((k, 8)) if uvs is None else np.asarray(uvs, float).reshape(k, 8)).ravel().tolist())
        self.c.extend(np.broadcast_to(np.asarray(col, float), (k, 4)).ravel().tolist())
        self.i.extend((np.asarray(idx, np.int64).reshape(-1) + self.nv).tolist())
        self.nv += k

    def arrays(self):
        f = lambda a, n: np.asarray(a, np.float32).reshape(-1, n)  # noqa: E731
        return f(self.p, 3), f(self.n, 3), f(self.uv, 8), f(self.c, 4), np.asarray(self.i, np.uint32)


class Bag(dict):
    def __missing__(self, k):
        m = self[k] = Mesh()
        return m

    @property
    def tris(self):
        return sum(len(m.i) for m in self.values()) // 3


class Edge:
    def __init__(self, p, q):
        self.px, self.pz = float(p[0]), float(p[1])
        dx, dz = float(q[0]) - self.px, float(q[1]) - self.pz
        self.L = math.hypot(dx, dz)
        self.tx, self.tz = dx / self.L, dz / self.L
        self.nx, self.nz = self.tz, -self.tx
        self.n3 = (self.nx, 0.0, self.nz)
        self.t3 = (self.tx, 0.0, self.tz)
        self.k0 = self.k1 = 0.0    # mitre extension per metre of relief
        self.c0 = self.c1 = True   # end needs a cap face
        self.street = False
        self.sidewalk = 0.0
        self.base = 0.0            # exposed above this height

    def pt(self, u, y, d):
        return (self.px + self.tx * u + self.nx * d, y, self.pz + self.tz * u + self.nz * d)

    def box(self, m, u0, u1, y0, y1, d1, col, d0=0.0, faces="FTBLR", mitre=False):
        """A block standing d1 metres proud of the wall. mitre: ends at the wall corners wrap round them."""
        if u1 - u0 < 0.004 or y1 - y0 < 0.004:
            return
        f0, f1 = u0, u1
        cap0 = cap1 = True
        if mitre:
            if u0 < 0.001:
                f0, cap0 = u0 + self.k0 * d1, self.c0
            if u1 > self.L - 0.001:
                f1, cap1 = u1 + self.k1 * d1, self.c1
        p = self.pt
        if "F" in faces:
            m.quad((p(f0, y0, d1), p(f1, y0, d1), p(f1, y1, d1), p(f0, y1, d1)), self.n3, col,
                   ((f0, -y0), (f1, -y0), (f1, -y1), (f0, -y1)))
        if "T" in faces:
            m.quad((p(u0, y1, d0), p(u1, y1, d0), p(f1, y1, d1), p(f0, y1, d1)), UP, col,
                   ((u0, d0), (u1, d0), (f1, d1), (f0, d1)))
        if "B" in faces:
            m.quad((p(u0, y0, d0), p(u1, y0, d0), p(f1, y0, d1), p(f0, y0, d1)), DOWN, col,
                   ((u0, d0), (u1, d0), (f1, d1), (f0, d1)))
        if "K" in faces:
            m.quad((p(u0, y0, d0), p(u1, y0, d0), p(u1, y1, d0), p(u0, y1, d0)), (-self.nx, 0.0, -self.nz), col,
                   ((u0, -y0), (u1, -y0), (u1, -y1), (u0, -y1)))
        uvs = ((d0, -y0), (d1, -y0), (d1, -y1), (d0, -y1))
        if "L" in faces and cap0:
            m.quad((p(u0, y0, d0), p(f0, y0, d1), p(f0, y1, d1), p(u0, y1, d0)), (-self.tx, 0.0, -self.tz), col, uvs)
        if "R" in faces and cap1:
            m.quad((p(u1, y0, d0), p(f1, y0, d1), p(f1, y1, d1), p(u1, y1, d0)), self.t3, col, uvs)

    def bar(self, m, ua, ya, ub, yb, d, w, col):
        """A flat diagonal strap in the plane d metres off the wall."""
        du, dy = ub - ua, yb - ya
        ln = math.hypot(du, dy) or 1.0
        ou, oy = -dy / ln * w / 2, du / ln * w / 2
        q = (self.pt(ua - ou, ya - oy, d), self.pt(ub - ou, yb - oy, d), self.pt(ub + ou, yb + oy, d),
             self.pt(ua + ou, ya + oy, d))
        m.quad(q, self.n3, col)
        m.quad(q, (-self.nx, 0.0, -self.nz), col)


def signed_area(r):
    x, z = r[:, 0], r[:, 1]
    return 0.5 * float(np.sum(x * np.roll(z, -1) - np.roll(x, -1) * z))


def simplify(r):
    """Drop duplicate and nearly collinear vertices so bays run across whole facades."""
    pts = [tuple(p) for p in r]
    changed = True
    while changed and len(pts) > 3:
        changed = False
        for i in range(len(pts)):
            a, b, c = pts[i - 1], pts[i], pts[(i + 1) % len(pts)]
            ux, uz, vx, vz = b[0] - a[0], b[1] - a[1], c[0] - b[0], c[1] - b[1]
            lu, lv = math.hypot(ux, uz), math.hypot(vx, vz)
            if lu < 0.15 or lv < 0.15 or abs(math.atan2(ux * vz - uz * vx, ux * vx + uz * vz)) < 0.035:
                del pts[i]
                changed = True
                break
    return np.array(pts)


def records(h, S, cx, cz, ground):
    """Decode a tile's building records."""
    org = h["origin"]
    XZ = S["bldgXZ"].reshape(-1, 2).astype(np.float64) + np.array([org[0] - cx, org[1] - cz])
    bm, holes = S["bldg"].tobytes(), {}
    hm = S["bholes"].tobytes() if "bholes" in S else b""
    for i in range(len(hm) // 12):
        b, start, ln = struct.unpack_from("<IIH", hm, i * 12)
        holes.setdefault(b, []).append((start, ln))
    out = []
    for i in range(len(bm) // 44):
        (start, ln, _lm, baseY, height, _floors, style, r, g, b, _roof, flags, _lit, floorH, winW, storeH, blind,
         _area, _var, _front) = struct.unpack_from("<IHhffBBBBBBBBfffIHBB", bm, i * 44)
        if ln < 3 or height < 0.5:
            continue
        ring = XZ[start:start + ln]
        if np.allclose(ring[0], ring[-1]):
            ring = ring[:-1]
        if len(ring) < 3:
            continue
        ring = simplify(ring)
        if signed_area(ring) < 0:
            ring = ring[::-1]
        inner = []
        for hs, hl in holes.get(i, []):
            hr = XZ[hs:hs + hl]
            if len(hr) >= 3:
                inner.append(hr[::-1] if signed_area(hr) > 0 else hr)
        y0 = baseY - ground
        out.append(dict(ring=ring, inner=inner, y0=y0, y1=y0 + height, H=height, style=style, col=lin(r, g, b),
                        flags=flags, floorH=floorH if floorH > 2 else 3.2, winW=winW if winW > 0.5 else 2.4,
                        storeH=storeH, seed=((blind * 2654435761) % 997) / 997.0,
                        key=int(abs(ring[0][0] * 131 + ring[0][1] * 977 + height * 53))))
    return out


def inside(r, x, z):
    c = False
    n = len(r)
    j = n - 1
    for i in range(n):
        ax, az = r[i]
        bx, bz = r[j]
        if (az > z) != (bz > z) and x < (bx - ax) * (z - az) / (bz - az) + ax:
            c = not c
        j = i
    return c


class City:
    """Lookups across every core tile: who stands beside a wall, and whether it faces a street."""

    CELL = 40.0

    def __init__(self, buildings, roads, scaffolds, spawn):
        self.bg, self.rg, self.sg = {}, {}, {}
        self.spawn = spawn
        for b in buildings:
            r = b["ring"]
            b["_pl"] = r.tolist()
            x0, z0 = r.min(0) // self.CELL
            x1, z1 = r.max(0) // self.CELL
            for i in range(int(x0), int(x1) + 1):
                for j in range(int(z0), int(z1) + 1):
                    self.bg.setdefault((i, j), []).append(b)
        for r in roads:
            pts = r["pts"]
            for a, b in zip(pts[:-1], pts[1:]):
                seg = (float(a[0]), float(a[1]), float(b[0]), float(b[1]), r["w"] / 2)
                n = max(1, int(math.hypot(seg[2] - seg[0], seg[3] - seg[1]) / 20) + 1)
                for k in range(n + 1):
                    x, z = seg[0] + (seg[2] - seg[0]) * k / n, seg[1] + (seg[3] - seg[1]) * k / n
                    self.rg.setdefault((int(x // self.CELL), int(z // self.CELL)), set()).add(seg)
        for x, z in scaffolds:
            self.sg.setdefault((int(x // 10), int(z // 10)), []).append((x, z))

    def neighbour_top(self, me, x, z):
        top = -1e9
        for b in self.bg.get((int(x // self.CELL), int(z // self.CELL)), ()):
            if b is not me and b["y1"] > top and inside(b["_pl"], x, z):
                top = b["y1"]
        return top

    def street(self, e):
        """(faces a street, metres from wall to kerb)"""
        x, _, z = e.pt(e.L / 2, 0, 1.0)
        best, vec = 1e9, (0.0, 0.0)
        ci, cj = int(x // self.CELL), int(z // self.CELL)
        for i in (ci - 1, ci, ci + 1):
            for j in (cj - 1, cj, cj + 1):
                for ax, az, bx, bz, hw in self.rg.get((i, j), ()):
                    dx, dz = bx - ax, bz - az
                    t = max(0.0, min(1.0, ((x - ax) * dx + (z - az) * dz) / (dx * dx + dz * dz + 1e-9)))
                    qx, qz = ax + dx * t - x, az + dz * t - z
                    d = math.hypot(qx, qz)
                    if d - hw < best and qx * e.nx + qz * e.nz > 0.6 * d:
                        best, vec = d - hw, (qx, qz)
        return best < 16.0 and vec != (0.0, 0.0), best + 1.0

    def scaffold_near(self, x, z):
        ci, cj = int(x // 10), int(z // 10)
        return any(math.hypot(x - a, z - b) < 6.0 for i in (ci - 1, ci, ci + 1) for j in (cj - 1, cj, cj + 1)
                   for a, b in self.sg.get((i, j), ()))


def offset_ring(ring, d):
    n = len(ring)
    out = []
    for i in range(n):
        p, c, q = ring[i - 1], ring[i], ring[(i + 1) % n]
        e1, e2 = c - p, q - c
        e1, e2 = e1 / (np.linalg.norm(e1) + 1e-9), e2 / (np.linalg.norm(e2) + 1e-9)
        n1, n2 = np.array([e1[1], -e1[0]]), np.array([e2[1], -e2[0]])
        out.append(c + (n1 + n2) * (d / max(1 + float(n1 @ n2), 0.3)))
    return np.array(out)


def inset(ring, d):
    """Ring shrunk by d metres, or None when the footprint is too small or folds over."""
    if len(ring) > 14:
        return None
    r = offset_ring(ring, -d)
    for i in range(len(ring)):
        a = ring[(i + 1) % len(ring)] - ring[i]
        b = r[(i + 1) % len(r)] - r[i]
        if float(a @ b) <= 0.5 * float(np.linalg.norm(b)) * float(np.linalg.norm(a)) or np.linalg.norm(b) < 1.0:
            return None
    a = signed_area(r)
    return r if 60.0 < a < signed_area(ring) else None


class Builder:
    def __init__(self, city, roof_fill, views):
        self.city, self.roof_fill, self.views = city, roof_fill, views

    # ------------------------------------------------------------------ shell

    def wall(self, mat, e, y0, y1, col, win=None):
        """A shell wall. win: (bay width, floor height, shopfront height, seed, building height, base)."""
        p = e.pt
        v = (p(0, y0, 0), p(e.L, y0, 0), p(e.L, y1, 0), p(0, y1, 0))
        uvs = None
        if win:
            mod, fh, store, seed, H, base = win
            uvs = [(u, y - base, mod, fh, store, seed, e.L, H) for u, y in ((0, y0), (e.L, y0), (e.L, y1), (0, y1))]
        self.shell[mat].quad(v, e.n3, col, ((0, -y0), (e.L, -y0), (e.L, -y1), (0, -y1)), uvs)

    def edges(self, b, ring, y0):
        es = [Edge(ring[i], ring[(i + 1) % len(ring)]) for i in range(len(ring))
              if np.linalg.norm(ring[(i + 1) % len(ring)] - ring[i]) > 0.05]
        for e in es:
            tops = []
            for f in (0.2, 0.5, 0.8):
                x, _, z = e.pt(e.L * f, 0, 0.7)
                tops.append(self.city.neighbour_top(b, x, z))
            e.base = max(y0, sorted(tops)[1])
            e.street, e.sidewalk = self.city.street(e)
            if e.base > y0 + 1.0:
                e.street = False
        return es

    @staticmethod
    def mitre(es, live):
        for i, e in enumerate(es):
            for end in (0, 1):
                o = es[i - 1] if end == 0 else es[(i + 1) % len(es)]
                k, cap = 0.0, True
                if o in live and e in live:
                    den = max(1 + o.nx * e.nx + o.nz * e.nz, 0.35)
                    k = max(-1.6, min(1.6, (o.nx * e.tx + o.nz * e.tz) / den))
                    cap = False
                if end == 0:
                    e.k0, e.c0 = k, cap
                else:
                    e.k1, e.c1 = k, cap

    # ------------------------------------------------------------------ one building

    def building(self, b):
        rng = random.Random(b["key"])
        if b.get("mode") == "landmark":      # drawn whole by the landmark specs
            return
        style, H = b["style"], b["H"]
        tname = STYLE_TYPO.get(style, "strip")
        T = TYPO[tname]
        curtain = bool(T.get("Curtain"))
        if b.get("mode") == "kit":
            curtain = b["arch"].startswith("cw")
        fam = {0: "brick", 1: "tan", 2: "tan", 4: "lime", 5: "brownstone", 6: "painted", 7: "brick", 8: "lime",
               9: "granite", 10: "concrete", 12: "brick"}.get(style, "painted")
        col = b["col"]
        if fam not in MASONRY:
            fam = "painted"
        # stone trim: a lightened, desaturated version of the wall colour
        g = 0.3 * col[0] + 0.59 * col[1] + 0.11 * col[2]
        trim = mul((0.45 + 0.25 * g + 0.2 * col[0], 0.43 + 0.25 * g + 0.2 * col[1], 0.39 + 0.25 * g + 0.2 * col[2], 1), 1.0)
        ctx = dict(b=b, rng=rng, T=T, tname=tname, curtain=curtain, fam=fam, col=col, trim=trim)
        if not curtain:
            ctx["ac"] = rng.random() < 0.6
            ctx["escape"] = tname == "tenement" and (b["flags"] & BF_FIRE_ESCAPE or rng.random() < 0.6)
            ctx["balcony"] = style in (2, 15) and rng.random() < 0.35
        else:
            silver = rng.random()
            ctx["mull"] = lin(172, 178, 182) if silver > 0.55 else lin(84, 66, 46) if silver < 0.12 else lin(46, 52, 58)
            ctx["spandrel"] = (col[0] * 0.35 + 0.02, col[1] * 0.35 + 0.04, col[2] * 0.35 + 0.06, 1.0)

        if b.get("mode") == "kit":
            self.kit_base(ctx)
            return
        self.tier(ctx, b["ring"], b["y0"], b["y1"], ground=True, top=True)
        self.rooftop(ctx, b["ring"], b["y1"])

    def kit_base(self, ctx):
        """What the tower kit leaves to the building: the shopfront band, the backing wall, the roof and its plant."""
        b = ctx["b"]
        ring, y0, y1 = b["ring"], b["y0"], b["y1"]
        es = self.edges(b, ring, y0)
        store = min(b["storeH"], y1 - y0 - 1.2) if b["storeH"] > 0 else 0.0
        live = [e for e in es if e.base < y1 - 2.0 and e.L >= 1.6]
        self.mitre(es, set(live))
        if ctx["curtain"]:
            ctx["trim"] = lin(176, 180, 184)
        if store >= 2.6:
            for e in live:
                if e.base > y0 + 1.0:
                    continue
                n = max(1, round(e.L / 6.2))
                shop = store if e.street else -store
                self.wall("w_strip", e, y0, y0 + store, ctx["col"], (e.L / n, 3.6, shop, b["seed"], b["H"], y0))
                if e.street:
                    self.sidewalk_shed(ctx, e, y0, b["H"])
                    self.storefront(ctx, e, y0, store)
        for e in live:
            if e.street:
                self.note_view(ctx, e, b["H"], store)
        # a dark wall half a metre behind the kit's glass: what the drone collides with, and nothing shows through
        core = inset(ring, 0.55)
        if core is not None:
            for i in range(len(core)):
                if np.linalg.norm(core[(i + 1) % len(core)] - core[i]) > 0.05:
                    self.wall("roof", Edge(core[i], core[(i + 1) % len(core)]), y0 - 0.2, y1 - 0.05, lin(28, 30, 33))
        self.roof_fill(self.shell["roof"], [ring] + b["inner"], y1, ctx["col"])
        parapet = 1.1
        for e in live:
            p = e.pt
            self.shell["m_stone"].quad((p(0, y1, -0.02), p(e.L, y1, -0.02), p(e.L, y1 + parapet, -0.02),
                                        p(0, y1 + parapet, -0.02)), (-e.nx, 0.0, -e.nz), ctx["trim"])
            self.wall("m_painted", e, y1, y1 + parapet, ctx["trim"])
            e.box(self.det["mtl" if ctx["curtain"] else "m_stone"], 0, e.L, y1 + parapet - 0.02, y1 + parapet + 0.14, 0.22,
                  ctx["trim"], d0=-0.3, faces="FTBKLR", mitre=True)
        self.rooftop(ctx, ring, y1)

    def tier(self, ctx, ring, y0, y1, ground, top):
        b, rng, T, tname, curtain = ctx["b"], ctx["rng"], ctx["T"], ctx["tname"], ctx["curtain"]
        col, fam, H = ctx["col"], ctx["fam"], y1 - y0
        es = self.edges(b, ring, y0)
        parapet = (1.4 if curtain else 0.9) if H > 3 and (b["H"] > 6) else 0.0

        store = 0.0
        if ground:
            shoppy = b["flags"] & BF_STOREFRONT or b["storeH"] > 0 or b["style"] in (8, 10, 13)
            if curtain:
                store = min(7.6, H * 0.45)
            elif shoppy or (H > 14 and tname != "brown"):
                store = min(4.4, H - 0.6) if H > 3.4 else 0.0
        fh0 = 3.9 if curtain else b["floorH"]
        upper = H - store
        nfl = int(round(upper / fh0)) if upper > 2.4 else 0
        fh = upper / nfl if nfl else max(fh0, 2.4)

        live = []
        for e in es:
            hidden = e.base > y1 - 2.0
            blind = hidden or e.L < 1.6 or (not curtain and not e.street and tname in ("tenement", "brown", "loft")
                                              and rng.random() < 0.3)
            if not blind:
                live.append(e)
        self.mitre(es, set(live))
        wmat = "w_" + tname
        for e in es:
            if e not in live:
                mat = "m_" + fam if not curtain else "w_" + tname
                win = (1.5, fh, 0.0, b["seed"], H, y0) if curtain else None
                self.wall(mat, e, y0, y1 + parapet, col, win)
                continue
            nominal = 1.55 if curtain else b["winW"]
            bays = max(1, round(e.L / max(nominal, 1.2)))
            mod = e.L / bays
            shop = store if (e.street and ground) or (curtain and ground) else 0.0
            if ground and store and not shop:
                shop = 0.0
            fl_store = store   # floor grid starts above the shopfront on every side
            self.wall(wmat, e, y0, y1 + parapet, col, (mod, fh, shop if shop else -fl_store, b["seed"], H, y0))
            ctx["shed_edge"] = None
            if ground and e.street:
                self.sidewalk_shed(ctx, e, y0, H)
                self.note_view(ctx, e, H, shop)
            if curtain:
                self.curtain_edge(ctx, e, y0, y1, parapet, fl_store if ground else 0.0, nfl, fh, bays, mod, ground)
            else:
                self.masonry_edge(ctx, e, y0, y1, parapet, fl_store, nfl, fh, bays, mod, ground, top)
                if shop >= 3.0:
                    self.storefront(ctx, e, y0, shop)
        for hole in b["inner"] if ground else []:
            for i in range(len(hole)):
                if np.linalg.norm(hole[(i + 1) % len(hole)] - hole[i]) > 0.05:
                    e = Edge(hole[i], hole[(i + 1) % len(hole)])
                    self.wall("m_" + fam, e, y0, y1 + parapet, col)
        rings = [ring] + (b["inner"] if ground else [])
        self.roof_fill(self.shell["roof"], rings, y1, col)
        # inside face and coping of the parapet
        if parapet:
            for e in es:
                p = e.pt
                self.shell["m_stone"].quad((p(0, y1, -0.02), p(e.L, y1, -0.02), p(e.L, y1 + parapet, -0.02),
                                            p(0, y1 + parapet, -0.02)), (-e.nx, 0.0, -e.nz), ctx["trim"])
                if e in live:
                    d = T["pier"] + 0.08
                    mat = self.det["mtl"] if curtain else self.det["m_stone"]
                    e.box(mat, 0, e.L, y1 + parapet - 0.02, y1 + parapet + 0.14, d,
                          ctx["mull"] if curtain else ctx["trim"], d0=-0.3, faces="FTBKLR", mitre=True)

    def masonry_edge(self, ctx, e, y0, y1, parapet, store, nfl, fh, bays, mod, ground, top):
        b, rng, T, tname = ctx["b"], ctx["rng"], ctx["T"], ctx["tname"]
        col, trim, fam, D = ctx["col"], ctx["trim"], ctx["fam"], self.det
        dp, db = T["pier"], T["band"]
        wx, sill, wh = T["WinW"] * mod, T["Sill"] * fh, T["WinH"] * fh
        pw = mod - wx
        g0 = y0 + store
        base_top = g0 + 2 * fh if tname in ("prewar", "deco", "civic", "tenement") and nfl > 4 and ground else g0
        wall = D["m_" + fam]
        stone = D["m_stone"]
        ytop = y1 + parapet
        low = max(e.base, g0)

        # floor bands: spandrel under the first windows, between floors, and the frieze up to the parapet
        spans = []
        if nfl:
            spans.append((g0, g0 + sill))
            spans += [(g0 + k * fh + sill + wh, g0 + (k + 1) * fh + sill) for k in range(nfl - 1)]
            spans.append((g0 + (nfl - 1) * fh + sill + wh, ytop))
        else:
            spans.append((g0, ytop))
        deco = tname == "deco"
        for ya, yb in spans:
            if yb <= low + 0.05:
                continue
            is_base = yb <= base_top + sill + 0.01
            mat, c = (stone, trim) if is_base else (wall, mul(col, 0.62) if deco and yb < y1 else col)
            e.box(mat, 0, e.L, max(ya, low), yb, db, c, faces="FTBLR", mitre=True)
        # piers between the windows, continuous so they read as real masonry depth
        for j in range(bays + 1):
            u0, u1 = max(0.0, j * mod - pw / 2), min(e.L, j * mod + pw / 2)
            crest = ytop + (1.1 if deco and top and j % 2 == 0 else 0.0)
            if base_top > low + 0.1:
                e.box(stone, u0, u1, low, base_top, dp + 0.04, trim, faces="FLR", mitre=True)
            e.box(wall, u0, u1, max(low, base_top), crest, dp, col, faces="FTLR", mitre=True)

        # sills, lintels and window air conditioners on the floors you fly past
        fancy = e.street and tname in ("tenement", "prewar", "brown", "civic", "deco")
        for k in range(min(nfl, 8 if e.street else 0)):
            sy = g0 + k * fh + sill
            if sy < low:
                continue
            for j in range(bays):
                u = (j + 0.5) * mod
                if fancy:
                    e.box(stone, u - wx / 2 - 0.07, u + wx / 2 + 0.07, sy - 0.11, sy + 0.01, dp + 0.09, trim,
                          faces="FTB")
                    if tname != "deco":
                        e.box(stone, u - wx / 2 - 0.09, u + wx / 2 + 0.09, sy + wh, sy + wh + 0.24, dp + 0.035, trim,
                              faces="FB")
                        if tname == "brown":
                            e.box(stone, u - wx / 2 - 0.12, u + wx / 2 + 0.12, sy + wh + 0.24, sy + wh + 0.34,
                                  dp + 0.14, trim, faces="FTBLR")
                if ctx["ac"] and T["Resi"] and e.street and k < 9 and rng.random() < 0.14:
                    e.box(D["mtl"], u - 0.33, u + 0.33, sy + 0.01, sy + 0.43, dp + 0.24, lin(168, 170, 166),
                          faces="FTBLR")

        # belt courses
        if ground and nfl > 3 and tname not in ("strip",):
            belts = [g0 + 2 * fh]
            if nfl > 9:
                belts += [g0 + k * fh for k in range(9, nfl - 2, 7)]
            for y in belts:
                if y > low:
                    e.box(stone, 0, e.L, y - 0.06, y + 0.24, dp + 0.13, trim, faces="FTBLR", mitre=True)
                    e.box(stone, 0, e.L, y - 0.2, y - 0.06, dp + 0.06, trim, faces="FBLR", mitre=True)
        # cornice
        if (b["flags"] & BF_CORNICE or tname in ("prewar", "tenement", "brown", "civic", "loft")) and y1 - y0 > 7:
            big = 0.34 if tname in ("tenement", "brown", "loft") else 0.3
            c = mul(col, 0.55) if tname == "loft" else trim
            e.box(stone, 0, e.L, y1 - 0.72, y1 - 0.42, dp + 0.08, c, faces="FBLR", mitre=True)
            e.box(stone, 0, e.L, y1 - 0.42, y1 - 0.16, dp + big * 0.55, c, faces="FBLR", mitre=True)
            e.box(stone, 0, e.L, y1 - 0.16, y1 + 0.14, dp + big, c, faces="FTBLR", mitre=True)
            if e.street and y1 < 75:
                n = int(e.L / 0.7)
                for j in range(n):
                    u = (j + 0.5) * e.L / n
                    e.box(stone, u - 0.13, u + 0.13, y1 - 0.6, y1 - 0.42, dp + 0.2, c, faces="FB")
                for j in range(bays + 1):
                    u = min(e.L - 0.12, max(0.12, j * mod))
                    e.box(stone, u - 0.1, u + 0.1, y1 - 1.15, y1 - 0.42, dp + 0.16, c, faces="FBLR")
        if tname == "loft" and e.street:
            # cast-iron column bases and capitals
            for k in range(min(nfl, 8)):
                for j in range(bays + 1):
                    u = min(e.L - 0.16, max(0.16, j * mod))
                    y = g0 + k * fh + sill
                    if y >= low:
                        e.box(D["m_stone"], u - 0.15, u + 0.15, y, y + 0.16, dp + 0.09, trim)
                        e.box(D["m_stone"], u - 0.18, u + 0.18, y + wh - 0.2, y + wh, dp + 0.11, trim)
        if ctx["escape"] and e.street and e.L > 6.5 and 9 < y1 - y0 < 34 and ground:
            self.fire_escape(e, g0, sill, fh, nfl, bays, mod, dp)
        if ctx["balcony"] and e.street and nfl > 2:
            for k in range(1, min(nfl, 14)):
                y = g0 + k * fh + 0.02
                for j in range(1, bays, 3):
                    u = (j + 0.5) * mod
                    self.balcony(e, u - mod * 0.65, u + mod * 0.65, y, dp)
        if ground and tname == "brown" and e.street and e.sidewalk > 3.0 and e.L > 4.5:
            for s in range(max(1, int(e.L / 7.0))):
                u = (s + 0.3) * e.L / max(1, int(e.L / 7.0))
                for k in range(7):
                    e.box(D["m_stone"], u - 0.7, u + 0.7, y0 + k * 0.18 - (0.2 if k == 0 else 0), y0 + (k + 1) * 0.18,
                          1.75 - k * 0.23, mul(trim, 0.7), faces="FTLR")
                for side in (-0.74, 0.74):
                    e.bar(D["mtl"], u + side, y0 + 0.9, u + side, y0 + 2.2, 0.35, 0.06, IRON)

    def fire_escape(self, e, g0, sill, fh, nfl, bays, mod, dp):
        m = self.det["mtl"]
        span = min(max(2, bays // 2), bays) * mod
        u0 = max(0.0, round((e.L - span) / 2 / mod) * mod + 0.15)
        u1 = min(e.L - 0.1, u0 + span - 0.3)
        d = dp + 1.0
        for k in range(1, min(nfl, 8)):
            y = g0 + k * fh + sill - 0.22
            e.box(m, u0, u1, y - 0.05, y + 0.02, d, IRON, d0=dp)
            e.box(m, u0, u1, y + 0.95, y + 1.0, d, IRON, d0=d - 0.05)
            e.box(m, u0, u1, y + 0.5, y + 0.53, d, IRON, d0=d - 0.03)
            n = max(2, int((u1 - u0) / 0.5))
            for j in range(n + 1):
                u = u0 + (u1 - u0) * j / n
                e.box(m, u - 0.015, u + 0.015, y, y + 0.96, d, IRON, d0=d - 0.02, faces="FK")
            for u in (u0, u1):
                e.box(m, u - 0.02, u + 0.02, y + 0.95, y + 1.0, d, IRON, d0=dp)
            if k > 1:
                a, c = (u0 + 0.3, u1 - 0.5) if k % 2 else (u1 - 0.3, u0 + 0.5)
                for dd in (dp + 0.35, dp + 0.85):
                    e.bar(m, a, y - fh, c, y, dd, 0.09, IRON)
                for s in range(1, 12):
                    t = s / 12.0
                    u = a + (c - a) * t
                    e.box(m, u - 0.11, u + 0.11, y - fh + fh * t - 0.015, y - fh + fh * t + 0.015, dp + 0.85, IRON,
                          d0=dp + 0.35, faces="FTB")

    def balcony(self, e, u0, u1, y, dp):
        u0, u1 = max(0.05, u0), min(e.L - 0.05, u1)
        d = dp + 1.1
        e.box(self.det["m_stone"], u0, u1, y - 0.14, y + 0.02, d, lin(190, 188, 182))
        m = self.det["mtl"]
        e.box(m, u0, u1, y + 1.0, y + 1.06, d, DARK, d0=d - 0.06)
        n = max(2, int((u1 - u0) / 0.32))
        for j in range(n + 1):
            u = u0 + (u1 - u0) * j / n
            e.box(m, u - 0.01, u + 0.01, y, y + 1.0, d - 0.02, DARK, d0=d - 0.04, faces="FK")

    def curtain_edge(self, ctx, e, y0, y1, parapet, lobby, nfl, fh, bays, mod, ground):
        rng, D = ctx["rng"], self.det
        m, sp = D["mtl"], D["spandrel"]
        mc, sc = ctx["mull"], ctx["spandrel"]
        T = ctx["T"]
        g0 = y0 + lobby
        low = max(e.base, g0)
        ytop = y1 + parapet
        for j in range(bays + 1):
            corner = j in (0, bays)
            w = 0.24 if corner else 0.035
            u0, u1 = max(0.0, j * mod - w), min(e.L, j * mod + w)
            e.box(m, u0, u1, low, ytop, 0.22 if corner else T["pier"], mc, faces="FTLR", mitre=corner)
        for k in range(nfl + 1):
            y = g0 + k * fh
            ya, yb = y - 0.5, y + 0.14
            if k == nfl:
                yb = ytop
            ya = max(ya, g0)
            if yb <= low:
                continue
            e.box(sp, 0, e.L, max(ya, low), yb, T["band"], sc, faces="FTB", mitre=True)
            if k < nfl:
                e.box(m, 0, e.L, yb, yb + 0.06, T["band"] + 0.05, mc, faces="FB", mitre=True)
                if fh > 3 and e.street and k < 8:
                    e.box(m, 0, e.L, y + 1.05, y + 1.09, T["band"] + 0.02, mc, faces="F", mitre=True)
        if not ground or lobby < 3:
            return
        # double-height lobby: columns, transfer beam, glazing mullions and an entrance canopy
        n = max(1, round(e.L / 6.0))
        for j in range(n + 1):
            u0, u1 = max(0.0, j * e.L / n - 0.28), min(e.L, j * e.L / n + 0.28)
            e.box(D["m_stone"], u0, u1, y0 - 0.2, y0 + lobby - 0.3, 0.46, lin(182, 178, 170), faces="FLR", mitre=True)
        e.box(D["m_stone"], 0, e.L, y0 + lobby - 0.3, y0 + lobby + 0.12, 0.52, lin(182, 178, 170), faces="FTBLR",
              mitre=True)
        e.box(m, 0, e.L, y0 + 3.3, y0 + 3.38, 0.08, mc, faces="FTB", mitre=True)
        for j in range(int(e.L / 2.0) + 1):
            e.box(m, j * 2.0, j * 2.0 + 0.06, y0, y0 + lobby - 0.3, 0.07, mc, faces="FLR")
        if e.street and e.L > 14 and e.sidewalk > 3 and ctx["shed_edge"] != id(e) and rng.random() < 0.55:
            w = min(9.0, e.L * 0.4)
            d = min(2.6, e.sidewalk - 0.8)
            u = e.L / 2
            e.box(m, u - w / 2, u + w / 2, y0 + 3.45, y0 + 3.75, d, mc)
            for j in range(4):
                uu = u - w / 2 + 0.6 + j * (w - 1.2) / 3
                e.box(D["lamp"], uu - 0.15, uu + 0.15, y0 + 3.43, y0 + 3.455, d - 0.4, lin(255, 236, 200), d0=d - 0.7,
                      faces="B")
            self.sign(D, e, u - 2.0, u + 2.0, y0 + 3.9, 0.5, d, rng.choice((3, 3, 17, 26, 30)))

    def sign(self, D, e, u0, u1, y, h, d, idx):
        """Sign panel of atlas entry idx centred on (u0+u1)/2 at height y, never stretched."""
        w = min(u1 - u0, h * 8.0)
        h = w / 8.0
        c = (u0 + u1) / 2
        a, va, z, vb = signs.uv(idx)
        p = e.pt
        D["sign"].quad((p(c - w / 2, y - h / 2, d), p(c + w / 2, y - h / 2, d), p(c + w / 2, y + h / 2, d),
                        p(c - w / 2, y + h / 2, d)), e.n3, WHITE, ((a, vb), (z, vb), (z, va), (a, va)))

    def storefront(self, ctx, e, y0, store):
        rng, D = ctx["rng"], self.det
        trim = ctx["trim"]
        stone, m = D["m_stone"], D["mtl"]
        n = max(1, round(e.L / 6.2))
        sw = e.L / n
        pc = mul(trim, rng.uniform(0.5, 1.0))
        for j in range(n + 1):
            u0, u1 = max(0.0, j * sw - 0.24), min(e.L, j * sw + 0.24)
            e.box(stone, u0, u1, y0 - 0.2, y0 + store - 0.1, 0.36, pc, faces="FLR", mitre=True)
            e.box(stone, u0, u1, y0 - 0.2, y0 + 0.5, 0.41, mul(pc, 0.5), faces="FTLR", mitre=True)
        e.box(stone, 0, e.L, y0 + store - 0.1, y0 + store + 0.12, 0.4, pc, faces="FBLR", mitre=True)
        e.box(stone, 0, e.L, y0 + store + 0.12, y0 + store + 0.34, 0.52, trim, faces="FTBLR", mitre=True)
        for j in range(n):
            u0, u1 = j * sw + 0.24, (j + 1) * sw - 0.24
            if u1 - u0 < 1.6:
                continue
            shop = rng.randrange(31)
            board = mul(rng.choice(AWNINGS), 0.8)
            e.box(m, u0, u1, y0 + store - 1.04, y0 + store - 0.1, 0.2, board, faces="FTBLR")
            self.sign(D, e, u0 + 0.08, u1 - 0.08, y0 + store - 0.57, 0.8, 0.23, shop)
            e.box(m, u0, u1, y0 - 0.2, y0 + 0.42, 0.09, DARK, faces="FT")
            for k in range(int((u1 - u0) / 1.5) + 1):
                u = u0 + k * (u1 - u0) / max(1, int((u1 - u0) / 1.5))
                e.box(m, u - 0.03, u + 0.03, y0 + 0.42, y0 + store - 1.04, 0.09, DARK, faces="FLR")
            # recessed-look doorway: a heavy frame and push bar
            du = u0 + (u1 - u0) * rng.choice((0.22, 0.5, 0.78))
            for uu in (du - 0.62, du + 0.55):
                e.box(m, uu, uu + 0.08, y0, y0 + 2.45, 0.16, IRON, faces="FLR")
            e.box(m, du - 0.62, du + 0.63, y0 + 2.45, y0 + 2.56, 0.16, IRON, faces="FTBLR")
            e.box(m, du - 0.45, du + 0.45, y0 + 1.02, y0 + 1.08, 0.2, GALV, d0=0.15)
            if rng.random() < 0.48 and e.sidewalk > 2.2 and ctx.get("shed_edge") != id(e):
                self.awning(e, u0 + 0.1, u1 - 0.1, y0 + store - 1.08, rng.choice(AWNINGS))

    def awning(self, e, u0, u1, y, col):
        m = self.det["cloth"]
        p = e.pt
        d, drop = 1.35, 0.55
        v = (p(u0, y, 0.2), p(u1, y, 0.2), p(u1, y - drop, d), p(u0, y - drop, d))
        n = (e.nx * 0.43, 0.9, e.nz * 0.43)
        m.quad(v, n, col)
        e.box(m, u0, u1, y - drop - 0.24, y - drop, d, col, d0=d - 0.02, faces="FK")
        for u, s in ((u0, -1), (u1, 1)):
            m.quad((p(u, y, 0.2), p(u, y - drop, d), p(u, y - drop - 0.02, d), p(u, y - drop, 0.2)),
                   (e.tx * s, 0.0, e.tz * s), col)

    def sidewalk_shed(self, ctx, e, y0, H):
        rng = ctx["rng"]
        if e.L < 10 or e.sidewalk < 3.0 or H < 9:
            return
        x, _, z = e.pt(e.L / 2, 0, 1.0)
        near = math.hypot(x - self.city.spawn[0], z - self.city.spawn[1]) < 170
        if rng.random() > (0.3 if near else 0.12) or self.city.scaffold_near(x, z):
            return
        m, lamp = self.shed["mtl"], self.shed["lamp"]
        D = min(3.3, e.sidewalk - 0.45)
        u0, u1 = 0.15, e.L - 0.15
        n = max(1, math.ceil((u1 - u0) / 2.45))
        step = (u1 - u0) / n
        for j in range(n + 1):
            u = u0 + j * step
            for d in (0.62, D):
                e.box(m, u - 0.055, u + 0.055, y0 - 0.2, y0 + 3.15, d, GALV, d0=d - 0.11, faces="FKLR")
                e.box(m, u - 0.13, u + 0.13, y0 - 0.02, y0 + 0.06, d + 0.07, DARK, d0=d - 0.18, faces="FKTLR")
            for s in (-1, 1):
                if 0 <= j + s <= n:
                    e.bar(m, u, y0 + 2.35, u + s * 0.75, y0 + 3.14, D - 0.05, 0.07, GALV)
        e.box(m, u0 - 0.1, u1 + 0.1, y0 + 3.15, y0 + 3.4, D + 0.04, DARK, d0=0.2, faces="FTBKLR")
        e.box(m, u0 - 0.1, u1 + 0.1, y0 + 3.4, y0 + 4.55, D + 0.04, SHED_GREEN, d0=D - 0.07, faces="FTKLR")
        e.box(m, u0 - 0.1, u1 + 0.1, y0 + 4.55, y0 + 4.62, D + 0.07, mul(SHED_GREEN, 0.6), d0=D - 0.1,
              faces="FTBKLR")
        for j in range(n + 1):
            u = u0 + j * step
            e.box(m, u - 0.03, u + 0.03, y0 + 3.4, y0 + 4.55, D + 0.065, mul(SHED_GREEN, 0.7), d0=D + 0.04,
                  faces="FLR")
        for j in range(0, n, 2):
            u = u0 + (j + 0.5) * step
            e.box(lamp, u - 0.3, u + 0.3, y0 + 3.09, y0 + 3.15, D * 0.55, lin(255, 232, 190), d0=D * 0.55 - 0.14,
                  faces="FBKLR")
        for j in range(max(1, int(e.L / 16))):
            u = (j + 0.5) * e.L / max(1, int(e.L / 16))
            self.sign(self.shed, e, u - 2.4, u + 2.4, y0 + 3.98, 0.6, D + 0.075, 31)
        ctx["shed_edge"] = id(e)
        self.views.append(dict(kind="shed", p=e.pt(e.L / 2, 0, 0), n=e.n3, L=e.L, H=H, sw=e.sidewalk))
        if rng.random() > 0.35:
            return
        # pipe scaffold up the facade above the shed
        top = y0 + min(H, rng.uniform(12, 24))
        y = y0 + 4.6
        inner, outer = 0.65, 1.75
        for j in range(n + 1):
            u = u0 + j * step
            for d in (inner, outer):
                e.box(m, u - 0.03, u + 0.03, y0 + 3.4, top + 1.0, d, GALV, d0=d - 0.06, faces="FKLR")
        k = 0
        while y < top:
            e.box(m, u0, u1, y, y + 0.06, outer, PLANK, d0=inner)
            for dy in (0.55, 1.05):
                e.box(m, u0, u1, y + dy, y + dy + 0.04, outer, GALV, d0=outer - 0.04, faces="FTBK")
            for j in range(k % 2, n, 2):
                e.bar(m, u0 + j * step, y, u0 + (j + 1) * step, min(top, y + 2.0), outer + 0.03, 0.04, GALV)
            y += 2.0
            k += 1

    def rooftop(self, ctx, ring, y):
        b, rng, fam, col = ctx["b"], ctx["rng"], ctx["fam"], ctx["col"]
        H = b["H"]
        pts = ring.tolist()
        lo, hi = ring.min(0), ring.max(0)

        def spot(margin):
            for _ in range(30):
                x, z = rng.uniform(lo[0], hi[0]), rng.uniform(lo[1], hi[1])
                if all(inside(pts, x + dx, z + dz) for dx in (-margin, margin) for dz in (-margin, margin)):
                    return x, z
            return None

        def block(bag, mat, x, z, sx, sz, ya, yb, c):
            r = np.array([(x - sx / 2, z - sz / 2), (x + sx / 2, z - sz / 2), (x + sx / 2, z + sz / 2),
                          (x - sx / 2, z + sz / 2)])
            es = [Edge(r[i], r[(i + 1) % 4]) for i in range(4)]
            for e in es:
                bag[mat].quad((e.pt(0, ya, 0), e.pt(e.L, ya, 0), e.pt(e.L, yb, 0), e.pt(0, yb, 0)), e.n3, c,
                              ((0, -ya), (e.L, -ya), (e.L, -yb), (0, -yb)))
            self.roof_fill(bag[mat], [r], yb, c)
            return es

        if ctx["curtain"] and H > 30:
            # mechanical penthouse behind a louvred screen
            r = inset(ring, 3.5)
            if r is not None:
                top = y + min(7.0, 2.5 + H * 0.025)
                es = [Edge(r[i], r[(i + 1) % len(r)]) for i in range(len(r))]
                self.mitre(es, set(es))
                for e in es:
                    self.wall("mtl", e, y, top, mul(ctx["mull"], 0.5))
                    yy = y + 0.35
                    while yy < top:
                        e.box(self.det["mtl"], 0, e.L, yy, yy + 0.13, 0.12, ctx["mull"], faces="FTB", mitre=True)
                        yy += 0.45
                self.roof_fill(self.shell["roof"], [r], top, col)
                for _ in range(3):
                    s = spot(5.0)
                    if s:
                        block(self.det, "mtl", s[0], s[1], 2.6, 2.6, top, top + rng.uniform(0.8, 1.8), GALV)
            return
        if H > 14 and signed_area(ring) > 120:
            s = spot(2.8)
            if s:
                es = block(self.shell, "m_" + fam, s[0], s[1], 4.6, 3.8, y, y + 3.4, col)
                for e in es:
                    e.box(self.det["m_stone"], 0, e.L, y + 3.3, y + 3.55, 0.12, ctx["trim"], faces="FTB")
                es[0].box(self.det["mtl"], 0.5, 1.5, y, y + 2.2, 0.05, IRON, faces="FTLR")
        if (b["flags"] & BF_WATERTOWER and H > 12) or (22 < H < 130 and rng.random() < 0.4):
            s = spot(2.6)
            if s:
                self.water_tower(s[0], y, s[1], rng.uniform(0.85, 1.15))
        area = signed_area(ring)
        for _ in range(min(7, int(area / 140)) if H > 8 else 0):
            s = spot(1.8)
            if not s:
                continue
            sx, sz, sh = rng.uniform(1.2, 3.2), rng.uniform(1.2, 2.6), rng.uniform(0.7, 1.7)
            block(self.shell, "mtl", s[0], s[1], sx, sz, y + 0.2, y + 0.2 + sh, lin(150, 152, 150))
            block(self.det, "mtl", s[0], s[1], sx * 0.5, sz * 0.5, y + 0.2 + sh, y + 0.45 + sh, DARK)
            block(self.det, "mtl", s[0] + sx * 0.75, s[1], sx * 0.7, 0.35, y + 0.3, y + 0.65, GALV)

    def water_tower(self, x, y, z, s):
        m, w = self.shell["mtl"], self.shell["m_wood"]
        R, y0, y1 = 2.1 * s, y + 3.0 * s, y + 6.7 * s
        for ox, oz in ((-1.3, -1.3), (1.3, -1.3), (1.3, 1.3), (-1.3, 1.3)):
            r = np.array([(x + ox * s + a, z + oz * s + b) for a, b in ((-0.1, -0.1), (0.1, -0.1), (0.1, 0.1), (-0.1, 0.1))])
            for i in range(4):
                e = Edge(r[i], r[(i + 1) % 4])
                m.quad((e.pt(0, y, 0), e.pt(e.L, y, 0), e.pt(e.L, y0, 0), e.pt(0, y0, 0)), e.n3, IRON)
        ring = [(x + R * math.cos(a), z + R * math.sin(a)) for a in np.linspace(0, 2 * math.pi, 17)[:-1]]
        for i in range(16):
            e = Edge(ring[i], ring[(i + 1) % 16])
            w.quad((e.pt(0, y0, 0), e.pt(e.L, y0, 0), e.pt(e.L, y1, 0), e.pt(0, y1, 0)), e.n3, mul(WOOD, 1.2),
                   ((i * e.L, -y0), ((i + 1) * e.L, -y0), ((i + 1) * e.L, -y1), (i * e.L, -y1)))
            for k in (0.15, 0.7):
                e.box(self.det["mtl"], 0, e.L, y0 + (y1 - y0) * k, y0 + (y1 - y0) * k + 0.08, 0.04, IRON, faces="F")
            a, b = ring[i], ring[(i + 1) % 16]
            nr = np.array([(a[0] + b[0]) / 2 - x, 1.6, (a[1] + b[1]) / 2 - z])
            nr = tuple(nr / np.linalg.norm(nr))
            apex = (x, y1 + 1.5 * s, z)
            m.quad(((a[0], y1, a[1]), (b[0], y1, b[1]), apex, apex), nr, DARK)
            m.quad(((a[0], y0, a[1]), (b[0], y0, b[1]), (x, y0, z), (x, y0, z)), DOWN, IRON)

    def note_view(self, ctx, e, H, shop):
        kind = None
        if ctx["curtain"] and H > 70 and e.L > 18:
            kind = "glass"
        elif ctx["tname"] in ("deco", "prewar", "civic") and H > 45 and e.L > 14:
            kind = "prewar"
        elif shop >= 3 and not ctx["curtain"] and e.L > 18:
            kind = "shop"
        if kind:
            self.views.append(dict(kind=kind, p=e.pt(e.L / 2, 0, 0), n=e.n3, L=e.L, H=H, sw=e.sidewalk))

    def tile(self, buildings):
        self.shell, self.det, self.shed = Bag(), Bag(), Bag()
        for b in buildings:
            self.building(b)
        return self.shell, self.det, self.shed
