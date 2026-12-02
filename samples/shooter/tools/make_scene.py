"""Writes build.jsonl: the editor commands that build the shooter's scenes (ADR 0069): the test range,
assets:/scenes/range.scene, the player that the missions spawn, assets:/prefabs/player.scene, the first mission,
the outpost at sunset, assets:/scenes/outpost.scene, and the second, the facility at night,
assets:/scenes/facility.scene.

A greybox firing range of built-in meshes: a floor, side walls, cover crates and three targets (tagged
"target") down range, and the player with its over-the-shoulder cameras and two weapons. The player is the
"Player" (CharacterController and CharacterMovement; the module writes its input; Footsteps that soldiers hear
and an AiStimulus they see), its "Body" (the skinned placeholder of make_assets.py with the Animator, the Aim,
the Ragdoll it dies into and the weapons on the right hand), the "Shoulder Camera" and the "Aim Camera"
(virtual cameras on spring arms that follow the Player) and the "Camera" (the real Camera that the CameraBrain
moves). At the far end a "Soldier" (tagged "soldier", as its entry in assets/data/enemies.json is named)
patrols on the baked navmesh with its behaviour tree, perception and ragdoll; the "Cover Point" entities
(tagged "cover", their +z axis towards the crate they hide behind) are where soldiers take cover. Beside it the
"Mech" (tagged "mech") holds its post on a navmesh of its own (a wider agent), and the "Creature" (tagged
"creature") prowls on the left. Behind the firing line stands the "Guide", the friendly NPC of
assets/data/dialogue.json, with the "Dialogue" canvas: the "Talk Prompt" over its head and the "Subtitles".
Characters are on the physics layer "Characters" and ragdolls on "Ragdolls", which do not collide, so a ragdoll
falls free of its own character's capsule. Every character has HitVolumes, the query-only capsules on its joints
that report the body part a shot hits ("head", "torso", the mech's "weakpoint"): the enemies' on "Hitboxes", the
player's on "Player hitboxes" (its own shots skip them); weapons do not see the "Characters" capsules, and sight
is blocked by neither hit volume layer.

The outpost (the mission "outpost" of assets/data/missions.json) is a walled compound of built-in meshes at
sunset (the Sky's DayNightCycle runs slowly from late afternoon). The player starts on the road south of it
beside the Guide, who gives the mission; the "Gate Trigger" sensor in the "Outpost Gate" and the "Tower Trigger"
before the "Radio Tower" are the places the objectives send the player to, and three soldiers (tagged
"soldier" and "outpost", without cover points: they fight where they stand) hold the yard on a navmesh baked
into OUTPOST_NAVMESH. The soldiers carry illusion.Saved: checkpoints and saved games hold them. The
"Mission HUD" canvas shows the mission's title, the active objective, the "Objective Marker" (a UiAnchor the
module points at the objective, held at the screen edge) and the notices. The player is not in the scene: the
"Player Start" (an illusion.PlayerSpawn) makes it from PLAYER_PREFAB, assets:/prefabs/player.scene, the Player
(tagged "player") with its three cameras, all illusion.Persistent and illusion.Saved: when the outpost is done
they move into the facility, and a saved game brings them back from any scene.

The facility (the mission "facility", which follows the outpost) is a fenced compound at night: no Player of its
own, but a "Player Start" (a PlayerSpawn too) where the player who comes from the outpost stands, or where it is
made when the facility is played on its own, the "Entry Trigger" inside the
"Facility Gate", two guards (tagged "soldier" and "facility") in the yard, a low wall before the courtyard where
the mech (tagged "mech" and "guardian") holds its post on a navmesh of its own, and the "Extraction Trigger" on
the "Extraction Pad" behind it. Floodlights on posts follow the day and night (bright after dusk), one of them
failing, and a red beacon pulses over the hangar. Replay the file against a headless editor on this project
(see the README) to build the scenes:

    python samples/shooter/tools/make_scene.py
"""

import json
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from make_assets import (CREATURE_GRAPH, CREATURE_MODEL, CREATURE_RAGDOLL, CREATURE_TREE,  # noqa: E402
                         CROUCH_SPEED, MECH_GRAPH, MECH_MODEL, MECH_TREE, NPC_GRAPH, PLAYER_GRAPH, PLAYER_MODEL,
                         RAGDOLL, RUN_SPEED, SOLDIER_GRAPH, SOLDIER_MODEL, SOLDIER_TREE, WALK_SPEED)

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
# The mech (facing +z, towards the firing line) at its post near the back wall; it walks a navmesh of agent
# type 1, baked for its size into MECH_NAVMESH.
MECH_START = (4.0, -35.0)
MECH_AGENT_TYPE = 1
MECH_NAVMESH = "assets:/navigation/range_mech.navmesh"
# The creature (facing +z) prowls around where it starts, left of the soldier.
CREATURE_START = (-8.0, -30.0)
# The friendly NPC behind the firing line on the left, facing the player's start (+x).
GUIDE_START = (-4.0, 1.0)
OUTPOST_SCENE = "assets:/scenes/outpost.scene"
PLAYER_PREFAB = "assets:/prefabs/player.scene"
OUTPOST_NAVMESH = "assets:/navigation/outpost.navmesh"
# The outpost: the player starts on the road (x, z) south of the compound, facing it (-z), beside the Guide.
OUTPOST_START = (0.0, 22.0)
OUTPOST_GUIDE = (-2.0, 16.0)
OUTPOST_GROUND = ((0.0, -12.0), (32.0, 48.0))  # centre (x, z) and half size of the ground
# The compound's walls: the front at z = -8 with the gate between x = -2.5 and 2.5, the back at z = -44.
OUTPOST_FRONT = -8.0
OUTPOST_BACK = -44.0
OUTPOST_HALF_WIDTH = 16.0
GATE_HALF_WIDTH = 2.5
WALL_HEIGHT = 3.0
OUTPOST_BUILDINGS = [("Watchtower", (-11.0, -14.0), (1.5, 3.0, 1.5)), ("Barracks", (9.0, -30.0), (4.0, 1.75, 3.0)),
                     ("Store", (-10.0, -34.0), (3.0, 1.5, 2.5))]
OUTPOST_CRATES = [((-4.0, -16.0), (0.6, 0.6, 0.6)), ((5.0, -14.0), (1.0, 0.5, 0.5)), ((3.0, -25.0), (0.6, 0.6, 0.6)),
                  ((-6.0, -26.0), (1.0, 0.6, 0.5))]
RADIO_TOWER = (0.0, -38.0)
# The sensors of the mission's Reach objectives: centre (x, y, z) and half size.
GATE_TRIGGER = ((0.0, 1.0, -4.0), (GATE_HALF_WIDTH, 1.0, 1.5))  # just outside the gate
TOWER_TRIGGER = ((0.0, 1.0, -34.5), (3.0, 1.0, 2.0))
# The soldiers of the outpost: name, start (x, z), facing (yaw from +z) and the two points they patrol between.
OUTPOST_SOLDIERS = [
    ("Soldier Gate", (-6.0, -20.0), 0.0, [(-6.0, -20.0), (-3.0, -20.0)]),
    ("Soldier Yard", (6.0, -24.0), 0.0, [(6.0, -24.0), (6.0, -27.0)]),
    ("Soldier Tower", (-2.0, -32.0), 0.0, [(-4.0, -32.0), (3.0, -32.0)]),
]
# Sunset: late afternoon light low in the west, the clock running 24 hours in two hours of play.
SUNSET = {"timeOfDay": 17.6, "sunAzimuth": 0.9, "sunTilt": 0.5, "turbidity": 4.0, "sunIntensity": 4.0}
SUNSET_CYCLE = {"dayLength": 7200.0, "speed": 1.0}
FACILITY_SCENE = "assets:/scenes/facility.scene"
FACILITY_NAVMESH = "assets:/navigation/facility.navmesh"
FACILITY_MECH_NAVMESH = "assets:/navigation/facility_mech.navmesh"
# The facility: where the player from the outpost stands (x, z), facing the gate (-z).
FACILITY_START = (0.0, 26.0)
FACILITY_GROUND = ((0.0, -14.0), (34.0, 52.0))  # centre (x, z) and half size of the ground
# The fence: the front at z = 16 with the gate between x = -3 and 3, the back at z = -58.
FACILITY_FRONT = 16.0
FACILITY_BACK = -58.0
FACILITY_HALF_WIDTH = 22.0
FACILITY_GATE_HALF_WIDTH = 3.0
FENCE_HEIGHT = 3.5
# The low wall between the yard and the mech's courtyard, open between x = -5 and 5.
COURTYARD_WALL = -18.0
COURTYARD_GAP = 5.0
FACILITY_BUILDINGS = [("Laboratory", (-14.0, -2.0), (5.0, 3.0, 6.0)), ("Generator", (14.0, 0.0), (4.0, 2.0, 4.0)),
                      ("Hangar", (-15.0, -38.0), (5.0, 4.0, 8.0)), ("Control Room", (15.0, -40.0), (4.5, 2.5, 5.0))]
FACILITY_CRATES = [((-4.0, 6.0), (0.6, 0.6, 0.6)), ((5.0, -4.0), (1.0, 0.6, 0.5)), ((-3.0, -10.0), (0.6, 0.6, 0.6)),
                   ((-7.0, -30.0), (1.0, 0.8, 0.8)), ((8.0, -26.0), (0.8, 0.8, 0.8))]
ENTRY_TRIGGER = ((0.0, 1.0, 12.0), (FACILITY_GATE_HALF_WIDTH, 1.0, 1.5))  # just inside the gate
EXTRACTION_PAD = (0.0, -50.0)
EXTRACTION_TRIGGER = ((0.0, 1.0, -50.0), (4.0, 1.0, 4.0))
# The guards of the yard: name, start (x, z), facing (yaw from +z) and the two points they patrol between.
FACILITY_SOLDIERS = [
    ("Guard West", (-5.0, 0.0), 0.0, [(-7.0, 0.0), (-2.0, 0.0)]),
    ("Guard East", (6.0, -6.0), 0.0, [(6.0, -4.0), (6.0, -9.0)]),
]
# The mech at its post in the courtyard, facing the gap in the wall (+z).
FACILITY_MECH = (0.0, -38.0)
# Night: the clock at half past ten, running 24 hours in two hours of play.
NIGHT = {"timeOfDay": 22.5, "sunAzimuth": 0.9, "sunTilt": 0.5, "turbidity": 3.0, "sunIntensity": 4.0}
NIGHT_CYCLE = {"dayLength": 7200.0, "speed": 1.0}
# The floodlights on posts: name and (x, z); each follows the day and night, FAILING_LIGHT flickers out and on.
FLOODLIGHTS = [("Floodlight Gate West", (-5.0, 18.0)), ("Floodlight Gate East", (5.0, 18.0)),
               ("Floodlight Yard", (3.0, 3.0)), ("Floodlight Laboratory", (-8.0, -8.0)),
               ("Floodlight Courtyard West", (-9.0, -28.0)), ("Floodlight Courtyard East", (9.0, -32.0)),
               ("Floodlight Pad", (6.0, -50.0))]
FAILING_LIGHT = "Floodlight Laboratory"
FONT = "assets:/fonts/Roboto-Regular.ttf"
CHARACTER_LAYER = 1
RAGDOLL_LAYER = 2
HITBOX_LAYER = 3
PLAYER_HITBOX_LAYER = 4
TRIGGER_LAYER = 5  # the sensors of the missions, which navmeshes leave out (a sensor is no floor or wall)
# AiPerception::occluderMask: every layer but the hit volumes (a shot at the player's capsule meets them first).
SIGHT_MASK = 0xFFFFFFFF & ~(1 << HITBOX_LAYER) & ~(1 << PLAYER_HITBOX_LAYER)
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
                                  "value": {"layerNames": ["Default", "Characters", "Ragdolls", "Hitboxes",
                                                           "Player hitboxes", "Triggers"] + [""] * (LAYERS - 6),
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
        "mech": material("Mech", {"baseColorFactor": [0.36, 0.38, 0.4, 1.0], "metallicFactor": 0.7,
                                  "roughnessFactor": 0.45}),
        "creature": material("Creature", {"baseColorFactor": [0.35, 0.16, 0.12, 1.0], "metallicFactor": 0.0,
                                          "roughnessFactor": 0.65}),
        "guide": material("Guide", {"baseColorFactor": [0.18, 0.45, 0.42, 1.0], "metallicFactor": 0.0,
                                    "roughnessFactor": 0.7}),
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

    build_player(m)
    build_soldiers(m)
    build_mech_and_creature(m)
    build_guide(m)
    build_cameras()
    call("scene.save_as", {"path": RANGE_SCENE, "overwrite": True})
    build_player_prefab(m)
    build_outpost(m)
    build_facility(m)


def build_player(m, start=None, saved=False):
    """The Player with its Body and weapons; @p start is (x, z), the origin when None. A @p saved player is also
    Persistent (it moves into the scene of the next mission) and tagged "player" (the PlayerSpawns find it)."""
    transform = {"position": [start[0], 0.0, start[1]]} if start else {}
    components = {"illusion.Saved": {}, "illusion.Persistent": {},
                  "illusion.Tags": {"values": ["player", "", "", ""]}} if saved else {}
    components.update({"illusion.Transform": transform,
                      "illusion.CharacterController": {"radius": 0.35, "height": 1.8, "stepHeight": 0.35,
                                                       "mass": 80, "gravityFactor": 2.0, "layer": CHARACTER_LAYER},
                      "illusion.CharacterMovement": {"walkSpeed": WALK_SPEED, "runSpeed": RUN_SPEED,
                                                     "crouchSpeed": CROUCH_SPEED, "acceleration": 30.0,
                                                     "airControl": 0.3, "jumpSpeed": 0.0, "bobAmplitude": 0.0},
                      "illusion.Footsteps": {"stride": 0.8, "walkNoise": 7.0, "runNoise": 15.0, "runSpeed": 4.5},
                      "illusion.AiStimulus": {"team": 0, "offset": [0.0, 1.2, 0.0]}})
    entity("Player", components, capture="player")
    # The placeholder faces +z; the Body turns it to the Player's forward, -z.
    entity("Body", {"illusion.Transform": {"rotation": yaw_quaternion(math.pi)},
                    "illusion.LocalTransform": {"rotation": yaw_quaternion(math.pi)},
                    "illusion.MeshRenderer": {"mesh": f"{PLAYER_MODEL}#mesh/0", "material": m["player"]},
                    "illusion.Animator": {"skeleton": f"{PLAYER_MODEL}#skin/0", "graph": PLAYER_GRAPH},
                    "illusion.Aim": {"joint": "hand_r", "forward": [0.0, -1.0, 0.0], "spine": "chest",
                                     "chainLength": 2, "weights": [0.4, 0.6, 0.0, 0.0], "maxYaw": 0.8,
                                     "maxPitch": 1.0, "weight": 0.0, "speed": 8.0},
                    "illusion.Ragdoll": ragdoll(),
                    "illusion.HitVolumes": hit_volumes(PLAYER_HITBOX_LAYER)},
           parent="/Player", capture="body")
    for name, offset in WEAPONS:
        entity(name, {"illusion.Transform": {}, "illusion.LocalTransform": {},
                      "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["weapon"]},
                      "illusion.BoneAttachment": dict(offset, joint="hand_r")},
               parent="/Player/Body")


def build_cameras(start=(0.0, 0.0), persistent=False):
    """The over-the-shoulder cameras that follow the Player standing at @p start (x, z), and the real Camera;
    @p persistent ones move into the scene of the next mission with the Player, and saved games hold them."""
    def at(x, y, z):
        return [x + start[0], y, z + start[1]]

    kept = {"illusion.Persistent": {}, "illusion.Saved": {}} if persistent else {}
    entity("Shoulder Camera", dict(kept, **{
        "illusion.Transform": {"position": at(0.45, 1.8, 2.6)},
        "illusion.VirtualCamera": {"priority": 10, "follow": "${player}", "fovY": 1.05, "nearPlane": 0.05},
        "illusion.CameraSpringArm": dict(SHOULDER, sideDamping=0.2, collisionRadius=0.2, minPitch=-1.0,
                                         maxPitch=0.9)}))
    entity("Aim Camera", dict(kept, **{
        "illusion.Transform": {"position": at(0.55, 1.7, 1.1)},
        "illusion.VirtualCamera": {"priority": 0, "follow": "${player}", "fovY": 0.8, "nearPlane": 0.05},
        "illusion.CameraSpringArm": dict(AIM_SHOULDER, sideDamping=0.2, collisionRadius=0.15, minPitch=-1.0,
                                         maxPitch=0.9)}))
    entity("Camera", dict(kept, **{
        "illusion.Transform": {"position": at(0.45, 1.8, 2.6)},
        "illusion.Camera": {"fovY": 1.05, "nearPlane": 0.05, "exposure": 1.0},
        "illusion.CameraBrain": {"defaultBlend": {"style": "EaseInOut", "duration": 0.15}},
        "illusion.AudioListener": {}}))


def ragdoll():
    return {"profile": RAGDOLL, "active": False, "blendSeconds": 0.2, "mass": 80.0, "layer": RAGDOLL_LAYER}


def hit_volumes(layer, head="head", torso="hips", extra=None):
    """The capsules of the character's ragdoll profile (or its skeleton), its head and the rest its torso."""
    return {"parts": [{"joint": torso, "part": "torso"}, {"joint": head, "part": "head"}],
            "volumes": extra or [], "layer": layer}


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
    soldier(m, "Soldier", SOLDIER_START, math.pi / 2.0, PATROL, ["soldier"])


def soldier(m, name, start, yaw, patrol_points, tags, saved=False):
    """A soldier at @p start (x, z) turned by @p yaw, patrolling between @p patrol_points, with its rifle."""
    patrol = [{"key": key, "vector": [x, 0.0, z]} for key, (x, z) in zip(("patrolA", "patrolB"), patrol_points)]
    components = {"illusion.Saved": {}} if saved else {}
    components.update({"illusion.Transform": {"position": [start[0], 0.0, start[1]],
                                              "rotation": yaw_quaternion(yaw)},
                       "illusion.MeshRenderer": {"mesh": f"{SOLDIER_MODEL}#mesh/0", "material": m["soldier"]},
                       "illusion.Animator": {"skeleton": f"{SOLDIER_MODEL}#skin/0", "graph": SOLDIER_GRAPH},
                       "illusion.CharacterController": {"radius": 0.35, "height": 1.8, "stepHeight": 0.35, "mass": 80,
                                                        "layer": CHARACTER_LAYER},
                       "illusion.NavAgent": {"radius": 0.4, "height": 1.8, "maxSpeed": SOLDIER_WALK_SPEED,
                                             "maxAcceleration": 12.0, "turnSpeed": 6.0, "stoppingDistance": 0.2,
                                             "speedParameter": "speed"},
                       "illusion.AiPerception": {"sightRadius": 22.0, "eyeHeight": 1.6, "hearing": 1.0,
                                                 "occluderMask": SIGHT_MASK, "memorySeconds": 6.0, "detectTeams": 1,
                                                 "targetKey": "target", "positionKey": "lastKnown"},
                       "illusion.BehaviorAgent": {"tree": SOLDIER_TREE, "blackboard": patrol},
                       "illusion.Ragdoll": ragdoll(),
                       "illusion.HitVolumes": hit_volumes(HITBOX_LAYER),
                       "illusion.Tags": {"values": (tags + ["", "", "", ""])[:4]}})
    entity(name, components)
    entity(f"{name} Rifle", {"illusion.Transform": {}, "illusion.LocalTransform": {},
                             "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["weapon"]},
                             "illusion.BoneAttachment": dict(WEAPONS[0][1], joint="hand_r")},
           parent=f"/{name}")


def build_mech_and_creature(m):
    """The mech's navmesh (agent type 1, baked into MECH_NAVMESH), the mech and the creature."""
    entity("Mech Navigation", {"illusion.Transform": {"position": [0.0, 1.0, -RANGE_LENGTH / 2.0 + 6.0]},
                               "illusion.NavMeshSurface": {"size": [RANGE_WIDTH - 0.5, 6.0, RANGE_LENGTH + 12.0],
                                                           "agentType": MECH_AGENT_TYPE, "agentRadius": 1.0,
                                                           "agentHeight": 3.2, "agentMaxClimb": 0.4,
                                                           "build": {"cellSize": 0.25}}})
    call("nav.bake", {"surface": "/Mech Navigation", "path": MECH_NAVMESH})
    mech(m, "Mech", MECH_START, ["mech"])
    build_creature(m, [CREATURE_START[0], 0.0, CREATURE_START[1]])


def mech(m, name, start, tags, saved=False):
    """A mech at its post at @p start (x, z), facing +z, on the navmesh of agent type MECH_AGENT_TYPE."""
    post = [start[0], 0.0, start[1]]
    components = {"illusion.Saved": {}} if saved else {}
    components.update({
        "illusion.Transform": {"position": post},
        "illusion.MeshRenderer": {"mesh": f"{MECH_MODEL}#mesh/0", "material": m["mech"]},
        "illusion.Animator": {"skeleton": f"{MECH_MODEL}#skin/0", "graph": MECH_GRAPH},
        "illusion.CharacterController": {"radius": 0.9, "height": 3.1, "stepHeight": 0.4, "mass": 2000,
                                         "layer": CHARACTER_LAYER},
        "illusion.NavAgent": {"agentType": MECH_AGENT_TYPE, "radius": 1.0, "height": 3.1, "maxSpeed": 1.2,
                              "maxAcceleration": 4.0, "turnSpeed": 1.6, "stoppingDistance": 0.3,
                              "speedParameter": "speed"},
        "illusion.AiPerception": {"sightRadius": 30.0, "eyeHeight": 2.8, "hearing": 1.0, "occluderMask": SIGHT_MASK,
                                  "memorySeconds": 8.0, "detectTeams": 1, "targetKey": "target",
                                  "positionKey": "lastKnown"},
        "illusion.BehaviorAgent": {"tree": MECH_TREE, "blackboard": [{"key": "post", "vector": post}]},
        # Capsules made from the skeleton: the sensor is its head; the cooling vents across its back, which stand
        # out behind the torso, are its weak point.
        "illusion.HitVolumes": hit_volumes(HITBOX_LAYER, head="sensor", torso="pelvis", extra=[
            {"joint": "torso", "part": "weakpoint", "radius": 0.13, "halfHeight": 0.3, "offset": [0.0, 0.6, -0.62],
             "rotation": [0.0, 0.0, 0.7071068, 0.7071068]}]),
        "illusion.Tags": {"values": (tags + ["", "", "", ""])[:4]}})
    entity(name, components)


def build_creature(m, home):
    """The creature prowling around @p home (x, y, z)."""
    entity("Creature", {"illusion.Transform": {"position": home},
                        "illusion.MeshRenderer": {"mesh": f"{CREATURE_MODEL}#mesh/0", "material": m["creature"]},
                        "illusion.Animator": {"skeleton": f"{CREATURE_MODEL}#skin/0", "graph": CREATURE_GRAPH},
                        "illusion.CharacterController": {"radius": 0.4, "height": 1.0, "stepHeight": 0.3, "mass": 60,
                                                         "layer": CHARACTER_LAYER},
                        "illusion.NavAgent": {"radius": 0.4, "height": 1.0, "maxSpeed": 2.5, "maxAcceleration": 20.0,
                                              "turnSpeed": 10.0, "stoppingDistance": 0.2, "speedParameter": "speed"},
                        "illusion.AiPerception": {"sightRadius": 20.0, "eyeHeight": 0.8, "hearing": 1.2,
                                                  "occluderMask": SIGHT_MASK, "memorySeconds": 8.0,
                                                  "detectTeams": 1, "targetKey": "target",
                                                  "positionKey": "lastKnown"},
                        "illusion.BehaviorAgent": {"tree": CREATURE_TREE, "blackboard": [{"key": "home", "vector": home}]},
                        "illusion.Ragdoll": {"profile": CREATURE_RAGDOLL, "active": False, "blendSeconds": 0.15,
                                             "mass": 60.0, "layer": RAGDOLL_LAYER},
                        "illusion.HitVolumes": hit_volumes(HITBOX_LAYER, torso="body"),
                        "illusion.Tags": {"values": ["creature", "", "", ""]}})


def placement(anchor_min, anchor_max, offset_min, offset_max):
    return {"anchorMin": anchor_min, "anchorMax": anchor_max, "offsetMin": offset_min, "offsetMax": offset_max}


def text(key, size, colour, align="Center", wrap=False):
    """A UiText shown by string table key (assets/locales), outlined so that it reads over the range."""
    return {"key": key, "font": FONT, "size": size, "color": colour, "align": align, "verticalAlign": "Middle",
            "wrap": wrap, "outlineWidth": 2.0, "outlineColor": [0.01, 0.012, 0.015, 1.0]}


def glyph(name, parent):
    """The label of the Interact binding on the device used last: E, D-pad up."""
    entity(name, {"illusion.UiElement": {"size": [0, 40]},
                  "illusion.UiText": dict(text("", 30, [1.0, 0.8, 0.3, 1.0]), text="E"),
                  "illusion.UiGlyph": {"action": "Interact"}}, parent)


def build_guide(m, start=GUIDE_START, look_at=True):
    """The friendly NPC at @p start (x, z), facing +x, its talk prompt over its head and the subtitles of its lines
    (assets/data/dialogue.json); the module hides both elements until they are needed. Without @p look_at its
    LookAt has no target until the module points it at the player's Body."""
    look = {"joint": "head", "chainLength": 2, "targetJoint": "head", "targetOffset": [0.0, 0.05, 0.08],
            "forward": [0.0, 0.0, 1.0], "maxAngle": 1.2, "weight": 0.0, "speed": 4.0}
    if look_at:
        look["target"] = "${body}"
    entity("Guide", {"illusion.Transform": {"position": [start[0], 0.0, start[1]],
                                            "rotation": yaw_quaternion(math.pi / 2.0)},
                     "illusion.MeshRenderer": {"mesh": f"{PLAYER_MODEL}#mesh/0", "material": m["guide"]},
                     "illusion.Animator": {"skeleton": f"{PLAYER_MODEL}#skin/0", "graph": NPC_GRAPH},
                     "illusion.LookAt": look,
                     "illusion.CharacterController": {"radius": 0.35, "height": 1.8, "stepHeight": 0.35, "mass": 80,
                                                      "layer": CHARACTER_LAYER}},
           capture="guide")
    call("gameui.create", {"kind": "canvas", "name": "Dialogue"})
    call("component.set", {"entity": "/Dialogue", "type": "illusion.UiCanvas", "value": {"order": 5}})
    entity("Talk Prompt", {"illusion.UiElement": {"placement": placement([0, 0], [0, 0], [0, 0], [220, 48])},
                           "illusion.UiAnchor": {"target": "${guide}", "offset": [0.0, 2.1, 0.0],
                                                 "fadeStart": 7.0, "fadeEnd": 9.0},
                           "illusion.UiStack": {"axis": "Horizontal", "spacing": 10, "crossAlign": "Center"}},
           "/Dialogue")
    glyph("Talk Glyph", "/Dialogue/Talk Prompt")
    entity("Talk Label", {"illusion.UiElement": {"size": [0, 40]},
                          "illusion.UiText": text("shooter.prompt.talk", 30, [0.94, 0.96, 0.9, 1.0])},
           "/Dialogue/Talk Prompt")
    entity("Subtitles", {"illusion.UiElement": {"placement": placement([0.5, 1], [0.5, 1], [-660, -250], [660, -60])},
                         "illusion.UiImage": {"tint": [0.0, 0.0, 0.0, 0.55]},
                         "illusion.UiStack": {"spacing": 6, "padding": {"left": 30, "top": 18, "right": 30, "bottom": 18},
                                              "crossAlign": "Center"}},
           "/Dialogue")
    entity("Subtitle Speaker", {"illusion.UiElement": {"size": [1260, 40]},
                                "illusion.UiText": text("", 30, [1.0, 0.8, 0.45, 1.0])}, "/Dialogue/Subtitles")
    entity("Subtitle Line", {"illusion.UiElement": {"size": [1260, 84]},
                             "illusion.UiText": text("", 34, [0.96, 0.97, 0.94, 1.0], wrap=True)},
           "/Dialogue/Subtitles")
    entity("Subtitle Hint", {"illusion.UiElement": {"size": [0, 36]},
                             "illusion.UiStack": {"axis": "Horizontal", "spacing": 8, "crossAlign": "Center"}},
           "/Dialogue/Subtitles")
    glyph("Skip Glyph", "/Dialogue/Subtitles/Subtitle Hint")
    entity("Skip Label", {"illusion.UiElement": {"size": [0, 36]},
                          "illusion.UiText": text("shooter.dialogue.skip", 26, [0.8, 0.82, 0.78, 1.0])},
           "/Dialogue/Subtitles/Subtitle Hint")


def sensor(name, centre, half):
    """A static sensor box: the module sees the player enter and leave it through contact events."""
    entity(name, {"illusion.Transform": {"position": list(centre)},
                  "illusion.RigidBody": {"motionType": "Static", "sensor": True, "layer": TRIGGER_LAYER},
                  "illusion.Collider": {"shape": "Box", "halfExtents": list(half)}})


def build_outpost(m):
    """The first mission's scene: the compound at sunset, its soldiers, the player and the Guide, the mission HUD."""
    call("scene.new", {"discardChanges": True})
    m = dict(m)
    m["ground"] = material("Outpost Ground", {"baseColorFactor": [0.46, 0.38, 0.28, 1.0], "metallicFactor": 0.0,
                                              "roughnessFactor": 0.95})
    m["outpost"] = material("Outpost Wall", {"baseColorFactor": [0.58, 0.55, 0.5, 1.0], "metallicFactor": 0.0,
                                             "roughnessFactor": 0.9})
    m["mast"] = material("Radio Mast", {"baseColorFactor": [0.7, 0.18, 0.12, 1.0], "metallicFactor": 0.6,
                                        "roughnessFactor": 0.5})
    entity("Sky", {"illusion.SkyAtmosphere": SUNSET, "illusion.DayNightCycle": SUNSET_CYCLE})
    (gx, gz), (hx, hz) = OUTPOST_GROUND
    entity("Ground", {"illusion.Transform": {"position": [gx, -0.5, gz], "scale": [2.0 * hx, 1.0, 2.0 * hz]},
                      "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["ground"]},
                      "illusion.RigidBody": {"motionType": "Static"},
                      "illusion.Collider": {"shape": "Box"}})

    # The walls, the gate, the buildings and the radio tower.
    half_height = WALL_HEIGHT / 2.0
    side = (OUTPOST_HALF_WIDTH - GATE_HALF_WIDTH) / 2.0
    for name, x in (("Wall Front Left", -(GATE_HALF_WIDTH + side)), ("Wall Front Right", GATE_HALF_WIDTH + side)):
        block(name, (x, OUTPOST_FRONT), (side, half_height, 0.25), m["outpost"])
    depth = (OUTPOST_FRONT - OUTPOST_BACK) / 2.0
    for name, x in (("Wall West", -OUTPOST_HALF_WIDTH), ("Wall East", OUTPOST_HALF_WIDTH)):
        block(name, (x, OUTPOST_FRONT - depth), (0.25, half_height, depth), m["outpost"])
    block("Wall Back", (0.0, OUTPOST_BACK), (OUTPOST_HALF_WIDTH, half_height, 0.25), m["outpost"])
    for name, x in (("Gate Post Left", -GATE_HALF_WIDTH - 0.3), ("Gate Post Right", GATE_HALF_WIDTH + 0.3)):
        block(name, (x, OUTPOST_FRONT), (0.3, 2.0, 0.4), m["wall"])
    entity("Outpost Gate", {"illusion.Transform": {"position": [0.0, 0.0, OUTPOST_FRONT]}})
    for name, centre, half in OUTPOST_BUILDINGS:
        block(name, centre, half, m["outpost"])
    for index, (centre, half) in enumerate(OUTPOST_CRATES):
        block(f"Crate {index}", centre, half, m["cover"])
    block("Radio Tower", RADIO_TOWER, (0.4, 5.0, 0.4), m["mast"])
    sensor("Gate Trigger", *GATE_TRIGGER)
    sensor("Tower Trigger", *TOWER_TRIGGER)

    # The navmesh of the compound and the road, then the soldiers on it.
    entity("Outpost Navigation", {"illusion.Transform": {"position": [gx, 1.0, gz]},
                                  "illusion.NavMeshSurface": {"size": [2.0 * hx - 1.0, 6.0, 2.0 * hz - 1.0],
                                                              "agentRadius": 0.4, "agentHeight": 1.8,
                                                              "build": {"cellSize": 0.25},
                                                              "layerMask": 0xFFFFFFFF & ~(1 << TRIGGER_LAYER)}})
    call("nav.bake", {"surface": "/Outpost Navigation", "path": OUTPOST_NAVMESH})
    for name, start, yaw, patrol_points in OUTPOST_SOLDIERS:
        soldier(m, name, start, yaw, patrol_points, ["soldier", "outpost"], saved=True)

    player_start(OUTPOST_START)
    build_guide(m, OUTPOST_GUIDE, look_at=False)
    build_mission_hud()
    call("scene.save_as", {"path": OUTPOST_SCENE, "overwrite": True})


def player_start(start):
    """The "Player Start" at @p start (x, z): the PlayerSpawn that makes the player from PLAYER_PREFAB, or stands
    the one that came from the last mission there."""
    entity("Player Start", {"illusion.Transform": {"position": [start[0], 0.0, start[1]]},
                            "illusion.PlayerSpawn": {"prefab": PLAYER_PREFAB, "tag": "player"}})


def build_player_prefab(m):
    """PLAYER_PREFAB: the Player, its Body and weapons and its three cameras about the origin, all Persistent and
    Saved, which the mission scenes' PlayerSpawns place at their starts."""
    call("scene.new", {"discardChanges": True})
    build_player(m, saved=True)
    build_cameras(persistent=True)
    call("scene.save_as", {"path": PLAYER_PREFAB, "overwrite": True})


def lamp(name, x, z, light, animator, post_material):
    """A post of the greybox with a light on top: @p light is its PointLight, @p animator its LightAnimator."""
    block(f"{name} Post", (x, z), (0.12, 2.4, 0.12), post_material)
    entity(name, {"illusion.Transform": {"position": [x, 5.0, z]}, "illusion.PointLight": light,
                  "illusion.LightAnimator": animator})


def build_facility(m):
    """The second mission's scene: the fenced facility at night, its guards and the mech, the floodlights, the
    extraction pad, the "Player Start" of the player and the mission HUD."""
    call("scene.new", {"discardChanges": True})
    m = dict(m)
    m["concrete"] = material("Facility Ground", {"baseColorFactor": [0.3, 0.31, 0.33, 1.0], "metallicFactor": 0.0,
                                                 "roughnessFactor": 0.92})
    m["fence"] = material("Facility Wall", {"baseColorFactor": [0.42, 0.44, 0.46, 1.0], "metallicFactor": 0.1,
                                            "roughnessFactor": 0.8})
    m["pad"] = material("Extraction Pad", {"baseColorFactor": [0.85, 0.7, 0.12, 1.0], "metallicFactor": 0.0,
                                           "roughnessFactor": 0.6})
    entity("Sky", {"illusion.SkyAtmosphere": NIGHT, "illusion.DayNightCycle": NIGHT_CYCLE})
    (gx, gz), (hx, hz) = FACILITY_GROUND
    entity("Ground", {"illusion.Transform": {"position": [gx, -0.5, gz], "scale": [2.0 * hx, 1.0, 2.0 * hz]},
                      "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["concrete"]},
                      "illusion.RigidBody": {"motionType": "Static"},
                      "illusion.Collider": {"shape": "Box"}})
    player_start(FACILITY_START)

    # The fence with the gate, the wall before the courtyard, the buildings, the crates and the extraction pad.
    half_height = FENCE_HEIGHT / 2.0
    side = (FACILITY_HALF_WIDTH - FACILITY_GATE_HALF_WIDTH) / 2.0
    for name, x in (("Fence Front West", -(FACILITY_GATE_HALF_WIDTH + side)),
                    ("Fence Front East", FACILITY_GATE_HALF_WIDTH + side)):
        block(name, (x, FACILITY_FRONT), (side, half_height, 0.25), m["fence"])
    depth = (FACILITY_FRONT - FACILITY_BACK) / 2.0
    for name, x in (("Fence West", -FACILITY_HALF_WIDTH), ("Fence East", FACILITY_HALF_WIDTH)):
        block(name, (x, FACILITY_FRONT - depth), (0.25, half_height, depth), m["fence"])
    block("Fence Back", (0.0, FACILITY_BACK), (FACILITY_HALF_WIDTH, half_height, 0.25), m["fence"])
    entity("Facility Gate", {"illusion.Transform": {"position": [0.0, 0.0, FACILITY_FRONT]}})
    wall = (FACILITY_HALF_WIDTH - COURTYARD_GAP) / 2.0
    for name, x in (("Courtyard Wall West", -(COURTYARD_GAP + wall)), ("Courtyard Wall East", COURTYARD_GAP + wall)):
        block(name, (x, COURTYARD_WALL), (wall, 0.9, 0.3), m["wall"])
    for name, centre, half in FACILITY_BUILDINGS:
        block(name, centre, half, m["fence"])
    for index, (centre, half) in enumerate(FACILITY_CRATES):
        block(f"Facility Crate {index}", centre, half, m["cover"])
    px, pz = EXTRACTION_PAD
    entity("Extraction Pad", {"illusion.Transform": {"position": [px, 0.02, pz], "scale": [7.0, 0.04, 7.0]},
                              "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["pad"]}})
    sensor("Entry Trigger", *ENTRY_TRIGGER)
    sensor("Extraction Trigger", *EXTRACTION_TRIGGER)

    # Floodlights that brighten as night falls, one failing, and the red beacon over the hangar.
    for index, (name, (x, z)) in enumerate(FLOODLIGHTS):
        failing = name == FAILING_LIGHT
        lamp(name, x, z, {"color": [1.0, 0.86, 0.68], "intensity": 40.0, "range": 18.0, "castShadows": not failing,
                          "sourceRadius": 0.2},
             {"pattern": "Noise" if failing else "Steady", "intensity": 4.0, "level": 0.8 if failing else 1.0,
              "depth": 0.6 if failing else 0.0, "frequency": 2.5, "phase": 0.7 * index, "seed": 11,
              "followDayNight": True, "nightIntensity": 40.0}, m["fence"])
    entity("Hangar Beacon", {"illusion.Transform": {"position": [-15.0, 8.6, -30.0]},
                             "illusion.PointLight": {"color": [1.0, 0.12, 0.08], "intensity": 12.0, "range": 10.0},
                             "illusion.LightAnimator": {"pattern": "Pulse", "intensity": 12.0, "level": 0.5,
                                                        "depth": 0.5, "frequency": 0.8}})

    # The navmeshes of the facility (the guards) and of the mech, then the enemies on them.
    surface = {"size": [2.0 * hx - 1.0, 8.0, 2.0 * hz - 1.0], "build": {"cellSize": 0.25},
               "layerMask": 0xFFFFFFFF & ~(1 << TRIGGER_LAYER)}
    entity("Facility Navigation", {"illusion.Transform": {"position": [gx, 1.0, gz]},
                                   "illusion.NavMeshSurface": dict(surface, agentRadius=0.4, agentHeight=1.8)})
    call("nav.bake", {"surface": "/Facility Navigation", "path": FACILITY_NAVMESH})
    entity("Facility Mech Navigation", {"illusion.Transform": {"position": [gx, 1.0, gz]},
                                        "illusion.NavMeshSurface": dict(surface, agentType=MECH_AGENT_TYPE,
                                                                        agentRadius=1.0, agentHeight=3.2,
                                                                        agentMaxClimb=0.4)})
    call("nav.bake", {"surface": "/Facility Mech Navigation", "path": FACILITY_MECH_NAVMESH})
    for name, start, yaw, patrol_points in FACILITY_SOLDIERS:
        soldier(m, name, start, yaw, patrol_points, ["soldier", "facility"], saved=True)
    mech(m, "Facility Mech", FACILITY_MECH, ["mech", "guardian"], saved=True)

    build_mission_hud()
    call("scene.save_as", {"path": FACILITY_SCENE, "overwrite": True})


def build_mission_hud():
    """The mission's title and active objective, its marker and the notices (checkpoint, mission complete); the
    module sets their texts by string table key."""
    call("gameui.create", {"kind": "canvas", "name": "Mission HUD"})
    call("component.set", {"entity": "/Mission HUD", "type": "illusion.UiCanvas", "value": {"order": 4}})
    entity("Objective Panel", {"illusion.UiElement": {"placement": placement([0, 0], [0, 0], [40, 40], [760, 150])},
                               "illusion.UiImage": {"tint": [0.0, 0.0, 0.0, 0.45]},
                               "illusion.UiStack": {"spacing": 4, "padding": {"left": 20, "top": 12, "right": 20,
                                                                              "bottom": 12}}},
           "/Mission HUD")
    entity("Mission Title", {"illusion.UiElement": {"size": [680, 34]},
                             "illusion.UiText": text("", 26, [1.0, 0.78, 0.4, 1.0], align="Start")},
           "/Mission HUD/Objective Panel")
    entity("Objective Text", {"illusion.UiElement": {"size": [680, 56]},
                              "illusion.UiText": text("", 30, [0.96, 0.97, 0.94, 1.0], align="Start", wrap=True)},
           "/Mission HUD/Objective Panel")
    entity("Objective Marker", {"illusion.UiElement": {"placement": placement([0, 0], [0, 0], [0, 0], [140, 64])},
                                "illusion.UiAnchor": {"offset": [0.0, 2.4, 0.0], "clampToEdge": True,
                                                      "edgeMargin": 48.0},
                                "illusion.UiStack": {"spacing": 4, "crossAlign": "Center"}},
           "/Mission HUD")
    entity("Marker Icon", {"illusion.UiElement": {"size": [24, 24]},
                           "illusion.UiImage": {"tint": [1.0, 0.75, 0.2, 1.0]}},
           "/Mission HUD/Objective Marker")
    entity("Marker Distance", {"illusion.UiElement": {"size": [140, 30]},
                               "illusion.UiText": text("", 24, [1.0, 0.85, 0.5, 1.0])},
           "/Mission HUD/Objective Marker")
    entity("Mission Notice", {"illusion.UiElement": {"placement": placement([0.5, 0.3], [0.5, 0.3], [-560, -40],
                                                                            [560, 40])},
                              "illusion.UiText": text("", 44, [1.0, 0.9, 0.6, 1.0])},
           "/Mission HUD")


def main():
    build()
    header = {"comment": "Builds assets:/scenes/range.scene, the test range of the shooter, "
                         "assets:/prefabs/player.scene, the player its missions spawn, "
                         "assets:/scenes/outpost.scene, its first mission, and assets:/scenes/facility.scene, its "
                         "second, through editor commands. "
                         "Generated by tools/make_scene.py: edit that and run it again instead of editing this file."}
    lines = [json.dumps(header)] + [json.dumps(command, separators=(", ", ": ")) for command in commands]
    with open(PROJECT / "build.jsonl", "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")
    print(f"{len(commands)} commands")


if __name__ == "__main__":
    main()
