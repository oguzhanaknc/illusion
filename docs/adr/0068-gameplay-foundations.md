# 0068. Gameplay foundations: session time, readiness and scene changes owned by GameSession; gameplay helpers as saved Components

- Status: Accepted
- Date: 2026-11-30

## Context

Reading the tech demo and showcase modules, and checking the SHOOTER plan against the engine, found work that
every game does by hand today (ROADMAP "PLAY"):

- **Pause** stops only the module's own clock; physics, animation, particles, AI and navigation keep running
  behind the pause menu.
- **Readiness**: colliders and navmeshes are cooked and loaded in the background, so dynamic bodies fall
  through the ground and agents have nowhere to walk on the first frames; the tech demo raycasts for ground
  and flips props from kinematic to dynamic by name.
- **Scene changes**: modules can only `instantiate()` into the running scene; there is no "load the next
  mission" with a loading screen.
- **Finding Entities** by name is a scan every sample repeats.
- **Settings** (window mode, resolution, vsync, quality) are read once from `settings:` at start; a settings
  menu cannot change or persist them.
- **Gameplay helpers** written per game: character movement, footsteps, light flicker, time of day, surface
  types, world-space markers, music and mixing.

What shapes the design: `GameSession::update()` runs the library Worlds in a fixed order and is the only
place that knows all of them (ADR 0042); services are polled interfaces (ADR 0041); saved games restore
Saved entities onto the loaded scene (ADR 0058); assets stream through `AssetStreamer` with cooking in the
background (ADR 0045).

## Decision

- **Session time.** `GameSession` owns a game clock: `SceneService::setPaused(bool)` and `setTimeScale(f32)`
  (0 to 4). Paused or scaled time goes to every simulation step - physics, animation, AI, navigation,
  particles, cameras, decal fades - and to the audio buses marked `pausable` (music and UI buses keep
  playing). UI, input and modules keep running on real time; `ModuleContext` gives modules both deltas.
  Fixed-step runs stay deterministic (a paused update is a zero step, not a skipped one).
- **Readiness.** After a scene loads, the session is *loading* until the colliders, navmeshes, behaviour
  trees and animation graphs the scene names are cooked and loaded (or failed); while loading it does not
  step physics, AI or navigation, and dynamic bodies and characters stay where the scene put them.
  `SceneService::isReady()` and `loadingProgress()` (0..1) let a module show a loading screen; a project
  setting `holdUntilReady` (default on) turns the gate off for games that want it.
- **Scene changes.** `SceneService::loadScene(path, LoadSceneOptions)` replaces the running scene
  asynchronously: the new scene's files stream and cook while the old one keeps running (or shows the
  loading screen), Entities tagged `Persistent` (and their descendants) move across, the swap happens at the
  start of an update, then readiness gates it as above. Saved games load through the same path
  (`SaveService::load` of a slot whose scene differs). Progress and failure arrive as `SceneEvent`s.
- **Finding Entities.** `SceneService::find(name)` and `findAll(name, span)` over an index of `Name` that the
  session keeps current; tags through a saved `Tags` Component (`findTagged`).
- **Runtime settings.** `SettingsService`: window mode, resolution, vsync, frame limit, render scale, quality
  levels and audio volumes changed while the game runs, applied by the host at the next frame and saved to
  `user:/settings.json`, which overrides the project's `settings:` values at the next start.
- **Gameplay helpers** are saved Components with their systems in the libraries that own the data, each
  replacing code in the tech demo with unchanged behaviour: `CharacterMovement` (engine/physics: walk, run,
  crouch, jump, air control on a `CharacterController`, driven by input actions), `Footsteps` (engine/runtime:
  animation events or stride, a sound per surface type and an `AiStimulus` noise), surface types on
  Colliders and materials reported by raycasts and contacts, `LightAnimator` and `DayNightCycle`
  (engine/render), world-space UI anchors (engine/ui: Entity or point, screen-edge clamp, distance fade),
  music tracks with sections and mixer snapshots (engine/audio).
- **Asset fetching.** `tools/fetch_assets.py` becomes a shared tool: a manifest of URLs, sizes and SHA-256,
  a local override folder, never committed; the tech demo and SHOOTER use it.

## Consequences

- Pause, loading screens and level changes are engine behaviour, so every game gets them right once; modules
  that stopped their own clocks must stop doing so (the tech demo is migrated).
- The readiness gate delays the first simulated frame of a scene until its data is there; tests and fixed
  steps already wait for loads, so they keep repeating.
- `Persistent` entities and `loadScene()` give saves and missions one path; streaming worlds (several scenes
  at once) remain out of scope.
- Adding `SettingsService` and the `SceneService` functions raises the module API version.

## Addendum: data files for modules (PLAY-8)

ADR 0069 has the shooter module read its tuning (weapons, waves) from `assets/data/*.json`, but no scripting
service could read a file: `ModuleContext` gives the World, Jobs and services, and `SceneService` only checks that
a file exists. Exported games must read the same files from their packed archives, so the host cannot fill the
data in for the module.

- `SceneService` gains `fileSize(virtualPath)` and `readFile(virtualPath, std::span<std::byte> out)`, both
  returning `std::optional<u64>`. `readFile()` reads the whole file into the module's own buffer and returns its
  size, so no memory crosses the module boundary; a buffer smaller than the file reads nothing (no partial
  reads). Failures return nullopt with the reason in `lastError()`; nothing asserts.
- Only the read-only game mounts `assets:` and `settings:` are allowed, never `user:`, `cache:` or editor
  mounts: player files go through `SaveService` and `SettingsService`. The calls are the same in Play mode
  (project folders) and in the player (the packed archives).
- The module API version is 22.
