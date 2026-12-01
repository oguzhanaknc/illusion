# Shooter project

A third-person shooter built only from engine features and the code of its game module (ADR 0069). So far it is
the player on a greybox test range: walk, sprint, crouch and roll, an over-the-shoulder camera with an aim zoom
and a shoulder swap, and two weapons with hitscan fire, spread, recoil, ammunition and reload; health, hit
reactions and death into a ragdoll; and a soldier that patrols, hears shots and footsteps, chases, takes cover
and shoots back.

```bash
python samples/shooter/tools/make_assets.py   # regenerate the placeholder assets (committed)
python samples/shooter/tools/make_scene.py    # regenerate build.jsonl, then replay it:
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
python tools/fetch_assets.py samples/shooter/assets/manifest.json   # the CC0 packs, once they are pinned
```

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
  hit, and stops its tree and navigation when it dies.
- `assets/data/weapons.json`: the tuning of the rifle and the pistol (damage, rounds per minute, magazine,
  reserve, reload time, range, the noise of a shot, the aim camera's field of view, spread and recoil in
  degrees), read by
  `parseWeapons()`, whose errors name the JSON path. The module reads it when the game starts through
  `SceneService::fileSize()` and `readFile()`; a broken file is logged and leaves the player unarmed.
- `assets/data/enemies.json`: the player's health and regeneration and, per kind of enemy (named as the tag of
  its Entities), its health, head zone, speeds, turn rate, stagger, where it may take cover and its weapon
  (damage, rounds per minute, burst, spread, range, aim time). The module reads it like `weapons.json`.
- `assets/data/autoplay/*.json`: the scripted input tracks of the tests (`input.inject` params by frame):
  `range.json` (the weapons and the movement), `fight_won.json` and `fight_lost.json` (the fight with the
  soldier, won and lost).
- `assets/models/player.gltf` and `assets/animations/mannequin.gltf`, made by `make_assets.py` from numbers:
  the player, a figure of boxes skinned to a humanoid skeleton, and a mannequin 12 % taller with Mixamo-style
  joint names that carries the clips `idle`, `walk`, `run`, `crouch_idle`, `crouch_walk`, `roll`, `hold` and
  `aim`. The player plays them retargeted (ADR 0065), as it will play the clips of a fetched pack.
  `assets/animations/player.animgraph`: a base layer (locomotion blended by `speed`, crouching, the roll) and
  an additive aim layer over the upper body that lifts the weapon to the eye.
- `assets/models/soldier.gltf` (the player's figure with a helmet and a vest), `assets/animations/soldier.animgraph`
  (locomotion, a crouch behind cover, the aim and reaction layers), `assets/animations/humanoid.ragdoll` (the
  ragdoll of both figures) and `assets/ai/soldier.behavior` (fight, investigate, patrol), all made by
  `make_assets.py`.
- `assets/scenes/range.scene`, built by `build.jsonl` (`make_scene.py`): a floor, walls, cover and three
  targets of built-in meshes, two cover points (tagged `cover`), the navmesh of the range
  (`assets/navigation/range.navmesh`, baked by `nav.bake`) and the `Soldier` with its rifle; the `Player`
  (`CharacterController`, `CharacterMovement` without action names, since the module writes its input,
  `Footsteps`, `AiStimulus`), its `Body` (`Animator`, `Aim`, `Ragdoll`, and the `rifle` and `pistol` on the right
  hand through `BoneAttachment`s, named as in `weapons.json`), the `Shoulder Camera` and the `Aim Camera`
  (virtual cameras on spring arms that follow the `Player`) and the `Camera` with the `CameraBrain`.
- `assets/manifest.json`: the pack for the shared fetcher `tools/fetch_assets.py` (a download cache outside the
  repository, `--override` for your own packs), fetched into `assets/external/` (git-ignored). It lists no files
  until the CC0 sources are approved; CI and the tests use only the placeholders.
- `settings/physics.json` puts characters and ragdolls on layers that do not collide.
- `editor/tests/play/TestShooter.cpp` tests the weapon, damage and cover rules and runs the module on the range
  with the autoplay tracks (the targets hit with both weapons, the reload, the movement, the cameras; the
  soldier hearing, chasing, taking cover, shooting and hitting, the fight won and lost into ragdolls; each the
  same twice); `tools/test_tools.py` tests both scripts and the data (CI runs it). `shooter_game`
  (`samples/CMakeLists.txt`) is the exported game.
