"""Tests of the shooter's asset tools and data; run by CI (Format job):

    python -m unittest discover -s samples/shooter/tools -p "test_*.py"
"""

import json
import struct
import math
import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
PROJECT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(PROJECT.parent.parent / "tools"))

import fetch_assets  # noqa: E402
import make_assets  # noqa: E402
import make_kit  # noqa: E402
import map_assets  # noqa: E402
import make_scene  # noqa: E402

# The bones a rig needs to be humanoid (kRequiredHumanoidBones in illusion/assets/Rig.hpp) and the player's
# joint that each of them is.
HUMANOID = {"hips": "hips", "spine": "spine", "head": "head", "leftUpperArm": "upperarm_l",
            "leftLowerArm": "forearm_l", "leftHand": "hand_l", "rightUpperArm": "upperarm_r",
            "rightLowerArm": "forearm_r", "rightHand": "hand_r", "leftUpperLeg": "thigh_l", "leftLowerLeg": "shin_l",
            "leftFoot": "foot_l", "rightUpperLeg": "thigh_r", "rightLowerLeg": "shin_r", "rightFoot": "foot_r"}


def asset_path(virtual):
    """The file of an `assets:/` path, without a `#fragment`."""
    return PROJECT / "assets" / virtual.split("#")[0][len("assets:/"):]



def glb_model(nodes, meshes=1, primitives=1, skin=None, materials=None):
    """A .glb of @p nodes whose meshes each hold @p primitives copies of one triangle (primitive i in glTF
    material @p materials[i] when given); @p skin is (joint nodes, the 16 numbers of every inverse bind matrix one
    after another)."""
    blob = bytearray()
    for v in ((0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 0.0, 1.0)):
        blob += struct.pack("<3f", *v)
    for n in ((0.0, 1.0, 0.0),) * 3:
        blob += struct.pack("<3f", *n)
    blob += struct.pack("<3H", 0, 1, 2) + b"\0\0"
    views = [{"buffer": 0, "byteOffset": 0, "byteLength": 36}, {"buffer": 0, "byteOffset": 36, "byteLength": 36},
             {"buffer": 0, "byteOffset": 72, "byteLength": 6}]
    accessors = [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0],
                  "max": [1, 0, 1]}, {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
                 {"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"}]
    primitive = {"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2}
    document = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": nodes,
                "meshes": [{"primitives": [dict(primitive, **({"material": materials[i]} if materials else {}))
                                           for i in range(primitives)]} for _ in range(meshes)],
                "bufferViews": views, "accessors": accessors}
    if skin:
        joints, matrices = skin
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": 64 * len(joints)})
        blob += struct.pack(f"<{16 * len(joints)}f", *(matrices * len(joints))[:16 * len(joints)])
        accessors.append({"bufferView": 3, "componentType": 5126, "count": len(joints), "type": "MAT4"})
        document["skins"] = [{"joints": joints, "inverseBindMatrices": 3}]
    document["buffers"] = [{"byteLength": len(blob)}]
    text = json.dumps(document).encode()
    text += b" " * (-len(text) % 4)
    blob += b"\0" * (-len(blob) % 4)
    return (b"glTF" + (2).to_bytes(4, "little") + (28 + len(text) + len(blob)).to_bytes(4, "little") +
            len(text).to_bytes(4, "little") + b"JSON" + text + len(blob).to_bytes(4, "little") + b"BIN\0" + bytes(blob))


class MakeAssetsTest(unittest.TestCase):
    def test_parents_come_before_their_joints_and_the_feet_stand_on_the_ground(self):
        for index, (_, parent, _) in enumerate(make_assets.JOINTS):
            if parent:
                self.assertLess(make_assets.NAMES.index(parent), index)
        model = make_assets.model_positions()
        lowest = min(model[make_assets.NAMES.index(joint)][1] + low[1] for joint, low, _ in make_assets.BOXES)
        self.assertAlmostEqual(lowest, 0.0, places=6)
        taller = make_assets.model_positions(make_assets.MANNEQUIN_SCALE)
        self.assertAlmostEqual(taller[0][1], model[0][1] * make_assets.MANNEQUIN_SCALE)

    def test_both_figures_are_humanoid_with_one_mannequin_joint_per_player_joint(self):
        self.assertEqual(set(HUMANOID.values()) - set(make_assets.NAMES), set())
        self.assertEqual(set(make_assets.MANNEQUIN_NAMES), set(make_assets.NAMES))
        self.assertEqual(len(set(make_assets.MANNEQUIN_NAMES.values())), len(make_assets.NAMES))
        for name in make_assets.MANNEQUIN_NAMES.values():
            self.assertTrue(name.startswith("mixamorig:"), name)

    def test_looping_clips_end_as_they_start_and_rotations_are_unit_quaternions(self):
        for clip, (_, keys, loops) in make_assets.CLIPS.items():
            for k in range(keys + 1):
                rotations, hips = make_assets.pose(clip, k / keys)
                for rotation in rotations.values():
                    self.assertAlmostEqual(math.sqrt(sum(c * c for c in rotation)), 1.0, places=6)
                self.assertEqual(len(hips), 3)
            if loops:
                start, end = make_assets.pose(clip, 0.0), make_assets.pose(clip, 1.0)
                for joint, rotation in start[0].items():
                    for a, b in zip(rotation, end[0][joint]):
                        self.assertAlmostEqual(a, b, places=6, msg=f"{clip} {joint}")

    def test_the_aim_clip_starts_in_the_hold_pose_so_the_additive_layer_adds_nothing_until_aiming(self):
        hold, _ = make_assets.pose("hold", 0.0)
        aim, _ = make_assets.pose("aim", 0.0)
        for joint in set(hold) | set(aim):
            for a, b in zip(hold.get(joint, (0.0, 0.0, 0.0, 1.0)), aim.get(joint, (0.0, 0.0, 0.0, 1.0))):
                self.assertAlmostEqual(a, b, places=6, msg=joint)
        raised, _ = make_assets.pose("aim", 1.0)
        self.assertNotAlmostEqual(raised["upperarm_r"][0], hold["upperarm_r"][0])

    def test_the_committed_models_and_graph_are_what_the_script_writes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            make_assets.write_figure(root / "player.gltf", "player", 1.0, {n: n for n in make_assets.NAMES}, [])
            make_assets.write_figure(root / "mannequin.gltf", "mannequin", make_assets.MANNEQUIN_SCALE,
                                     make_assets.MANNEQUIN_NAMES, list(make_assets.CLIPS))
            make_assets.write_figure(root / "soldier.gltf", "soldier", 1.0, {n: n for n in make_assets.NAMES}, [],
                                     make_assets.SOLDIER_BOXES)
            make_assets.write_player_graph(root / "player.animgraph")
            make_assets.write_soldier_graph(root / "soldier.animgraph")
            make_assets.write_ragdoll(root / "humanoid.ragdoll")
            make_assets.write_soldier_tree(root / "soldier.behavior")
            make_assets.write_npc_graph(root / "npc.animgraph")
            make_assets.write_figure(root / "mech.gltf", "mech", 1.0, {n: n for n in make_assets.MECH.names},
                                     list(make_assets.MECH_CLIPS), rig=make_assets.MECH)
            make_assets.write_mech_graph(root / "mech.animgraph")
            make_assets.write_mech_tree(root / "mech.behavior")
            make_assets.write_figure(root / "creature.gltf", "creature", 1.0,
                                     {n: n for n in make_assets.CREATURE.names}, list(make_assets.CREATURE_CLIPS),
                                     rig=make_assets.CREATURE)
            make_assets.write_creature_graph(root / "creature.animgraph")
            make_assets.write_ragdoll(root / "creature.ragdoll", make_assets.CREATURE_RAGDOLL_PARTS)
            make_assets.write_creature_tree(root / "creature.behavior")
            for written, committed in (("player.gltf", "models/player.gltf"), ("player.bin", "models/player.bin"),
                                       ("mech.gltf", "models/mech.gltf"), ("mech.bin", "models/mech.bin"),
                                       ("creature.gltf", "models/creature.gltf"),
                                       ("creature.bin", "models/creature.bin"),
                                       ("npc.animgraph", "animations/npc.animgraph"),
                                       ("mech.animgraph", "animations/mech.animgraph"),
                                       ("creature.animgraph", "animations/creature.animgraph"),
                                       ("creature.ragdoll", "animations/creature.ragdoll"),
                                       ("mech.behavior", "ai/mech.behavior"),
                                       ("creature.behavior", "ai/creature.behavior"),
                                       ("soldier.gltf", "models/soldier.gltf"), ("soldier.bin", "models/soldier.bin"),
                                       ("mannequin.gltf", "animations/mannequin.gltf"),
                                       ("mannequin.bin", "animations/mannequin.bin"),
                                       ("player.animgraph", "animations/player.animgraph"),
                                       ("soldier.animgraph", "animations/soldier.animgraph"),
                                       ("humanoid.ragdoll", "animations/humanoid.ragdoll"),
                                       ("soldier.behavior", "ai/soldier.behavior")):
                self.assertEqual((root / written).read_bytes(), (PROJECT / "assets" / committed).read_bytes(),
                                 f"{committed} is out of date: run tools/make_assets.py")

    def test_the_gltf_files_reference_their_buffer_and_only_the_mannequin_has_clips(self):
        for path in (make_assets.PLAYER_MODEL, make_assets.SOLDIER_MODEL, make_assets.MANNEQUIN_MODEL):
            document = json.loads(asset_path(path).read_text(encoding="utf-8"))
            buffer = asset_path(path).parent / document["buffers"][0]["uri"]
            self.assertEqual(buffer.stat().st_size, document["buffers"][0]["byteLength"])
            self.assertEqual(len(document["skins"][0]["joints"]), len(make_assets.NAMES))
        player = json.loads(asset_path(make_assets.PLAYER_MODEL).read_text(encoding="utf-8"))
        mannequin = json.loads(asset_path(make_assets.MANNEQUIN_MODEL).read_text(encoding="utf-8"))
        self.assertNotIn("animations", player)
        soldier = json.loads(asset_path(make_assets.SOLDIER_MODEL).read_text(encoding="utf-8"))
        self.assertNotIn("animations", soldier)
        self.assertGreater(len(soldier["accessors"]), 0)
        self.assertEqual([a["name"] for a in mannequin["animations"]], list(make_assets.CLIPS))
        for path, rig in ((make_assets.MECH_MODEL, make_assets.MECH), (make_assets.CREATURE_MODEL, make_assets.CREATURE)):
            document = json.loads(asset_path(path).read_text(encoding="utf-8"))
            buffer = asset_path(path).parent / document["buffers"][0]["uri"]
            self.assertEqual(buffer.stat().st_size, document["buffers"][0]["byteLength"])
            self.assertEqual(len(document["skins"][0]["joints"]), len(rig.names))
            self.assertEqual([a["name"] for a in document["animations"]], list(rig.clips))

    @staticmethod
    def graph_clips(graph):
        clips = set()
        for layer in graph["layers"]:
            for state in layer["states"]:
                if "clip" in state:
                    clips.add(state["clip"])
                for point in state.get("blend1d", {}).get("points", []):
                    clips.add(point["clip"])
        return clips

    def test_the_graphs_play_only_clips_the_mannequin_has_and_mask_their_additive_layers_to_the_upper_body(self):
        clips = set()
        prefix = f"{make_assets.MANNEQUIN_MODEL}#animation/"
        expected = {make_assets.PLAYER_GRAPH: {"speed", "crouch", "roll", "aim", "hit"},
                    make_assets.SOLDIER_GRAPH: {"speed", "cover", "aim", "hit"}}
        for path, parameters in expected.items():
            graph = json.loads(asset_path(path).read_text(encoding="utf-8"))
            clips |= self.graph_clips(graph)
            self.assertEqual([layer["name"] for layer in graph["layers"]], ["base", "aim", "reaction"])
            for layer in graph["layers"][1:]:
                self.assertEqual(layer["blend"], "Additive")
                self.assertEqual(layer["mask"], [{"joint": "spine", "weight": 1}])
            self.assertEqual({p["name"] for p in graph["parameters"]}, parameters, path)
            hit = next(p for p in graph["parameters"] if p["name"] == "hit")
            self.assertEqual(hit["type"], "Trigger")
        npc = json.loads(asset_path(make_assets.NPC_GRAPH).read_text(encoding="utf-8"))
        self.assertEqual({p["name"] for p in npc["parameters"]}, {"talk"})
        clips |= self.graph_clips(npc)
        self.assertEqual({clip[len(prefix):] for clip in clips if clip.startswith(prefix)}, set(make_assets.CLIPS))
        self.assertEqual(len(clips), len(make_assets.CLIPS))

    def test_the_mech_and_creature_graphs_play_every_clip_of_their_own_model_and_react_to_hits(self):
        expected = {make_assets.MECH_GRAPH: (make_assets.MECH_MODEL, make_assets.MECH,
                                             {"speed", "charge", "firing", "stagger", "dead", "hit"}),
                    make_assets.CREATURE_GRAPH: (make_assets.CREATURE_MODEL, make_assets.CREATURE,
                                                 {"speed", "lunge", "hit"})}
        for path, (model, rig, parameters) in expected.items():
            graph = json.loads(asset_path(path).read_text(encoding="utf-8"))
            prefix = f"{model}#animation/"
            clips = self.graph_clips(graph)
            self.assertTrue(all(clip.startswith(prefix) for clip in clips), path)
            self.assertEqual({clip[len(prefix):] for clip in clips}, set(rig.clips), path)
            self.assertEqual({p["name"] for p in graph["parameters"]}, parameters, path)
            self.assertEqual([layer["name"] for layer in graph["layers"]], ["base", "reaction"])
            self.assertIn(graph["layers"][1]["mask"][0]["joint"], rig.names)

    def test_the_rigs_stand_on_the_ground_and_their_clips_are_unit_rotations_of_their_own_joints(self):
        for rig in (make_assets.MECH, make_assets.CREATURE):
            for index, (_, parent, _) in enumerate(rig.joints):
                if parent:
                    self.assertLess(rig.names.index(parent), index)
            model = make_assets.model_positions(1.0, rig.joints)
            lowest = min(model[rig.names.index(joint)][1] + low[1] for joint, low, _ in rig.boxes)
            self.assertAlmostEqual(lowest, 0.0, places=6)
            for clip, (_, keys, loops) in rig.clips.items():
                for k in range(keys + 1):
                    rotations, _ = rig.pose(clip, k / keys)
                    self.assertEqual(set(rotations) - set(rig.names), set(), clip)
                    for rotation in rotations.values():
                        self.assertAlmostEqual(math.sqrt(sum(c * c for c in rotation)), 1.0, places=6)
                if loops:
                    start, end = rig.pose(clip, 0.0), rig.pose(clip, 1.0)
                    for joint, rotation in start[0].items():
                        for a, b in zip(rotation, end[0][joint]):
                            self.assertAlmostEqual(a, b, places=6, msg=f"{clip} {joint}")
            # The additive reaction layer adds nothing from its single "rest" pose or at the ends of "hit".
            self.assertEqual(rig.pose("rest", 0.0)[0], {})
            for u in (0.0, 1.0):
                for rotation in rig.pose("hit", u)[0].values():
                    for a, b in zip(rotation, (0.0, 0.0, 0.0, 1.0)):
                        self.assertAlmostEqual(a, b, places=6)
        self.assertGreaterEqual(make_assets.model_positions(1.0, make_assets.MECH_JOINTS)[2][1],
                                make_assets.MECH_HEAD_HEIGHT)

    def test_the_hit_clip_starts_and_ends_at_rest_so_the_reaction_layer_adds_only_the_flinch(self):
        for u in (0.0, 1.0):
            rotations, _ = make_assets.pose("hit", u)
            for joint, rotation in rotations.items():
                for a, b in zip(rotation, (0.0, 0.0, 0.0, 1.0)):
                    self.assertAlmostEqual(a, b, places=6, msg=f"{joint} at {u}")
        middle, _ = make_assets.pose("hit", 0.3)
        self.assertLess(middle["chest"][0], 0.0)  # knocked back

    def test_the_ragdoll_covers_the_main_bones_of_the_skeleton_and_parts_are_unique(self):
        profile = json.loads(asset_path(make_assets.RAGDOLL).read_text(encoding="utf-8"))
        self.assertEqual((profile["format"], profile["version"]), ("illusion.ragdoll", 1))
        joints = [part["joint"] for part in profile["parts"]]
        self.assertEqual(len(joints), len(set(joints)))
        self.assertEqual(set(joints) - set(make_assets.NAMES), set())
        self.assertEqual(joints[0], "hips")
        for joint in ("chest", "head", "thigh_l", "shin_r", "upperarm_l", "forearm_r"):
            self.assertIn(joint, joints)
        for part in profile["parts"]:
            self.assertGreater(part["radius"], 0.0)

    def test_the_soldier_tree_asks_the_module_only_for_the_actions_it_serves(self):
        tree = json.loads(asset_path(make_assets.SOLDIER_TREE).read_text(encoding="utf-8"))
        actions = []

        def walk(node):
            if isinstance(node, dict):
                if "action" in node:
                    actions.append(node["action"])
                for value in node.values():
                    walk(value)
            elif isinstance(node, list):
                for value in node:
                    walk(value)

        walk(tree["root"])
        self.assertEqual(sorted(set(actions)), ["findCover", "shoot"])
        keys = {key["name"] for key in tree["blackboard"]}
        self.assertEqual(keys, {"target", "lastKnown", "engaged", "cover", "patrolA", "patrolB"})
        self.assertEqual([child["name"] for child in tree["root"]["selector"]], ["fight", "investigate", "patrol"])

    def test_the_mech_and_creature_trees_ask_the_module_only_for_the_actions_it_serves(self):
        expected = {make_assets.MECH_TREE: (["volley"], ["reel", "fight", "investigate", "hold post"]),
                    make_assets.CREATURE_TREE: (["findFlank", "lunge"], ["hunt", "investigate", "prowl"])}
        for path, (served, branches) in expected.items():
            tree = json.loads(asset_path(path).read_text(encoding="utf-8"))
            actions = []

            def walk(node):
                if isinstance(node, dict):
                    if "action" in node:
                        actions.append(node["action"])
                    for value in node.values():
                        walk(value)
                elif isinstance(node, list):
                    for value in node:
                        walk(value)

            walk(tree["root"])
            self.assertEqual(sorted(set(actions)), served, path)
            self.assertEqual([child["name"] for child in tree["root"]["selector"]], branches, path)
            keys = {key["name"] for key in tree["blackboard"]}
            self.assertTrue({"target", "lastKnown", "engaged"} <= keys, path)

    def test_the_creature_ragdoll_covers_its_body_head_and_legs(self):
        profile = json.loads(asset_path(make_assets.CREATURE_RAGDOLL).read_text(encoding="utf-8"))
        joints = [part["joint"] for part in profile["parts"]]
        self.assertEqual(len(joints), len(set(joints)))
        self.assertEqual(set(joints) - set(make_assets.CREATURE.names), set())
        self.assertEqual(joints[0], "body")
        self.assertEqual(len([j for j in joints if "upper" in j or "lower" in j]), 8)


class MakeSceneTest(unittest.TestCase):
    def setUp(self):
        make_scene.commands.clear()
        make_scene.build()
        self.created = [c["params"] for c in make_scene.commands if c["call"] == "entity.create"]
        # The commands of each scene, from its scene.new to its save, by the path it is saved to.
        self.scenes = {}
        current = []
        for command in make_scene.commands:
            if command["call"] == "scene.new":
                current = []
            current.append(command)
            if command["call"] == "scene.save_as":
                self.scenes[command["params"]["path"]] = current

    def created_in(self, scene):
        return [c["params"] for c in self.scenes[scene] if c["call"] == "entity.create"]

    def test_the_committed_build_transcript_is_what_the_script_writes(self):
        lines = (PROJECT / "build.jsonl").read_text(encoding="utf-8").splitlines()
        self.assertEqual([json.loads(line) for line in lines[1:]], make_scene.commands,
                         "build.jsonl is out of date: run tools/make_scene.py and replay it")

    def test_the_committed_bake_transcript_is_what_the_script_writes(self):
        lines = (PROJECT / "bake.jsonl").read_text(encoding="utf-8").splitlines()
        self.assertEqual([json.loads(line) for line in lines[1:]], make_scene.bake_commands(),
                         "bake.jsonl is out of date: run tools/make_scene.py and replay it with a GPU")

    def test_each_scene_starts_empty_saves_once_and_creates_parents_first(self):
        self.assertEqual(list(self.scenes), [make_scene.RANGE_SCENE, make_scene.PLAYER_PREFAB,
                                             make_scene.EFFECTS_PREFAB, make_scene.OUTPOST_SCENE, make_scene.FACILITY_SCENE,
                                             make_scene.UI_SCENE, make_scene.MENU_SCENE])
        self.assertEqual(sum(len(commands) for commands in self.scenes.values()), len(make_scene.commands))
        for scene, commands in self.scenes.items():
            self.assertEqual(commands[0]["call"], "scene.new", scene)
            saves = [c for c in commands if c["call"].startswith("scene.save")]
            self.assertEqual(saves, [commands[-1]], scene)
            paths = {f"/{c['params']['name']}" for c in commands if c["call"] == "gameui.create"}
            for params in self.created_in(scene):
                parent = params.get("parent", "")
                if parent:
                    self.assertIn(parent, paths, scene)
                paths.add(f"{parent}/{params['name']}")

    def test_names_are_unique_and_the_module_finds_every_entity_it_needs_in_every_scene(self):
        weapons = json.loads((PROJECT / "assets" / "data" / "weapons.json").read_text(encoding="utf-8"))
        dialogue = json.loads((PROJECT / "assets" / "data" / "dialogue.json").read_text(encoding="utf-8"))
        player = {"Player", "Body", "Shoulder Camera", "Aim Camera", "Camera"}
        player |= {weapon["name"] for weapon in weapons["weapons"]}
        # The off hand and the grip of each weapon it holds (Player.cpp finds them under their parents).
        player |= {"Left Hand", "Left Elbow"} | {f'{weapon["name"]} Grip' for weapon in weapons["weapons"]}
        talk = {"Talk Prompt", "Subtitles", "Subtitle Speaker", "Subtitle Line"}
        talk |= {conversation["npc"] for conversation in dialogue["conversations"]}
        # The missions have no player of their own: their "Player Start" makes it from the player prefab, or
        # the Persistent one of the last mission comes in there.
        mission = {"Player Start", "Mission HUD", "Mission Title", "Objective Text", "Objective Marker",
                   "Marker Distance", "Mission Notice"}
        # Every screen of the UI scene has a Dim, a Panel and a Heading; the module finds the others by name.
        structure = {"Dim", "Panel", "Heading"}
        header = (PROJECT / "modules" / "shooter" / "Ui.hpp").read_text(
            encoding="utf-8")
        elements = re.search(r"kElementNames[{](.*?)[}];", header, re.S).group(1)
        element_names = set(re.findall(r'"([^"]+)"', elements))
        for scene in self.scenes:
            names = [params["name"] for params in self.created_in(scene)]
            if scene == make_scene.UI_SCENE:
                canvases = {c["params"]["name"] for c in self.scenes[scene] if c["call"] == "gameui.create"}
                found = [name for name in names if name not in structure]
                self.assertEqual(len(found), len(set(found)), scene)
                self.assertEqual(element_names - set(found) - canvases, set(), scene)
                continue
            if scene == make_scene.MENU_SCENE:
                self.assertEqual(len(names), len(set(names)), scene)
                continue
            if scene == make_scene.EFFECTS_PREFAB:
                # The module finds the emitters and the muzzle light by name (Effects.hpp).
                effects = (PROJECT / "modules" / "shooter" / "Effects.hpp").read_text(encoding="utf-8")
                emitters = re.search(r"kEmitterNames[{](.*?)[}];", effects, re.S).group(1)
                self.assertEqual(set(names), set(re.findall(r'"([^"]+)"', emitters)) | {"Muzzle Light"})
                continue
            self.assertEqual(len(names), len(set(names)), scene)
            canvases = {c["params"]["name"] for c in self.scenes[scene] if c["call"] == "gameui.create"}
            if scene == make_scene.PLAYER_PREFAB:
                self.assertEqual(set(names), player, scene)
            elif scene == make_scene.RANGE_SCENE:
                self.assertEqual((player | talk) - set(names), set(), scene)
            else:
                self.assertEqual(mission - set(names) - canvases, set(), scene)
                self.assertEqual(player & set(names), set(), scene)
                start = next(p for p in self.created_in(scene) if p["name"] == "Player Start")
                self.assertEqual(start["components"]["illusion.PlayerSpawn"],
                                 {"prefab": make_scene.PLAYER_PREFAB, "tag": "player"}, scene)
        self.assertEqual(talk - {params["name"] for params in self.created_in(make_scene.OUTPOST_SCENE)}, set())

    def test_each_mission_scene_holds_everything_its_mission_names_and_saves_its_enemies(self):
        missions = json.loads((PROJECT / "assets" / "data" / "missions.json").read_text(encoding="utf-8"))
        self.assertEqual((missions["format"], missions["version"]), ("shooter.missions", 1))
        self.assertEqual([m["scene"] for m in missions["missions"]],
                         [make_scene.OUTPOST_SCENE, make_scene.FACILITY_SCENE])
        self.assertEqual([m.get("next") for m in missions["missions"]], ["facility", None])
        surfaces = {make_scene.OUTPOST_SCENE: ["Outpost Navigation"],
                    make_scene.FACILITY_SCENE: ["Facility Navigation", "Facility Mech Navigation"]}
        enemies = {make_scene.OUTPOST_SCENE: [name for name, _, _, _ in make_scene.OUTPOST_SOLDIERS],
                   make_scene.FACILITY_SCENE: [name for name, _, _, _ in make_scene.FACILITY_SOLDIERS] +
                   ["Facility Mech"]}
        for mission in missions["missions"]:
            scene = mission["scene"]
            created = {params["name"]: params["components"] for params in self.created_in(scene)}
            canvases = [c["params"]["name"] for c in self.scenes[scene] if c["call"] == "gameui.create"]
            self.assertIn("Mission HUD", canvases)
            for name in ("Mission Title", "Objective Text", "Objective Marker", "Marker Distance", "Mission Notice"):
                self.assertIn(name, created)
            self.assertTrue(created["Objective Marker"]["illusion.UiAnchor"]["clampToEdge"])
            masks = [created[name]["illusion.NavMeshSurface"]["layerMask"] for name in surfaces[scene]]
            for objective in mission["objectives"]:
                if "marker" in objective:
                    self.assertIn(objective["marker"], created, objective["id"])
                if objective["kind"] == "talk":
                    self.assertIn("illusion.LookAt", created[objective["target"]])
                elif objective["kind"] == "reach":
                    body = created[objective["target"]]["illusion.RigidBody"]
                    self.assertTrue(body["sensor"], objective["id"])
                    self.assertEqual(body["layer"], make_scene.TRIGGER_LAYER)
                    for mask in masks:
                        self.assertFalse((mask >> body["layer"]) & 1, objective["id"])
                else:
                    tagged = [n for n, c in created.items()
                              if objective["target"] in c.get("illusion.Tags", {}).get("values", [])]
                    self.assertTrue(tagged, objective["id"])
                    for name in tagged:
                        self.assertIn("illusion.Saved", created[name])
            saved = [n for n, c in created.items() if "illusion.Saved" in c]
            self.assertEqual(saved, enemies[scene])
            self.assertFalse([n for n, c in created.items() if "cover" in c.get("illusion.Tags", {}).get("values", [])])
            self.assertIn("illusion.DayNightCycle", created["Sky"])
        outpost = {params["name"]: params["components"] for params in self.created_in(make_scene.OUTPOST_SCENE)}
        self.assertTrue(17.0 <= outpost["Sky"]["illusion.SkyAtmosphere"]["timeOfDay"] < 18.0)
        self.assertFalse([n for n, c in outpost.items() if "illusion.Persistent" in c])
        # The player prefab: the Player and its cameras move into the next mission and saved games hold them.
        prefab = {params["name"]: params["components"] for params in self.created_in(make_scene.PLAYER_PREFAB)}
        kept = ["Player", "Shoulder Camera", "Aim Camera", "Camera"]
        self.assertEqual([n for n, c in prefab.items() if "illusion.Persistent" in c], kept)
        self.assertEqual([n for n, c in prefab.items() if "illusion.Saved" in c], kept)
        self.assertEqual(prefab["Player"]["illusion.Tags"]["values"][0], "player")
        self.assertNotIn("target", outpost["Guide"]["illusion.LookAt"])
        facility = {params["name"]: params["components"] for params in self.created_in(make_scene.FACILITY_SCENE)}
        self.assertTrue(facility["Sky"]["illusion.SkyAtmosphere"]["timeOfDay"] >= 21.0)
        self.assertFalse([n for n, c in facility.items() if "illusion.Persistent" in c])
        lights = [n for n, c in facility.items() if "illusion.LightAnimator" in c]
        self.assertEqual(lights[:len(make_scene.FLOODLIGHTS) + 1],
                         [name for name, _ in make_scene.FLOODLIGHTS] + ["Hangar Beacon"])
        self.assertTrue(all(name.startswith("Chimney") for name in lights[len(make_scene.FLOODLIGHTS) + 1:]))
        # Both levels expose and grade their image, and are drawn with the kit (colliders are not drawn).
        for scene in (outpost, facility):
            self.assertTrue(scene["Camera Look"]["illusion.PostEffects"]["autoExposure"])
            self.assertNotIn("illusion.MeshRenderer", scene["Ground"])
            self.assertTrue(scene["Terrain"]["illusion.MeshRenderer"]["mesh"].startswith(make_kit.KIT))
        self.assertIn("Forest Near", outpost)
        self.assertIn("Forest Far", outpost)
        for name, _ in make_scene.FLOODLIGHTS:
            self.assertTrue(facility[name]["illusion.LightAnimator"]["followDayNight"], name)
        # Every chimney on the skyline has its warning light (the clustered renderer has no small light limit).
        self.assertEqual(len([n for n in lights if n.startswith("Chimney")]), 3)
        self.assertEqual(len([n for n, c in facility.items() if "illusion.DirectionalLight" in c]), 2)
        marks = [c["illusion.Decal"] for c in facility.values() if "illusion.Decal" in c]
        self.assertTrue(any(d["material"] == make_scene.MARKS_MATERIAL and d["variant"] == 0 for d in marks))
        self.assertTrue(any(n.startswith("Grass ") for n in outpost))
        settings = json.loads((PROJECT / "settings" / "physics.json").read_text(encoding="utf-8"))
        self.assertEqual(settings["value"]["layerNames"][make_scene.TRIGGER_LAYER], "Triggers")

    def tagged(self, tag, created=None):
        return [p for p in (created or self.created)
                if tag in p["components"].get("illusion.Tags", {}).get("values", [])]

    def test_every_enemy_kind_has_entities_tagged_with_its_name_and_the_cover_points_are_tagged(self):
        enemies = json.loads((PROJECT / "assets" / "data" / "enemies.json").read_text(encoding="utf-8"))
        self.assertEqual((enemies["format"], enemies["version"]), ("shooter.enemies", 1))
        for enemy in enemies["enemies"]:
            self.assertTrue(self.tagged(enemy["name"]), enemy["name"])
        for scene in self.scenes:
            for enemy in enemies["enemies"]:
                self.check_enemies(enemy, self.tagged(enemy["name"], self.created_in(scene)), self.created_in(scene))
        covers = self.tagged("cover")
        self.assertEqual([p["name"] for p in covers], [f"Cover Point {i}" for i in range(len(make_scene.COVER_POINTS))])

    def check_enemies(self, enemy, soldiers, created):
        """Checks what @p soldiers, the enemies of kind @p enemy in a scene of @p created, need."""
        for soldier in soldiers:
            components = soldier["components"]
            for needed in ("illusion.NavAgent", "illusion.AiPerception", "illusion.BehaviorAgent",
                           "illusion.Animator", "illusion.CharacterController"):
                self.assertIn(needed, components)
            # The mech dies in a sequence of its graph, the others into their ragdoll.
            self.assertEqual("illusion.Ragdoll" in components, enemy["brain"] != "mech", enemy["name"])
            agent_type = components["illusion.NavAgent"].get("agentType", 0)
            surfaces = [p for p in created if "illusion.NavMeshSurface" in p["components"] and
                        p["components"]["illusion.NavMeshSurface"].get("agentType", 0) == agent_type]
            self.assertEqual(len(surfaces), 1, enemy["name"])
            perception = components["illusion.AiPerception"]
            tree = json.loads(asset_path(components["illusion.BehaviorAgent"]["tree"]).read_text(encoding="utf-8"))
            keys = {key["name"] for key in tree["blackboard"]}
            self.assertIn(perception["targetKey"], keys)
            self.assertIn(perception["positionKey"], keys)
            for override in components["illusion.BehaviorAgent"]["blackboard"]:
                self.assertIn(override["key"], keys)

    def test_characters_and_ragdolls_are_on_layers_that_do_not_collide(self):
        settings = [c["params"] for c in make_scene.commands if c["call"] == "project.settings_set"]
        self.assertEqual([s["type"] for s in settings], ["illusion.PhysicsSettings", "illusion.RenderSettings"])
        self.assertTrue(settings[1]["value"]["temporalAntiAliasing"])
        matrix = settings[0]["value"]["collisionMatrix"]
        character, ragdoll = make_scene.CHARACTER_LAYER, make_scene.RAGDOLL_LAYER
        self.assertFalse((matrix[character] >> ragdoll) & 1)
        self.assertFalse((matrix[ragdoll] >> character) & 1)
        self.assertTrue((matrix[ragdoll] >> 0) & 1)
        for params in self.created:
            components = params["components"]
            if "illusion.CharacterController" in components:
                self.assertEqual(components["illusion.CharacterController"]["layer"], character, params["name"])
            if "illusion.Ragdoll" in components:
                self.assertEqual(components["illusion.Ragdoll"]["layer"], ragdoll, params["name"])
        committed = json.loads((PROJECT / "settings" / "physics.json").read_text(encoding="utf-8"))
        self.assertEqual(committed["value"]["collisionMatrix"], matrix)

    def test_the_navmeshes_are_baked_before_the_enemies_are_made(self):
        bakes = [i for i, c in enumerate(make_scene.commands) if c["call"] == "nav.bake"]
        self.assertEqual([make_scene.commands[i]["params"]["path"] for i in bakes],
                         [make_scene.RANGE_NAVMESH, make_scene.MECH_NAVMESH, make_scene.OUTPOST_NAVMESH,
                          make_scene.FACILITY_NAVMESH, make_scene.FACILITY_MECH_NAVMESH])
        for name, _, _, _ in make_scene.OUTPOST_SOLDIERS:
            made = next(i for i, c in enumerate(make_scene.commands)
                        if c["call"] == "entity.create" and c["params"]["name"] == name)
            self.assertLess(bakes[2], made)
        for name in [name for name, _, _, _ in make_scene.FACILITY_SOLDIERS] + ["Facility Mech"]:
            made = next(i for i, c in enumerate(make_scene.commands)
                        if c["call"] == "entity.create" and c["params"]["name"] == name)
            self.assertLess(bakes[4], made)
        for path in (make_scene.OUTPOST_NAVMESH, make_scene.FACILITY_NAVMESH, make_scene.FACILITY_MECH_NAVMESH):
            self.assertTrue(asset_path(path).is_file(), path)
        for name in ("Soldier", "Mech", "Creature"):
            made = next(i for i, c in enumerate(make_scene.commands)
                        if c["call"] == "entity.create" and c["params"]["name"] == name)
            self.assertLess(bakes[0], made)
        mech = next(i for i, c in enumerate(make_scene.commands)
                    if c["call"] == "entity.create" and c["params"]["name"] == "Mech")
        self.assertLess(bakes[1], mech)
        self.assertTrue(asset_path(make_scene.RANGE_NAVMESH).is_file())
        self.assertTrue(asset_path(make_scene.MECH_NAVMESH).is_file())

    def test_every_text_of_the_scene_and_of_dialogue_json_is_in_both_string_tables(self):
        english = json.loads((PROJECT / "assets" / "locales" / "en.json").read_text(encoding="utf-8"))["strings"]
        turkish = json.loads((PROJECT / "assets" / "locales" / "tr.json").read_text(encoding="utf-8"))["strings"]
        self.assertEqual(set(english), set(turkish))
        keys = {p["components"]["illusion.UiText"]["key"] for p in self.created
                if p["components"].get("illusion.UiText", {}).get("key")}
        dialogue = json.loads((PROJECT / "assets" / "data" / "dialogue.json").read_text(encoding="utf-8"))
        for conversation in dialogue["conversations"]:
            for line in conversation["lines"]:
                keys |= {line["speaker"], line["text"]}
        missions = json.loads((PROJECT / "assets" / "data" / "missions.json").read_text(encoding="utf-8"))
        for mission in missions["missions"]:
            keys |= {mission["title"]} | {objective["text"] for objective in mission["objectives"]}
        # What the module shows by itself (MissionRun.cpp).
        keys |= {"shooter.mission.checkpoint", "shooter.mission.complete", "shooter.mission.down",
                 "shooter.objective.done", "shooter.marker.distance"}
        self.assertEqual(keys - set(english), set())
        for key in english:
            self.assertTrue(key.startswith("shooter."), key)
            self.assertNotIn("'", english[key], key)

    def test_the_targets_are_tagged_and_the_player_moves_by_the_module_not_by_action_names(self):
        tagged = [p["name"] for p in self.created if "target" in p["components"].get("illusion.Tags", {}).get("values", [])]
        self.assertEqual(tagged, [name for name, _, _ in make_scene.TARGETS])
        for params in self.created:
            tags = params["components"].get("illusion.Tags")
            if tags:
                self.assertEqual(len(tags["values"]), 4)
        player = next(p for p in self.created if p["name"] == "Player")
        movement = player["components"]["illusion.CharacterMovement"]
        self.assertFalse([key for key in movement if key.endswith("Action")])
        self.assertEqual((movement["walkSpeed"], movement["runSpeed"], movement["crouchSpeed"]),
                         (make_assets.WALK_SPEED, make_assets.RUN_SPEED, make_assets.CROUCH_SPEED))

    def test_every_asset_the_scene_names_exists(self):
        materials = {c["params"]["path"] for c in make_scene.commands if c["call"] == "material.create"}
        for params in self.created:
            for component in params["components"].values():
                for key in ("mesh", "material", "skeleton", "graph", "tree", "profile", "font"):
                    value = component.get(key)
                    if isinstance(value, str) and value.startswith("assets:/"):
                        if value in materials:
                            continue
                        self.assertTrue(asset_path(value).is_file(), value)


class DataTest(unittest.TestCase):
    def test_the_manifest_is_a_pack_for_the_shared_fetcher_whose_folder_is_ignored(self):
        pack = fetch_assets.load_manifest(PROJECT / "assets" / "manifest.json")
        self.assertEqual(pack.name, "shooter")
        self.assertEqual(pack.root, (PROJECT / "assets" / "external").resolve())
        self.assertIn("assets/external/", (PROJECT / ".gitignore").read_text(encoding="utf-8").splitlines())

    def test_the_autoplay_tracks_are_in_frame_order_within_their_steps_and_hold_only_input(self):
        tracks = sorted((PROJECT / "assets" / "data" / "autoplay").glob("*.json"))
        self.assertEqual([t.name for t in tracks], ["creature_lost.json", "creature_won.json", "facility.json",
                                                    "fight_lost.json", "fight_won.json", "mech_lost.json",
                                                    "mech_won.json", "outpost.json", "outpost_death.json", "range.json",
                                                    "talk.json"])
        for path in tracks:
            track = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual((track["format"], track["version"]), ("shooter.autoplay", 1))
            frames = [event["frame"] for event in track["events"]]
            self.assertEqual(frames, sorted(frames), path.name)
            self.assertLess(frames[-1], track["steps"])
            for event in track["events"]:
                self.assertEqual(set(event), {"frame", "inject"})
                self.assertTrue(set(event["inject"]) <= {"keys", "mouseButtons", "mousePosition"}, event)


class MapAssetsTest(unittest.TestCase):
    def test_the_committed_mapping_names_placeholders_that_exist_and_graph_states_they_have(self):
        mapping = map_assets.load_mapping(PROJECT / "assets" / "mapping.json")
        for key, field in (("models", "placeholder"), ("materials", "placeholder"), ("graphs", "placeholder"),
                           ("sockets", "model"), ("props", "scene")):
            for entry in mapping.get(key, []):
                self.assertTrue((PROJECT / "assets" / entry[field]).is_file(), entry[field])
        with tempfile.TemporaryDirectory() as folder:
            for graph in mapping["graphs"]:
                placeholder = json.loads((PROJECT / "assets" / graph["placeholder"]).read_text(encoding="utf-8"))
                # Without the pack every state keeps its placeholder clips.
                self.assertEqual(map_assets.mapped_graph(placeholder, graph["clips"], Path(folder), lambda _: None),
                                 placeholder)

    def test_the_override_folder_is_copied_into_the_pack_folder_once(self):
        with tempfile.TemporaryDirectory() as folder:
            override, external = Path(folder) / "override", Path(folder) / "external"
            (override / "shooter" / "weapons").mkdir(parents=True)
            (override / "shooter" / "weapons" / "rifle.glb").write_bytes(b"rifle")
            (override / "other").mkdir()
            (override / "other" / "tree.glb").write_bytes(b"tree")
            self.assertEqual(map_assets.copy_override(override, external, lambda _: None), 1)
            self.assertEqual((external / "weapons" / "rifle.glb").read_bytes(), b"rifle")
            self.assertFalse((external / "tree.glb").exists())
            self.assertEqual(map_assets.copy_override(override, external, lambda _: None), 0)
            (override / "shooter" / "weapons" / "rifle.glb").write_bytes(b"rifle 2")
            self.assertEqual(map_assets.copy_override(override, external, lambda _: None), 1)
            self.assertEqual((external / "weapons" / "rifle.glb").read_bytes(), b"rifle 2")

    def test_graph_states_whose_clips_are_there_play_them_and_the_others_keep_their_placeholders(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = Path(folder)
            (assets / "animations").mkdir()
            shutil.copy(PROJECT / "assets" / "animations" / "player.animgraph", assets / "animations")
            (assets / "external" / "clips").mkdir(parents=True)
            (assets / "external" / "clips" / "ual.glb").write_bytes(b"glb")
            mapping = {"format": "shooter.mapping", "version": 1, "graphs": [{
                "placeholder": "animations/player.animgraph", "asset": "mapped/player.animgraph",
                "clips": {"base/locomotion": ["clips/ual.glb#animation/Idle", "clips/ual.glb#animation/Walk",
                                              "clips/ual.glb#animation/Jog"],
                          "base/roll": "clips/missing.fbx#animation/mixamo.com"}}]}
            report = map_assets.prepare(assets, mapping, log=lambda _: None)
            self.assertEqual(report, {"present": ["graphs/0 mapped/player.animgraph"], "missing": []})
            graph = json.loads((assets / "external" / "mapped" / "player.animgraph").read_text(encoding="utf-8"))
            states = {state["name"]: state for layer in graph["layers"] for state in layer["states"]}
            self.assertEqual([p["clip"] for p in states["locomotion"]["blend1d"]["points"]],
                             ["assets:/external/clips/ual.glb#animation/Idle",
                              "assets:/external/clips/ual.glb#animation/Walk",
                              "assets:/external/clips/ual.glb#animation/Jog"])
            self.assertEqual(states["roll"]["clip"], "assets:/animations/mannequin.gltf#animation/roll")
            layers = {layer["name"]: layer for layer in graph["layers"]}
            self.assertEqual(layers["aim"]["blend"], "Additive")
            # Blends change the layers of a mapped graph only.
            mapping["graphs"][0]["blends"] = {"aim": "Override"}
            map_assets.prepare(assets, mapping, log=lambda _: None)
            graph = json.loads((assets / "external" / "mapped" / "player.animgraph").read_text(encoding="utf-8"))
            self.assertEqual({layer["name"]: layer["blend"] for layer in graph["layers"] if "blend" in layer},
                             {"aim": "Override", "reaction": "Additive"})
            placeholder = json.loads((assets / "animations" / "player.animgraph").read_text(encoding="utf-8"))
            self.assertEqual(map_assets.mapped_graph(placeholder, {}, assets / "external", lambda _: None,
                                                     {"aim": "Override"}), placeholder)
            with self.assertRaises(map_assets.MappingError):
                map_assets.mapped_graph(placeholder, {}, assets / "external", lambda _: None, {"legs": "Override"})
            del mapping["graphs"][0]["blends"]
            # A state the graph lacks, or a clip count its blend does not have, is an error.
            for clips in ({"base/swim": "clips/ual.glb#animation/Swim"},
                          {"base/locomotion": "clips/ual.glb#animation/Idle"}):
                mapping["graphs"][0]["clips"] = clips
                with self.assertRaises(map_assets.MappingError):
                    map_assets.prepare(assets, mapping, log=lambda _: None)

    def test_the_props_scene_holds_the_items_whose_model_is_there_under_its_root(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = Path(folder)
            (assets / "external" / "props").mkdir(parents=True)
            # Two primitives on a node scaled to centimetres under a turned root, as exporters write them.
            (assets / "external" / "props" / "stump.glb").write_bytes(glb_model(
                [{"name": "Root", "rotation": [-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)], "children": [1]},
                 {"name": "Stump", "mesh": 0, "scale": [0.01, 0.01, 0.01]}], primitives=2, materials=[0, 1]))
            mapping = {"format": "shooter.mapping", "version": 1, "props": [{
                "scene": "scenes/outpost.scene", "asset": "mapped/outpost_props.scene",
                "items": [{"name": "Stump", "model": "props/stump.glb", "position": [3, 0, -2],
                           "rotation": [0, 90, 0], "scale": 2, "lodBias": {"1": 0.0}},
                          {"name": "Tree", "model": "props/tree.glb"}]}]}
            map_assets.prepare(assets, mapping, log=lambda _: None)
            scene = json.loads((assets / "external" / "mapped" / "outpost_props.scene").read_text(encoding="utf-8"))
            self.assertEqual((scene["format"], scene["version"]), ("illusion.scene", 2))
            names = [e["components"]["illusion.Name"]["value"] for e in scene["entities"]]
            self.assertEqual(names, [map_assets.PROPS_ROOT, "Stump", "Stump 1"])
            stump = scene["entities"][1]["components"]
            self.assertEqual(stump["illusion.Hierarchy"]["parent"], scene["entities"][0]["id"])
            self.assertEqual(stump["illusion.MeshRenderer"]["mesh"], "assets:/external/props/stump.glb#mesh/0")
            self.assertEqual(scene["entities"][2]["components"]["illusion.MeshRenderer"]["submesh"], 1)
            # The item's lodBias keeps full detail on the primitive of glTF material 1 (leaf cards) only.
            self.assertEqual(stump["illusion.MeshRenderer"]["lodBias"], 1.0)
            self.assertEqual(scene["entities"][2]["components"]["illusion.MeshRenderer"]["lodBias"], 0.0)
            for got, wanted in zip(stump["illusion.LocalTransform"]["scale"], [0.02, 0.02, 0.02]):
                self.assertAlmostEqual(got, wanted, places=6)
            # The item's quarter turn about +y after the root's quarter turn about -x.
            turn = map_assets.multiply(map_assets.compose([0, 0, 0], [0.0, math.sqrt(0.5), 0.0, math.sqrt(0.5)],
                                                          [1, 1, 1]),
                                       map_assets.compose([0, 0, 0], [-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)],
                                                          [1, 1, 1]))
            _, wanted, _ = map_assets.decompose(turn)
            for got, value in zip(stump["illusion.LocalTransform"]["rotation"], wanted):
                self.assertAlmostEqual(got, value, places=6)
            self.assertEqual(stump["illusion.LocalTransform"]["position"], [3.0, 0.0, -2.0])
            # Without any of its models the scene is not written, and an old one goes.
            (assets / "external" / "props" / "stump.glb").unlink()
            map_assets.prepare(assets, mapping, log=lambda _: None)
            self.assertFalse((assets / "external" / "mapped" / "outpost_props.scene").exists())

    def test_scattered_props_are_deterministic_spaced_outside_their_avoided_areas_and_on_the_terrain(self):
        scatter = {"name": "Rock", "model": "props/rock.glb", "count": 30, "seed": 4, "area": [-80, -80, 80, 80],
                   "avoid": [[-20, -20, 20, 20]], "spacing": 6.0, "scale": [1.0, 2.0], "terrain": "outpost",
                   "sink": 0.1}
        items = map_assets.scatter_items(scatter)
        self.assertEqual(items, map_assets.scatter_items(scatter))
        self.assertEqual(len(items), 30)
        self.assertEqual(items[0]["name"], "Rock 0")
        for item in items:
            x, y, z = item["position"]
            self.assertFalse(-20 <= x <= 20 and -20 <= z <= 20)
            self.assertAlmostEqual(y, make_kit.OUTPOST_TERRAIN.height(x, z) - 0.1, places=2)
            self.assertTrue(1.0 <= item["scale"] <= 2.0)
        for i, a in enumerate(items):
            for b in items[i + 1:]:
                self.assertGreaterEqual(math.dist(a["position"][::2], b["position"][::2]), 6.0 - 1e-3)

    def test_a_part_is_baked_rigid_in_the_space_of_its_joint_with_the_inverse_bind_matrix(self):
        with tempfile.TemporaryDirectory() as folder:
            external = Path(folder)
            # A skin whose joint "neck" was bound 1.5 m up: the part's vertices come out 1.5 m lower.
            nodes = [{"name": "hips", "children": [1]}, {"name": "neck", "translation": [0, 1.5, 0]},
                     {"name": "Body", "mesh": 0, "skin": 0}, {"name": "Helmet", "mesh": 1, "skin": 0}]
            inverse = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1.5, 0, 1]
            (external / "hero.glb").write_bytes(glb_model(nodes, meshes=2, skin=([0, 1], inverse)))
            model = {"asset": "hero.glb", "skin": 0}
            part = {"sourceMesh": 1, "asset": "mapped/helmet.gltf", "joint": "neck"}
            self.assertTrue(map_assets.bake_part(model, part, external))
            baked = map_assets.Model(external / "mapped" / "helmet.gltf")
            positions = baked.accessor(baked.document["meshes"][0]["primitives"][0]["attributes"]["POSITION"])
            self.assertEqual(positions[0], (0.0, -1.5, 0.0))
            self.assertEqual(positions[1], (1.0, -1.5, 0.0))
            with self.assertRaises(map_assets.MappingError):
                map_assets.bake_part(model, dict(part, joint="tail"), external)
            self.assertFalse(map_assets.bake_part(dict(model, asset="missing.glb"), part, external))

    def test_a_textured_material_is_written_only_when_all_its_textures_are_there(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = Path(folder)
            (assets / "external" / "tex").mkdir(parents=True)
            (assets / "external" / "tex" / "wood_diff.jpg").write_bytes(b"jpg")
            entry = {"placeholder": "materials/wood.material", "asset": "mapped/wood.material",
                     "textures": {"baseColor": "tex/wood_diff.jpg", "normal": "tex/wood_nor.jpg"},
                     "values": {"roughnessFactor": 0.7}}
            mapping = {"format": "shooter.mapping", "version": 1, "materials": [entry]}
            map_assets.prepare(assets, mapping, log=lambda _: None)
            self.assertFalse((assets / "external" / "mapped" / "wood.material").exists())
            (assets / "external" / "tex" / "wood_nor.jpg").write_bytes(b"jpg")
            map_assets.prepare(assets, mapping, log=lambda _: None)
            material = json.loads((assets / "external" / "mapped" / "wood.material").read_text(encoding="utf-8"))
            self.assertEqual(material["textures"]["baseColor"], "assets:/external/tex/wood_diff.jpg")
            self.assertEqual(material["textures"]["normal"], "assets:/external/tex/wood_nor.jpg")
            self.assertEqual(material["textures"]["occlusion"], "")
            self.assertEqual(material["material"]["roughnessFactor"], 0.7)

    def test_a_model_material_is_its_gltf_material_with_the_base_colour_scaled_and_its_images_copied_out(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = Path(folder)
            image = b"PNG fake"
            document = {"asset": {"version": "2.0"}, "buffers": [{"byteLength": len(image)}],
                        "bufferViews": [{"buffer": 0, "byteLength": len(image)}],
                        "images": [{"bufferView": 0, "mimeType": "image/png"}], "textures": [{"source": 0}],
                        "materials": [{"name": "Body", "doubleSided": True, "alphaMode": "MASK",
                                       "pbrMetallicRoughness": {"baseColorFactor": [0.5, 0.25, 0.5, 1.0],
                                                                "baseColorTexture": {"index": 0},
                                                                "metallicFactor": 0.0},
                                       "occlusionTexture": {"index": 0, "strength": 0.5}}]}
            text = json.dumps(document).encode()
            text += b" " * (-len(text) % 4)
            binary = image + b"\0" * (-len(image) % 4)
            glb = (b"glTF" + (2).to_bytes(4, "little") + (28 + len(text) + len(binary)).to_bytes(4, "little") +
                   len(text).to_bytes(4, "little") + b"JSON" + text + len(binary).to_bytes(4, "little") + b"BIN\0" +
                   binary)
            (assets / "external" / "characters").mkdir(parents=True)
            (assets / "external" / "characters" / "hero.glb").write_bytes(glb)
            mapping = {"format": "shooter.mapping", "version": 1, "models": [{
                "placeholder": "models/player.gltf", "asset": "characters/hero.glb",
                "material": "mapped/hero.material",
                "materialFrom": {"baseColorScale": 2.0, "baseColorTint": [1.0, 2.0, 0.5], "normalScale": 1.5}}]}
            map_assets.prepare(assets, mapping, log=lambda _: None)
            material = json.loads((assets / "external" / "mapped" / "hero.material").read_text(encoding="utf-8"))
            self.assertEqual(material["material"]["baseColorFactor"], [1.0, 1.0, 0.5, 1.0])
            self.assertEqual(material["material"]["normalScale"], 1.5)
            self.assertEqual((material["material"]["alphaMode"], material["material"]["doubleSided"]), ("Mask", True))
            self.assertEqual(material["material"]["occlusionStrength"], 0.5)
            self.assertEqual(material["textures"]["baseColor"], "assets:/external/mapped/hero_0.png")
            self.assertEqual(material["textures"]["occlusion"], "assets:/external/mapped/hero_0.png")
            self.assertEqual(material["textures"]["normal"], "")
            self.assertEqual((assets / "external" / "mapped" / "hero_0.png").read_bytes(), image)
            # Without the model nothing is written.
            mapping["models"][0]["material"] = "mapped/other.material"
            (assets / "external" / "characters" / "hero.glb").unlink()
            map_assets.prepare(assets, mapping, log=lambda _: None)
            self.assertFalse((assets / "external" / "mapped" / "other.material").exists())

    def test_paths_outside_the_pack_folder_and_malformed_mappings_are_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "mapping.json"
            for document in ({"format": "shooter.mapping", "version": 2},
                             {"format": "shooter.mapping", "version": 1,
                              "graphs": [{"placeholder": "a.animgraph", "asset": "../b.animgraph"}]},
                             {"format": "shooter.mapping", "version": 1,
                              "props": [{"scene": "s.scene", "asset": "p.scene", "items": [{"name": "X",
                                                                                          "model": "C:/x.glb"}]}]},
                             {"format": "shooter.mapping", "version": 1,
                              "models": [{"placeholder": "m.gltf", "asset": "m.glb", "material": "m.material",
                                          "materialFrom": {"baseColorScale": 0}}]},
                             {"format": "shooter.mapping", "version": 1,
                              "models": [{"placeholder": "m.gltf", "asset": "m.glb", "material": "m.material",
                                          "materialFrom": {"baseColorTint": [1.0, 1.0]}}]}):
                path.write_text(json.dumps(document), encoding="utf-8")
                with self.assertRaises(map_assets.MappingError):
                    map_assets.load_mapping(path)



class MakeKitTest(unittest.TestCase):
    def test_every_piece_and_slot_has_tangents_and_metre_uvs_and_the_terrain_is_flat_where_the_levels_play(self):
        document = json.loads((PROJECT / "assets" / "models" / "kit.gltf").read_text(encoding="utf-8"))
        names = [node["name"] for node in document["nodes"]]
        self.assertEqual(len(names), len(set(names)))
        for mesh in document["meshes"]:
            self.assertEqual(set(mesh["primitives"][0]["attributes"]), {"POSITION", "NORMAL", "TANGENT", "TEXCOORD_0"})
        for name in ("terrain_outpost.soil", "terrain_outpost.grass", "terrain_facility.asphalt", "barracks.roof",
                     "watchtower.bark", "hangar.cladding", "pine_0.foliage"):
            self.assertIn(name, names)
        for terrain, (centre, half) in ((make_kit.OUTPOST_TERRAIN, make_scene.OUTPOST_GROUND),
                                        (make_kit.FACILITY_TERRAIN, make_scene.FACILITY_GROUND)):
            for fx in (-1.0, 0.0, 1.0):
                for fz in (-1.0, 0.0, 1.0):
                    self.assertEqual(terrain.height(centre[0] + fx * half[0], centre[1] + fz * half[1]), 0.0)
            self.assertGreater(terrain.height(centre[0], centre[1] + half[1] + 120.0), 1.0)

    def test_a_bevelled_box_is_closed_and_its_faces_point_outwards(self):
        mesh = make_kit.Mesh()
        mesh.box((-1.0, 0.5, -1.0), (1.0, 2.5, 1.0), bevel=0.1)
        centre = (0.0, 1.5, 0.0)
        for t in range(0, len(mesh.indices), 3):
            a, b, c = (mesh.positions[i] for i in mesh.indices[t:t + 3])
            normal = make_kit.cross(make_kit.sub(b, a), make_kit.sub(c, a))
            self.assertGreater(make_kit.dot(normal, make_kit.sub(a, centre)), 0.0)
        self.assertEqual(len(mesh.indices) // 3, 6 * 2 + 12 * 2 + 8)

    def test_the_committed_kit_is_what_the_script_writes(self):
        with tempfile.TemporaryDirectory() as folder:
            make_kit.write_kit(Path(folder) / "kit.gltf")
            for name in ("kit.gltf", "kit.bin"):
                self.assertEqual((Path(folder) / name).read_bytes(),
                                 (PROJECT / "assets" / "models" / name).read_bytes(),
                                 f"{name} is out of date: run tools/make_kit.py")

if __name__ == "__main__":
    unittest.main()
