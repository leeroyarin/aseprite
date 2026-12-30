"""Runs inside Blender for blend_import_test.py.

    blender -b --python blend_fixture.py -- make <out.blend> [frames]
    blender -b --python blend_fixture.py -- empty <out.blend>
    blender -b --python blend_fixture.py -- check <file.blend> <imported.glb>

"make" builds a small character: a skinned body, a cloth skirt pinned to it,
hair parented to the head bone, a smooth cape moved by a shape key, a walking
action (loops), an arm raise (doesn't) and a controller with root motion.
"check" plays the timeline again and compares every vertex with the GLB.
"""
import json
import math
import struct
import sys

import bpy
import numpy as np
from mathutils import Matrix

FRAMES = 36


def material(name, color):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*color, 1)
    return m


def mesh_object(name, vertices, faces, color, smooth=False):
    me = bpy.data.meshes.new(name)
    me.from_pydata(vertices, [], faces)
    me.materials.append(material(name, color))
    for p in me.polygons:
        p.use_smooth = smooth
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    return o


def box(x0, x1, y0, y1, z0, z1):
    v = [(x, y, z) for z in (z0, z1) for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1))]
    return v, [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]


def key_action(rig, name, poses):
    rig.animation_data_create().action = None
    action = bpy.data.actions.new(name)
    rig.animation_data.action = action
    for frame, bones in poses:
        for bone in rig.pose.bones:
            bone.rotation_mode = "XYZ"
            bone.rotation_euler = (math.radians(bones.get(bone.name, 0)), 0, 0)
            bone.keyframe_insert("rotation_euler", frame=frame)
    action.use_fake_user = True
    return action


def make(path, frames=FRAMES):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = 24
    scene.frame_start, scene.frame_end = 1, frames

    root = bpy.data.objects.new("Root Control", None)
    scene.collection.objects.link(root)
    arm = bpy.data.armatures.new("Rig")
    rig = bpy.data.objects.new("Rig", arm)
    scene.collection.objects.link(rig)
    rig.parent = root
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    parent = None
    for name, z0, z1 in (("Hips", 0.8, 1.1), ("Spine", 1.1, 1.6), ("Head", 1.6, 1.9)):
        b = arm.edit_bones.new(name)
        b.head, b.tail, b.parent = (0, 0, z0), (0, 0, z1), parent
        parent = b
    bpy.ops.object.mode_set(mode="OBJECT")

    v0, f0 = box(-0.15, 0.15, -0.1, 0.1, 0, 1.1)
    v1, f1 = box(-0.2, 0.2, -0.12, 0.12, 1.1, 1.6)
    v2, f2 = box(-0.1, 0.1, -0.1, 0.1, 1.6, 1.85)
    body = mesh_object("Body", v0 + v1 + v2,
                       f0 + [[i + 8 for i in f] for f in f1] + [[i + 16 for i in f] for f in f2],
                       (0.8, 0.1, 0.1))
    for i, bone in enumerate(("Hips", "Spine", "Head")):
        body.vertex_groups.new(name=bone).add(list(range(8 * i, 8 * i + 8)), 1, "REPLACE")
    body.vertex_groups["Hips"].add(list(range(8, 12)), 0.5, "REPLACE")
    body.vertex_groups["Spine"].add(list(range(8, 12)), 0.5, "REPLACE")
    body.modifiers.new("Armature", "ARMATURE").object = rig
    body.modifiers.new("Collision", "COLLISION")
    body.parent = rig

    n, rows = 12, 5
    skirt = mesh_object("Skirt", [
        ((0.24 + 0.05 * r) * math.cos(2 * math.pi * i / n),
         (0.24 + 0.05 * r) * math.sin(2 * math.pi * i / n), 1.1 - 0.14 * r)
        for r in range(rows) for i in range(n)],
        [(r * n + i, (r + 1) * n + i, (r + 1) * n + (i + 1) % n, r * n + (i + 1) % n)
         for r in range(rows - 1) for i in range(n)], (0.1, 0.1, 0.8))
    skirt.vertex_groups.new(name="Hips").add(list(range(n * rows)), 1, "REPLACE")
    skirt.vertex_groups.new(name="Pin").add(list(range(n)), 1, "REPLACE")
    skirt.modifiers.new("Armature", "ARMATURE").object = rig
    cloth = skirt.modifiers.new("Cloth", "CLOTH")
    cloth.settings.vertex_group_mass = "Pin"
    cloth.point_cache.frame_end = frames
    skirt.parent = rig

    v, f = box(-0.13, 0.13, -0.13, 0.13, 1.8, 1.95)
    hair = mesh_object("Hair", v, f, (0.8, 0.8, 0.8))
    hair.parent, hair.parent_type, hair.parent_bone = rig, "BONE", "Head"
    hair.matrix_parent_inverse = (rig.matrix_world @ arm.bones["Head"].matrix_local @
                                  Matrix.Translation((0, arm.bones["Head"].length, 0))).inverted()

    v = [(x * 0.1, 0.16, 1.5 - z * 0.12) for z in range(4) for x in range(-2, 3)]
    cape = mesh_object("Cape", v, [(z * 5 + x, z * 5 + x + 1, z * 5 + x + 6, z * 5 + x + 5)
                                   for z in range(3) for x in range(4)], (0.1, 0.7, 0.1), True)
    cape.parent = rig
    cape.shape_key_add(name="Basis")
    blow = cape.shape_key_add(name="Blow")
    for p, co in zip(blow.data, v):
        p.co = (co[0], co[1] + (1.5 - co[2]) * 0.8, co[2] + 0.05)
    for frame, value in ((1, 0), (FRAMES // 2, 1), (FRAMES, 0)):
        blow.value = value
        blow.keyframe_insert("value", frame=frame)

    key_action(rig, "Raise", [(1, {}), (13, {"Spine": -40, "Head": 20})])
    walk = key_action(rig, "Walk", [(1, {"Hips": -12}), (7, {"Hips": 12, "Head": 15}),
                                    (13, {"Hips": -12})])
    rig.animation_data.action = walk
    for frame, y in ((1, 0), (24, -0.8), (FRAMES, -0.8)):
        root.location = (0, y, 0)
        root.keyframe_insert("location", frame=frame)
    root.animation_data.action.name = "Root Motion"
    scene.frame_set(1)
    bpy.ops.wm.save_as_mainfile(filepath=path)


# A deliberately separate, minimal glTF evaluator.
class Glb:
    TYPES = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
    SIZE = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

    def __init__(self, path):
        data = open(path, "rb").read()
        length = struct.unpack_from("<I", data, 12)[0]
        self.j, self.bin = json.loads(data[20:20 + length]), data[28 + length:]
        self.parent = {c: i for i, n in enumerate(self.j["nodes"]) for c in n.get("children", [])}

    def raw(self, view, kind, count):
        return np.frombuffer(self.bin, self.TYPES[kind], count,
                             self.j["bufferViews"][view].get("byteOffset", 0))

    def accessor(self, i):
        a = self.j["accessors"][i]
        n = self.SIZE[a["type"]]
        assert a.get("byteOffset", 0) == 0
        out = (self.raw(a["bufferView"], a["componentType"], a["count"] * n).astype(float)
               if "bufferView" in a else np.zeros(a["count"] * n)).reshape(-1, n).copy()
        if "sparse" in a:
            s = a["sparse"]
            at = self.raw(s["indices"]["bufferView"], s["indices"]["componentType"], s["count"])
            out[at] = self.raw(s["values"]["bufferView"], a["componentType"],
                               s["count"] * n).reshape(-1, n)
        return out

    def meshes(self, clip, key):
        nodes = self.j["nodes"]
        trs = [[n.get("translation", [0, 0, 0]), n.get("rotation", [0, 0, 0, 1]),
                n.get("scale", [1, 1, 1])] for n in nodes]
        weights = {}
        for c in clip["channels"]:
            s = clip["samplers"][c["sampler"]]
            keys = len(self.accessor(s["input"]))
            value = self.accessor(s["output"]).reshape(keys, -1)[min(key, keys - 1)]
            path, node = c["target"]["path"], c["target"]["node"]
            if path == "weights":
                weights[node] = value
            else:
                trs[node][("translation", "rotation", "scale").index(path)] = value

        def world(i):
            t, (x, y, z, w), s = trs[i]
            m = np.eye(4)
            m[:3, :3] = np.array([
                [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]) * s
            m[:3, 3] = t
            return world(self.parent[i]) @ m if i in self.parent else m
        matrices = [world(i) for i in range(len(nodes))]
        out = {}
        for i, node in enumerate(nodes):
            if "mesh" not in node:
                continue
            parts = []
            for p in self.j["meshes"][node["mesh"]]["primitives"]:
                v = self.accessor(p["attributes"]["POSITION"])
                for t in np.nonzero(weights.get(i, []))[0]:
                    v = v + weights[i][t] * self.accessor(p["targets"][t]["POSITION"])
                h = np.c_[v, np.ones(len(v))]
                if "skin" in node:
                    skin = self.j["skins"][node["skin"]]
                    bind = self.accessor(skin["inverseBindMatrices"]).reshape(-1, 4, 4)
                    joint = np.array([matrices[j] @ b.T for j, b in zip(skin["joints"], bind)])
                    w = self.accessor(p["attributes"]["WEIGHTS_0"])
                    k = self.accessor(p["attributes"]["JOINTS_0"]).astype(int)
                    parts.append(np.einsum("vk,vkij,vj->vi", w, joint[k], h)[:, :3])
                else:
                    parts.append((h @ matrices[i].T)[:, :3])
            out[node["name"]] = np.vstack(parts)
        return out


def check(blend, glb):
    bpy.ops.wm.open_mainfile(filepath=blend, load_ui=False)
    scene = bpy.context.scene
    g = Glb(glb)
    clip = next(a for a in g.j["animations"] if a["name"] == "Timeline")
    worst, moved, first = {}, {}, {}
    for frame in range(scene.frame_start, scene.frame_end + 1):
        scene.frame_set(frame)
        depsgraph = bpy.context.evaluated_depsgraph_get()
        shown = g.meshes(clip, frame - scene.frame_start)
        for name, got in shown.items():
            o = bpy.data.objects[name].evaluated_get(depsgraph)
            p = np.array([o.matrix_world @ v.co for v in o.to_mesh().vertices])
            o.to_mesh_clear()
            p = np.c_[p[:, 0], p[:, 2], -p[:, 1]]
            distance = np.linalg.norm(got[:, None] - p[None], axis=2)
            error = max(distance.min(1).max(), distance.min(0).max())
            worst[name] = max(worst.get(name, 0), float(error))
            first.setdefault(name, p)
            local = p - p.mean(0) - (first[name] - first[name].mean(0))
            moved[name] = max(moved.get(name, 0), float(np.linalg.norm(local, axis=1).max()))
    normals = {n["name"]: ["NORMAL" in p["attributes"] for p in
                           g.j["meshes"][n["mesh"]]["primitives"]]
               for n in g.j["nodes"] if "mesh" in n}
    times = {s["input"] for s in clip["samplers"]}
    print("CHECK " + json.dumps({"worst": worst, "moved": moved, "normals": normals,
                                 "time_bases": len(times),
                                 "clips": [a["name"] for a in g.j["animations"]]}))


if __name__ == "__main__":
    args = sys.argv[sys.argv.index("--") + 1:]
    if args[0] == "make":
        make(args[1], int(args[2]) if len(args) > 2 else FRAMES)
    elif args[0] == "empty":
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.wm.save_as_mainfile(filepath=args[1])
    else:
        check(args[1], args[2])
