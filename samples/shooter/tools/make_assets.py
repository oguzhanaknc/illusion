"""Writes the generated placeholder assets of the shooter (ADR 0069): the player, a rigged figure of boxes;
the soldier, the same figure with a helmet and a vest; the mannequin, a taller figure with Mixamo-style joint
names that carries the clips, so that both play them retargeted (ADR 0065) as they will play the clips of a
fetched pack; the animation graphs of the player and the soldier; the ragdoll profile both fall with; and the
soldier's behaviour tree.

Everything is made here from numbers, so it is the same on every machine and carries no third-party licence;
the greybox of the range and the weapons use the engine's built-in meshes. Real art comes later from the packs
of `assets/manifest.json`. Run it from anywhere, with only the Python standard library:

    python samples/shooter/tools/make_assets.py
"""

import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "assets"
PLAYER_MODEL = "assets:/models/player.gltf"
MANNEQUIN_MODEL = "assets:/animations/mannequin.gltf"
PLAYER_GRAPH = "assets:/animations/player.animgraph"
SOLDIER_MODEL = "assets:/models/soldier.gltf"
SOLDIER_GRAPH = "assets:/animations/soldier.animgraph"
RAGDOLL = "assets:/animations/humanoid.ragdoll"
SOLDIER_TREE = "assets:/ai/soldier.behavior"

# Speeds in m/s at which the graph plays only the walk, only the run and only the crouched walk; the scene
# gives the player's CharacterMovement the same speeds (make_scene.py).
WALK_SPEED = 3.0
RUN_SPEED = 6.0
CROUCH_SPEED = 1.5
ROLL_SECONDS = 0.6  # the roll clip; the module rolls the player for as long (Player.hpp, kRollSeconds)
AIM_RAISE_SECONDS = 0.15  # the aim clip lifts the weapon to the eye in this time
HIT_SECONDS = 0.35  # the flinch of a hit, played additively over the upper body

# The player, facing +z with its feet at y = 0: its joints (name, parent, offset from the parent in metres;
# every joint starts unrotated) and the boxes skinned to them (joint, low corner, high corner, around the
# joint). Its left is +x.
JOINTS = [
    ("hips", None, (0.0, 0.95, 0.0)),
    ("spine", "hips", (0.0, 0.12, 0.0)),
    ("chest", "spine", (0.0, 0.2, 0.0)),
    ("neck", "chest", (0.0, 0.24, 0.0)),
    ("head", "neck", (0.0, 0.08, 0.0)),
    ("upperarm_l", "chest", (0.21, 0.2, 0.0)),
    ("forearm_l", "upperarm_l", (0.0, -0.28, 0.0)),
    ("hand_l", "forearm_l", (0.0, -0.25, 0.0)),
    ("upperarm_r", "chest", (-0.21, 0.2, 0.0)),
    ("forearm_r", "upperarm_r", (0.0, -0.28, 0.0)),
    ("hand_r", "forearm_r", (0.0, -0.25, 0.0)),
    ("thigh_l", "hips", (0.1, -0.05, 0.0)),
    ("shin_l", "thigh_l", (0.0, -0.44, 0.0)),
    ("foot_l", "shin_l", (0.0, -0.4, 0.0)),
    ("thigh_r", "hips", (-0.1, -0.05, 0.0)),
    ("shin_r", "thigh_r", (0.0, -0.44, 0.0)),
    ("foot_r", "shin_r", (0.0, -0.4, 0.0)),
]
NAMES = [name for name, _, _ in JOINTS]
BOXES = [
    ("hips", (-0.15, -0.1, -0.1), (0.15, 0.1, 0.1)),
    ("spine", (-0.14, 0.0, -0.09), (0.14, 0.2, 0.09)),
    ("chest", (-0.19, 0.0, -0.11), (0.19, 0.25, 0.12)),
    ("neck", (-0.05, 0.0, -0.05), (0.05, 0.08, 0.05)),
    ("head", (-0.1, 0.0, -0.11), (0.1, 0.24, 0.12)),
    ("head", (-0.08, 0.1, 0.1), (0.08, 0.16, 0.14)),  # the visor shows which way the head faces
] + [box for side in "lr" for box in (
    (f"upperarm_{side}", (-0.05, -0.28, -0.05), (0.05, 0.03, 0.05)),
    (f"forearm_{side}", (-0.045, -0.25, -0.045), (0.045, 0.0, 0.045)),
    (f"hand_{side}", (-0.04, -0.1, -0.03), (0.04, 0.0, 0.04)),
    (f"thigh_{side}", (-0.07, -0.44, -0.07), (0.07, 0.03, 0.07)),
    (f"shin_{side}", (-0.055, -0.4, -0.055), (0.055, 0.0, 0.055)),
    (f"foot_{side}", (-0.055, -0.06, -0.07), (0.055, 0.0, 0.16)))]
# The soldier: the player's boxes with a helmet and a vest over them.
SOLDIER_BOXES = BOXES + [
    ("head", (-0.12, 0.13, -0.13), (0.12, 0.27, 0.13)),
    ("chest", (-0.21, 0.02, -0.13), (0.21, 0.23, 0.14)),
]

# The mannequin that carries the clips: the same figure 12 % taller, its joints named as Mixamo names them.
MANNEQUIN_SCALE = 1.12
MANNEQUIN_NAMES = {
    "hips": "mixamorig:Hips", "spine": "mixamorig:Spine", "chest": "mixamorig:Spine1", "neck": "mixamorig:Neck",
    "head": "mixamorig:Head", "upperarm_l": "mixamorig:LeftArm", "forearm_l": "mixamorig:LeftForeArm",
    "hand_l": "mixamorig:LeftHand", "upperarm_r": "mixamorig:RightArm", "forearm_r": "mixamorig:RightForeArm",
    "hand_r": "mixamorig:RightHand", "thigh_l": "mixamorig:LeftUpLeg", "shin_l": "mixamorig:LeftLeg",
    "foot_l": "mixamorig:LeftFoot", "thigh_r": "mixamorig:RightUpLeg", "shin_r": "mixamorig:RightLeg",
    "foot_r": "mixamorig:RightFoot",
}

# Clip name: (seconds per cycle, keys per cycle, loops).
CLIPS = {
    "idle": (2.0, 8, True),
    "walk": (1.0, 16, True),
    "run": (0.66, 16, True),
    "crouch_idle": (2.0, 8, True),
    "crouch_walk": (1.2, 16, True),
    "roll": (ROLL_SECONDS, 24, False),
    "hold": (1.0, 1, False),
    "aim": (AIM_RAISE_SECONDS, 3, False),
    "hit": (HIT_SECONDS, 12, False),
}
X_AXIS = (1.0, 0.0, 0.0)
Y_AXIS = (0.0, 1.0, 0.0)


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def scale(a, s):
    return tuple(x * s for x in a)


def axis_rotation(axis, angle):
    s = math.sin(angle / 2.0)
    return (axis[0] * s, axis[1] * s, axis[2] * s, math.cos(angle / 2.0))


def multiply(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def box(low, high):
    """Positions, normals and indices of an axis-aligned box (24 vertices, 36 indices)."""
    (x0, y0, z0), (x1, y1, z1) = low, high
    faces = [
        ((1, 0, 0), [(x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1)]),
        ((-1, 0, 0), [(x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0)]),
        ((0, 1, 0), [(x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0)]),
        ((0, -1, 0), [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)]),
        ((0, 0, 1), [(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)]),
        ((0, 0, -1), [(x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0)]),
    ]
    positions, normals, indices = [], [], []
    for normal, corners in faces:
        base = len(positions)
        positions += corners
        normals += [normal] * 4
        indices += [base, base + 1, base + 2, base, base + 2, base + 3]
    return positions, normals, indices


def model_positions(size=1.0):
    """Model-space position of every joint of the bind pose of a figure @p size times the player's."""
    model = {}
    for name, parent, offset in JOINTS:
        model[name] = add(model[parent], scale(offset, size)) if parent else scale(offset, size)
    return [model[name] for name in NAMES]


def hold_weapon(rotations, sway=0.0):
    """Both arms forward, the hands together in front of the chest: the pose that holds a weapon. A positive
    angle about x swings a limb back."""
    rotations["upperarm_r"] = multiply(axis_rotation(Y_AXIS, -0.25), axis_rotation(X_AXIS, -0.7 + sway))
    rotations["forearm_r"] = axis_rotation(X_AXIS, -0.85)
    rotations["upperarm_l"] = multiply(axis_rotation(Y_AXIS, -0.55), axis_rotation(X_AXIS, -0.95 + sway))
    rotations["forearm_l"] = axis_rotation(X_AXIS, -0.7)


def raise_weapon(rotations, u):
    """The hold pose lifted towards the eye by @p u in [0, 1]: the arms come up, the head leans to the sights."""
    rotations["upperarm_r"] = multiply(axis_rotation(Y_AXIS, -0.25 - 0.15 * u), axis_rotation(X_AXIS, -0.7 - 0.75 * u))
    rotations["forearm_r"] = axis_rotation(X_AXIS, -0.85 + 0.35 * u)
    rotations["upperarm_l"] = multiply(axis_rotation(Y_AXIS, -0.55 + 0.05 * u), axis_rotation(X_AXIS, -0.95 - 0.6 * u))
    rotations["forearm_l"] = axis_rotation(X_AXIS, -0.7 + 0.2 * u)
    rotations["head"] = axis_rotation(X_AXIS, 0.15 * u)


def crouch(rotations, hips, swing):
    """Bent knees with the hips lowered so that the feet stay on the ground; @p swing moves the legs."""
    for side, sign in (("l", 1.0), ("r", -1.0)):
        rotations[f"thigh_{side}"] = axis_rotation(X_AXIS, -1.2 + sign * swing)
        rotations[f"shin_{side}"] = axis_rotation(X_AXIS, 1.6)
        rotations[f"foot_{side}"] = axis_rotation(X_AXIS, -0.4)
    rotations["spine"] = axis_rotation(X_AXIS, 0.3)
    rotations["chest"] = axis_rotation(X_AXIS, -0.2)
    hips[1] = 0.64


def pose(clip, u):
    """The local rotations (quaternions x, y, z, w by joint name) and the hips' translation of @p clip at
    @p u, the fraction of its cycle in [0, 1], in the player's proportions."""
    turn = 2.0 * math.pi * u
    rotations = {}
    hips = list(JOINTS[0][2])
    if clip in ("idle", "crouch_idle"):
        rotations["chest"] = axis_rotation(X_AXIS, 0.03 * math.sin(turn))
        hold_weapon(rotations, 0.02 * math.sin(turn))
        if clip == "crouch_idle":
            crouch(rotations, hips, 0.0)
        hips[1] += 0.006 * math.sin(turn)
    elif clip in ("walk", "run"):
        walk = clip == "walk"
        swing, bend = (0.45, 0.7) if walk else (0.8, 1.2)
        for side, phase in (("l", 0.0), ("r", 0.5)):
            angle = turn + 2.0 * math.pi * phase
            rotations[f"thigh_{side}"] = axis_rotation(X_AXIS, swing * math.sin(angle))
            # The foot lifts while the leg swings forward.
            rotations[f"shin_{side}"] = axis_rotation(X_AXIS, bend * max(0.0, -math.cos(angle)))
        rotations["spine"] = axis_rotation(X_AXIS, -0.05 if walk else -0.18)
        hold_weapon(rotations, 0.04 * math.sin(2.0 * turn))
        hips[1] += (0.02 if walk else 0.05) * math.sin(2.0 * turn)
    elif clip == "crouch_walk":
        crouch(rotations, hips, 0.3 * math.sin(turn))
        hold_weapon(rotations)
        hips[1] += 0.015 * math.sin(2.0 * turn)
    elif clip == "roll":
        # A forward roll: the hips drop, the body turns once about x with the knees tucked, and gets up.
        tuck = math.sin(math.pi * u)
        rotations["hips"] = axis_rotation(X_AXIS, 2.0 * math.pi * u)
        for side in ("l", "r"):
            rotations[f"thigh_{side}"] = axis_rotation(X_AXIS, -1.6 * tuck)
            rotations[f"shin_{side}"] = axis_rotation(X_AXIS, 2.0 * tuck)
        rotations["spine"] = axis_rotation(X_AXIS, 0.6 * tuck)
        hold_weapon(rotations)
        hips[1] = JOINTS[0][2][1] - 0.5 * tuck
    elif clip == "hold":
        hold_weapon(rotations)
    elif clip == "aim":
        raise_weapon(rotations, u)
    elif clip == "hit":
        # The upper body is knocked back and recovers; it starts and ends at rest, so it adds only the flinch.
        knock = math.sin(math.pi * u) * (1.0 - u)
        rotations["spine"] = axis_rotation(X_AXIS, -0.35 * knock)
        rotations["chest"] = axis_rotation(X_AXIS, -0.25 * knock)
        rotations["head"] = axis_rotation(X_AXIS, -0.4 * knock)
    return rotations, tuple(hips)


class Gltf:
    """The buffer, views and accessors of one glTF file being written."""

    def __init__(self):
        self.blob = bytearray()
        self.views = []
        self.accessors = []

    def accessor(self, fmt, rows, component_type, kind, minmax=False):
        while len(self.blob) % 4:
            self.blob.append(0)
        offset = len(self.blob)
        for row in rows:
            self.blob.extend(struct.pack("<" + fmt, *(row if isinstance(row, tuple) else (row,))))
        self.views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(self.blob) - offset})
        accessor = {"bufferView": len(self.views) - 1, "componentType": component_type, "count": len(rows),
                    "type": kind}
        if minmax:
            columns = list(zip(*[row if isinstance(row, tuple) else (row,) for row in rows]))
            accessor["min"] = [min(c) for c in columns]
            accessor["max"] = [max(c) for c in columns]
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def write_figure(path, name, size, joint_names, clips, boxes=None):
    """A skinned figure of @p boxes (BOXES when none) @p size times the player's, its joints named by
    @p joint_names, with the clips of @p clips (names of CLIPS). Every channel of a clip has the same keys; the
    keys of a looping clip end as they start."""
    model = model_positions(size)
    positions, normals, joints, weights, indices = [], [], [], [], []
    for joint, low, high in boxes or BOXES:
        origin = model[NAMES.index(joint)]
        box_positions, box_normals, box_indices = box(add(origin, scale(low, size)), add(origin, scale(high, size)))
        base = len(positions)
        positions += box_positions
        normals += box_normals
        joints += [(NAMES.index(joint), 0, 0, 0)] * len(box_positions)
        weights += [(1.0, 0.0, 0.0, 0.0)] * len(box_positions)
        indices += [base + i for i in box_indices]

    gltf = Gltf()
    attributes = {"POSITION": gltf.accessor("3f", positions, 5126, "VEC3", minmax=True),
                  "NORMAL": gltf.accessor("3f", normals, 5126, "VEC3"),
                  "JOINTS_0": gltf.accessor("4B", joints, 5121, "VEC4"),
                  "WEIGHTS_0": gltf.accessor("4f", weights, 5126, "VEC4")}
    index_accessor = gltf.accessor("H", indices, 5123, "SCALAR")
    inverse_binds = [(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1) for x, y, z in model]
    inverse_bind = gltf.accessor("16f", inverse_binds, 5126, "MAT4")

    animations = []
    for clip in clips:
        seconds, keys, _ = CLIPS[clip]
        times = [seconds * k / keys for k in range(keys + 1)]
        poses = [pose(clip, k / keys) for k in range(keys + 1)]
        time_accessor = gltf.accessor("f", times, 5126, "SCALAR", minmax=True)
        samplers, channels = [], []
        for joint in sorted({j for rotations, _ in poses for j in rotations}, key=NAMES.index):
            output = gltf.accessor("4f", [rotations.get(joint, (0.0, 0.0, 0.0, 1.0)) for rotations, _ in poses],
                                   5126, "VEC4")
            samplers.append({"input": time_accessor, "output": output, "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1, "target": {"node": NAMES.index(joint), "path": "rotation"}})
        output = gltf.accessor("3f", [scale(hips, size) for _, hips in poses], 5126, "VEC3")
        samplers.append({"input": time_accessor, "output": output, "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": 0, "path": "translation"}})
        animations.append({"name": clip, "samplers": samplers, "channels": channels})

    nodes = []
    for index, (joint, _, offset) in enumerate(JOINTS):
        node = {"name": joint_names[joint], "translation": list(scale(offset, size))}
        children = [child for child, (_, parent, _) in enumerate(JOINTS) if parent == joint]
        if children:
            node["children"] = children
        nodes.append(node)
    nodes.append({"name": name, "mesh": 0, "skin": 0})
    bin_path = path.with_suffix(".bin")
    document = {
        "asset": {"version": "2.0", "generator": "illusion shooter make_assets.py"},
        "scene": 0,
        "scenes": [{"nodes": [0, len(nodes) - 1]}],
        "nodes": nodes,
        "meshes": [{"name": name, "primitives": [{"attributes": attributes, "indices": index_accessor}]}],
        "skins": [{"name": name, "joints": list(range(len(NAMES))), "inverseBindMatrices": inverse_bind}],
        "buffers": [{"byteLength": len(gltf.blob), "uri": bin_path.name}],
        "bufferViews": gltf.views,
        "accessors": gltf.accessors,
    }
    if animations:
        document["animations"] = animations
    path.parent.mkdir(parents=True, exist_ok=True)
    bin_path.write_bytes(bytes(gltf.blob))
    path.write_text(json.dumps(document, separators=(",", ":")) + "\n", encoding="utf-8", newline="\n")


CLIP = f"{MANNEQUIN_MODEL}#animation/"


def locomotion_state():
    """Idle, walk and run blended by "speed"."""
    return {"name": "locomotion", "blend1d": {"parameter": "speed", "points": [
        {"value": 0, "clip": f"{CLIP}idle"}, {"value": WALK_SPEED, "clip": f"{CLIP}walk"},
        {"value": RUN_SPEED, "clip": f"{CLIP}run"}]}}


def bool_condition(parameter, value):
    return [{"parameter": parameter, "compare": "Equal", "value": value}]


def aim_layer():
    """Additive over the upper body from the spine: the hold pose adds nothing, the aim clip lifts the weapon to
    the eye while "aim"."""
    return {
        "name": "aim", "blend": "Additive", "mask": [{"joint": "spine", "weight": 1}], "entry": "lowered",
        "states": [
            {"name": "lowered", "clip": f"{CLIP}hold", "loop": False},
            {"name": "raised", "clip": f"{CLIP}aim", "loop": False}],
        "transitions": [
            {"from": "lowered", "to": "raised", "duration": 0.05, "conditions": bool_condition("aim", True)},
            {"from": "raised", "to": "lowered", "duration": 0.15, "conditions": bool_condition("aim", False)}]}


def reaction_layer():
    """Additive over the upper body from the spine: the "hit" trigger plays the flinch from any state; the
    hold pose of "steady" adds nothing."""
    return {
        "name": "reaction", "blend": "Additive", "mask": [{"joint": "spine", "weight": 1}], "entry": "steady",
        "states": [
            {"name": "steady", "clip": f"{CLIP}hold", "loop": False},
            {"name": "flinch", "clip": f"{CLIP}hit", "loop": False}],
        "transitions": [
            {"from": "*", "to": "flinch", "duration": 0.03, "conditions": [{"parameter": "hit"}]},
            {"from": "flinch", "to": "steady", "duration": 0.05, "exitTime": 0.95}]}


def write_json(path, document):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8", newline="\n")


def write_player_graph(path):
    """The player's animation graph. Base layer: locomotion; crouched idle and walk while "crouch"; a roll on
    the "roll" trigger from any state, back to the walk when it ends. Then the aim and the reaction layers.
    Every clip is the mannequin's, so it plays retargeted on the player's skeleton."""
    write_json(path, {
        "format": "illusion.animgraph",
        "version": 1,
        "parameters": [{"name": "speed", "type": "Float"}, {"name": "crouch", "type": "Bool"},
                       {"name": "roll", "type": "Trigger"}, {"name": "aim", "type": "Bool"},
                       {"name": "hit", "type": "Trigger"}],
        "layers": [{
            "name": "base", "entry": "locomotion",
            "states": [
                locomotion_state(),
                {"name": "crouch", "blend1d": {"parameter": "speed", "points": [
                    {"value": 0, "clip": f"{CLIP}crouch_idle"}, {"value": CROUCH_SPEED, "clip": f"{CLIP}crouch_walk"}]}},
                {"name": "roll", "clip": f"{CLIP}roll", "loop": False}],
            "transitions": [
                {"from": "*", "to": "roll", "duration": 0.08, "conditions": [{"parameter": "roll"}]},
                {"from": "roll", "to": "locomotion", "duration": 0.12, "exitTime": 0.9},
                {"from": "locomotion", "to": "crouch", "duration": 0.2, "conditions": bool_condition("crouch", True)},
                {"from": "crouch", "to": "locomotion", "duration": 0.2,
                 "conditions": bool_condition("crouch", False)}]},
            aim_layer(), reaction_layer()],
    })


def write_soldier_graph(path):
    """The soldier's animation graph. Base layer: locomotion (its NavAgent writes "speed"); crouched behind
    cover while "cover". Then the aim layer (raised while it shoots) and the reaction layer."""
    write_json(path, {
        "format": "illusion.animgraph",
        "version": 1,
        "parameters": [{"name": "speed", "type": "Float"}, {"name": "cover", "type": "Bool"},
                       {"name": "aim", "type": "Bool"}, {"name": "hit", "type": "Trigger"}],
        "layers": [{
            "name": "base", "entry": "locomotion",
            "states": [locomotion_state(), {"name": "cover", "clip": f"{CLIP}crouch_idle"}],
            "transitions": [
                {"from": "locomotion", "to": "cover", "duration": 0.2, "conditions": bool_condition("cover", True)},
                {"from": "cover", "to": "locomotion", "duration": 0.15,
                 "conditions": bool_condition("cover", False)}]},
            aim_layer(), reaction_layer()],
    })


# The ragdoll of both figures, one capsule per bone that matters (joint, radius, half height, centre in the
# joint's space, capsule along x instead of y, cone limit or None). The bones of the figure point along +y (the
# spine) or -y (the limbs); the joints without a part (spine, neck, hands, feet) move with their parent's part.
RAGDOLL_PARTS = [
    ("hips", 0.11, 0.06, (0.0, 0.0, 0.0), True, None),
    ("chest", 0.13, 0.07, (0.0, 0.13, 0.0), True, 0.5),
    ("head", 0.11, 0.02, (0.0, 0.12, 0.0), False, 0.6),
] + [part for side in "lr" for part in (
    (f"upperarm_{side}", 0.05, 0.09, (0.0, -0.13, 0.0), False, 1.2),
    (f"forearm_{side}", 0.045, 0.08, (0.0, -0.125, 0.0), False, 1.0),
    (f"thigh_{side}", 0.07, 0.14, (0.0, -0.22, 0.0), False, 0.9),
    (f"shin_{side}", 0.055, 0.14, (0.0, -0.2, 0.0), False, 0.9))]
ACROSS = [0.0, 0.0, 0.7071068, 0.7071068]  # turns the capsule's axis from +y to x


def write_ragdoll(path):
    """The `.ragdoll` profile of RAGDOLL_PARTS, shared by the player and the soldier (one skeleton)."""
    parts = []
    for joint, radius, half_height, offset, across, swing in RAGDOLL_PARTS:
        part = {"joint": joint, "radius": radius, "halfHeight": half_height, "offset": list(offset)}
        if across:
            part["rotation"] = ACROSS
        if swing is not None:
            part["swingLimit"] = swing
            part["twistMin"] = -0.3
            part["twistMax"] = 0.3
        parts.append(part)
    write_json(path, {"format": "illusion.ragdoll", "version": 1, "parts": parts})


def moves(key, acceptance):
    return {"moveTo": {"key": key, "acceptance": acceptance}}


def write_soldier_tree(path):
    """The soldier's behaviour tree. The module sets "engaged" while the soldier has seen the player and not
    forgotten them, and serves the actions "findCover" (picks a cover point of the level into "cover") and
    "shoot" (aims and fires one burst). Its AiPerception sets "target" and "lastKnown", also for what it hears.
    - fight (while engaged): run to cover (or stand where it is when none fits), then shoot bursts;
    - investigate (a last known position): run there, look around, forget it;
    - patrol between "patrolA" and "patrolB"."""
    write_json(path, {
        "format": "illusion.behavior",
        "version": 1,
        "blackboard": [
            {"name": "target", "type": "Entity"}, {"name": "lastKnown", "type": "Vector3"},
            {"name": "engaged", "type": "Bool"}, {"name": "cover", "type": "Vector3"},
            {"name": "patrolA", "type": "Vector3"}, {"name": "patrolB", "type": "Vector3"}],
        "root": {"name": "soldier", "selector": [
            {"name": "fight", "guard": {
                "key": "engaged", "compare": "Equal", "value": True, "abort": "LowerPriority",
                "child": {"sequence": [
                    {"name": "take cover", "selector": [
                        {"sequence": [{"action": "findCover"}, dict(moves("cover", 0.5), name="run to cover")]},
                        {"name": "hold position", "stop": {}}]},
                    {"name": "suppress", "repeat": {"count": 0, "child": {"sequence": [
                        {"action": "shoot"},
                        {"name": "duck", "wait": {"seconds": 0.8, "deviation": 0.2}}]}}}]}}},
            {"name": "investigate", "guard": {
                "key": "lastKnown", "compare": "IsSet", "abort": "LowerPriority",
                "child": {"sequence": [
                    dict(moves("lastKnown", 1.5), name="chase"),
                    {"name": "look around", "wait": {"seconds": 2.0, "deviation": 0.5}},
                    {"setValue": {"key": "lastKnown", "value": None}}]}}},
            {"name": "patrol", "sequence": [
                moves("patrolA", 0.5), {"wait": {"seconds": 1.5}},
                moves("patrolB", 0.5), {"wait": {"seconds": 1.5}}]}]},
    })


def main():
    write_figure(ROOT / "models" / "player.gltf", "player", 1.0, {name: name for name in NAMES}, [])
    write_figure(ROOT / "models" / "soldier.gltf", "soldier", 1.0, {name: name for name in NAMES}, [],
                 SOLDIER_BOXES)
    write_figure(ROOT / "animations" / "mannequin.gltf", "mannequin", MANNEQUIN_SCALE, MANNEQUIN_NAMES, list(CLIPS))
    write_player_graph(ROOT / "animations" / "player.animgraph")
    write_soldier_graph(ROOT / "animations" / "soldier.animgraph")
    write_ragdoll(ROOT / "animations" / "humanoid.ragdoll")
    write_soldier_tree(ROOT / "ai" / "soldier.behavior")


if __name__ == "__main__":
    main()
