# Game Runtime

A `GameSession` is one running game: the World it plays in, with the physics, audio, input actions, asset
resolvers and [game modules](modules.md) that run it. The editor's Play mode and the exported player create
the same session, so a game steps through the same systems in the same order wherever it runs (ADR 0042).

Header: `#include <illusion/runtime/GameSession.hpp>` (library `illusion::runtime`)

## Running a game

```cpp
illusion::reflectRuntimeStructs();
illusion::ProjectSettings settings;
if (auto loaded = illusion::loadProjectSettings(files, settings); !loaded)
{
    return fail(loaded.error());
}

illusion::GameSessionDesc desc;
desc.jobs = &jobs;
desc.files = &files;
desc.settings = settings;
desc.modules = &modules;           // null runs no game code
desc.streamer = &streamer;         // background loads of clips and physics meshes
desc.renderAssets = &renderAssets; // null when nothing renders (servers, tests)
desc.gamepads = gamepads.get();
desc.uiAssets = &uiAssets;         // fonts and images of the UI; null draws solid colours only
desc.scene = "assets:/scenes/level1.scene"; // the file loaded below: currentScene(), named by saves
auto session = illusion::GameSession::create(desc);
if (!session)
{
    return fail(session.error()); // for example, the input actions asset cannot be read
}

illusion::loadScene((*session)->world(), sceneJson);
(*session)->start(); // modules start() on the World
while (running)
{
    streamer.update();
    gamepads->update(window.isFocused());
    (*session)->keyboardMouse() = window.input();
    (*session)->setInputFocus(window.isFocused());
    (*session)->setUiFrame({window.framebufferSize()});
    (*session)->update(frameSeconds);
    renderer.render((*session)->world());
}
(*session)->stop(); // the destructor stops it too
```

`create()` builds an empty World and its systems from the project settings and loads the input actions
named by `InputSettings::actions` and the locale files. Load the scene into `world()`, then `start()` attaches the World to the
`ModuleHost` as a Simulation World with seven services, which modules reach with `context.service<T>()`:
`PhysicsService`, `AudioService`, `ParticleService`, `InputService`, `SceneService`, `UiService` and `NavService` (over `navigation()`; see the
[scripting API](../reference/scripting-api.md)); with `GameSessionDesc::streamer` it adds `AnimationService`,
with `GameSessionDesc::store` `StoreService` ([Store services](#store-services)), and with `GameSessionDesc::saves`, a `SaveSystem`, `SaveService` (saved
games, ADR 0058; the player keeps them in `user:/saves`, Play mode in `cache:/saves`). A module that calls `SceneService::requestExit()` ends
the game: `exitRequested()` of the session turns true, and the host stops after that update.

The host keeps what it shares with other views: it updates the `AssetStreamer` and the `GamepadSystem`
once per frame, and it renders the World.

## Step order

Every `update(deltaSeconds)` runs:

| Step | What happens |
| --- | --- |
| 0. Scene | A [scene change](#scene-changes) whose file is there swaps in; after a scene loads, the loaders see it and [readiness](#loading-and-scene-changes) is checked; the scene events since the last Modules step become those of `SceneService::pollEvents()` |
| 1. Input | The `InputActions` read `keyboardMouse()` and the gamepads; while the last update showed a modal canvas, only the `ui.*` actions get input |
| 2. Modules | `ModuleHost::update()` on the World; then Entities created without an `EntityGuid` get one |
| 3. Saves | With `GameSessionDesc::saves`: loads the save thread finished replace the saved Entities and finished requests become the next update's `SaveService` events; then the `save`, `load` and `remove` calls of step 2 are sent in call order, each `save` capturing the World now. With `fixedStep` it first waits for the save thread, so results always arrive in the next update |
| 4. Characters | While started and the clock runs: in Play mode the input actions named by each `CharacterMovement` fill its `CharacterMovementInput`; `updateCharacterMovement()` turns the characters, sets their velocities (they stand still while the scene is loading) and bobs their heads; then, while not loading, `updateFootsteps()` takes the steps of the `Footsteps` Entities, plays their sounds per surface type and reports their noises for the AI step. See [Characters](characters.md) |
| 5. Lights | While started and the clock runs (also while the scene is loading): `updateDayNight()` advances the clock of each `DayNightCycle` on its `SkyAtmosphere` and updates its `DayNightState`; then `updateLightAnimators()` sets the intensity and position of the `PointLight`s of the `LightAnimator`s. See [Animated lights](rendering.md#animated-lights) |
| 6. AI | `AiWorld::update()` (ADR 0062; with `fixedStep` it first waits for navmeshes and behaviour tree loads) perceives with line-of-sight raycasts through physics and ticks the `BehaviorAgent` trees while the session is started and the scene is not [loading](#loading-and-scene-changes); their moves become the `NavAgent` destinations of the Navigation step. `ai()` gives the `AiWorld` to the host |
| 7. Navigation | `NavWorld::update()` ([Navigation](navigation.md#in-a-game-session); with `fixedStep` it first waits for navmesh bakes and loads) moves the crowd while the session is started and the scene is not loading. Then, while started, a `NavAgent` whose `drive` is `Character` gives its `CharacterController` the horizontal part of `NavAgentState::velocity` (`setCharacterVelocity()`, its vertical velocity kept; none while it crosses a link), and an agent with a `speedParameter` sets that Float parameter of its animation graph to its speed. `navigation()` gives the `NavWorld` to the host |
| 8. Animation | With `GameSessionDesc::streamer`: while started, [foot placement](animation.md#foot-placement) first casts rays below the feet of each `FootPlacement` and writes where they meet the ground; a [ragdoll](animation.md#ragdolls) whose `active` turned false is released; then `AnimationWorld::update()` poses the Animators (spring bones, look-at, IK and the ragdoll blend are stages of each pose) (see [Animation](animation.md#the-animator)); their `time` and [graphs](animation.md#animation-graphs) advance while the session is started. Then, while started, **root motion**: an Entity whose `AnimationPose` has `rootTranslation` or `rootYaw` turns about +y by the yaw; with a `CharacterController` it gets the translation divided by the step as its horizontal velocity (`setCharacterVelocity()`, its vertical velocity kept, so gravity still works), otherwise the translation is added to its `Transform` (its `LocalTransform` follows when it has a parent); the translation of a `NavAgent` whose drive is `Character` or `Transform` is not applied; then Entities attached to joints ([sockets](animation.md#sockets)) take their `Transform` from their moved parents, so kinematic bodies on them follow in this step; last, a `Ragdoll` that turned `active` is started from the pose and motion of this update (the root motion and `CharacterController` of an active ragdoll are suspended). `animation()` gives the poses to the renderer and host tools |
| 9. Physics | `PhysicsWorld::update()`: bodies sync with the World, step (a zero step while the scene is loading) and write their Transforms; then the poses of the running ragdolls go to the `AnimationWorld`, which blends them in at the next Animation step |
| 10. Hierarchy | `updateTransformHierarchy()`: children follow their parents, `Disabled` becomes `Inactive` |
| 11. Cameras | While started, `CameraWorld::update()` (ADR 0064) moves every `CameraBrain`'s Camera to its live virtual camera, blending and shaking; spring arms cast spheres through physics that pass through the follow target's own bodies, orbits and arms read their look actions (Play mode), and the composer frames for the aspect of `setUiFrame()`. `cameras()` gives the `CameraWorld` to the host, see [Cameras](cameras.md) |
| 12. Decals | While started, `DecalPool::update()` (ADR 0066) ages the decals game code spawned through `DecalService`, fades and retires them and moves the attached ones with this update's Transforms. `decals()` gives the pool to the host, which passes it to the renderer as `RenderView::decals`; see [Decals](decals.md#decals-spawned-by-game-code) |
| 13. UI | `UiWorld` takes the main camera for its anchors ([World-space anchors](ui.md#world-space-anchors)), lays out the UI Entities for the frame of `setUiFrame()`, handles the pointer and the actions `ui.navigate`, `ui.submit` and `ui.cancel` (Play mode), and records the draw list (`ui()`), see [Game UI](ui.md) |
| 14. Particles and audio | `ParticleWorld::update()` and `AudioWorld::update()`: sources follow their Entities, the listener moves, music starts and mixer snapshots blend on the real step ([Music](audio.md#music)) |
| 15. Resolvers | Asset references become runtime Components (`Collider` meshes, `MeshRenderer` → `RenderMesh`); the materials of the spawned decals are resolved (`RenderAssetResolver::resolveDecals()`) |
| 16. Loading | The scene changes asked for in this update start streaming, and readiness is checked again |

The session's `localization()` holds the string tables of the project's `assets:/locales/*.json`, which
`create()` reads: the keys of every file, with the English text of `en.json`. `UiText::key` is looked up
there ([Game UI](ui.md#literal-and-localized-text)); `ui()` gives the draw list that the host draws over the
scene.

Afterwards the pressed and released edges of `keyboardMouse()` are cleared, so the host writes the next
frame's input on top of the held keys. `updateCount()` and `time()` count the updates and the game time;
the steps from AI to Audio run on the [game clock](#the-game-clock).

## Modes and determinism

| Setting | Effect |
| --- | --- |
| `GameSessionMode::Play` | The whole game |
| `GameSessionMode::Simulate` | No input and no modules: physics moves bodies, no game code runs |
| `fixedStep = true` | Each `update()` advances exactly one physics step, whatever time passed (none while paused, scaled by the time scale) |
| `seed` | With `fixedStep`, Entities created while running get EntityGuids from this seed, including the scenes and prefabs game code instantiates through `SceneService` |

With `fixedStep`, the same scene, input and seed give the same World: tests hash the saved scene after 600
steps and compare. This holds on one build and machine; results across platforms may differ.

## The game clock

Each `update()` reads the pause and the time scale that game code set through
`SceneService::setPaused()` and `setTimeScale()` (or the host through `GameSession::setPaused()` and
`setTimeScale()`) during the updates before it, so a change applies from the next update on (ADR 0068). The
real step is `deltaSeconds` (the physics step with `fixedStep`); the **game step** is 0 while the game is
paused or its time scale is 0, and the real step times the time scale (0 to `kMaxTimeScale`, 4) otherwise.

| Runs on | Steps |
| --- | --- |
| Game time | AI, Navigation, Animation (Animator clocks, root motion), Physics, Cameras, Decals, the wind, Particles and Audio; while the game step is 0 the trees, the crowd and the Animators do not advance |
| Real time | Input, Modules, UI (transitions, key repeat) and the blends of mixer snapshots |

Modules get both steps: `context.realDeltaSeconds()` (the `deltaSeconds` argument of `update`) and
`context.gameDeltaSeconds()`. A pause menu pauses the game and keeps animating itself on real time:

```cpp
void update(illusion::ModuleContext& context, illusion::f64)
{
    illusion::SceneService* scenes = context.service<illusion::SceneService>();
    if (scenes != nullptr && pauseMenuOpened)
    {
        scenes->setPaused(true); // from the next update on
    }
    const illusion::f64 game = context.gameDeltaSeconds(); // 0 while paused
    const illusion::f64 real = context.realDeltaSeconds(); // menus, fades, the frame-time readout
    timer.seconds += game;
    menuFade.seconds += real;
}
```

While the game is paused, `AudioWorld::setGamePaused()` pauses the buses that `AudioSettings::pausableBuses`
marks (Sfx, Ambience and Dialogue by default); Music and Ui keep playing. A bus paused with `setBusPaused()`
stays paused either way. `time()` counts game time, `realTime()` real time.

A paused update is a zero step, not a skipped one: with `fixedStep`, a session paused for some updates ends
in the same state as one that was never paused, and half the time scale moves the game as far in two updates
as one update at full speed.

In the editor, the command `game.clock` shows and sets the game clock of a running Play session, as the game's own
pause menu would; it is not `play.pause`, which stops the whole session, nor `play.set_time_scale`, which scales
the frame time the editor gives the game. A change applies from the next update, so a session paused with
`play.pause` shows it after `play.step`:

```json
{"method": "game.clock", "params": {"paused": true, "timeScale": 0.5}}
```

## Finding Entities

`SceneService::find(name)` returns the Entity with that `Name` (the lowest Entity index when several have it,
Inactive ones included, a null Entity when none has it); `findAll(name, span)` writes all of them in Entity index
order. The saved `Tags` Component gives an Entity up to four tags (`Tags::values`, empty entries unused; a tag
follows the rules of names), and `findTagged(tag, span)` finds them. Both write as many Entities as fit and
return how many there are:

```cpp
illusion::SceneService* scenes = context.service<illusion::SceneService>();
if (scenes == nullptr)
{
    return;
}
const illusion::Entity player = scenes->find("Player"); // null when there is none
std::array<illusion::Entity, 32> enemies{};
const illusion::u32 total = scenes->findTagged("enemy", enemies);
for (const illusion::Entity enemy : std::span(enemies).first(std::min<illusion::u32>(total, 32)))
{
    // ...
}
```

The session keeps an index of names and one of tags, rebuilt when an Entity with a `Name` (or `Tags`) is
created or destroyed, the Component is added or removed, or `world.markChanged<Name>()` announces written
values; lookups between such changes do not allocate. Game code that renames an Entity calls
`markChanged<Name>()` (editor commands do); without it the old name no longer finds the Entity, but the new one
does only after the next change. `hasTag(tags, tag)` (`illusion/ecs/Tags.hpp`) tests one Entity.

## Loading and scene changes

Colliders are cooked from their models, and navmeshes, behaviour trees and animation graphs load in the
background, so on its first frames a scene is not all there yet. After the host's scene and after every scene
change the session is **loading** until no `Collider` waits for its cooked mesh, no `NavMeshSurface` for its
data, tiles or bake, no `BehaviorAgent` for its tree and no `Animator` for its model or graph (a load that
fails counts as done). While it loads and the project setting `holdUntilReady` (`settings:/loading.json`, on by
default) is on, the AI, Navigation and Physics steps do not advance: dynamic bodies and characters stay where
the scene put them, so nothing falls through a floor that is still cooking. Animation, particles, audio, UI
and modules run, so a module can show a loading screen:

```cpp
illusion::SceneService* scenes = context.service<illusion::SceneService>();
if (scenes != nullptr && !scenes->isReady())
{
    loadingBar.fill = scenes->loadingProgress(); // 0 to 1
    return;                                      // the game waits too
}
```

`isReady()` turns true in the first update in which nothing is outstanding; `loadingProgress()` grows from 0
with the loads that finished and is 1 when ready. The first update after a load lets every loader see the
scene before it decides, so a scene with nothing to load is ready at once. With `fixedStep` that update waits
for the loads instead (as the host waits for the streamer), so a fixed-step session is ready in its first
update and runs repeat. With `holdUntilReady` off nothing waits, but `isReady()` and `loadingProgress()` still
tell.

### Scene changes

`SceneService::loadScene(path, options)` replaces the running scene with another scene file. It returns false,
with the reason in `lastError()`, when there is no `.scene` file at the path; otherwise the file streams
through the `AssetStreamer` while the old scene plays on, and at the start of the first update that has it
(with `fixedStep`, the next update) the swap happens:

1. Every Entity is replaced by the new scene's, except those with the saved `Persistent` tag
   (`illusion/ecs/Persistent.hpp`) and their descendants, in one `loadScene()` call that changes nothing when
   the file cannot be loaded. A kept Entity whose parent goes becomes a root; kept roots follow the new
   scene's roots.
2. The new scene's Entities keep the ids of the file, so saved games apply to them. A file with an Entity
   whose id a kept Entity has fails.
3. The decals game code spawned are cleared, `currentScene()` names the new file, and the scene is loading
   as above.

```cpp
// The player, its camera rig and the module's own state Entity carry illusion::Persistent.
illusion::LoadSceneOptions options;
options.holdCurrent = true; // the old scene stands still behind the loading screen
if (!scenes->loadScene("assets:/scenes/level2.scene", options))
{
    ILL_LOG_ERROR("Game", "{}", scenes->lastError());
}
```

| Option | Default | Effect |
| --- | --- | --- |
| `keepPersistent` | true | The `Persistent` Entities move into the new scene; false replaces them too (back to the main menu) |
| `holdCurrent` | false | The old scene stands still from the request on, as while loading |

From the request until the new scene is ready, `isReady()` is false (`loadingProgress()` is 0 until the swap).
`pollEvents(span)` gives the steps since the last update's modules ran, their strings valid until the next
update:

| Event | When |
| --- | --- |
| `Progress` | Once per loading update, with `SceneEvent::progress` |
| `Swapped` | The new scene replaced the old one at the start of this update: handles of the replaced Entities are dead, find the new ones (kept Entities keep theirs) |
| `Ready` | Everything the scene needs is loaded; also for the host's first scene |
| `Failed` | The file could not be read or loaded (`SceneEvent::error` says why, in English); the old scene stays and is ready |

A request replaces one that has not swapped in yet. Entities a module keeps its state in (as the tech demo's
`Tech Demo` Entity) need `Persistent` too, or the change replaces them. A [saved game](saved-games.md) of
another scene loads that scene the same way before it is applied.

In the editor, `game.load_scene` does the same in a Play session and answers when the new scene is ready, or fails
with the reason (a scene file that cannot be read, or whose Entity has the id of a kept one). The edited scene is
not touched. The [tutorial](../tutorials/settings-menu-and-loading-screen.md) builds a loading screen on the events:

```json
{"method": "game.load_scene", "params": {"scene": "assets:/scenes/level2.scene", "holdCurrent": true}}
```

### Player spawns

A level whose player comes from another one cannot be played on its own, and a main menu has no player to
bring along. The saved `PlayerSpawn` Component (`illusion/runtime/PlayerSpawn.hpp`) is where a level makes its
player: when the scene starts (`GameSession::start()`, before the modules start) or swaps in, each active
`PlayerSpawn`, in the order of its id and once per tag:

- when an Entity tagged `tag` (`Tags`) is `Persistent`, or under a `Persistent` parent, and came along through
  the scene change, stands its root at the spawn (its position and facing; a character also stops) if
  `placeArriving` is on;
- otherwise instantiates `prefab`, a `.prefab` or a scene file (a scene file may hold several roots: the player
  and its cameras), with new ids and places each root relative to the spawn, so a root at the origin of the file
  stands at the spawn.

| Field | Default | Meaning |
| --- | --- | --- |
| `prefab` | none | What to instantiate |
| `tag` | `player` | The tag of the Entity that stands for the player |
| `placeArriving` | true | Moves a player that came from the last scene to the spawn |

```cpp
// The level's "Player Start": the player prefab holds the Player (tagged "player") and its cameras, all
// illusion::Persistent and illusion::Saved, placed about the origin.
illusion::PlayerSpawn spawn;
spawn.prefab = illusion::AssetRef("assets:/prefabs/player.scene");
spawn.tag = "player";
illusion::Transform at;
at.position = {0.0f, 0.0f, 26.0f};
world.create(illusion::Name{"Player Start"}, at, spawn);
```

The spawn runs in Play mode only, and once per scene: a player made by it carries `Persistent` (it comes along
into the next level, whose spawn then places it instead) and `Saved` (saved games hold it). When a
[saved game](saved-games.md) of another scene loads that scene, the spawns wait until the slot is applied in the
same update, so a slot that holds the player brings it back without a second one. A prefab that cannot be read
is logged and nothing is made.

## Input and focus

The game sees the keyboard and mouse that the host writes into `keyboardMouse()`: the window's input in the
player, a viewport-local copy in the editor's Game view, or injected keys in a test. `setInputFocus(false)`
hides both the keyboard and the gamepads from the actions, so held actions are released; with
`InputSettings::gamepadsInBackground` gamepads still reach the game without the focus.

The UI reads the same input ([Input and focus](ui.md#input-and-focus)). `create()` adds the actions `ui.navigate`,
`ui.submit` and `ui.cancel` with default bindings when the project's input asset lacks them. While the last
update showed an element on a modal canvas ([Modal canvases](ui.md#modal-canvases)), the session calls
`InputActions::setExclusivePrefix("ui.")` so that every other action reads as released, and clears it when
the canvas is gone.

While the last update left a `UiTextField` with the focus ([Text fields](ui.md#text-fields-scrolling-and-glyphs)),
the keyboard edits it: the keyboard bindings of `ui.navigate` and `ui.submit` are ignored so that the letters
bound to them are typed, only their gamepad bindings count, `ui.cancel` keeps all of its bindings, and every
other action reads as released.

The pointer is the cursor of `keyboardMouse()` times the `pointerScale` of `setUiFrame(frame, pointerScale)`,
in the pixels of the frame. The player passes the frame's size over the window's size; the editor's Game view
writes the cursor in the pixels of its image and passes 1. Without the input focus the UI sees no pointer.

### Cursor capture

A game asks for the mouse with `InputService::setCursorCaptured(true)` in gameplay, so that the cursor is hidden
and locked to the window and the mouse turns the view by its relative motion, and gives it back with `false` in
its menus, pause, loading screens and summaries. The request holds until the game changes it. The host keeps
the state in the session's `CursorCapture` (`GameSession::cursor()`): the cursor is captured while the game
asks, the window has the focus and the player has not let go. Losing the focus (Alt+Tab) lets go; a click into
the window or a new request takes it back. The [player](#the-player) applies it to its window with
`Window::setCursorMode()`; the editor's Game view captures only after a click into it and lets go with
**Shift+F1**, Pause and Stop, as before ([Play mode](editor/play-mode.md)). `isCursorCaptured()` tells the game
whether the cursor is captured now.

## Project settings

The settings are [reflected](reflection.md) structs, each in its own settings file under `settings:/`. A file that does
not exist keeps the defaults, so a new project needs none; `loadProjectSettings()` fails, naming the file,
on a file that cannot be read or holds invalid values.

| File | Struct | Fields |
| --- | --- | --- |
| `settings:/physics.json` | `PhysicsSettings` | `gravity`, `stepSeconds`, `maxStepsPerUpdate`, `layerNames`, `collisionMatrix` |
| `settings:/audio.json` | `AudioSettings` | `masterVolume`, `busVolumes` (Sfx, Music, Ambience, Dialogue, Ui), `pausableBuses` (per bus, paused with the game; [The game clock](#the-game-clock)), `maxVoices`, `speedOfSound` |
| `settings:/input.json` | `InputSettings` | `actions` (an [input actions asset](actions.md#input-actions-assets)), `gamepadsInBackground` |
| `settings:/render.json` | `RenderSettings` | `vsync`, `maxFramesPerSecond`, `renderScale`, `quality` (`Low`, `Medium`, `High` or `Ultra`: the samples of the cinematic effects), `depthOfField` (draw the scene's [depth of field](rendering.md#depth-of-field), on by default), `motionBlur` (draw the scene's [motion blur](rendering.md#motion-blur), on by default), `temporalAntiAliasing` (smooth edges, thin geometry and the noise of reflections over frames, off by default), `reflections` ([screen-space reflections](rendering.md#screen-space-reflections), on by default), `contactShadows` ([contact shadows](rendering.md#contact-shadows), on by default) |
| `settings:/window.json` | `WindowSettings` | `width`, `height` (pixels), `mode` (`Windowed`, `Borderless` or `Fullscreen`), `resizable` |
| `settings:/save.json` | `SaveSettings` | `cloud` (mirror slot files to the store's cloud, on by default; see [Saved games in the cloud](#saved-games-in-the-cloud)) |
| `settings:/decals.json` | `DecalSettings` | `capacity` (live spawned decals, 1024), `materialCapacity` (decal materials, 64); see [Decals](decals.md#decals-spawned-by-game-code) |
| `settings:/loading.json` | `LoadingSettings` | `holdUntilReady` (physics, AI and navigation wait for the scene's loads, on by default; see [Loading and scene changes](#loading-and-scene-changes)) |

```json
{
  "format": "illusion.settings",
  "type": "illusion.PhysicsSettings",
  "version": 1,
  "value": {"gravity": [0, -20, 0], "stepSeconds": 0.01}
}
```

`collisionMatrix` holds one bit mask per layer: layers *a* and *b* collide only when bit *b* of entry *a*
and bit *a* of entry *b* are both set, so clearing either side separates them. The session applies the
settings when it is created; a change to a file takes effect in the next session (a game changes some of them
while it runs: [Runtime settings](#runtime-settings)). `RenderSettings` belong to the host
that presents the game. `WindowSettings` belong to the [player](#the-player): `width` and `height` size a
`Windowed` or `Fullscreen` window, `Borderless` covers the primary monitor, and `resizable` lets the player resize
a `Windowed` window. The editor's Game view ignores them.

The settings file format is not tied to the runtime: `writeSettingsFile()` and `readSettingsFile()`
(`illusion/ecs/SettingsFile.hpp`) save any reflected struct the same way.

## Runtime settings

A game's settings menu changes some of these values while the game runs, through `SettingsService`
(`USES runtime`; [Scripting API](../reference/scripting-api.md#settingsservice)): the window mode and resolution,
vsync, the frame limit, the render scale, the quality level, depth of field and motion blur, and the master
and bus volumes. A value outside its range returns a `SettingsError` and changes nothing; a getter returns
the value last set.

```cpp
if (illusion::SettingsService* settings = context.service<illusion::SettingsService>())
{
    std::array<illusion::DisplayResolution, 32> sizes;
    const illusion::u32 count = std::min<illusion::u32>(settings->resolutions(sizes), 32);
    if (count > 0)
    {
        static_cast<void>(settings->setResolution(sizes[count - 1])); // the largest
    }
    static_cast<void>(settings->setWindowMode(illusion::WindowMode::Fullscreen));
    if (auto changed = settings->setRenderScale(0.75f); !changed)
    {
        ILL_LOG_WARN("menu", "{}", illusion::settingsErrorName(changed.error()));
    }
    static_cast<void>(settings->setBusVolume(illusion::AudioBus::Music, 0.5f));
}
```

A change applies at the start of the next frame, never in the middle of one: the session takes the volumes
at the start of its next update, and the host the window and the renderer. The
[player](#the-player) applies every setting: it switches the window's mode and size (`Fullscreen` takes the
display's video mode closest to the resolution, `Borderless` covers the primary monitor), changes vsync, the
frame limit, the render scale and the renderer's quality and post effects, and saves the settings to
`user:/settings.json`. At the next start that file overrides the project's `settings:` values; a file that
cannot be read or holds an invalid value is skipped with a warning in `player.log`, and the project's values
are used. `restoreDefaults()` gives every setting the project's value back. The command line's `--windowed`,
`--size` and the other window options apply to one run only and are not saved.

The editor's [Play mode](editor/play-mode.md) applies the render scale (the Game view renders at the scale of
its size), the quality, the post effects and the volumes; it records the window settings without resizing the
editor and saves nothing, so each Play session starts from the project's values. `resolutions()` lists the
primary display's video modes in the player and common 16:9 sizes in Play mode.

| Function | Range |
| --- | --- |
| `setWindowMode` | `Windowed`, `Borderless` or `Fullscreen` |
| `setResolution` | 1 to `kMaxResolutionSetting` (16384) pixels each way |
| `setFrameLimit` | 0 (no limit), or `kMinFrameLimit` (10) to `kMaxFrameLimit` (1000) |
| `setRenderScale` | `kMinRenderScale` (0.25) to `kMaxRenderScale` (2) |
| `setQuality` | `Low`, `Medium`, `High` or `Ultra` |
| `setMasterVolume`, `setBusVolume` | 0 to `kMaxVolumeSetting` (2), linear |

The file holds the struct `UserSettings` (`illusion/runtime/UserSettings.hpp`, type `illusion.UserSettings`) in the
settings file format; a field it lacks keeps the project's value:

```json
{
  "format": "illusion.settings",
  "type": "illusion.UserSettings",
  "version": 1,
  "value": {"windowMode": "Fullscreen", "width": 2560, "height": 1440, "renderScale": 0.75}
}
```

A host other than the player reads it with `loadUserSettings()` after `loadProjectSettings()`, applies what the
session does not when `GameSession::userSettings().version()` changes, and writes it with `saveUserSettings()`.

In the editor, `game.settings` shows and changes these settings of a Play session (every param is optional; without
params it only reports), so an agent can test a settings menu or a quality level without clicking:

```json
{"method": "game.settings", "params": {"quality": "Low", "musicVolume": 0.5}}
```

Window mode and resolution are only recorded in Play mode, and nothing is saved. The
[tutorial](../tutorials/settings-menu-and-loading-screen.md) builds a settings menu.

## The player

`runPlayer()` (`illusion/player/Player.hpp`, library `illusion::player`) is the executable side of an exported
game ([ADR 0055](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0055-exported-games.md)). Call it once from `main()` with a `PlayerDesc`: the game's
`name` (window title and user data directory), `organization`, `version` (written to the log), `startupScene`
and its static `modules`. It then

1. mounts `assets`, `settings` and `cache` from the archives `assets.illpak`, `settings.illpak` and
   `cache.illpak` of the data directory, which is `PlayerDesc::dataDirectory` (default `data`) relative to the
   executable (to `Contents/Resources` inside a macOS bundle), and mounts `user` read-write on the per-user
   directory of the game, `userDataDirectory(organization, name)`;
2. writes the log to `user:/player.log`;
3. loads the [project settings](#project-settings) and the player's [saved settings](#runtime-settings) over
   them, opens the window of `WindowSettings` and a Vulkan device, adds the static modules and creates a
   `GameSession`;
4. loads the startup scene and runs the game until the window closes or a module calls
   `SceneService::requestExit()` (a Quit button of the game's own menu); the exit code is then `Ok`.

The process exit code is a `PlayerExit` value: `Ok` (0), `StartFailed` (1: no window, no Vulkan device, or a
module or the startup scene failed to load), `DataMissing` (2: an archive of the data directory is missing or
damaged) or `BadArguments` (3: the command line could not be read). When the game cannot start, the player
logs the reason in English and shows a message box with a text from its string table, unless `--no-dialogs`
is given.

Command line:

| Option | Effect |
| --- | --- |
| `--windowed`, `--borderless`, `--fullscreen` | Override `WindowSettings::mode`. |
| `--size <width>x<height>` | Overrides the window's size. |
| `--data <directory>` | Overrides `PlayerDesc::dataDirectory` (relative to the executable likewise). |
| `--user-data <directory>` | Mounts `user` there instead of the user data directory, for tests and portable installs. |
| `--fixed-step` | Runs the session deterministically. |
| `--frames <count>` | Ends the game after that many frames. |
| `--screenshot <file.png>` | Writes the last frame as a PNG when the game ends. |
| `--no-dialogs` | Keeps failures to the log and stderr. |
| `--scene <virtual path>` | Starts in that scene instead of `PlayerDesc::startupScene`, e.g. to measure one level. |
| `--frame-stats` | Logs the mean, median, 99th percentile and worst frame time and the frames over twice the median when the game ends (`FrameTimeStats`). |
| `--frame-log <file.csv>` | Writes one row per frame: its CPU time, the GPU times of the renderer's passes (shadows, depth, ambient occlusion, shading, post, skinning, decals; `gpu_valid` is 0 until the first measurement), draw calls and triangles. |

```bash
showcase_game --windowed --size 1280x720
showcase_game --fixed-step --frames 300 --screenshot shot.png --no-dialogs
shooter_game --scene assets:/scenes/outpost.scene --frames 3000 --frame-stats --frame-log frames.csv
```

`illusion_add_game()` (`cmake/IllusionGame.cmake`) builds the executable of a game: it generates the `main()`
that fills the `PlayerDesc`, links `illusion::player` and the game's static modules, and with `PROJECT` packs the
project's data next to the executable with `illusion_pack`. The showcase project is built this way:

```cmake
illusion_add_module(showcase_game_module STATIC ID showcase
    SOURCES showcase/modules/showcase/showcase.cpp
    USES physics audio particles animation nav input render runtime store ui save)
illusion_add_game(showcase_game
    MODULES showcase_game_module
    NAME "Showcase"
    ORGANIZATION "illusion"
    VERSION "0.1.0"
    STARTUP_SCENE "assets:/scenes/everything.scene"
    PROJECT showcase)
```

The CMake package that provides `illusion_add_game()` and `illusion::pack`, and how to install it, is described in [Player SDK](modules.md#player-sdk).

How the editor exports a game with it is described in [Exporting a game](editor/export.md).

## Store services

A game reaches the store it is sold in through `StoreService` (`illusion/store/StoreService.hpp`,
`USES store`; [ADR 0056](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0056-store-service-and-steamworks.md)): achievements and
their progress, integer and float stats, cloud files, the overlay and gamepad glyphs. The same calls work
with every store and with none, so the game code does not change between Play mode, tests and Steam.

```cpp
void update(illusion::ModuleContext& context, illusion::f64)
{
    illusion::StoreService* store = context.service<illusion::StoreService>();
    if (store == nullptr || store->overlayActive())
    {
        return; // no store service, or the overlay covers the game
    }
    if (won(context.world()))
    {
        static_cast<void>(store->unlockAchievement("FIRST_WIN"));
        static_cast<void>(store->setStatInt("wins", wins(context.world())));
        static_cast<void>(store->storeStats());
        const std::array<std::byte, 4> save = saveGame(context.world());
        if (const auto written = store->writeCloudFile("slot1.save", save); !written)
        {
            ILL_LOG_WARN("Game", "not saved: {}", illusion::storeErrorName(written.error()));
        }
    }
}
```

- **No callbacks.** Every result is returned or polled. `overlayActive()` is a value the game reads each frame
  (games usually pause while the overlay is open); nothing calls back into a module, so hot reload stays safe.
- **Errors** are `Expected<T, StoreError>`: `Unavailable`, `InvalidName`, `InvalidValue`, `NotFound`,
  `TypeMismatch`, `TooLarge` or `QuotaExceeded`, `IoError`. Names of achievements, stats and cloud files are
  1 to 64 ASCII letters, digits, `_`, `-` and `.`, neither starting nor ending with `.`; a cloud file holds at
  most 100 MiB.
- **Spans, not containers.** `readCloudFile()` fills a buffer of the game and returns the file's size (an empty
  buffer asks for the size only); `listCloudFiles()` fills a span of names and returns how many there are.

Which store a game gets:

| Where | Store | Cloud files |
| --- | --- | --- |
| Play mode in the editor | `NullStoreService`, new for each session | `cache:/store/cloud` of the project |
| Exported game without a store | `NullStoreService` | `user:/cloud` |
| Exported game with `store.kind` `steam` | `SteamStoreService` when Steam runs, else `NullStoreService` | Steam Cloud, or `user:/cloud` |

`NullStoreService` reports `available()` false and `storeName()` "none". It keeps achievements, progress and
stats in memory for the session, so game logic can be tested, and stores cloud files as files (100 MiB in
all), so saves persist across runs without a store. `openOverlay()` returns false and `glyphPath()` nothing.

### Saved games in the cloud

When the store keeps its cloud files remotely (`StoreBackend::cloudIsRemote()`: Steam yes, `NullStoreService`
no), it is `available()` and `SaveSettings::cloud` is on, `SaveService` mirrors the slot files: each written slot
is copied with `writeCloudFile("<slot>.save")` and each removed one removed with `removeCloudFile()`. When the
session starts, a `<slot>.save` cloud file whose `savedAt` is newer than the local slot's replaces it, and the
local file becomes the slot's backup; an older or equally old cloud file changes nothing. The host sets
`GameSessionDesc::storeCloudIsRemote` from its store. Cloud failures (no room, a corrupt cloud file) are only
logged: the save itself still succeeds, and the game sees no event for them. The null store's cloud files are
local files already, so nothing is mirrored there. With a mirror, stopping the session waits for the save
thread and mirrors the writes and removals it finished, so a save made just before the game quits reaches the
cloud.

### Slot images

A saved slot gets an image: the last presented frame, cropped to 16:9 and scaled to 320 x 180, written as
`<slot>.png` next to the slot file (`SaveSlotInfo::screenshot` holds its virtual path, or is empty). The player
reads its view back, Play mode the Game view (the windowed or headless editor with a GPU); only a save reads the
frame back. A slot imported from the cloud has no image until it is saved again. The image is not part of the
atomic write: after a crash a slot can show the image of its previous save.

`SteamStoreService` (library `illusion::steam`) is built only when the CMake variable `ILLUSION_STEAMWORKS_SDK`
names a Steamworks SDK, which you download from Valve; illusion never ships or downloads it. It maps
achievements, stats, Remote Storage and the overlay; it returns no glyphs yet. The player starts it before the
window opens, so that the overlay can hook the graphics device, and calls its `update()` once per frame. How to
export a Steam game is described in [Exporting a game](editor/export.md#store).

!!! warning "Not tested here"
    The Steam store cannot be built without the SDK, so neither CI nor the engine's tests build or run it.
    Test a Steam export on a machine with the SDK and Steam before you ship.
