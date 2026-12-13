"""Prepare a creator-rigged character for the FPV War Mode: keep the model's own armature / skin weights / materials,
add Idle / Walk / Run loops that drive the model's NATIVE bones (no re-skeleton, no retarget onto a foreign rig), export GLB.

    blender -b --python make_anime_targets.py -- <src> <out.glb> <family> [--preview out_prefix] [--arm-down DEG] [--tex 1024]

family = which bone-naming scheme the creator used (mixamo, jbip, gojo, genos, megumin, bip, valve, frieza).
Prints a one-line 'META {json}' (native height, facing, missing roles) that tools/import_anime_targets.py reads.
"""
import bpy, sys, os, re, math, json
from mathutils import Vector, Quaternion, Matrix

FPS = 30
FAM = {
    "mixamo": dict(sides=("left", "right"), hips="mixamorig:hips", spine="mixamorig:spine", chest="mixamorig:spine2", neck="mixamorig:neck",
                   head="mixamorig:head", uarm="mixamorig:{s}arm", farm="mixamorig:{s}forearm", thigh="mixamorig:{s}upleg",
                   shin="mixamorig:{s}leg", foot="mixamorig:{s}foot"),
    "jbip": dict(sides=("l", "r"), hips="j_bip_c_hips", spine="j_bip_c_spine", chest="j_bip_c_upperchest", neck="j_bip_c_neck",
                 head="j_bip_c_head", uarm="j_bip_{s}_upperarm", farm="j_bip_{s}_lowerarm", thigh="j_bip_{s}_upperleg",
                 shin="j_bip_{s}_lowerleg", foot="j_bip_{s}_foot"),
    "gojo": dict(sides=("left", "right"), hips="hips", spine="spine", chest="chest", neck="neck", head="head",
                 uarm="{s} arm", farm="{s} elbow", thigh="{s} leg", shin="{s} knee", foot="{s} ankle"),
    "genos": dict(sides=("l", "r"), hips="root.x", spine="spine_01.x", chest="spine_03.x", neck="neck.x", head="head.x",
                  uarm="arm_stretch.{s}", farm="forearm_stretch.{s}", thigh="thigh_stretch.{s}", shin="leg_stretch.{s}", foot="foot.{s}"),
    "megumin": dict(sides=("l", "r"), hips="pelvis", spine="spine1", chest="spine2", neck="neck", head="head",
                    uarm="uarm.{s}", farm="larm.{s}", thigh="thigh.{s}", shin="calf.{s}", foot="foot.{s}"),
    "bip": dict(sides=("l", "r"), hips="bip01 pelvis", spine="bip01 spine", chest="bip01 spine1", neck="bip01 neck", head="bip01 head",
                uarm="bip01 {s} upperarm", farm="bip01 {s} forearm", thigh="bip01 {s} thigh", shin="bip01 {s} calf", foot="bip01 {s} foot"),
    "valve": dict(sides=("l", "r"), hips="valvebiped.bip01_pelvis", spine="valvebiped.bip01_spine", chest="valvebiped.bip01_spine2",
                  neck="valvebiped.bip01_neck", head="valvebiped.bip01_head", uarm="valvebiped.bip01_{s}_upperarm",
                  farm="valvebiped.bip01_{s}_forearm", thigh="valvebiped.bip01_{s}_thigh", shin="valvebiped.bip01_{s}_calf",
                  foot="valvebiped.bip01_{s}_foot"),
    "frieza": dict(sides=("l", "r"), hips="hips", spine="spine", chest="chest", neck="neck", head="head",
                   uarm="upperarm.{s}", farm="lowerarm.{s}", thigh="upperleg.{s}", shin="lowerleg.{s}", foot="foot.{s}"),
}


def norm(n):
    n = n.lower()
    n = re.sub(r"_\d+$", "", n)
    for suf in ("_armature", "_motoko.qc_skeleton"):
        if n.endswith(suf):
            n = n[: -len(suf)]
    return n


def resolve_roles(arm, fam):
    f = FAM[fam]
    by = {}
    for b in arm.data.bones:
        by.setdefault(norm(b.name), b.name)
    roles, missing = {}, []
    for r in ("hips", "spine", "chest", "neck", "head"):
        if f[r] in by:
            roles[r] = by[f[r]]
        else:
            missing.append(r)
    for r in ("uarm", "farm", "thigh", "shin", "foot"):
        for sd, tag in zip(("L", "R"), f["sides"]):
            k = f[r].format(s=tag)
            if k in by:
                roles[f"{r}{sd}"] = by[k]
            else:
                missing.append(f"{r}{sd}:{k}")
    return roles, missing


def rot(axis, deg):
    return Quaternion(axis, math.radians(deg))


def build(arm, roles, arm_down_deg):
    """Static geometry (world space) needed by the gait generator."""
    W = arm.matrix_world
    A = W.to_quaternion()
    def head(n):
        return W @ arm.data.bones[n].head_local
    up = Vector((0, 0, 1))
    down = -up
    lat = (head(roles["uarmL"]) - head(roles["uarmR"]))
    lat.z = 0
    lat.normalize()
    fwd = lat.cross(up).normalized()
    g = dict(A=A, down=down, fwd=fwd, lat=lat, r=down.cross(fwd).normalized())
    # arm lowering (works for T-pose and A-pose alike): rotate the arm toward "down" until it is arm_down_deg from vertical
    lower = {}
    for sd in "LR":
        a = (head(roles[f"farm{sd}"]) - head(roles[f"uarm{sd}"])).normalized()
        alpha = math.degrees(a.angle(down))
        target = 90.0 - arm_down_deg   # angle left from vertical
        d = max(0.0, alpha - target)
        axis = a.cross(down)
        lower[sd] = Quaternion(axis.normalized(), math.radians(d)) if axis.length > 1e-5 and d > 0 else Quaternion()
    g["lower"] = lower
    g["Winv"] = W.to_3x3().inverted()
    return g


def pose_frame(g, roles, kind, ph):
    """-> dict role -> world-space delta quaternion (+ hips offset in metres)."""
    r = g["r"]
    two = 2 * math.pi
    D = {}
    if kind == "Idle":
        br = math.sin(two * ph)
        D["spine"] = rot(r, 1.2 * br)
        D["chest"] = rot(r, 1.6 * br)
        D["head"] = rot(r, -1.0 * br) @ rot(Vector((0, 0, 1)), 2.0 * math.sin(two * ph * 1))
        for sd, s in (("L", 1), ("R", -1)):
            sw = 2.0 * math.sin(two * ph + (0 if sd == "L" else math.pi))
            D[f"uarm{sd}"] = rot(r, sw) @ g["lower"][sd]
            D[f"farm{sd}"] = rot(r, sw + 7 + 2 * br) @ g["lower"][sd]
        hips = Vector((0, 0, 0.0))
        return D, hips
    run = kind == "Run"
    A_th, K, k0 = (52.0, 100.0, 12.0) if run else (27.0, 42.0, 4.0)
    A_arm, elbow0, elbowv = (48.0, 80.0, 12.0) if run else (20.0, 14.0, 10.0)
    lean = 11.0 if run else 2.0
    twist = 7.0 if run else 4.0
    bob = (0.05 if run else 0.014) * g['h']
    psi = {"L": two * ph, "R": two * ph + math.pi}
    D["hips"] = rot(Vector((0, 0, 1)), twist * math.sin(psi["L"])) @ rot(r, 0.0)
    D["spine"] = rot(Vector((0, 0, 1)), -twist * 0.7 * math.sin(psi["L"])) @ rot(r, lean * 0.6)
    D["chest"] = rot(Vector((0, 0, 1)), -twist * 0.5 * math.sin(psi["L"])) @ rot(r, lean * 0.5)
    D["head"] = rot(r, -lean * 0.9) @ rot(Vector((0, 0, 1)), twist * 0.8 * math.sin(psi["L"]))
    for sd in "LR":
        p = psi[sd]
        th = A_th * math.sin(p)
        knee = k0 + K * max(0.0, math.cos(p + 0.35)) ** 1.3
        D[f"thigh{sd}"] = rot(r, th)
        D[f"shin{sd}"] = rot(r, th - knee)
        D[f"foot{sd}"] = rot(r, 0.35 * th + (8.0 if run else 0) * max(0.0, math.cos(p)))
        q = psi["R" if sd == "L" else "L"]       # arms oppose the same-side leg
        asw = A_arm * math.sin(q)
        D[f"uarm{sd}"] = rot(r, asw) @ g["lower"][sd]
        D[f"farm{sd}"] = rot(r, asw + elbow0 + elbowv * (math.sin(q) if run else max(0.0, math.sin(q)) * 1.4)) @ g["lower"][sd]
    hips = Vector((0, 0, bob * (0.5 + 0.5 * math.cos(2 * psi["L"] + math.pi))))
    return D, hips


def key_action(arm, roles, g, kind, seconds):
    frames = max(2, int(round(seconds * FPS)))
    act = bpy.data.actions.new(kind)
    act.use_fake_user = True
    arm.animation_data_create()
    arm.animation_data.action = act
    A = g["A"]
    Ai = A.inverted()
    inv = {v: k for k, v in roles.items()}
    order = []
    def walk(b):
        order.append(b)
        for c in b.children:
            walk(c)
    for b in arm.data.bones:
        if b.parent is None:
            walk(b)
    rest = {b.name: b.matrix_local.to_quaternion() for b in arm.data.bones}
    for f in range(frames + 1):
        D, hips_off = pose_frame(g, roles, kind, (f % frames) / frames)
        acc = {}
        for b in order:
            Dp = acc[b.parent.name] if b.parent else Quaternion()
            role = inv.get(b.name)
            if role in D:
                Db = Ai @ D[role] @ A            # world delta -> armature-local delta
            else:
                Db = Dp
            acc[b.name] = Db
            if role in D:
                R = rest[b.name]
                q = R.inverted() @ Dp.inverted() @ Db @ R
                pb = arm.pose.bones[b.name]
                pb.rotation_mode = "QUATERNION"
                pb.rotation_quaternion = q
                pb.keyframe_insert("rotation_quaternion", frame=f)
                if role == "hips":
                    v = g['Winv'] @ hips_off
                    pb.location = R.inverted() @ v
                    pb.keyframe_insert("location", frame=f)
    arm.animation_data.action = None
    return act


def mesh_extent():
    """World-space height / bottom / centre of the skinned meshes at the current (bind) pose, outlier-robust."""
    import numpy as np
    dg = bpy.context.evaluated_depsgraph_get()
    zs, xs, ys = [], [], []
    for o in bpy.data.objects:
        if o.type != "MESH":
            continue
        oe = o.evaluated_get(dg)
        me = oe.to_mesh()
        n = len(me.vertices)
        if n:
            a = np.empty(n * 3, dtype=np.float32)
            me.vertices.foreach_get("co", a)
            a = a.reshape(-1, 3)
            M = np.array(oe.matrix_world)
            w = a @ M[:3, :3].T + M[:3, 3]
            zs.append(w[:, 2]); xs.append(w[:, 0]); ys.append(w[:, 1])
        oe.to_mesh_clear()
    z = np.concatenate(zs); x = np.concatenate(xs); y = np.concatenate(ys)
    lo, hi = float(np.percentile(z, 0.3)), float(np.percentile(z, 99.8))
    return hi - lo, lo, float(np.median(x)), float(np.median(y))


def shrink_textures(maxpx):
    for im in bpy.data.images:
        try:
            w, h = im.size
            if w > maxpx or h > maxpx:
                s = maxpx / max(w, h)
                im.scale(max(1, int(w * s)), max(1, int(h * s)))
        except Exception:
            pass


def preview(path, arm, kind, t, meta):
    scn = bpy.context.scene
    scn.render.engine = "CYCLES"
    scn.cycles.samples = 12
    scn.cycles.device = "CPU"
    scn.render.resolution_x, scn.render.resolution_y = 420, 600
    arm.animation_data.action = bpy.data.actions[kind]
    scn.frame_set(int(t * arm.animation_data.action.frame_range[1]))
    h = meta["height_m"]
    ox, oy, oz = meta["cx"], meta["cy"], meta["zlo"]
    cd = bpy.data.cameras.new("C")
    cam = bpy.data.objects.new("C", cd)
    scn.collection.objects.link(cam)
    fw = Vector(meta["facing"])
    tgt = Vector((ox, oy, oz + h * 0.5))
    pos = tgt + (fw * 0.8 + Vector((-fw.y, fw.x, 0)) * 0.6).normalized() * h * 2.2
    cam.location = pos
    d = tgt - pos
    cam.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()
    cd.lens = 50
    cd.clip_start = 0.05
    cd.clip_end = 200.0
    scn.camera = cam
    sun = bpy.data.objects.new("S", bpy.data.lights.new("S", "SUN"))
    sun.data.energy = 3.5
    sun.rotation_euler = cam.rotation_euler
    scn.collection.objects.link(sun)
    w = bpy.data.worlds.new("W")
    w.use_nodes = True
    w.node_tree.nodes["Background"].inputs[0].default_value = (0.7, 0.78, 0.9, 1)
    w.node_tree.nodes["Background"].inputs[1].default_value = 1.0
    scn.world = w
    scn.render.filepath = path
    bpy.ops.render.render(write_still=True)


def main():
    argv = sys.argv[sys.argv.index("--") + 1:]
    src, out, fam = argv[0], argv[1], argv[2]
    opt = lambda k, d: type(d)(argv[argv.index(k) + 1]) if k in argv else d
    arm_down = opt("--arm-down", 70.0)
    maxtex = opt("--tex", 1024)
    prev = opt("--preview", "")
    turn = opt("--turn", 0.0)
    target = opt("--height", 1.75)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if src.lower().endswith(".fbx"):
        bpy.ops.import_scene.fbx(filepath=src)
    else:
        bpy.ops.import_scene.gltf(filepath=src)
    for o in list(bpy.data.objects):
        if o.type in ("CAMERA", "LIGHT"):
            bpy.data.objects.remove(o, do_unlink=True)
    cands = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    arm = None
    for a in cands:
        roles, missing = resolve_roles(a, fam)
        if not missing:
            arm = a
            break
    if arm is None:
        print("META_FAIL", json.dumps(dict(missing=missing, bones=[b.name for b in cands[0].data.bones][:40])))
        sys.exit(3)
    for a in list(bpy.data.actions):
        bpy.data.actions.remove(a)
    if arm.animation_data:
        arm.animation_data_clear()
    for pb in arm.pose.bones:
        pb.rotation_mode = "QUATERNION"
        pb.location = (0, 0, 0)
        pb.rotation_quaternion = (1, 0, 0, 0)
        pb.scale = (1, 1, 1)
    bpy.context.view_layer.update()
    shrink_textures(maxtex)
    for o in list(bpy.data.objects):          # importer's bone-shape helper
        if o.type == "MESH" and o.name.startswith("Icosphere") and not o.vertex_groups:
            bpy.data.objects.remove(o, do_unlink=True)
    # normalise: uniform-scale the model's top node so it is ~target metres tall, stand it on z=0 at the origin
    height, zlo, cx, cy = mesh_extent()
    top = arm
    while top.parent:
        top = top.parent
    k = target / height
    top.scale = tuple(s * k for s in top.scale)
    bpy.context.view_layer.update()
    height, zlo, cx, cy = mesh_extent()
    top.location = top.location + Vector((-cx, -cy, -zlo))
    bpy.context.view_layer.update()
    height, zlo, cx, cy = mesh_extent()
    g = build(arm, roles, arm_down)
    g['h'] = height
    bpy.context.scene.render.fps = FPS
    key_action(arm, roles, g, "Idle", 3.0)
    key_action(arm, roles, g, "Walk", 1.1)
    key_action(arm, roles, g, "Run", 0.7)
    arm.animation_data.action = bpy.data.actions["Idle"]
    # measure: height = highest head-bone tip over lowest foot, + head allowance
    meta = dict(height_m=round(height, 3), zlo=round(zlo, 3), cx=round(cx, 3), cy=round(cy, 3), facing=[round(x, 3) for x in g["fwd"]], armature=arm.name,
                bones=len(arm.data.bones), roles=len(roles), family=fam, arm_scale=[round(x, 4) for x in arm.scale])
    print("META", json.dumps(meta))
    # UE's glTF importer makes one SkeletalMesh per glTF mesh/primitive; join the creator's mesh pieces into ONE skinned
    # mesh (materials become slots, skin weights / UVs / normals are kept) so the character is a single asset.
    skinned = [o for o in bpy.data.objects if o.type == "MESH" and any(m.type == "ARMATURE" and m.object == arm for m in o.modifiers)]
    for o in list(bpy.data.objects):
        if o.type == "MESH" and o not in skinned:
            bpy.data.objects.remove(o, do_unlink=True)
    for o in skinned:
        if o.data.shape_keys:
            o.shape_key_clear()
        for m in list(o.modifiers):
            if m.type != "ARMATURE":
                o.modifiers.remove(m)
        mw = o.matrix_world.copy()
        o.parent = None
        o.matrix_world = mw
    bpy.context.view_layer.update()
    if len(skinned) > 1:
        bpy.ops.object.select_all(action="DESELECT")
        for o in skinned:
            o.select_set(True)
        bpy.context.view_layer.objects.active = skinned[0]
        bpy.ops.object.join()
    joined = bpy.context.view_layer.objects.active if len(skinned) > 1 else (skinned[0] if skinned else None)
    if joined is not None:
        joined.name = os.path.splitext(os.path.basename(out))[0]
        joined.data.name = joined.name
    meta["meshes_joined"] = len(skinned)
    meta["material_slots"] = len(joined.data.materials) if joined else 0
    if abs(turn) > 1e-3 and joined is not None:
        rz = Matrix.Rotation(math.radians(turn), 4, "Z")
        bpy.context.view_layer.objects.active = arm
        bpy.ops.object.mode_set(mode="EDIT")
        for b in arm.data.edit_bones:
            b.transform(rz)
        bpy.ops.object.mode_set(mode="OBJECT")
        joined.data.transform(rz)
        bpy.context.view_layer.update()
    # Flatten: bake every world transform into the armature (rest bones) and the joined mesh so the exported file has
    # identity node transforms. UE's glTF import otherwise leaves some rigs at odd scales / offsets (bounds unusable).
    # Animation keys are bone-local; location keys are rescaled by the armature's world scale.
    if joined is not None:
        aw = arm.matrix_world.copy()
        arm_scale = aw.to_scale()
        bpy.context.view_layer.objects.active = arm
        bpy.ops.object.mode_set(mode="EDIT")
        for b in arm.data.edit_bones:
            b.transform(aw)
        bpy.ops.object.mode_set(mode="OBJECT")
        arm.parent = None
        arm.matrix_world = Matrix.Identity(4)
        mw = joined.matrix_world.copy()
        joined.parent = None
        joined.matrix_world = Matrix.Identity(4)
        joined.data.transform(mw)
        joined.parent = arm
        for o in list(bpy.data.objects):
            if o is not arm and o is not joined:
                bpy.data.objects.remove(o, do_unlink=True)
        if abs(arm_scale.x - 1.0) > 1e-5:
            for act in bpy.data.actions:
                for layer in getattr(act, "layers", []):
                    for strip in layer.strips:
                        for bag in getattr(strip, "channelbags", []):
                            for fc in bag.fcurves:
                                if fc.data_path.endswith(".location"):
                                    for kp in fc.keyframe_points:
                                        kp.co.y *= arm_scale.x
                                        kp.handle_left.y *= arm_scale.x
                                        kp.handle_right.y *= arm_scale.x
                if not getattr(act, "layers", None):
                    for fc in act.fcurves:
                        if fc.data_path.endswith(".location"):
                            for kp in fc.keyframe_points:
                                kp.co.y *= arm_scale.x
                                kp.handle_left.y *= arm_scale.x
                                kp.handle_right.y *= arm_scale.x
        bpy.context.view_layer.update()
        zs = [(joined.matrix_world @ v.co).z for v in joined.data.vertices]
        meta["flat_height_m"] = round(max(zs) - min(zs), 3)
    bpy.context.scene.frame_start, bpy.context.scene.frame_end = 0, 21
    kw = dict(filepath=out, export_format="GLB", export_animations=True, export_skins=True, export_morph=False,
              export_force_sampling=True, export_yup=True, export_apply=False, export_texcoords=True, export_normals=True,
              use_selection=False, export_animation_mode="ACTIONS", export_image_format="AUTO")
    bpy.ops.export_scene.gltf(**kw)
    print("WROTE", out, os.path.getsize(out) // 1024, "KB")
    if prev:
        for kind, t in (("Idle", 0.0), ("Walk", 0.2), ("Run", 0.2)):
            preview(f"{prev}_{kind}.png", arm, kind, t, meta)


main()
