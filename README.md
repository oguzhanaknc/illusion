# illusion

[![CI](https://github.com/oguzhanaknc/illusion/actions/workflows/ci.yml/badge.svg)](https://github.com/oguzhanaknc/illusion/actions/workflows/ci.yml)

illusion is a performance-focused 3D game engine for Windows, macOS and Linux, written in C++20 and
designed to ship commercial games on Steam and similar stores.

> **Status: in development.** The engine, the editor (with full control by AI agents over JSON-RPC and
> MCP) and the export pipeline are implemented and tested on Windows and Linux; macOS CI is paused for now.
> Two sample games show it in use: a tech demo (`samples/techdemo`) and a third-person shooter
> (`samples/shooter`). Terrain is the milestone in progress; see [ROADMAP.md](ROADMAP.md).

## Highlights

- Data-oriented, archetype-based ECS with 16 KiB structure-of-arrays chunks, cached queries, chunk
  iteration, parallel iteration and command buffers.
- Job System with an allocation-free, lock-free bounded queue; waiting threads help execute jobs.
- Platform layer: windows with keyboard/mouse input (GLFW, headless mode for tests), event bus, frame
  timing, virtual file system with atomic writes.
- Gamepads through SDL3 (Xbox, DualSense with adaptive triggers, rumble, LED, gyro, touchpad), action
  mapping with rebinding, saved bindings and per-device glyphs; virtual gamepads for tests.
- Vulkan 1.3 render device through NVRHI (no SDK needed to build), swapchains, Slang shaders compiled
  at build time; GPU tests run on Mesa lavapipe in CI.
- glTF 2.0 and FBX import and a forward PBR renderer driven by the ECS: reversed-Z, parallel frustum culling,
  instanced draws, image-based lighting from HDRIs, cascaded soft shadows (CSM + PCSS), GTAO, bloom,
  ACES tonemapping, optional TAA with per-object motion vectors, two-phase GPU occlusion culling and
  bindless multi-draw indirect rendering; clustered lights, screen-space reflections, box-projected
  reflection probes and irradiance volumes baked from the scene, contact shadows, volumetric fog and light
  shafts, a physical day and night sky, decals, lens effects and cinematic post-processing.
- Custom shaders and materials in Slang with shading models (lit, unlit, subsurface, foliage, clear coat),
  BC texture compression and mip streaming; GPU and CPU particle effects.
- Skeletal animation: skinning, animation graphs with blend spaces, state machines, layers, IK, root motion,
  sockets and retargeting between rigs; virtual cameras (follow, orbit, spring arm, dolly, blends, shakes).
- Navigation meshes baked on the Job System (Recast/Detour) with agents, links and obstacles; behaviour trees
  and perception for AI.
- Saved games with slots, a save thread, backups and cloud mirroring; a store interface with an optional
  Steamworks module (achievements, stats, cloud files).
- Rigid-body physics with Jolt on the engine Job System: ECS Components, fixed step with interpolation,
  convex hull and triangle mesh colliders, character controllers, joints (fixed, point, hinge, slider,
  distance; motors, limits, breaking), raycasts, shape casts, overlaps and contact events.
- Audio with miniaudio: ECS sound sources, 3D attenuation, panning, doppler and sound cones, music
  streaming, clips loaded in the background, a mixer with buses, low/high-pass filters and a room reverb,
  mixed on its own thread without allocations; WAV, FLAC, MP3 and Ogg Vorbis.
- Component and struct reflection with stable names, editor metadata, a JSON value API and migrations;
  JSON scene files with persistent entity ids and names that survive code changes and keep the data of
  unknown Component types; meshes, materials, skies, collision meshes and sounds referenced by asset path
  (including built-in assets and `.material` files) and resolved in the background.
- Transform hierarchy: parents and children with local transforms, propagated level by level on the Job
  System, enabling and disabling whole subtrees, glTF node hierarchies; rays, intersections and screen
  picking for tools.
- Game modules: hot-reloadable shared libraries in development (World data survives a reload, broken
  builds are rolled back), linked statically into shipped games; semver and dependencies.
- Asset pipeline: content-hashed import cache, asynchronous streaming on an I/O thread and the Job
  System, memory-mapped `.illpak` archives and cooked builds that ship without sources.
- Editor foundation, kept out of shipped games by a checked boundary: Dear ImGui docking with NVRHI and
  platform backends, theme tokens with WCAG-checked dark, light and high-contrast themes, Roboto and
  Material Symbols fonts, a widget kit, localized labels with stable ids, and a UI gallery with golden-image
  tests.
- Headless editor core for humans and AI agents alike: projects from templates, typed commands with JSON
  Schemas and structured errors, transactions with exact operation-log undo, a crash journal with recovery,
  autosave, and a generated command reference.
- Editor automation for AI agents and tools: JSON-RPC 2.0 over stdio and local sockets with token
  authentication and permission modes, batches with result references, per-connection transactions, undo of
  one's own steps, async commands with progress and cancellation, `illusion_ctl`, a Python client, and
  replayable acceptance transcripts.
- An MCP bridge for AI agents such as Claude Code (`illusion_mcp`): every editor command is a generated tool,
  both MCP protocol eras (2025-06-18/2025-11-25 and the stateless 2026-07-28), resources and prompts,
  progress and cancellation, attach or launch, and relaunch with crash recovery.
- The editor window: dockable panels with five built-in and named layouts, an Outliner (hierarchy tree, search
  filters, drag-and-drop reparenting, visibility and lock toggles) and an Inspector (Local/World Transform
  with Euler continuity, metadata-driven and custom Component drawers, multi-entity editing, inline validation
  fix-its, Add Component with required dependencies), a command palette with forms generated from command
  schemas, console, history, an AI Activity panel with approval prompts for agents, and preferences with
  keymap presets (illusion, Unity, Unreal, Blender); every action is a command.
- Game UI built from Entities: canvases scaled to any resolution, anchored placement, stacks and grids, images
  with nine-slice borders, localized distance field text with outlines and shadows, buttons, toggles, sliders,
  text fields, scroll views, transitions, input glyphs and modal menus that work with the mouse, the keyboard
  and gamepads; built in the editor's Game view or by agents, and scripted from game modules.
- No per-frame heap allocations: arenas, pools and an inline type-erased callable.
- Tracy profiler integration and benchmark tests with performance budgets in CI.
- Export: a clean runtime build of a game (packed assets, no editor code) and installers for Windows,
  macOS (`.app`) and Linux (Steam Runtime sniper).
- CI on Windows (MSVC, clang-cl) and Linux (GCC, Clang, ASan/UBSan, TSan, GPU tests on lavapipe); the macOS
  (Apple Clang) job is paused.
- Documentation in English and Turkish, kept in sync by CI.

## Quick start

```bash
git clone https://github.com/oguzhanaknc/illusion.git
cd illusion
cmake --preset linux-clang          # or windows-msvc, macos-clang, linux-gcc, ...
cmake --build --preset linux-clang-debug
ctest --preset linux-clang-debug
```

On Windows, run the commands through `tools\windows\vsdev.cmd` (or from a Visual Studio developer
shell). See [Getting Started](docs/content/en/getting-started.md) for prerequisites and options.

```cpp
#include <illusion/ecs/World.hpp>

struct Position { float x, y, z; };
struct Velocity { float x, y, z; };

illusion::World world;
world.create(Position{0, 0, 0}, Velocity{1, 0, 0});
world.query<Position, const Velocity>().each([](Position& p, const Velocity& v) { p.x += v.x; });
```

## Documentation

- English: [docs/content/en](docs/content/en/index.md) · Türkçe: [docs/content/tr](docs/content/tr/index.md)
- Tutorials: [Tetris with an agent](docs/content/en/tutorials/tetris-with-an-agent.md) ·
  [Tetris by hand](docs/content/en/tutorials/tetris-by-hand.md) ·
  [A HUD and a pause menu](docs/content/en/tutorials/hud-and-pause-menu.md) ·
  [How the shooter is built](docs/content/en/tutorials/shooter.md) ·
  [all tutorials](docs/content/en/tutorials)
- Build the site locally: `pip install -r docs/requirements.txt && mkdocs serve`
- API reference: `doxygen docs/Doxyfile`
- Design decisions: [docs/adr](docs/adr)
- Contributor and agent rules: [AGENTS.md](AGENTS.md)

## Repository layout

| Path | Contents |
| --- | --- |
| `engine/core` | Core library: memory, Job System, ECS, reflection, scenes (`illusion::core`) |
| `engine/text` | UTF-8, plural rules, MessageFormat, string tables, localization (`illusion::text`) |
| `engine/platform` | Windows, input, file system, file watching, processes (`illusion::platform`) |
| `engine/input` | Gamepads, action mapping, rebinding, glyphs (`illusion::input`) |
| `engine/assets` | Images, Meshes, glTF and FBX import, materials, cooking (`illusion::assets`) |
| `engine/render` | GPU device, swapchains, shaders, scene renderer, probes (`illusion::render`) |
| `engine/animation` | Skeletal animation, animation graphs, sockets (`illusion::animation`) |
| `engine/camera` | Virtual cameras (`illusion::camera`) |
| `engine/physics` | Rigid-body physics with Jolt (`illusion::physics`) |
| `engine/nav`, `engine/ai` | Navigation meshes and agents; behaviour trees and perception |
| `engine/particles` | Particle effects (`illusion::particles`) |
| `engine/audio` | Sound playback, 3D audio and mixing with miniaudio (`illusion::audio`) |
| `engine/ui` | Game UI built from Entities (`illusion::ui`) |
| `engine/save`, `engine/store`, `engine/steam` | Saved games; store services and the optional Steamworks module |
| `engine/modules` | Game and plugin modules: loading, checks, hot reload (`illusion::modules`) |
| `engine/runtime`, `engine/player` | The running game session and the executable of an exported game |
| `editor` | The editor, never linked into games: command core (`illusion::editor_core`), RPC server and client, MCP bridge (`illusion::mcp_protocol`, `illusion_mcp`), window shell, viewport, Play mode, game export, UI foundation (`illusion::editor_ui`) |
| `samples` | Sample applications, the showcase project, the tech demo and the shooter |
| `tests` | Unit tests (doctest) |
| `tools/pack` | `illusion_pack` archive packer and asset cooker |
| `tools/textc` | `illusion_textc` string table generator and locale check |
| `benchmarks` | Benchmarks with performance budgets (nanobench) |
| `cmake` | Build options, compiler settings, pinned dependencies |
| `docs` | MkDocs site (en/tr), ADRs, Doxygen configuration |
| `tools` | Format, docs parity, layering and platform helper scripts |
| `.claude/skills` | Development guides for AI agents |

## Third-party software

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
