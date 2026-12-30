# Aseprite 2.0
# Copyright (C) 2026 Aseprite 2.0 contributors
#
# This program is distributed under the terms of
# the End-User License Agreement for Aseprite.
"""Turns a .blend file into the GLB Easymetric Model Studio renders.

Runs inside Blender, started by src/app/easymetric/blender_import.cpp:

  blender -b --factory-startup --disable-autoexec --python blender_import.py -- job.json

job.json: { "input", "workdir", "output", "report", "progress", "maxBytes" }

Blender does all the movement. Every animation is played in Blender and sampled
once per frame: bones, objects and evaluated meshes on the same frame. In the
GLB a mesh keeps its bone weights (or its parent), and whatever the bones don't
explain (cloth, soft bodies, shape keys, corrective modifiers...) is one morph
target per frame, stored in the space *before* skinning:

  blender_vertex(frame) = skin(frame) * (base + target(frame))

So body, clothing and hair can't drift apart, and a coat still follows the
skeleton in poses Blender never simulated (pose tweaks, added FBX clips).

The source file is never written: the scene is saved to `workdir` first, which
also keeps any disk caches next to the original untouched.
"""

import json
import math
import os
import struct
import sys
import traceback

import bpy
import numpy as np
from mathutils import Matrix

MESH_TYPES = {"MESH", "CURVE", "SURFACE", "FONT", "META"}
SIMULATION_MODIFIERS = {"CLOTH", "SOFT_BODY"}
MAX_TARGET_FRAMES = 2400  # Frames of all the clips; Model Studio's key limit.
SETTLE_SECONDS = 3.0
LOOP_BLEND_SECONDS = 0.75  # End of a loop, where cloth returns to its start.

# Blender is Z up, glTF is Y up.
C = np.array([[1, 0, 0, 0], [0, 0, 1, 0], [0, -1, 0, 0], [0, 0, 0, 1]], dtype=np.float64)
C_INV = C.T


class ImportIssue(Exception):
    """An error the user can act on. `message_id` is a string in en.ini."""

    def __init__(self, message_id, detail=""):
        super().__init__(message_id + ": " + detail)
        self.message_id = message_id
        self.detail = detail


class Notes:
    def __init__(self):
        self.items = []

    def add(self, message_id, detail=""):
        item = {"id": message_id, "detail": detail}
        if item not in self.items:
            self.items.append(item)


# ---------------------------------------------------------------- matrices --


def to_gltf(matrix):
    return C @ np.array(matrix, dtype=np.float64) @ C_INV


def points_to_gltf(points):
    return points @ C[:3, :3].T


def decompose(matrix):
    """(translation, quaternion xyzw, scale) of a 4x4 numpy matrix."""
    t, q, s = Matrix(matrix.tolist()).decompose()
    return (np.array(t), np.array([q.x, q.y, q.z, q.w]), np.array(s))


def compose(trs):
    t, q, s = trs
    x, y, z, w = q
    m = np.identity(4)
    m[:3, :3] = np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ]) * s
    m[:3, 3] = t
    return m


def transform(matrices, points):
    """Applies one matrix per point."""
    return np.einsum("vij,vj->vi", matrices[:, :3, :3], points) + matrices[:, :3, 3]


def unit(vectors):
    length = np.linalg.norm(vectors, axis=1, keepdims=True)
    return np.divide(vectors, length, out=np.zeros_like(vectors), where=length > 1e-12)


# ------------------------------------------------------------------- scene --


def scene_objects(scene, view_layer):
    """Objects Blender would render, by collection and object visibility."""
    visible = set()

    def visit(layer_collection, hidden):
        collection = layer_collection.collection
        hidden = hidden or layer_collection.exclude or collection.hide_render
        if not hidden:
            visible.update(o.name for o in collection.objects)
        for child in layer_collection.children:
            visit(child, hidden)

    visit(view_layer.layer_collection, False)
    return [o for o in scene.objects if o.name in visible and not o.hide_render]


def simulation_modifiers(obj):
    return [m for m in obj.modifiers if m.type in SIMULATION_MODIFIERS]


def has_animation(owner):
    data = owner.animation_data if owner else None
    if not data:
        return False
    if data.action:
        return True
    return data.use_nla and any(not t.mute and len(t.strips) for t in data.nla_tracks)


def shape_keys(obj):
    return getattr(obj.data, "shape_keys", None) if obj.data else None


def live_source(obj, scene):
    """The hidden live simulation a visible "baked playback" copy was made of."""
    if obj.type != "MESH" or not has_animation(shape_keys(obj)) or simulation_modifiers(obj):
        return None
    counts = (len(obj.data.vertices), len(obj.data.polygons), len(obj.data.loops))
    for other in scene.objects:
        if (other is not obj and other.type == "MESH" and other.hide_render and
                simulation_modifiers(other) and
                (len(other.data.vertices), len(other.data.polygons),
                 len(other.data.loops)) == counts):
            return other
    return None


def armature_of(obj):
    for modifier in obj.modifiers:
        if modifier.type == "ARMATURE" and modifier.object and modifier.show_viewport:
            return modifier.object
    if obj.parent and obj.parent.type == "ARMATURE" and obj.parent_type == "ARMATURE":
        return obj.parent
    return None


def make_evaluable(obj, view_layer):
    obj.hide_viewport = False
    try:
        obj.hide_set(False, view_layer=view_layer)
    except RuntimeError:
        pass
    for modifier in obj.modifiers:
        # The background depsgraph is the viewport's: show what a render shows.
        modifier.show_viewport = modifier.show_render
        if modifier.type == "SUBSURF":
            modifier.levels = modifier.render_levels


# ------------------------------------------------------------------- clips --


def action_paths(action):
    """[(slot, id type, slot name, data paths)]. One entry before slots (4.4)."""
    if not hasattr(action, "slots"):
        return [(None, action.id_root, "", [c.data_path for c in action.fcurves])]
    result = []
    for slot in action.slots:
        paths = []
        for layer in action.layers:
            for strip in layer.strips:
                bag = strip.channelbag(slot)
                if bag:
                    paths.extend(c.data_path for c in bag.fcurves)
        result.append((slot, slot.target_id_type, slot.identifier[2:], paths))
    return result


def bone_names(paths):
    names = set()
    for path in paths:
        if path.startswith('pose.bones["'):
            end = path.find('"]', 12)
            if end > 0:
                names.add(path[12:end])
    return names


def users_of(action, owners):
    result = []
    for owner in owners:
        data = owner.animation_data
        if data and (data.action == action or
                     any(s.action == action for t in data.nla_tracks for s in t.strips)):
            result.append(owner)
    return result


def find_clips(scene, armatures, objects, notes):
    """[(name, action or None, [(owner, slot)])]; no action = the timeline."""
    owners = list(objects)
    owners += [k for k in (shape_keys(o) for o in objects) if k]
    animated = [o for o in owners if has_animation(o)]
    simulated = any(simulation_modifiers(o) for o in objects)
    playing = {o.animation_data.action for o in animated if o.animation_data.action}
    layered = any(o.animation_data.use_nla and
                  any(not t.mute and len(t.strips) for t in o.animation_data.nla_tracks)
                  for o in animated)
    clips = []
    # A timeline that only plays one action would repeat that action's clip.
    if layered or len(playing) > 1 or (simulated and not bpy.data.actions):
        clips.append(("Timeline", None, []))

    skipped = []
    found = []
    for action in sorted(bpy.data.actions, key=lambda a: a.name.lower()):
        bindings = []
        drives_bones = False
        for slot, id_type, slot_name, paths in action_paths(action):
            if not paths:
                continue
            if id_type == "OBJECT":
                bones = bone_names(paths)
                if bones:
                    users = [a for a in users_of(action, armatures)]
                    if not users:
                        ranked = sorted(armatures, reverse=True,
                                        key=lambda a: len(bones & set(a.pose.bones.keys())))
                        users = [a for a in ranked[:1]
                                 if len(bones & set(a.pose.bones.keys())) * 2 >= len(bones)]
                    if users:
                        drives_bones = True
                        bindings += [(u, slot) for u in users]
                else:
                    users = [o for o in objects if o.name == slot_name] or \
                        users_of(action, objects)
                    bindings += [(u, slot) for u in users]
            elif id_type == "KEY":
                keys = [k for k in (shape_keys(o) for o in objects) if k]
                bindings += [(u, slot) for u in users_of(action, keys)]
        if bindings:
            found.append((action, bindings, drives_bones))
        elif any(paths for _, t, _, paths in action_paths(action) if t in ("OBJECT", "KEY")):
            skipped.append(action.name)
    # Next to skeleton clips, an action that only moves a controller or plays a
    # bake back is a part of the timeline, not an animation of its own.
    skeletal = any(drives for _, _, drives in found)
    for action, bindings, drives in found:
        if skeletal and not drives:
            skipped.append(action.name)
        else:
            clips.append((action.name, action, bindings))
    if skipped and clips:
        notes.add("blend_note_actions_skipped", ", ".join(skipped))
    if not clips and (animated or simulated):
        clips.append(("Timeline", None, []))
    return clips


def stop_animation(owners):
    """Leaves only drivers. Values stay as last evaluated."""
    for owner in owners:
        data = owner.animation_data
        if data:
            data.action = None
            for track in list(data.nla_tracks):
                data.nla_tracks.remove(track)


# ----------------------------------------------------------------- capture --


class Node:
    """A glTF node sampled from an object or a pose bone."""

    def __init__(self, name, parent, obj, bone=None):
        self.name = name
        self.parent = parent
        self.obj = obj
        self.bone = bone
        self.rest = None   # Local TRS.
        self.world = None  # 4x4 of the pose being sampled, as glTF rebuilds it.
        self.index = -1

    def blender_world(self, depsgraph, rest):
        evaluated = self.obj.evaluated_get(depsgraph)
        world = np.array(evaluated.matrix_world, dtype=np.float64)
        if self.bone:
            local = (self.obj.data.bones[self.bone].matrix_local if rest else
                     evaluated.pose.bones[self.bone].matrix)
            world = world @ np.array(local, dtype=np.float64)
        return C @ world @ C_INV

    def sample(self, depsgraph, rest=False):
        """Local TRS now; also updates `world`. Parents must come first."""
        world = self.blender_world(depsgraph, rest)
        parent = self.parent.world if self.parent else np.identity(4)
        trs = decompose(np.linalg.inv(parent) @ world)
        # float32, so `world` is what Model Studio will compute.
        trs = tuple(v.astype(np.float32).astype(np.float64) for v in trs)
        self.world = parent @ compose(trs)
        return trs


class Mesh:
    """A rendered object: its base shape and how each frame differs from it."""

    def __init__(self, obj, node):
        self.obj = obj
        self.node = node         # Carries the vertices that have no weights.
        self.armature = None
        self.joints = []         # Nodes.
        self.bind = None         # Inverse bind matrices.
        self.targets = []        # Vertex deltas, one per differing frame.
        self.normal_targets = []
        self.max_motion = 0.0    # Largest secondary motion, in scene units.
        self.max_error = 0.0     # What the GLB can't reproduce.

    def read(self, depsgraph, normals=False):
        evaluated = self.obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        try:
            points = np.empty(len(mesh.vertices) * 3, dtype=np.float32)
            mesh.vertices.foreach_get("co", points)
            corner = None
            if normals:
                corner = np.empty(len(mesh.loops) * 3, dtype=np.float32)
                mesh.corner_normals.foreach_get("vector", corner)
                corner = corner.reshape(-1, 3).astype(np.float64)
            size = (len(mesh.vertices), len(mesh.loops))
        finally:
            evaluated.to_mesh_clear()
        world = np.array(evaluated.matrix_world, dtype=np.float64)
        points = points.reshape(-1, 3).astype(np.float64)
        points = points_to_gltf(points @ world[:3, :3].T + world[:3, 3])
        if normals:
            corner = unit(points_to_gltf(corner @ np.linalg.inv(world[:3, :3])))
        return points, corner, size

    def capture_base(self, depsgraph, bone_nodes):
        """Topology, UVs, materials and weights, with the armature at rest."""
        evaluated = self.obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh(preserve_all_data_layers=True, depsgraph=depsgraph)
        try:
            count = len(mesh.vertices)
            mesh.calc_loop_triangles()
            triangles = len(mesh.loop_triangles)
            if not triangles:
                return False
            self.size = (count, len(mesh.loops))
            self.loops = np.empty(triangles * 3, dtype=np.int32)
            mesh.loop_triangles.foreach_get("loops", self.loops)
            self.corners = np.empty(triangles * 3, dtype=np.int32)
            mesh.loop_triangles.foreach_get("vertices", self.corners)
            polygons = np.empty(triangles, dtype=np.int32)
            mesh.loop_triangles.foreach_get("polygon_index", polygons)
            smooth = np.empty(len(mesh.polygons), dtype=bool)
            mesh.polygons.foreach_get("use_smooth", smooth)
            materials = np.empty(len(mesh.polygons), dtype=np.int32)
            mesh.polygons.foreach_get("material_index", materials)
            self.smooth = np.repeat(smooth[polygons], 3)
            self.material = np.repeat(materials[polygons], 3)
            self.uv_names = [layer.name for layer in mesh.uv_layers]
            self.uv_active = next((l.name for l in mesh.uv_layers if l.active_render), "")
            self.uvs = []
            for layer in mesh.uv_layers:
                uv = np.empty(len(mesh.loops) * 2, dtype=np.float32)
                layer.data.foreach_get("uv", uv)
                uv = uv.reshape(-1, 2)
                uv[:, 1] = 1 - uv[:, 1]
                self.uvs.append(uv)
            self.materials = [slot.material for slot in evaluated.material_slots]

            weights = np.zeros((count, 4))
            joints = np.zeros((count, 4), dtype=np.int32)
            self.dropped = 0
            if self.armature:
                groups = {g.index: g.name for g in self.obj.vertex_groups}
                deform = {b.name for b in self.armature.data.bones if b.use_deform}
                order = {}
                for vertex in mesh.vertices:
                    found = sorted(((g.weight, groups.get(g.group)) for g in vertex.groups
                                    if g.weight > 0 and groups.get(g.group) in deform),
                                   key=lambda x: -x[0])
                    self.dropped += len(found) > 4
                    total = sum(w for w, _ in found[:4])
                    for i, (weight, name) in enumerate(found[:4]):
                        joints[vertex.index, i] = order.setdefault(name, len(order))
                        weights[vertex.index, i] = weight / total
                # Hierarchy order, so the skeleton root is the first joint.
                nodes = bone_nodes(self.armature, set(order))
                used = [n for n in nodes if n.bone in order]
                remap = np.zeros(max(1, len(order)), dtype=np.int32)
                for i, node in enumerate(used):
                    remap[order[node.bone]] = i
                joints = np.where(weights > 0, remap[joints], 0)
                self.joints = used
            self.joint_ids = joints
            self.weights = weights
            self.weighted = weights.sum(axis=1) > 0
        finally:
            evaluated.to_mesh_clear()
        return True

    def capture_bind(self, depsgraph):
        """Base positions, once every node has its rest world matrix."""
        needs_normals = bool(self.smooth.any())
        points, normals, _ = self.read(depsgraph, needs_normals)
        inverse = np.linalg.inv(self.node.world)
        self.base = (points @ inverse[:3, :3].T + inverse[:3, 3]).astype(np.float32) \
            .astype(np.float64)
        self.base_normals = None
        if needs_normals:
            self.base_normals = unit(normals @ self.node.world[:3, :3]).astype(np.float32) \
                .astype(np.float64)
        self.bind = np.array([np.linalg.inv(j.world) @ self.node.world for j in self.joints])
        self.bind = self.bind.reshape(-1, 4, 4).astype(np.float32).astype(np.float64)
        return points

    def skin_matrices(self):
        matrices = np.repeat(self.node.world[None], len(self.base), axis=0)
        if self.joints:
            joints = np.array([j.world for j in self.joints]) @ self.bind
            blended = np.einsum("vk,vkij->vij", self.weights, joints[self.joint_ids])
            matrices[self.weighted] = blended[self.weighted]
        return matrices

    def capture_frame(self, depsgraph, tolerance):
        """(vertex, normal) offsets, or None when the bones explain the frame."""
        points, normals, size = self.read(depsgraph, self.base_normals is not None)
        if size != self.size:
            raise ImportIssue("blend_topology_changes", self.obj.name)
        if not np.isfinite(points).all():
            raise ImportIssue("blend_simulation_exploded", self.obj.name)
        matrices = self.skin_matrices()
        motion = np.linalg.norm(points - transform(matrices, self.base), axis=1)
        largest = float(motion.max())
        self.max_motion = max(self.max_motion, largest)
        if largest <= tolerance:
            self.max_error = max(self.max_error, largest)
            return None
        # A blend of opposite rotations can flatten a vertex's matrix.
        volume = np.abs(np.linalg.det(matrices[:, :3, :3]))
        flat = volume < 1e-4 * max(1e-12, float(np.median(volume)))
        solvable = matrices.copy()
        solvable[flat] = self.node.world
        inverse = np.linalg.inv(solvable)
        delta = (transform(inverse, points) - self.base).astype(np.float32)
        delta[flat] = 0
        self.max_error = max(self.max_error, float(np.linalg.norm(
            points - transform(matrices, self.base + delta), axis=1).max()))
        normal_delta = None
        if normals is not None:
            corner = self.loop_vertices()
            back = np.linalg.inv(np.swapaxes(inverse[:, :3, :3], 1, 2))[corner]
            normal_delta = (unit(np.einsum("vij,vj->vi", back, normals)) -
                            self.base_normals).astype(np.float32)
        return delta, normal_delta

    def add_target(self, offsets, tolerance):
        """Index of the target with these offsets, or -1 for none."""
        if offsets is None:
            return -1
        if self.targets and np.abs(self.targets[-1] - offsets[0]).max() < tolerance * 0.05:
            return len(self.targets) - 1
        self.targets.append(offsets[0])
        self.normal_targets.append(offsets[1])
        return len(self.targets) - 1

    def loop_vertices(self):
        if not hasattr(self, "_loop_vertices"):
            result = np.zeros(self.size[1], dtype=np.int32)
            result[self.loops] = self.corners
            self._loop_vertices = result
        return self._loop_vertices


def mix_offsets(a, b, amount):
    """a -> b. None is "no offset"."""
    if a is None and b is None:
        return None
    result = []
    for x, y in zip(a or (None, None), b or (None, None)):
        if x is None and y is None:
            result.append(None)
        else:
            x = np.zeros_like(y) if x is None else x
            y = np.zeros_like(x) if y is None else y
            result.append((x * (1 - amount) + y * amount).astype(np.float32))
    return tuple(result)


class ClipData:
    def __init__(self, name):
        self.name = name
        self.times = []
        self.poses = []    # [frame][node] = TRS
        self.offsets = []  # [frame][mesh] = Mesh.capture_frame()
        self.targets = []  # [frame][mesh] = target index or -1


# --------------------------------------------------------------------- GLB --


class Glb:
    def __init__(self):
        self.json = {"asset": {"version": "2.0", "generator": "Aseprite 2.0 Blender import"}}
        self.binary = bytearray()
        self.views = []
        self.accessors = []

    def view(self, data):
        while len(self.binary) % 4:
            self.binary.append(0)
        self.views.append({"buffer": 0, "byteOffset": len(self.binary), "byteLength": len(data)})
        self.binary += data
        return len(self.views) - 1

    def accessor(self, array, kind, bounds=False):
        array = np.ascontiguousarray(array)
        component = {"float32": 5126, "uint16": 5123, "uint32": 5125}[array.dtype.name]
        result = {"bufferView": self.view(array.tobytes()), "componentType": component,
                  "count": len(array), "type": kind}
        if bounds:
            flat = array.reshape(len(array), -1)
            result["min"] = [float(x) for x in flat.min(axis=0)]
            result["max"] = [float(x) for x in flat.max(axis=0)]
        self.accessors.append(result)
        return len(self.accessors) - 1

    def one_hot(self, chosen, columns):
        """Morph weights: row `i` is all zero but for column `chosen[i]`."""
        rows = [i * columns + c for i, c in enumerate(chosen) if c >= 0]
        result = {"componentType": 5126, "count": len(chosen) * columns, "type": "SCALAR",
                  "bufferView": None}
        if rows:
            result["sparse"] = {
                "count": len(rows),
                "indices": {"bufferView": self.view(np.array(rows, dtype=np.uint32).tobytes()),
                            "componentType": 5125},
                "values": {"bufferView": self.view(np.ones(len(rows), dtype=np.float32).tobytes())},
            }
        del result["bufferView"]
        self.accessors.append(result)
        return len(self.accessors) - 1

    def write(self, path, limit):
        self.json["bufferViews"] = self.views
        self.json["accessors"] = self.accessors
        while len(self.binary) % 4:
            self.binary.append(0)
        self.json["buffers"] = [{"byteLength": len(self.binary)}]
        text = json.dumps(self.json, separators=(",", ":")).encode("utf-8")
        text += b" " * (-len(text) % 4)
        total = 28 + len(text) + len(self.binary)
        if total > limit:
            raise ImportIssue("blend_too_large", "%.0f" % math.ceil(total / 1048576))
        with open(path, "wb") as f:
            f.write(struct.pack("<III", 0x46546C67, 2, total))
            f.write(struct.pack("<II", len(text), 0x4E4F534A) + text)
            f.write(struct.pack("<II", len(self.binary), 0x004E4942) + self.binary)
        return total


def read_glb(path):
    with open(path, "rb") as f:
        data = f.read()
    length = struct.unpack_from("<I", data, 12)[0]
    return json.loads(data[20:20 + length]), data[28 + length:]


def export_materials(glb, meshes, workdir, notes):
    """Lets Blender's own exporter convert the materials: one triangle each."""
    wanted = {}
    for mesh in meshes:
        for index in np.unique(mesh.material):
            material = mesh.materials[index] if index < len(mesh.materials) else None
            if material:
                wanted.setdefault((material.name, tuple(mesh.uv_names), mesh.uv_active), material)
    if not wanted:
        return {}
    bpy.ops.object.select_all(action="DESELECT")
    names = {}
    for number, (key, material) in enumerate(wanted.items()):
        data = bpy.data.meshes.new("EM_Material_%d" % number)
        data.from_pydata([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [], [(0, 1, 2)])
        for uv_name in key[1]:
            layer = data.uv_layers.new(name=uv_name)
            for corner, uv in zip(layer.data, [(0, 0), (1, 0), (0, 1)]):
                corner.uv = uv
        if key[2] in data.uv_layers:
            data.uv_layers[key[2]].active_render = True
            data.uv_layers.active = data.uv_layers[key[2]]
        data.materials.append(material)
        obj = bpy.data.objects.new(data.name, data)
        bpy.context.scene.collection.objects.link(obj)
        obj.select_set(True)
        names[obj.name] = key
    path = os.path.join(workdir, "materials.glb")
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True,
                              export_animations=False, export_skins=False, export_morph=False)
    source, binary = read_glb(path)

    for image in source.get("images", []):
        view = source["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        image["bufferView"] = glb.view(binary[start:start + view["byteLength"]])
    for key in ("materials", "textures", "images", "samplers"):
        if source.get(key):
            glb.json[key] = source[key]
    unlit = False
    for material in source.get("materials", []):
        unlit |= emission_as_unlit(material)
        unlit |= "KHR_materials_unlit" in material.get("extensions", {})
    used = [e for e in source.get("extensionsUsed", []) if e != "KHR_materials_unlit"]
    if unlit:
        used.append("KHR_materials_unlit")
    if used:
        glb.json["extensionsUsed"] = used

    result = {}
    for node in source.get("nodes", []):
        key = names.get(node.get("name"))
        if key and "mesh" in node:
            index = source["meshes"][node["mesh"]]["primitives"][0].get("material")
            if index is not None:
                result[key] = index
                check_material(wanted[key], source["materials"][index], notes)
    return result


def emission_as_unlit(material):
    """A flat Emission material has a black base color in glTF."""
    pbr = material.setdefault("pbrMetallicRoughness", {})
    emissive = material.get("emissiveFactor", [0, 0, 0])
    texture = material.get("emissiveTexture")
    black = max(pbr.get("baseColorFactor", [1, 1, 1, 1])[:3]) <= 0
    if not black or "baseColorTexture" in pbr or (max(emissive) <= 0 and not texture):
        return False
    pbr["baseColorFactor"] = list(emissive) + [1.0]
    if texture:
        pbr["baseColorTexture"] = texture
    material.setdefault("extensions", {})["KHR_materials_unlit"] = {}
    return True


def check_material(material, exported, notes):
    tree = material.node_tree
    if not tree:
        return
    pbr = exported.get("pbrMetallicRoughness", {})
    for node in tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            color = node.inputs["Base Color"]
            if color.is_linked and "baseColorTexture" not in pbr and \
                    pbr.get("baseColorFactor", [1, 1, 1, 1])[:3] == [1, 1, 1]:
                notes.add("blend_note_procedural_material", material.name)


def write_glb(path, limit, workdir, nodes, meshes, clips, notes):
    glb = Glb()
    materials = export_materials(glb, meshes, workdir, notes)
    for index, node in enumerate(nodes):
        node.index = index
    out_nodes = []
    for node in nodes:
        t, q, s = node.rest
        out_nodes.append({"name": node.name, "translation": t.tolist(), "rotation": q.tolist(),
                          "scale": s.tolist()})
    for node in nodes:
        if node.parent:
            out_nodes[node.parent.index].setdefault("children", []).append(node.index)
    out_meshes, skins = [], []
    mesh_nodes = []
    for mesh in meshes:
        primitives = []
        flat_and_material = mesh.material * 2 + mesh.smooth
        for group in np.unique(flat_and_material):
            chosen = np.nonzero(flat_and_material == group)[0]
            smooth = bool(group % 2) and mesh.base_normals is not None
            loops, vertices = mesh.loops[chosen], mesh.corners[chosen]
            columns = [vertices[:, None].astype(np.float64)]
            columns += [np.round(uv[loops], 6).astype(np.float64) for uv in mesh.uvs]
            if smooth:
                columns.append(np.round(mesh.base_normals[loops], 4))
            _, first, indices = np.unique(np.hstack(columns), axis=0, return_index=True,
                                          return_inverse=True)
            vertex, loop = vertices[first], loops[first]
            attributes = {"POSITION": glb.accessor(mesh.base[vertex].astype(np.float32), "VEC3",
                                                   True)}
            # Flat faces have no NORMAL: glTF then means one normal per face,
            # which also stays right while the mesh deforms.
            if smooth:
                attributes["NORMAL"] = glb.accessor(mesh.base_normals[loop].astype(np.float32),
                                                    "VEC3")
            for number, uv in enumerate(mesh.uvs):
                attributes["TEXCOORD_%d" % number] = glb.accessor(uv[loop], "VEC2")
            if mesh.joints:
                attributes["JOINTS_0"] = glb.accessor(mesh.joint_ids[vertex].astype(np.uint16),
                                                      "VEC4")
                attributes["WEIGHTS_0"] = glb.accessor(mesh.weights[vertex].astype(np.float32),
                                                       "VEC4")
            primitive = {"attributes": attributes,
                         "indices": glb.accessor(indices.reshape(-1).astype(np.uint32), "SCALAR")}
            slot = int(group // 2)
            material = mesh.materials[slot] if slot < len(mesh.materials) else None
            if material:
                index = materials.get((material.name, tuple(mesh.uv_names), mesh.uv_active))
                if index is not None:
                    primitive["material"] = index
            if mesh.targets:
                primitive["targets"] = []
                for delta, normal in zip(mesh.targets, mesh.normal_targets):
                    target = {"POSITION": glb.accessor(delta[vertex], "VEC3", True)}
                    if smooth and normal is not None:
                        target["NORMAL"] = glb.accessor(normal[loop], "VEC3")
                    primitive["targets"].append(target)
            primitives.append(primitive)
        out_meshes.append({"name": mesh.obj.name, "primitives": primitives})
        if mesh.targets:
            out_meshes[-1]["weights"] = [0.0] * len(mesh.targets)
        node = {"name": mesh.obj.name, "mesh": len(out_meshes) - 1}
        if mesh.joints:
            bind = np.swapaxes(mesh.bind, 1, 2).reshape(-1, 16).astype(np.float32)
            skins.append({"joints": [j.index for j in mesh.joints],
                          "inverseBindMatrices": glb.accessor(bind, "MAT4")})
            node["skin"] = len(skins) - 1
            out_nodes[mesh.node.index].setdefault("children", []).append(len(out_nodes))
            mesh_nodes.append(len(out_nodes))
            out_nodes.append(node)
        else:
            out_nodes[mesh.node.index]["mesh"] = node["mesh"]
            mesh_nodes.append(mesh.node.index)

    animations = []
    for clip in clips:
        times = glb.accessor(np.array(clip.times, dtype=np.float32), "SCALAR", True)
        samplers, channels = [], []

        def channel(node, path, output):
            samplers.append({"input": times, "output": output, "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path}})

        for index, node in enumerate(nodes):
            for part, name, limit_ in ((0, "translation", 1e-6), (1, "rotation", 1e-6),
                                       (2, "scale", 1e-5)):
                values = np.array([pose[index][part] for pose in clip.poses])
                if part == 1:  # Keep neighbors on the same side of the sphere.
                    dots = np.sum(values[1:] * values[:-1], axis=1)
                    signs = np.cumprod(np.concatenate([[1.0], np.where(dots < 0, -1.0, 1.0)]))
                    values = values * signs[:, None]
                    still = np.abs(np.abs(values @ node.rest[1]) - 1).max() < limit_ * 1e-3
                else:
                    still = np.abs(values - node.rest[part]).max() < limit_
                if not still:
                    channel(index, name, glb.accessor(values.astype(np.float32),
                                                      "VEC4" if part == 1 else "VEC3"))
        for index, mesh in enumerate(meshes):
            chosen = [frame[index] for frame in clip.targets]
            if mesh.targets:
                channel(mesh_nodes[index], "weights", glb.one_hot(chosen, len(mesh.targets)))
        if not channels:  # Still a clip: hold the first node where it is.
            rest = np.repeat(nodes[0].rest[0][None], len(clip.times), axis=0)
            channel(0, "translation", glb.accessor(rest.astype(np.float32), "VEC3"))
        animations.append({"name": clip.name, "samplers": samplers, "channels": channels})

    glb.json["scene"] = 0
    glb.json["scenes"] = [{"nodes": [n.index for n in nodes if not n.parent]}]
    glb.json["nodes"] = out_nodes
    glb.json["meshes"] = out_meshes
    if skins:
        glb.json["skins"] = skins
    if animations:
        glb.json["animations"] = animations
    return glb.write(path, limit)


# -------------------------------------------------------------------- main --


class Importer:
    def __init__(self, job):
        self.job = job
        self.notes = Notes()
        self.nodes = []
        self.by_key = {}

    def progress(self, value):
        try:
            with open(self.job["progress"], "w") as f:
                f.write("%.4f" % value)
        except OSError:
            pass

    def open(self):
        try:
            bpy.ops.wm.open_mainfile(filepath=self.job["input"], load_ui=False)
        except RuntimeError as error:
            raise ImportIssue("blend_open_failed", str(error).strip().splitlines()[-1])
        if bpy.data.version[:2] > bpy.app.version[:2]:
            self.notes.add("blend_note_newer_file", "%d.%d" % bpy.data.version[:2])
        if bpy.app.autoexec_fail:
            self.notes.add("blend_note_scripts_not_run", bpy.app.autoexec_fail_message)
        # Baked caches on disk belong to the original file.
        disk = [m for o in bpy.data.objects for m in simulation_modifiers(o)
                if m.point_cache.use_disk_cache]
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(self.job["workdir"], "scene.blend"),
                                    relative_remap=True, check_existing=False)
        for modifier in disk:
            modifier.point_cache.use_disk_cache = False
        self.scene = bpy.context.scene
        self.view_layer = bpy.context.view_layer
        self.fps = self.scene.render.fps / self.scene.render.fps_base
        if bpy.context.object and bpy.context.object.mode != "OBJECT":
            bpy.ops.object.mode_set(mode="OBJECT")

    def node_for(self, obj, bone=None):
        key = (obj.name, bone)
        if key in self.by_key:
            return self.by_key[key]
        if bone:
            above = obj.data.bones[bone].parent
            parent = self.node_for(obj, above.name if above else None)
        elif obj.parent and obj.parent_type == "BONE" and obj.parent_bone:
            parent = self.node_for(obj.parent, obj.parent_bone)
        elif obj.parent:
            parent = self.node_for(obj.parent)
        else:
            parent = None
        node = Node(bone or obj.name, parent, obj, bone)
        self.by_key[key] = node
        self.nodes.append(node)
        return node

    def bone_nodes(self, armature, names):
        """Nodes of the weighted bones and their ancestors, root first."""
        for bone in armature.data.bones:  # Parents come before children.
            if bone.name in names or any(c.name in names for c in bone.children_recursive):
                self.node_for(armature, bone.name)
        return [n for n in self.nodes if n.obj == armature and n.bone]

    def collect(self):
        rendered = scene_objects(self.scene, self.view_layer)
        objects = []
        for obj in rendered:
            if obj.type == "EMPTY" and obj.instance_type == "COLLECTION":
                self.notes.add("blend_note_not_imported", obj.name)
            if obj.type not in MESH_TYPES:
                continue
            live = live_source(obj, self.scene)
            if live and live not in objects:
                self.notes.add("blend_note_live_simulation", "%s > %s" % (obj.name, live.name))
                obj.hide_viewport = True
                obj = live
            if any(p.settings.type == "HAIR" for p in obj.particle_systems):
                self.notes.add("blend_note_not_imported", obj.name + " (particle hair)")
            objects.append(obj)
        for obj in objects:
            make_evaluable(obj, self.view_layer)
        self.view_layer.update()
        self.objects = objects
        self.simulations = [m for o in objects for m in simulation_modifiers(o)
                            if m.show_viewport]
        # Whatever else drives the picture: rigs and controllers.
        related = list(objects)
        for obj in related:
            for other in (obj.parent, armature_of(obj)):
                if other and other not in related:
                    related.append(other)
        self.related = related
        # Keep the skeletons of files that only hold a rig's actions visible.
        self.armatures = [o for o in related if o.type == "ARMATURE"]

    def animated_owners(self):
        owners = list(self.scene.objects)
        owners += [k for k in (shape_keys(o) for o in self.scene.objects) if k]
        return owners

    def simulate(self, enabled):
        for modifier in self.simulations:
            modifier.show_viewport = enabled

    def free_caches(self):
        for modifier in self.simulations:
            cache = modifier.point_cache
            if cache.is_baked:
                with bpy.context.temp_override(scene=self.scene, object=modifier.id_data,
                                               point_cache=cache):
                    bpy.ops.ptcache.free_bake()

    def capture_rest(self):
        """The base shape: armatures at rest, nothing simulated."""
        self.scene.frame_set(self.scene.frame_start)
        self.simulate(False)
        positions = {a.name: a.data.pose_position for a in self.armatures}
        for armature in self.armatures:
            armature.data.pose_position = "REST"
        self.view_layer.update()
        depsgraph = bpy.context.evaluated_depsgraph_get()
        self.meshes = []
        for obj in self.objects:
            armature = armature_of(obj)
            node = self.node_for(armature if armature else obj)
            mesh = Mesh(obj, node)
            mesh.armature = armature
            if mesh.capture_base(depsgraph, self.bone_nodes):
                if armature and not mesh.joints:
                    mesh.node = self.node_for(obj)
                self.meshes.append(mesh)
                if mesh.dropped:
                    self.notes.add("blend_note_weights_over_four", obj.name)
        if not self.meshes:
            raise ImportIssue("blend_no_meshes")
        for node in self.nodes:
            node.rest = node.sample(depsgraph, rest=True)
        low, high = np.full(3, np.inf), np.full(3, -np.inf)
        for mesh in self.meshes:
            points = mesh.capture_bind(depsgraph)
            low, high = np.minimum(low, points.min(axis=0)), np.maximum(high, points.max(axis=0))
        self.extent = max(1e-9, float(np.linalg.norm(high - low)))
        self.tolerance = self.extent * 5e-4
        for armature in self.armatures:
            armature.data.pose_position = positions[armature.name]
        self.simulate(True)

    def capture(self, clip, frame, time):
        self.scene.frame_set(frame)
        depsgraph = bpy.context.evaluated_depsgraph_get()
        clip.times.append(time)
        clip.poses.append([node.sample(depsgraph) for node in self.nodes])
        clip.offsets.append([m.capture_frame(depsgraph, self.tolerance) for m in self.meshes])

    def is_cyclic(self, first, last):
        """The last frame is the first pose again (walks, idles)."""
        poses = []
        for frame in (first, last):
            self.scene.frame_set(frame)
            depsgraph = bpy.context.evaluated_depsgraph_get()
            poses.append([n.blender_world(depsgraph, False) for n in self.nodes])
        for a, b in zip(*poses):
            if np.linalg.norm(a[:3, 3] - b[:3, 3]) > 0.01 * self.extent:
                return False
            turn = np.trace(unit(a[:3, :3].T) @ unit(b[:3, :3].T).T)
            if turn < 1 + 2 * math.cos(math.radians(4)):
                return False
        return True

    def play_timeline(self, clip, step):
        first, last = self.scene.frame_start, self.scene.frame_end
        begin = first
        for modifier in self.simulations:
            cache = modifier.point_cache
            begin = min(begin, cache.frame_start)
            if not cache.is_baked:
                cache.frame_end = max(cache.frame_end, last)
                cache.frame_start = cache.frame_start  # Clears stale frames.
        for frame in range(begin, first):
            self.scene.frame_set(frame)
            step()
        for frame in range(first, last + 1):
            self.capture(clip, frame, (frame - first) / self.fps)
            step()

    def play_action(self, clip, action, bindings, step):
        start, end = action.frame_range
        length = max(1.0, end - start)
        frames = max(1, round(length))
        for owner, _ in bindings:
            if isinstance(owner, bpy.types.Object) and owner.type == "ARMATURE":
                for bone in owner.pose.bones:
                    bone.matrix_basis = Matrix.Identity(4)
        settle = round(SETTLE_SECONDS * self.fps) if self.simulations else 0
        repeats = max(1, math.ceil(settle / frames)) + 1 if settle else 1
        first = 1 + settle
        strips = []
        for owner, slot in bindings:
            data = owner.animation_data or owner.animation_data_create()
            data.use_nla = True
            strip = data.nla_tracks.new().strips.new(action.name, first, action)
            if slot and hasattr(strip, "action_slot"):
                strip.action_slot = slot
            strip.action_frame_start, strip.action_frame_end = start, start + length
            strip.scale = frames / length
            strip.blend_type = "REPLACE"
            strip.extrapolation = "HOLD"
            strips.append(strip)
        # Look at the pose alone, then simulate from a settled start. Loops
        # play whole loops from their first frame, as they do in Blender:
        # starting cloth in the middle of a stride can leave it on the wrong
        # side of a leg. Other clips hold their first pose.
        self.simulate(False)
        cyclic = frames > 1 and self.is_cyclic(first, first + frames)
        self.simulate(True)
        begin = first - settle
        if cyclic and settle:
            for strip in strips:
                strip.repeat = repeats
            begin = first
            first += (repeats - 1) * frames
        for modifier in self.simulations:
            cache = modifier.point_cache
            cache.frame_end = max(cache.frame_end, first + frames)
            cache.frame_start = begin
            cache.frame_end = first + frames
        blend = min(frames // 2, round(LOOP_BLEND_SECONDS * self.fps)) if cyclic and settle else 0
        lead = ClipData("")
        for frame in range(begin, first):
            if frame >= first - blend:
                self.capture(lead, frame, 0)
            else:
                self.scene.frame_set(frame)
            step()
        seconds = length / frames / self.fps
        for i in range(frames if cyclic else frames + 1):
            self.capture(clip, first + i, i * seconds)
            step()
        if cyclic:
            # Cloth is not periodic, the skeleton is: ease the last frames into
            # the ones simulated right before the loop, which have these poses.
            for i in range(blend):
                amount = (i + 1) / (blend + 1)
                amount = amount * amount * (3 - 2 * amount)
                at = frames - blend + i
                clip.offsets[at] = [mix_offsets(a, b, amount)
                                    for a, b in zip(clip.offsets[at], lead.offsets[i])]
            clip.times.append(frames * seconds)
            clip.poses.append(clip.poses[0])
            clip.offsets.append(clip.offsets[0])
        return cyclic

    def run(self):
        self.progress(0.02)
        self.open()
        self.collect()
        if not self.objects:
            raise ImportIssue("blend_no_meshes")
        plan = find_clips(self.scene, self.armatures, self.related, self.notes)
        frames = sum((self.scene.frame_end - self.scene.frame_start + 1) if not action else
                     max(1, round(action.frame_range[1] - action.frame_range[0])) + 1
                     for _, action, _ in plan)
        if frames > MAX_TARGET_FRAMES:
            raise ImportIssue("blend_too_many_frames", "%d / %d" % (frames, MAX_TARGET_FRAMES))
        self.capture_rest()
        self.progress(0.08)

        settle = round(SETTLE_SECONDS * self.fps) if self.simulations else 0
        # Loops settle for at least one whole loop.
        total = max(1, frames + sum(
            max(settle, round(action.frame_range[1] - action.frame_range[0])) if settle else 0
            for _, action, _ in plan if action))
        done = [0]

        def step():
            done[0] += 1
            if done[0] % 4 == 0:
                self.progress(0.08 + 0.82 * min(1.0, done[0] / total))

        clips, summary = [], []
        timeline_over = False
        for name, action, bindings in plan:
            clip = ClipData(name)
            cyclic = False
            if action is None:
                self.play_timeline(clip, step)
            else:
                if not timeline_over:
                    # Controllers wait where the timeline starts.
                    self.scene.frame_set(self.scene.frame_start)
                    self.free_caches()
                    timeline_over = True
                stop_animation(self.animated_owners())
                cyclic = self.play_action(clip, action, bindings, step)
            for offsets in clip.offsets:
                clip.targets.append([m.add_target(o, self.tolerance)
                                     for m, o in zip(self.meshes, offsets)])
            clip.offsets = []
            clips.append(clip)
            summary.append({"name": name, "frames": len(clip.times),
                            "seconds": round(clip.times[-1], 4), "loop": cyclic})
        self.progress(0.92)
        size = write_glb(self.job["output"], self.job["maxBytes"], self.job["workdir"],
                         self.nodes, self.meshes, clips, self.notes)
        if len(clips) == 0:
            self.notes.add("blend_note_no_animations")
        for mesh in self.meshes:
            if mesh.max_error > self.extent * 2e-3:
                self.notes.add("blend_note_inexact", mesh.obj.name)
        self.progress(1)
        return {
            "clips": summary,
            "bytes": size,
            "extent": self.extent,
            "tolerance": self.tolerance,
            "blender": bpy.app.version_string,
            "meshes": [{"name": m.obj.name, "vertices": m.size[0], "triangles": len(m.loops) // 3,
                        "joints": len(m.joints), "targets": len(m.targets),
                        "secondary_motion": m.max_motion, "error": m.max_error}
                       for m in self.meshes],
        }


def main():
    with open(sys.argv[sys.argv.index("--") + 1], encoding="utf-8") as f:
        job = json.load(f)
    importer = Importer(job)
    try:
        report = importer.run()
        report["ok"] = True
    except ImportIssue as issue:
        report = {"ok": False, "id": issue.message_id, "detail": issue.detail}
    except Exception as error:  # Shown to the user; the log has the traceback.
        traceback.print_exc()
        report = {"ok": False, "id": "blend_failed", "detail": "%s: %s" %
                  (type(error).__name__, error)}
    report["notes"] = importer.notes.items
    with open(job["report"], "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1)


if __name__ == "__main__":
    main()
