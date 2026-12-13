"""War Mode anime-style NPCs: CC0 VRoid sample avatars -> lean, game-ready skinned GLBs with baked loop animations.

Runs in Blender 4.x (headless):

    blender -b --python Tools/make_anime_npcs.py -- <src.vrm> <out_dir> <Name> [--preview]

The committed outputs live in Tools/npc_models/ (<Name>.glb + <Name>.json); Tools/import_anime_npcs.py imports them.
Regenerate them all (box / Linux; sources from https://github.com/madjin/vrm-samples, CC0 per the VRM meta):

    for n in HairSample_Male Sakurada_Fumiriya HairSample_Female Victoria_Rubin Darkness_Shibu; do
      curl -sL -o $n.vrm https://github.com/madjin/vrm-samples/raw/master/vroid/beta/$n.vrm
      blender -b --python Tools/make_anime_npcs.py -- $n.vrm Tools/npc_models $n
    done

What it does, per model:
  * imports the VRM (VRM 0.x is plain glTF 2.0 + extensions),
  * drops morph targets, spring-bone colliders and every non-humanoid bone (hair / skirt joints, eyes, fingers):
    their skin weights go to the nearest kept ancestor, leaving a 23-bone skeleton that is cheap to animate,
  * decimates hair / body, joins everything into one mesh with ONE material over one 2048 texture atlas
    (every source material's texture is packed into it and the UVs remapped), so each NPC is one draw call,
  * writes a region mask into the vertex colours (R hair, G top, B bottom, A skin) so the Unreal material can
    recolour hair / clothes / skin per NPC,
  * keys three in-place loops on the rig: Idle (3 s), Walk (1 s cycle @ 1.4 m/s), Run (0.66 s cycle @ 3.6 m/s),
  * exports <out_dir>/<Name>.glb (mesh + skin + animations) and <out_dir>/T_Npc_<Name>.png (the atlas).

Sources are the CC0 VRoid sample avatars (pixiv); see Content/WarData/NPCs/LICENSE.txt.
"""
import math
import os
import shutil
import sys

import bpy
import numpy as np
from mathutils import Matrix, Quaternion, Vector

KEEP = ["Root", "J_Bip_C_Hips", "J_Bip_C_Spine", "J_Bip_C_Chest", "J_Bip_C_UpperChest", "J_Bip_C_Neck", "J_Bip_C_Head"]
for _s in "LR":
    KEEP += [f"J_Bip_{_s}_{b}" for b in ("Shoulder", "UpperArm", "LowerArm", "Hand", "UpperLeg", "LowerLeg", "Foot", "ToeBase")]

ATLAS = 2048
PAD = 6
FPS = 30


def log(*a):
    print("[npc]", *a, flush=True)


def category(mat_name):
    n = mat_name.upper()
    if "HAIR" in n:
        return (1, 0, 0, 0)
    if "TOPS" in n or "ONEPIECE" in n:
        return (0, 1, 0, 0)
    if "BOTTOMS" in n:
        return (0, 0, 1, 0)
    if n.endswith("_SKIN") or "_SKIN" in n:
        return (0, 0, 0, 1)
    return (0, 0, 0, 0)


def base_image(mat):
    if not mat or not mat.node_tree:
        return None
    imgs = [n.image for n in mat.node_tree.nodes if n.type == "TEX_IMAGE" and n.image]
    for n in mat.node_tree.nodes:
        if n.type == "BSDF_PRINCIPLED":
            for l in n.inputs["Base Color"].links:
                if l.from_node.type == "TEX_IMAGE" and l.from_node.image:
                    return l.from_node.image
    return imgs[0] if imgs else None


def img_array(img):
    w, h = img.size
    a = np.empty(w * h * 4, dtype=np.float32)
    img.pixels.foreach_get(a)
    return a.reshape(h, w, 4)


def resize(arr, w, h):
    """Box / bilinear resample (numpy) to w x h."""
    sh, sw = arr.shape[:2]
    if (sw, sh) == (w, h):
        return arr
    # integer box-downsample first, then bilinear
    while sw >= 2 * w and sh >= 2 * h and sw % 2 == 0 and sh % 2 == 0:
        arr = arr.reshape(sh // 2, 2, sw // 2, 2, 4).mean(axis=(1, 3))
        sh, sw = arr.shape[:2]
    if (sw, sh) == (w, h):
        return arr
    ys = (np.arange(h) + 0.5) * sh / h - 0.5
    xs = (np.arange(w) + 0.5) * sw / w - 0.5
    y0 = np.clip(np.floor(ys).astype(int), 0, sh - 1)
    x0 = np.clip(np.floor(xs).astype(int), 0, sw - 1)
    y1 = np.clip(y0 + 1, 0, sh - 1)
    x1 = np.clip(x0 + 1, 0, sw - 1)
    fy = np.clip(ys - y0, 0, 1)[:, None, None]
    fx = np.clip(xs - x0, 0, 1)[None, :, None]
    top = arr[y0][:, x0] * (1 - fx) + arr[y0][:, x1] * fx
    bot = arr[y1][:, x0] * (1 - fx) + arr[y1][:, x1] * fx
    return top * (1 - fy) + bot * fy


def shelf_pack(sizes, W, H, pad):
    """sizes: list of (w, h). Returns list of (x, y) or None if it doesn't fit."""
    order = sorted(range(len(sizes)), key=lambda i: (-sizes[i][1], -sizes[i][0]))
    pos = [None] * len(sizes)
    x = y = 0
    row_h = 0
    for i in order:
        w, h = sizes[i]
        if x + w + 2 * pad > W:
            x = 0
            y += row_h
            row_h = 0
        if y + h + 2 * pad > H:
            return None
        pos[i] = (x + pad, y + pad)
        x += w + 2 * pad
        row_h = max(row_h, h + 2 * pad)
    return pos


def build_atlas(meshes, out_png):
    mats = []
    for o in meshes:
        for m in o.data.materials:
            if m and m not in mats:
                mats.append(m)
    src = {}
    for m in mats:
        img = base_image(m)
        if img is None or img.size[0] == 0:
            log("material without texture:", m.name)
            continue
        src[m.name] = img
    names = list(src)
    scale = 0.5
    while True:
        sizes = []
        for n in names:
            w, h = src[n].size
            k = scale * min(1.0, 1024.0 / max(w, h) / scale) if max(w, h) * scale > 1024 else scale
            sizes.append((max(16, int(w * k)), max(16, int(h * k))))
        pos = shelf_pack(sizes, ATLAS, ATLAS, PAD)
        if pos is not None:
            break
        scale *= 0.9
    atlas = np.zeros((ATLAS, ATLAS, 4), dtype=np.float32)
    rects = {}
    lum = {0: [0.0, 0.0], 1: [0.0, 0.0], 2: [0.0, 0.0]}
    for n, (w, h), (x, y) in zip(names, sizes, pos):
        tile = resize(img_array(src[n]), w, h)
        cat = category(n)
        if max(cat[:3]) > 0:
            lin = np.where(tile[..., :3] <= 0.04045, tile[..., :3] / 12.92, ((tile[..., :3] + 0.055) / 1.055) ** 2.4)
            l = lin @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)
            wgt = (tile[..., 3] > 0.5).astype(np.float32)
            k = int(np.argmax(cat[:3]))
            lum[k][0] += float((l * wgt).sum())
            lum[k][1] += float(wgt.sum())
        padded = np.pad(tile, ((PAD, PAD), (PAD, PAD), (0, 0)), mode="edge")
        atlas[y - PAD:y + h + PAD, x - PAD:x + w + PAD] = padded
        rects[n] = (x / ATLAS, y / ATLAS, w / ATLAS, h / ATLAS)
    img = bpy.data.images.new("T_Npc_Atlas", ATLAS, ATLAS, alpha=True)
    img.pixels.foreach_set(atlas.ravel())
    img.filepath_raw = out_png
    img.file_format = "PNG"
    img.save()
    img.pack()
    log(f"atlas {len(names)} textures, scale {scale:.2f} -> {out_png}")
    refs = {k: (round(v[0] / v[1], 4) if v[1] > 0 else 0.25) for k, v in lum.items()}
    build_atlas.refs = {"HairRef": max(0.02, refs[0]), "TopRef": max(0.02, refs[1]), "BottomRef": max(0.02, refs[2])}
    # remap UVs
    for o in meshes:
        me = o.data
        uv = me.uv_layers.active
        if uv is None:
            continue
        co = np.empty(len(uv.data) * 2, dtype=np.float32)
        uv.data.foreach_get("uv", co)
        co = co.reshape(-1, 2)
        mi = np.empty(len(me.polygons), dtype=np.int32)
        me.polygons.foreach_get("material_index", mi)
        ls = np.empty(len(me.polygons), dtype=np.int32)
        me.polygons.foreach_get("loop_start", ls)
        lt = np.empty(len(me.polygons), dtype=np.int32)
        me.polygons.foreach_get("loop_total", lt)
        loop_mat = np.repeat(mi, lt)
        for si, m in enumerate(me.materials):
            if not m or m.name not in rects:
                continue
            x, y, w, h = rects[m.name]
            sel = loop_mat == si
            u = np.clip(co[sel, 0], 0.0, 1.0)
            v = np.clip(co[sel, 1], 0.0, 1.0)
            co[sel, 0] = x + u * w
            co[sel, 1] = y + v * h
        uv.data.foreach_set("uv", co.ravel())
    return img


def paint_mask(o):
    me = o.data
    if "NpcMask" in me.color_attributes:
        me.color_attributes.remove(me.color_attributes["NpcMask"])
    ca = me.color_attributes.new("NpcMask", "BYTE_COLOR", "CORNER")
    cols = np.zeros((len(me.loops), 4), dtype=np.float32)
    for p in me.polygons:
        m = me.materials[p.material_index] if p.material_index < len(me.materials) else None
        c = category(m.name) if m else (0, 0, 0, 0)
        cols[p.loop_start:p.loop_start + p.loop_total] = c
    ca.data.foreach_set("color", cols.ravel())
    me.color_attributes.active_color = ca
    me.color_attributes.render_color_index = me.color_attributes.find("NpcMask")


def merge_bones(arm, meshes):
    bones = arm.data.bones
    target = {}
    for b in bones:
        t = b
        while t is not None and t.name not in KEEP:
            t = t.parent
        target[b.name] = t.name if t is not None else "J_Bip_C_Hips"
    for o in meshes:
        vg = o.vertex_groups
        idx_to_name = {g.index: g.name for g in vg}
        for n in KEEP:
            if n not in vg:
                vg.new(name=n)
        keep_idx = {n: vg[n].index for n in KEEP}
        for v in o.data.vertices:
            acc = {}
            for ge in v.groups:
                nm = idx_to_name.get(ge.group)
                if nm is None or ge.weight <= 0:
                    continue
                t = target.get(nm, "J_Bip_C_Hips") if nm not in KEEP else nm
                acc[t] = acc.get(t, 0.0) + ge.weight
            for t, w in acc.items():
                vg[t].add([v.index], w, "REPLACE")
        for g in list(vg):
            if g.name not in KEEP:
                vg.remove(g)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    eb = arm.data.edit_bones
    for b in list(eb):
        if b.name not in KEEP:
            eb.remove(b)
    bpy.ops.object.mode_set(mode="OBJECT")
    log("bones kept:", len(arm.data.bones))


# ---------------------------------------------------------------------------------------------- animation

def rx(d):
    return Quaternion((1, 0, 0), math.radians(d))


def ry(d):
    return Quaternion((0, 1, 0), math.radians(d))


def rz(d):
    return Quaternion((0, 0, 1), math.radians(d))


def set_rot(arm, name, q_arm):
    """q_arm: rotation expressed in armature (T-pose rest) axes; converted to the bone's local frame."""
    pb = arm.pose.bones.get(name)
    if pb is None:
        return
    rest = pb.bone.matrix_local.to_quaternion()
    pb.rotation_mode = "QUATERNION"
    pb.rotation_quaternion = rest.inverted() @ q_arm @ rest


def set_loc(arm, name, off):
    pb = arm.pose.bones.get(name)
    if pb is None:
        return
    pb.location = pb.bone.matrix_local.to_3x3().inverted() @ Vector(off)


def pose(arm, t, kind, side_sign):
    """t in [0,1) of the loop."""
    p = 2.0 * math.pi * t
    s, c = math.sin(p), math.cos(p)
    # L arm points -X, R arm +X (character faces +Y, up +Z); side_sign = +1 for L.
    if kind == "Idle":
        b = math.sin(p)
        b2 = math.sin(2 * p + 0.6)
        set_loc(arm, "J_Bip_C_Hips", (0.006 * b, 0, -0.004 + 0.002 * b2))
        set_rot(arm, "J_Bip_C_Hips", rz(2.0 * b))
        set_rot(arm, "J_Bip_C_Spine", rx(-1.0 + 1.0 * b2) @ rz(-1.5 * b))
        set_rot(arm, "J_Bip_C_Chest", rx(0.8 * b2))
        set_rot(arm, "J_Bip_C_Neck", rx(2.0))
        set_rot(arm, "J_Bip_C_Head", rz(6.0 * math.sin(p + 1.2)) @ rx(2.0 * b2))
        thigh, knee_l, knee_r = 0.0, -3.0 - 2.0 * max(0, b), -3.0 - 2.0 * max(0, -b)
        set_rot(arm, "J_Bip_L_UpperLeg", ry(-2.0) @ rx(thigh))
        set_rot(arm, "J_Bip_R_UpperLeg", ry(2.0) @ rx(thigh))
        set_rot(arm, "J_Bip_L_LowerLeg", rx(knee_l))
        set_rot(arm, "J_Bip_R_LowerLeg", rx(knee_r))
        set_rot(arm, "J_Bip_L_Foot", rx(-knee_l * 0.5))
        set_rot(arm, "J_Bip_R_Foot", rx(-knee_r * 0.5))
        for sd, k in (("L", 1), ("R", -1)):
            set_rot(arm, f"J_Bip_{sd}_UpperArm", rx(2.0 * b2) @ ry(-k * 74.0) @ rz(-k * 6.0))
            set_rot(arm, f"J_Bip_{sd}_LowerArm", rz(-k * (14.0 + 2.0 * b2)))
            set_rot(arm, f"J_Bip_{sd}_Hand", rz(-k * 6.0))
        return
    run = kind == "Run"
    th_amp = 42.0 if run else 24.0
    th_off = 8.0 if run else 2.0
    knee_amp = 85.0 if run else 38.0
    knee_base = 22.0 if run else 5.0
    arm_amp = 38.0 if run else 17.0
    elbow = 82.0 if run else 14.0
    lean = -12.0 if run else -3.0
    bob = 0.045 if run else 0.02
    # hips: lowest at mid-stance (twice per cycle), slight yaw / roll
    set_loc(arm, "J_Bip_C_Hips", (0.012 * s * (0.5 if run else 1.0), 0, -bob * (0.5 + 0.5 * math.cos(2 * p)) - (0.05 if run else 0.0)))
    set_rot(arm, "J_Bip_C_Hips", rz(-(7.0 if run else 5.0) * s) @ ry(-2.5 * s))
    set_rot(arm, "J_Bip_C_Spine", rx(lean * 0.6) @ rz((5.0 if run else 3.5) * s))
    set_rot(arm, "J_Bip_C_Chest", rx(lean * 0.4) @ rz((6.0 if run else 3.5) * s))
    set_rot(arm, "J_Bip_C_Neck", rx(-lean * 0.5))
    set_rot(arm, "J_Bip_C_Head", rx(-lean * 0.4 + 1.5 * math.cos(2 * p)))
    for sd, k, ph in (("L", 1, 0.0), ("R", -1, math.pi)):
        ss, cc = math.sin(p + ph), math.cos(p + ph)
        thigh = th_off + th_amp * ss                       # + = forward
        knee = -(knee_base + knee_amp * max(0.0, cc) ** (1.5 if run else 1.2))  # bent while swinging forward
        if run:
            knee -= 25.0 * max(0.0, -ss) * max(0.0, -cc)    # heel kick behind
        foot = -(thigh + knee) * 0.55 + (10.0 * ss if not run else 15.0 * ss)
        set_rot(arm, f"J_Bip_{sd}_UpperLeg", rx(thigh))
        set_rot(arm, f"J_Bip_{sd}_LowerLeg", rx(knee))
        set_rot(arm, f"J_Bip_{sd}_Foot", rx(max(-35.0, min(35.0, foot))))
        swing = -arm_amp * ss                               # opposite to the same-side leg
        set_rot(arm, f"J_Bip_{sd}_UpperArm", rx(swing) @ ry(-k * (70.0 if run else 73.0)) @ rz(-k * (8.0 if run else -2.0)))
        set_rot(arm, f"J_Bip_{sd}_LowerArm", rz(-k * (elbow + (10.0 * max(0.0, -ss) if not run else 12.0 * ss))))
        set_rot(arm, f"J_Bip_{sd}_Hand", rz(-k * 8.0))


def key_action(arm, kind, seconds):
    frames = max(2, int(round(seconds * FPS)))
    act = bpy.data.actions.new(kind)
    act.use_fake_user = True
    arm.animation_data_create()
    arm.animation_data.action = act
    for f in range(frames + 1):
        for pb in arm.pose.bones:
            pb.rotation_mode = "QUATERNION"
            pb.rotation_quaternion = Quaternion()
            pb.location = Vector()
        pose(arm, (f % frames) / frames, kind, 1)
        for pb in arm.pose.bones:
            pb.keyframe_insert("rotation_quaternion", frame=f)
            if pb.name == "J_Bip_C_Hips":
                pb.keyframe_insert("location", frame=f)
    arm.animation_data.action = None
    return act


def preview(arm, mesh, out_png, kind="Walk", t=0.25):
    """Quick Cycles still for checking the conversion."""
    scn = bpy.context.scene
    scn.render.engine = "CYCLES"
    scn.cycles.samples = 16
    scn.cycles.device = "CPU"
    scn.render.resolution_x, scn.render.resolution_y = 480, 720
    arm.animation_data.action = bpy.data.actions[kind]
    scn.frame_set(int(t * (arm.animation_data.action.frame_range[1])))
    cam_data = bpy.data.cameras.new("Cam")
    cam = bpy.data.objects.new("Cam", cam_data)
    scn.collection.objects.link(cam)
    cam.location = (1.6, 2.6, 1.2)
    cam.rotation_euler = (math.radians(86), 0, math.radians(148))
    cam_data.lens = 50
    scn.camera = cam
    sun = bpy.data.objects.new("Sun", bpy.data.lights.new("Sun", "SUN"))
    sun.data.energy = 4.0
    sun.rotation_euler = (math.radians(40), math.radians(10), math.radians(150))
    scn.collection.objects.link(sun)
    world = bpy.data.worlds.new("W")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (0.6, 0.7, 0.85, 1)
    world.node_tree.nodes["Background"].inputs[1].default_value = 0.8
    scn.world = world
    scn.render.filepath = out_png
    bpy.ops.render.render(write_still=True)


def main():
    argv = sys.argv[sys.argv.index("--") + 1:]
    src, out_dir, name = argv[0], argv[1], argv[2]
    want_preview = "--preview" in argv
    os.makedirs(out_dir, exist_ok=True)
    tmp = os.path.join(out_dir, f"_{name}_src.glb")
    shutil.copy(src, tmp)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=tmp)
    os.remove(tmp)
    arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
    meshes = []
    for o in list(bpy.data.objects):
        if o.type == "MESH" and len(o.vertex_groups) > 0 and len(o.data.polygons) > 200:
            meshes.append(o)
        elif o.type != "ARMATURE":
            bpy.data.objects.remove(o, do_unlink=True)
    tris0 = 0
    for o in meshes:
        if o.data.shape_keys:
            o.shape_key_clear()
        tris0 += sum(len(p.vertices) - 2 for p in o.data.polygons)
    merge_bones(arm, meshes)
    for o in meshes:
        paint_mask(o)
    atlas = build_atlas(meshes, os.path.join(out_dir, f"T_Npc_{name}.png"))
    # decimate (keeps UVs / vertex colours / weights interpolated)
    for o in meshes:
        n = o.name.lower()
        ratio = 0.42 if "hair" in n else (0.7 if "body" in n else 1.0)
        if ratio < 1.0:
            mod = o.modifiers.new("Dec", "DECIMATE")
            mod.ratio = ratio
            mod.use_collapse_triangulate = True
            bpy.context.view_layer.objects.active = o
            # the armature modifier must stay last in the stack
            while o.modifiers.find("Dec") > 0:
                bpy.ops.object.modifier_move_up(modifier="Dec")
            bpy.ops.object.modifier_apply(modifier="Dec")
    # one material
    mat = bpy.data.materials.new(f"M_Npc_{name}")
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes["Principled BSDF"]
    tn = mat.node_tree.nodes.new("ShaderNodeTexImage")
    tn.image = atlas
    mat.node_tree.links.new(tn.outputs["Color"], bsdf.inputs["Base Color"])
    mat.node_tree.links.new(tn.outputs["Alpha"], bsdf.inputs["Alpha"])
    bsdf.inputs["Roughness"].default_value = 0.9
    mat.blend_method = "CLIP" if hasattr(mat, "blend_method") else mat.blend_method
    for o in meshes:
        o.data.materials.clear()
        o.data.materials.append(mat)
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    bpy.ops.object.join()
    body = bpy.context.view_layer.objects.active
    body.name = f"SK_Npc_{name}"
    tris = sum(len(p.vertices) - 2 for p in body.data.polygons)
    log(f"{name}: {tris0} -> {tris} tris, {len(body.data.vertices)} verts")
    # animations
    bpy.context.scene.render.fps = FPS
    key_action(arm, "Idle", 3.0)
    key_action(arm, "Walk", 1.0)
    key_action(arm, "Run", 0.66)
    for a in bpy.data.actions:
        if a.name not in ("Idle", "Walk", "Run"):
            bpy.data.actions.remove(a)
    arm.animation_data.action = bpy.data.actions["Idle"]
    glb = os.path.join(out_dir, f"{name}.glb")
    kw = dict(filepath=glb, export_format="GLB", export_animations=True, export_skins=True, export_morph=False,
              export_force_sampling=True, export_yup=True, export_apply=False, export_texcoords=True,
              export_normals=True, use_selection=False)
    for k, v in (("export_animation_mode", "ACTIONS"), ("export_vertex_color", "ACTIVE"),
                 ("export_all_vertex_colors", False), ("export_active_vertex_color_when_no_material", True)):
        kw[k] = v
    try:
        bpy.ops.export_scene.gltf(**kw)
    except TypeError as e:
        log("export arg fallback:", e)
        for k in ("export_vertex_color", "export_all_vertex_colors", "export_active_vertex_color_when_no_material"):
            kw.pop(k, None)
        kw["export_colors"] = True
        bpy.ops.export_scene.gltf(**kw)
    log("wrote", glb, os.path.getsize(glb) // 1024, "KB")
    import json
    meta = dict(build_atlas.refs, name=name, tris=tris, source=os.path.basename(src), license="CC0-1.0 (VRoid sample avatar, pixiv)")
    with open(os.path.join(out_dir, f"{name}.json"), "w") as fh:
        json.dump(meta, fh, indent=1)
    if not want_preview:
        os.remove(os.path.join(out_dir, f"T_Npc_{name}.png"))
    if want_preview:
        for kind, t in (("Walk", 0.25), ("Run", 0.25), ("Idle", 0.0)):
            preview(arm, body, os.path.join(out_dir, f"preview_{name}_{kind}.png"), kind, t)


main()
