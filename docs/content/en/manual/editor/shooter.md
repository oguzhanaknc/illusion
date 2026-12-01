# Shooter Project

`samples/shooter` is a third-person shooter built only from engine features and the code of its game module
([ADR 0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md)). It is being
built in steps; so far it is a greybox test range with the player, three kinds of enemy and a friendly NPC
who gives the mission. Every asset is a placeholder generated from numbers, so the project runs without any
download.

## Running it

```bash
illusion_editor --project samples/shooter
```

Build the module with **Modules → Build Modules** and press **Play**. Click the Game view to capture the
mouse (Shift+F1 frees it).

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
- `dialogue.json`: how near the player must be to talk (`talkRadius`), how far away a conversation ends
  (`leaveRadius`), how near an NPC looks at the player (`lookRadius`), and per NPC (by Entity name) its lines.
  A line names string table keys, never the text:

```json
{"speaker": "shooter.dialogue.guide", "text": "shooter.dialogue.mission.greeting", "seconds": 3.0}
```

The text lives in `assets/locales/en.json` and `tr.json`, the game's [string tables](../localization.md);
the prompt and the subtitles show in the language the player picked.

## How it is built

- `tools/make_assets.py` writes the placeholders: the rigged figures of the player, the soldier, the mannequin
  that carries the human clips, the mech and the creature with their own clips, the animation graphs, the
  ragdoll profiles and the behaviour trees.
- `tools/make_scene.py` writes `build.jsonl`, the editor commands that build `assets/scenes/range.scene` and
  bake its two navmeshes.
- `modules/shooter` is the game module: `Player.cpp`, `Weapons.cpp`, `Damage.cpp` and `Combat.cpp` (the player,
  the weapons and the damage), `Enemies.cpp` (the tuning and the pure rules of the enemies), `Soldiers.cpp`,
  `Mechs.cpp` and `Creatures.cpp` (the enemies), `Dialogue.cpp` and `Npc.cpp` (the conversations).

```bash
python samples/shooter/tools/make_assets.py
python samples/shooter/tools/make_scene.py
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/shooter replay samples/shooter/build.jsonl
```

## How it is tested

`editor/tests/play/TestShooter.cpp` runs the module on the range in fixed-step Play mode with the scripted
input tracks of `assets/data/autoplay`, each twice to show that the result is the same: the weapons on the
targets; the fights with the soldier, the mech and the creature, each won and lost; and the conversation with
the Guide, whose lines must show in order. `tools/test_tools.py` tests the scripts and the data; CI runs it.
