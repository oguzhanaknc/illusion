# Game Modules and Hot Reload

Game code lives in modules: libraries with one entry point that the engine loads, runs every frame and,
during development, reloads while the game keeps running. The same module is linked statically into an
exported game, so shipped builds have no loader at all.

Headers: `<illusion/core/Module.hpp>` (the module side), `<illusion/modules/ModuleHost.hpp>` (the host)

Library: `illusion::modules` (the host); shared modules link only `illusion::core` and the API targets
they `USES`

## Writing a module

```cpp
// game/Tetris.cpp
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/World.hpp>

namespace tetris
{
struct Piece
{
    illusion::i32 column = 0;
    illusion::f32 fall = 0.0f;
};
} // namespace tetris

namespace
{

bool load(illusion::ModuleContext&)
{
    // Register every Component type of the module here, so that a reload can take them over.
    illusion::reflect<tetris::Piece>("tetris.Piece").field("column", &tetris::Piece::column);
    return true;
}

void start(illusion::ModuleContext& context)
{
    // A game session begins on this World: spawn what the game needs.
    context.world().create(tetris::Piece{});
}

void update(illusion::ModuleContext& context, illusion::f64 deltaSeconds)
{
    context.world().query<tetris::Piece>().each(
        [&](tetris::Piece& piece) { piece.fall += static_cast<illusion::f32>(deltaSeconds); });
}

constexpr illusion::ModuleApi kTetris =
    illusion::makeModuleApi("tetris", "1.0.0", {.load = &load, .start = &start, .update = &update});

} // namespace

ILL_MODULE(tetris, kTetris)
```

A module is a `ModuleApi`: a name, a semantic version and its functions, given to `makeModuleApi()` as
`ModuleCallbacks`. `makeModuleApi()` fills in the engine version and build settings it is compiled with,
and `ILL_MODULE()` exports it. The form `makeModuleApi(name, version, &load, &unload, &update)` is a
shorthand for modules without `start` and `stop`.

| Function | Called | Typical work |
| --- | --- | --- |
| `load` (required) | After the module is loaded, and after each reload | Register and reflect Component types, subscribe handlers; return `false` to refuse |
| `unload` (optional) | Before the module is unloaded or reloaded | Unsubscribe event handlers, release what points into the module |
| `start` (optional) | Once per Simulation World: when it is attached, or when the module loads while it is attached | Spawn the game's entities |
| `stop` (optional) | Once per Simulation World that started: before it is detached or the module unloads | Save results, release session resources |
| `update` (optional) | Every `ModuleHost::update()`, once per Simulation World | The game logic |

`load` and `unload` see no World: `context.world()` asserts there ("use start()") and `context.hasWorld()`
is `false`. A hot reload calls `unload` and `load` but neither `stop` nor `start`, so a running game keeps
its session.

The `ModuleContext` gives access to the World of the call, the host's `JobSystem` and services:
`context.service<T>()` returns the service of type `T` that the World was attached with, else the one the
host passed to `provide()`, else null. It also carries the clock of an `update` call (ADR 0068):
`context.realDeltaSeconds()` is the real time since the last update (the `deltaSeconds` argument) and
`context.gameDeltaSeconds()` the game time, 0 while the game is paused and scaled by its time scale
(`SceneService::setPaused()`, `setTimeScale()`; see [The game clock](runtime.md#the-game-clock)). Move gameplay
by the game time and menus by the real time.

## Building

```cmake
# Shared in development builds, static when ILLUSION_SHARED_MODULES is OFF (exported games).
illusion_add_module(tetris SOURCES game/Tetris.cpp USES physics render)
```

`illusion_add_module()` builds a shared library while `ILLUSION_SHARED_MODULES` is `ON` (the default),
and a static library otherwise. `SHARED` or `STATIC` forces one. A shared module carries its own copy of
everything it links and exports nothing but its entry point.

`USES` names the engine libraries whose headers and plain-data Components the module needs: `physics`,
`audio`, `particles`, `animation`, `nav`, `input`, `render` (the saved, GPU-free Components of `SceneComponents.hpp`),
`runtime`, `store`, `ui` and `save`. Each links the header-only target `illusion::<name>_api`: the library's
headers, its Components and its service interface (`PhysicsService`, `AudioService`, `ParticleService`,
`AnimationService`, `NavService`, `InputService`, `SceneService`, `StoreService`, `UiService`, `SaveService`), never the
library's code.

!!! warning "Shared modules do not link engine libraries"
    A copy of an engine library inside a shared module would run on the host's objects with its own
    allocators, factories and vtables, which dangle after a reload (ADR 0041). `LINK` of an engine library
    other than `illusion::core` in a shared module is therefore a configure error. Use `USES` for the
    headers and reach the code through the host's services. `LINK` remains for third-party libraries, and
    for engine libraries in static modules.

## Engine services

A shared module reaches the engine libraries only through the host's service interfaces, the
[Scripting API](../reference/scripting-api.md). Each is an abstract class that the host implements with an
adapter over its own engine object, so every call runs host code on host objects and what it creates
(physics geometry, audio clips, entities from a scene file) stays valid across hot reloads:

```cpp
// Host: one adapter per engine library, given to the play World.
illusion::PhysicsWorldService physicsService(physics);
illusion::AudioWorldService audioService(audio);
illusion::SceneLoaderService sceneService(world, files);
illusion::ServiceSet services;
services.provide<illusion::PhysicsService>(physicsService);
services.provide<illusion::AudioService>(audioService);
services.provide<illusion::SceneService>(sceneService);
modules.attachWorld(world, illusion::WorldRole::Simulation, std::move(services));
modules.provide<illusion::InputService>(inputService); // one InputActions for the whole game

// Module: always check the pointer; a World may come without the service.
if (illusion::PhysicsService* physics = context.service<illusion::PhysicsService>())
{
    physics->addImpulse(player, illusion::Vec3(0.0f, 5.0f, 0.0f));
}
```

Calling a non-inline engine function directly from a shared module is a link error, by design.

### Reading data files

Modules keep their tuning data (weapon stats, wave tables, dialogue) in files under `assets:` or `settings:` and
read them with `SceneService::fileSize()` and `readFile()`. The module passes its own buffer, so no memory crosses
the module boundary; a read takes the whole file or nothing, and fails when the buffer is smaller than the file.
The calls are the same in Play mode, where the mounts are project folders, and in the player, where they are the
packed archives. Other mounts (`user:`, `cache:`, editor mounts) are refused; `lastError()` says why a call failed.

```cpp
// Module: read a tuning file once in start(), into a buffer the module owns.
if (illusion::SceneService* scenes = context.service<illusion::SceneService>())
{
    constexpr std::string_view kPath = "assets:/data/weapons.json";
    std::vector<std::byte> bytes;
    if (const std::optional<illusion::u64> size = scenes->fileSize(kPath))
    {
        bytes.resize(static_cast<std::size_t>(*size));
    }
    if (const std::optional<illusion::u64> read = scenes->readFile(kPath, bytes))
    {
        const std::string_view json(reinterpret_cast<const char*>(bytes.data()), static_cast<std::size_t>(*read));
        parseWeapons(json); // the module's own parser
    }
    else
    {
        ILL_LOG_WARN("Weapons", "no tuning data: {}", scenes->lastError());
    }
}
```

Read data files when a module starts or a level loads, not every frame: a read goes to the disk or the archive.

## Running modules

```cpp
illusion::ModuleHost modules(jobs);
illusion::ServiceSet services;
services.provide(settings); // modules call context.service<GameSettings>()
modules.attachWorld(world, illusion::WorldRole::Simulation, std::move(services));
if (const std::optional<std::string> error = modules.load("build/game/libtetris.so"))
{
    ILL_LOG_ERROR("Game", "{}", *error);
}
while (running)
{
    modules.reloadChanged(); // picks up a rebuilt library
    modules.update(frameSeconds);
}
modules.detachWorld(world);
```

Games rarely wire this by hand: a [game session](runtime.md) attaches its World with the physics, audio,
particle, animation, navigation, input, scene and UI services (and the store and saved games) and updates the modules in its step order, in the editor's Play mode and in the
player alike.

`load()` copies the library to a shadow directory and loads the copy, so the build can overwrite the
original. It then checks the module and returns an error message if anything is wrong:

- the module API version (22; modules built for an older version must be rebuilt, and those built for version
  2 must also move their World work to `start`), the engine version (shared modules must be built against exactly this engine) and the build
  settings (compiler and its version, Debug or Release, asserts);
- a valid, unique name and a semantic version;
- its dependencies.

The host then gives the module its process-wide services (logger, Component registry, asset path table,
assert handler, thread and worker indices), calls `load` and then `start` on every Simulation World.
`unload()` and the destructor stop and unload modules, the last one first.

## Worlds

A host runs modules on any number of Worlds, each attached in a role:

| `WorldRole` | Used for | `start` / `update` / `stop` |
| --- | --- | --- |
| `Edit` | The World an editor edits | Never |
| `Simulation` | A World the game runs in: a play session, the shipped game | Yes |
| `Preview` | A World that shows an asset (a prefab, a scene) without running it | Never |

`attachWorld(world, role, services)` adds a World; on a Simulation World it starts every loaded module in
load order. `detachWorld(world)` stops them, the last loaded first, and leaves the World's entities alone.
`update(deltaSeconds)` steps every Simulation World in attach order, the modules in load order within each;
`update(world, deltaSeconds)` steps one, and `update(world, ModuleTime{real, game})` steps one with a game time
that differs from the real one, as `GameSession` does.

Whenever a module unloads, fails to load or drops a type in a reload, the host removes the Components of
those types from every attached World before their code goes away. Detach a World before destroying it,
and do not keep Components of a module in a detached World once that module unloads.

## Hot reload

`reloadChanged()` reloads every shared module whose file changed; `reload(name)` reloads one now:

1. The old version's `unload` runs.
2. The new library loads and its `load` registers the module's Component types again. A type whose layout
   did not change is handed over to the new code, so its Components keep their data as they are.
3. Components of a type whose layout changed are migrated (see below), while the old code is still loaded.
4. Components of types that the new version no longer registers are removed from every attached World,
   while the old code is still loaded to destroy them.
5. The old library is closed.

If the new library cannot load, its `load` fails, or a changed type cannot be migrated, the old version
keeps its types and values and keeps running; the error is logged, and the same file is not tried again
until it changes.

### Component layout migration

Adding, removing, renaming, reordering or retyping fields of a reflected Component survives a hot reload
(ADR 0044). The host writes each Component of the changed type with the old version's reflection, removes
it, and builds it again with the new code, reading the old values by field name, the same way scene files
are read:

| Change | Result |
| --- | --- |
| New field | Gets its default value |
| Removed field | Dropped |
| Renamed field (`renamedFrom` in its `FieldMeta`) | Keeps its value |
| Moved field | Keeps its value |
| Retyped field | Converted: any integer width when the value fits, integer to floating point, enum by value name, string to asset path |
| Retyped field whose value does not fit (out of range, a fraction for an integer, a vector of another length, outside `min`/`max`) | Reset to its default value, with a warning |

```cpp
// Version 1
struct Score
{
    i32 points = 0;
    f32 multiplier = 1.0f;
};

// Version 2: points widened, multiplier renamed, combo added. A hot reload keeps points and the
// multiplier of every Score; combo starts at 0.
struct Score
{
    i64 points = 0;
    f32 bonus = 1.0f;
    i32 combo = 0;
};

reflect<Score>("game.Score", 2)
    .field("points", &Score::points)
    .field("bonus", &Score::bonus, {.renamedFrom = "multiplier"})
    .field("combo", &Score::combo);
```

The type keeps its `ComponentId` and its stable name. Raising the reflection version runs the type's
migration steps (`migrate()`) on the old values, as for an older scene file. `ModuleInfo::migration` lists
what the last load or reload migrated: each type with its number of Components and its added, removed and
reset fields.

A reload that changes a layout is rolled back, and the old version keeps running with its values, when:

- the type is not reflected and Components of it exist ("reflect the type to migrate it"; changing the
  layout of an unreflected type works only while none exists);
- a World that is not attached to the module host uses the type (attach it, or call
  `World::purgeArchetypesWith()` after removing its Components);
- a value cannot be written, such as a NaN.

!!! warning "What survives a reload"
    Only data in Components survives: keep game state in the World, not in globals of the module. The
    size of a reflected struct used as a field cannot change in a running process; restart to apply that.

Rules for reloadable modules:

- The host owns every Component type its own code uses, and the `ModuleHost` constructor reflects the core
  Components. Reflect the Components of the other engine libraries the game uses
  (`reflectPhysicsComponents()`, `reflectAudioComponents()`, ...) before loading modules, so that no
  engine type depends on a module's code. Tools see a module's own types through the registry (by stable
  name), not as C++ types.
- Register (or reflect) every Component type of the module in `load`; spawn entities in `start`.
- Undo in `unload` what points into the module: event handlers, callbacks given to the host.
- Jobs the module submits finish before the call that submits them returns.
- Profiling builds (`ILLUSION_PROFILING`) use static modules only.

## Versions and dependencies

```cpp
constexpr std::array kNeeds{illusion::ModuleDependency{"tetris", "1.2.0"}};
constexpr illusion::ModuleApi kScores =
    illusion::makeModuleApi("tetris.scores", "0.3.0", &load, &unload, &update, kNeeds);
```

A module loads only after its dependencies, and only if each loaded dependency is compatible with the
requested version (same major version, not older; see `SemanticVersion`). A module cannot be unloaded
while another depends on it.

## Shipping

In an exported game the module is static: `ILL_MODULE(tetris, ...)` then defines
`illusionModuleEntry_tetris()`, and the game adds it:

```cpp
ILL_DECLARE_STATIC_MODULE(tetris);

illusion::ModuleHost modules(jobs);
modules.attachWorld(world, illusion::WorldRole::Simulation);
if (const auto error = modules.add(*illusionModuleEntry_tetris()))
{
    ILL_LOG_ERROR("Game", "{}", *error);
}
```

Static modules share the game's engine, so they need no services and cannot be reloaded.

## Player SDK

The CMake package of the engine has a second part for building an exported game outside the engine's source
tree: the component `player`.

```cmake
find_package(illusion REQUIRED CONFIG COMPONENTS player)
```

It imports `illusion::player` (the player library with every engine and third-party static library it links),
the executables `illusion::pack` and `illusion::icon` (which makes the icon files of each platform) and the
functions `illusion_add_game()` and `illusion_package_game()`. A package without the component (a
profiling build, or a configuration built without the player) reports it as not found. The package holds no
editor target, so a game cannot link editor code.

`illusion_add_game(<target> ...)` builds the executable of a game, as described in
[The player](runtime.md#the-player):

| Argument | Meaning |
| --- | --- |
| `MODULES <targets...>` | Static modules made by `illusion_add_module(... STATIC)`. |
| `NAME`, `ORGANIZATION` | Required. The window title and the user data directory. |
| `VERSION` | Written to the log, to the Windows version resource and to the macOS bundle. |
| `STARTUP_SCENE` | Required. The virtual path of the first scene, such as `assets:/scenes/main.scene`. |
| `DATA_DIRECTORY` | Where the player looks for its archives, relative to the executable (default `data`). |
| `PROJECT <directory>` | Packs `<directory>/assets` and `<directory>/settings` into `assets.illpak`, `settings.illpak` and `cache.illpak` next to the executable with `illusion::pack`. |
| `ICON <png>` | Square PNG of at least 256 pixels that `illusion::icon` turns into the icon of the platform (an `.ico`, an `.icns` or a 512-pixel PNG). Without it the game gets the engine's icon. |
| `IDENTIFIER` | Reverse-DNS bundle identifier on macOS (default `com.<organization>.<name>`). |
| `COPYRIGHT` | Copyright line of the Windows version resource and of the macOS `Info.plist`. |

On Windows the target gets an icon and a version resource, on macOS it becomes an application bundle with the
Vulkan loader and MoltenVK inside, and on Linux it gets a PNG and a `.desktop` file next to the executable; the
[export guide](editor/export.md#icon-identifier-and-copyright) lists them. `illusion_package_game(<target> DATA
<archives...>)` then installs the game and configures CPack for the packages that
[`export.build`](editor/export.md#packages) writes; call it once, after the target's `OUTPUT_NAME` is final.

`<build>/sdk/<Config>/illusion-sdk.json` is version 2: it adds `"player": true` when the package has the
component for that configuration, and `"player": false` otherwise. It also names the `slangc` executable and
the engine's shader library as `"slangc"` and `"shaders"` (empty without the component), which cook
[material shaders](assets.md#material-shaders). The editor reads it before it exports a game.

This is a complete game outside the engine tree (`tests/sdk/game`):

```cmake
cmake_minimum_required(VERSION 3.28)
project(sdk_game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(illusion REQUIRED CONFIG COMPONENTS player)

illusion_add_module(hello STATIC SOURCES modules/hello/hello.cpp)
illusion_add_game(sdk_game
    MODULES hello
    NAME "SDK Game"
    ORGANIZATION "illusion tests"
    VERSION "1.0.0"
    STARTUP_SCENE "assets:/scenes/main.scene"
    PROJECT "${CMAKE_CURRENT_SOURCE_DIR}")
```

Point CMake at the package with `-Dillusion_DIR=<build>/sdk` for the engine's build tree, or with
`-DCMAKE_PREFIX_PATH=<dir>` for an installed SDK.

### Installing the SDK

```bash
cmake --install <build> --prefix <dir> --component sdk
cmake --install <build> --prefix <dir> --component player
```

The `sdk` component holds the headers, the module SDK and the package files; the `player` component holds the
libraries behind `illusion::player`, `illusion_pack` and `illusion_add_game()`. Use `--config <Config>` with a
multi-config generator. The prefix then contains:

| Path | Content |
| --- | --- |
| `include/` | The public headers. |
| `lib/<Config>/` | The static libraries. |
| `bin/<Config>/` | `illusion_pack`. |
| `slang/` | The pinned `slangc` (`slang/bin/slangc`) that compiles material shaders. |
| `share/illusion/shaders/` | The engine's shader library (`illusion/Surface.slang` and the files it includes) and the built-in `.shader` files, which the cooker compiles for materials that name `builtin:/shader/...`. |
| `lib/cmake/illusion/` | The package: `illusionConfig.cmake`, the target files, the CMake modules and `<Config>/illusion-sdk.json`. |

The installed package refers to its own files relative to its location, so you can move the directory.

!!! note "Known limit"
    The MSVC compile PDBs of the static libraries are not installed, so linking against a moved SDK can print
    LNK4099 warnings.

The editor exports a project as a game with this SDK: see [Exporting a game](editor/export.md).
