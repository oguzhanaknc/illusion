# Shooter Project

`samples/shooter` is a third-person shooter built only from engine features and the code of its game module
([ADR 0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md)). It is being
built in steps; so far it is a greybox test range with the player, three kinds of enemy and a friendly NPC,
and two missions played in a row: the outpost at sunset and the facility at night. Every asset is a placeholder
generated from numbers, so the project runs without any download;
real packs can take their place on your machine ([Real assets](#real-assets)).

## Running it

```bash
illusion_editor --project samples/shooter
```

Build the module with **Modules → Build Modules** and press **Play**: the game starts in its main menu,
`assets/scenes/menu.scene`, and **New game** loads the first mission, `assets/scenes/outpost.scene` (open
`assets/scenes/outpost.scene` or `assets/scenes/range.scene` before Play to start there). Click the Game view to
capture the mouse (Shift+F1 frees it).

| Action | Keyboard and mouse | Gamepad |
| --- | --- | --- |
| Move | W A S D | left stick |
| Look | mouse | right stick |
| Sprint (forward only) | Left Shift | left stick button |
| Crouch (held) | C | East (B, Circle) |
| Roll | Space | South (A, Cross) |
| Aim (held) | right mouse button | left trigger |
| Fire | left mouse button | right trigger |
| Reload | R | West (X, Square) |
| Swap shoulder | Q | right stick button |
| Weapons | 1 (rifle), 2 (pistol) | North (Y, Triangle): next weapon |
| Talk, next line | E | D-pad up |

## The range

The player starts on the firing line, facing down range: three targets, crates for cover and, at the far end,
the enemies. Each runs a [behaviour tree](../ai.md) over the [navmesh](../navigation.md), sees the player and
hears their shots and footsteps through its `AiPerception`, and plays an [animation graph](../animation.md);
the module serves the actions of the trees and applies the damage.

- **Soldier**: patrols, runs to what it heard, takes cover behind a crate once it saw you and shoots bursts.
  Head shots count double; it dies into its [ragdoll](../animation.md#ragdolls).
- **Heavy mech**: slow and armoured. A body hit counts a quarter; its weak points are the sensor head (three
  times) and the vents on its back (two and a half times). It walks until it is in range, then braces and
  raises its cannons for 1.2 seconds before each volley: the volley flies at where you stood when it began to
  charge, so moving out of the way dodges it. Enough damage between two staggers (150) staggers it, which breaks
  off its volley. When it dies it collapses and becomes a wreck 2.5 seconds later. It walks a navmesh of its
  own, baked for its size (agent type 1).
- **Melee creature**: fast (7 m/s, faster than you sprint). Once it saw you it runs to a point beside you, 6 m
  away and 70 degrees off the line it came along (the next time from the other side), closes in, crouches and
  leaps; the bite lands when it is within reach on the way. It stands still for a second after each leap.
- **Guide**: the friendly NPC behind the firing line. Near it, a prompt over its head shows the key of
  *Talk* (a [`UiGlyph`](../ui.md#uiglyph) on a [world-space anchor](../ui.md#world-space-anchors)). The
  conversation shows as subtitles, a line at a time for its time; *Talk* skips a line, and walking away ends
  it. The Guide [looks at](../animation.md#look-at) the head of a player nearby (its LookAt aims at the
  `head` joint of the player's body), turns to you and gestures while it talks.

Shots hit the [hit volumes](../physics.md#hit-volumes) of the characters, capsules on the joints of their
skeletons that follow the animation: the body part of the capsule that was hit (`head`, `weakpoint` or another
part) picks the damage multiplier, so a head shot is a shot that hit the head. The enemies' capsules are on the
layer `Hitboxes` and the player's on `Player hitboxes`; shots skip the layer `Characters` of the movement
capsules.

The player and the soldiers hold their weapon with both hands: the right hand carries it on a socket, and a
`TwoBoneIk` on the child `Left Hand` puts the left hand on the weapon's grip child (`rifle Grip`: the handguard of the
rifle, the front of the pistol) with its rotation, the elbow towards `Left Elbow`. The grip rides the right
hand's socket, so the hand stays on it while idle, walking, running, aiming, firing and reloading; a roll
lets go and takes it again. The game captures the cursor in gameplay and gives it back in the menus, the
pause menu, the loading screen and the mission summary ([Cursor capture](../runtime.md#cursor-capture)).

## Missions

`assets/data/missions.json` lists the missions, one per scene, each a list of objectives done in order: *talk* to
an NPC, *reach* a sensor, *clear* the enemies with a tag. The HUD shows the active objective and a marker on a
[world-space anchor](../ui.md#world-space-anchors), held at the screen edge, that points at the objective (or at
the nearest enemy left). The start of a mission and the objectives marked `checkpoint` save the slot
`checkpoint` through [saved games](../saved-games.md); when the player dies, it is loaded three seconds later, and
enemies that fell before the save stay dead.

- **The outpost at sunset**: the Guide gives the mission; reach the gate, clear the three soldiers of the yard and
  reach the radio tower.
- **The facility at night**: a fenced compound under floodlights that brighten as night falls (one of them
  failing, a red beacon pulsing over the hangar; [animated lights](../rendering.md#animated-lights)). Get
  inside, take out the two guards, destroy the mech that guards the courtyard (the climax: step out of its
  volleys and aim for its sensor head) and reach the extraction pad. Three baked
  [reflection probes](../reflection-probes.md) and an [irradiance volume](../irradiance-volumes.md) light it
  (`assets/probes`, baked by `bake.jsonl`).

A mission that names the next one (`next`) loads its scene `nextSeconds` after it is complete with
`SceneService::loadScene()`. Neither mission scene has a player of its own: each has a `Player Start`, a
[player spawn](../runtime.md#player-spawns) that makes the `Player` and its cameras from
`assets/prefabs/player.scene` when the level is played on its own. They are `Persistent`, as the module's own
state is ([scene changes](../runtime.md#scene-changes)), so the same player comes along into the facility with
its weapons, ammunition and health, and the facility's `Player Start` stands it there. They are also `Saved`:
saved games hold the player and its cameras as they hold the enemies, and a slot of the facility loaded from a
scene without them brings them back.

## The UI flow

The game starts in its main menu, `assets/scenes/menu.scene` (a sky, a plain and a camera: no player, no
mission). The menus, the HUD, the loading screen and the mission summary are the canvases of
`assets/scenes/ui.scene`, built by `tools/make_scene.py`; the module instantiates them in every scene and makes
them [`Persistent`](../runtime.md#scene-changes), so they stay through scene changes. Every text is a key of the
game's string tables (`assets/locales/en.json` and `tr.json`), and each screen is drawn and driven through the
[game UI](../ui.md): buttons, sliders, focus navigation with the keyboard and gamepad (`ui.navigate`,
`ui.submit`, `ui.cancel`) and the mouse.

| Screen | What it does |
| --- | --- |
| Main menu | **New game** loads the first mission of `missions.json`; **Continue** loads the newest saved game (loading its mission's scene first when the menu is running); **Load game** lists the slots; **Settings**; **Quit**. Continue and Load wait for a saved game. |
| HUD | Health (a bar and the number), the weapon in hand and its magazine and reserve (or "Reloading"), a crosshair that opens with the weapon's spread, a red indicator that turns to where the last hit came from and fades, a compass with the heading in degrees, and the mission's objective and marker. |
| Pause menu | Escape (`ui.cancel`) stops the game clock and shows **Resume**, **Save game**, **Load game**, **Settings**, **Main menu** and **Quit**; Escape closes it. |
| Settings | Window mode, resolution, VSync, render scale, quality, depth of field and motion blur (graphics); master, music and effects volume (audio); language. They change the [settings](../runtime.md#runtime-settings) of the running game, which the player saves for the next start. |
| Controls | Every action the player can use with the label of its binding on the device used last, which follows the keyboard and the gamepad. **Rebind** waits for the next key or button of the action's first binding (Escape cancels), applies it and saves the bindings for the next start; **Reset to defaults** gives every action its first bindings back and saves them. |
| Save slots | Three slots, written from the pause menu and read from the pause or the main menu, each with its image, its mission and the time played. A slot of another mission loads that mission's scene first, then the saved game. |
| Loading screen | Shown while a scene loads: the title, a hint and a progress bar. |
| Mission complete | The mission, the enemies down, the time and the times the player was down. A mission that leads on shows it without a menu, until the next level loads; the last one waits with **Main menu** and **Quit**. |

Going back to the main menu removes the game (the Persistent player, its cameras and the module's state) and
keeps the UI. The controls screen uses the module API's `InputService::beginCapture()`, `pollCapture()`,
`saveBindings()` and `resetBindings()` (the [actions](../actions.md#rebinding-from-a-game-module) page), and the slot
list shows the slot images with `UiService::setImage()` and `reloadImage()` after each save.

## Data files

Designers tune the game in JSON under `assets/data`, which the module reads when the game starts; a broken file
is logged with the JSON path of the problem and leaves that part of the game out.

- `weapons.json`: the rifle and the pistol (damage, rate, magazine, reload, range, noise, spread, recoil).
- `enemies.json`: the player's health and, per kind of enemy (named as the tag of its Entities), its `brain`
  (`soldier`, `mech` or `creature`), health, hit zones (`headMultiplier` for the `head` body part, and the optional
  armour `bodyMultiplier` for other parts and `weakPointMultiplier` for the `weakpoint` part), speeds and turn rate, and the blocks its brain needs: `cover` and
  `weapon` for a soldier; `weapon` (a volley is a burst; `aimSeconds` is the telegraph) and `mech` (`range`,
  `recoverSeconds`, `staggerDamage`, `staggerSeconds`, `deathSeconds`) for a mech; `melee` (`damage`, `reach`,
  `lungeRange`, `lungeSpeed`, `windupSeconds`, `lungeSeconds`, `recoverSeconds`, `flankRadius`, `flankAngle`)
  for a creature.
- `missions.json`: per mission its `name`, `scene`, `title` (a string table key), `respawnSeconds`,
  `noticeSeconds`, the optional `next` mission with its `nextSeconds`, and its `objectives` (`id`, `kind`,
  `text`, `target`, the optional `marker` and `checkpoint`).
- `dialogue.json`: how near the player must be to talk (`talkRadius`), how far away a conversation ends
  (`leaveRadius`), how near an NPC looks at the player (`lookRadius`), and per NPC (by Entity name) its lines.
  A line names string table keys, never the text:

```json
{"speaker": "shooter.dialogue.guide", "text": "shooter.dialogue.mission.greeting", "seconds": 3.0}
```

The text lives in `assets/locales/en.json` and `tr.json`, the game's [string tables](../localization.md);
the prompt and the subtitles show in the language the player picked.

## Presentation

The effects of a fight are the roots of `assets:/prefabs/effects.scene`: six `ParticleEmitter`s that emit only
the bursts the module asks for (muzzle flash, tracer, impact sparks, impact dust, explosion fire and smoke) and
the muzzle's `PointLight`. Each level instantiates the prefab once and keeps it (`Persistent`); `Effects.cpp`
moves an emitter to where a shot leaves or lands and emits there through `ParticleService`, so no shot creates an
Entity, a pool or a material. A shot on the level leaves a bullet hole (`DecalService`, a 2 x 2 atlas, attached to
moving bodies, fading after 30 s); characters take none. The mech's wreck explodes once and leaves a scorch mark.

The sounds are one-shot clips of `AudioService` decoded when the level starts: the rifle, the pistol, the mech's
cannon and its charge whine, reloads, impacts, the explosion and the creature's bite. The player's `Footsteps`
play a dirt or concrete clip by the `surface` of the ground's `Collider`. Each level has an `Ambience` loop and a
`Music` track with an `explore` and a `combat` section: the module plays `combat` while shots are fired and
returns to `explore` 8 seconds after the last. The outpost has a dusty `VolumetricFog` (light shafts through the
low sun) and `Wind`, the facility a night mist that the floodlights cut through.

Everything is generated with fixed seeds by `tools/make_effects.py` (no third-party licence); `make_assets.py`
calls it.

## Level art

The levels are drawn by `assets/models/kit.gltf`, a kit of bevelled pieces generated by `tools/make_kit.py`
(no third-party licence): each piece is a node `<piece>.<slot>`, one mesh per material slot, and an Entity draws
it with `kit.gltf#node/<piece>.<slot>`. Its UVs are in metres, so a tiling texture keeps its scale on every
piece. The colliders are the greybox boxes they always were, now without a `MeshRenderer`: the art casts no
collision, so the navmeshes and the scripted runs of the tests are the same with or without it.

- **The outpost** stands on a terrain that is flat over the playing field and rises into hills around it, with
  soil, grass and rock by slope and height. A palisade with a gate arch, log cabins with tin roofs, a watchtower,
  a radio mast with a beacon, sandbags, barrels, log fences, log piles, a fire pit with its light and lamp posts
  with theirs; clumps of grass and patches of dirt and leaves break up the near ground, wide meadows of grass and
  moss (decals that land only on the terrain's decal layer) green the open ground and the hills, and pines near
  the yard and a ring of them on the hills make the horizon. A sunset sky, a dusty fog and a warm grade (`PostEffects`
  with auto exposure and AgX tone mapping) light it.
- **The facility** is a compound of concrete walls and jersey barriers on asphalt and gravel: clad industrial
  buildings (a laboratory, a generator hall, a hangar with a vaulted roof, a control room) with lit windows,
  warehouses, a pipe bridge with pipe runs and a catwalk, containers, trucks, drums and chimneys, one with a
  pulsing red light. The buildings have personnel doors with canopies and lamps, steel stairs to the roof,
  louvres, downpipes and roof units. Floodlights, warm and cold wall lamps and the three chimneys carry `PointLight`s
  (the renderer's light clusters take hundreds per view); a cold moonlight fill and a rim
  light outline the characters. Signs, hazard stripes and floor arrows are `Decal`s of the atlas
  `textures/signs.png`; puddles, oil stains, patches of dirt and tar, worn lane and bay lines, grime on the buildings and
  the meadows round the walls are `Decal`s of
  `assets/shaders/ground.shader`, a decal shader that draws each mark from noise so that no two look alike. A
  moonlit night sky with stars, a thin ground mist that the lamps light and a cold grade light it.

With the owner's packs and the fetched CC0 assets (see below) the same pieces take photographed materials, the
forest is replaced by trees and scattered props, and the facility gets cars, bins and road barriers.

## Real assets

The placeholders can be replaced by real art on your machine without touching the scenes: `assets/mapping.json`
names, for files of the pack folder `assets/external` (git-ignored, never committed), which placeholder each
replaces. The game module reads it when the game starts and, after every start, scene change and load, puts each
mapped asset that is in the pack folder in place of its placeholder; an entry whose file is missing keeps its
placeholder, so the game is complete without the folder, and CI only ever sees the placeholders.

| List | An entry names | What changes |
| --- | --- | --- |
| `models` | `placeholder` (a model under `assets/`), `asset`, `mesh`, `submesh`, `skin`, `material` (empty: the model's own), `materialFrom` (`material`, `baseColorScale`, `baseColorTint` (per channel, 0 to 4), `normalScale`, `occlusionStrength` and the other material overrides: `map_assets.py` writes `material` from the model's own glTF material with its base colour scaled and dyed), `rotation` (degrees about x, y, z), `scale`, `aimForward`, `joints` (placeholder joint to mapped joint), `profile`, `parts` (up to 8: `asset`, `mesh`, `material`, `joint`; `map_assets.py` writes `asset` from the model's mesh `sourceMesh` baked in the space of `joint`) | every Entity whose `MeshRenderer` draws the placeholder: its mesh and material, the skeleton of its `Animator`, its local rotation and scale, the joints of its `Aim`, `LookAt` and `HitVolumes`, and the `.ragdoll` profile of its `Ragdoll` and `HitVolumes` (empty, or a file not there, makes one from the skeleton); each part is a child `<Name> Part <i>` with a `BoneAttachment` on its joint |
| `materials` | `placeholder`, `asset` (a `.material` or `model.glb#material/N`), `textures` and `values` (`map_assets.py` writes `asset` from textures of the pack folder) | every `MeshRenderer` that uses the placeholder material |
| `graphs` | `placeholder`, `asset`, `clips` (per state, `"layer/state"`, a clip or a list of clips in the order of its blend points), `blends` (per layer, `Override` or `Additive`) | every `Animator` that plays the placeholder graph |
| `sockets` | `model` (the placeholder model of the parent), `attachment` (the name of the attachment's Entity, or its last word), `asset`, `mesh`, `material`, `joint`, `translation`, `rotation`, `scale`, `grip` (`translation`, `rotation` in the weapon mesh's space: where the left hand holds it) | the `BoneAttachment` children of mapped models (a weapon in the hand); without the asset only the joint is renamed through the model's `joints` |
| `props` | `scene`, `asset`, `items` (`name`, `model`, `position`, `rotation`, `scale`, `materials`), `scatter` (`name`, `model`, `count`, `seed`, `area`, `avoid`, `spacing`, `scale`, `terrain`, `sink`, `materials`), `modelMaterials`, `lodBias` (per glTF material index of an item or `scatter`, the `MeshRenderer`'s; 0 keeps leaf cards whole), `hide` (names of Entities) | the scene is dressed with the props: a scene file instantiated into it once; the Entities of `hide` and their children stop drawing (the placeholder forest the trees replace) |

A graph names its clips, and a props scene its Entities, so `tools/map_assets.py` writes those files from the
`clips`, `items` and `scatter` of the mapping (a state whose clip file is missing keeps its placeholder clips;
only the items whose model is there are placed; `scatter` places its copies with a fixed seed on the level's
terrain, away from the `avoid` rectangles). It writes the parts, the materials of `materialFrom` and
`modelMaterials` (a model's glTF material cut out or swaying in the wind) and the textured materials too, each
only when its files are there. It also copies your own packs from the override folder, laid out as
`<override>/shooter/<path in assets/external>`, the folder of `--override` or of the environment variable
`ILLUSION_ASSET_OVERRIDE` that `tools/fetch_assets.py` uses too:

```bash
python samples/shooter/tools/map_assets.py --override /path/to/my-packs
python samples/shooter/tools/map_assets.py --check   # which entries are there, copying and writing nothing
```

The committed mapping is for these packs; put each file at its path under `<override>/shooter/` (or directly
under `samples/shooter/assets/external/`):

| Path | File |
| --- | --- |
| `characters/swat_operator.glb` | the SWAT operator (`swat_operator_remastered.glb`): the player, the soldiers and the Guide |
| `weapons/ak47.glb` | the AK-47 (`ak47fbx.glb`): the rifle of the player and the soldiers |
| `weapons/mac10/` | the MAC-10 archive unpacked (`source/SM_MAC10.fbx` and `textures/`): the pistol |
| `animations/ual/UAL1_Standard.glb` | the Quaternius Universal Animation Library (CC0), its `Unreal-Godot` file: jog, crouch, roll, hit and talk |
| `animations/mixamo/breathing_idle.fbx`, `standard_walk.fbx` | the Mixamo clips Breathing Idle and Standard Walk |
| `animations/mixamo/rifle/` | the Mixamo Pro Rifle Pack, with `_` for the spaces in its names: `idle`, `idle_aiming`, `walk_forward`, `run_forward`, `idle_crouching`, `idle_crouching_aiming` and `walk_crouching_forward` hold the rifle of the player and the soldiers (the pistol uses the same stances) |
| `props/*.glb` | the forest props of the outpost: `tree`, `old_stump`, `broken_tree_log`, `tree_root`, `mossy_embankment`, `forest_ledge`, `mossy_branch`, `pine_branch`, `pine_cones` (the low levels of detail; the middle one of the pine branch) |
| `polyhaven/` | the CC0 textures and models of Poly Haven that `assets/manifest.json` pins (81 MB): `python tools/fetch_assets.py samples/shooter/assets/manifest.json` downloads them |

The operator's own base colour is nearly black (about 2% reflectance), so the committed mapping draws it with
`mapped/swat_operator.material`, its glTF material at three times the base colour: dark cloth under the
level's auto exposure. Its head gear and eyelashes are further skinned meshes of the file, drawn as `parts` on
the neck joint; its own rifle is not drawn. The pack's clips hold no weapon, so the mapped player and
soldier graphs turn their `aim` layer to `Override`: the placeholder's hold and aim poses replace the upper body,
and the rifle lies in both hands instead of hanging at the side.

The mech and the creature keep their placeholders until their packs are mapped. A saved game keeps
the asset paths of its saved Entities, so a slot saved with the pack folder shows nothing for them where the
folder is missing.

## How it is built

- `tools/make_assets.py` writes the placeholders: the rigged figures of the player, the soldier, the mannequin
  that carries the human clips, the mech and the creature with their own clips, the animation graphs, the
  ragdoll profiles and the behaviour trees; through `tools/make_effects.py`, the sounds, the music, the sprites
  and the decals.
- `tools/make_scene.py` writes `build.jsonl`, the editor commands that build `assets/scenes/range.scene`,
  `outpost.scene` and `facility.scene` and bake their navmeshes (the mech walks one of its own), and the UI
  scenes `ui.scene` and `menu.scene`.
- `tools/make_kit.py` writes the level kit `assets/models/kit.gltf` (terrains, buildings, walls, props, pines)
  and the sign atlas `assets/textures/signs.png`; `make_scene.py` places its pieces.
- The scenes are lit by a `SkyAtmosphere` with a slow `DayNightCycle` and graded by `PostEffects`; the
  facility's floodlights are `PointLight`s with a `LightAnimator` that follows the day and night.
- `modules/shooter` is the game module: `Player.cpp`, `Weapons.cpp`, `Damage.cpp` and `Combat.cpp` (the player,
  the weapons and the damage), `Enemies.cpp` (the tuning and the pure rules of the enemies), `Soldiers.cpp`,
  `Mechs.cpp` and `Creatures.cpp` (the enemies), `Dialogue.cpp` and `Npc.cpp` (the conversations),
  `Missions.cpp` and `MissionRun.cpp` (the missions, checkpoints and the scene change to the next mission),
  `Ui.cpp` and `UiRules.cpp` (the UI flow and its pure rules), `Effects.cpp` (the effects, sounds and music),
  `Mapping.cpp` (the real assets of `mapping.json`).

```bash
python samples/shooter/tools/make_assets.py
python samples/shooter/tools/make_kit.py
python samples/shooter/tools/make_scene.py
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
```

## How it is tested

`editor/tests/play/TestShooter.cpp` runs the module on the range in fixed-step Play mode with the scripted
input tracks of `assets/data/autoplay`, each twice to show that the result is the same: the weapons on the
targets; the fights with the soldier, the mech and the creature, each won and lost; the conversation with
the Guide, whose lines must show in order; the outpost to its end and to a death; and both missions in a row:
`outpost.json`, the scene change, then `facility.json` to the extraction, with the player's weapons and health
carried over and a checkpoint of the facility saved and loaded. A small pack folder generated from the
placeholders (the soldier with Mixamo joint names as the player, the creature as the rifle) shows the mapping at
work: what the folder has replaces its placeholder, what it lacks keeps it (a part whose mesh is missing is
not made), the props hide the Entities they replace, and without the folder nothing changes. The UI flow is tested from the main menu: it starts the first mission behind the loading screen, the
HUD follows the health, the ammunition, the hits and the view, the pause menu saves into a slot and loads it
back, the mission-complete panel shows and returns to the main menu, Continue loads the saved game through
its mission's scene, the settings change the game's settings, and every string resolves in English and Turkish.
The presentation is counted: every shot flashes, traces and sounds, every hit on the level leaves a bullet hole,
the mech's telegraphs whine and its wreck explodes once, the music turns to combat and back, the steps sound on
each ground. Where the owner's pack folder is, one more test checks the operator's material and the rifle in
its hands and plays both missions with it. `editor/tests/gpu/TestShooterGpu.cpp` compares the outpost, the
facility and a burst on the range with golden images, and `tests/gpu/TestShooterGame.cpp` runs the exported
`shooter_game` for fixed frames with a screenshot.
`tools/test_tools.py` tests the scripts, `map_assets.py` and the data; CI runs it.
