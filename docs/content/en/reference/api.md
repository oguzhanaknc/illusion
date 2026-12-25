# API Reference

The API reference is generated from the comments in the public headers with Doxygen. Every public
declaration is documented; CI fails if one is not.

## Generating the reference locally

Install [Doxygen](https://www.doxygen.nl/) 1.9 or newer, then run from the repository root:

```bash
doxygen docs/Doxyfile
```

Open `build/api/index.html` in a browser.

## Public headers

| Header | Contents |
| --- | --- |
| `illusion/core/Base.hpp` | Fixed-width types, platform macros, alignment helpers |
| `illusion/core/Assert.hpp` | `ILL_ASSERT`, `ILL_VERIFY`, `ILL_CHECK`, assert handlers |
| `illusion/core/Log.hpp` | `Logger`, `LogSink`, `ConsoleSink` and `ConsoleStreams`, `MemorySink`, `LogRingSink` and `LogRecord`, `ILL_LOG_*` macros |
| `illusion/core/Memory.hpp` | `LinearAllocator`, `PoolAllocator`, aligned allocation |
| `illusion/core/Expected.hpp` | `Expected<T, E>`, `Unexpected`, `unexpected()`: values or errors for recoverable failures |
| `illusion/core/Json.hpp` | `JsonDocument`, `JsonValue`, `JsonMutDocument`, `JsonMutValue`, `JsonError`: strict non-throwing JSON reading and canonical writing |
| `illusion/core/Random.hpp` | `Random` (deterministic xoshiro256**), `secureRandomBytes` |
| `illusion/core/JobSystem.hpp` | `JobSystem`, `JobCounter`, `Job` |
| `illusion/core/InplaceFunction.hpp` | Allocation-free type-erased callable |
| `illusion/core/Thread.hpp` | Thread names, thread indices, spin-wait hint |
| `illusion/core/AssetId.hpp` | `AssetId`, asset paths with fragments, `builtinAssetPaths` |
| `illusion/core/AssetRef.hpp` | `AssetRef`, `AssetPathTable`, `AssetKind` |
| `illusion/core/VirtualPath.hpp` | Virtual path checks and `normalizeVirtualPath` |
| `illusion/core/Hash.hpp` | Stable FNV-1a and xxHash64 hashing |
| `illusion/core/Serialization.hpp` | `BinaryWriter`, `BinaryReader` (bounds-checked, little-endian) |
| `illusion/core/TypeName.hpp` | Compile-time type names |
| `illusion/core/Profiler.hpp` | Tracy profiling macros |
| `illusion/core/EventBus.hpp` | `EventBus`, `Subscription` |
| `illusion/core/Time.hpp` | `monotonicSeconds`, `Stopwatch`, `FrameClock`, `FixedTimestep` |
| `illusion/core/Version.hpp` | `SemanticVersion`, `engineVersion` |
| `illusion/core/Module.hpp` | `ModuleApi`, `ModuleCallbacks`, `ModuleContext`, `ModuleDependency`, `WorldRole`, `ServiceSet`, `makeModuleApi`, `ILL_MODULE`: the module side of game modules |
| `illusion/modules/ModuleHost.hpp` | `ModuleHost`: loads, checks, runs and hot-reloads modules on attached Worlds; `ModuleInfo` |
| `illusion/core/Math.hpp` | glm-based vector, matrix and quaternion types, `Aabb`, `Sphere`, `Obb`, `Plane`, `Frustum`, `Ray` and intersections, `screenToRay`, `perspectiveReversedZ`, `orthographicReversedZ`, Euler conversions |
| `illusion/ecs/World.hpp` | `World`, `Query`, `ChunkView`, `RawChunk` (`forEachMatching`) |
| `illusion/ecs/CommandBuffer.hpp` | Deferred structural changes |
| `illusion/ecs/Component.hpp` | Component registration and `ComponentRegistry` |
| `illusion/ecs/Entity.hpp` | `Entity` handle |
| `illusion/ecs/Reflection.hpp` | `reflect`, `ComponentReflection`, `FieldInfo`, `EnumReflection` |
| `illusion/ecs/SceneSerializer.hpp` | `saveScene`, `loadScene` (JSON scene files), `UnknownComponents`, scene settings |
| `illusion/ecs/EntityGuid.hpp` | `EntityGuid` Component, `GuidGenerator`, `assignMissingGuids`, `GuidEntityResolver` |
| `illusion/ecs/Name.hpp` | `Name` Component, `isValidEntityName` |
| `illusion/ecs/Hierarchy.hpp` | `Hierarchy`, `LocalTransform`, `Disabled`, `Inactive`, `WorldSpaceAuthority`; `setParent`, `reorder`, `destroyRecursive`, `setEnabled`, `HierarchyIndex`, `updateTransformHierarchy` |
| `illusion/ecs/Transform.hpp` | `Transform` Component (position, rotation, scale), `combine`, `relativeTo` |
| `illusion/ecs/Archetype.hpp` | Archetype storage (engine internal) |
| `illusion/platform/Platform.hpp` | `Platform`: windowing system lifetime, event pumping, `wake()`, `monitors()`, `keyDisplayName()` |
| `illusion/platform/Window.hpp` | `Window`, `WindowDesc`, `CursorMode`, `CursorShape`, `WindowIcon`: window state, clipboard, dropped files |
| `illusion/platform/Input.hpp` | `InputState`, `Key`, `MouseButton` |
| `illusion/platform/Events.hpp` | Window and input events |
| `illusion/platform/FileSystem.hpp` | `VirtualFileSystem`, platform directories |
| `illusion/platform/Archive.hpp` | `ArchiveReader`, `writeArchive`, `packDirectory` |
| `illusion/input/Gamepad.hpp` | `Gamepad`, `GamepadState`, `TriggerEffect`, gamepad events |
| `illusion/input/GamepadSystem.hpp` | `GamepadSystem`, `VirtualGamepad` |
| `illusion/input/InputActions.hpp` | `InputActions`, `InputBinding`, `BindingCapture`, glyphs, `glyphLabelKey`, `keyLabelKey` |
| `illusion/input/InputStrings.hpp` | Generated: `TextKey` constants of the "input" string table |
| `illusion/text/Localization.hpp` | `Localization`: string tables, translations, fallback chain, `pseudoLocale()` |
| `illusion/text/StringTable.hpp` | `StringTableData`, `TextKey`: compiled string tables generated by `illusion_textc` |
| `illusion/text/LocaleFile.hpp` | `LocaleFile`, `LocaleEntry`, `LocaleError`: the locale file format |
| `illusion/text/MessageFormat.hpp` | `MessageFormat`, `MessageArgument`, `MessageContext`: the ICU MessageFormat subset |
| `illusion/text/PluralRules.hpp` | `PluralRule`, `PluralCategory`, `PluralOperands`: CLDR cardinal plural rules |
| `illusion/text/NumberFormat.hpp` | `NumberFormat`, `formatNumber`: locale number separators |
| `illusion/text/LocaleId.hpp` | `LocaleId`: BCP 47 language tags |
| `illusion/text/TextOutput.hpp` | `TextOutput`: formatted text into a string or an arena |
| `illusion/text/SearchFold.hpp` | `searchFold`: locale-independent case and diacritic folding |
| `illusion/text/FuzzyMatcher.hpp` | `FuzzyMatcher`: ranked subsequence matching |
| `illusion/text/Utf8.hpp` | UTF-8 validation, decoding, encoding and `Utf8View` |
| `illusion/assets/Image.hpp` | `Image`, decoding, PNG encoding, mip generation |
| `illusion/assets/Mesh.hpp` | `MeshData`, `Vertex`, procedural Meshes |
| `illusion/assets/Model.hpp` | `ModelData`, `MaterialData`, `loadGltf` |
| `illusion/assets/AssetFormat.hpp` | `AssetId`, `AssetFile`, cooked image and model formats |
| `illusion/assets/AssetDatabase.hpp` | `AssetDatabase`: import cache for images and models |
| `illusion/assets/AssetStreamer.hpp` | `AssetStreamer`, `AssetHandle`: asynchronous loading of images, models and other files (`loadFile`) |
| `illusion/assets/AssetCooker.hpp` | `cookAssets`: import a directory ahead of time |
| `illusion/assets/MaterialAsset.hpp` | `MaterialAsset`: `.material` files, `parseMaterialAsset`, `writeMaterialAsset` |
| `illusion/assets/Environment.hpp` | Equirectangular mapping, `ShIrradiance`, `makeSkyImage` |
| `illusion/physics/PhysicsWorld.hpp` | `PhysicsWorld`: simulation, body and character control, mesh and hull geometry, joints, raycasts, shape casts, overlaps, contact events with impact speeds |
| `illusion/physics/PhysicsComponents.hpp` | `RigidBody`, `Collider`, `CharacterController`, `Joint` Components and their runtime state (`PhysicsBody`, `CharacterBody`, `PhysicsJoint`); `PhysicsMeshHandle` |
| `illusion/physics/PhysicsAssetResolver.hpp` | `PhysicsAssetResolver`: cooks the mesh assets of Colliders |
| `illusion/audio/AudioWorld.hpp` | `AudioWorld`: clips (also loaded in the background), playback, one-shots, mixer buses, bus filters, reverb, output; `AudioWorldDesc`, `AudioStats` |
| `illusion/audio/AudioComponents.hpp` | `AudioSource` (with filters, reverb send and cones), `AudioListener`, `AudioPlayback` Components; `AudioBus`, `AudioAttenuation` |
| `illusion/render/RenderDevice.hpp` | `RenderDevice`, `GpuInfo` (including bindless and multi-draw support): Vulkan device through NVRHI |
| `illusion/render/Swapchain.hpp` | `Swapchain`: presentation to a window |
| `illusion/render/DebugTriangle.hpp` | Diagnostic triangle renderer |
| `illusion/render/RenderResources.hpp` | `RenderResources`: GPU Meshes, Textures, Materials, environments and their Handles |
| `illusion/render/SceneRenderer.hpp` | `SceneRenderer`, `RenderView`, `RenderStats`, `RenderViewTargets`, `RenderGpuTimings`, `RenderDebugView`, `findMainCamera` |
| `illusion/render/ReadbackRing.hpp` | Bounded asynchronous texture readbacks with event queries |
| `illusion/render/DebugDraw.hpp` | Reserved debug geometry and depth-sampled overlays |
| `illusion/render/Shadows.hpp` | `ShadowSettings`, `ShadowCascades`, `computeShadowCascades`, `ShadowCasterVolume`, `directionalCasterVolume`, `pointCasterVolume`, `pointShadowFaceMatrix`, `pointShadowFace` |
| `illusion/render/UploadQueue.hpp` | `UploadQueue`: GPU uploads of streamed models with a byte budget |
| `illusion/render/PostProcess.hpp` | `PostProcessSettings` (ambient occlusion, bloom, TAA), `temporalJitter` |
| `illusion/render/SceneComponents.hpp` | Saved render Components: `MeshRenderer`, `ShadowMobility`, `Camera`, `DirectionalLight`, `PointLight`, `SkyLight`, `ProceduralSky` |
| `illusion/render/Components.hpp` | Runtime `RenderMesh`, `RenderSky`; `spawnModel` |
| `illusion/render/RenderAssets.hpp` | `RenderAssetCache`, `RenderAssetResolver`: asset references to GPU resources |
