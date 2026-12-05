# Shooter project

A third-person shooter built only from engine features and the code of its game module (ADR 0069): the player
on a greybox range, a soldier, a heavy mech, a melee creature and a friendly NPC, and two missions played in a
row (the outpost at sunset, the facility at night) behind a main menu with a HUD, pause menu, settings, save
slots, loading screen and mission summary. Every asset is a placeholder generated from numbers, so it runs
without any download; real art can take its place on your machine. The manual page is
[Shooter Project](../../docs/content/en/manual/editor/shooter.md) and the walkthrough is
[How the shooter is built](../../docs/content/en/tutorials/shooter.md).

## Quick start

1. Build the engine and the editor (`cmake --preset <preset>` and `cmake --build --preset <preset>-release`; the
   presets are in `AGENTS.md`).
2. Optional: fetch the CC0 Poly Haven textures and models of the levels (134 files, 81 MB, each pinned by URL, size
   and SHA-256 in `assets/manifest.json` and verified; they go to `assets/external/polyhaven`, which is git-ignored):

```bash
python tools/fetch_assets.py samples/shooter/assets/manifest.json
```

3. Optional: place your own packs (below) and map them:

```bash
python samples/shooter/tools/map_assets.py --override /path/to/my-packs
```

4. Run the game in the editor, build its module with **Modules, Build Modules** and press **Play** (the game
   starts in its main menu; click the Game view to capture the mouse, Shift+F1 frees it):

```bash
illusion_editor --project samples/shooter
```

The exported game is the target `shooter_game` (`samples/CMakeLists.txt`); it packs whatever is in
`assets/external/`.

The scenes are built from `build.jsonl`, which the generators below write; they are committed, so regenerate
only after changing a tool:

```bash
python samples/shooter/tools/make_assets.py   # regenerate the placeholder assets (committed)
python samples/shooter/tools/make_kit.py      # regenerate the level kit and sign atlas (committed)
python samples/shooter/tools/make_scene.py    # regenerate build.jsonl, then replay it:
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
```

The facility's probes (ADR 0073) are baked on a GPU, after `build.jsonl` has been replayed:

```bash
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/bake.jsonl --gpu
```

## Real assets

`assets/mapping.json` names which file of the pack folder `assets/external/` (git-ignored; never commit anything in
it) replaces which placeholder: `models` (with `joints`, the placeholder joint names on the mapped skeleton,
`rotation`, `scale`, `aimForward`, the hit-volume `profile` and an optional `material`, which `materialFrom` has
written from the model's own glTF material with a brighter base colour, and `parts`, further meshes of the model
baked on a joint), `materials` (also written from fetched `textures`), `graphs` (with their `clips` per
`"layer/state"`), `sockets` (the weapon a model holds, its joint and placement, and the `grip` the left hand holds in the
weapon mesh's space) and `props` (scene dressing:
`items`, deterministic `scatter` on the terrain, `modelMaterials`, `lodBias` per glTF material, and `hide`,
the placeholder Entities it replaces).
`modules/shooter/Mapping.cpp` uses every entry whose file is there after each start, scene change and load, and
keeps the placeholder of every other, so without the folder nothing changes.

`tools/map_assets.py` copies your packs from the override folder `<override>/shooter/` (`--override`, or the
environment variable `ILLUSION_ASSET_OVERRIDE` of `tools/fetch_assets.py`) into `assets/external/` and writes the
graphs, the props scenes, the parts and the materials the mapping describes; `--check` only reports what is mapped.
The committed mapping expects these files (rename them as shown):

| Put it at (under `<override>/shooter/` or `assets/external/`) | Your file |
| --- | --- |
| `characters/swat_operator.glb` | `swat_operator_remastered.glb` (the player, the soldiers, the Guide) |
| `weapons/ak47.glb` | `ak47fbx.glb` (the rifle) |
| `weapons/mac10/source/SM_MAC10.fbx`, `weapons/mac10/textures/` | `mac_10_smg.zip` unpacked (the pistol) |
| `animations/ual/UAL1_Standard.glb` | the Quaternius Universal Animation Library, `Unreal-Godot/UAL1_Standard.glb` |
| `animations/mixamo/breathing_idle.fbx` | Mixamo `Breathing Idle.fbx` |
| `animations/mixamo/standard_walk.fbx` | Mixamo `Standard Walk.fbx` |
| `animations/mixamo/rifle/idle.fbx`, `idle_aiming.fbx`, `walk_forward.fbx`, `run_forward.fbx`, `idle_crouching.fbx`, `idle_crouching_aiming.fbx`, `walk_crouching_forward.fbx` | Mixamo `Pro Rifle Pack.zip` unpacked, spaces in the names replaced by `_` (`idle aiming.fbx` becomes `idle_aiming.fbx`): the rifle stances of the player and the soldiers |
| `props/tree.glb` | `tree.glb` |
| `props/old_stump.glb`, `props/broken_tree_log.glb` | `old_stump_rcnxx_low.glb`, `broken_tree_log_pcbtf_low.glb` |
| `props/tree_root.glb` | `forest_american_tree_root_mixed_small_03_xdmnec3_low.glb` |
| `props/mossy_embankment.glb`, `props/forest_ledge.glb` | `mossy_embankment_ti1fbiifa_low.glb`, `nordic_forest_ledge_dirt_root_medium_tkhtchufa_low.glb` |
| `props/mossy_branch.glb`, `props/pine_cones.glb` | `mossy_tree_branch_qdups_low.glb`, `small_pine_cones_phxua_low.glb` |
| `props/pine_branch.glb` | `nordic_forest_tree_branch_pine_small_xiejago_mid.glb` |
| `polyhaven/` | nothing: `tools/fetch_assets.py` downloads the textures and models `assets/manifest.json` pins |

The levels are drawn by the generated kit `assets/models/kit.gltf` (`tools/make_kit.py`); the packs give its
pieces photographed materials and dress the levels. The mech and the creature keep their placeholders until
Fab packs for them are mapped. The exported
game (`shooter_game`) packs whatever is in `assets/external/`.

Controls (keyboard and mouse / gamepad):

| Action | Keyboard and mouse | Gamepad |
| --- | --- | --- |
| Move | W A S D | Left stick |
| Look | Mouse | Right stick |
| Sprint (forward only) | Left Shift | Left stick button |
| Crouch (held) | C | East (B / Circle) |
| Roll | Space | South (A / Cross) |
| Aim (held) | Right mouse button | Left trigger |
| Fire | Left mouse button | Right trigger |
| Reload | R | West (X / Square) |
| Swap shoulder | Q | Right stick button |
| Weapons | 1 (rifle), 2 (pistol) | North (Y / Triangle): next weapon |
| Talk, next line | E | D-pad up |

- `Ui.cpp` and `UiRules.cpp` (the module): the UI flow. `assets/scenes/ui.scene` holds its canvases (the HUD, the
  loading screen, the main menu, the pause menu, the settings and controls screens, the save slots and the
  mission-complete panel), which the module instantiates in every scene and makes `Persistent`;
  `assets/scenes/menu.scene` is the backdrop of the main menu, the startup scene. Both are built by `build.jsonl`
  like the others; every text is a key of `assets/locales/en.json` and `tr.json`. The module routes the events
  of the widgets (`UiService::pollEvents()`), pauses with `SceneService::setPaused()`, changes the settings
  through `SettingsService`, saves and loads through `SaveService` (a slot of another mission loads that
  mission's scene first) and leaves for the menu by removing its `Persistent` game.
- `modules/shooter`: the game module. `Player.cpp` makes the input actions (their bindings stay as the player
  rebinds them), writes the `CharacterMovementInput` of the `Player` (sprint, crouch and a roll that holds its
  direction for `kRollSeconds`), tilts both virtual cameras with `CameraService::setAngles()`, raises the Aim
  Camera while aiming, swaps both shoulders, drives the graph's `speed`, `crouch`, `aim` and `roll` and points
  the `Aim` of the Body at what the crosshair covers. `Weapons.cpp` holds the weapon rules as pure functions:
  fire rate, magazine and reserve, reload, a spread cone that grows per shot and settles back, recoil that
  kicks the view up and settles. Shots leave the real Camera along its axis through
  `PhysicsService::raycast()`; every Entity tagged `target` counts its hits (`shooter.Target`). The state lives
  in the runtime Components `shooter.Player`, `shooter.Arsenal` and `shooter.Target`, so it survives a hot
  reload.
- `Damage.cpp` holds the rules of health (damage, the head zone, regeneration after a delay), `Combat.cpp` applies
  them: a hit plays the `hit` trigger of the target's graph (an additive reaction layer over the upper body),
  the hit that kills turns its `Ragdoll` on and hides its `AiStimulus`, and `shooter.Combat` decides the
  outcome (won when every enemy is dead, lost when the player is). `Enemies.cpp` reads `enemies.json` and picks
  cover points; `Soldiers.cpp` runs every Entity tagged `soldier` with `assets/ai/soldier.behavior`: its
  `AiPerception` hears the player's shots (each a noise of the weapon's `noise` metres) and footsteps
  (`Footsteps` on the Player) and sees the Player's `AiStimulus`; the module sets `engaged` once it has seen the
  player, serves the tree's `findCover` and `shoot` actions, turns the soldier to its target, staggers it when
  hit, and stops its tree and navigation when it dies. The module polls the actions of every enemy's tree once
  per update and hands them to each kind.
- `Mechs.cpp` runs every Entity tagged `mech` with `assets/ai/mech.behavior` (reel while staggered, advance until
  `inRange`, then stand and fire volleys; investigate; hold its post): its `volley` action braces the mech for
  the weapon's `aimSeconds` (the graph's `charge`), locks where the player stands, fires the burst at that point
  (`firing`) and recovers; damage taken outside a stagger adds up to `staggerDamage`, which staggers it (the
  `stagger` trigger) and breaks off the volley; the killing hit plays `dead` (the collapse) and after
  `deathSeconds` it is a wreck. Its hit zones make a body hit count a quarter and the sensor head and the back
  count more. `Creatures.cpp` runs every Entity tagged `creature` with `assets/ai/creature.behavior` (hunt:
  flank, close in until `inReach`, lunge; investigate; prowl): `findFlank` picks a point beside the player
  (`flankPoint()`, alternating sides), `lunge` crouches (the `lunge` trigger), leaps at the point it locked at
  the lunge speed through its `NavAgent`, bites once in reach and recovers; it dies into its ragdoll.
- `Dialogue.cpp` reads `dialogue.json` (`parseDialogue()`) and steps a conversation; `Npc.cpp` shows the
  `Talk Prompt` near an NPC, starts its conversation on `Interact` (E / D-pad up), shows each line in the
  `Subtitles` by string table key (`UiService::setTextKey()`) for its seconds, skips a line on `Interact`, ends
  it when the player walks beyond `leaveRadius`, and makes the NPC look at the player (its `LookAt` on the head
  of the player's `Body`), turn to them and play `talk`.
- `assets/data/weapons.json`: the tuning of the rifle and the pistol (damage, rounds per minute, magazine,
  reserve, reload time, range, the noise of a shot, the aim camera's field of view, spread and recoil in
  degrees), read by
  `parseWeapons()`, whose errors name the JSON path. The module reads it when the game starts through
  `SceneService::fileSize()` and `readFile()`; a broken file is logged and leaves the player unarmed.
- `assets/data/enemies.json`: the player's health and regeneration and, per kind of enemy (named as the tag of
  its Entities), its `brain` (`soldier`, `mech`, `creature`), health, hit zones by the body part a shot hit
  on its `HitVolumes` (`headMultiplier`, and the optional armour `bodyMultiplier` and `weakPointMultiplier`),
  speeds, turn rate, stagger, and the blocks of its brain: `cover` and `weapon` (damage, rounds per minute,
  burst, spread, range, aim time) for a soldier; `weapon` and `mech` (range, recovery, stagger damage and time,
  death sequence) for a mech; `melee` (damage, reach, lunge range, speed and times, flank radius and angle) for
  a creature. The module reads it like `weapons.json`.
- `assets/data/dialogue.json`: the talk, leave and look radii and, per NPC (by Entity name), its lines: string
  table keys of the speaker and the text, and seconds. `assets/locales/en.json` and `tr.json` hold the text (the
  game's string tables), `assets/fonts` the font of the prompt and the subtitles (Roboto, Apache-2.0).
- `assets/data/missions.json`: a mission per scene and its objectives in order (`talk` to an NPC, `reach` a
  sensor, `clear` the enemies with a tag; a marker and a checkpoint flag each; texts by string table key), and
  the mission that follows (`next`, loaded `nextSeconds` after the end). `Missions.cpp` reads it
  (`parseMissions()`); `MissionRun.cpp` runs the mission of the running scene: the HUD's objective and marker,
  sensors through contact events, the slot `checkpoint` saved at the start and after checkpoint objectives and
  loaded `respawnSeconds` after the player's death, enemies tagged `shooter.Fallen` as they die, and
  `SceneService::loadScene()` of the next mission's scene. When it swaps in, its `Player Start` (a
  `PlayerSpawn`) stands the player there and `shooter.cpp` starts the new level's enemies, NPCs and mission; the
  `Player`, its cameras and the module's `Shooter` Entity are `Persistent`, so the weapons, ammunition and health
  come along.
- `assets/data/autoplay/*.json`: the scripted input tracks of the tests (`input.inject` params by frame):
  `range.json` (the weapons and the movement), `fight_won.json` and `fight_lost.json` (the fight with the
  soldier, won and lost), `mech_won.json` and `mech_lost.json`, `creature_won.json` and `creature_lost.json`
  (the fights with the mech and the creature), `talk.json` (the conversation with the Guide), `outpost.json` and
  `outpost_death.json` (the first mission, to its end and to a death) and `facility.json` (the second mission,
  played after `outpost.json` once the facility is ready: the gate, the guards, the mech, the extraction).
  `outpost.json` and `facility.json` were recorded from a scripted policy that aims every frame.
- `assets/models/player.gltf` and `assets/animations/mannequin.gltf`, made by `make_assets.py` from numbers:
  the player, a figure of boxes skinned to a humanoid skeleton, and a mannequin 12 % taller with Mixamo-style
  joint names that carries the clips `idle`, `walk`, `run`, `crouch_idle`, `crouch_walk`, `roll`, `hold` and
  `aim`. The player plays them retargeted (ADR 0065), as it will play the clips of a fetched pack.
  `assets/animations/player.animgraph`: a base layer (locomotion blended by `speed`, crouching, the roll) and
  an additive aim layer over the upper body that lifts the weapon to the eye.
- `assets/models/soldier.gltf` (the player's figure with a helmet and a vest), `assets/animations/soldier.animgraph`
  (locomotion, a crouch behind cover, the aim and reaction layers), `assets/animations/humanoid.ragdoll` (the
  ragdoll of both figures) and `assets/ai/soldier.behavior` (fight, investigate, patrol), all made by
  `make_assets.py`. So are `assets/models/mech.gltf` (a 3 m walker with cannons, a sensor head and back vents,
  and its clips `idle`, `walk`, `rest`, `charge`, `fire`, `stagger`, `collapse`, `hit`) with
  `assets/animations/mech.animgraph` and `assets/ai/mech.behavior`; `assets/models/creature.gltf` (a four-legged
  hunter with `idle`, `run`, `rest`, `lunge`, `hit`) with `creature.animgraph`, `creature.ragdoll` and
  `assets/ai/creature.behavior`; and `assets/animations/npc.animgraph` (the mannequin's `rest` and `talk`).
- `assets/scenes/outpost.scene` (the startup scene) and `assets/scenes/facility.scene`, built by `build.jsonl`:
  the outpost at sunset (the Guide, three soldiers, the gate and tower sensors) and the facility at night (a
  fenced compound with floodlights that follow the `DayNightCycle`, one failing, and a pulsing beacon; two
  guards, the mech in the courtyard on a navmesh of its own, the `Entry Trigger` and the `Extraction Trigger` on
  the `Extraction Pad`). Neither has a player of its own, only the `Player Start`, a `PlayerSpawn` that makes the
  player from `assets/prefabs/player.scene` (also built by `build.jsonl`: the `Player`, tagged `player`, and its
  three cameras, all `Persistent` and `Saved`) unless one came from the last mission; their navmeshes
  (`outpost.navmesh`, `facility.navmesh`, `facility_mech.navmesh`) leave out the sensors' layer `Triggers`.
- `assets/scenes/range.scene`, built by `build.jsonl` (`make_scene.py`): a floor, walls, cover and three
  targets of built-in meshes, two cover points (tagged `cover`), the navmesh of the range
  (`assets/navigation/range.navmesh`, baked by `nav.bake`) and the `Soldier` with its rifle; the `Player`
  (`CharacterController`, `CharacterMovement` without action names, since the module writes its input,
  `Footsteps`, `AiStimulus`), its `Body` (`Animator`, `Aim`, `Ragdoll`, `HitVolumes` on the layer
  `Player hitboxes`, and the `rifle` and `pistol` on the right hand through `BoneAttachment`s, named as in
  `weapons.json`), the `Shoulder Camera` and the `Aim Camera` (virtual cameras on spring arms that follow the
  `Player`) and the `Camera` with the `CameraBrain`; the `Mech` (tagged `mech`) at its post on a navmesh of
  agent type 1 (`Mech Navigation`, baked into `assets/navigation/range_mech.navmesh`), the `Creature` (tagged
  `creature`), the soldier, the mech and the creature with `HitVolumes` on the layer `Hitboxes` (the mech's vents
  a `weakpoint` capsule), the `Guide` (the NPC, with a
  `LookAt` on the head of the player's `Body`) and the `Dialogue` canvas (`Talk Prompt` on a `UiAnchor` over
  the Guide with the `Interact` glyph, `Subtitles` with `Subtitle Speaker` and `Subtitle Line`).
- `assets/mapping.json` and `tools/map_assets.py`: the real assets that replace the placeholders (above);
  `modules/shooter/Mapping.cpp` reads and applies the mapping (`parseMapping()`, `applyMapping()`), and its
  runtime Component `shooter.AssetMapping` keeps it for the next scene change and load.
- `assets/manifest.json`: the pack for the shared fetcher `tools/fetch_assets.py` (a download cache outside the
  repository, `--override` for your own packs), fetched into `assets/external/` (git-ignored): the Poly Haven
  textures and models of the levels. CI and the tests use only the placeholders.
- `settings/physics.json` puts characters and ragdolls on layers that do not collide, and names the layers of
  the hit volumes (`Hitboxes` for the enemies, `Player hitboxes`); shots leave out the character layer.
- `editor/tests/play/TestShooter.cpp` tests the weapon, damage, armour, cover, volley, flank and dialogue rules and
  runs the module on the range with the autoplay tracks (the targets hit with both weapons, the reload, the
  movement, the cameras; the soldier hearing, chasing, taking cover, shooting and hitting, the fight won and lost
  into ragdolls; the mech's volley hitting a player who stands still and missing one who moves, its staggers
  and its death sequence; the creature's flank, lunge and bites, and its death into its ragdoll; every line of
  the Guide's conversation in order, skips and walking away; the outpost to its end, to a death and its
  checkpoint, and a save loaded after the end; both missions in a row, `outpost.json`, the scene change with
  the player's weapons and health carried over and `facility.json` to the extraction, and a checkpoint of the
  facility loaded after a guard fell; each the same twice), and the mapping with a small pack folder generated
  from the placeholders (what it has replaces its placeholder, what it lacks keeps it, nothing changes without
  it); `tools/test_tools.py` tests the scripts, `map_assets.py` and the data (CI runs it). `shooter_game`
  (`samples/CMakeLists.txt`) is the exported game.
