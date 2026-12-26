# Decisions

Significant design decisions are recorded as Architecture Decision Records (ADRs) in
[`docs/adr`](https://github.com/oguzhanaknc/illusion/tree/main/docs/adr). Each record describes the
context, the decision and its consequences. ADRs are written in English only; they are engineering
records rather than user documentation.

| ADR | Title |
| --- | --- |
| [0001](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0001-record-architecture-decisions.md) | Record architecture decisions |
| [0002](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0002-dependency-management.md) | Pinned dependencies with FetchContent |
| [0003](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0003-type-identity-across-modules.md) | Type identity and services across modules |
| [0004](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0004-archetype-ecs.md) | Archetype-based ECS with chunked SoA storage |
| [0005](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0005-job-system.md) | Job System with a bounded lock-free queue |
| [0006](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0006-documentation-languages.md) | Bilingual documentation |
| [0007](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0007-event-bus.md) | Single-threaded event bus with immediate and queued delivery |
| [0008](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0008-virtual-file-system.md) | Virtual file system with mount points |
| [0009](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0009-renderer-foundation.md) | Renderer foundation: NVRHI on Vulkan 1.3, run-time loader, y-up clip space |
| [0010](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0010-shader-pipeline.md) | Slang shaders compiled to SPIR-V at build time |
| [0011](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0011-gamepads-sdl3.md) | Gamepads through SDL3, with virtual devices for tests |
| [0012](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0012-input-actions.md) | Action mapping with a text binding format and stable glyph identifiers |
| [0013](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0013-forward-pbr-renderer.md) | Forward PBR renderer with reversed-Z, CPU culling and instancing |
| [0014](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0014-image-based-lighting.md) | Image-based lighting: GPU-baked cube maps, SH irradiance, multiple-scattering split sum |
| [0015](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0015-cascaded-soft-shadows.md) | Cascaded shadow maps with PCSS for one directional light |
| [0016](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0016-hdr-post-processing.md) | HDR pipeline with depth prepass, GTAO, TAA, bloom and tonemapping |
| [0017](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0017-gpu-occlusion-culling-and-motion-vectors.md) | Two-phase GPU occlusion culling, indirect draws and per-object motion vectors |
| [0018](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0018-bindless-multi-draw.md) | Bindless materials, geometry pools and multi-draw indirect |
| [0019](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0019-asset-ids-cooked-formats-import-cache.md) | Asset ids, cooked asset files and a content-hashed import cache |
| [0020](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0020-asset-streaming.md) | Asset streaming: an I/O thread, the Job System and main-thread publication |
| [0021](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0021-packed-archives.md) | Packed archives, archive mounts and cooked shipping |
| [0022](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0022-reflection-and-scene-files.md) | Component reflection with stable names and JSON scene files |
| [0023](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0023-jolt-physics-integration.md) | Jolt Physics on the Job System, ECS-driven bodies and a fixed step |
| [0024](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0024-audio-with-miniaudio.md) | Audio with miniaudio, mixed on an audio thread that owns its state |
| [0025](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0025-physics-extensions.md) | Mesh and hull geometry, characters, joints and shape queries |
| [0026](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0026-audio-effects-and-background-loading.md) | Audio effects, sound cones and clips loaded through the asset streamer |
| [0027](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0027-module-system-and-hot-reload.md) | Game modules: a C entry point, service injection and hot reload that hands Component types over |
| [0028](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0028-json-api-and-expected.md) | A non-throwing public JSON API over private yyjson, and Expected for recoverable errors |
| [0029](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0029-localization.md) | Localization with stable keys, compiled English, data-file locales and a MessageFormat subset |
| [0030](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0030-editor-tree-and-export-boundary.md) | A separate editor tree, a command-first editor and an enforced export boundary |
| [0031](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0031-editor-ui-stack.md) | The editor UI stack: Dear ImGui docking with our backends, a gamma-space UI target, theme tokens, fonts and icons |
| [0032](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0032-reflection-v2.md) | Reflection v2: metadata, struct reflection, a JSON value API and migrations |
| [0033](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0033-entity-ids-names-scene-format-v2.md) | Persistent entity ids, names and scene format v2 |
| [0034](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0034-transform-hierarchy.md) | Transform hierarchy with world-space truth, Disabled and Inactive |
| [0035](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0035-asset-references.md) | Asset references by virtual path, and authoring/runtime render Components |
| [0036](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0036-editor-command-core.md) | Typed editor command core, transactions, operation-log undo, crash journal and project layout |
| [0037](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0037-editor-rpc-protocol.md) | Editor RPC protocol: JSON-RPC 2.0 over NDJSON on stdio and AF_UNIX, tokens and permission modes |
| [0038](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0038-agent-acceptance-transcripts.md) | Agent acceptance tests from replayable transcripts |
| [0039](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0039-mcp-bridge.md) | A dual-era MCP bridge with tools generated one to one from editor commands |
| [0040](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0040-renderer-extension-points.md) | Expose renderer extension points for editors and tools |
| [0041](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0041-module-api-v3.md) | Module API v3: start and stop per World, a multi-world host and host service interfaces |
| [0042](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0042-play-mode-and-game-session.md) | Play mode through scene snapshots and a shared GameSession runtime |
| [0043](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0043-project-modules-built-by-the-editor.md) | Project modules built by the editor through a module SDK package |
| [0044](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0044-component-layout-migration-on-hot-reload.md) | In-place Component layout migration on hot reload |
| [0045](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0045-asset-catalog-and-file-watching.md) | Asset catalog and file watching |
| [0046](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0046-prefabs-as-instance-records.md) | Prefabs as instance records with field-level overrides and nesting |
| [0047](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0047-particle-effects.md) | Particle effects: a saved emitter Component, a deterministic CPU simulation, GPU billboards |
| [0048](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0048-wind.md) | Wind: a scene Component, vertex displacement per Material, particles that follow it |
| [0049](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0049-day-and-night.md) | Day and night: an analytic sky drawn per pixel, its sun as the main light, a small cube map redrawn in place |
| [0050](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0050-volumetric-fog.md) | Volumetric fog in a froxel grid: injected with shadowed light, temporally reprojected, integrated front to back |
| [0051](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0051-point-light-shadows.md) | Point light shadows: opt-in per light, a budget of cube maps in one array, reversed depth, PCSS |
| [0052](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0052-mesh-levels-of-detail.md) | Mesh levels of detail: index ranges per submesh, made on import with meshoptimizer, chosen by projected error; foliage cards are thinned; per-renderer bias |
| [0053](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0053-leaf-translucency.md) | Leaf translucency: thin-surface diffuse transmission in the glTF model |
| [0054](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0054-texture-compression.md) | Texture compression: BC7, BC5, BC4 and BC6H made on import (bc7enc, rgbcx and an own BC6H encoder), chosen by material use with a sidecar override; mip streaming by resident range |
| [0055](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0055-exported-games.md) | Exported games: a player library linked with the project's static modules from the SDK, the game's description compiled in, packed data, CPack packages and signing hooks |
| [0056](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0056-store-service-and-steamworks.md) | Stores: a vendor-neutral StoreService with a null store that is always built, and an optional Steam library built only against a user-supplied Steamworks SDK |
| [0057](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0057-game-ui.md) | Game UI: elements are Entities with saved Components under a canvas, signed distance field fonts baked with stb_truetype, a batched draw list drawn after tonemapping, navigation through InputActions and a polled UiService |
| [0058](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0058-saved-games.md) | Saved games: slot files of the entities tagged Saved, written as scene JSON in a checksummed container, atomically with one backup on a save thread, through a polled SaveService |
| [0059](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0059-skeletal-animation.md) | Skeletal animation: skins and clips cooked into the model, poses in an AnimationWorld outside the ECS, skinning once per frame in a compute pass |
| [0060](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0060-animation-graphs.md) | Animation graphs: layered state machines as `.animgraph` assets driven by parameters, with blend spaces, events and root motion, through a polled AnimationService |
| [0061](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0061-sockets-ik-and-ragdolls.md) | Sockets, look-at, two-bone IK, spring bones and ragdolls as Components evaluated as fixed stages after the animation graph; foot placement raycasts in GameSession |
| [0062](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0062-navigation-and-ai.md) | Navigation and AI: tiled Recast navmeshes baked from colliders in the editor and at run time, a deterministic crowd on the Job System steering CharacterControllers, behaviour trees as `.behavior` assets with typed blackboards, sight and hearing perception, through polled NavService and AiService |
| [0063](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0063-material-shaders.md) | Material shaders: Slang surface functions in `.shader` assets with declared parameters, compiled per pass variant by the pinned slangc at cook time and on hot reload; the player loads cooked SPIR-V |
| [0064](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0064-virtual-cameras.md) | Virtual cameras: saved rigs of body, aim and noise stages; a camera brain on the real camera blends to the highest-priority live one; evaluated after Hierarchy in a GPU-free camera library |
| [0065](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0065-retargeting-and-aim-layers.md) | Retargeting and aim layers: rig maps cooked with the skeleton, generated at import and corrected in the sidecar; model-space rest-pose corrections bound once per clip and rig; additive aim layers in model space and a procedural Aim stage on the spine |
| [0066](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0066-decals.md) | Decals: box-projected decal shaders on the material system write a decal buffer after the depth prepass that the forward pass blends before lighting; receivers chosen by decal layers; a fixed-capacity pool behind DecalService for decals spawned by game code |
| [0067](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0067-cinematic-post-effects.md) | Cinematic post effects: a half-resolution gather depth of field from a thin lens on the camera, tile-based per-object motion blur with a shutter angle, screen-space flares and lens dirt after TAA and before bloom; saved singletons, the lens per shot on virtual cameras, quality levels in the render settings |
| [0068](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0068-gameplay-foundations.md) | Gameplay foundations: GameSession owns the game clock (pause, time scale), the readiness gate and scene changes with persistent entities; runtime settings and gameplay helpers as saved Components |
| [0069](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0069-shooter-demo.md) | The shooter demo: gameplay in its module with data in JSON, placeholder assets generated in the repository, real CC0 packs fetched on the owner's machine, verified by scripted autoplay with fixed steps |
| [0070](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0070-fbx-import.md) | FBX import through ufbx into the same model data as glTF; joint names normalised for rig maps |
| [0072](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0072-clustered-lights-reflections-and-sky-lighting.md) | Clustered forward lighting for up to 1024 point and spot lights, screen-space reflections in the forward pass, image-based light from the atmosphere or the SkyLight per scene |
| [0073](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0073-reflection-and-irradiance-probes.md) | Reflection probes as box-projected slots of a cube map array captured by the scene renderer, L2 SH irradiance volumes with visibility, contact shadows, baked `.probes` files |
| [0074](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0074-terrain.md) | Heightmap terrain in `.terrain` tiles drawn by CDLOD through `[Terrain]` material shaders, Jolt height fields, painted layers, holes, streaming, vegetation with octahedral impostors, GPU grass |
| [0075](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0075-shadow-caster-culling-and-caching.md) | Shadow casters left out when their shadow falls on nothing in the view; shadows of still casters kept in scrolling maps per cascade |
| [0076](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0076-gpu-grass.md) | Grass placed by a compute pass per view as instances of ordinary Meshes on any ground mesh, thinned with distance |
| [0077](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0077-point-light-shadow-geometry.md) | Point light shadows drawn anew every frame with less geometry: tight boxes per cube face, clusters of 256 triangles, levels of detail by the light's texels |
| [0078](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0078-water.md) | Water as a shading model of blended material shaders that reads the depth and colour of the frame behind it |
| [0079](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0079-shader-globals.md) | Eight values in the view constants that the game gives to every material shader |

To propose a new decision, copy `docs/adr/0000-template.md` and follow the
[contributing guide](../contributing.md#architecture-decision-records).
