"""Procedural NYC street furniture and flower-bed clumps (glTF Y-up metres, +X = the prop's "front")."""
import math, random
import numpy as np

C = {"dark": (0.025, 0.027, 0.028), "green": (0.015, 0.07, 0.035), "galv": (0.18, 0.19, 0.2), "red": (0.35, 0.02, 0.015),
     "yellow": (0.65, 0.38, 0.01), "blue": (0.01, 0.05, 0.22), "white": (0.75, 0.75, 0.72), "wood": (0.12, 0.07, 0.035),
     "glass": (0.06, 0.09, 0.1), "orange": (0.8, 0.16, 0.01), "leaf": (0.03, 0.11, 0.015), "pink": (0.65, 0.08, 0.2),
     "lamp": (1.0, 0.85, 0.6)}


def build(write_glb, Prim, ring_walls, out):
    def cyl(pr, x, y0, z, r0, h, col, r1=None, n=8):
        r1 = r0 if r1 is None else r1
        for i in range(n):
            a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
            m = (a + b) / 2
            pr.add([(x + r0 * math.cos(a), y0, z + r0 * math.sin(a)), (x + r0 * math.cos(b), y0, z + r0 * math.sin(b)),
                    (x + r1 * math.cos(b), y0 + h, z + r1 * math.sin(b)), (x + r1 * math.cos(a), y0 + h, z + r1 * math.sin(a))],
                   (math.cos(m), 0, math.sin(m)), [0, 2, 1, 0, 3, 2], None, (*col, 1))
        top = [(x + r1 * math.cos(2 * math.pi * i / n), y0 + h, z + r1 * math.sin(2 * math.pi * i / n)) for i in range(n)]
        pr.add(top, (0, 1, 0), [k for i in range(1, n - 1) for k in (0, i + 1, i)], None, (*col, 1))

    def box(pr, x, y0, z, sx, sy, sz, col):
        pts = np.array([(x - sx / 2, z - sz / 2), (x + sx / 2, z - sz / 2), (x + sx / 2, z + sz / 2), (x - sx / 2, z + sz / 2)])
        ring_walls(pr, pts, y0, y0 + sy, (*col, 1))
        pr.add([(a, y0 + sy, b) for a, b in pts], (0, 1, 0), [0, 2, 1, 0, 3, 2], None, (*col, 1))
        pr.add([(a, y0, b) for a, b in pts], (0, -1, 0), [0, 1, 2, 0, 2, 3], None, (*col, 1))

    def make(name, fn):
        pr = {"metal": Prim(), "light": Prim(), "glass": Prim()}
        fn(pr["metal"], pr["light"], pr["glass"])
        write_glb(f"{out}/prop_{name}.glb", {"p_" + k: v for k, v in pr.items()})

    def cobra(m, l, g):
        cyl(m, 0, 0, 0, 0.14, 8.6, C["galv"], 0.08)
        box(m, 1.1, 8.45, 0, 2.2, 0.08, 0.08, C["galv"])
        box(m, 2.35, 8.32, 0, 0.7, 0.18, 0.32, C["galv"])
        box(l, 2.35, 8.28, 0, 0.5, 0.05, 0.24, C["lamp"])

    def crook(m, l, g):
        cyl(m, 0, 0, 0, 0.11, 4.2, C["dark"], 0.07)
        box(m, 0, 4.2, 0, 0.5, 0.08, 0.5, C["dark"])
        cyl(l, 0, 3.75, 0, 0.2, 0.45, C["lamp"], 0.24)

    def mast(m, l, g):
        cyl(m, 0, 0, 0, 0.17, 6.6, C["galv"], 0.11)
        box(m, 3.2, 6.25, 0, 6.4, 0.12, 0.12, C["galv"])
        for x in (3.6, 6.1):
            box(m, x, 5.35, 0, 0.36, 0.95, 0.36, C["yellow"])
            box(l, x - 0.19, 6.0, 0, 0.02, 0.2, 0.2, (0.9, 0.03, 0.01))

    def ped(m, l, g):
        cyl(m, 0, 0, 0, 0.09, 3.0, C["galv"])
        box(m, 0, 2.55, 0, 0.3, 0.4, 0.4, C["dark"])
        box(l, 0.16, 2.6, 0, 0.02, 0.28, 0.28, (0.9, 0.35, 0.03))

    def sign(m, l, g):
        cyl(m, 0, 0, 0, 0.04, 3.0, C["galv"])
        box(m, 0, 3.0, 0, 0.9, 0.22, 0.03, C["green"])
        box(m, 0, 2.3, 0, 0.45, 0.6, 0.03, C["white"])

    def hydrant(m, l, g):
        cyl(m, 0, 0, 0, 0.14, 0.55, C["red"])
        cyl(m, 0, 0.55, 0, 0.17, 0.12, C["galv"], 0.07)
        box(m, 0, 0.32, 0, 0.42, 0.12, 0.12, C["red"])

    def litter(m, l, g):
        cyl(m, 0, 0, 0, 0.28, 0.95, C["green"], 0.34, 12)

    def mailbox(m, l, g):
        box(m, 0, 0.15, 0, 0.55, 0.95, 0.6, C["blue"])
        cyl(m, 0, 1.1, 0, 0.27, 0.15, C["blue"], 0.1)
        for z in (-0.22, 0.22):
            box(m, 0, 0, z, 0.45, 0.15, 0.06, C["dark"])

    def shelter(m, l, g):
        for x in (-1.9, 1.9):
            for z in (-0.65, 0.65):
                box(m, x, 0, z, 0.08, 2.5, 0.08, C["dark"])
        box(m, 0, 2.5, 0, 4.1, 0.1, 1.6, C["galv"])
        box(g, 0, 0.3, -0.68, 3.7, 2.0, 0.02, C["glass"])
        box(l, 1.9, 0.5, 0, 0.1, 1.7, 1.1, (0.6, 0.65, 0.75))

    def subway(m, l, g):
        for z in (-0.9, 0.9):
            box(m, 0, 1.0, z, 3.6, 0.08, 0.08, C["green"])
            for x in np.linspace(-1.8, 1.8, 16):
                box(m, x, 0, z, 0.04, 1.0, 0.04, C["green"])
        cyl(m, 1.85, 0, 0.95, 0.05, 2.4, C["green"])
        cyl(l, 1.85, 2.4, 0.95, 0.17, 0.3, (0.1, 0.75, 0.2), 0.1)
        box(m, -0.3, 0.001, 0, 2.8, 0.01, 1.6, (0.004, 0.004, 0.004))

    def linknyc(m, l, g):
        box(m, 0, 0, 0, 0.9, 2.9, 0.28, C["galv"])
        for z in (-0.15, 0.15):
            box(l, 0, 1.0, z, 0.62, 1.15, 0.01, (0.18, 0.35, 0.65))

    def news(m, l, g):
        box(m, 0, 0, 0, 3.0, 2.4, 1.5, C["green"])
        box(m, 0, 2.4, 0.2, 3.4, 0.12, 2.0, C["dark"])
        box(l, 0, 1.0, 0.76, 2.4, 1.1, 0.01, (0.5, 0.38, 0.25))

    def scaffold(m, l, g):
        # the green sidewalk shed: deck on posts along +X
        for x in (-3.0, 0.0, 3.0):
            for z in (-1.3, 1.3):
                box(m, x, 0, z, 0.12, 3.0, 0.12, C["galv"])
        box(m, 0, 3.0, 0, 6.4, 0.2, 3.0, C["dark"])
        for z in (-1.5, 1.5):
            box(m, 0, 3.2, z, 6.4, 1.1, 0.08, C["green"])

    def bench(m, l, g):
        box(m, 0, 0.42, 0, 1.8, 0.06, 0.5, C["wood"])
        box(m, 0, 0.55, -0.26, 1.8, 0.42, 0.06, C["wood"])
        for x in (-0.8, 0.8):
            box(m, x, 0, 0, 0.08, 0.42, 0.45, C["dark"])

    def rack(m, l, g):
        for x in (-0.6, 0.0, 0.6):
            box(m, x, 0, 0, 0.05, 0.85, 0.05, C["galv"])
        box(m, 0, 0.82, 0, 1.3, 0.05, 0.05, C["galv"])

    def planter(m, l, g):
        box(m, 0, 0, 0, 1.2, 0.55, 1.2, (0.3, 0.28, 0.25))
        cyl(m, 0, 0.55, 0, 0.55, 0.35, C["leaf"], 0.2)

    def cone(m, l, g):
        cyl(m, 0, 0, 0, 0.2, 0.75, C["orange"], 0.04)
        cyl(m, 0, 0.3, 0, 0.15, 0.14, C["white"], 0.12)

    def meter(m, l, g):
        cyl(m, 0, 0, 0, 0.04, 1.2, C["galv"])
        box(m, 0, 1.15, 0, 0.18, 0.3, 0.14, C["dark"])

    def flag(m, l, g):
        box(m, 0.9, 5.0, 0, 1.8, 0.06, 0.06, C["galv"])
        box(m, 1.25, 3.9, 0, 1.1, 1.1, 0.02, C["red"])

    for name, col in (("red", (0.25, 0.012, 0.012)), ("green", (0.012, 0.09, 0.045)), ("blue", (0.01, 0.03, 0.14)), ("black", (0.015, 0.015, 0.017))):
        def awning(m, l, g, col=col):
            m.add([(0.0, 3.1, -1.6), (0.0, 3.1, 1.6), (1.2, 2.55, 1.6), (1.2, 2.55, -1.6)], (0.42, 0.9, 0), [0, 1, 2, 0, 2, 3], None, (*col, 1))
            m.add([(0.0, 3.1, -1.6), (0.0, 3.1, 1.6), (1.2, 2.55, 1.6), (1.2, 2.55, -1.6)], (-0.42, -0.9, 0), [0, 2, 1, 0, 3, 2], None, (*col, 1))
            box(m, 1.2, 2.3, 0, 0.04, 0.25, 3.2, col)

        make("awning_" + name, awning)

    for name, fn in [("lamp_cobra", cobra), ("lamp_crook", crook), ("signal_mast", mast), ("signal_ped", ped),
                     ("street_sign", sign), ("hydrant", hydrant), ("litter", litter), ("mailbox", mailbox),
                     ("bus_shelter", shelter), ("subway", subway), ("linknyc", linknyc), ("newsstand", news),
                     ("scaffold", scaffold), ("bench", bench), ("bike_rack", rack), ("planter", planter),
                     ("cone", cone), ("meter", meter), ("flag", flag)]:
        make(name, fn)

    # flower clumps: leaves plus a cluster of small blooms
    for name, col in (("red", C["red"]), ("yellow", C["yellow"]), ("white", C["white"]), ("pink", C["pink"])):
        rng = random.Random(name)

        def clump(m, l, g, col=col):
            for _ in range(14):
                x, z, h = rng.uniform(-0.35, 0.35), rng.uniform(-0.35, 0.35), rng.uniform(0.1, 0.24)
                cyl(m, x, 0, z, 0.09, h * 0.8, C["leaf"], 0.02, 4)
                cyl(m, x, h * 0.75, z, 0.055, 0.04, col, 0.035, 5)

        make("flowers_" + name, clump)
