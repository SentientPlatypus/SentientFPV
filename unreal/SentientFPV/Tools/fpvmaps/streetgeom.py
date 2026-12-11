"""Pure-Python street furniture meshes (Unreal cm, X forward, Y right, Z up; no Unreal imports, testable anywhere).
Each builder returns (verts, norms, uvs, tris) wound outward like geom.box_mesh.

Conventions used by fpvmaps/streets.py:
- poles stand at the origin; arms / mast arms reach along +X (instance yaw = arm direction)
- glyph quad: front faces +X, the text advance runs along local -Y (the viewer's right), 100 x 100 cm, pivot at the
  cell's bottom-left; UV (0, 0) = top-left of the atlas cell
"""
import math


class _M:
    def __init__(self):
        self.v, self.n, self.uv, self.t = [], [], [], []

    def quad(self, a, b, c, d, n, uvs=((0, 1), (1, 1), (1, 0), (0, 0))):
        """a b c d counter-clockwise seen from the side n points to."""
        i = len(self.v)
        self.v += [a, b, c, d]
        self.n += [n] * 4
        self.uv += list(uvs)
        self.t += [(i, i + 1, i + 2), (i, i + 2, i + 3)]

    def box(self, cx, cy, cz, sx, sy, sz):
        x0, x1, y0, y1, z0, z1 = cx - sx / 2, cx + sx / 2, cy - sy / 2, cy + sy / 2, cz - sz / 2, cz + sz / 2
        self.quad((x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1), (1, 0, 0))
        self.quad((x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (-1, 0, 0))
        self.quad((x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1), (0, 1, 0))
        self.quad((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), (0, -1, 0))
        self.quad((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (0, 0, 1))
        self.quad((x0, y1, z0), (x1, y1, z0), (x1, y0, z0), (x0, y0, z0), (0, 0, -1))

    def tube(self, pts, radii, seg=8, caps=True):
        """Swept circle along a polyline (pts: (x, y, z)), radius per point."""
        rings = []
        u = None
        for k, p in enumerate(pts):
            a = pts[max(k - 1, 0)]
            b = pts[min(k + 1, len(pts) - 1)]
            d = _norm((b[0] - a[0], b[1] - a[1], b[2] - a[2]))
            if u is None:
                up = (0, 0, 1) if abs(d[2]) < 0.9 else (0, 1, 0)
                u = _norm(_cross(d, up))
            else:   # parallel transport: no twist along the sweep
                u = _norm(tuple(u[j] - d[j] * _dot(u, d) for j in range(3)))
            w = _cross(u, d)
            ring = []
            for i in range(seg + 1):
                th = 2 * math.pi * i / seg
                nn = tuple(u[j] * math.cos(th) + w[j] * math.sin(th) for j in range(3))
                ring.append((tuple(p[j] + nn[j] * radii[k] for j in range(3)), nn))
            rings.append(ring)
        base = len(self.v)
        for k, ring in enumerate(rings):
            for i, (q, nn) in enumerate(ring):
                self.v.append(q)
                self.n.append(nn)
                self.uv.append((i / seg, k / max(len(rings) - 1, 1)))
        W = seg + 1
        for k in range(len(rings) - 1):
            for i in range(seg):
                a = base + k * W + i
                tri1, tri2 = (a, a + W, a + W + 1), (a, a + W + 1, a + 1)
                # orient: normal of the first triangle against the ring normal
                if _dot(_tri_n(self.v, tri1), self.n[a]) < 0:
                    tri1, tri2 = (a, a + W + 1, a + W), (a, a + 1, a + W + 1)
                self.t += [tri1, tri2]
        if caps:
            for k, sgn in ((0, -1), (len(rings) - 1, 1)):
                p = pts[k]
                a = pts[max(k - 1, 0)] if sgn > 0 else pts[k]
                b = pts[k] if sgn > 0 else pts[min(k + 1, len(pts) - 1)]
                d = _norm((b[0] - a[0], b[1] - a[1], b[2] - a[2]))
                nn = tuple(sgn * x for x in d)
                c = len(self.v)
                self.v.append(tuple(p))
                self.n.append(nn)
                self.uv.append((0.5, 0.5))
                for i in range(seg):
                    self.v.append(rings[k][i][0])
                    self.n.append(nn)
                    self.uv.append((0.5, 0.5))
                for i in range(seg):
                    tri = (c, c + 1 + i, c + 1 + (i + 1) % seg)
                    if _dot(_tri_n(self.v, tri), nn) < 0:
                        tri = (tri[0], tri[2], tri[1])
                    self.t.append(tri)

    def ellipsoid(self, cx, cy, cz, rx, ry, rz, su=12, sv=6):
        base = len(self.v)
        for j in range(sv + 1):
            th = math.pi * j / sv
            for i in range(su + 1):
                ph = 2 * math.pi * i / su
                e = (math.sin(th) * math.cos(ph), math.sin(th) * math.sin(ph), math.cos(th))
                self.v.append((cx + rx * e[0], cy + ry * e[1], cz + rz * e[2]))
                nn = _norm((e[0] / rx, e[1] / ry, e[2] / rz))
                self.n.append(nn)
                self.uv.append((i / su, j / sv))
        W = su + 1
        for j in range(sv):
            for i in range(su):
                a = base + j * W + i
                for tri in ((a, a + 1, a + W + 1), (a, a + W + 1, a + W)):
                    if len({tri[0], tri[1], tri[2]}) < 3:
                        continue
                    tn = _tri_n(self.v, tri)
                    m = [sum(self.v[x][k] for x in tri) / 3 for k in range(3)]
                    if _dot(tn, (m[0] - cx, m[1] - cy, m[2] - cz)) < 0:
                        tri = (tri[0], tri[2], tri[1])
                    self.t.append(tri)

    def out(self):
        return self.v, self.n, self.uv, self.t


def _norm(a):
    l = math.sqrt(sum(x * x for x in a)) or 1.0
    return tuple(x / l for x in a)


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def _dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def _tri_n(V, t):
    A, B, C = V[t[0]], V[t[1]], V[t[2]]
    return _cross(tuple(B[k] - A[k] for k in range(3)), tuple(C[k] - A[k] for k in range(3)))


# ----------------------------------------------------------------------------- meshes

def lamp_pole():
    """NYC-style cobra-head street light standard: tapered octagonal shaft, base collar, upswept davit arm (+X)."""
    m = _M()
    m.tube([(0, 0, 0), (0, 0, 60)], [17, 15], seg=8)
    m.tube([(0, 0, 60), (0, 0, 830)], [11, 7], seg=8, caps=False)
    arc = []
    for k in range(9):
        a = math.pi / 2 * k / 8
        arc.append((150 * (1 - math.cos(a)) * 1.0, 0, 830 + 95 * math.sin(a)))
    arc += [(240, 0, 925), (300, 0, 928)]
    m.tube(arc, [7] * 9 + [5, 5], seg=8)
    return m.out()


def lamp_head():
    """Cobra head (lit underside): a flattened, tapered shell at the arm tip."""
    m = _M()
    m.ellipsoid(330, 0, 924, 62, 24, 13, 14, 6)
    return m.out()


def signal_pole():
    """Mast-arm traffic signal pole: 6.7 m shaft, 7.5 m arm along +X at 6.0 m, base."""
    m = _M()
    m.tube([(0, 0, 0), (0, 0, 70)], [22, 19], seg=10)
    m.tube([(0, 0, 70), (0, 0, 670)], [15, 11], seg=10)
    m.tube([(0, 0, 600), (380, 0, 612), (750, 0, 620)], [14, 11, 8], seg=8)   # thick enough to read from the air
    return m.out()


def signal_head():
    """Three-light head with visors on both faces (+Y / -Y), centred at its middle lamp."""
    m = _M()
    m.box(0, 0, 0, 36, 30, 105)
    for z in (-34, 0, 34):
        for s in (-1, 1):
            m.box(0, s * 21, z + 8, 30, 12, 4)       # visor
    m.box(0, 0, 62, 8, 8, 20)                        # hanger
    return m.out()


def pier():
    """Bridge column: unit cylinder, 100 cm diameter, base at z = 0, 100 cm tall (scaled per instance)."""
    m = _M()
    m.tube([(0, 0, 0), (0, 0, 100)], [50, 50], seg=12)
    return m.out()


def bush():
    """Shrub blob: lumpy, flat-bottomed, 100 cm wide, 100 cm tall, base at z = 0 (scaled per instance)."""
    m = _M()
    rnd = [0.93, 1.06, 0.97, 1.08, 0.9, 1.04, 1.0, 0.95, 1.07, 0.92, 1.03, 0.98]
    m.ellipsoid(0, 0, 45, 50, 50, 55, 12, 6)
    for k, (x, y, r) in enumerate(((22, 10, 30), (-18, 16, 28), (4, -22, 30))):
        m.ellipsoid(x, y, 62 + 6 * (k % 2), r * rnd[k], r * rnd[k + 3], r * 0.8, 8, 5)
    v = []
    for (x, y, z) in m.v:
        v.append((x, y, max(z, 0.0)))
    m.v = v
    return m.out()


def lens():
    """Lit lens discs on both faces (a thin cylinder along Y), at the head origin."""
    m = _M()
    m.tube([(0, -17, 0), (0, 17, 0)], [11, 11], seg=12)
    return m.out()


def sign_pole():
    m = _M()
    m.tube([(0, 0, 0), (0, 0, 100)], [5, 5], seg=8)
    return m.out()


def glyph_quad():
    m = _M()
    # front +X; u (advance) along -Y, v up along +Z; UV v = 0 at the top
    m.quad((0, 0, 0), (0, 0, 100), (0, -100, 100), (0, -100, 0), (1, 0, 0), uvs=((0, 1), (0, 0), (1, 0), (1, 1)))
    return m.out()


def octagon_plate():
    """Stop-sign octagon, 100 cm across flats, 100 cm thick (scaled per instance), front +X."""
    R = 50 / math.cos(math.pi / 8)
    return _plate([(R * math.cos(math.pi / 8 + k * math.pi / 4), R * math.sin(math.pi / 8 + k * math.pi / 4))
                   for k in range(8)])


def triangle_plate():
    """Japanese stop sign (止まれ): inverted equilateral triangle, 100 cm side, centroid at the origin, front +X."""
    h = 50 * math.sqrt(3)
    return _plate([(50, h / 3), (0, -2 * h / 3), (-50, h / 3)])


def _plate(pts):
    """Convex plate in the YZ plane from its outline (y, z), 100 cm thick in X."""
    m = _M()
    K = len(pts)
    for x, sgn in ((50, 1), (-50, -1)):
        c = len(m.v)
        m.v.append((x, 0, 0)); m.n.append((sgn, 0, 0)); m.uv.append((0.5, 0.5))
        for (py, pz) in pts:
            m.v.append((x, py, pz)); m.n.append((sgn, 0, 0)); m.uv.append((0.5, 0.5))
        for k in range(K):
            tri = (c, c + 1 + k, c + 1 + (k + 1) % K)
            if _dot(_tri_n(m.v, tri), (sgn, 0, 0)) < 0:
                tri = (tri[0], tri[2], tri[1])
            m.t.append(tri)
    for k in range(K):
        (y0, z0), (y1, z1) = pts[k], pts[(k + 1) % K]
        nn = _norm((0, (y0 + y1) / 2, (z0 + z1) / 2))
        i = len(m.v)
        m.v += [(-50, y0, z0), (50, y0, z0), (50, y1, z1), (-50, y1, z1)]
        m.n += [nn] * 4
        m.uv += [(0.5, 0.5)] * 4
        for tri in ((i, i + 1, i + 2), (i, i + 2, i + 3)):
            if _dot(_tri_n(m.v, tri), nn) < 0:
                tri = (tri[0], tri[2], tri[1])
            m.t.append(tri)
    return m.out()


def hydrant():
    m = _M()
    m.tube([(0, 0, 0), (0, 0, 8)], [17, 17], seg=10)
    m.tube([(0, 0, 8), (0, 0, 62)], [12, 11], seg=10)
    m.tube([(0, 0, 62), (0, 0, 70)], [14, 14], seg=10)
    m.ellipsoid(0, 0, 72, 11, 11, 10, 10, 5)
    m.tube([(0, 0, 80), (0, 0, 88)], [3.5, 3.5], seg=6)
    for s in (-1, 1):
        m.tube([(0, 0, 48), (0, s * 20, 48)], [5, 5], seg=8)
    m.tube([(0, 0, 40), (19, 0, 40)], [6.5, 6.5], seg=8)
    return m.out()


def bench():
    """NYC-style slatted bench, 180 cm long along X, seat facing +Y."""
    m = _M()
    for k in range(4):
        m.box(0, 10 - k * 13 + 10, 45, 180, 10, 3.5)          # seat slats
    for k in range(3):
        m.box(0, -24, 58 + k * 13, 180, 3.5, 10)              # back slats
    for x in (-75, 75):
        m.box(x, 0, 22, 6, 46, 44)                           # legs / frame
        m.box(x, -24, 64, 6, 5, 40)
    return m.out()


def bin_():
    m = _M()
    m.tube([(0, 0, 0), (0, 0, 92)], [26, 29], seg=12)
    return m.out()


def crosswalk(n=12, pitch=120.0, bar=60.0):
    """Ladder crosswalk: n bars (bar cm wide, every pitch cm) along X centred on 0, 100 cm across Y, top faces only."""
    m = _M()
    L = n * pitch
    for k in range(n):
        x0 = -L / 2 + k * pitch + (pitch - bar) / 2
        x1 = x0 + bar
        m.quad((x0, -50, 0), (x1, -50, 0), (x1, 50, 0), (x0, 50, 0), (0, 0, 1), uvs=((0, 0), (1, 0), (1, 1), (0, 1)))
    return m.out()


CROSSWALK_LEN_CM = 12 * 120.0

MESHES = {
    "lamp_pole": lamp_pole, "lamp_head": lamp_head, "signal_pole": signal_pole, "signal_head": signal_head,
    "lens": lens, "sign_pole": sign_pole, "glyph": glyph_quad, "octagon": octagon_plate, "triangle": triangle_plate, "pier": pier, "bush": bush, "hydrant": hydrant,
    "bench": bench, "bin": bin_, "crosswalk": crosswalk,
}


def check_all():
    """Outward-winding sanity check: every triangle normal agrees with its vertex normal."""
    bad = {}
    for k, fn in MESHES.items():
        v, n, uv, t = fn()
        b = 0
        for tri in t:
            tn = _tri_n(v, tri)
            if _dot(tn, n[tri[0]]) < -1e-6:
                b += 1
        bad[k] = (len(v), len(t), b)
    return bad


if __name__ == "__main__":
    for k, r in check_all().items():
        print(k, r)
