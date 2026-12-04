"""Writes the generated placeholder assets of the shooter (ADR 0069): the player, a rigged figure of boxes;
the soldier, the same figure with a helmet and a vest; the mannequin, a taller figure with Mixamo-style joint
names that carries the clips, so that both play them retargeted (ADR 0065) as they will play the clips of a
fetched pack; the heavy mech and the melee creature, rigs of their own with their own clips; the animation
graphs of the player, the soldier, the mech, the creature and the friendly NPC; the ragdoll profiles; the
behaviour trees of the enemies; and, through make_effects.py, the sounds, music, sprites and decals.

Everything is made here from numbers, so it is the same on every machine and carries no third-party licence;
the greybox of the range and the weapons use the engine's built-in meshes. Real art comes later from the packs
of `assets/manifest.json`. Run it from anywhere, with only the Python standard library:

    python samples/shooter/tools/make_assets.py
"""

import json
import math
import struct
from pathlib import Path

import make_effects

ROOT = Path(__file__).resolve().parent.parent / "assets"
PLAYER_MODEL = "assets:/models/player.gltf"
MANNEQUIN_MODEL = "assets:/animations/mannequin.gltf"
PLAYER_GRAPH = "assets:/animations/player.animgraph"
SOLDIER_MODEL = "assets:/models/soldier.gltf"
SOLDIER_GRAPH = "assets:/animations/soldier.animgraph"
RAGDOLL = "assets:/animations/humanoid.ragdoll"
SOLDIER_TREE = "assets:/ai/soldier.behavior"
NPC_GRAPH = "assets:/animations/npc.animgraph"
MECH_MODEL = "assets:/models/mech.gltf"
MECH_GRAPH = "assets:/animations/mech.animgraph"
MECH_TREE = "assets:/ai/mech.behavior"
CREATURE_MODEL = "assets:/models/creature.gltf"
CREATURE_GRAPH = "assets:/animations/creature.animgraph"
CREATURE_RAGDOLL = "assets:/animations/creature.ragdoll"
CREATURE_TREE = "assets:/ai/creature.behavior"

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
    "rest": (2.0, 8, True),
    "talk": (2.4, 24, True),
}
X_AXIS = (1.0, 0.0, 0.0)
Y_AXIS = (0.0, 1.0, 0.0)
Z_AXIS = (0.0, 0.0, 1.0)

# The heavy mech, facing +z with its feet at y = 0, 3 m tall: a pelvis on two legs, an armoured torso with a
# cannon on each side, the sensor head on top (the weak point above MECH_HEAD_HEIGHT) and cooling vents on its
# back (the weak point from behind).
MECH_HEAD_HEIGHT = 2.75
MECH_JOINTS = [
    ("pelvis", None, (0.0, 1.5, 0.0)),
    ("torso", "pelvis", (0.0, 0.3, 0.0)),
    ("sensor", "torso", (0.0, 1.0, 0.1)),
    ("cannon_l", "torso", (0.8, 0.6, 0.0)),
    ("cannon_r", "torso", (-0.8, 0.6, 0.0)),
    ("thigh_l", "pelvis", (0.4, -0.1, 0.0)),
    ("shin_l", "thigh_l", (0.0, -0.65, 0.0)),
    ("foot_l", "shin_l", (0.0, -0.7, 0.0)),
    ("thigh_r", "pelvis", (-0.4, -0.1, 0.0)),
    ("shin_r", "thigh_r", (0.0, -0.65, 0.0)),
    ("foot_r", "shin_r", (0.0, -0.7, 0.0)),
]
MECH_BOXES = [
    ("pelvis", (-0.45, -0.2, -0.35), (0.45, 0.2, 0.35)),
    ("torso", (-0.6, 0.0, -0.5), (0.6, 1.0, 0.5)),
    ("torso", (-0.4, 0.3, -0.7), (0.4, 0.9, -0.5)),  # the vents on its back
    ("sensor", (-0.25, -0.05, -0.2), (0.25, 0.3, 0.3)),
] + [box for side in "lr" for box in (
    (f"cannon_{side}", (-0.18, -0.18, -0.35), (0.18, 0.18, 0.9)),
    (f"thigh_{side}", (-0.16, -0.65, -0.16), (0.16, 0.05, 0.16)),
    (f"shin_{side}", (-0.13, -0.7, -0.13), (0.13, 0.0, 0.13)),
    (f"foot_{side}", (-0.22, -0.05, -0.3), (0.22, 0.1, 0.45)))]
MECH_TELEGRAPH_SECONDS = 0.5  # the charge clip braces and raises the cannons in this time
MECH_CLIPS = {
    "idle": (2.4, 8, True),
    "walk": (1.6, 16, True),
    "rest": (1.0, 1, False),
    "charge": (MECH_TELEGRAPH_SECONDS, 6, False),
    "fire": (0.3, 6, True),
    "stagger": (0.9, 12, False),
    "collapse": (1.8, 18, False),
    "hit": (0.3, 8, False),
}

# The melee creature, a low four-legged hunter facing +z with its feet at y = 0: the body (its hips), the chest
# ahead of it, the neck, the head with a jaw, a tail, and four legs.
CREATURE_JOINTS = [
    ("body", None, (0.0, 0.65, -0.3)),
    ("chest", "body", (0.0, 0.05, 0.55)),
    ("neck", "chest", (0.0, 0.1, 0.3)),
    ("head", "neck", (0.0, 0.05, 0.2)),
    ("jaw", "head", (0.0, -0.06, 0.05)),
    ("tail", "body", (0.0, 0.05, -0.25)),
] + [joint for side, x in (("l", 0.2), ("r", -0.2)) for joint in (
    (f"front_upper_{side}", "chest", (x, -0.05, 0.05)),
    (f"front_lower_{side}", f"front_upper_{side}", (0.0, -0.3, 0.0)),
    (f"front_foot_{side}", f"front_lower_{side}", (0.0, -0.31, 0.0)),
    (f"hind_upper_{side}", "body", (x, -0.05, 0.0)),
    (f"hind_lower_{side}", f"hind_upper_{side}", (0.0, -0.3, 0.0)),
    (f"hind_foot_{side}", f"hind_lower_{side}", (0.0, -0.26, 0.0)))]
CREATURE_BOXES = [
    ("body", (-0.22, -0.15, -0.3), (0.22, 0.18, 0.3)),
    ("chest", (-0.25, -0.18, -0.25), (0.25, 0.2, 0.25)),
    ("neck", (-0.1, -0.08, 0.0), (0.1, 0.1, 0.25)),
    ("head", (-0.13, -0.05, -0.05), (0.13, 0.12, 0.3)),
    ("jaw", (-0.1, -0.06, 0.0), (0.1, 0.0, 0.28)),
    ("tail", (-0.05, -0.05, -0.6), (0.05, 0.05, 0.0)),
] + [box for side in "lr" for leg in ("front", "hind") for box in (
    (f"{leg}_upper_{side}", (-0.06, -0.3, -0.06), (0.06, 0.04, 0.06)),
    (f"{leg}_lower_{side}", (-0.05, -0.3, -0.05), (0.05, 0.0, 0.05)),
    (f"{leg}_foot_{side}", (-0.05, -0.04, -0.05), (0.05, 0.02, 0.1)))]
CREATURE_LUNGE_SECONDS = 0.6  # the lunge clip: a crouch, then the leap with the jaw open
CREATURE_CLIPS = {
    "idle": (2.0, 8, True),
    "run": (0.45, 12, True),
    "rest": (1.0, 1, False),
    "lunge": (CREATURE_LUNGE_SECONDS, 12, False),
    "hit": (0.3, 8, False),
}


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


def model_positions(size=1.0, joints=None):
    """Model-space position of every joint of the bind pose of a figure @p size times the player's (or of the
    rig @p joints)."""
    model = {}
    for name, parent, offset in joints or JOINTS:
        model[name] = add(model[parent], scale(offset, size)) if parent else scale(offset, size)
    return [model[name] for name, _, _ in joints or JOINTS]


def rotate(q, v):
    """@p v turned by the quaternion @p q."""
    qx, qy, qz, qw = q
    x, y, z = v
    tx, ty, tz = 2.0 * (qy * z - qz * y), 2.0 * (qz * x - qx * z), 2.0 * (qx * y - qy * x)
    return (x + qw * tx + qy * tz - qz * ty, y + qw * ty + qz * tx - qx * tz, z + qw * tz + qx * ty - qy * tx)


def conjugate(q):
    return (-q[0], -q[1], -q[2], q[3])


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(a):
    return scale(a, 1.0 / math.sqrt(dot(a, a)))


def from_to(a, b):
    """The shortest rotation that turns the unit vector @p a onto the unit vector @p b."""
    w = 1.0 + dot(a, b)
    if w < 1e-6:
        axis = cross(a, X_AXIS) if abs(a[0]) < 0.9 else cross(a, Y_AXIS)
        return axis_rotation(unit(axis), math.pi)
    x, y, z = cross(a, b)
    length = math.sqrt(x * x + y * y + z * z + w * w)
    return (x / length, y / length, z / length, w / length)


# The arms hold the weapon with targets about the chest joint in the spine's orientation (left +x, forward +z),
# solved by two-bone IK, so that both hands are where a weapon of the module's sockets (WEAPON_SOCKETS) and its grip
# put them. The chest turns to the right (TWIST) so that the left shoulder comes forward and the stock rests at the
# right one; the neck turns the head back. Each hand looks down its weapon: its -y along +z, its +z up.
HAND_ROTATION = axis_rotation(X_AXIS, -math.pi / 2.0)
TWIST = -0.45
UPPER_ARM = 0.28
FOREARM = 0.25
HOLD = {"hand_r": (-0.13, 0.04, 0.24), "hand_l": (-0.115, 0.02, 0.45)}
RAISED = {"hand_r": (-0.12, 0.17, 0.24), "hand_l": (-0.105, 0.15, 0.45)}
ELBOW_POLES = {"hand_r": (-0.6, -0.6, -0.1), "hand_l": (0.3, -0.8, 0.0)}


def arm_rotations(side, target, chest, rotations):
    """The local rotations of the arm @p side ("l" or "r") that put its hand at @p target (about the chest joint, in
    the spine's orientation) under the chest's local rotation @p chest."""
    shoulder = next(offset for name, _, offset in JOINTS if name == f"upperarm_{side}")
    target = rotate(conjugate(chest), target)
    pole = rotate(conjugate(chest), ELBOW_POLES[f"hand_{side}"])
    reach = sub(target, shoulder)
    distance = min(math.sqrt(dot(reach, reach)), (UPPER_ARM + FOREARM) * 0.999)
    toward = unit(reach)
    bend = unit(sub(pole, scale(toward, dot(pole, toward))))
    cosine = (UPPER_ARM ** 2 + distance ** 2 - FOREARM ** 2) / (2.0 * UPPER_ARM * distance)
    angle = math.acos(max(-1.0, min(1.0, cosine)))
    elbow = add(shoulder, add(scale(toward, UPPER_ARM * math.cos(angle)), scale(bend, UPPER_ARM * math.sin(angle))))
    hand = add(shoulder, scale(toward, distance))
    down = (0.0, -1.0, 0.0)
    upper = from_to(down, unit(sub(elbow, shoulder)))
    fore = multiply(from_to(rotate(upper, down), unit(sub(hand, elbow))), upper)
    rotations[f"upperarm_{side}"] = upper
    rotations[f"forearm_{side}"] = multiply(conjugate(upper), fore)
    rotations[f"hand_{side}"] = multiply(conjugate(fore), multiply(conjugate(chest), HAND_ROTATION))


def hold_weapon(rotations, sway=0.0, targets=None):
    """Both hands on the weapon in front of the chest, the stock at the right shoulder; @p sway (radians) bobs the
    weapon up and down a little."""
    twist = axis_rotation(Y_AXIS, TWIST)
    chest = multiply(rotations.get("chest", (0.0, 0.0, 0.0, 1.0)), twist)
    rotations["chest"] = chest
    rotations["neck"] = multiply(axis_rotation(Y_AXIS, -TWIST), rotations.get("neck", (0.0, 0.0, 0.0, 1.0)))
    for side in ("l", "r"):
        x, y, z = (targets or HOLD)[f"hand_{side}"]
        arm_rotations(side, (x, y - 0.3 * sway, z), chest, rotations)


def raise_weapon(rotations, u):
    """The hold pose lifted towards the eye by @p u in [0, 1]: the weapon comes up, the head leans to the sights."""
    targets = {hand: tuple(a + (b - a) * u for a, b in zip(HOLD[hand], RAISED[hand])) for hand in HOLD}
    hold_weapon(rotations, 0.0, targets)
    rotations["head"] = axis_rotation(X_AXIS, 0.15 * u)


def hand_space(point):
    """@p point of the chest's space in the space of the right hand of the hold pose, in metres."""
    return rotate(conjugate(HAND_ROTATION), sub(point, HOLD["hand_r"]))


# The weapons of the player and the soldiers on the right hand (the BoneAttachment of make_scene.py: offset along
# the hand's -y, which points down the barrel) and the grip of the left hand in the weapon's own space (the cube's,
# before the attachment's scale), where the hold pose puts that hand: the rifle's handguard, the pistol's frame
# below the right hand.
def weapon_socket(translation, size, grip):
    local = tuple((g - t) / s for g, t, s in zip(hand_space(grip), translation, size))
    return {"translation": list(translation), "scale": list(size)}, [round(c, 4) + 0.0 for c in local]


WEAPON_SOCKETS = {
    "rifle": weapon_socket((0.0, -0.18, 0.03), (0.06, 0.6, 0.12), HOLD["hand_l"]),
    "pistol": weapon_socket((0.0, -0.08, 0.03), (0.04, 0.2, 0.12), add(HOLD["hand_r"], (0.04, -0.03, 0.03))),
}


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
    elif clip in ("rest", "talk"):
        # Unarmed: the arms hang a little away from the body; while talking the hands gesture and the head nods.
        rotations["chest"] = axis_rotation(X_AXIS, 0.03 * math.sin(turn))
        rotations["upperarm_l"] = axis_rotation(Z_AXIS, 0.08)
        rotations["upperarm_r"] = axis_rotation(Z_AXIS, -0.08)
        if clip == "talk":
            rotations["upperarm_r"] = multiply(axis_rotation(Z_AXIS, -0.12),
                                               axis_rotation(X_AXIS, -0.45 - 0.2 * math.sin(turn)))
            rotations["forearm_r"] = axis_rotation(X_AXIS, -0.9 - 0.3 * math.sin(2.0 * turn))
            rotations["upperarm_l"] = multiply(axis_rotation(Z_AXIS, 0.1),
                                               axis_rotation(X_AXIS, -0.2 - 0.1 * math.sin(turn + 1.0)))
            rotations["forearm_l"] = axis_rotation(X_AXIS, -0.5 - 0.15 * math.sin(turn + 1.0))
            rotations["head"] = axis_rotation(X_AXIS, 0.06 * math.sin(2.0 * turn))
        hips[1] += 0.004 * math.sin(turn)
    return rotations, tuple(hips)


def knock_back(u):
    """A flinch that starts and ends at rest, at most about 0.4 at a third of the clip."""
    return math.sin(math.pi * u) * (1.0 - u)


def mech_pose(clip, u):
    """The local rotations and the pelvis translation of the mech's @p clip at @p u. A positive angle about x
    swings a leg back, leans the torso forward and points a cannon down."""
    turn = 2.0 * math.pi * u
    rotations = {}
    hips = list(MECH_JOINTS[0][2])

    def brace(amount):
        rotations["torso"] = axis_rotation(X_AXIS, -0.2 * amount)
        for side in "lr":
            rotations[f"cannon_{side}"] = axis_rotation(X_AXIS, -0.25 * amount)
            rotations[f"thigh_{side}"] = axis_rotation(X_AXIS, -0.3 * amount)
            rotations[f"shin_{side}"] = axis_rotation(X_AXIS, 0.55 * amount)
            rotations[f"foot_{side}"] = axis_rotation(X_AXIS, -0.25 * amount)
        hips[1] -= 0.08 * amount

    if clip == "idle":
        rotations["torso"] = axis_rotation(X_AXIS, 0.02 * math.sin(turn))
        for side in "lr":
            rotations[f"cannon_{side}"] = axis_rotation(X_AXIS, 0.03 * math.sin(turn))
        hips[1] += 0.01 * math.sin(turn)
    elif clip == "walk":
        for side, phase in (("l", 0.0), ("r", 0.5)):
            angle = turn + 2.0 * math.pi * phase
            rotations[f"thigh_{side}"] = axis_rotation(X_AXIS, 0.35 * math.sin(angle))
            rotations[f"shin_{side}"] = axis_rotation(X_AXIS, 0.5 * max(0.0, -math.cos(angle)))
        rotations["torso"] = axis_rotation(Y_AXIS, 0.06 * math.sin(turn))
        hips[1] -= 0.06 * abs(math.sin(turn))
    elif clip == "charge":
        brace(u)
    elif clip == "fire":
        brace(1.0)
        kick = 0.5 * (1.0 - math.cos(turn))
        rotations["torso"] = axis_rotation(X_AXIS, -0.2 - 0.04 * kick)
        for side in "lr":
            rotations[f"cannon_{side}"] = axis_rotation(X_AXIS, -0.25 - 0.12 * kick)
    elif clip == "stagger":
        knock = knock_back(u)
        rotations["torso"] = multiply(axis_rotation(Y_AXIS, 0.5 * knock), axis_rotation(X_AXIS, -0.4 * knock))
        rotations["sensor"] = axis_rotation(X_AXIS, -0.4 * knock)
        for side in "lr":
            rotations[f"cannon_{side}"] = axis_rotation(X_AXIS, 0.6 * knock)
        hips[1] -= 0.15 * math.sin(math.pi * u)
    elif clip == "collapse":
        # The knees buckle, the pelvis drops so that the feet stay on the ground, the torso and the cannons slump.
        e = u * u * (3.0 - 2.0 * u)
        for side in "lr":
            rotations[f"thigh_{side}"] = axis_rotation(X_AXIS, -1.2 * e)
            rotations[f"shin_{side}"] = axis_rotation(X_AXIS, 1.9 * e)
            rotations[f"foot_{side}"] = axis_rotation(X_AXIS, -0.7 * e)
            rotations[f"cannon_{side}"] = axis_rotation(X_AXIS, 0.7 * e)
        rotations["torso"] = axis_rotation(X_AXIS, 0.6 * e)
        rotations["sensor"] = axis_rotation(X_AXIS, 0.5 * e)
        hips[1] -= 0.6 * e
    elif clip == "hit":
        knock = knock_back(u)
        rotations["torso"] = axis_rotation(X_AXIS, -0.12 * knock)
        rotations["sensor"] = axis_rotation(X_AXIS, -0.25 * knock)
    return rotations, tuple(hips)


def creature_pose(clip, u):
    """The local rotations and the body translation of the creature's @p clip at @p u. A positive angle about x
    swings a leg back and tips the chest, the neck, the head and the jaw down."""
    turn = 2.0 * math.pi * u
    rotations = {}
    hips = list(CREATURE_JOINTS[0][2])
    if clip == "idle":
        rotations["chest"] = axis_rotation(X_AXIS, 0.03 * math.sin(turn))
        rotations["tail"] = axis_rotation(Y_AXIS, 0.3 * math.sin(turn))
        rotations["jaw"] = axis_rotation(X_AXIS, 0.08 * (1.0 - math.cos(turn)))
        hips[1] += 0.008 * math.sin(turn)
    elif clip == "run":
        # A gallop: the front legs reach together, the hind legs push half a stride later.
        for leg, phase in (("front", 0.0), ("hind", 0.5)):
            angle = turn + 2.0 * math.pi * phase
            for side in "lr":
                rotations[f"{leg}_upper_{side}"] = axis_rotation(X_AXIS, 0.7 * math.sin(angle))
                rotations[f"{leg}_lower_{side}"] = axis_rotation(X_AXIS, 0.6 * max(0.0, math.cos(angle)))
        rotations["chest"] = axis_rotation(X_AXIS, 0.1 * math.sin(turn))
        rotations["tail"] = axis_rotation(X_AXIS, -0.3 + 0.15 * math.sin(turn))
        hips[1] += 0.05 * math.sin(turn)
    elif clip == "lunge":
        # A crouch over the first 40 %, then the leap: the hind legs push, the front legs reach, the jaw opens.
        crouch = min(u / 0.4, 1.0)
        leap = math.sin(math.pi * max(u - 0.4, 0.0) / 0.6)
        for side in "lr":
            rotations[f"hind_upper_{side}"] = axis_rotation(X_AXIS, -0.4 * crouch + 1.2 * leap)
            rotations[f"hind_lower_{side}"] = axis_rotation(X_AXIS, 0.6 * crouch * (1.0 - leap))
            rotations[f"front_upper_{side}"] = axis_rotation(X_AXIS, 0.3 * crouch - 1.3 * leap)
        rotations["chest"] = axis_rotation(X_AXIS, -0.2 * leap)
        rotations["head"] = axis_rotation(X_AXIS, -0.2 * crouch)
        rotations["jaw"] = axis_rotation(X_AXIS, 0.6 * leap)
        hips[1] += -0.15 * crouch + 0.35 * leap
    elif clip == "hit":
        knock = knock_back(u)
        rotations["chest"] = axis_rotation(X_AXIS, -0.2 * knock)
        rotations["head"] = axis_rotation(X_AXIS, -0.3 * knock)
    return rotations, tuple(hips)


class Rig:
    """A skeleton (joints: name, parent, offset), the boxes skinned to it and its clips with their pose
    function."""

    def __init__(self, joints, boxes, clips, pose_of):
        self.joints = joints
        self.names = [name for name, _, _ in joints]
        self.boxes = boxes
        self.clips = clips
        self.pose = pose_of


HUMAN = Rig(JOINTS, BOXES, CLIPS, pose)
MECH = Rig(MECH_JOINTS, MECH_BOXES, MECH_CLIPS, mech_pose)
CREATURE = Rig(CREATURE_JOINTS, CREATURE_BOXES, CREATURE_CLIPS, creature_pose)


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
        # Floats are rounded to six decimals so that the platforms' libm (acos, sin) write the same bytes.
        rows = [tuple(round(v, 6) + 0.0 if isinstance(v, float) else v
                      for v in (row if isinstance(row, tuple) else (row,))) for row in rows]
        for row in rows:
            self.blob.extend(struct.pack("<" + fmt, *row))
        self.views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(self.blob) - offset})
        accessor = {"bufferView": len(self.views) - 1, "componentType": component_type, "count": len(rows),
                    "type": kind}
        if minmax:
            columns = list(zip(*[row if isinstance(row, tuple) else (row,) for row in rows]))
            accessor["min"] = [min(c) for c in columns]
            accessor["max"] = [max(c) for c in columns]
        self.accessors.append(accessor)
        return len(self.accessors) - 1


def write_figure(path, name, size, joint_names, clips, boxes=None, rig=HUMAN):
    """A skinned figure of @p rig (the human by default) of @p boxes (the rig's when none) @p size times its
    size, its joints named by @p joint_names, with the clips of @p clips (names of the rig's clips). Every
    channel of a clip has the same keys; the keys of a looping clip end as they start."""
    names = rig.names
    model = model_positions(size, rig.joints)
    positions, normals, joints, weights, indices = [], [], [], [], []
    for joint, low, high in boxes or rig.boxes:
        origin = model[names.index(joint)]
        box_positions, box_normals, box_indices = box(add(origin, scale(low, size)), add(origin, scale(high, size)))
        base = len(positions)
        positions += box_positions
        normals += box_normals
        joints += [(names.index(joint), 0, 0, 0)] * len(box_positions)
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
        seconds, keys, _ = rig.clips[clip]
        times = [seconds * k / keys for k in range(keys + 1)]
        poses = [rig.pose(clip, k / keys) for k in range(keys + 1)]
        time_accessor = gltf.accessor("f", times, 5126, "SCALAR", minmax=True)
        samplers, channels = [], []
        for joint in sorted({j for rotations, _ in poses for j in rotations}, key=names.index):
            output = gltf.accessor("4f", [rotations.get(joint, (0.0, 0.0, 0.0, 1.0)) for rotations, _ in poses],
                                   5126, "VEC4")
            samplers.append({"input": time_accessor, "output": output, "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers) - 1, "target": {"node": names.index(joint), "path": "rotation"}})
        output = gltf.accessor("3f", [scale(hips, size) for _, hips in poses], 5126, "VEC3")
        samplers.append({"input": time_accessor, "output": output, "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": 0, "path": "translation"}})
        animations.append({"name": clip, "samplers": samplers, "channels": channels})

    nodes = []
    for index, (joint, _, offset) in enumerate(rig.joints):
        node = {"name": joint_names[joint], "translation": list(scale(offset, size))}
        children = [child for child, (_, parent, _) in enumerate(rig.joints) if parent == joint]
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
        "skins": [{"name": name, "joints": list(range(len(names))), "inverseBindMatrices": inverse_bind}],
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


def reaction_layer(clips=CLIP, joint="spine", steady="hold"):
    """Additive over the upper body from @p joint: the "hit" trigger plays the flinch from any state; the
    single pose of "steady" adds nothing. @p clips is the model whose clips it plays."""
    return {
        "name": "reaction", "blend": "Additive", "mask": [{"joint": joint, "weight": 1}], "entry": "steady",
        "states": [
            {"name": "steady", "clip": f"{clips}{steady}", "loop": False},
            {"name": "flinch", "clip": f"{clips}hit", "loop": False}],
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
        # The clips walk forward; the graph keeps the hips in place and the game moves the character.
        "rootMotion": "hips",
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
        # The clips walk forward; the graph keeps the hips in place and the game moves the character.
        "rootMotion": "hips",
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


def write_npc_graph(path):
    """The friendly NPC's animation graph: it stands unarmed and gestures while "talk"; the mannequin's clips
    play retargeted on the player's figure."""
    write_json(path, {
        "format": "illusion.animgraph",
        "version": 1,
        "parameters": [{"name": "talk", "type": "Bool"}],
        # The clips walk forward; the graph keeps the hips in place and the game moves the character.
        "rootMotion": "hips",
        "layers": [{
            "name": "base", "entry": "rest",
            "states": [{"name": "rest", "clip": f"{CLIP}rest"}, {"name": "talk", "clip": f"{CLIP}talk"}],
            "transitions": [
                {"from": "rest", "to": "talk", "duration": 0.3, "conditions": bool_condition("talk", True)},
                {"from": "talk", "to": "rest", "duration": 0.4, "conditions": bool_condition("talk", False)}]}],
    })


MECH_CLIP = f"{MECH_MODEL}#animation/"
MECH_WALK_SPEED = 2.0  # m/s at which the graph plays only the walk


def write_mech_graph(path):
    """The mech's animation graph. Base layer: idle and walk blended by "speed" (its NavAgent writes it); the
    telegraph of a volley braces and raises the cannons while "charge", the volley recoils while "firing"; the
    "stagger" trigger reels it from any state; "dead" collapses it. Then a reaction layer over the torso."""
    def charged(charge, firing):
        return bool_condition("charge", charge) + bool_condition("firing", firing)

    write_json(path, {
        "format": "illusion.animgraph",
        "version": 1,
        "parameters": [{"name": "speed", "type": "Float"}, {"name": "charge", "type": "Bool"},
                       {"name": "firing", "type": "Bool"}, {"name": "stagger", "type": "Trigger"},
                       {"name": "dead", "type": "Bool"}, {"name": "hit", "type": "Trigger"}],
        "layers": [{
            "name": "base", "entry": "locomotion",
            "states": [
                {"name": "locomotion", "blend1d": {"parameter": "speed", "points": [
                    {"value": 0, "clip": f"{MECH_CLIP}idle"}, {"value": MECH_WALK_SPEED, "clip": f"{MECH_CLIP}walk"}]}},
                {"name": "charge", "clip": f"{MECH_CLIP}charge", "loop": False},
                {"name": "fire", "clip": f"{MECH_CLIP}fire"},
                {"name": "stagger", "clip": f"{MECH_CLIP}stagger", "loop": False},
                {"name": "collapse", "clip": f"{MECH_CLIP}collapse", "loop": False}],
            "transitions": [
                {"from": "*", "to": "collapse", "duration": 0.15, "conditions": bool_condition("dead", True)},
                {"from": "*", "to": "stagger", "duration": 0.08, "conditions": [{"parameter": "stagger"}]},
                {"from": "stagger", "to": "locomotion", "duration": 0.2, "exitTime": 0.95},
                {"from": "locomotion", "to": "charge", "duration": 0.15, "conditions": bool_condition("charge", True)},
                {"from": "charge", "to": "fire", "duration": 0.05, "conditions": bool_condition("firing", True)},
                {"from": "charge", "to": "locomotion", "duration": 0.2, "conditions": charged(False, False)},
                {"from": "fire", "to": "locomotion", "duration": 0.25, "conditions": bool_condition("firing", False)}]},
            reaction_layer(MECH_CLIP, "torso", "rest")],
    })


CREATURE_CLIP = f"{CREATURE_MODEL}#animation/"
CREATURE_RUN_SPEED = 7.0  # m/s at which the graph plays only the gallop


def write_creature_graph(path):
    """The creature's animation graph. Base layer: idle and gallop blended by "speed"; the "lunge" trigger
    crouches and leaps from any state, back to running when it ends. Then a reaction layer over the chest."""
    write_json(path, {
        "format": "illusion.animgraph",
        "version": 1,
        "parameters": [{"name": "speed", "type": "Float"}, {"name": "lunge", "type": "Trigger"},
                       {"name": "hit", "type": "Trigger"}],
        "layers": [{
            "name": "base", "entry": "locomotion",
            "states": [
                {"name": "locomotion", "blend1d": {"parameter": "speed", "points": [
                    {"value": 0, "clip": f"{CREATURE_CLIP}idle"},
                    {"value": CREATURE_RUN_SPEED, "clip": f"{CREATURE_CLIP}run"}]}},
                {"name": "lunge", "clip": f"{CREATURE_CLIP}lunge", "loop": False}],
            "transitions": [
                {"from": "*", "to": "lunge", "duration": 0.05, "conditions": [{"parameter": "lunge"}]},
                {"from": "lunge", "to": "locomotion", "duration": 0.15, "exitTime": 0.95}]},
            reaction_layer(CREATURE_CLIP, "chest", "rest")],
    })


ALONG_Z = [0.7071068, 0.0, 0.0, 0.7071068]  # turns the capsule's axis from +y to +z
# The creature's ragdoll (joint, radius, half height, centre in the joint's space, rotation of the capsule or
# None, cone limit or None).
CREATURE_RAGDOLL_PARTS = [
    ("body", 0.17, 0.14, (0.0, 0.0, 0.0), ALONG_Z, None),
    ("chest", 0.19, 0.08, (0.0, 0.0, 0.0), ALONG_Z, 0.5),
    ("head", 0.11, 0.08, (0.0, 0.03, 0.12), ALONG_Z, 0.6),
] + [part for side in "lr" for leg in ("front", "hind") for part in (
    (f"{leg}_upper_{side}", 0.05, 0.1, (0.0, -0.15, 0.0), None, 0.9),
    (f"{leg}_lower_{side}", 0.04, 0.1, (0.0, -0.15, 0.0), None, 0.9))]


def write_ragdoll(path, parts=None):
    """The `.ragdoll` profile of @p parts (RAGDOLL_PARTS, shared by the player and the soldier, when none)."""
    if parts is None:
        parts = [(joint, radius, half, offset, ACROSS if across else None, swing)
                 for joint, radius, half, offset, across, swing in RAGDOLL_PARTS]
    written = []
    for joint, radius, half_height, offset, rotation, swing in parts:
        part = {"joint": joint, "radius": radius, "halfHeight": half_height, "offset": list(offset)}
        if rotation:
            part["rotation"] = rotation
        if swing is not None:
            part["swingLimit"] = swing
            part["twistMin"] = -0.3
            part["twistMax"] = 0.3
        written.append(part)
    write_json(path, {"format": "illusion.ragdoll", "version": 1, "parts": written})


def investigate():
    """Run to the last known position, look around, forget it."""
    return {"name": "investigate", "guard": {
        "key": "lastKnown", "compare": "IsSet", "abort": "LowerPriority",
        "child": {"sequence": [
            dict(moves("lastKnown", 1.5), name="chase"),
            {"name": "look around", "wait": {"seconds": 2.0, "deviation": 0.5}},
            {"setValue": {"key": "lastKnown", "value": None}}]}}}


def write_mech_tree(path):
    """The mech's behaviour tree. The module sets "staggered" while it reels, "engaged" while it fights and
    "inRange" once it is close enough to fire (enemies.json), and serves the action "volley" (the telegraph,
    the shots, the recovery). Its AiPerception sets "target" and "lastKnown".
    - reel (while staggered): stand still;
    - fight (while engaged): advance on the target until in range, then stand and fire volleys;
    - investigate a last known position;
    - hold its post."""
    write_json(path, {
        "format": "illusion.behavior",
        "version": 1,
        "blackboard": [
            {"name": "target", "type": "Entity"}, {"name": "lastKnown", "type": "Vector3"},
            {"name": "engaged", "type": "Bool"}, {"name": "inRange", "type": "Bool"},
            {"name": "staggered", "type": "Bool"}, {"name": "post", "type": "Vector3"}],
        "root": {"name": "mech", "selector": [
            {"name": "reel", "guard": {
                "key": "staggered", "compare": "Equal", "value": True, "abort": "LowerPriority",
                "child": {"sequence": [{"stop": {}}, {"wait": {"seconds": 30.0}}]}}},
            {"name": "fight", "guard": {
                "key": "engaged", "compare": "Equal", "value": True, "abort": "LowerPriority",
                "child": {"selector": [
                    {"name": "advance", "guard": {
                        "key": "inRange", "compare": "Equal", "value": False, "abort": "Self",
                        "child": moves("target", 1.0)}},
                    {"name": "fire", "sequence": [{"stop": {}}, {"action": "volley"}]}]}}},
            investigate(),
            {"name": "hold post", "sequence": [moves("post", 1.0), {"wait": {"seconds": 2.0}}]}]},
    })


def write_creature_tree(path):
    """The creature's behaviour tree. The module sets "engaged" while it hunts and "inReach" once it is close
    enough to lunge (enemies.json), and serves the actions "findFlank" (a point beside the target into "flank",
    on alternating sides) and "lunge" (the crouch, the leap and the bite, the recovery). Its AiPerception sets
    "target" and "lastKnown".
    - hunt (while engaged): circle to the target's flank, close in, lunge; again;
    - investigate a last known position;
    - prowl around "home"."""
    write_json(path, {
        "format": "illusion.behavior",
        "version": 1,
        "blackboard": [
            {"name": "target", "type": "Entity"}, {"name": "lastKnown", "type": "Vector3"},
            {"name": "engaged", "type": "Bool"}, {"name": "inReach", "type": "Bool"},
            {"name": "flank", "type": "Vector3"}, {"name": "home", "type": "Vector3"}],
        "root": {"name": "creature", "selector": [
            {"name": "hunt", "guard": {
                "key": "engaged", "compare": "Equal", "value": True, "abort": "LowerPriority",
                "child": {"sequence": [
                    {"name": "flank", "selector": [
                        {"sequence": [{"action": "findFlank"}, dict(moves("flank", 1.0), name="circle")]},
                        {"stop": {}}]},
                    {"name": "attack", "selector": [
                        {"name": "close in", "guard": {
                            "key": "inReach", "compare": "Equal", "value": False, "abort": "Self",
                            "child": moves("target", 0.5)}},
                        {"action": "lunge"}]}]}}},
            investigate(),
            {"name": "prowl", "sequence": [
                {"wander": {"key": "home", "radius": 5.0}}, {"wait": {"seconds": 1.5, "deviation": 0.5}}]}]},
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
    write_npc_graph(ROOT / "animations" / "npc.animgraph")
    write_figure(ROOT / "models" / "mech.gltf", "mech", 1.0, {name: name for name in MECH.names}, list(MECH_CLIPS),
                 rig=MECH)
    write_mech_graph(ROOT / "animations" / "mech.animgraph")
    write_mech_tree(ROOT / "ai" / "mech.behavior")
    write_figure(ROOT / "models" / "creature.gltf", "creature", 1.0, {name: name for name in CREATURE.names},
                 list(CREATURE_CLIPS), rig=CREATURE)
    write_creature_graph(ROOT / "animations" / "creature.animgraph")
    write_ragdoll(ROOT / "animations" / "creature.ragdoll", CREATURE_RAGDOLL_PARTS)
    write_creature_tree(ROOT / "ai" / "creature.behavior")
    make_effects.write_effects(ROOT)


if __name__ == "__main__":
    main()
