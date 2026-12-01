# Tech Demo Project

`samples/techdemo` is a first-person walk through a clearing in a fir forest that turns from day to night:
firs, grass and ferns bend in the wind, the low sun shines through the trunks at dusk, fireflies come out,
a campfire crackles and lights the trees, neon hoops hum, glowing orbs roll when you push them, and a creature
that lives at the edge of the clearing comes after you when it sees or hears you. It brings together the
[SkyAtmosphere](../rendering.md#day-and-night), [Wind](../rendering.md#wind),
[GPU particles](../particles.md#gpu-simulation), physics, audio, [mouse look](../actions.md#mouse-look),
navigation, AI and animation.

![The clearing at eleven in the morning](../../images/techdemo/day.png)

![Half past five: the sun goes down behind the firs](../../images/techdemo/dusk.png)

![The same view at night: fireflies, lanterns, neon and the campfire](../../images/techdemo/night.png)

## Running it

The trees, plants, rocks, dead wood, props and the forest floor are CC0 assets from Poly Haven. They are not
in the repository: download them first (about 900 MB, once), then open the project:

```bash
python samples/techdemo/tools/fetch_assets.py
illusion_editor --project samples/techdemo
```

The script is the tech demo's pack of the shared fetcher `tools/fetch_assets.py`: a download goes through a cache
folder outside the repository (`ILLUSION_ASSET_CACHE`, else a folder of your user cache), so a second checkout does
not download it again, and a file in `$ILLUSION_ASSET_OVERRIDE/techdemo/<path>` (or `--override <folder>`) is used
instead of the download, for your own copy of a pack. Every download is checked against the pinned size and SHA-256;
nothing it fetches is committed. `--check` only verifies what is there.

Build the module with **Modules → Build Modules** and press **Play**. Click the Game view to capture the
mouse (Shift+F1 frees it).

| Action | Keyboard and mouse | Gamepad |
| --- | --- | --- |
| Look | mouse | right stick |
| Walk | W A S D | left stick |
| Run | Shift | left stick button |
| Jump | Space | South (A, Cross) |
| Speed up time (×20) | T | North (Y, Triangle) |

A full day lasts six minutes.

The player is a `CharacterController` with a [`CharacterMovement`](../characters.md#character-movement) that reads
the actions the module defines (walk 3.2 m/s, run 6.5 m/s, jump 5 m/s, at once and with full control in the air)
and bobs its child, the `Eye Point` the first-person camera follows; the module only tilts the `Eye Point` up and
down. Its [`Footsteps`](../characters.md#footsteps) step every 0.8 m.

Escape (or East) opens the pause menu: Resume, Save game, Load game, the master volume, the language and Quit.
While it shows the game is paused ([the game clock](../runtime.md#the-game-clock)): the sky's clock, the walker,
the creature, physics, particles and the sound effects stand still, the menu keeps running. The player, the sky's clock, the orbs and the lanterns carry the
[`Saved` tag](../saved-games.md), so **Save game** keeps where you stand, the time of day and where you pushed
things, in one slot; **Load game** is dimmed until a slot exists. Velocities, fireflies and sounds start over
after a load.

## What is in it

- **Terrain**: a flat clearing in a bowl of hills, with a triangle-mesh collider, covered with the Poly Haven
  needle litter of a pine forest.
- **Forest**: 110 tall firs (13 to 19 m), 80 young firs, 14 broad-leaved trees and 36 saplings, all Poly Haven
  models with a cylinder collider each. Every part of a tree shares one `windSway`, matched to its height, so
  trunks and needles bend together; leaves and needles also flutter (`windFlutter`). Leaves, needles and
  undergrowth let the low sun through (`diffuseTransmission`), so they glow yellow-green against it.
- **Undergrowth**: about 14,000 grass tufts, ferns, bushes, nettles, flowers (celandine, dandelion,
  periwinkle), weeds, roots, dry branches and bark, scattered with a fixed seed. The undergrowth is thinner on
  the hills, which are only seen from afar.
- **Rocks and dead wood**: rock faces on the hills, boulders, mossy rocks, fallen logs, stumps and root
  clusters, solid through convex-hull colliders.
- **Sky**: a `SkyAtmosphere` whose [`DayNightCycle`](../rendering.md#day-and-night) runs a day in six minutes; the sun sets behind the neon gate, lights the
  day and casts the shadows, the moon the night. `VolumetricFog` turns its light into shafts between the trunks.
- **Campfire**: logs leaning over the embers in a ring of stones, flame, ember and smoke emitters (the embers
  and smoke drift downwind), a point light whose [`LightAnimator`](../rendering.md#animated-lights) flickers and dances with the flames and casts soft, moving
  [shadows](../rendering.md#point-light-shadows), and a looping crackle. Two fallen trunks and a stump to
  sit on, a woodpile and an axe in a stump.
- **Night**: 5,000 GPU fireflies, three lanterns that brighten at dusk by themselves (their `LightAnimator`s follow the day and night) and cast shadows, crickets.
- **Neon**: a gate, three hoops and bars in cyan, magenta and violet, with HDR emission that blooms.
- **Physics**: the orbs and lanterns are dynamic bodies the player pushes. The session holds physics until the
  terrain's collider is cooked ([Loading and scene changes](../runtime.md#loading-and-scene-changes)), so they
  do not fall through it, and the walker stands still until the scene is ready.
- **Creature**: a wolf-like animal with a den at the edge of the clearing, behind the campfire (below).

### The creature

The creature wanders around its den, follows you when it sees or hears you, and goes home when it loses you.
It is made of the engine's [navigation](../navigation.md), [AI](../ai.md) and [animation](../animation.md):

- **Navmesh**: the Entity *Clearing Navigation* has a `NavMeshSurface` of 40 × 40 m over the clearing, baked by
  `build.jsonl` into `assets/navigation/clearing.navmesh` (committed). The *Campfire Area* is a `NavArea` volume
  of area 1 around the fire, whose cost the surface sets to 25: the creature walks around the fire rather than
  over it, unless there is no other way.
- **Body**: a rigged model of boxes (`assets/models/creature.gltf`) with the clips `idle`, `walk` and `run`.
  Its animation graph (`assets/animations/creature.animgraph`) blends them by the parameter `speed`, which the
  `NavAgent` sets to its speed every update (`speedParameter`), so the legs keep pace with the ground.
- **Movement**: a `NavAgent` with the `Character` drive steers its `CharacterController`. The module gives it
  1.4 m/s while it wanders and 4.2 m/s while it chases.
- **Senses**: an `AiPerception` sees 9 m ahead in a cone of 120 degrees, blocked by trees and rocks, and hears
  noises. The player has an `AiStimulus`; its `Footsteps` report every step as a noise, heard within 7 m when
  you walk and 15 m when you run.
- **Behaviour**: a `BehaviorAgent` runs `assets/ai/creature.behavior`, three branches in order of priority:
  *chase* (run to the player and growl, an action the module answers), *return* (search where it sensed you
  last, sniff, then go home) and *wander* (a random point within 4 m of its den, then a rest). Its `home` key is
  the den, a starting value of the agent.

While it chases you, the HUD says so. The pause menu stops it, as it stops the clock: the module disables its
`BehaviorAgent` and stops its `NavAgent`, and lets it go on when the menu closes. While the scene loads, the session
holds its tree and navigation itself.

### Lighter trees

The Poly Haven trees are made for close-ups: one fir has four million needle triangles. `fetch_assets.py`
therefore writes lighter copies of them (`*_lite.gltf`) next to the downloads. Needles and leaves are cards
that share no vertices with each other, so the script keeps an evenly spread part of the cards and enlarges
each one about its centre to make up for the leaf area it drops; trunks and branches stay as they are. The
engine's [levels of detail](../rendering.md#levels-of-detail) thin these cards further with distance; firs
on the hills, which the player never comes close to, have a `lodBias` of 2 so that they thin out sooner, and
only the trees near the clearing cast needle shadows. The script also bakes the models' texture transforms
(`KHR_texture_transform`) into their UVs.

With all of this, a night frame at 1280 × 720, with the shadows of the fire and the three lanterns, costs
about 30 ms on the GPU of a desktop RTX 4070 SUPER (shadows 12 ms, depth 6 ms, shading 11 ms).

## How it is built

Everything but the Poly Haven files is made by scripts with fixed seeds:

- `tools/fetch_assets.py` is the tech demo's manifest for the shared fetcher: it downloads the pinned Poly Haven files (size and SHA-256 checked), merges each plant's
  colour and alpha maps into RGBA leaf textures and writes the lighter trees.
- `tools/make_assets.py` writes the terrain, neon, logs, the sprites, the sounds and the creature with its
  animation graph and behaviour tree, and provides `terrain_height()`.
- `tools/make_scene.py` writes `build.jsonl`, the editor commands that create the materials and the scene,
  placing everything on the ground with `terrain_height()`. The creature, its navmesh and the HUD's alert come
  last, then the lights' animators, so that the ids of everything else stay the same.
- `modules/techdemo` is the game module: walking, looking, fast time, the night's fireflies and crickets, the
  creature's footsteps, speeds and growls.

To change the scene, edit a script and rebuild:

```bash
python samples/techdemo/tools/make_assets.py
python samples/techdemo/tools/make_scene.py
illusion_ctl --launch illusion_editor --editor-arg --headless --editor-arg --no-gpu --editor-arg --deterministic --editor-arg --project --editor-arg samples/techdemo replay samples/techdemo/build.jsonl
```

`tools/test_tools.py` tests the scripts; CI runs it.
