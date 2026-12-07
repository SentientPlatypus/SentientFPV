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
