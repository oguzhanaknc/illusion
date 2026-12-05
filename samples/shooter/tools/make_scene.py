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
                         RAGDOLL, RUN_SPEED, SOLDIER_GRAPH, SOLDIER_MODEL, SOLDIER_TREE, WALK_SPEED,
                         WEAPON_SOCKETS)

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
SUNSET = {"timeOfDay": 17.4, "sunAzimuth": 0.9, "sunTilt": 0.5, "turbidity": 2.0, "skyIntensity": 1.2,
          "sunIntensity": 5.0}
# How the camera exposes and grades each level: warm and soft at sunset, cool and contrasted at night.
OUTPOST_POST = {"autoExposure": True, "exposureCompensation": -0.2, "minExposure": -2.0, "maxExposure": 2.0,
                "tonemapper": "AgX", "contrast": 1.2, "saturation": 1.1, "temperature": 0.12, "vignette": 0.22,
                "grain": 0.03, "flareIntensity": 0.04, "lift": [0.0, 0.004, 0.012], "gain": [1.04, 1.0, 0.96],
                "ambientOcclusionIntensity": 1.25}
FACILITY_POST = {"autoExposure": True, "exposureCompensation": -0.2, "minExposure": -1.0, "maxExposure": 1.2,
                 "tonemapper": "AgX", "contrast": 1.15, "saturation": 0.95, "temperature": -0.12,
                 "vignette": 0.3, "grain": 0.05, "flareIntensity": 0.0,
                 "lift": [0.004, 0.008, 0.018], "gamma": [1.08, 1.08, 1.08], "ambientOcclusionIntensity": 1.2}
SUNSET_CYCLE = {"dayLength": 7200.0, "speed": 1.0}
# The pines of the outpost's woods nearer than this (metres from the compound's centre) give way to the owner's
# trees when they are mapped; the farther ones stay as the hills' silhouette.
FOREST_NEAR = 105.0
FACILITY_SCENE = "assets:/scenes/facility.scene"
FACILITY_NAVMESH = "assets:/navigation/facility.navmesh"
FACILITY_MECH_NAVMESH = "assets:/navigation/facility_mech.navmesh"
# The reflection probes of the facility (name, centre, box size, priority; the capture is from the centre) and the
# irradiance volume over all of it, baked by probe.bake into assets/probes (ADR 0073).
FACILITY_PROBES = [("Yard Probe", (0.0, 2.5, 2.0), (44.0, 8.0, 36.0), 0),
                   ("Courtyard Probe", (0.0, 2.5, -30.0), (44.0, 8.0, 24.0), 0),
                   ("Pad Probe", (0.0, 2.5, -50.0), (44.0, 8.0, 16.0), 0)]
FACILITY_VOLUME = ((0.0, 4.0, -21.0), (46.0, 9.0, 80.0), [12, 3, 20])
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
NIGHT = {"timeOfDay": 22.5, "sunAzimuth": 0.9, "sunTilt": 0.5, "turbidity": 3.0, "sunIntensity": 4.0,
         "moonIntensity": 0.35, "starIntensity": 1.3}
NIGHT_CYCLE = {"dayLength": 7200.0, "speed": 1.0}
# The floodlights on posts: name and (x, z); each follows the day and night, FAILING_LIGHT flickers out and on.
FLOODLIGHTS = [("Floodlight Gate West", (-5.0, 18.0)), ("Floodlight Gate East", (5.0, 18.0)),
               ("Floodlight Yard", (3.0, 3.0)), ("Floodlight Laboratory", (-8.0, -8.0)),
               ("Floodlight Courtyard West", (-9.0, -28.0)), ("Floodlight Courtyard East", (9.0, -32.0)),
               ("Floodlight Pad", (6.0, -50.0))]
FAILING_LIGHT = "Floodlight Laboratory"
EFFECTS_PREFAB = "assets:/prefabs/effects.scene"
MARKS_MATERIAL = "assets:/materials/ground_marks.material"
# The terrain is on decal layers 0 and 1; the meadows land only on layer 1, so their deep boxes leave the trees,
# rocks and characters standing in them alone.
TERRAIN_DECAL_LAYERS = 3
# The music of both missions: one clip, "explore" (the module plays it when a level starts) and "combat"
# (while shots are fired), each looping on its own (tools/make_effects.py).
MUSIC_SECTION_SECONDS = 8.0
FOOTSTEP_SOUNDS = [{"surface": "concrete", "clip": "assets:/audio/step_concrete.wav"},
                   {"surface": "", "clip": "assets:/audio/step_dirt.wav"}]
UI_SCENE = "assets:/scenes/ui.scene"
MENU_SCENE = "assets:/scenes/menu.scene"
FONT = "assets:/fonts/Roboto-Regular.ttf"
PANEL_TINT = [0.03, 0.045, 0.04, 0.92]
BUTTON_TINT = [0.16, 0.2, 0.18, 0.95]
BUTTON_STATES = {"hoveredTint": [1.35, 1.45, 1.3, 1.0], "focusedTint": [1.6, 1.8, 1.45, 1.0],
                 "pressedTint": [0.75, 0.8, 0.75, 1.0]}
LIGHT_TEXT = [0.94, 0.96, 0.9, 1.0]
ACCENT_TEXT = [1.0, 0.8, 0.4, 1.0]
# The input actions of the controls screen: the action as the module names it and its string table key.
ACTIONS = [("Fire", "fire"), ("Aim", "aim"), ("Reload", "reload"), ("Sprint", "sprint"), ("Crouch", "crouch"),
           ("Roll", "roll"), ("Swap Shoulder", "swapShoulder"), ("Interact", "interact"), ("Weapon 1", "weapon1"),
           ("Weapon 2", "weapon2"), ("Next Weapon", "nextWeapon")]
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
# The weapons on the right hand: names as in assets/data/weapons.json (the module finds them by name), with their
# sockets and the grip of the left hand in the weapon's own space from the hold pose of make_assets.py (the
# weapon's child "Grip", which the hand's TwoBoneIk reaches in the same pose; mapping.json moves it onto a real
# weapon's handguard).
WEAPONS = [(name, *WEAPON_SOCKETS[name]) for name in ("rifle", "pistol")]
# The left elbow's pole in the model's space (the placeholders face +z, their left is +x): out and down.
LEFT_ELBOW = [0.6, 0.7, -0.1]

commands = []
# Entities made last in their scene, just before it is saved, so that adding them keeps the GUIDs and the order
# of every Entity made before (the recorded fights of the tests depend on that order).
deferred = []


def call(method, params, capture=None):
    if method == "scene.save_as":
        commands.extend(deferred)
        deferred.clear()
    command = {"call": method, "params": params}
    if capture:
        command["capture"] = capture
    commands.append(command)


def late_entity(name, components, parent=None, capture=None):
    """entity(), made when the scene is saved."""
    params = {"name": name, "components": components}
    if parent:
        params["parent"] = parent
    command = {"call": "entity.create", "params": params}
    if capture:
        command["capture"] = {capture: "/entity/id"}
    deferred.append(command)


def quantize(value):
    """@p value to four decimals with -0.0 made 0.0, so that every platform writes the same transcript."""
    return round(value, 4) + 0.0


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
    """A static box standing on the floor: @p centre is (x, z), @p half its half size; drawn with @p mat, or only
    a collider when @p mat is None (the levels draw the kit of make_kit.py instead)."""
    components = {"illusion.Transform": {"position": [centre[0], half[1], centre[1]],
                                         "scale": [2.0 * h for h in half]},
                  "illusion.RigidBody": {"motionType": "Static"},
                  "illusion.Collider": {"shape": "Box"}}
    if mat is not None:
        components["illusion.MeshRenderer"] = {"mesh": "builtin:/mesh/cube", "material": mat}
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
    call("project.settings_set", {"type": "illusion.RenderSettings", "value": {"temporalAntiAliasing": True}})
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
    build_effects_prefab()
    build_outpost(m)
    build_facility(m)
    build_ui()
    build_menu()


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
                      "illusion.Footsteps": {"stride": 0.8, "walkNoise": 7.0, "runNoise": 15.0, "runSpeed": 4.5,
                                             "sounds": FOOTSTEP_SOUNDS, "volume": 0.6},
                      "illusion.AiStimulus": {"team": 0, "offset": [0.0, 1.2, 0.0]}})
    entity("Player", components, capture="player")
    # The placeholder faces +z; the Body turns it to the Player's forward, -z.
    entity("Body", {"illusion.Transform": {"rotation": yaw_quaternion(math.pi)},
                    "illusion.LocalTransform": {"rotation": yaw_quaternion(math.pi)},
                    "illusion.MeshRenderer": {"mesh": f"{PLAYER_MODEL}#mesh/0", "material": m["player"]},
                    "illusion.Animator": {"skeleton": f"{PLAYER_MODEL}#skin/0", "graph": PLAYER_GRAPH,
                                          "applyRootMotion": False},
                    "illusion.Aim": {"joint": "hand_r", "forward": [0.0, -1.0, 0.0], "spine": "chest",
                                     "chainLength": 2, "weights": [0.4, 0.6, 0.0, 0.0], "maxYaw": 0.8,
                                     "maxPitch": 1.0, "weight": 0.0, "speed": 8.0},
                    "illusion.Ragdoll": ragdoll(),
                    "illusion.HitVolumes": hit_volumes(PLAYER_HITBOX_LAYER)},
           parent="/Player", capture="body")
    for name, offset, grip in WEAPONS:
        entity(name, {"illusion.Transform": {}, "illusion.LocalTransform": {},
                      "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": m["weapon"]},
                      "illusion.BoneAttachment": dict(offset, joint="hand_r")},
               parent="/Player/Body")
        late_entity(f"{name} Grip", {"illusion.Transform": {}, "illusion.LocalTransform": {"position": grip}},
               parent=f"/Player/Body/{name}", capture=f"{name}Grip")
    left_hand("/Player/Body", "${rifleGrip}", "playerElbow")


def left_hand(parent, grip, capture, prefix=""):
    """The off hand of the character @p parent (the Entity with the Animator) on @p grip: a TwoBoneIk on the child
    "Left Hand" whose elbow bends towards the child "Left Elbow"; the module points it at the grip of the weapon
    in hand."""
    late_entity(f"{prefix}Left Elbow", {"illusion.Transform": {}, "illusion.LocalTransform": {"position": LEFT_ELBOW}},
           parent=parent, capture=capture)
    late_entity(f"{prefix}Left Hand", {"illusion.Transform": {}, "illusion.LocalTransform": {},
                         "illusion.TwoBoneIk": {"joint": "hand_l", "target": grip, "pole": f"${{{capture}}}",
                                                "alignToTarget": True}},
           parent=parent)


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
                       "illusion.Animator": {"skeleton": f"{SOLDIER_MODEL}#skin/0", "graph": SOLDIER_GRAPH,
                                          "applyRootMotion": False},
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
    key = name.replace(" ", "")
    late_entity(f"{name} Grip", {"illusion.Transform": {}, "illusion.LocalTransform": {"position": WEAPONS[0][2]}},
           parent=f"/{name}/{name} Rifle", capture=f"{key}Grip")
    left_hand(f"/{name}", f"${{{key}Grip}}", f"{key}Elbow", prefix=f"{name} ")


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
                     "illusion.Animator": {"skeleton": f"{PLAYER_MODEL}#skin/0", "graph": NPC_GRAPH,
                                          "applyRootMotion": False},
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
    """The first mission's scene: the compound at sunset, its soldiers, the player and the Guide, the mission HUD.
    The colliders are the boxes of block(); what is seen is the kit of make_kit.py."""
    call("scene.new", {"discardChanges": True})
    m = dict(m)
    k = outpost_materials()
    m["outpost"] = k["wood"]
    entity("Sky", {"illusion.SkyAtmosphere": SUNSET, "illusion.DayNightCycle": SUNSET_CYCLE})
    entity("Camera Look", {"illusion.PostEffects": OUTPOST_POST})
    # Dust in the low sun: light shafts through the gate and past the buildings, the hills fading into haze.
    entity("Haze", {"illusion.VolumetricFog": {"density": 0.0035, "heightFalloff": 0.3, "baseHeight": 0.0,
                                               "albedo": [1.0, 0.84, 0.66], "anisotropy": 0.6, "lightIntensity": 3.0,
                                               "ambientIntensity": 0.35, "maxDistance": 120.0, "noiseAmount": 0.45,
                                               "noiseSize": 14.0, "windFactor": 0.4}})
    entity("Wind", {"illusion.Wind": {"direction": [0.7, 0.0, -0.7], "speed": 2.5, "gustStrength": 0.5,
                                      "gustFrequency": 0.1}})
    soundscape("assets:/audio/ambience_outpost.wav")
    (gx, gz), (hx, hz) = OUTPOST_GROUND
    entity("Ground", {"illusion.Transform": {"position": [gx, -0.5, gz], "scale": [2.0 * hx, 1.0, 2.0 * hz]},
                      "illusion.RigidBody": {"motionType": "Static"},
                      "illusion.Collider": {"shape": "Box"}})
    kit("Terrain", "terrain_outpost", (0.0, 0.0), 0.0, k, shadows=False, decal_layers=TERRAIN_DECAL_LAYERS)

    # The walls, the gate, the buildings and the radio tower: colliders, then the kit that shows them.
    half_height = WALL_HEIGHT / 2.0
    side = (OUTPOST_HALF_WIDTH - GATE_HALF_WIDTH) / 2.0
    for name, x in (("Wall Front Left", -(GATE_HALF_WIDTH + side)), ("Wall Front Right", GATE_HALF_WIDTH + side)):
        block(name, (x, OUTPOST_FRONT), (side, half_height, 0.25), None)
        kit(f"{name} Palisade", "palisade_front", (x, OUTPOST_FRONT), 0.0, k)
    depth = (OUTPOST_FRONT - OUTPOST_BACK) / 2.0
    for name, x, yaw in (("Wall West", -OUTPOST_HALF_WIDTH, -math.pi / 2), ("Wall East", OUTPOST_HALF_WIDTH, math.pi / 2)):
        block(name, (x, OUTPOST_FRONT - depth), (0.25, half_height, depth), None)
        kit(f"{name} Palisade", "palisade_side", (x, OUTPOST_FRONT - depth), yaw, k)
    block("Wall Back", (0.0, OUTPOST_BACK), (OUTPOST_HALF_WIDTH, half_height, 0.25), None)
    kit("Wall Back Palisade", "palisade_back", (0.0, OUTPOST_BACK), math.pi, k)
    for name, x in (("Gate Post Left", -GATE_HALF_WIDTH - 0.3), ("Gate Post Right", GATE_HALF_WIDTH + 0.3)):
        block(name, (x, OUTPOST_FRONT), (0.3, 2.0, 0.4), None)
    entity("Outpost Gate", {"illusion.Transform": {"position": [0.0, 0.0, OUTPOST_FRONT]}})
    kit("Gate Arch", "gate", (0.0, OUTPOST_FRONT), 0.0, k)
    for name, centre, half in OUTPOST_BUILDINGS:
        block(name, centre, half, None)
        kit(f"{name} Building", name.lower(), centre, 0.0, k)
    for index, (centre, half) in enumerate(OUTPOST_CRATES):
        block(f"Crate {index}", centre, half, None)
        kit(f"Crate {index} Box", f"crate_outpost_{index}", centre, 0.0, k)
    block("Radio Tower", RADIO_TOWER, (0.4, 5.0, 0.4), None)
    kit("Radio Mast", "radio_mast", RADIO_TOWER, 0.0, k)
    entity("Mast Beacon", {"illusion.Transform": {"position": [RADIO_TOWER[0], 10.3, RADIO_TOWER[1]]},
                           "illusion.PointLight": {"color": [1.0, 0.1, 0.05], "intensity": 6.0, "range": 6.0},
                           "illusion.LightAnimator": {"pattern": "Pulse", "intensity": 6.0, "level": 0.4,
                                                      "depth": 0.6, "frequency": 0.6}})
    sensor("Gate Trigger", *GATE_TRIGGER)
    sensor("Tower Trigger", *TOWER_TRIGGER)
    dress_outpost(k)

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


def outpost_materials():
    """The materials of the outpost's kit, one per slot; mapping.json swaps them for textured ones."""
    def pbr(name, colour, roughness, metallic=0.0, **extra):
        return material(f"Outpost {name}", dict({"baseColorFactor": colour + [1.0], "metallicFactor": metallic,
                                                 "roughnessFactor": roughness}, **extra))

    return {
        "wood": pbr("Wood", [0.36, 0.28, 0.2], 0.85), "bark": pbr("Bark", [0.2, 0.14, 0.1], 0.95),
        "metal": pbr("Metal", [0.16, 0.16, 0.15], 0.55, 0.8), "roof": pbr("Roof", [0.42, 0.38, 0.33], 0.5, 0.85),
        "stone": pbr("Stone", [0.38, 0.37, 0.35], 0.9), "cloth": pbr("Sandbag", [0.44, 0.38, 0.27], 0.95),
        "paint": pbr("Paint", [0.62, 0.12, 0.08], 0.5, 0.3),
        "glass": pbr("Lantern", [0.9, 0.7, 0.4], 0.3, emissiveFactor=[6.0, 3.2, 1.2]),
        "soil": pbr("Soil", [0.3, 0.23, 0.16], 0.95), "grass": pbr("Forest Floor", [0.2, 0.22, 0.1], 0.95),
        "rock": pbr("Rock", [0.33, 0.32, 0.3], 0.85), "foliage": pbr("Pine Needles", [0.08, 0.14, 0.07], 0.9),
        "fence": pbr("Fence", [0.27, 0.23, 0.18], 0.9),
        "blades": pbr("Grass", [0.15, 0.21, 0.06], 0.8, doubleSided=True, windSway=0.02, windFlutter=0.06,
                     diffuseTransmission=0.35),
        "dry": pbr("Dry Grass", [0.4, 0.33, 0.16], 0.85, doubleSided=True, windSway=0.02, windFlutter=0.06,
                   diffuseTransmission=0.25),
    }


def dress_outpost(k):
    """The outpost's props, which nothing collides with: sandbags, barrels, fences, lamps, a fire pit, log piles
    and the pines of the woods: those within FOREST_NEAR metres of the compound under "Forest Near", which
    mapping.json hides for the owner's trees, the others under "Forest Far"."""
    for name, (x, z), yaw in (("Sandbags Gate West", (-5.2, -6.6), 0.0), ("Sandbags Gate East", (5.2, -6.6), 0.0),
                              ("Sandbags Tower", (-8.7, -14.0), math.pi / 2), ("Sandbags Yard", (5.0, -26.2), 0.0)):
        kit(name, "sandbags", (x, z), yaw, k)
    for index, (x, z, yaw) in enumerate(((13.6, -25.4, 0.3), (14.3, -25.9, 1.1), (13.8, -26.7, 2.0),
                                         (-14.2, -31.4, 0.4), (-14.5, -32.2, 1.7), (14.2, -12.0, 0.9))):
        kit(f"Barrel {index}", "barrel", (x, z), yaw, k)
    for index, z in enumerate((4.0, 16.0, 28.0)):
        for side, x in (("West", -7.0), ("East", 7.0)):
            kit(f"Road Fence {side} {index}", "fence", (x, z), math.pi / 2, k)
    kit("Log Pile Back", "log_pile", (6.0, -42.8), math.pi / 2, k)
    kit("Log Pile Store", "log_pile", (-14.6, -36.0), 0.0, k)
    kit("Fire Pit", "fire_pit", (12.0, -40.0), 0.0, k)
    entity("Fire Light", {"illusion.Transform": {"position": [12.0, 0.6, -40.0]},
                          "illusion.PointLight": {"color": [1.0, 0.55, 0.22], "intensity": 14.0, "range": 9.0},
                          "illusion.LightAnimator": {"pattern": "Noise", "intensity": 14.0, "level": 0.8,
                                                     "depth": 0.35, "frequency": 6.0, "seed": 5}})
    for name, (x, z), yaw in (("Lamp Gate West", (-3.8, -6.6), math.pi), ("Lamp Gate East", (3.8, -6.6), 0.0),
                              ("Lamp Yard", (-12.0, -22.0), 0.0), ("Lamp Barracks", (13.4, -18.0), math.pi)):
        kit(name, "lamp_post", (x, z), yaw, k, shadows=False)
        lx, lz = x + 0.55 * math.cos(yaw), z - 0.55 * math.sin(yaw)
        entity(f"{name} Light", {"illusion.Transform": {"position": [round(lx, 4), 3.5, round(lz, 4)]},
                                 "illusion.PointLight": {"color": [1.0, 0.72, 0.42], "intensity": 9.0, "range": 10.0},
                                 "illusion.LightAnimator": {"pattern": "Steady", "intensity": 9.0,
                                                            "followDayNight": True, "nightIntensity": 12.0}})
    outpost_ground_cover(k)
    entity("Forest Near", {"illusion.Transform": {}})
    entity("Forest Far", {"illusion.Transform": {}})
    for index, (x, z, yaw, size, variant) in enumerate(forest_positions()):
        near = math.hypot(x, z - (OUTPOST_FRONT + OUTPOST_BACK) / 2.0) < FOREST_NEAR
        kit(f"Pine {index}", f"pine_{variant}", (x, z), yaw, k, parent="/Forest Near" if near else "/Forest Far",
            scale=size, height=terrain_height("outpost", x, z))


def outpost_ground_cover(k):
    """Grass clumps and patches of dirt and leaves over the outpost's open ground, placed with a fixed seed
    outside the buildings and the road's ruts: the near ground is not a tiled plane."""
    import make_kit
    rng = make_kit.Rng(59)
    (gx, gz), (hx, hz) = OUTPOST_GROUND
    blocked = [(c, h) for _, c, h in OUTPOST_BUILDINGS]
    entity("Ground Cover", {"illusion.Transform": {}})
    patches = 0
    while patches < 90:
        x, z = rng.range(gx - hx + 2.0, gx + hx - 2.0), rng.range(gz - hz + 2.0, gz + hz - 2.0)
        if any(abs(x - cx) < h[0] + 1.5 and abs(z - cz) < h[2] + 1.5 for (cx, cz), h in blocked) or abs(x) < 2.0:
            continue
        kit(f"Grass {patches}", f"grass_{patches % 3}", (quantize(x), quantize(z)), quantize(rng.range(0.0, 6.28)),
            k, parent="/Ground Cover")
        patches += 1
    for index in range(40):
        x, z = rng.range(gx - hx + 3.0, gx + hx - 3.0), rng.range(gz - hz + 3.0, gz + hz - 3.0)
        size = rng.range(2.5, 6.0)
        leaves = index % 3 == 2
        mark(f"Ground Patch {index}", (x, 0.0, z), (size, size * rng.range(0.6, 1.0), 0.8), 5 if leaves else 4,
             yaw=rng.range(0.0, math.pi), colour=[0.3, 0.32, 0.12] if leaves else [0.2, 0.15, 0.1],
             parent="/Ground Cover")
    meadows(rng, "outpost", OUTPOST_GROUND, 56, [0.16, 0.2, 0.07], "/Ground Cover")
    placed = 0
    while placed < 18:
        x, z = rng.range(gx - hx + 3.0, gx + hx - 3.0), rng.range(gz - hz + 3.0, gz + hz - 3.0)
        compound = abs(x) < OUTPOST_HALF_WIDTH + 2.0 and OUTPOST_BACK - 2.0 < z < OUTPOST_FRONT + 2.0
        road = abs(x) < 5.0 + 0.12 * max(z - OUTPOST_FRONT, 0.0) and z > OUTPOST_FRONT - 2.0
        if compound or road:
            continue
        size = rng.range(6.0, 14.0)
        mark(f"Near Meadow {placed}", (x, 0.0, z), (size, size * rng.range(0.6, 1.0), 2.0), 7,
             yaw=rng.range(0.0, math.pi), colour=[0.15, 0.19, 0.07], parent="/Ground Cover",
             receivers=TERRAIN_DECAL_LAYERS & ~1)
        placed += 1


def meadows(rng, level, ground, count, colour, parent):
    """Wide patches of grass and moss (ground.shader variant 7) over the open ground round the playable area and
    up the hills, so the terrain is not one texture; each box is deep enough for the slope under it."""
    (gx, gz), (hx, hz) = ground
    placed = 0
    while placed < count:
        x, z = rng.range(gx - 3.0 * hx, gx + 3.0 * hx), rng.range(gz - 2.5 * hz, gz + 2.5 * hz)
        if abs(x - gx) < hx - 4.0 and abs(z - gz) < hz - 4.0:
            continue
        size = rng.range(14.0, 34.0)
        y = terrain_height(level, x, z)
        tone = rng.range(0.8, 1.2)
        mark(f"Meadow {placed}", (x, y, z), (size, size * rng.range(0.6, 1.0), 12.0), 7,
             yaw=rng.range(0.0, math.pi), colour=[quantize(c * tone) for c in colour], parent=parent,
             draw_distance=0.0, receivers=TERRAIN_DECAL_LAYERS & ~1)
        placed += 1


def forest_positions(count=150, seed=31):
    """Where the pines of the outpost's woods stand: (x, z, yaw, scale, variant), deterministic, outside the
    compound, the road and the open ground round them, out to the hills."""
    import make_kit
    rng = make_kit.Rng(seed)
    out = []
    while len(out) < count:
        x, z = rng.range(-150.0, 150.0), rng.range(-170.0, 130.0)
        open_ground = abs(x) < OUTPOST_HALF_WIDTH + 9.0 and OUTPOST_BACK - 9.0 < z < OUTPOST_FRONT + 6.0
        road = abs(x) < 11.0 and z > OUTPOST_FRONT - 2.0
        start = math.hypot(x - OUTPOST_START[0], z - OUTPOST_START[1]) < 16.0
        crowded = any((x - px) ** 2 + (z - pz) ** 2 < 25.0 for px, pz, _, _, _ in out)
        if open_ground or road or start or crowded:
            rng.next()
            continue
        out.append((round(x, 2), round(z, 2), round(rng.range(0.0, 2.0 * math.pi), 3), round(rng.range(0.8, 1.3), 3),
                    len(out) % 3))
    return out


def terrain_height(level, x, z):
    import make_kit
    terrain = make_kit.OUTPOST_TERRAIN if level == "outpost" else make_kit.FACILITY_TERRAIN
    return round(terrain.height(x, z) - 0.05, 3)


KIT_NODES = []


def kit_slots(piece):
    """The material slots of a piece of kit.gltf (written by make_kit.py), from its node names."""
    if not KIT_NODES:
        document = json.loads((PROJECT / "assets" / "models" / "kit.gltf").read_text(encoding="utf-8"))
        KIT_NODES.extend(node["name"] for node in document["nodes"])
    slots = [name.split(".", 1)[1] for name in KIT_NODES if name.split(".", 1)[0] == piece]
    if not slots:
        raise ValueError(f"kit.gltf has no piece {piece}: run make_kit.py")
    return slots


def kit(name, piece, centre, yaw, materials, parent=None, shadows=True, scale=1.0, height=0.0, decal_layers=None):
    """The Entities that draw @p piece of the kit at @p centre (x, z) turned by @p yaw: one per material slot,
    "<name>" for the first and "<name> <slot>" for the others; nothing collides with them."""
    for index, slot in enumerate(kit_slots(piece)):
        transform = {"position": [centre[0], height, centre[1]], "rotation": yaw_quaternion(yaw)}
        if scale != 1.0:
            transform["scale"] = [scale, scale, scale]
        renderer = {"mesh": f"assets:/models/kit.gltf#node/{piece}.{slot}", "material": materials[slot]}
        if not shadows or slot in ("glass", "lit", "blades", "dry"):
            renderer["castShadows"] = False
        if decal_layers is not None:
            renderer["decalLayers"] = decal_layers
        entity(name if index == 0 else f"{name} {slot.title()}", {"illusion.Transform": transform,
                                                                  "illusion.MeshRenderer": renderer}, parent)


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


def lamp(name, x, z, light, animator, materials):
    """A floodlight: the collider of its post, the kit's lamp post and its light at the head."""
    block(f"{name} Post", (x, z), (0.12, 2.4, 0.12), None)
    kit(f"{name} Lamp", "facility_lamp", (x, z), 0.0, materials, shadows=False)
    entity(name, {"illusion.Transform": {"position": [x, 5.0, z]}, "illusion.PointLight": light,
                  "illusion.LightAnimator": animator})


def facility_materials():
    """The materials of the facility's kit, one per slot; mapping.json swaps them for textured ones."""
    def pbr(name, colour, roughness, metallic=0.0, **extra):
        return material(f"Facility {name}", dict({"baseColorFactor": colour + [1.0], "metallicFactor": metallic,
                                                  "roughnessFactor": roughness}, **extra))

    return {
        "concrete": pbr("Concrete", [0.42, 0.42, 0.4], 0.85), "cladding": pbr("Cladding", [0.2, 0.25, 0.3], 0.45, 0.6),
        "metal": pbr("Steel", [0.14, 0.15, 0.16], 0.45, 0.85), "paint": pbr("Container", [0.48, 0.16, 0.08], 0.55, 0.4),
        "glass": pbr("Window", [0.6, 0.75, 0.9], 0.2, emissiveFactor=[1.6, 2.2, 2.8]),
        "lit": pbr("Lamp Warm", [0.9, 0.7, 0.45], 0.3, emissiveFactor=[4.0, 2.4, 1.0]),
        "asphalt": pbr("Asphalt", [0.07, 0.07, 0.075], 0.32), "gravel": pbr("Gravel", [0.22, 0.2, 0.18], 0.95),
        "wood": pbr("Crate Wood", [0.36, 0.3, 0.22], 0.85),
    }


def build_facility(m):
    """The second mission's scene: the fenced facility at night, its guards and the mech, the floodlights, the
    extraction pad, the "Player Start" of the player and the mission HUD. The colliders are the boxes of block();
    what is seen is the kit of make_kit.py."""
    call("scene.new", {"discardChanges": True})
    m = dict(m)
    k = facility_materials()
    m["fence"] = k["cladding"]
    m["pad"] = material("Extraction Pad", {"baseColorFactor": [0.5, 0.47, 0.4, 1.0], "metallicFactor": 0.0,
                                           "roughnessFactor": 0.8})
    entity("Sky", {"illusion.SkyAtmosphere": NIGHT, "illusion.DayNightCycle": NIGHT_CYCLE})
    entity("Camera Look", {"illusion.PostEffects": FACILITY_POST})
    # Night mist that the floodlights cut cones into.
    # A thin ground mist, thinning fast with height: the lamps draw light shafts in it and the far buildings stay.
    entity("Night Mist", {"illusion.VolumetricFog": {"density": 0.0008, "heightFalloff": 0.3, "baseHeight": 0.0,
                                                     "albedo": [0.8, 0.85, 0.95], "anisotropy": 0.3,
                                                     "lightIntensity": 2.5, "ambientIntensity": 0.0,
                                                     "maxDistance": 120.0, "noiseAmount": 0.5, "noiseSize": 8.0,
                                                     "windFactor": 0.3}})
    # Moonlight bounced from the sky fills what faces the camera's side; a cold rim from the far side outlines
    # characters against the lamps (neither casts shadows).
    entity("Moon Fill", {"illusion.Transform": {"rotation": [-0.2588190, 0.0, 0.0, 0.9659258]},
                         "illusion.DirectionalLight": {"color": [0.6, 0.68, 0.9], "intensity": 1.2,
                                                       "castShadows": False}})
    entity("Rim Light", {"illusion.Transform": {"rotation": [0.0, 0.9848078, 0.1736482, 0.0]},
                         "illusion.DirectionalLight": {"color": [0.6, 0.75, 1.0], "intensity": 0.5,
                                                       "castShadows": False}})
    soundscape("assets:/audio/ambience_facility.wav")
    (gx, gz), (hx, hz) = FACILITY_GROUND
    entity("Ground", {"illusion.Transform": {"position": [gx, -0.5, gz], "scale": [2.0 * hx, 1.0, 2.0 * hz]},
                      "illusion.RigidBody": {"motionType": "Static"},
                      "illusion.Collider": {"shape": "Box", "surface": "concrete"}})
    kit("Terrain", "terrain_facility", (0.0, 0.0), 0.0, k, shadows=False, decal_layers=TERRAIN_DECAL_LAYERS)
    player_start(FACILITY_START)

    # The walls with the gate, the barriers before the courtyard, the buildings, the crates and the pad.
    half_height = FENCE_HEIGHT / 2.0
    side = (FACILITY_HALF_WIDTH - FACILITY_GATE_HALF_WIDTH) / 2.0
    for name, x in (("Fence Front West", -(FACILITY_GATE_HALF_WIDTH + side)),
                    ("Fence Front East", FACILITY_GATE_HALF_WIDTH + side)):
        block(name, (x, FACILITY_FRONT), (side, half_height, 0.25), None)
        kit(f"{name} Wall", "wall_front", (x, FACILITY_FRONT), 0.0, k)
    depth = (FACILITY_FRONT - FACILITY_BACK) / 2.0
    for name, x, yaw in (("Fence West", -FACILITY_HALF_WIDTH, -math.pi / 2),
                         ("Fence East", FACILITY_HALF_WIDTH, math.pi / 2)):
        block(name, (x, FACILITY_FRONT - depth), (0.25, half_height, depth), None)
        kit(f"{name} Wall", "wall_side", (x, FACILITY_FRONT - depth), yaw, k)
    block("Fence Back", (0.0, FACILITY_BACK), (FACILITY_HALF_WIDTH, half_height, 0.25), None)
    kit("Fence Back Wall", "wall_back", (0.0, FACILITY_BACK), math.pi, k)
    entity("Facility Gate", {"illusion.Transform": {"position": [0.0, 0.0, FACILITY_FRONT]}})
    wall = (FACILITY_HALF_WIDTH - COURTYARD_GAP) / 2.0
    for name, x in (("Courtyard Wall West", -(COURTYARD_GAP + wall)), ("Courtyard Wall East", COURTYARD_GAP + wall)):
        block(name, (x, COURTYARD_WALL), (wall, 0.9, 0.3), None)
        kit(f"{name} Barriers", "barriers", (x, COURTYARD_WALL), 0.0, k)
    for name, centre, half in FACILITY_BUILDINGS:
        block(name, centre, half, None)
        kit(f"{name} Building", name.lower().replace(" ", "_"), centre, 0.0, k)
    for index, (centre, half) in enumerate(FACILITY_CRATES):
        block(f"Facility Crate {index}", centre, half, None)
        kit(f"Facility Crate {index} Box", f"crate_facility_{index}", centre, 0.0, k)
    px, pz = EXTRACTION_PAD
    entity("Extraction Pad", {"illusion.Transform": {"position": [px, 0.0, pz]},
                              "illusion.MeshRenderer": {"mesh": "assets:/models/kit.gltf#node/pad.concrete",
                                                        "material": m["pad"]}})
    entity("Extraction Pad Lights", {"illusion.Transform": {"position": [px, 0.0, pz]},
                                     "illusion.MeshRenderer": {"mesh": "assets:/models/kit.gltf#node/pad.glass",
                                                               "material": k["glass"], "castShadows": False}})
    sensor("Entry Trigger", *ENTRY_TRIGGER)
    sensor("Extraction Trigger", *EXTRACTION_TRIGGER)

    # Floodlights that brighten as night falls, one failing, and the red beacon over the hangar.
    for index, (name, (x, z)) in enumerate(FLOODLIGHTS):
        failing = name == FAILING_LIGHT
        lamp(name, x, z, {"color": [1.0, 0.78, 0.52], "intensity": 70.0, "range": 22.0, "castShadows": not failing,
                          "sourceRadius": 0.2},
             {"pattern": "Noise" if failing else "Steady", "intensity": 6.0, "level": 0.8 if failing else 1.0,
              "depth": 0.6 if failing else 0.0, "frequency": 2.5, "phase": 0.7 * index, "seed": 11,
              "followDayNight": True, "nightIntensity": 70.0}, k)
    entity("Hangar Beacon", {"illusion.Transform": {"position": [-15.0, 8.6, -30.0]},
                             "illusion.PointLight": {"color": [1.0, 0.12, 0.08], "intensity": 12.0, "range": 10.0},
                             "illusion.LightAnimator": {"pattern": "Pulse", "intensity": 12.0, "level": 0.5,
                                                        "depth": 0.5, "frequency": 0.8}})
    dress_facility(k)
    bake_facility_probes()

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


def probe_path(name):
    """The `.probes` file of the probe or volume @p name."""
    return "assets:/probes/facility_" + name.lower().replace(" ", "_") + ".probes"


def bake_facility_probes():
    """The facility's reflection probes and irradiance volume; bake.jsonl bakes them."""
    for name, centre, size, priority in FACILITY_PROBES:
        entity(name, {"illusion.Transform": {"position": list(centre)},
                      "illusion.ReflectionProbe": {"size": list(size), "blendDistance": 4.0, "priority": priority,
                                                   "data": probe_path(name)}})
    centre, size, counts = FACILITY_VOLUME
    entity("Facility Light Volume", {"illusion.Transform": {"position": list(centre)},
                                     "illusion.IrradianceVolume": {"size": list(size), "probeCounts": counts,
                                                                   "blendDistance": 2.0,
                                                                   "data": probe_path("Light Volume")}})


def bake_commands():
    """The commands that bake the facility's probes into assets/probes: they need a GPU, so they are not part of
    build.jsonl. The guards and the mech stand aside, so that no reflection or light shows them."""
    commands = [{"call": "scene.open", "params": {"path": FACILITY_SCENE}}]
    for name in [soldier[0] for soldier in FACILITY_SOLDIERS] + ["Facility Mech"]:
        commands.append({"call": "entity.set_enabled", "params": {"entity": "/" + name, "enabled": False}})
    commands.append({"call": "probe.bake", "params": {"bounces": 2}})
    commands.append({"call": "scene.new", "params": {"discardChanges": True}})
    return commands


def sign(name, position, yaw, size, variant, pitch=0.0):
    """A decal of assets:/textures/signs.png (cell @p variant) at @p position, its +z out of the surface."""
    rotation = yaw_quaternion(yaw)
    if pitch:
        cy, sy = math.cos(yaw / 2.0), math.sin(yaw / 2.0)
        cp, sp = math.cos(pitch / 2.0), math.sin(pitch / 2.0)
        rotation = [round(cy * sp, 7), round(sy * cp, 7), round(-sy * sp, 7), round(cy * cp, 7)]
    entity(name, {"illusion.Transform": {"position": list(position), "rotation": rotation},
                  "illusion.Decal": {"material": "assets:/materials/signs.material", "size": list(size),
                                     "variant": variant, "drawDistance": 80.0}})


def dress_facility(k):
    """The facility's props, which nothing collides with: pipes, the pipe bridge, a catwalk, wall lamps, signs,
    floor markings, containers, a truck, drums and the chimneys and warehouses on its skyline."""
    kit("Pipe Bridge", "pipe_bridge", (0.5, 2.5), 0.0, k)
    kit("Pipes Laboratory", "pipe_run", (-14.0, 4.45), 0.0, k)
    kit("Pipes Control Room", "pipe_run", (10.25, -40.0), math.pi / 2, k)
    kit("Catwalk Control Room", "catwalk", (9.7, -40.0), math.pi / 2, k)
    for index, (x, y, z, yaw) in enumerate(((-8.9, 3.4, -5.0, math.pi / 2), (-8.9, 3.4, 1.5, math.pi / 2),
                                            (9.9, 2.8, -2.6, -math.pi / 2), (-9.9, 6.4, -33.0, math.pi / 2),
                                            (10.4, 3.4, -36.0, -math.pi / 2), (-14.0, 3.6, 4.1, 0.0))):
        entity(f"Wall Lamp {index}", {"illusion.Transform": {"position": [x, y, z], "rotation": yaw_quaternion(yaw)},
                                      "illusion.MeshRenderer": {"mesh": "assets:/models/kit.gltf#node/wall_lamp.metal",
                                                                "material": k["metal"], "castShadows": False}})
        entity(f"Wall Lamp {index} Glass", {"illusion.Transform": {"position": [x, y, z],
                                                                   "rotation": yaw_quaternion(yaw)},
                                            "illusion.MeshRenderer": {
                                                "mesh": "assets:/models/kit.gltf#node/wall_lamp.glass",
                                                "material": k["glass"], "castShadows": False}})
        ox, oz = 0.35 * math.sin(yaw), 0.35 * math.cos(yaw)
        colour = [0.7, 0.85, 1.0] if index % 2 == 0 else [1.0, 0.62, 0.32]  # cold LED and warm sodium
        entity(f"Wall Lamp {index} Light", {"illusion.Transform": {"position": [round(x + ox, 4), y - 0.1,
                                                                                round(z + oz, 4)]},
                                            "illusion.PointLight": {"color": colour, "intensity": 16.0,
                                                                    "range": 11.0}})
    sign("Sign Sector", (6.5, 2.2, FACILITY_FRONT + 0.3), 0.0, (3.2, 1.6, 0.8), 0)
    sign("Sign High Voltage", (9.95, 2.4, 2.4), -math.pi / 2, (1.8, 0.9, 0.6), 2)
    sign("Sign Danger", (9.95, 2.4, -2.4), -math.pi / 2, (1.6, 0.8, 0.6), 1)
    sign("Sign Hangar", (-9.85, 6.9, -38.0), math.pi / 2, (3.6, 1.8, 0.6), 3)
    sign("Sign No Entry", (10.45, 2.2, -43.5), -math.pi / 2, (1.8, 0.9, 0.6), 4)
    for index, x in enumerate((-13.5, 13.5)):
        sign(f"Barrier Stripes {index}", (x, 0.92, COURTYARD_WALL), 0.0, (17.0, 0.6, 0.4), 5, pitch=-math.pi / 2)
    for index, z in enumerate((12.0, 6.0, -12.0)):
        sign(f"Floor Arrow {index}", (0.0, 0.0, z), -math.pi / 2, (3.0, 1.5, 0.6), 6, pitch=-math.pi / 2)
    px, pz = EXTRACTION_PAD
    sign("Pad Marking", (px, 0.04, pz), 0.0, (6.0, 6.0, 0.4), 7, pitch=-math.pi / 2)
    for index, (x, z, yaw, y) in enumerate(((-30.0, 8.0, 0.3, 0.0), (-30.0, 8.0, 0.3, 2.6), (-31.0, -6.0, 1.4, 0.0),
                                            (30.0, -20.0, 1.6, 0.0), (31.0, -12.0, 1.5, 0.0), (31.0, -12.0, 1.5, 2.6),
                                            (-20.6, -14.0, math.pi / 2, 0.0))):
        kit(f"Container {index}", "container", (x, z), yaw, k, height=y)
    kit("Truck Gate", "truck", (-9.0, 23.0), 0.25, k)
    kit("Truck Generator", "truck", (20.0, 8.0), math.pi, k)
    for index, (x, z) in enumerate(((19.6, -5.2), (20.2, -5.9), (19.5, -6.6), (-19.8, -24.0), (-20.3, -24.7))):
        kit(f"Drum {index}", "barrel_facility", (x, z), 0.7 * index, k)
    for index, (x, z, scale) in enumerate(((-42.0, -100.0, 1.0), (-28.0, -108.0, 0.8), (55.0, -96.0, 1.1))):
        kit(f"Chimney {index}", "chimney", (x, z), 0.0, k, scale=scale, height=terrain_height("facility", x, z))
        entity(f"Chimney {index} Light", {"illusion.Transform": {"position": [x, round(38.5 * scale, 2), z]},
                                          "illusion.PointLight": {"color": [1.0, 0.08, 0.05], "intensity": 30.0,
                                                                  "range": 6.0},
                                          "illusion.LightAnimator": {"pattern": "Pulse", "intensity": 30.0,
                                                                     "level": 0.3, "depth": 0.7, "frequency": 0.5,
                                                                     "phase": 1.3 * index}})
    for index, (x, z, yaw) in enumerate(((60.0, -60.0, 0.2), (-70.0, -40.0, 1.4), (-55.0, 60.0, 0.5),
                                         (75.0, 30.0, 1.2))):
        kit(f"Warehouse {index}", "warehouse", (x, z), yaw, k, height=terrain_height("facility", x, z))
    facility_marks()


def mark(name, position, size, variant, yaw=0.0, colour=None, normal="up", parent=None, draw_distance=70.0,
         receivers=None):
    """A decal of assets:/materials/ground_marks.material (assets/shaders/ground.shader) on the ground or on a
    wall facing +z ("front")."""
    if normal == "up":
        cy, sy = math.cos(yaw / 2.0), math.sin(yaw / 2.0)
        cp, sp = math.cos(-math.pi / 4.0), math.sin(-math.pi / 4.0)
        rotation = [quantize(cy * sp), quantize(sy * cp), quantize(-sy * sp), quantize(cy * cp)]
    else:
        rotation = [0.0, 0.0, 0.0, 1.0]
    decal = {"material": MARKS_MATERIAL, "size": [quantize(v) for v in size], "variant": variant,
             "drawDistance": draw_distance}
    if colour:
        decal["color"] = colour + [1.0]
    if receivers is not None:
        decal["receiverLayers"] = receivers
    entity(name, {"illusion.Transform": {"position": [quantize(v) for v in position], "rotation": rotation},
                  "illusion.Decal": decal}, parent)


def facility_marks():
    """The facility's wet ground: puddles and oil stains placed with a fixed seed, worn lane and bay lines, and
    grime run down the fronts of the buildings."""
    import make_kit
    rng = make_kit.Rng(73)
    entity("Ground Marks", {"illusion.Transform": {}})
    buildings = [(c, h) for _, c, h in FACILITY_BUILDINGS]
    placed = 0
    while placed < 46:
        x, z = rng.range(-FACILITY_HALF_WIDTH + 1.5, FACILITY_HALF_WIDTH - 1.5), rng.range(FACILITY_BACK + 2.0, 30.0)
        if any(abs(x - cx) < h[0] + 1.0 and abs(z - cz) < h[2] + 1.0 for (cx, cz), h in buildings):
            continue
        variant = 1 if placed % 6 == 5 else 0
        size = rng.range(1.2, 2.2) if variant else rng.range(1.8, 4.5)
        mark(f"Puddle {placed}" if variant == 0 else f"Oil Stain {placed}", (x, 0.0, z),
             (size, size * rng.range(0.6, 1.0), 0.6), variant, yaw=rng.range(0.0, math.pi), parent="/Ground Marks")
        placed += 1
    yellow, white = [0.75, 0.55, 0.08], [0.75, 0.75, 0.72]
    for index, x in enumerate((-4.6, 4.6)):
        mark(f"Lane Line {index}", (x, 0.0, -1.0), (30.0, 0.16, 0.6), 2, yaw=math.pi / 2, colour=yellow,
             parent="/Ground Marks")
    mark("Centre Line", (0.0, 0.0, 26.0), (16.0, 0.14, 0.6), 3, yaw=math.pi / 2, colour=white,
         parent="/Ground Marks")
    for index in range(5):
        mark(f"Bay Line {index}", (12.0 + 2.8 * index, 0.0, 9.0), (5.0, 0.12, 0.6), 2, yaw=math.pi / 2,
             colour=white, parent="/Ground Marks")
    for name, (cx, cz), (hx, hy, hz) in FACILITY_BUILDINGS:
        for index, x in enumerate((cx - hx * 0.5, cx + hx * 0.4)):
            mark(f"{name} Grime {index}", (x, 2.0 * hy - 1.4, cz + hz + 0.12), (rng.range(1.5, 3.0), 2.8, 0.5), 6,
                 normal="front", parent="/Ground Marks")
    meadows(rng, "facility", FACILITY_GROUND, 40, [0.1, 0.11, 0.06], "/Ground Marks")
    # Patches of dirt and tar over the apron and the yard, so the asphalt is not one even grey at night.
    for index in range(28):
        x, z = rng.range(-FACILITY_HALF_WIDTH + 1.0, FACILITY_HALF_WIDTH - 1.0), rng.range(FACILITY_BACK + 2.0, 34.0)
        if any(abs(x - cx) < h[0] + 0.5 and abs(z - cz) < h[2] + 0.5 for (cx, cz), h in buildings):
            continue
        size = rng.range(3.0, 7.0)
        mark(f"Apron Patch {index}", (x, 0.0, z), (size, size * rng.range(0.5, 0.9), 0.6), 4,
             yaw=rng.range(0.0, math.pi), colour=[0.04, 0.037, 0.034] if index % 2 else [0.08, 0.07, 0.06],
             parent="/Ground Marks")


def soundscape(ambience):
    """The level's "Ambience" loop and its "Music", which the module starts in its "explore" section."""
    entity("Ambience", {"illusion.Transform": {},
                        "illusion.AudioSource": {"clip": ambience, "bus": "Ambience", "volume": 0.5, "loop": True,
                                                 "spatial": False, "stream": True}})
    entity("Music", {"illusion.MusicTrack": {
        "clip": "assets:/audio/music.wav", "volume": 0.45,
        "sections": [{"name": "explore", "start": 0.0, "end": MUSIC_SECTION_SECONDS},
                     {"name": "combat", "start": MUSIC_SECTION_SECONDS, "end": 2.0 * MUSIC_SECTION_SECONDS}]}})


def effect(name, emitter):
    """An emitter of EFFECTS_PREFAB: it emits only the bursts the module asks for."""
    entity(name, {"illusion.Transform": {},
                  "illusion.ParticleEmitter": dict(emitter, rate=0.0, burst=0, loop=False, playOnStart=False)})


def build_effects_prefab():
    """EFFECTS_PREFAB: the emitters the module moves to where shots leave and land and where the mech explodes,
    and the light of the muzzle flash; each level instantiates it once and keeps it (Persistent)."""
    call("scene.new", {"discardChanges": True})
    effect("Muzzle Flash", {"maxParticles": 64, "lifetimeMin": 0.04, "lifetimeMax": 0.07, "speedMin": 1.0,
                            "speedMax": 3.0, "spread": 0.35, "sizeStart": 0.35, "sizeEnd": 0.1,
                            "colorStart": [9.0, 5.5, 2.0, 1.0], "colorEnd": [4.0, 1.2, 0.2, 0.0],
                            "texture": "assets:/textures/flash.png", "seed": 71})
    effect("Tracer", {"maxParticles": 256, "lifetimeMin": 0.04, "lifetimeMax": 0.06, "speedMin": 0.0,
                      "speedMax": 0.1, "shape": "Box", "boxExtents": [0.01, 1.0, 0.01], "sizeStart": 0.05,
                      "sizeEnd": 0.02, "colorStart": [8.0, 6.0, 2.5, 1.0], "colorEnd": [3.0, 1.5, 0.3, 0.0],
                      "texture": "assets:/textures/spark.png", "seed": 72})
    effect("Impact Sparks", {"maxParticles": 512, "lifetimeMin": 0.15, "lifetimeMax": 0.4, "speedMin": 2.5,
                             "speedMax": 7.0, "spread": 0.9, "gravityFactor": 1.0, "drag": 0.5, "sizeStart": 0.04,
                             "sizeEnd": 0.01, "colorStart": [7.0, 4.0, 1.5, 1.0], "colorEnd": [2.0, 0.5, 0.1, 0.0],
                             "texture": "assets:/textures/spark.png", "seed": 73})
    effect("Impact Dust", {"maxParticles": 256, "lifetimeMin": 0.6, "lifetimeMax": 1.2, "speedMin": 0.4,
                           "speedMax": 1.4, "spread": 0.6, "gravityFactor": -0.05, "drag": 2.0, "windFactor": 0.5,
                           "sizeStart": 0.12, "sizeEnd": 0.6, "colorStart": [0.5, 0.46, 0.4, 0.6],
                           "colorEnd": [0.55, 0.52, 0.48, 0.0], "blend": "Alpha",
                           "texture": "assets:/textures/smoke.png", "seed": 74})
    effect("Explosion Fire", {"maxParticles": 256, "lifetimeMin": 0.3, "lifetimeMax": 0.8, "speedMin": 2.0,
                              "speedMax": 8.0, "shape": "Sphere", "radius": 0.6, "drag": 3.0,
                              "gravityFactor": -0.3, "sizeStart": 0.9, "sizeEnd": 2.2,
                              "colorStart": [10.0, 4.0, 1.0, 1.0], "colorEnd": [1.5, 0.2, 0.0, 0.0],
                              "texture": "assets:/textures/smoke.png", "seed": 75})
    effect("Explosion Smoke", {"maxParticles": 128, "lifetimeMin": 2.0, "lifetimeMax": 4.0, "speedMin": 1.0,
                               "speedMax": 3.0, "shape": "Sphere", "radius": 0.8, "drag": 1.0,
                               "gravityFactor": -0.15, "windFactor": 0.4, "sizeStart": 1.2, "sizeEnd": 4.5,
                               "colorStart": [0.12, 0.11, 0.1, 0.8], "colorEnd": [0.25, 0.24, 0.23, 0.0],
                               "blend": "Alpha", "texture": "assets:/textures/smoke.png", "seed": 76})
    entity("Muzzle Light", {"illusion.Transform": {},
                            "illusion.PointLight": {"color": [1.0, 0.7, 0.35], "intensity": 25.0, "range": 7.0}})
    call("scene.save_as", {"path": EFFECTS_PREFAB, "overwrite": True})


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


def ui_canvas(name, order, modal=False):
    call("gameui.create", {"kind": "canvas", "name": name})
    call("component.set", {"entity": f"/{name}", "type": "illusion.UiCanvas", "value": {"order": order, "modal": modal}})


def ui_text(name, parent, key, size, colour, width=0, height=40, align="Center", wrap=False):
    entity(name, {"illusion.UiElement": {"size": [width, height]},
                  "illusion.UiText": text(key, size, colour, align, wrap)}, parent)


def ui_button(name, parent, key, size=(640, 64)):
    """A button whose Label shows the string table key @p key."""
    path = f"{parent}/{name}"
    call("gameui.create", {"kind": "button", "parent": parent, "name": name})
    call("component.set", {"entity": path, "type": "illusion.UiElement", "value": {"size": list(size)}})
    call("component.set", {"entity": path, "type": "illusion.UiImage", "value": {"tint": BUTTON_TINT}})
    call("component.set", {"entity": path, "type": "illusion.UiInteractable", "value": BUTTON_STATES})
    call("component.set", {"entity": f"{path}/Label", "type": "illusion.UiText",
                           "value": text(key, 32, LIGHT_TEXT)})


def ui_slider(name, parent, low, high, step, value, width=600):
    path = f"{parent}/{name}"
    call("gameui.create", {"kind": "slider", "parent": parent, "name": name})
    call("component.set", {"entity": path, "type": "illusion.UiElement", "value": {"size": [width, 24]}})
    call("component.set", {"entity": path, "type": "illusion.UiImage", "value": {"tint": [0.12, 0.14, 0.13, 1.0]}})
    call("component.set", {"entity": path, "type": "illusion.UiSlider",
                           "value": {"value": value, "min": low, "max": high, "step": step}})
    call("component.set", {"entity": f"{path}/Fill", "type": "illusion.UiImage",
                           "value": {"tint": [0.45, 0.8, 0.5, 1.0]}})
    call("component.set", {"entity": f"{path}/Handle", "type": "illusion.UiImage",
                           "value": {"tint": [0.95, 0.97, 0.92, 1.0]}})


def ui_stack(name, parent, axis, size, spacing=12, align="Center"):
    entity(name, {"illusion.UiElement": {"size": list(size)},
                  "illusion.UiStack": {"axis": axis, "spacing": spacing, "crossAlign": align}}, parent)


def ui_screen(name, order, heading_key, width, height, spacing=16, heading="Heading"):
    """A modal canvas: a dimmed screen and a centred panel with a heading; returns the panel's path."""
    ui_canvas(name, order, modal=True)
    entity("Dim", {"illusion.UiElement": {"placement": placement([0, 0], [1, 1], [0, 0], [0, 0])},
                   "illusion.UiImage": {"tint": [0.0, 0.01, 0.02, 0.6]}}, f"/{name}")
    entity("Panel", {"illusion.UiElement": {"placement": placement([0.5, 0.5], [0.5, 0.5],
                                                                   [-width / 2, -height / 2], [width / 2, height / 2])},
                     "illusion.UiImage": {"tint": PANEL_TINT},
                     "illusion.UiStack": {"spacing": spacing, "padding": {"left": 40, "top": 32, "right": 40,
                                                                          "bottom": 32}, "crossAlign": "Center"},
                     "illusion.UiTransition": {"trigger": "Shown", "duration": 0.25, "ease": "EaseOut",
                                               "offset": [0, 48], "scale": [0.96, 0.96], "opacity": 0.0}},
           f"/{name}")
    ui_text(heading, f"/{name}/Panel", heading_key, 56, ACCENT_TEXT, 0, 72)
    return f"/{name}/Panel"


def build_hud():
    ui_canvas("Shooter HUD", 1)
    root = "/Shooter HUD"
    entity("Health Panel", {"illusion.UiElement": {"placement": placement([0, 1], [0, 1], [40, -120], [440, -48])},
                            "illusion.UiImage": {"tint": [0.0, 0.0, 0.0, 0.5]}}, root)
    entity("Health Bar", {"illusion.UiElement": {"placement": placement([0, 0], [1, 1], [12, 12], [-12, -12])},
                          "illusion.UiImage": {"tint": [0.12, 0.14, 0.13, 1.0]}}, f"{root}/Health Panel")
    entity("Health Fill", {"illusion.UiElement": {"placement": placement([0, 0], [1, 1], [0, 0], [0, 0])},
                           "illusion.UiImage": {"tint": [0.35, 0.8, 0.4, 1.0]}}, f"{root}/Health Panel/Health Bar")
    entity("Health Text", {"illusion.UiElement": {"placement": placement([0, 0], [1, 1], [0, 0], [0, 0])},
                           "illusion.UiText": text("shooter.hud.health", 34, LIGHT_TEXT)},
           f"{root}/Health Panel/Health Bar")
    entity("Ammo Panel", {"illusion.UiElement": {"placement": placement([1, 1], [1, 1], [-400, -150], [-40, -48])},
                          "illusion.UiImage": {"tint": [0.0, 0.0, 0.0, 0.5]},
                          "illusion.UiStack": {"spacing": 2, "crossAlign": "Center",
                                               "padding": {"left": 16, "top": 8, "right": 16, "bottom": 8}}}, root)
    ui_text("Weapon Text", f"{root}/Ammo Panel", "shooter.weapon.rifle", 28, ACCENT_TEXT, 0, 34)
    ui_text("Ammo Text", f"{root}/Ammo Panel", "shooter.hud.ammo", 48, LIGHT_TEXT, 0, 56)
    entity("Crosshair", {"illusion.UiElement": {"placement": placement([0.5, 0.5], [0.5, 0.5], [-24, -24],
                                                                        [24, 24])}}, root)
    dot = [1.0, 1.0, 1.0, 0.9]
    entity("Crosshair Dot", {"illusion.UiElement": {"placement": placement([0.5, 0.5], [0.5, 0.5], [-2, -2], [2, 2])},
                             "illusion.UiImage": {"tint": dot}}, f"{root}/Crosshair")
    for name, anchor, low, high in (("Left", [0, 0.5], [-0, -1.5], [14, 1.5]), ("Right", [1, 0.5], [-14, -1.5], [0, 1.5]),
                                    ("Top", [0.5, 0], [-1.5, 0], [1.5, 14]),
                                    ("Bottom", [0.5, 1], [-1.5, -14], [1.5, 0])):
        entity(f"Crosshair {name}", {"illusion.UiElement": {"placement": placement(anchor, anchor, low, high)},
                                     "illusion.UiImage": {"tint": dot}}, f"{root}/Crosshair")
    entity("Damage Indicator", {"illusion.UiElement": {"placement": placement([0.5, 0.5], [0.5, 0.5], [-320, -320],
                                                                              [320, 320]), "opacity": 0.0}}, root)
    entity("Damage Wedge", {"illusion.UiElement": {"placement": placement([0.5, 0], [0.5, 0], [-90, 0], [90, 28])},
                            "illusion.UiImage": {"tint": [0.9, 0.12, 0.08, 0.85]}}, f"{root}/Damage Indicator")
    entity("Compass", {"illusion.UiElement": {"placement": placement([0.5, 0], [0.5, 0], [-200, 24], [200, 72])},
                       "illusion.UiText": text("shooter.compass.n", 34, LIGHT_TEXT)}, root)
    call("entity.set_enabled", {"entity": root, "enabled": False})


def build_loading():
    ui_canvas("Loading", 40)
    full = placement([0, 0], [1, 1], [0, 0], [0, 0])
    entity("Loading Dim", {"illusion.UiElement": {"placement": full},
                           "illusion.UiImage": {"tint": [0.02, 0.03, 0.035, 1.0]}}, "/Loading")
    entity("Loading Title", {"illusion.UiElement": {"placement": placement([0.5, 0.5], [0.5, 0.5], [-500, -60],
                                                                           [500, 60])},
                             "illusion.UiText": text("shooter.loading.title", 72, ACCENT_TEXT)}, "/Loading")
    entity("Loading Hint", {"illusion.UiElement": {"placement": placement([0.5, 0.5], [0.5, 0.5], [-600, 70],
                                                                          [600, 120])},
                            "illusion.UiText": text("shooter.loading.hint", 30, LIGHT_TEXT)}, "/Loading")
    entity("Loading Bar", {"illusion.UiElement": {"placement": placement([0.5, 1], [0.5, 1], [-400, -120],
                                                                         [400, -104])},
                           "illusion.UiImage": {"tint": [0.12, 0.14, 0.13, 1.0]}}, "/Loading")
    entity("Loading Fill", {"illusion.UiElement": {"placement": placement([0, 0], [0, 1], [0, 0], [0, 0])},
                            "illusion.UiImage": {"tint": [1.0, 0.8, 0.4, 1.0]}}, "/Loading/Loading Bar")
    call("entity.set_enabled", {"entity": "/Loading", "enabled": False})


def build_main_menu():
    panel = ui_screen("Main Menu", 20, "shooter.menu.title", 640, 720)
    ui_text("Subtitle", panel, "shooter.menu.subtitle", 28, LIGHT_TEXT, 0, 40)
    for name, key in (("Menu Start", "shooter.menu.start"), ("Menu Continue", "shooter.menu.continue"),
                      ("Menu Load", "shooter.menu.load"), ("Menu Settings", "shooter.menu.settings"),
                      ("Menu Quit", "shooter.menu.quit")):
        ui_button(name, panel, key)
    call("entity.set_enabled", {"entity": "/Main Menu", "enabled": False})


def build_pause_menu():
    panel = ui_screen("Pause Menu", 20, "shooter.pause.title", 640, 720)
    for name, key in (("Pause Resume", "shooter.pause.resume"), ("Pause Save", "shooter.pause.save"),
                      ("Pause Load", "shooter.pause.load"), ("Pause Settings", "shooter.pause.settings"),
                      ("Pause Main Menu", "shooter.pause.mainMenu"), ("Pause Quit", "shooter.pause.quit")):
        ui_button(name, panel, key)
    call("entity.set_enabled", {"entity": "/Pause Menu", "enabled": False})


def build_settings():
    panel = ui_screen("Settings", 25, "shooter.settings.title", 1500, 940)
    ui_stack("Columns", panel, "Horizontal", (1400, 620), spacing=40, align="Start")
    columns = f"{panel}/Columns"
    ui_stack("Graphics Column", columns, "Vertical", (680, 620))
    graphics = f"{columns}/Graphics Column"
    ui_text("Graphics Heading", graphics, "shooter.settings.graphics", 36, ACCENT_TEXT, 0, 44)
    for name, key in (("Window Mode", "shooter.settings.window.windowed"),
                      ("Resolution", "shooter.settings.resolution"), ("Vsync", "shooter.settings.vsync.on")):
        ui_button(name, graphics, key)
    ui_text("Render Scale Label", graphics, "shooter.settings.renderScale", 30, LIGHT_TEXT, 640, 36)
    ui_slider("Render Scale", graphics, 0.5, 1.5, 0.05, 1.0, 640)
    for name, key in (("Quality", "shooter.settings.quality.high"),
                      ("Depth Of Field", "shooter.settings.depthOfField.on"),
                      ("Motion Blur", "shooter.settings.motionBlur.on")):
        ui_button(name, graphics, key)
    ui_stack("Audio Column", columns, "Vertical", (680, 620))
    audio = f"{columns}/Audio Column"
    ui_text("Audio Heading", audio, "shooter.settings.audio", 36, ACCENT_TEXT, 0, 44)
    for label, slider, key in (("Master Label", "Master Volume", "shooter.settings.master"),
                               ("Music Label", "Music Volume", "shooter.settings.music"),
                               ("Effects Label", "Effects Volume", "shooter.settings.effects")):
        ui_text(label, audio, key, 30, LIGHT_TEXT, 640, 36)
        ui_slider(slider, audio, 0.0, 1.0, 0.05, 1.0, 640)
    ui_button("Language", audio, "shooter.settings.language")
    ui_button("Settings Controls", audio, "shooter.settings.controls")
    ui_button("Settings Back", panel, "shooter.back")
    call("entity.set_enabled", {"entity": "/Settings", "enabled": False})


def build_controls():
    panel = ui_screen("Controls", 26, "shooter.controls.title", 1100, 900, spacing=8)
    ui_text("Controls Prompt", panel, "shooter.controls.prompt", 28, LIGHT_TEXT, 0, 36)
    for action, key in ACTIONS:
        ui_stack(f"Row {action}", panel, "Horizontal", (960, 48), spacing=16)
        row = f"{panel}/Row {action}"
        ui_text(f"Name {action}", row, f"shooter.action.{key}", 30, LIGHT_TEXT, 380, 44, align="Start")
        entity(f"Glyph {action}", {"illusion.UiElement": {"size": [240, 44]},
                                   "illusion.UiText": dict(text("", 30, [1.0, 0.8, 0.3, 1.0]), text="-"),
                                   "illusion.UiGlyph": {"action": action}}, row)
        ui_button(f"Rebind {action}", row, "shooter.controls.rebind", (240, 44))
    ui_stack("Controls Footer", panel, "Horizontal", (960, 64), spacing=24)
    ui_button("Controls Reset", f"{panel}/Controls Footer", "shooter.controls.reset", (440, 64))
    ui_button("Controls Back", f"{panel}/Controls Footer", "shooter.back", (440, 64))
    call("entity.set_enabled", {"entity": "/Controls", "enabled": False})


def build_slots():
    panel = ui_screen("Save Slots", 25, "shooter.slots.loadTitle", 1100, 760, heading="Slots Title")
    for number in (1, 2, 3):
        ui_stack(f"Slot {number} Row", panel, "Horizontal", (1000, 128), spacing=20)
        row = f"{panel}/Slot {number} Row"
        entity(f"Slot {number} Image", {"illusion.UiElement": {"size": [192, 108]},
                                        "illusion.UiImage": {"tint": [0.08, 0.1, 0.09, 1.0],
                                                             "preserveAspect": True}}, row)
        ui_stack(f"Slot {number} Info", row, "Vertical", (480, 108), spacing=4, align="Start")
        info = f"{row}/Slot {number} Info"
        ui_text(f"Slot {number} Mission", info, "shooter.slots.empty", 30, LIGHT_TEXT, 480, 40, align="Start")
        ui_text(f"Slot {number} Time", info, "", 26, [0.75, 0.8, 0.75, 1.0], 480, 34, align="Start")
        ui_button(f"Slot {number} Button", row, f"shooter.slots.slot{number}", (240, 64))
    ui_text("Slots Status", panel, "", 28, [0.7, 0.9, 0.75, 1.0], 0, 36)
    ui_button("Slots Back", panel, "shooter.back")
    call("entity.set_enabled", {"entity": "/Save Slots", "enabled": False})


def build_complete():
    ui_canvas("Mission Complete", 15)
    entity("Complete Dim", {"illusion.UiElement": {"placement": placement([0, 0], [1, 1], [0, 0], [0, 0])},
                            "illusion.UiImage": {"tint": [0.0, 0.01, 0.02, 0.5]}}, "/Mission Complete")
    entity("Complete Panel", {"illusion.UiElement": {"placement": placement([0.5, 0.5], [0.5, 0.5], [-360, -320],
                                                                            [360, 320])},
                              "illusion.UiImage": {"tint": PANEL_TINT},
                              "illusion.UiStack": {"spacing": 12, "crossAlign": "Center",
                                                   "padding": {"left": 40, "top": 32, "right": 40, "bottom": 32}}},
           "/Mission Complete")
    panel = "/Mission Complete/Complete Panel"
    ui_text("Complete Heading", panel, "shooter.mission.complete", 60, ACCENT_TEXT, 0, 80)
    ui_text("Complete Mission", panel, "", 40, LIGHT_TEXT, 0, 52)
    for name in ("Complete Kills", "Complete Time", "Complete Deaths"):
        ui_text(name, panel, "", 30, LIGHT_TEXT, 0, 40)
    ui_text("Complete Next", panel, "shooter.complete.next", 30, [0.7, 0.9, 0.75, 1.0], 0, 40)
    ui_stack("Complete Buttons", panel, "Vertical", (480, 160))
    ui_button("Complete Main Menu", f"{panel}/Complete Buttons", "shooter.pause.mainMenu", (440, 64))
    ui_button("Complete Quit", f"{panel}/Complete Buttons", "shooter.pause.quit", (440, 64))
    call("entity.set_enabled", {"entity": "/Mission Complete", "enabled": False})


def build_ui():
    """assets:/scenes/ui.scene: the canvases of the UI flow that the module instantiates (Persistent) in every
    level: the HUD, the loading screen, the main menu, the pause menu, the settings and controls screens, the
    save slots and the mission-complete panel. The module sets their texts and shows them; all start hidden."""
    call("scene.new", {"discardChanges": True})
    build_hud()
    build_loading()
    build_main_menu()
    build_pause_menu()
    build_settings()
    build_controls()
    build_slots()
    build_complete()
    call("scene.save_as", {"path": UI_SCENE, "overwrite": True})


def build_menu():
    """assets:/scenes/menu.scene: the backdrop of the main menu (a sky, a dark plain and a camera); the menu
    itself is in ui.scene. It has no player and no mission."""
    call("scene.new", {"discardChanges": True})
    ground = material("Menu Ground", {"baseColorFactor": [0.2, 0.19, 0.17, 1.0], "metallicFactor": 0.0,
                                      "roughnessFactor": 0.95})
    entity("Sky", {"illusion.SkyAtmosphere": dict(SUNSET)})
    entity("Plain", {"illusion.Transform": {"position": [0.0, -0.5, 0.0], "scale": [200.0, 1.0, 200.0]},
                     "illusion.MeshRenderer": {"mesh": "builtin:/mesh/cube", "material": ground}})
    entity("Camera", {"illusion.Transform": {"position": [0.0, 1.7, 0.0],
                                             "rotation": [round(math.sin(0.04), 7), 0.0, 0.0,
                                                          round(math.cos(0.04), 7)]},
                      "illusion.Camera": {"fovY": 1.05, "nearPlane": 0.05, "exposure": 1.0},
                      "illusion.AudioListener": {}})
    call("scene.save_as", {"path": MENU_SCENE, "overwrite": True})


def main():
    build()
    header = {"comment": "Builds assets:/scenes/range.scene, the test range of the shooter, "
                         "assets:/prefabs/player.scene, the player its missions spawn, "
                         "assets:/scenes/outpost.scene, its first mission, assets:/scenes/facility.scene, its "
                         "second, and assets:/scenes/ui.scene and menu.scene, the UI flow, through editor commands. "
                         "Generated by tools/make_scene.py: edit that and run it again instead of editing this file."}
    lines = [json.dumps(header)] + [json.dumps(command, separators=(", ", ": ")) for command in commands]
    with open(PROJECT / "build.jsonl", "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")
    bake = {"comment": "Bakes the probes of assets:/scenes/facility.scene into assets/probes (ADR 0073). Needs a GPU: "
                       "replay it with illusion_ctl --gpu after build.jsonl. Generated by tools/make_scene.py."}
    lines = [json.dumps(bake)] + [json.dumps(command, separators=(", ", ": ")) for command in bake_commands()]
    with open(PROJECT / "bake.jsonl", "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")
    print(f"{len(commands)} commands")


if __name__ == "__main__":
    main()
