"""Writes build.jsonl: the editor commands that build the shooter's test range, assets:/scenes/range.scene
(ADR 0069).

A greybox firing range of built-in meshes: a floor, side walls, cover crates and three targets (tagged
"target") down range, and the player with its over-the-shoulder cameras and two weapons. The player is the
"Player" (CharacterController and CharacterMovement; the module writes its input; Footsteps that soldiers hear
and an AiStimulus they see), its "Body" (the skinned placeholder of make_assets.py with the Animator, the Aim,
the Ragdoll it dies into and the weapons on the right hand), the "Shoulder Camera" and the "Aim Camera"
(virtual cameras on spring arms that follow the Player) and the "Camera" (the real Camera that the CameraBrain
moves). At the far end a "Soldier" (tagged "soldier", as its entry in assets/data/enemies.json is named)
patrols on the baked navmesh with its behaviour tree, perception and ragdoll; the "Cover Point" entities
(tagged "cover", their +z axis towards the crate they hide behind) are where soldiers take cover. Characters
are on the physics layer "Characters" and ragdolls on "Ragdolls", which do not collide, so a ragdoll falls
free of its own character's capsule. Replay the file against a headless editor on this project (see the
README) to build the scene:

    python samples/shooter/tools/make_scene.py
"""

import json
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from make_assets import (CROUCH_SPEED, PLAYER_GRAPH, PLAYER_MODEL, RAGDOLL, RUN_SPEED, SOLDIER_GRAPH,  # noqa: E402
                         SOLDIER_MODEL, SOLDIER_TREE, WALK_SPEED)

PROJECT = Path(__file__).resolve().parent.parent
RANGE_SCENE = "assets:/scenes/range.scene"
RANGE_LENGTH = 40.0  # metres down range (-z) from the firing line
RANGE_WIDTH = 24.0
# Name, centre on the floor (x, z) and half size (width, height, depth) of each target; the autoplay track
# (assets/data/autoplay/range.json) fires at the first from the start and at the second after strafing right.
TARGETS = [
    ("Target Near", (0.0, -12.0), (1.0, 1.0, 0.15)),
    ("Target Right", (6.0, -16.0), (1.0, 1.0, 0.15)),
    ("Target Far", (-5.0, -28.0), (1.2, 1.2, 0.15)),
]
COVER = [((-3.0, -6.0), (1.0, 0.6, 0.5)), ((3.5, -8.0), (0.6, 0.6, 0.6)), ((-1.0, -20.0), (2.0, 0.6, 0.4)),
         ((6.0, -26.0), (1.0, 0.6, 0.4))]
# Where soldiers take cover (x, z), behind the crates down range; each faces +z, towards its crate and the
# firing line, and sees the firing line past the targets.
COVER_POINTS = [(-2.4, -21.2), (6.0, -27.2)]
# The soldier: where it starts (facing +x) and the two points it patrols between, behind the far target.
SOLDIER_START = (-5.0, -32.0)
PATROL = [(-6.0, -32.0), (6.0, -32.0)]
SOLDIER_WALK_SPEED = 1.8  # its patrol speed; the module sets the speeds of assets/data/enemies.json
RANGE_NAVMESH = "assets:/navigation/range.navmesh"
CHARACTER_LAYER = 1
RAGDOLL_LAYER = 2
LAYERS = 16
SHOULDER = {"shoulderOffset": [0.45, 1.55, 0.0], "armLength": 2.6, "pitch": -0.1}
AIM_SHOULDER = {"shoulderOffset": [0.55, 1.6, 0.0], "armLength": 1.1, "pitch": -0.1}
# The weapons on the right hand: names as in assets/data/weapons.json (the module finds them by name), offset
# along the hand's -y, which points forward while the arms hold the weapon.
WEAPONS = [
    ("rifle", {"translation": [0.0, -0.3, 0.03], "scale": [0.06, 0.75, 0.12]}),
    ("pistol", {"translation": [0.0, -0.1, 0.03], "scale": [0.04, 0.22, 0.12]}),
]

commands = []


def call(method, params, capture=None):
    command = {"call": method, "params": params}
    if capture:
        command["capture"] = capture
    commands.append(command)


def yaw_quaternion(angle):
    return [0.0, round(math.sin(angle / 2.0), 7), 0.0, round(math.cos(angle / 2.0), 7)]


def material(name, values):
    path = f"assets:/materials/{name.lower().replace(' ', '_')}.material"
    call("material.create", {"path": path, "value": {"material": dict(values, name=name)}, "overwrite": True})
    return path


def entity(name, components, parent=None, capture=None):
    params = {"name": name, "components": components}
    if parent:
        params["parent"] = parent
    call("entity.create", params, {capture: "/entity/id"} if capture else None)


def block(name, centre, half, mat, tags=None):
    """A static box of the greybox standing on the floor: @p centre is (x, z), @p half its half size."""
    components = {"illusion.Transform": {"position": [centre[0], half[1], centre[1]],
                                         "scale": [2.0 * h for h in half]},
                  "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": mat},
                  "illusion.RigidBody": {"motionType": "Static"},
                  "illusion.Collider": {"shape": "Box"}}
    if tags:
        components["illusion.Tags"] = {"values": (tags + ["", "", "", ""])[:4]}
    entity(name, components)


def collision_matrix():
    """Every layer collides with every layer but characters with ragdolls."""
    every = (1 << LAYERS) - 1
    matrix = [every] * LAYERS
    matrix[CHARACTER_LAYER] &= ~(1 << RAGDOLL_LAYER)
    matrix[RAGDOLL_LAYER] &= ~(1 << CHARACTER_LAYER)
    return matrix


def build():
    call("scene.new", {"discardChanges": True})
    call("project.settings_set", {"type": "illusion.PhysicsSettings",
                                  "value": {"layerNames": ["Default", "Characters", "Ragdolls"] + [""] * (LAYERS - 3),
                                            "collisionMatrix": collision_matrix()}})
    m = {
        "floor": material("Range Floor", {"baseColorFactor": [0.42, 0.43, 0.45, 1.0], "metallicFactor": 0.0,
                                          "roughnessFactor": 0.9}),
        "wall": material("Range Wall", {"baseColorFactor": [0.62, 0.6, 0.56, 1.0], "metallicFactor": 0.0,
                                        "roughnessFactor": 0.85}),
        "cover": material("Cover", {"baseColorFactor": [0.55, 0.42, 0.25, 1.0], "metallicFactor": 0.0,
                                    "roughnessFactor": 0.8}),
        "target": material("Target", {"baseColorFactor": [0.85, 0.2, 0.12, 1.0], "metallicFactor": 0.0,
                                      "roughnessFactor": 0.6}),
        "player": material("Player", {"baseColorFactor": [0.25, 0.35, 0.5, 1.0], "metallicFactor": 0.0,
                                      "roughnessFactor": 0.7}),
        "weapon": material("Weapon", {"baseColorFactor": [0.08, 0.08, 0.09, 1.0], "metallicFactor": 0.8,
                                      "roughnessFactor": 0.35}),
        "soldier": material("Soldier", {"baseColorFactor": [0.32, 0.36, 0.22, 1.0], "metallicFactor": 0.0,
                                        "roughnessFactor": 0.8}),
    }

    # --- The range ---------------------------------------------------------------------------------------------
    entity("Sky", {"illusion.SkyAtmosphere": {"timeOfDay": 15.0, "sunAzimuth": 0.6, "sunTilt": 0.7,
                                              "sunIntensity": 4.0}})
    entity("Floor", {"illusion.Transform": {"position": [0.0, -0.5, -RANGE_LENGTH / 2.0 + 6.0],
                                            "scale": [RANGE_WIDTH, 1.0, RANGE_LENGTH + 12.0]},
                     "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["floor"]},
                     "illusion.RigidBody": {"motionType": "Static"},
                     "illusion.Collider": {"shape": "Box"}})
    for side, x in (("Left", -RANGE_WIDTH / 2.0), ("Right", RANGE_WIDTH / 2.0)):
        block(f"Wall {side}", (x, -RANGE_LENGTH / 2.0 + 6.0), (0.25, 2.0, RANGE_LENGTH / 2.0 + 6.0), m["wall"])
    block("Back Wall", (0.0, -RANGE_LENGTH), (RANGE_WIDTH / 2.0, 3.0, 0.25), m["wall"])
    for index, (centre, half) in enumerate(COVER):
        block(f"Cover {index}", centre, half, m["cover"])
    for name, centre, half in TARGETS:
        block(name, centre, half, m["target"], ["target"])

    # --- The player --------------------------------------------------------------------------------------------
    entity("Player", {"illusion.Transform": {},
                      "illusion.CharacterController": {"radius": 0.35, "height": 1.8, "stepHeight": 0.35,
                                                       "mass": 80, "gravityFactor": 2.0, "layer": CHARACTER_LAYER},
                      "illusion.CharacterMovement": {"walkSpeed": WALK_SPEED, "runSpeed": RUN_SPEED,
                                                     "crouchSpeed": CROUCH_SPEED, "acceleration": 30.0,
                                                     "airControl": 0.3, "jumpSpeed": 0.0, "bobAmplitude": 0.0},
                      "illusion.Footsteps": {"stride": 0.8, "walkNoise": 7.0, "runNoise": 15.0, "runSpeed": 4.5},
                      "illusion.AiStimulus": {"team": 0, "offset": [0.0, 1.2, 0.0]}},
           capture="player")
    # The placeholder faces +z; the Body turns it to the Player's forward, -z.
    entity("Body", {"illusion.Transform": {"rotation": yaw_quaternion(math.pi)},
                    "illusion.LocalTransform": {"rotation": yaw_quaternion(math.pi)},
                    "illusion.MeshRenderer": {"mesh": f"{PLAYER_MODEL}#mesh/0", "material": m["player"]},
                    "illusion.Animator": {"skeleton": f"{PLAYER_MODEL}#skin/0", "graph": PLAYER_GRAPH},
                    "illusion.Aim": {"joint": "hand_r", "forward": [0.0, -1.0, 0.0], "spine": "chest",
                                     "chainLength": 2, "weights": [0.4, 0.6, 0.0, 0.0], "maxYaw": 0.8,
                                     "maxPitch": 1.0, "weight": 0.0, "speed": 8.0},
                    "illusion.Ragdoll": ragdoll()},
           parent="/Player")
    for name, offset in WEAPONS:
        entity(name, {"illusion.Transform": {}, "illusion.LocalTransform": {},
                      "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["weapon"]},
                      "illusion.BoneAttachment": dict(offset, joint="hand_r")},
               parent="/Player/Body")

    build_soldiers(m)

    # --- The cameras -------------------------------------------------------------------------------------------
    entity("Shoulder Camera", {"illusion.Transform": {"position": [0.45, 1.8, 2.6]},
                               "illusion.VirtualCamera": {"priority": 10, "follow": "${player}", "fovY": 1.05,
                                                          "nearPlane": 0.05},
                               "illusion.CameraSpringArm": dict(SHOULDER, sideDamping=0.2, collisionRadius=0.2,
                                                                minPitch=-1.0, maxPitch=0.9)})
    entity("Aim Camera", {"illusion.Transform": {"position": [0.55, 1.7, 1.1]},
                          "illusion.VirtualCamera": {"priority": 0, "follow": "${player}", "fovY": 0.8,
                                                     "nearPlane": 0.05},
                          "illusion.CameraSpringArm": dict(AIM_SHOULDER, sideDamping=0.2, collisionRadius=0.15,
                                                           minPitch=-1.0, maxPitch=0.9)})
    entity("Camera", {"illusion.Transform": {"position": [0.45, 1.8, 2.6]},
                      "illusion.Camera": {"fovY": 1.05, "nearPlane": 0.05, "exposure": 1.0},
                      "illusion.CameraBrain": {"defaultBlend": {"style": "EaseInOut", "duration": 0.15}},
                      "illusion.AudioListener": {}})
    call("scene.save_as", {"path": RANGE_SCENE, "overwrite": True})


def ragdoll():
    return {"profile": RAGDOLL, "active": False, "blendSeconds": 0.2, "mass": 80.0, "layer": RAGDOLL_LAYER}


def build_soldiers(m):
    """The cover points, the navmesh of the range (baked into RANGE_NAVMESH) and the soldier with its rifle."""
    for index, (x, z) in enumerate(COVER_POINTS):
        entity(f"Cover Point {index}", {"illusion.Transform": {"position": [x, 0.0, z]},
                                        "illusion.Tags": {"values": ["cover", "", "", ""]}})
    entity("Range Navigation", {"illusion.Transform": {"position": [0.0, 1.0, -RANGE_LENGTH / 2.0 + 6.0]},
                                "illusion.NavMeshSurface": {"size": [RANGE_WIDTH - 0.5, 6.0, RANGE_LENGTH + 12.0],
                                                            "agentRadius": 0.4, "agentHeight": 1.8,
                                                            "build": {"cellSize": 0.25}}})
    call("nav.bake", {"surface": "/Range Navigation", "path": RANGE_NAVMESH})
    patrol = [{"key": key, "vector": [x, 0.0, z]} for key, (x, z) in zip(("patrolA", "patrolB"), PATROL)]
    entity("Soldier", {"illusion.Transform": {"position": [SOLDIER_START[0], 0.0, SOLDIER_START[1]],
                                              "rotation": yaw_quaternion(math.pi / 2.0)},
                       "illusion.MeshRenderer": {"mesh": f"{SOLDIER_MODEL}#mesh/0", "material": m["soldier"]},
                       "illusion.Animator": {"skeleton": f"{SOLDIER_MODEL}#skin/0", "graph": SOLDIER_GRAPH},
                       "illusion.CharacterController": {"radius": 0.35, "height": 1.8, "stepHeight": 0.35, "mass": 80,
                                                        "layer": CHARACTER_LAYER},
                       "illusion.NavAgent": {"radius": 0.4, "height": 1.8, "maxSpeed": SOLDIER_WALK_SPEED,
                                             "maxAcceleration": 12.0, "turnSpeed": 6.0, "stoppingDistance": 0.2,
                                             "speedParameter": "speed"},
                       "illusion.AiPerception": {"sightRadius": 22.0, "eyeHeight": 1.6, "hearing": 1.0,
                                                 "memorySeconds": 6.0, "detectTeams": 1, "targetKey": "target",
                                                 "positionKey": "lastKnown"},
                       "illusion.BehaviorAgent": {"tree": SOLDIER_TREE, "blackboard": patrol},
                       "illusion.Ragdoll": ragdoll(),
                       "illusion.Tags": {"values": ["soldier", "", "", ""]}})
    entity("Soldier Rifle", {"illusion.Transform": {}, "illusion.LocalTransform": {},
                             "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["weapon"]},
                             "illusion.BoneAttachment": dict(WEAPONS[0][1], joint="hand_r")},
           parent="/Soldier")


def main():
    build()
    header = {"comment": "Builds assets:/scenes/range.scene, the test range of the shooter, through editor commands. "
                         "Generated by tools/make_scene.py: edit that and run it again instead of editing this file."}
    lines = [json.dumps(header)] + [json.dumps(command, separators=(", ", ": ")) for command in commands]
    with open(PROJECT / "build.jsonl", "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")
    print(f"{len(commands)} commands")


if __name__ == "__main__":
    main()
