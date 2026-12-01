"""Tests of the shooter's asset tools and data; run by CI (Format job):

    python -m unittest discover -s samples/shooter/tools -p "test_*.py"
"""

import json
import math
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
            make_assets.write_player_graph(root / "player.animgraph")
            for written, committed in (("player.gltf", "models/player.gltf"), ("player.bin", "models/player.bin"),
                                       ("mannequin.gltf", "animations/mannequin.gltf"),
                                       ("mannequin.bin", "animations/mannequin.bin"),
                                       ("player.animgraph", "animations/player.animgraph")):
                self.assertEqual((root / written).read_bytes(), (PROJECT / "assets" / committed).read_bytes(),
                                 f"{committed} is out of date: run tools/make_assets.py")

    def test_the_gltf_files_reference_their_buffer_and_only_the_mannequin_has_clips(self):
        for path in (make_assets.PLAYER_MODEL, make_assets.MANNEQUIN_MODEL):
            document = json.loads(asset_path(path).read_text(encoding="utf-8"))
            buffer = asset_path(path).parent / document["buffers"][0]["uri"]
            self.assertEqual(buffer.stat().st_size, document["buffers"][0]["byteLength"])
            self.assertEqual(len(document["skins"][0]["joints"]), len(make_assets.NAMES))
        player = json.loads(asset_path(make_assets.PLAYER_MODEL).read_text(encoding="utf-8"))
        mannequin = json.loads(asset_path(make_assets.MANNEQUIN_MODEL).read_text(encoding="utf-8"))
        self.assertNotIn("animations", player)
        self.assertEqual([a["name"] for a in mannequin["animations"]], list(make_assets.CLIPS))

    def test_the_graph_plays_only_clips_the_mannequin_has_and_masks_the_aim_layer_to_the_upper_body(self):
        graph = json.loads(asset_path(make_assets.PLAYER_GRAPH).read_text(encoding="utf-8"))
        clips = set()
        for layer in graph["layers"]:
            for state in layer["states"]:
                if "clip" in state:
                    clips.add(state["clip"])
                for point in state.get("blend1d", {}).get("points", []):
                    clips.add(point["clip"])
        prefix = f"{make_assets.MANNEQUIN_MODEL}#animation/"
        self.assertEqual({clip[len(prefix):] for clip in clips if clip.startswith(prefix)}, set(make_assets.CLIPS))
        self.assertEqual(len(clips), len(make_assets.CLIPS))
        aim = graph["layers"][1]
        self.assertEqual(aim["blend"], "Additive")
        self.assertEqual(aim["mask"], [{"joint": "spine", "weight": 1}])
        parameters = {p["name"] for p in graph["parameters"]}
        self.assertEqual(parameters, {"speed", "crouch", "roll", "aim"})


class MakeSceneTest(unittest.TestCase):
    def setUp(self):
        make_scene.commands.clear()
        make_scene.build()
        self.created = [c["params"] for c in make_scene.commands if c["call"] == "entity.create"]

    def test_the_committed_build_transcript_is_what_the_script_writes(self):
        lines = (PROJECT / "build.jsonl").read_text(encoding="utf-8").splitlines()
        self.assertEqual([json.loads(line) for line in lines[1:]], make_scene.commands,
                         "build.jsonl is out of date: run tools/make_scene.py and replay it")

    def test_the_scene_starts_empty_saves_once_and_creates_parents_first(self):
        self.assertEqual(make_scene.commands[0]["call"], "scene.new")
        saves = [c for c in make_scene.commands if c["call"].startswith("scene.save")]
        self.assertEqual(saves, [make_scene.commands[-1]])
        self.assertEqual(saves[0]["params"]["path"], make_scene.RANGE_SCENE)
        paths = set()
        for params in self.created:
            parent = params.get("parent", "")
            if parent:
                self.assertIn(parent, paths)
            paths.add(f"{parent}/{params['name']}")

    def test_names_are_unique_and_the_module_finds_every_entity_it_needs(self):
        names = [params["name"] for params in self.created]
        self.assertEqual(len(names), len(set(names)))
        weapons = json.loads((PROJECT / "assets" / "data" / "weapons.json").read_text(encoding="utf-8"))
        needed = {"Player", "Body", "Shoulder Camera", "Aim Camera", "Camera"}
        needed |= {weapon["name"] for weapon in weapons["weapons"]}
        self.assertEqual(needed - set(names), set())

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
                for key in ("mesh", "material", "skeleton", "graph"):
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

    def test_the_autoplay_track_is_in_frame_order_within_its_steps_and_holds_only_input(self):
        track = json.loads((PROJECT / "assets" / "data" / "autoplay" / "range.json").read_text(encoding="utf-8"))
        self.assertEqual((track["format"], track["version"]), ("shooter.autoplay", 1))
        frames = [event["frame"] for event in track["events"]]
        self.assertEqual(frames, sorted(frames))
        self.assertLess(frames[-1], track["steps"])
        for event in track["events"]:
            self.assertEqual(set(event), {"frame", "inject"})
            self.assertTrue(set(event["inject"]) <= {"keys", "mouseButtons", "mousePosition"}, event)


if __name__ == "__main__":
    unittest.main()
