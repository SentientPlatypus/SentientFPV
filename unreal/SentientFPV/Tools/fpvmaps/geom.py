"""Pure-Python geometry + glTF writing. No Unreal imports, so it can be tested anywhere.

All geometry is authored in Unreal space (cm, X forward, Y right, Z up). `AxisMap` converts it
to whatever glTF space makes the importer land it exactly there (found by calibration).
"""
import array
import json
import math
import struct


class AxisMap:
    """unreal[k] = sign[k] * scale * gltf[src[k]]."""

    def __init__(self, src=(0, 2, 1), sign=(1, 1, 1), scale=100.0):
        self.src = tuple(src)
        self.sign = tuple(sign)
        self.scale = float(scale)

    def to_gltf(self, x, y, z):
        u = (x, y, z)
        g = [0.0, 0.0, 0.0]
        for k in range(3):
            g[self.src[k]] = u[k] / (self.sign[k] * self.scale)
        return g

    def dir_to_gltf(self, x, y, z):
        u = (x, y, z)
        g = [0.0, 0.0, 0.0]
        for k in range(3):
            g[self.src[k]] = u[k] * self.sign[k]
        return g

    def flips_handedness(self):
        # permutation parity * product of signs
        p = list(self.src)
        parity = 1
        for i in range(3):
            for j in range(i + 1, 3):
                if p[i] > p[j]:
                    parity = -parity
        return parity * self.sign[0] * self.sign[1] * self.sign[2] < 0

    @staticmethod
    def from_calibration(extents, scale_hint=100.0):
        """extents: [(min, max)] per Unreal axis of the imported calibration triangle
        (glTF vertices (1,0,0), (0,2,0), (0,0,3)). Returns AxisMap or None."""
        lengths = [mx - mn for mn, mx in extents]
        unit = max(lengths) / 3.0
        if unit <= 1e-6:
            return None
        src, sign = [], []
        for (mn, mx), L in zip(extents, lengths):
            ratio = L / unit
            k = int(round(ratio)) - 1
            if k not in (0, 1, 2) or abs(ratio - round(ratio)) > 0.05:
                return None
            src.append(k)
            sign.append(1 if abs(mx) >= abs(mn) else -1)
        if sorted(src) != [0, 1, 2]:
            return None
        return AxisMap(src, sign, unit)

    def __repr__(self):
        return f"AxisMap(src={self.src}, sign={self.sign}, scale={self.scale:.3f})"


def calibration_triangle():
    """Positions in glTF space (not mapped) + normal + uv."""
    pos = [(1.0, 0.0, 0.0), (0.0, 2.0, 0.0), (0.0, 0.0, 3.0)]
    n = (6.0, 3.0, 2.0)
    ln = math.sqrt(sum(c * c for c in n))
    n = tuple(c / ln for c in n)
    return pos, [n, n, n], [(0, 0), (1, 0), (0, 1)], [0, 1, 2]


def write_glb(path, positions, normals, uvs, indices, material_name="M", colors=None):
    """positions/normals: flat float lists (x,y,z,...) in glTF space; uvs flat (u,v,...); indices flat ints."""
    pos = array.array("f", positions)
    nrm = array.array("f", normals)
    uv = array.array("f", uvs)
    idx = array.array("I", indices)
    col = array.array("f", colors) if colors else None
    nv = len(pos) // 3
    mins = [min(pos[i::3]) for i in range(3)]
    maxs = [max(pos[i::3]) for i in range(3)]

    blobs = []
    views = []
    accessors = []
    offset = 0

    def add(data, target, comp, count, typ, mn=None, mx=None):
        nonlocal offset
        raw = data.tobytes()
        pad = (-len(raw)) % 4
        blobs.append(raw + b"\x00" * pad)
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(raw), "target": target})
        acc = {"bufferView": len(views) - 1, "componentType": comp, "count": count, "type": typ}
        if mn is not None:
            acc["min"] = mn
            acc["max"] = mx
        accessors.append(acc)
        offset += len(raw) + pad
        return len(accessors) - 1

    a_pos = add(pos, 34962, 5126, nv, "VEC3", mins, maxs)
    a_nrm = add(nrm, 34962, 5126, nv, "VEC3")
    a_uv = add(uv, 34962, 5126, nv, "VEC2")
    attrs = {"POSITION": a_pos, "NORMAL": a_nrm, "TEXCOORD_0": a_uv}
    if col is not None:
        attrs["COLOR_0"] = add(col, 34962, 5126, nv, "VEC4")
    a_idx = add(idx, 34963, 5125, len(idx), "SCALAR")
    gltf = {
        "asset": {"version": "2.0", "generator": "SentientFPV build_maps"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": "mesh"}],
        "meshes": [{"name": "mesh", "primitives": [{"attributes": attrs, "indices": a_idx, "material": 0}]}],
        "materials": [{"name": material_name, "doubleSided": True,
                       "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.5, 0.5, 1.0], "metallicFactor": 0.0,
                                                "roughnessFactor": 0.9}}],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": offset}],
    }
    js = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    js += b" " * ((-len(js)) % 4)
    binary = b"".join(blobs)
    total = 12 + 8 + len(js) + 8 + len(binary)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<I4s", len(js), b"JSON"))
        f.write(js)
        f.write(struct.pack("<I4s", len(binary), b"BIN\x00"))
        f.write(binary)
    return nv, len(idx) // 3


def emit_mesh(path, axis, verts, norms, uvs, tris, material_name="M"):
    """verts/norms: (x, y, z) in Unreal cm space. tris: (a, b, c) wound so that cross(b - a, c - a)
    (plain right-handed math on the x, y, z numbers) points along the outward normal.
    glTF front faces are CCW in its own right-handed space, so if the Unreal->glTF mapping has a
    negative determinant the winding is reversed on the way out."""
    P, N, T = [], [], []
    for (x, y, z) in verts:
        P.extend(axis.to_gltf(x, y, z))
    for (x, y, z) in norms:
        N.extend(axis.dir_to_gltf(x, y, z))
    for (u, v) in uvs:
        T.extend((u, v))
    flip = axis.flips_handedness()
    I = []
    for a, b, c in tris:
        if flip:
            I.extend((a, c, b))
        else:
            I.extend((a, b, c))
    return write_glb(path, P, N, T, I, material_name)


# ----------------------------------------------------------------------------- heightfield tiles

def read_r16(path, n):
    data = array.array("H")
    with open(path, "rb") as f:
        data.frombytes(f.read())
    if len(data) != n * n:
        raise ValueError(f"{path}: expected {n * n} samples, got {len(data)}")
    if struct.pack("=H", 1) != struct.pack("<H", 1):
        data.byteswap()
    return data


class Heightfield:
    def __init__(self, r16_path, n, spacing_m, zmin_m, zmax_m):
        self.n = n
        self.sp = spacing_m * 100.0
        self.half = (n - 1) * self.sp / 2.0
        self.zmin = zmin_m * 100.0
        self.k = (zmax_m - zmin_m) * 100.0 / 65535.0
        self.q = read_r16(r16_path, n)

    def z(self, ix, iy):
        return self.zmin + self.q[iy * self.n + ix] * self.k

    def tile(self, tx, ty, quads):
        """Vertices/normals/uvs/tris for tile (tx, ty) covering `quads` x `quads` grid cells."""
        n = self.n
        x0, y0 = tx * quads, ty * quads
        verts, norms, uvs, tris = [], [], [], []
        inv2 = 1.0 / (2.0 * self.sp)
        for j in range(quads + 1):
            iy = y0 + j
            for i in range(quads + 1):
                ix = x0 + i
                z = self.z(ix, iy)
                zl = self.z(max(ix - 1, 0), iy)
                zr = self.z(min(ix + 1, n - 1), iy)
                zd = self.z(ix, max(iy - 1, 0))
                zu = self.z(ix, min(iy + 1, n - 1))
                dx = (zr - zl) * inv2
                dy = (zu - zd) * inv2
                ln = math.sqrt(dx * dx + dy * dy + 1.0)
                verts.append((ix * self.sp - self.half, iy * self.sp - self.half, z))
                norms.append((-dx / ln, -dy / ln, 1.0 / ln))
                uvs.append((ix / 32.0, iy / 32.0))
        w = quads + 1
        for j in range(quads):
            for i in range(quads):
                a = j * w + i
                b = a + 1
                c = a + w + 1
                d = a + w
                # (0,0)-(1,0)-(1,1) and (0,0)-(1,1)-(0,1); CCW seen from +Z in right-handed x,y
                tris.append((a, b, c))
                tris.append((a, c, d))
        return verts, norms, uvs, tris


# ----------------------------------------------------------------------------- rock arch

def _hash_noise(x, y, z, seed):
    return (math.sin(x * 0.0123 + seed) * math.sin(y * 0.0171 + 2.0 * seed) * math.sin(z * 0.0147 + 0.5 * seed) +
            0.5 * math.sin(x * 0.041 + y * 0.037 + seed * 3.0) * math.sin(z * 0.053 - seed))


def arch(span_cm, height_cm, thick_cm, seed=1.0, seg_u=96, seg_v=20):
    """Natural rock arch in local space: feet at x = +-span/2, crest at z = height, centred on y = 0.
    Feet sink 15% of the height below z = 0 so they sit in the terrain."""
    R = span_cm / 2.0
    verts, norms, uvs, tris = [], [], [], []
    t0, t1 = -0.22, math.pi + 0.22
    for i in range(seg_u + 1):
        t = t0 + (t1 - t0) * i / seg_u
        cx = R * math.cos(t)
        cz = height_cm * math.sin(t)
        # tangent of the centre line
        tx = -R * math.sin(t)
        tz = height_cm * math.cos(t)
        lt = math.hypot(tx, tz)
        tx, tz = tx / lt, tz / lt
        # in-plane normal (pointing away from the arch centre)
        nx, nz = tz, -tx
        if nx * cx + nz * cz < 0:
            nx, nz = -nx, -nz
        foot = 1.0 - max(0.0, math.sin(t))
        r_plane = thick_cm * (0.5 + 0.55 * foot)          # radial half-thickness
        r_depth = thick_cm * (0.75 + 0.9 * foot)          # half-depth along y
        for j in range(seg_v + 1):
            p = 2.0 * math.pi * j / seg_v
            ox = math.cos(p)
            oy = math.sin(p)
            bx = cx + nx * ox * r_plane
            bz = cz + nz * ox * r_plane
            by = oy * r_depth
            d = 1.0 + 0.18 * _hash_noise(bx, by, bz, seed) + 0.06 * _hash_noise(bx * 3.1, by * 2.7, bz * 3.3, seed + 4)
            px = cx + nx * ox * r_plane * d
            pz = cz + nz * ox * r_plane * d
            py = by * d
            verts.append((px, py, pz))
            gx, gy, gz = nx * ox / r_plane, oy / r_depth, nz * ox / r_plane
            lg = math.sqrt(gx * gx + gy * gy + gz * gz) or 1.0
            norms.append((gx / lg, gy / lg, gz / lg))
            uvs.append((i / 12.0, j / 4.0))
    w = seg_v + 1
    for i in range(seg_u):
        for j in range(seg_v):
            a = i * w + j
            b = a + w
            c = b + 1
            d = a + 1
            tris.append((a, b, c))
            tris.append((a, c, d))
    # Orientation check: make faces point along the outward normals (right-handed math convention).
    if tris:
        a, b, c = tris[0]
        A, B, C = verts[a], verts[b], verts[c]
        u = [B[k] - A[k] for k in range(3)]
        v = [C[k] - A[k] for k in range(3)]
        fn = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        if sum(fn[k] * norms[a][k] for k in range(3)) < 0:
            tris = [(x, z, y) for (x, y, z) in tris]
    # feet into the ground
    sink = 0.15 * height_cm
    verts = [(x, y, z - sink) for (x, y, z) in verts]
    return verts, norms, uvs, tris


def bounds(verts):
    return [(min(v[k] for v in verts), max(v[k] for v in verts)) for k in range(3)]


# ----------------------------------------------------------------------------- rotations (Unreal convention)

def rot_matrix(pitch, yaw, roll):
    """Axes of FRotationMatrix(FRotator(pitch, yaw, roll)) as rows X, Y, Z (degrees)."""
    p, y, r = math.radians(pitch), math.radians(yaw), math.radians(roll)
    SP, CP = math.sin(p), math.cos(p)
    SY, CY = math.sin(y), math.cos(y)
    SR, CR = math.sin(r), math.cos(r)
    X = (CP * CY, CP * SY, SP)
    Y = (SR * SP * CY - CR * SY, SR * SP * SY + CR * CY, -SR * CP)
    Z = (-(CR * SP * CY + SR * SY), CY * SR - CR * SP * SY, CR * CP)
    return X, Y, Z


def rotate(m, v):
    X, Y, Z = m
    return (v[0] * X[0] + v[1] * Y[0] + v[2] * Z[0],
            v[0] * X[1] + v[1] * Y[1] + v[2] * Z[1],
            v[0] * X[2] + v[1] * Y[2] + v[2] * Z[2])


# ----------------------------------------------------------------------------- primitives + palms (real-city maps)

def _orient_out(verts, tris, centre_fn):
    """Flip triangles whose right-handed normal points towards centre_fn(face centroid)."""
    out = []
    for a, b, c in tris:
        A, B, C = verts[a], verts[b], verts[c]
        u = [B[k] - A[k] for k in range(3)]
        v = [C[k] - A[k] for k in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        m = [(A[k] + B[k] + C[k]) / 3 for k in range(3)]
        cc = centre_fn(m)
        d = [m[k] - cc[k] for k in range(3)]
        out.append((a, b, c) if sum(n[k] * d[k] for k in range(3)) >= 0 else (a, c, b))
    return out


def box_mesh():
    """Unit cube matching /Engine/BasicShapes/Cube: 100 cm, centred, flat-shaded."""
    verts, norms, uvs, tris = [], [], [], []
    for axis in range(3):
        for s in (-1, 1):
            n = [0.0, 0.0, 0.0]
            n[axis] = float(s)
            a1, a2 = [k for k in range(3) if k != axis]
            base = len(verts)
            for (p, q) in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                v = [0.0, 0.0, 0.0]
                v[axis] = 50.0 * s
                v[a1] = 50.0 * p
                v[a2] = 50.0 * q
                verts.append(tuple(v))
                norms.append(tuple(n))
                uvs.append(((p + 1) / 2, (q + 1) / 2))
            tris += [(base, base + 1, base + 2), (base, base + 2, base + 3)]
    return verts, norms, uvs, _orient_out(verts, tris, lambda m: (0.0, 0.0, 0.0))


def cylinder_mesh(seg=16):
    """Matches /Engine/BasicShapes/Cylinder: radius 50 cm, height 100 cm, centred, axis Z, capped."""
    verts, norms, uvs, tris = [], [], [], []
    for i in range(seg + 1):
        a = 2 * math.pi * i / seg
        ca, sa = math.cos(a), math.sin(a)
        for z in (-50.0, 50.0):
            verts.append((50 * ca, 50 * sa, z))
            norms.append((ca, sa, 0.0))
            uvs.append((i / seg, (z + 50) / 100))
    for i in range(seg):
        a, b, c, d = 2 * i, 2 * i + 2, 2 * i + 3, 2 * i + 1
        tris += [(a, b, c), (a, c, d)]
    side = _orient_out(verts, tris, lambda m: (0.0, 0.0, m[2]))
    for z in (-50.0, 50.0):
        base = len(verts)
        verts.append((0.0, 0.0, z))
        norms.append((0.0, 0.0, 1.0 if z > 0 else -1.0))
        uvs.append((0.5, 0.5))
        for i in range(seg):
            a = 2 * math.pi * i / seg
            verts.append((50 * math.cos(a), 50 * math.sin(a), z))
            norms.append((0.0, 0.0, 1.0 if z > 0 else -1.0))
            uvs.append((0.5 + 0.5 * math.cos(a), 0.5 + 0.5 * math.sin(a)))
        cap = [(base, base + 1 + i, base + 1 + (i + 1) % seg) for i in range(seg)]
        side += _orient_out(verts, cap, lambda m, z=z: (0.0, 0.0, z - (1.0 if z > 0 else -1.0)))
    return verts, norms, uvs, side


def sphere_mesh(seg_u=24, seg_v=12):
    """Radius 50 cm, centred (like /Engine/BasicShapes/Sphere)."""
    verts, norms, uvs, tris = [], [], [], []
    for j in range(seg_v + 1):
        th = math.pi * j / seg_v
        for i in range(seg_u + 1):
            ph = 2 * math.pi * i / seg_u
            n = (math.sin(th) * math.cos(ph), math.sin(th) * math.sin(ph), math.cos(th))
            verts.append((50 * n[0], 50 * n[1], 50 * n[2]))
            norms.append(n)
            uvs.append((i / seg_u, j / seg_v))
    w = seg_u + 1
    for j in range(seg_v):
        for i in range(seg_u):
            a = j * w + i
            if j > 0:
                tris.append((a, a + 1, a + w + 1))
            if j < seg_v - 1:
                tris.append((a, a + w + 1, a + w))
    return verts, norms, uvs, _orient_out(verts, tris, lambda m: (0.0, 0.0, 0.0))


PALMS = [  # (trunk height cm, base radius, top radius, curve cm, frond length cm, fronds)
    (1650.0, 24.0, 15.0, 90.0, 360.0, 18),    # tall slender fan palm (the LA boulevard silhouette)
    (950.0, 38.0, 30.0, 40.0, 470.0, 22),     # stockier date palm
]


def _palm_top(v):
    H, r0, r1, curve = PALMS[v][:4]
    return curve, 0.0, H


def palm_trunk(v=0, seg=10, rings=14):
    H, r0, r1, curve = PALMS[v][:4]
    verts, norms, uvs, tris = [], [], [], []
    for j in range(rings + 1):
        t = j / rings
        z = H * t
        cx = curve * t * t
        r = r0 + (r1 - r0) * t + (10.0 if t > 0.93 else 0.0) + 3.0 * math.sin(t * 40.0)
        for i in range(seg + 1):
            a = 2 * math.pi * i / seg
            verts.append((cx + r * math.cos(a), r * math.sin(a), z - 30.0))
            norms.append((math.cos(a), math.sin(a), 0.0))
            uvs.append((i / seg, t * H / 200.0))
    w = seg + 1
    for j in range(rings):
        for i in range(seg):
            a = j * w + i
            tris += [(a, a + 1, a + w + 1), (a, a + w + 1, a + w)]
    tris = _orient_out(verts, tris, lambda m: (curve * (m[2] / H) ** 2, 0.0, m[2]))
    return verts, norms, uvs, tris


def palm_crown(v=0, seg=7):
    """Fronds as V-keeled strips arching out and drooping, both faces emitted (any material works)."""
    H, r0, r1, curve, L, nf = PALMS[v]
    tx, ty, tz = _palm_top(v)
    tz -= 20.0
    verts, norms, uvs, tris = [], [], [], []
    for f in range(nf):
        az = 2 * math.pi * f / nf + (0.35 if f % 2 else 0.0)
        upper = f % 2 == 0
        rise, droop = (140.0, 330.0) if upper else (40.0, 380.0)
        if v == 1:
            rise, droop = rise * 0.7, droop * 0.85
        dx, dy = math.cos(az), math.sin(az)
        px, py = -dy, dx
        Lf = L * (0.9 if upper else 1.0)
        base = len(verts)
        for k in range(seg + 1):
            t = k / seg
            cx = tx + dx * Lf * t
            cy = ty + dy * Lf * t
            cz = tz + rise * t - droop * t * t
            wid = (55.0 if v == 0 else 42.0) * (math.sin(math.pi * min(t * 1.1, 1.0)) ** 0.6) + 4.0
            keel = 0.35 * wid
            for s in (-1, 0, 1):
                verts.append((cx + px * wid * s, cy + py * wid * s, cz + (keel if s == 0 else 0.0)))
                norms.append((0.0, 0.0, 1.0))
                uvs.append((t, (s + 1) / 2))
        for k in range(seg):
            a = base + 3 * k
            b = a + 3
            for (p, q) in ((0, 1), (1, 2)):
                tris += [(a + p, b + p, b + q), (a + p, b + q, a + q)]
    up = _orient_out(verts, tris, lambda m: (m[0], m[1], m[2] - 100.0))
    n0 = len(verts)
    verts += list(verts)
    norms += [(0.0, 0.0, -1.0)] * n0
    uvs += list(uvs)
    down = [(a + n0, c + n0, b + n0) for (a, b, c) in up]
    return verts, norms, uvs, up + down
