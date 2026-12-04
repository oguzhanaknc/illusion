# How the shooter is built

This walkthrough takes you from an empty project to the main pieces of `samples/shooter`, the third-person
shooter demo ([ADR 0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md)):
the scenes that a command replay builds, the player and its camera, the weapons and the hit volumes, the
soldiers that see, hear and take cover, the missions with their checkpoints and saved games, the menus and
the rebinding screen, the effects, the real art that replaces the placeholders, and the export. Every code
block is taken from the repository, so you can find it there; the pages of the [manual](../manual/editor/shooter.md)
explain each piece in full and are linked instead of repeated.

Nothing here needs a download: the game is complete with the placeholders that the tools generate. You need
a Release build of illusion and Python 3.

## 1. What you build

- Two missions played in a row, the outpost at sunset and the facility at night, behind a main menu.
- A player on `CharacterMovement` with an over-the-shoulder camera, two weapons, health, a roll and a ragdoll.
- Three kinds of enemy (a soldier, a heavy mech, a melee creature) and a friendly NPC with subtitled lines.
- Objectives, markers and checkpoints, a HUD, a pause menu, settings with rebinding, three save slots.
- Presentation: muzzle flashes, tracers, impacts, bullet holes, sounds and music.

## 2. Run it first

Generate the placeholders and the scene script once; they are committed, so this only matters when you change
a tool:

```bash
python samples/shooter/tools/make_assets.py   # the placeholders: figures, graphs, trees, sounds
python samples/shooter/tools/make_kit.py      # the level kit and the sign atlas
python samples/shooter/tools/make_scene.py    # writes build.jsonl
```

Open the project, build its module with **Modules → Build Modules** and press **Play**:

```bash
illusion_editor --project samples/shooter
```

The game starts in `assets/scenes/menu.scene`; **New game** loads the outpost. The controls are in the
[Shooter Project](../manual/editor/shooter.md#running-it) page.

## 3. The project and the scenes

`project.illusion` names the startup scene (`assets:/scenes/menu.scene`) and nothing else: the game module is
built by the `illusion_add_module` of `samples/shooter/modules/shooter/CMakeLists.txt`. The scenes are not
edited by hand. `tools/make_scene.py` writes `build.jsonl`, a list of [Editor commands](../manual/editor/automation.md)
(`scene.new`, `entity.create`, `component.set`, `nav.bake`, `scene.save_as`, ...), and replaying it builds every
scene, the player prefab and the navmeshes:

```bash
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
```

Each line is one command, so a level is plain data you can read and diff. Two of them show the pattern: a
level has no player of its own, only a `PlayerSpawn` that makes the player from a prefab when the level is played
on its own, and a `NavMeshSurface` that `nav.bake` turns into a `.navmesh` file:

```json
{"call": "entity.create", "params": {"name": "Player Start", "components": {"illusion.Transform": {"position": [0.0, 0.0, 22.0]}, "illusion.PlayerSpawn": {"prefab": "assets:/prefabs/player.scene", "tag": "player"}}}}
{"call": "entity.create", "params": {"name": "Range Navigation", "components": {"illusion.Transform": {"position": [0.0, 1.0, -14.0]}, "illusion.NavMeshSurface": {"size": [23.5, 6.0, 52.0], "agentRadius": 0.4, "agentHeight": 1.8, "build": {"cellSize": 0.25}}}}}
```

See [scene editing](../manual/editor/scene-editing.md), [player spawns](../manual/runtime.md#player-spawns) and
[navigation](../manual/navigation.md).

## 4. The player and the camera rig

The player is an Entity with a `CharacterController` and a `CharacterMovement` that has no action names: the
module writes its input every frame (`Player.cpp`), which is how sprint, crouch and the roll are added to the
movement. The input actions and their keyboard and gamepad bindings are made by the module, and a binding the
player already changed is kept:

```cpp
ActionId action(InputService& input, std::string_view name, ActionType type,
                std::span<const InputBinding> bindings)
{
    const ActionId id = input.addAction(name, type).value_or(input.findAction(name).value_or(0));
    if (input.bindings(id).empty())
    {
        input.setBindings(id, bindings);
    }
    return id;
}
```

The camera is a rig of two [virtual cameras](../manual/cameras.md) on spring arms that follow the `Player`
(`Shoulder Camera` and `Aim Camera`) under the real `Camera` with its `CameraBrain`. The module tilts both with
`CameraService::setAngles()`, raises the Aim camera while the button is held and swaps both shoulders. The
tutorial [A third-person camera](third-person-camera.md) builds the same rig step by step, and
[A settings menu and a loading screen](settings-menu-and-loading-screen.md) and
[Animate a character](animated-character.md) cover two more pieces of the player.

## 5. Weapons and hit volumes

The weapon rules are pure functions in `Weapons.cpp`, so they are tested without a world: fire rate, magazine
and reserve, the reload, a spread cone that grows per shot and settles back, and recoil. The numbers are data,
`assets/data/weapons.json`:

```json
{
  "name": "rifle",
  "damage": 18,
  "roundsPerMinute": 600,
  "automatic": true,
  "magazine": 30,
  "reserve": 120,
  "reloadSeconds": 2.0,
  "range": 150,
  "noise": 40,
  "aimFieldOfView": 45,
  "spread": {"hip": 2.5, "aim": 0.4, "perShot": 0.35, "max": 5.0, "recovery": 8.0},
  "recoil": {"pitch": 0.6, "yaw": 0.25, "recovery": 5.0}
}
```

```cpp
[[nodiscard]] illusion::Expected<Arsenal, std::string> parseWeapons(std::string_view json);
void stepWeapon(const WeaponSpec& spec, WeaponState& state, f32 seconds, bool aiming) noexcept;
bool startReload(const WeaponSpec& spec, WeaponState& state) noexcept;
[[nodiscard]] bool canFire(const WeaponState& state) noexcept;
[[nodiscard]] std::optional<Shot> fireWeapon(const WeaponSpec& spec, WeaponState& state,
                                             const illusion::Vec3& forward,
                                             illusion::Random& random) noexcept;
```

A shot leaves the real `Camera` along its axis through `PhysicsService::raycast()`. Characters carry
[hit volumes](../manual/physics.md#hit-volumes): capsules on the joints of their skeleton that follow the
animation. The part that was hit (`head`, `weakpoint` or another) picks the damage multiplier, so a head shot is
a shot that hit the head. The enemies' capsules are on the layer `Hitboxes` and the player's on
`Player hitboxes`; shots skip the layer `Characters` of the movement capsules (`settings/physics.json`):

```json
{"illusion.Ragdoll": {"profile": "assets:/animations/humanoid.ragdoll", "active": false, "blendSeconds": 0.2, "mass": 80.0, "layer": 2}, "illusion.HitVolumes": {"parts": [{"joint": "hips", "part": "torso"}, {"joint": "head", "part": "head"}], "volumes": [], "layer": 3}}
```

Damage, health and the multipliers are `Damage.cpp` and `enemies.json`; a hit plays the `hit` trigger of the
target's animation graph, and the hit that kills turns its `Ragdoll` on.

## 6. Soldiers: behaviour trees, perception and navmesh

A soldier is an Entity with a `NavAgent`, an `AiPerception` and a `BehaviorAgent`, tagged `soldier`. The
perception sees the player's `AiStimulus` within `sightRadius` along a clear line and hears each shot as a noise
of the weapon's `noise` metres:

```json
{"illusion.AiPerception": {"sightRadius": 22.0, "eyeHeight": 1.6, "hearing": 1.0, "occluderMask": 4294967271, "memorySeconds": 6.0, "detectTeams": 1, "targetKey": "target", "positionKey": "lastKnown"}, "illusion.BehaviorAgent": {"tree": "assets:/ai/soldier.behavior", "blackboard": [{"key": "patrolA", "vector": [-6.0, 0.0, -32.0]}, {"key": "patrolB", "vector": [6.0, 0.0, -32.0]}]}}
```

`assets/ai/soldier.behavior` is a [behaviour tree](../manual/ai.md) with a blackboard (`target`, `lastKnown`,
`engaged`, `cover`, `patrolA`, `patrolB`): a `fight` branch guarded by `engaged` that aborts lower priorities, a
branch that investigates what was heard, and a patrol. `make_assets.py` writes it. The tree's own actions are
served by the module, once per update (`Soldiers.cpp`); `findCover` picks a cover point of the level and writes
it to the blackboard:

```cpp
if (request.name == "findCover")
{
    releaseCover(combat, soldier);
    const std::optional<u32> cover =
        chooseCover(std::span(combat.covers).first(combat.coverCount), combat.coversTaken, position,
                    playerFeet, spec.cover);
    if (cover)
    {
        soldier.cover = *cover;
        combat.coversTaken |= u64{1} << *cover;
        static_cast<void>(ai.setVector(entity, "cover", combat.covers.at(*cover).position));
    }
    static_cast<void>(ai.finishAction(entity, request.action, cover.has_value()));
}
```

The mech and the creature work the same way with their own trees, `Mechs.cpp` and `Creatures.cpp`. The tutorial
[A creature that wanders and chases](creature-ai.md) builds a smaller agent from the same parts.

## 7. Missions, objectives, checkpoints and saves

`assets/data/missions.json` lists one mission per scene, each a list of objectives done in order: `talk` to an
NPC, `reach` a sensor, `clear` the enemies with a tag. A mission that names `next` loads that mission's scene
`nextSeconds` after it ends:

```json
{
  "name": "outpost",
  "scene": "assets:/scenes/outpost.scene",
  "title": "shooter.mission.outpost",
  "respawnSeconds": 3.0,
  "noticeSeconds": 3.0,
  "next": "facility",
  "nextSeconds": 5.0,
  "objectives": [
    {"id": "briefing", "kind": "talk", "text": "shooter.objective.briefing", "target": "Guide", "marker": "Guide"},
    {"id": "gate", "kind": "reach", "text": "shooter.objective.gate", "target": "Gate Trigger", "marker": "Outpost Gate", "checkpoint": true},
    {"id": "clear", "kind": "clear", "text": "shooter.objective.clear", "target": "outpost", "checkpoint": true},
    {"id": "tower", "kind": "reach", "text": "shooter.objective.tower", "target": "Tower Trigger", "marker": "Radio Tower"}
  ]
}
```

`MissionRun.cpp` runs the mission of the running scene. The start of a mission and every objective marked
`checkpoint` save the slot `checkpoint` through the [saved games](../manual/saved-games.md) system, and the
death of the player loads it again after `respawnSeconds`:

```cpp
SaveService* saves = context.service<SaveService>();
if (saves == nullptr || !saves->available())
{
    return;
}
++progress.checkpoints;
const SaveMetadata metadata{.title = {},
                            .playSeconds = static_cast<f64>(progress.seconds),
                            .gameVersion = kSaveVersion,
                            .custom = spec.label()};
if (!saves->save(kCheckpointSlot, metadata))
{
    --progress.checkpoints;
    ++mission.failures;
    ILL_LOG_ERROR("Shooter", "mission '{}': the checkpoint could not be saved", spec.label());
}
```

The player and its cameras are `Persistent` and `Saved`, so the same player, with its weapons, ammunition and
health, comes along into the facility and a save brings it back; enemies that fell before a save stay dead.

## 8. The UI flow and rebinding

The menus, the HUD, the loading screen and the mission summary are the canvases of `assets/scenes/ui.scene`,
built by `build.jsonl` with `gameui.create`; the module instantiates them in every scene and makes them
`Persistent`. Every text is a key of the string tables `assets/locales/en.json` and `tr.json`
([localization](../manual/localization.md)). `Ui.cpp` routes the events of the widgets, pauses with
`SceneService::setPaused()`, changes the [settings](../manual/runtime.md#runtime-settings) and saves and loads
through `SaveService`. The tutorial [A HUD and a pause menu](hud-and-pause-menu.md) builds the same screens in
small.

The controls screen shows the label of each action's binding on the device used last. **Rebind** waits for the
next key or button of the action's first binding and Escape cancels
([rebinding from a game module](../manual/actions.md#rebinding-from-a-game-module)):

```cpp
const std::array cancel{InputBinding::key(Key::Escape)};
if (input->beginCapture(
        *action, 0, gamepad ? BindingCapture::Devices::Gamepad : BindingCapture::Devices::KeyboardMouse,
        cancel))
{
    state.rebinding = static_cast<i32>(row);
    showRebindLabel(ui, state, row, true);
}
```

Each update takes the result, and a new binding is saved for the next start:

```cpp
const InputCapture capture = input->pollCapture();
if (capture.status == InputCaptureStatus::Bound)
{
    static_cast<void>(input->saveBindings());
}
```

## 9. Presentation

The effects are the roots of `assets:/prefabs/effects.scene`: [particle](../manual/particles.md) emitters that
only emit the bursts the module asks for (muzzle flash, tracer, impact sparks, dust, explosion), and the muzzle's
`PointLight`. `Effects.cpp` moves an emitter to where a shot leaves or lands, so no shot creates an Entity.
A shot on the level leaves a bullet hole through [`DecalService`](../manual/decals.md). Weapons, impacts,
footsteps on dirt and concrete, ambience and music that turns to its combat section are
[audio](../manual/audio.md); sounds, sprites and decals are generated by `tools/make_effects.py`. The
[Presentation](../manual/editor/shooter.md#presentation) section of the manual lists them all.

## 10. The owner's assets, FBX and Mixamo

`assets/mapping.json` names which file of the git-ignored pack folder `assets/external` replaces which
placeholder: models with their joints and hit-volume profile, materials, animation graphs, weapon sockets and
scene props. The module applies every entry whose file is there after each start, scene change and load and keeps
the placeholder of every other, so the game is complete without the folder and CI only sees the placeholders.
Never commit anything in `assets/external`.

`map_assets.py` copies your packs from an override folder (`<override>/shooter/`) into `assets/external` and
writes what the mapping describes; the table of the file names it expects is in the
[README](https://github.com/oguzhanaknc/illusion/blob/main/samples/shooter/README.md):

```bash
python samples/shooter/tools/map_assets.py --override /path/to/my-packs
python samples/shooter/tools/map_assets.py --check
```

The mapped animation graphs take their clips from files you have, glTF or FBX. A Mixamo clip is an FBX file, and
so is the pistol model; `loadModelFile()` picks the importer by extension and the clip is a sub-asset of the file,
retargeted on the humanoid through its [rig map](../manual/animation.md#source-skins-and-rig-maps):

```json
{"placeholder": "animations/player.animgraph", "asset": "mapped/player.animgraph", "blends": {"aim": "Override"}, "clips": {"base/locomotion": ["animations/mixamo/breathing_idle.fbx#animation/mixamo.com", "animations/mixamo/standard_walk.fbx#animation/mixamo.com", "animations/ual/UAL1_Standard.glb#animation/Jog_Fwd_Loop"], "base/crouch": ["animations/ual/UAL1_Standard.glb#animation/Crouch_Idle_Loop", "animations/ual/UAL1_Standard.glb#animation/Crouch_Fwd_Loop"], "base/roll": "animations/ual/UAL1_Standard.glb#animation/Roll", "reaction/flinch": "animations/ual/UAL1_Standard.glb#animation/Hit_Chest"}}
```

```json
{"model": "models/player.gltf", "attachment": "pistol", "asset": "weapons/mac10/source/SM_MAC10.fbx", "translation": [0.0, 0.08, 0.03], "rotation": [0, 0, 0], "scale": [1.0, 1.0, 1.0]}
```

An FBX file loads like a glTF file ([importing FBX files](../manual/assets.md#importing-fbx-files)):

```cpp
std::string error;
const std::optional<illusion::ModelData> hero = illusion::loadModelFile(files, "game:/characters/hero.fbx", &error);
if (!hero)
{
    ILL_LOG_ERROR("Game", "cannot load hero: {}", error);
    return;
}
// Sub-assets are named as for glTF: "game:/characters/hero.fbx#skin/0", "#animation/Walk".
```

The [Real assets](../manual/editor/shooter.md#real-assets) section lists every list of the mapping.

## 11. Level art and the fetched CC0 packs

The levels are drawn by `assets/models/kit.gltf`, a kit of bevelled pieces that `tools/make_kit.py` generates
(no third-party licence); an Entity draws a piece with `kit.gltf#node/<piece>.<slot>`. The colliders stay the
greybox boxes, so the navmeshes and the scripted runs do not depend on the art. With the owner's packs and the
fetched CC0 assets the same pieces get photographed materials and the levels are dressed with scattered props.

`assets/manifest.json` pins 134 CC0 textures and models of [Poly Haven](https://polyhaven.com) by URL, size and
SHA-256. The shared fetcher downloads what is missing into a cache outside the repository, verifies every file
and copies it into `assets/external/polyhaven`:

```bash
python tools/fetch_assets.py samples/shooter/assets/manifest.json
```

```json
{"path": "polyhaven/mossy_rock/mossy_rock_diff_1k.jpg", "url": "https://dl.polyhaven.org/file/ph-assets/Textures/jpg/1k/mossy_rock/mossy_rock_diff_1k.jpg", "size": 1124438, "sha256": "4dbf37f1b0465c9c8914213163923be159716f5b97fb6946437b6c5e143ef540"}
```

`map_assets.py` turns the fetched textures into the materials and the props of the mapping. See
[Level art](../manual/editor/shooter.md#level-art).

## 12. Export

The shipped game is the exported `shooter_game`: `illusion_add_game()` links the module statically, packs the
data and builds the executable that [`runPlayer()`](../manual/editor/export.md) runs, with no editor code:

```cmake
illusion_add_game(shooter_game
    MODULES shooter_game_module
    NAME "Shooter"
    ORGANIZATION "illusion"
    VERSION "0.1.0"
    STARTUP_SCENE "assets:/scenes/menu.scene"
    DATA_DIRECTORY shooter-data
    PROJECT shooter
    IDENTIFIER "dev.illusion.shooter"
    COPYRIGHT "Copyright 2026 the illusion contributors")
```

It packs whatever is in `assets/external`. The [export guide](../manual/editor/export.md) covers the packages,
signing and the report, and a GPU test (`tests/gpu/TestShooterGame.cpp`) runs the exported game for fixed
frames with a screenshot.

## 13. Verify it

`editor/tests/play/TestShooter.cpp` runs the module in fixed-step Play mode with the scripted input tracks of
`assets/data/autoplay`, each twice to show that the result is the same, and `tools/test_tools.py` tests the
scripts and the data:

```bash
ctest --preset ci-windows-msvc-debug -R shooter
python -m unittest discover -s samples/shooter/tools -p "test_*.py"
```

## Next steps

- Read the [Shooter Project](../manual/editor/shooter.md) page for the data files, the enemies and the tests.
- The [README](https://github.com/oguzhanaknc/illusion/blob/main/samples/shooter/README.md) of the project is the
  quick start: build, fetch the assets, run and place your own packs.
- [Tetris by Hand](tetris-by-hand.md) is the smallest complete game made the same way.
