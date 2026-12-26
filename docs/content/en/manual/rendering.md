# Rendering

The render module creates the GPU device, presents images to windows and draws ECS scenes with
physically based materials. It is built on [NVRHI](https://github.com/NVIDIA-RTX/NVRHI) over Vulkan 1.3
(MoltenVK on macOS); game code records GPU work with NVRHI command lists.

Headers: `#include <illusion/render/RenderDevice.hpp>`, `<illusion/render/Swapchain.hpp>`

!!! note "In progress"
    The scene renderer draws Meshes with PBR Materials, direct and image-based lighting, soft shadows,
    ambient occlusion, post-processing, GPU occlusion culling and bindless multi-draw rendering. The
    asset pipeline with streaming comes next (see the roadmap).

## Requirements

- A GPU driver with Vulkan 1.3 (dynamic rendering, synchronization2, timeline semaphores, cube map arrays). All
  current NVIDIA, AMD and Intel drivers qualify, as does Mesa (including the lavapipe software
  renderer used in CI).
- The Vulkan SDK is **not** required to build or run. Install it to get the validation layers, which
  the engine enables automatically in Debug builds when they are present.

## Creating the device

```cpp
illusion::RenderDeviceDesc desc;
desc.applicationName = "My Game";
auto device = illusion::RenderDevice::create(desc);
if (!device)
{
    return 1; // no suitable GPU; the reason is in the log
}
ILL_LOG_INFO("Game", "rendering on {}", device->gpu().name);
nvrhi::IDevice* gpu = device->device();
```

- The Vulkan loader is opened at run time; nothing links against the Vulkan SDK.
- When several GPUs qualify, `gpuPreference` chooses discrete (default) or integrated.
- `headless = true` creates a device without presentation support for tests, tools and servers.
  Otherwise a native `Platform` must exist, because the windowing system decides which surface
  extensions are needed.
- Only one `RenderDevice` may exist at a time. Destroy every NVRHI object and swapchain before it.

### Validation

`validation` (`ValidationMode::Default`: on when the engine is built with assertions, as in Debug and
CI builds) turns on the Vulkan validation layer, when installed, and NVRHI's own validation layer. Messages go to the log; `validationErrorCount()` counts errors. The
GPU tests and the sample fail if it is not zero.

## Presenting to a window

```cpp
auto swapchain = illusion::Swapchain::create(*device, *window);
nvrhi::CommandListHandle commands = device->device()->createCommandList();

while (!window->shouldClose())
{
    platform->pollEvents();
    if (swapchain->beginFrame()) // false while the window is minimized
    {
        commands->open();
        commands->clearTextureFloat(swapchain->currentBackBuffer(), nvrhi::AllSubresources,
                                    nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
        // ... draw into swapchain->currentFramebuffer() ...
        commands->close();
        device->device()->executeCommandList(commands);
        swapchain->present();
    }
}
device->waitIdle();
```

- `beginFrame()` waits until one of the `framesInFlight` (default 2) frame slots is free, then
  acquires a back buffer. When the window size changed, it recreates the swapchain first.
- Back buffers use an sRGB format when the display supports one, so shaders write linear colour.
- `vsync` (default on) selects FIFO presentation; without vsync, mailbox or immediate mode is used.
  `setVsync()` changes it at the next frame.
- A loop that renders without a swapchain (offscreen tools, the editor's viewports) paces itself with
  `FramePacer` (`<illusion/render/FramePacer.hpp>`): `beginFrame()` before recording a frame and
  `endFrame()` after executing it keep at most `framesInFlight` frames on the GPU. Without it, more than 16
  unfinished frames exhaust the versions of a volatile constant buffer and NVRHI reports a validation
  error.

## Drawing a scene

`SceneRenderer` draws every Entity that has a `Transform` and a `RenderMesh`, lit by
`DirectionalLight` and `PointLight` Entities. `RenderResources` owns the GPU Meshes, Textures and
Materials and hands out small Handles that Components store.

Headers: `<illusion/render/RenderResources.hpp>`, `<illusion/render/SceneRenderer.hpp>`,
`<illusion/render/Components.hpp>`, `<illusion/ecs/Transform.hpp>`

```cpp
illusion::RenderResources resources(*device);
illusion::SceneRendererDesc rendererDesc;
rendererDesc.colorFormat = swapchain->format();
auto renderer = illusion::SceneRenderer::create(*device, resources, rendererDesc);

illusion::World world;
const illusion::MeshHandle sphere = resources.createMesh(illusion::makeSphere(0.5f), "Sphere");
illusion::MaterialDesc gold;
gold.parameters.baseColorFactor = illusion::Vec4(1.0f, 0.77f, 0.34f, 1.0f);
gold.parameters.metallicFactor = 1.0f;
gold.parameters.roughnessFactor = 0.3f;
const illusion::MaterialHandle material = resources.createMaterial(gold);

world.create(illusion::Transform{}, illusion::RenderMesh{sphere, 0, material});

illusion::Transform sun;
sun.rotation = glm::quatLookAt(glm::normalize(illusion::Vec3(-0.4f, -1.0f, -0.6f)), illusion::Vec3(0.0f, 1.0f, 0.0f));
world.create(sun, illusion::DirectionalLight{illusion::Vec3(1.0f), 3.0f});
```

Every frame, build a `RenderView` from the camera and render into a colour target:

```cpp
illusion::Transform camera;
camera.position = illusion::Vec3(0.0f, 1.0f, 4.0f);
const illusion::UVec2 size = swapchain->size();
const auto view = illusion::RenderView::fromCamera(camera, illusion::Camera{},
                                                   static_cast<float>(size.x) / static_cast<float>(size.y));
commands->open();
renderer->render(commands, swapchain->currentBackBuffer(), world, view, &jobs);
commands->close();
device->device()->executeCommandList(commands);
ILL_LOG_DEBUG("Game", "{} draw calls", renderer->stats().drawCalls);
```

- `RenderMesh` names a GPU Mesh, one of its submeshes and a Material (an unset Material uses the
  default white, rough Material). Scenes use `MeshRenderer` with asset references instead (see below).
- Lights shine along their Transform's -z axis (`DirectionalLight`) or from its position
  (`PointLight`, `SpotLight`, fading to zero at `range`). The first 4 directional lights and up to 1024
  point and spot lights are used (see [Local lights](#local-lights)).
- `render()` culls Entities (see [Culling](#culling)), sorts them by Pipeline, Material and Mesh, and
  draws each run of identical (Mesh, submesh, Material) with one instanced draw per pass. `stats()`
  reports candidates, Entities inside the frustum, draw calls and triangles.
- The renderer owns a depth buffer that follows the size of the target. Create a `SceneRenderer` per
  view, with the colour format of its target.
- Colour targets with an sRGB format receive linear colour; UNORM targets receive sRGB-encoded colour,
  so both look the same.

### MeshRenderer and RenderMesh

Scenes describe what to draw with the saved Component `MeshRenderer`, which refers to assets by path
([asset references](assets.md#asset-references)); the renderer draws the runtime Component `RenderMesh`,
which holds GPU Handles. A `RenderAssetResolver` per World connects the two, through a `RenderAssetCache`
shared by every World drawn with the same `RenderResources`:

Header: `<illusion/render/RenderAssets.hpp>`

```cpp
illusion::RenderAssetCache cache(resources, streamer);
illusion::RenderAssetResolver resolver(cache);

world.create(illusion::Transform{}, illusion::MeshRenderer{.mesh = illusion::AssetRef("game:/models/ship.glb#mesh/0")});
world.create(illusion::Transform{}, illusion::MeshRenderer{.mesh = illusion::AssetRef("builtin:/mesh/cube"),
                                                           .material = illusion::AssetRef("game:/materials/paint.material")});
resolver.waitIdle(world, &jobs); // optional: finish loading before the first frame

// Every frame, before rendering:
streamer.update();
cache.update();
resolver.update(world, &jobs);
```

- `MeshRenderer` holds `mesh`, `submesh`, `material` (empty: the model's material for that submesh),
  `layers`, `decalLayers` (the [decal layers](decals.md#decal-layers) it receives decals on), `castShadows`,
  `visible`, `lodBias` (see [levels of detail](#levels-of-detail)) and `shadowMobility` (see
  [still and moving casters](#still-and-moving-casters)). Every `update()` compares each one with the key its `RenderMesh`
  was resolved from (in parallel, without allocating) and resolves only those that changed.
- Assets load in the background: a renderer keeps drawing what it drew before until its new assets are
  on the GPU (new renderers draw nothing until then). Streamed models are uploaded within
  `RenderAssetCacheDesc::uploadBytesPerUpdate`, one image or mesh at a time; textures have a budget of their
  own of the same size, shared by new textures and the levels added by
  [mip streaming](#texture-compression-and-mip-streaming), so textures arriving together spread over frames.
- With `SceneRendererDesc::backgroundPipelines` the pipelines of a material shader are built on background Jobs
  of the Job System given to `render()` when a surface first needs them; until they are built the surface is
  not drawn in any pass, so no frame waits for a pipeline compile. The player turns it on (except with
  `--fixed-step`) and so does the editor's Game view while a game runs in Play mode
  (`setBackgroundPipelines()`; its picks and readbacks wait while `SceneRenderer::buildingPipelines()` is true); tests and thumbnails, which must show every surface in their
  first frame, leave it off.
- A shadow caster whose bounding sphere is narrower than one texel of a cascade or of a point light's cube
  face is not drawn into that map: it could not show in it.
- A mesh that cannot be loaded draws nothing; a material that cannot be loaded draws with the default
  material. The cache logs why, `RenderAssetCache::error()` returns it and
  `RenderAssetResolver::statistics().failures` counts the renderers affected.
- Removing a `MeshRenderer` removes its `RenderMesh`. Code that builds geometry at run time writes
  `RenderMesh` directly (with `sourceKey` 0); the resolver leaves it alone. `RenderMesh` is not saved.
- The cache shares every asset between renderers and Worlds (100 renderers of one mesh upload it once)
  and counts the resolvers that use each asset (`references()`).
- **Live reload.** `AssetStreamer::reload(path)` (see [Streaming](assets.md#reloading-changed-files)) makes
  the cache load every asset made from that file again. The previous version keeps drawing until the new
  one is on the GPU, and stays if the new file cannot be loaded (`error()` says why). A `.material` file
  changes in place; meshes, models and environments get new Handles and every resolver resolves its
  renderers again on its next `update()`. An asset that failed loads again when its file is reloaded.
- **Eviction.** `RenderAssetResolver::releaseUnused(world)` stops using the assets no renderer of the World
  refers to any more, and `RenderAssetCache::evictUnused()` frees the GPU resources of every asset no
  resolver uses (and of the models and Textures only they used). Both walk everything: call them when
  assets may have gone, such as after loading another scene, not every frame.

### Skeletal animation

A skinned mesh moves with an `Animator` and is posed by an `AnimationWorld`; give the poses to the renderer
in `RenderView::animation` and it skins the mesh on the GPU once per frame, so every pass (shadows, the
depth prepass, shading and motion vectors) draws the posed shape. Without them, skinned meshes are drawn in
their bind pose. See [Animation](animation.md) for importing rigged models, the `Animator`, playback in the
editor and the skinning pass.

### Resource lifetime

`RenderResources` frees what it is told to release. Handles carry the generation of their slot, so a
released Handle is stale at once: renderers skip it, `isValid()` returns false, and releasing or updating
it again asserts. The memory is reused only after the GPU finished the frames submitted before the
release: `collect()` (called by the create functions and by `RenderAssetCache::update()`) frees what the
GPU no longer uses. Meshes live in shared vertex and index pools; freed ranges are reused, so reimporting
a model again and again keeps the pools at the same size.

```cpp
const illusion::MeshHandle mesh = resources.createMesh(illusion::makeCube());
resources.releaseMesh(mesh);           // stale at once: draws nothing, cannot be released again
ILL_ASSERT(!resources.isValid(mesh));
resources.collect();                   // once per frame: frees what the GPU no longer uses

illusion::MaterialDesc paint;
paint.parameters.baseColorFactor = illusion::Vec4(0.9f, 0.2f, 0.1f, 1.0f);
const illusion::MaterialHandle material = resources.createMaterial(paint);
paint.parameters.roughnessFactor = 0.2f;
resources.updateMaterial(material, paint); // same handle, no new binding set
```

- `releaseMesh()`, `releaseTexture()`, `releaseMaterial()`, `releaseEnvironment()` and `releaseModel()`
  ignore empty Handles. The default Material and Textures cannot be released.
- `updateMaterial()` rewrites a Material's factors and Textures under the same Handle. It makes a new
  binding set only when a Texture or the wrapping changed, so editing factors every frame is cheap.
  Update or release the Materials that use a Texture before releasing it.
- `statistics()` reports the use and capacity of the pools, their free ranges and how many released
  resources still wait for the GPU. It also reports Texture and environment memory (see
  [Texture compression and mip streaming](#texture-compression-and-mip-streaming)).

### Materials and shading

Materials follow the glTF 2.0 metallic-roughness model: base colour, metallic, roughness, normal,
occlusion and emissive, each a factor with an optional Texture. Alpha modes are opaque, mask (with a
cutoff) and blend; double-sided Materials disable back-face culling. Lighting uses the GGX
distribution, height-correlated Smith visibility and Schlick Fresnel, followed by exposure and ACES
tonemapping. Indirect light comes from a `SkyLight` (see below).

To draw a glTF model, load it with `loadGltf()` (see [Assets and Models](assets.md)), upload it with
`RenderResources::uploadModel()` and create its Entities with `spawnModel()`.

### Material shaders

Every Material draws with a material shader (ADR 0063): a [`.shader` file](assets.md#material-shaders) whose
`surface()` function the engine's passes call. The glTF material above is the built-in shader
`builtin:/shader/standard`, written against the same surface API; `builtin:/shader/error`, an unlit magenta
checker, marks Materials whose shader does not compile. Give `RenderResources` a cooked shader and name it in a
`MaterialDesc`:

```cpp
// A cooked shader (AssetDatabase::loadShader(), or a ShaderCompiler result in tools).
const illusion::ShaderHandle glow = resources.createShader(shaderAsset, "Glow");

illusion::MaterialDesc material;
material.shader = glow;
material.parameters.alphaMode = illusion::AlphaMode::Opaque; // alpha mode, sides and wrapping as before
material.shaderParameters = {{"glowColor", {0.1f, 0.8f, 1.0f, 0.0f}}, {"intensity", {3.0f, 0.0f, 0.0f, 0.0f}}};
material.shaderTextures = {{"mask", maskTexture}};
const illusion::MaterialHandle handle = resources.createMaterial(material);

// Hot reload: the new version replaces the old one; materials keep their values by name.
if (!resources.updateShader(glow, editedShaderAsset))
{
    ILL_LOG_WARN("Game", "the edited shader is invalid; the previous version stays");
}
resources.releaseShader(glow); // its materials draw with the standard shader from now on
```

- `createShader()` takes a `ShaderAsset` with all of its variants and returns an empty Handle, with an error in
  the log, when one is missing or the GPU rejects it. `standardShader()`, `errorShader()` and `foliageShader()`
  are always there and cannot be released; a `MaterialDesc` without a shader uses the standard one, or the
  foliage one for translucent Materials (see [Shading models](#shading-models)).
- `shaderParameters` and `shaderTextures` set the shader's fields by name; fields they leave out keep the
  shader's defaults, and names the shader does not declare are ignored, so a Material outlives edits of its
  shader. For the standard shader, `parameters` and the five Texture Handles fill its fields as before.
- Renderers build a shader's Pipelines (per pass, alpha mode and two-sidedness) the first time they draw it,
  keep them, and build them again after `updateShader()`. `stats().pipelinesBuilt` counts the Pipelines
  built in a frame: zero in the steady state.
- With [bindless rendering](#bindless-rendering), each Material's record in the Material table holds its
  parameters in its shader's layout, and its Textures are indices into the bindless array, so Materials of
  one shader share a multi-draw.
- `worldOffset()` runs in every pass (shadows, the depth prepass, Entity ids, shading and motion vectors), for
  this frame's time and the previous frame's, so the shape, its shadow and its motion agree. Shadow casters
  whose vertices do not move draw with the standard shader.
- Meshes keep glTF vertex colours (`COLOR_0`, `MeshData::colors`) for `SurfaceInput.color`; meshes without
  them read white. `SurfaceInput.customData` is zero for now, except on [grass](#grass).

### Decal shader

`builtin:/shader/decal` is the standard [decal shader](assets.md#decal-shaders) (ADR 0066). It writes all four
channels from one frame of an atlas.

| Field | Default | Meaning |
| --- | --- | --- |
| `baseColorFactor` | white | Multiplies the base colour texture, the decal's colour and, in alpha, the opacity. |
| `emissiveFactor` | black | Multiplies the emissive texture. |
| `normalScale` | 1 | Strength of the normal map. |
| `occlusionStrength` | 1 | How much the occlusion in the red channel of `ormTexture` counts (0 to 1). |
| `roughnessFactor` | 1 | Multiplies the roughness in the green channel of `ormTexture` (0 to 1). |
| `metallicFactor` | 0 | Multiplies the metallic in the blue channel of `ormTexture` (0 to 1). |
| `atlasColumns`, `atlasRows` | 1 | Frames of the atlas (1 to 16 each). |
| `baseColorTexture` | white | Base colour; alpha is the opacity. |
| `normalTexture` | flat normal | Tangent-space normal map. |
| `ormTexture` | white | Occlusion, roughness and metallic. |
| `emissiveTexture` | white | Emission. |

The decal's `variant` picks the atlas frame, numbered row by row from the top left (a 2 by 2 atlas of bullet
holes is `atlasColumns` 2, `atlasRows` 2 and the variants 0 to 3). `metallicFactor` defaults to 0, so a decal
does not make a surface metallic unless the Material says so.

The decal passes (`decal` and `decalEmission`) draw decal shaders; see [Decals](decals.md).

### Shading models

The `[ShadingModel("...")]` attribute of a shader's `Parameters` picks how the lighting treats its surface. The
model is fixed per shader, so each one compiles into its own Pipelines and a Material of the `Default` model
pays nothing for the others; Materials of different models mix freely in a frame and in the bindless path.

| Model | Reads from `SurfaceOutput` | Lighting |
| --- | --- | --- |
| `Default` | base colour, normal, metallic, roughness, occlusion, emission | Metallic-roughness PBR, as above. |
| `Unlit` | base colour, emission | The base colour as it is: no light, shadow or sky. |
| `Subsurface` | the above, `subsurfaceColor`, `thickness` | Diffuse light wraps past the terminator; the light beyond Lambert's is tinted by `subsurfaceColor`. A `thickness` of 1 wraps nothing (like `Default`), 0 wraps the light around the whole surface. |
| `TwoSidedFoliage` | the above, `subsurfaceColor`, `thickness` | [Translucency](#translucency): `1 - thickness` of the diffuse light passes to the other side, tinted by `subsurfaceColor`. |
| `ClearCoat` | the above, `clearCoat`, `clearCoatRoughness` | A second, dielectric specular lobe over the base along the geometric normal, with its own roughness; the base loses the light the coat reflects. A `clearCoat` of 0 is `Default`. |
| `Water` | normal, roughness, emission, opacity, `absorption`, `scattering`, `refraction`, `caustics`, `causticsSize`, `causticsTime`, `foam` and the foam's base colour | [Water](#water): what lies behind the surface, bent, absorbed and lit on its way, under a dielectric reflection. |

The extra fields default to values that leave a surface as it was: `thickness` 1, `clearCoat` 0, no absorption, scattering
or foam. Wrapped light
reaches only where a light reaches the surface: a shadowed side stays dark, so the scatter shows most in the
penumbra and under lights without shadows.

```slang
[ShadingModel("ClearCoat")]
struct Parameters
{
    [Color(0.6, 0.05, 0.05, 1)] float3 paint;
    [Default(0.08)] [Range(0, 1)] float coatRoughness;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    SurfaceOutput output = defaultSurface();
    output.baseColor = p.paint;
    output.roughness = 0.7; // the rough paint under the coat
    output.clearCoat = 1.0; // a full coat
    output.clearCoatRoughness = p.coatRoughness;
    return output;
}
```

The standard shader uses `Default`. A `MaterialDesc` without a shader whose `diffuseTransmission` is above zero
draws with `builtin:/shader/foliage` (`foliageShader()`), the same surface in the `TwoSidedFoliage` model, so
leaves and grass keep their look; a Material that names `standardShader()` keeps the `Default` model and its
transmission has no effect.

### Texture compression and mip streaming

Images are compressed to BC formats on import (see [texture compression](assets.md#texture-compression) for
the formats and the settings that choose them). A compressed `Image` reaches the GPU as it is, so a Texture
takes a quarter of the memory of RGBA8 (BC7, BC5) or an eighth (BC4), and an environment an eighth of
RGBA16F (BC6H).

- `RenderResources::createTexture()` uploads the levels of a block-compressed image unchanged when the
  device samples BC formats (`GpuInfo::textureCompressionBC`). `RenderDeviceDesc::compressedTextures` (on by
  default) can turn that off. Without BC support the images are decoded on the CPU and uploaded as RGBA8,
  and the renderer logs one warning that they take 4 to 8 times the memory. No supported platform needs
  this today.
- Every normal map is sampled the same way: the shader reads x and y and rebuilds z, so a BC5 map and an
  RGB map look alike.
- `RenderResources::statistics()` reports `textureBytes` and `environmentBytes` (what is on the GPU),
  `textureBytesUncompressed` and `environmentBytesUncompressed` (what the same Textures would take as RGBA8
  or RGBA32F, and the environments as RGBA16F) and `streamingSavedBytes` (levels left out by mip streaming).

```cpp
const illusion::RenderResourceStatistics stats = resources.statistics();
ILL_LOG_DEBUG("Game", "textures {} bytes of {} uncompressed, {} saved by streaming", stats.textureBytes,
              stats.textureBytesUncompressed, stats.streamingSavedBytes);
```

**Mip streaming.** A Texture can keep only some of its levels in memory. Its *resident range* is
`[textureFirstMip(), textureMipCount())`: level 0 is the largest, so a first level of 2 leaves out the two
largest levels and the Texture takes about a sixteenth of the memory. `createTexture(image, firstMip)` uploads
a Texture with only the levels from `firstMip` on, and `setTextureMips()` changes the range later:

```cpp
// image is the illusion::Image the Texture is made from.
const illusion::TextureHandle texture = resources.createTexture(image, 2u, "Rock"); // levels 2 and up
const bool raised = resources.setTextureMips(texture, 0u, &image);                  // all levels again
resources.setTextureMips(texture, 3u);                                              // drop to levels 3 and up
```

- A change builds a new Texture for the range, copies the levels both ranges share on the GPU and uploads
  only the added levels from the `Image`. The Handle stays valid and `textureFirstMip()` and `statistics()`
  report the new range at once. Materials start using the new Texture in a later `collect()`, once the GPU
  has finished writing it, so nothing half-written is drawn; the old Texture is freed after that. Raising a
  Texture needs the `Image` it was made from; dropping levels does not.
- `setTextureMips()` returns false and changes nothing for an empty, stale or default Texture, for a raise
  without an `Image`, or for a different `Image`.

`RenderAssetCache` streams the Textures of `.material` files on its own. Set
`RenderAssetCacheDesc::textureBudgetBytes` to the GPU bytes those Textures may take and pass the views the
scene is seen from when you update the resolver:

```cpp
illusion::RenderAssetCacheDesc desc;
desc.textureBudgetBytes = 256ull << 20; // 0 (the default) keeps every level resident
illusion::RenderAssetCache cache(resources, streamer, desc);
illusion::RenderAssetResolver resolver(cache);

// Every frame, for a perspective camera with a vertical field of view of fovY radians:
const illusion::UVec2 size = swapchain->size();
const float pixelsPerUnit = static_cast<float>(size.y) / (2.0f * std::tan(fovY * 0.5f));
const illusion::TextureStreamingView views[] = {{.position = camera.position, .pixelsPerUnit = pixelsPerUnit}};
streamer.update();
cache.update();
resolver.update(world, &jobs, views);
```

- `update(world, jobs, views)` does what `update(world, jobs)` does and then reports, for every material, the
  largest size in pixels at which a visible renderer that uses it appears (the bounds of its submesh, the
  world scale and the distance to the nearest view). It does not allocate. For an orthographic view, put
  `position` far behind the camera and multiply `pixelsPerUnit` by that distance.
- From the demand, the cache picks the first level each Texture needs, so that its first resident level has
  about as many pixels on its longer side as the Texture covers on screen. While the wanted levels together exceed the budget, it
  drops the largest levels of every Texture one step at a time until they fit. A material that no renderer
  reports falls to its smallest levels.
- Adding levels loads the image again through the `AssetStreamer` and counts against
  `uploadBytesPerUpdate`, like model uploads. Dropping levels waits for `textureStreamingCooldown` updates of
  lower demand (120 by default), so a Texture that goes out of view for a moment does not flicker between
  sizes. Levels up to `textureStreamingMinSize` pixels on their longer side (64 by default) are always resident.
- `RenderAssetCache::statistics()` counts `streamedTextures` (Textures with levels left out now),
  `textureRaises` and `textureDrops`.
- Not streamed: the sprite Textures of particle emitters and the images inside glTF models; they stay
  fully resident. With a budget of 0 nothing is streamed. See
  [ADR 0054](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0054-texture-compression.md).

### Wind

A `Wind` Component (one per scene) makes vegetation move and particles drift. It has a direction, an
average `speed` in m/s, and gusts: `gustStrength` (0 steady, 1 from calm to double speed) and
`gustFrequency` (gusts per second at a point). Gust fronts travel downwind at the wind's speed, so a field of
grass bends in waves.

Materials choose how they react, so trunks, leaves and rocks of one model can differ:

- `windSway` bends the whole object away from the wind: metres of offset per m/s at 1 m above its origin,
  growing with the height squared, so the base stays put and the top leans. The top sinks a little as it
  leans, keeping the stem's length.
- `windFlutter` adds a fast jitter of every vertex with its own phase (leaves, grass blades): metres per m/s,
  times the wind's `turbulence`.

The offsets are computed in the vertex shader of every pass: shading, the depth prepass, entity IDs,
shadow maps and motion vectors (with the previous frame's wind), so TAA and shadows stay stable. Casters
with wind are drawn with their own Material in shadow maps instead of batching by Mesh alone.
`ParticleEmitter::windFactor` makes particles take on the wind's velocity (see [Particles](particles.md)).

```cpp
world.create(illusion::Name{"Wind"}, illusion::Wind{.direction = {1.0f, 0.0f, 0.4f}, .speed = 4.0f});

illusion::MaterialData leaves = illusion::MaterialData{};
leaves.windSway = 0.004f;    // a 6 m tree leans about 0.6 m in a 4 m/s wind
leaves.windFlutter = 0.006f; // leaves shake by about 2 cm
emitter.windFactor = 1.5f;   // smoke drifts downwind

illusion::advanceWind(world, deltaSeconds); // GameSession and the editor call this for you
```

The wind's clock is the runtime `WindState`; `advanceWind()` adds and advances it. `windVelocity()` gives
the air's velocity at a point for gameplay, matching what the renderer shows.

### Grass

A `Grass` Component covers a ground with small plants. The GPU scatters them around the camera in every frame, so
nothing is stored per plant and a meadow of any size costs only what is seen of it.

```cpp
// The ground's mesh paints its paths into the green vertex colour (0: no grass).
world.create(illusion::Grass{.mesh = illusion::AssetRef("game:/models/tuft.glb#mesh/0"),
                             .ground = meadow,
                             .density = 12.0f,      // tufts per square metre
                             .distance = 70.0f,     // metres from the camera
                             .fullDistance = 12.0f, // beyond, fewer and wider tufts
                             .minScale = 0.7f,
                             .maxScale = 1.3f,
                             .densitySource = illusion::GrassDensity::VertexGreen});
```

- **The tuft** is an ordinary Mesh that stands on its origin (its first Submesh is drawn) with an opaque or masked
  material: wind, `worldOffset()` and custom surface shaders work as on any Mesh, and
  `SurfaceInput.customData.x` is a random number from 0 to 1 per tuft, for varied colours. Make a tuft of several blades
  rather than one. Import it with levels of detail; distant tufts use them.
- **The ground** is the uppermost surface of the Meshes of `ground` and its descendants; empty means the Entity itself.
  Several `Grass` Entities may share one ground, for example grass and two kinds of flowers with different `seed`
  values. Ground steeper than `slopeLimit` stays bare, and `densitySource` thins the grass by a vertex colour of the
  ground. The renderer keeps a height map of each ground and draws it again when the ground changes, so use `Grass` on
  ground that stands still.
- **Distance**: up to `fullDistance` metres every tuft is drawn. Beyond, fewer and wider ones cover the same ground,
  and at `distance` the last ones shrink into it. A smaller `fullDistance` is the first thing to try when grass costs too
  much.
- Tufts receive shadows, light, probes and fog. They cast no shadows except
  [contact shadows](#contact-shadows), receive no decals and are not in probe captures and bakes.
- `SceneRendererDesc::maxGrassInstances` limits the tufts of one view (131,072 by default). Grass that would need more
  gets evenly thinner. A view draws the 64 nearest `Grass` in reach. `RenderStats::grassFields` counts the `Grass` in reach, and
  `SceneRenderer::readGrassInstances()` the tufts drawn.

See [ADR 0076](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0076-gpu-grass.md).

### Water

A Mesh whose Material names the shader `builtin:/shader/water` is a water surface: you see its bed, bent by the
ripples and darker and greener with the depth, the shore fades in softly, and the surface mirrors the sky and what
stands around it. Lay a flat Mesh at the height of the water, let it reach into the shore, and give the Material some
parameters:

```json
{
  "shader": "builtin:/shader/water",
  "parameters": {
    "clearColor": [0.42, 0.6, 0.44], "clearDepth": 2.5,
    "murkColor": [0.24, 0.3, 0.18], "murk": 0.3,
    "waveSize": 0.8, "waveSteepness": 0.1,
    "flow": [0.4, 0.1],
    "foam": 0.5, "causticsSize": 0.4
  }
}
```

| Parameter | Default | Meaning |
| --- | --- | --- |
| `clearColor`, `clearDepth` | grey green, 3 | What is left of white light after `clearDepth` metres of water. A larger depth makes clearer water. |
| `murkColor`, `murk` | green, 0.2 | The light that floating particles scatter, and how much of it per metre. 0 is spring water, 1 a muddy pond. |
| `refraction` | 1 | How far the ripples bend the view of the bed (0: not at all). |
| `roughness` | 0.05 | Of the surface between the ripples. |
| `shoreFade` | 0.1 | Metres of depth over which the surface fades in at the shore. |
| `waveSize`, `waveSteepness`, `waveSpeed` | 1.2, 0.12, 1 | Metres from crest to crest of the longest ripples, their slope and the speed of their time. |
| `flow` | 0, 0 | A current that carries the ripples, in metres per second along the world's X and Z. |
| `flowMap`, `flowMapSpeed` | none, 0 | A Texture whose red and green hold the current along X and Z (0.5: none) and its speed where the Texture is full, for streams that bend. |
| `foam`, `foamDepth`, `foamColor` | 0, 0.15, white | How much foam gathers at the shore and around what stands in the water, up to which depth in metres, and its colour. |
| `foamMap` | none | A Texture whose red holds foam in open water, for the foot of a weir or a mill wheel. |
| `caustics`, `causticsSize` | 1, 0.6 | Strength of the lines of sunlight that the ripples gather on the bed (0: none), and metres between them. |

- **The ripples run with the scene's `Wind`**, whose clock moves them. A scene without a `Wind` has water that stands
  still.
- **Reflections** use the settings of the [screen-space reflections](#screen-space-reflections); what is not on the screen
  comes from [reflection probes](reflection-probes.md) and the sky. Place a probe near water that stands under trees or
  between walls. `PostProcessSettings::reflections` turned off leaves the probes and the sky.
- **Light in the water**: the sun and every lamp light the murk, with their shadows.
- **Caustics** move over the bed where the sun (a `DirectionalLight` or the sky's sun and moon) shines on the surface: weak
  just under it, sharpest at about twice `causticsSize` metres and faint far below. The light of lamps and of the sky
  stays even. They belong to a bed that is seen through the surface. In a scene under water, let the bed's own material
  shader multiply its `baseColor` by `waterCaustics()` of `illusion/WaterCaustics.slang`.
- **From below**, the world above shows in a round window and the rest of the surface mirrors the water. Make the Material
  `doubleSided` for that, and fill the space under the surface with a `VolumetricFog` in a scene under water.
- Water is drawn after all opaque surfaces, whatever the Material's `alphaMode` is. It casts no shadow, receives no decals,
  and it writes no depth: depth of field and motion blur follow the bed. Particles are drawn over the water, also those
  below its surface. Other blended Meshes show through it only when they are farther away than its Mesh, and of two
  waters behind each other the nearer one hides the farther one's surface. Cut long rivers into pieces, so that they are
  sorted well.
- A view without water costs nothing extra. One with water copies the depth and the colour once and shades the pixels of
  the water about as much as a reflecting opaque surface. `RenderStats::waterSurfaces` counts the Submeshes drawn.

The surface can be written anew, for rapids or a magic pool, with the `Water` [shading model](#shading-models) and the
ripples of `illusion/Water.slang`:

```slang
#include "illusion/Water.slang"

[ShadingModel("Water")]
struct Parameters
{
    [Color(0.4, 0.6, 0.45, 1)] float3 clearColor;
    [Default(0.3)] [Range(0, 2)] float foamDepth;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const WaterSlope ripples = waterRipples(input.worldPosition.xz, input.time, 0.8, 0.1, waterFootprint(input));
    SurfaceOutput output = defaultSurface();
    output.normal = waterNormal(input, ripples.slope);
    output.roughness = waterRoughness(0.05, ripples.lost);
    output.absorption = waterAbsorption(p.clearColor, 2.5);
    output.foam = 1.0 - smoothstep(0.0, p.foamDepth, input.waterDepth); // white where the water is shallow
    output.opacity = smoothstep(0.0, 0.05, input.waterDepth);
    return output;
}
```

See [ADR 0078](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0078-water.md).

### Translucency

Thin surfaces such as leaves, grass blades, paper and cloth let light through. `diffuseTransmission` (0 to
1) is the fraction of a Material's diffuse light that passes to the other side: light reaching the back
face leaves the front as soft diffuse light, tinted by the base colour times `diffuseTransmissionColor`,
and the light reflected on the lit side drops by the same fraction, so the surface creates no energy.
Under an even sky a white translucent surface therefore looks the same as an opaque one; against the sun
it glows. Metals do not transmit. This is the glTF `KHR_materials_diffuse_transmission` extension: models
that use it import their factors (its two textures are not read).

Shadows still apply: a leaf behind another leaf, or behind a trunk, stays dark. The shadow test of a
translucent surface uses the side the light reaches, so a single leaf does not shade itself. Translucent
Materials draw with `builtin:/shader/foliage`, the `TwoSidedFoliage` [shading model](#shading-models); a
material shader gets the same light by naming that model and setting `thickness` and `subsurfaceColor`.

```cpp
illusion::MaterialData leaf = illusion::MaterialData{};
leaf.alphaMode = illusion::AlphaMode::Mask;
leaf.doubleSided = true;
leaf.diffuseTransmission = 0.4f;                    // 40% of the diffuse light passes through
leaf.diffuseTransmissionColor = {0.9f, 1.0f, 0.5f}; // the light inside a leaf turns yellow-green
```

### Culling

Entities with the `Inactive` tag (they or an ancestor are [Disabled](ecs.md#disabled-and-inactive)) are not
drawn, and their lights and sky lights do not shine. Each frame the renderer culls in two steps:

1. **Frustum culling** on the CPU, in parallel on the Job System: Entities outside the view (and outside
   every shadow cascade) are skipped.
2. **Occlusion culling** on the GPU for opaque and alpha-masked Meshes: objects hidden behind others
   are not drawn. It works in two phases. First, objects are tested against the depth of the previous
   frame and the survivors are drawn into the depth prepass. Then the remaining objects are tested
   against a depth pyramid of that new depth and drawn if they are visible after all. An object that
   comes into view is therefore drawn in the same frame; nothing pops in late.

```cpp
renderer->setOcclusionCulling(true); // the default
renderer->render(commands, target, world, view, &jobs);
// ... after the GPU finished the frame (for example in a statistics overlay one frame later):
ILL_LOG_INFO("Game", "{} of {} opaque instances drawn", renderer->readGpuDrawnInstances(),
             renderer->stats().visible);
```

- The GPU writes the instance counts of indirect draws, so the CPU does not wait for culling results.
  `readGpuDrawnInstances()` reads them back for tools and statistics; call it only after the GPU has
  finished the frame.
- Occlusion culling pays off with many objects and real occluders (buildings, terrain). For scenes of
  a few large objects, `setOcclusionCulling(false)` saves the depth-pyramid passes.
- Blended Meshes and shadow casters are culled against the frustum only.

### Levels of detail

A submesh can carry up to three coarser **levels of detail** (`Submesh::lods`): simplified versions that
use fewer triangles. Imported glTF models get them automatically (see
[import settings](assets.md#import-settings)); for your own Meshes call `generateLods()`. For every instance
the culling Jobs pick the coarsest level whose geometric error, projected onto the screen, stays within
`RenderView::lodPixelError` pixels (1 by default), so objects keep their silhouette while far ones cost a
fraction of their triangles.

```cpp
illusion::MeshData tree = illusion::makeSphere(1.0f, 64, 32);
illusion::generateLods(tree); // up to three coarser levels, each about half the triangles

illusion::RenderView view = illusion::RenderView::fromCamera(cameraTransform, camera, aspect);
view.lodPixelError = 1.0f;   // the default; 0 always draws full detail
view.lodFadeSeconds = 0.25f; // the default; 0 switches levels at once
view.deltaSeconds = frameSeconds;
renderer->render(commands, target, world, view, &jobs);
ILL_LOG_INFO("Game", "{} instances at full detail, {} at the coarsest level, {} cross-fading",
             renderer->stats().lodInstances[0], renderer->stats().lodInstances[illusion::kMaxSubmeshLods],
             renderer->stats().lodFades);
```

- The level is chosen from the camera's distance and the instance's scale, once per frame, and the same
  level is drawn into the shadow maps, so shadows match the surfaces that cast them.
- Instances of one Mesh at different levels form separate batches; the GPU culls and draws each with one
  indirect draw, as before.
- When an instance's level changes, it cross-fades to the new one over `lodFadeSeconds`: both levels are
  drawn, dithered per pixel with complementary patterns, so every pixel shows one of them and nothing pops.
  The fade covers the depth prepass, the shading, Entity IDs and the shadow maps; going back to the level it
  is leaving reverses the fade. An instance that comes into view starts at its level without a fade.
- The renderer keeps each Entity's level and fade between frames, so give `deltaSeconds` the real frame
  time. `RenderStats::lodFades` counts the instances fading (`lodInstances` counts them at both levels).
- `setDebugView(RenderDebugView::LevelOfDetail)` colours every surface by the level it draws: green for
  full detail, then yellow, orange and red.
- `MeshRenderer::lodBias` (and `RenderMesh::lodBias` for code) multiplies the allowance for one renderer: 2
  switches to each coarser level at half the distance, 0.5 at twice the distance, and 0 always draws full
  detail. Give it to objects the player only sees from afar, or to foliage that may thin out sooner.
- Foliage made of cards (leaves, needle sprigs: many small parts that share no vertices) cannot be simplified
  like a closed surface. Its levels keep an evenly spread half of the previous level's cards instead, each
  enlarged about its centre to make up for the leaf area of the others; the error of such a level is how much
  the gaps between cards grow. These enlarged cards are extra vertices of the Mesh.

### Bindless rendering

On GPUs that support it, the renderer draws all opaque Meshes with a handful of calls:

- All Meshes share one vertex pool and one index pool, so switching Meshes needs no new buffers.
- All Materials are records in one table and all Textures sit in one bindless descriptor array, so a
  draw can mix Materials: each instance names its own.
- Batches with the same shader and Pipeline state (alpha mode, single- or double-sided) are drawn by one
  multi-draw indirect call per pass. In the depth prepass, alpha-masked and cross-fading batches evaluate
  their Material's surface, so they are drawn per Material.

```cpp
const illusion::GpuInfo& gpu = device->gpu();
ILL_LOG_INFO("Game", "bindless: {}, multi-draw indirect: {}", gpu.bindless, gpu.multiDrawIndirect);

illusion::SceneRendererDesc desc;
desc.bindless = true; // the default; set false to force the per-material path
auto renderer = illusion::SceneRenderer::create(*device, resources, desc);
// After the first render():
ILL_LOG_INFO("Game", "rendering bindless: {}", renderer->usesBindless());
```

- It needs descriptor indexing and multi-draw indirect (`GpuInfo::bindless`, `GpuInfo::multiDrawIndirect`),
  available on current NVIDIA, AMD and Intel drivers and in Mesa. Elsewhere, or with
  `SceneRendererDesc::bindless = false`, each batch is drawn with its Material's bindings; the image is
  the same.
- Up to `kBindlessTextureCapacity` (16384) Textures can be used.
- Blended Meshes and shadow casters are drawn per batch in both modes.

### Shadows

The first `DirectionalLight` with `castShadows` (on by default) casts soft shadows from every opaque or
alpha-masked Mesh. Blended Materials do not cast shadows.

```cpp
illusion::Transform sun;
sun.rotation = glm::quatLookAt(glm::normalize(illusion::Vec3(-0.4f, -1.0f, -0.6f)), illusion::Vec3(0.0f, 1.0f, 0.0f));
illusion::DirectionalLight light{illusion::Vec3(1.0f, 0.95f, 0.9f), 3.0f};
light.angularDiameter = 0.02f; // a little softer than the real sun
world.create(sun, light);

illusion::ShadowSettings shadows = renderer->shadowSettings();
shadows.maxDistance = 120.0f;
shadows.resolution = 4096;
renderer->setShadowSettings(shadows);
```

- Shadows use up to four cascades that cover the view up to `maxDistance`, each with its own
  `resolution`² shadow map. Nearer cascades are smaller, so nearby shadows are sharper. Cascades are
  fitted so their edges do not shimmer when the camera moves or turns.
- `angularDiameter` is the apparent size of the light in radians (the sun is about 0.0093). Shadows
  are sharp where the caster touches the receiver and grow softer with distance, like real shadows
  (percentage-closer soft shadows). Penumbrae are limited to 5% of a cascade's width.
- A soft edge is sampled with noise. With [temporal anti-aliasing](#hdr-and-post-processing) the noise changes every frame
  and is averaged into a smooth edge; without it, it stands still and a wide edge shows fine dots.
- Objects outside the view still cast shadows into it, up to `casterDistance` towards the light. Casters
  whose shadow falls on nothing in the view are left out (`casterCulling`, on by default), for the sun and for
  point lights; the image does not change. Splitting very large Meshes into parts of a few metres makes both
  this and the camera's culling more effective. See
  [ADR 0075](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0075-shadow-caster-culling-and-caching.md).
- If you see acne (stripes on lit surfaces) raise `depthBias` or `normalBias`; if shadows detach from
  their casters, lower them.
- `stats()` reports `shadowCasters` and `shadowDrawCalls`; `shadowCascades()` returns the cascades of
  the last frame.

#### Still and moving casters

Buildings, rocks and ground cast the same shadow in every frame, so the renderer keeps the sun's shadows of
casters that do not change. Each cascade has a cached map that scrolls with the camera: a frame draws only the
strips that come into it, copies the cascade out of it, and draws the moving casters on top. A caster that has
not changed for a few frames goes into the caches by itself, and one that moves, hides or disappears leaves
them in the same frame.

```cpp
// A wall whose material shader bends its shape only while the level is being built:
illusion::MeshRenderer& wall = world.get<illusion::MeshRenderer>(wallEntity);
wall.shadowMobility = illusion::ShadowMobility::Still;

illusion::ShadowSettings shadows = renderer->shadowSettings();
shadows.caching = true;           // the default
shadows.cachedLightStep = 0.002f; // the default: radians the sun may turn before a cascade follows
renderer->setShadowSettings(shadows);
```

- `MeshRenderer::shadowMobility` is `Auto` by default. A renderer whose Material Shader has `worldOffset()`, or is
  alpha-masked and not the standard shader, is then drawn every frame, because its shape may depend on time.
  Set `Still` when it does not, and `Moving` for a caster that stops and starts often.
  Skinned Meshes, terrain and casters that cross-fade between levels of detail are always drawn.
- With `Still`, a shape that the shader changes by itself keeps its old shadow. Set `Moving` while it changes.
- A sun that turns slowly takes the shadows along in steps of `cachedLightStep`, one cascade per frame, and
  exactly once it stops. While it turns faster than four steps per frame, or a zoom changes the field of view,
  every caster is drawn as if `caching` were off.
- Cached casters choose their level of detail by its error in shadow map texels, not by the distance to the
  camera.
- The caches take one more depth map per cascade, a little larger than `resolution`². `caching` needs an even
  `resolution` of at least 64. Point light shadows are not cached.
- `stats()` reports `cachedShadowCasters`, the casters that are kept, and `shadowCacheCasters`, those of
  `shadowCasters` that were drawn into the caches in the last frame; it is 0 while nothing changes.
  See [ADR 0075](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0075-shadow-caster-culling-and-caching.md).

### Point light shadows

A `PointLight` with `castShadows` (off by default) throws shadows in every direction: a campfire shades
the ground behind the trees and the people around it, and the shadows move when the light flickers or the
casters move in the wind.

```cpp
illusion::Transform fire;
fire.position = illusion::Vec3(0.0f, 0.6f, 0.0f);
illusion::PointLight light{illusion::Vec3(1.0f, 0.55f, 0.22f), 40.0f, 14.0f};
light.castShadows = true;
light.sourceRadius = 0.25f;    // a wide flame: soft shadow edges
light.shadowNearPlane = 0.3f;  // the logs right under the flame do not darken the whole camp
world.create(fire, light);

illusion::ShadowSettings shadows = renderer->shadowSettings();
shadows.pointLightCount = 2;   // shadow maps for the two lights nearest the camera
shadows.pointResolution = 1024;
renderer->setShadowSettings(shadows);
```

- Each shadowed light renders a cube shadow map (six faces of `pointResolution`² texels) from the
  opaque and alpha-masked Meshes within its `range`. Up to `ShadowSettings::pointLightCount` lights (at
  most `kMaxShadowedPointLights`, 4) get one per frame: those whose range reaches into the view, nearest
  to the camera first. The others still light the scene, without shadows.
- `sourceRadius` is the size of the glowing body in metres. As with the sun, shadows are sharp where
  the caster touches the receiver and soften with distance; penumbrae are limited to 1/32 of a cube face.
- Casters closer to the light than `shadowNearPlane` are ignored, so a lantern's own glass or housing
  does not black out its light. If surfaces shadow themselves, raise `shadowBias` (metres) or
  `ShadowSettings::normalBias`.
- The [volumetric fog](#volumetric-fog) reads the same shadow maps, so a shadowed light's glow stops at
  walls and casters cut shafts out of it.
- The map is drawn anew every frame, so its cost is the triangles near the light. Every caster is drawn only
  into the faces that its box touches, and Meshes of 512 triangles or more only with the parts that a face and
  the view need. Skinned Meshes are drawn whole. So are Meshes whose Material Shader moves vertices, unless it
  says how far with [`[MaxWorldOffset]`](material-shaders.md#worldoffsetinput).
- A caster draws a coarser level of detail than the camera's where the error stays within
  `ShadowSettings::pointLodTexels` (0.5) texels of the light's map; 0 always draws the camera's level.
- `stats()` reports `shadowedPointLights`, `pointShadowCasters`, `pointShadowDrawCalls` and
  `pointShadowTriangles`. Turning `ShadowSettings::enabled` off disables point light shadows too. See
  [ADR 0051](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0051-point-light-shadows.md) and
  [ADR 0077](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0077-point-light-shadow-geometry.md).

### Local lights

`PointLight` shines in every direction from its position; `SpotLight` shines in a cone along its Transform's
-z axis, at full brightness inside `innerAngle` and fading to dark at `outerAngle` (half-angles in radians).
Both fade to zero at `range`.

```cpp
illusion::Transform lamp;
lamp.position = illusion::Vec3(0.0f, 4.0f, 0.0f);
lamp.rotation = glm::angleAxis(-std::numbers::pi_v<float> / 2.0f, illusion::Vec3(1.0f, 0.0f, 0.0f)); // down
world.create(lamp, illusion::SpotLight{.color = illusion::Vec3(1.0f, 0.8f, 0.6f),
                                       .intensity = 40.0f,
                                       .range = 12.0f,
                                       .innerAngle = 0.3f,  // full brightness inside, radians
                                       .outerAngle = 0.5f}); // dark outside
```

A view takes up to `SceneRenderer::kMaxLocalLights` (1024) point and spot lights inside its frustum; more are
counted in `stats().lightsDropped`. The renderer sorts them into clusters every frame, 32 x 18 tiles across
the screen and 32 depth slices, and a pixel loops only over the lights of its cluster, so a level can have
hundreds of lamps and each costs only where it reaches (ADR 0072). `stats().localLights` counts the lights
drawn and `stats().clusterLightsDropped` the cluster entries that did not fit (normally 0). The debug view
`RenderDebugView::LightComplexity` colours each pixel by the number of lights it loops over, from blue (none)
to red (32 or more). Spot lights cast no shadow maps; up to 4 point lights do (see above). Both can cast
[contact shadows](#contact-shadows).

### Screen-space reflections

Glossy opaque surfaces reflect what the camera saw: a ray from the surface marches through the depth buffer
and, where it hits, takes the colour of the previous frame there. Where the ray leaves the screen or finds
nothing, the reflection fades to the [reflection probes](reflection-probes.md) around the surface and
beyond them to the environment's (`SkyLight` or atmosphere), so wet ground shows the lamps,
walls and characters around it. `PostProcessSettings::reflections` (`ScreenSpaceReflectionSettings`) sets
them for the renderer:

- `enabled`, `maxRoughness` (surfaces rougher than this, 0.45 by default, reflect only the environment),
  `maxDistance` (metres a ray travels), `steps` (samples along it) and `thickness` (metres behind a surface
  that still count as a hit).
- With temporal anti-aliasing, rough surfaces scatter their rays differently every frame and it averages them
  into a blurred reflection, so turn it on with reflections; without it the scatter stays still.
- `PostEffects::reflectionIntensity` scales them per scene (0 turns them off).
- They show only what is on screen and appear one frame late; debug views turn them off.

### Contact shadows

Shadow maps are too coarse for the smallest shadows: a cup on a table, a foot on the floor, the gap under a
door. A light with `contactShadows` marches a short ray from every shaded pixel towards it through the depth
buffer and darkens the pixel where the ray passes just behind a surface. `DirectionalLight::contactShadows` is
on by default and applies to the shadowed sun (the first with `castShadows`), on top of its shadow map, as does
`SkyAtmosphere::contactShadows` for the sun and moon of a [day and night sky](#day-and-night);
`PointLight` and `SpotLight` have it off, and with it on they get small shadows even without a shadow map.

```cpp
illusion::Transform bulb;
bulb.position = illusion::Vec3(0.0f, 1.2f, 0.0f);
illusion::PointLight light{illusion::Vec3(1.0f, 0.85f, 0.7f), 8.0f, 6.0f};
light.contactShadows = true; // the cups on the table shadow it without a shadow map
world.create(bulb, light);

illusion::PostProcessSettings post = renderer->postProcessSettings();
post.contactShadows.length = 0.2f; // metres a ray travels towards the light
post.contactShadows.steps = 16;
renderer->setPostProcessSettings(post);
```

- `PostProcessSettings::contactShadows` (`ContactShadowSettings`): `enabled`, `length` (0.3 m), `steps` (8 to
  32, 12 by default), `thickness` (metres behind a surface of the depth buffer that still block the ray) and
  `maxDistance` (30 m by default: point and spot lights farther from the camera skip the march, and so do surfaces
  farther away for the sun or moon, whose contact shadows fade out before it, except in an
  orthographic view, which has no limit for them). Probe captures and bakes have none.
- They are screen-space: only what is on screen casts them, and blended surfaces neither cast nor receive them.
  The ray starts a little off the surface, scaled with the size of a pixel, so flat and curved surfaces do
  not shadow themselves.
- The project's `RenderSettings::contactShadows` turns them off for players (`settings:/render.json`).
- They cost at most 0.2 ms at 1080p on the reference GPU (ADR 0073).

### Image-based lighting

A `SkyLight` lights the scene with an environment: an equirectangular image of everything around it,
usually an HDR photo. Free, high-quality HDRIs (CC0) are available from
[Poly Haven](https://polyhaven.com/hdris); download them as `.hdr` files.

```cpp
// From a file: a RenderAssetResolver loads and bakes it.
illusion::Transform orientation;
orientation.rotation = glm::angleAxis(glm::radians(90.0f), illusion::Vec3(0.0f, 1.0f, 0.0f));
world.create(orientation, illusion::SkyLight{.environment = illusion::AssetRef("game:/skies/meadow_2k.hdr")});

// The built-in procedural sky, shaped by a ProceduralSky on the same Entity.
world.create(illusion::Transform{}, illusion::SkyLight{.environment = illusion::AssetRef("builtin:/sky/procedural")},
             illusion::ProceduralSky{.resolution = 1024});

// Baked by code: add the RenderSky yourself.
const illusion::EnvironmentHandle environment = resources.createEnvironment(illusion::makeSkyImage(1024));
world.create(illusion::Transform{}, illusion::SkyLight{}, illusion::RenderSky{environment});
```

- `createEnvironment()` bakes the image on the GPU once: a background cube map, a specular cube map
  prefiltered for increasing roughness, and the diffuse irradiance as spherical harmonics (on the
  CPU). Bake environments at load time: a 2K HDRI takes under 100 ms on a desktop machine.
  `EnvironmentDesc` sets the resolutions and sample count.
- A `RenderAssetResolver` gives a `SkyLight` with an `environment` asset its `RenderSky`; the file
  is baked when it has loaded. `builtin:/sky/procedural` bakes `makeSkyImage()` with the Entity's
  `ProceduralSky`, again whenever its fields change.
- **Bake cache.** The `RenderAssetCache` keeps the bakes of image files in the streamer's import cache
  (`AssetType::Environment`, through [`loadCooked()`](assets.md#assets-you-make-yourself)), keyed by the
  image and its import settings sidecar and by the `EnvironmentDesc`. A later run (or another cache with
  the same `EnvironmentDesc`) uploads the stored cube maps instead of loading the image and baking it.
  A bake is read back from the GPU a few frames after it is made and then written; `waitIdle()` finishes
  the readbacks still pending. A changed image bakes again; a reload in `AssetReloadMode::Reimport` bakes
  again although nothing changed. `statistics()` counts `bakes` and `bakeCacheHits`. Procedural skies are
  not cached (they have no file).
- **Compressed bakes.** With `EnvironmentDesc::compress` on (the default), the cache compresses a bake to
  BC6H on the Job System after reading it back and stores that. The session that bakes keeps drawing the
  half-float bake; later sessions upload BC6H at about an eighth of the memory (see
  [texture compression](#texture-compression-and-mip-streaming)). Procedural and atmosphere skies stay
  half-float.
- `requestEnvironmentReadback()` and `readEnvironment()` copy an environment's cube maps back to the CPU
  as a `BakedEnvironment` without waiting (pass `block = true` in tools and tests), and
  `createEnvironment(const BakedEnvironment&)` uploads one without baking (a compressed `BakedEnvironment`
  is uploaded as BC6H, or decoded on the CPU like any compressed Texture). An environment created from a
  compressed bake cannot be read back: `requestEnvironmentReadback()` returns 0 for it.

```cpp
// Bake once, read the result back (here waiting for it), and upload it later without baking.
const illusion::EnvironmentHandle sky = resources.createEnvironment(image);
illusion::BakedEnvironment baked;
if (resources.readEnvironment(resources.requestEnvironmentReadback(sky), baked, true) ==
    illusion::ReadbackStatus::Ready)
{
    const illusion::EnvironmentHandle copy = resources.createEnvironment(baked, "Meadow");
}
```

- The renderer uses the first `SkyLight` whose environment is ready. Its Transform rotates the
  environment; `intensity` scales it, and `background = false` keeps the clear colour behind the scene.
- Without a `SkyLight`, `SceneRendererDesc::ambient` adds uniform ambient light instead.
- Metals reflect their surroundings, so they look right only with an environment.
- A `SkyAtmosphere` lights the scene from its own sky by default. Set its `lighting` to `SkyLight` to take the
  image-based light from the scene's `SkyLight` instead, for example a Poly Haven HDRI, while the atmosphere
  keeps the sun and moon; with `background` set on the `SkyLight`, the HDRI also replaces the atmosphere's
  sky behind the scene.
- The shading is energy-conserving: in a uniform white environment, every white Material looks like the
  background, whatever its roughness or metalness (the "white furnace" test in the GPU tests).

### Day and night

A `SkyAtmosphere` Component draws a sky for any time of day and lights the scene with it. Change
`timeOfDay` (hours, 0 to 24) every frame and the sun crosses the sky; nothing is baked. It replaces any
SkyLight.

- **Sky.** Air (Rayleigh) and haze (Mie) scatter the sunlight along an air mass that grows towards the
  horizon, with ozone keeping the twilight blue: a deep blue noon, a bright horizon, an orange sunset. More
  `turbidity` gives a hazier, whiter sky. The sun is a bright disc that blooms.
- **Night.** The moon stands `moonOffset` hours behind the point opposite the sun (0: full moon, 12: new
  moon) and shows its phase; stars twinkle and a faint Milky Way crosses the sky, both fading in after
  sunset (`starIntensity`).
- **Light.** The sun, coloured by the air, is the scene's first directional light and casts the shadows
  (`castShadows`); after sunset the light fades out and the bluish moonlight fades in, so it never jumps.
  `sunIntensity` and `moonIntensity` are illuminances like `DirectionalLight::intensity`.
- **Image-based lighting.** Each renderer redraws a small cube map of the sky
  (`lightingResolution`, 64 by default) and its reflections only when the sky changed, and projects the sky
  onto spherical harmonics on the CPU for diffuse light. `stats().atmosphereUpdates` reports the redraws.
- `sunAzimuth` turns the sun's path (by default it rises at +x and sets at -x) and `sunTilt` sets how high
  the noon sun stands; `pathDirection()`, `sunDirection()` and `moonDirection()` give the directions.

```cpp
const illusion::Entity sky = world.create(illusion::SkyAtmosphere{.timeOfDay = 17.5f, .turbidity = 3.0f});

// in a game module: a full day in four minutes
world.get<illusion::SkyAtmosphere>(sky).timeOfDay = std::fmod(hours + deltaSeconds / 10.0f, 24.0f);

const illusion::SkyAtmosphereState state = illusion::evaluateSkyAtmosphere(world.get<illusion::SkyAtmosphere>(sky));
const bool lampsOn = state.starVisibility > 0.3f;
```

`evaluateSkyAtmosphere()` (`illusion/render/SkyAtmosphere.hpp`) returns what the renderer uses: the light,
how visible the stars are and the moon's lit fraction. `atmosphereRadiance()` and `atmosphereIrradiance()`
(`illusion/assets/Atmosphere.hpp`) evaluate the sky model itself on the CPU (ADR 0049).

The clock can run by itself. A `DayNightCycle` on the same Entity as the `SkyAtmosphere` advances `timeOfDay`
(`dayLength` seconds of game time for 24 hours; `speed` scales it, and a game sets it to run time faster) in
the `GameSession`'s [Lights step](runtime.md), so game code no longer writes the clock. Its `DayNightState`
(added by the first update, never saved) holds what changed with it: `night` (true once the sun's height
falls below `nightFalls` and until it rises above `dayBreaks`, so dusk does not flicker), `sunHeight` (the sine
of the sun's elevation), `dusk` (0 by day, 1 at night, a smooth curve between `duskStart` and `duskEnd`),
`changes` (how many times it turned from day to night or back) and `days` (the midnights passed). A module
reads the state each update to start the fireflies at night; lights that follow the day and night need no code
(see [Animated lights](#animated-lights)).

### Animated lights

A `LightAnimator` (`illusion/render/LightAnimation.hpp`) on an Entity with a `PointLight` and a `Transform`
changes the light's intensity and position every update, for fires, neon and torches. The `GameSession`
runs it in its [Lights step](runtime.md); without a session call `updateLightAnimators()` yourself. It is
deterministic: the same steps give the same lights, and it does not allocate once the Entity has its
`LightAnimatorState`.

- **Brightness.** The intensity written to the `PointLight` is `intensity` times the brightness, which is
  `level` plus `depth` times the wave of the `pattern`: `Steady` (no wave), `Flicker` (three sine waves of
  different speeds added, swinging up to 1.8 times `depth`: a fire), `Pulse` (one sine wave: neon humming) or
  `Noise` (smooth random values of `seed`: a failing lamp). `frequency` is the speed of the main wave in Hz and
  `phase` starts it elsewhere, so a row of lamps does not hum in step. The brightness never drops below zero.
  The `PointLight`'s own intensity is replaced: author the lamp's value in the `LightAnimator`.
- **Position.** `wobble` (metres) sways the light about the place it has: x and z with two waves each, y
  rising with the brightness (metres per unit above `level`); `wobbleSpeed` scales the sway. The light
  sways about where it was first seen and follows if game code moves it. Below a parent the `LocalTransform`
  sways, so the light follows its parent. Do not save a swaying light: a saved game would keep the
  displacement as the new place.
- **Day and night.** With `followDayNight` the intensity mixes towards `nightIntensity` by the `dusk` of the
  [`DayNightState`](#day-and-night): lanterns that brighten as the sun sets.

```cpp
illusion::LightAnimator fire;
fire.intensity = 40.0f;
fire.wobble = illusion::Vec3(0.05f, 0.06f, 0.05f);
world.create(illusion::Transform{}, illusion::PointLight{}, fire);

illusion::LightAnimator lantern;
lantern.pattern = illusion::LightPattern::Steady;
lantern.intensity = 1.5f;
lantern.level = 1.0f;
lantern.followDayNight = true;
lantern.nightIntensity = 7.0f;
world.create(illusion::Transform{}, illusion::PointLight{}, lantern);

illusion::DayNightCycle cycle;
cycle.dayLength = 360.0f; // a day in six minutes
const illusion::Entity sky = world.create(illusion::SkyAtmosphere{}, cycle);

// in a game module: the night's effects
const illusion::DayNightState& state = world.get<illusion::DayNightState>(sky);
if (state.night != nightShown)
{
    nightShown = state.night; // start or stop the fireflies and crickets
}
```

The [tech demo](editor/techdemo.md) drives its campfire, neon and lanterns this way; its module only starts
the fireflies and crickets and runs the clock faster while a key is held.

In the editor, the Inspector card of a `DayNightCycle` has a **Time of day** slider that sets the `timeOfDay` of the
Entity's `SkyAtmosphere` (one undo step per drag, the sun moves at once) and, while a session runs, shows whether it
is day or night. The Scene view's light overlay draws a box around a light whose `LightAnimator` has a `wobble`,
the space it sways in. The sliders and fields change in a running game too: `component.set_field` on
`illusion.SkyAtmosphere` with `timeOfDay`, or on `illusion.DayNightCycle` with `speed`, moves the sun or fast-forwards
the clock for an agent that tests the night.

### Exposure and colour grading

A `PostEffects` Component (one per scene) sets how the camera turns light into the image. Without it the
renderer uses `Camera::exposure` and ACES with no grading.

- **Automatic exposure** meters the image every frame (a centre-weighted average of log luminance) and moves
  the exposure towards the one that puts it at middle grey, in stops and at `adaptationSpeed` per second,
  like an eye getting used to the dark. `minExposure` and `maxExposure` (stops) limit it, so night stays
  night; `exposureCompensation` shifts it. `RenderView::deltaSeconds` is the time it adapts by; film grain,
  twinkling stars and level-of-detail fades move with it too, and 0 draws the same instant again unchanged
  (the editor's Game view passes the game's time, so a paused game looks the same however often it is drawn).
- **Tonemapper**: `AgX` keeps the hue of bright saturated light (neon, fire, sunsets) and fades it to white;
  `Aces` gives punchier contrast but pushes bright colours towards yellow.
- **Grading**: `temperature` and `tint` (white balance), `contrast` around middle grey and `saturation`;
  after the tonemapper, `lift` raises the blacks, `gamma` bends the mid-tones and `gain` scales the whites,
  per channel (0, 1 and 1 change nothing).
- **Ambient occlusion and reflections**: `ambientOcclusionIntensity` deepens (above 1) or softens (below 1)
  the ambient occlusion of the scene, `reflectionIntensity` scales its
  [screen-space reflections](#screen-space-reflections).
- **Lens**: `vignette`, animated film `grain` and `chromaticAberration` (pixels of colour fringe at the
  corners); lens dirt and flares are described in [Lens effects](#lens-effects).

```cpp
world.create(illusion::PostEffects{.autoExposure = true,
                                   .minExposure = -1.0f, // a sunny day is not darkened below half
                                   .maxExposure = 2.5f,  // a night is lifted by at most 2.5 stops
                                   .tonemapper = illusion::Tonemapper::AgX,
                                   .contrast = 1.1f,
                                   .vignette = 0.25f,
                                   .grain = 0.15f});
view.deltaSeconds = frameSeconds; // adaptation follows real time
```

Diagnostic views (`setDebugView()`) skip all of it.

### Volumetric fog

A `VolumetricFog` Component (one per scene) fills the air with fog that scatters light. Where the sun or the
moon shines through it the fog glows, and where trees or walls shade it, it stays dark, so light shafts appear;
point lights glow in it too, so a campfire or a neon sign lights the air around it.

- **Medium**: `density` is the extinction per metre at `baseHeight`; above it the fog thins by
  `heightFalloff` per metre (0 fills the air evenly). `albedo` is the colour of the light it scatters.
- **Lighting**: `anisotropy` (Henyey-Greenstein g) makes the fog glow towards the lights (positive) or away
  from them (negative). `lightIntensity` scales the sun, moon and point lights in the fog, `ambientIntensity`
  the sky light.
- **Shape**: the fog reaches `maxDistance` metres from the camera. `noiseAmount` and `noiseSize` break it
  into patches that the `Wind` carries (`windFactor`).

```cpp
world.create(illusion::VolumetricFog{.density = 0.03f,      // half the light is gone after 23 m
                                     .heightFalloff = 0.15f, // and the fog thins with height
                                     .baseHeight = 0.0f,
                                     .anisotropy = 0.6f, // glows towards the sun and the lamps
                                     .maxDistance = 90.0f,
                                     .noiseAmount = 0.6f, // patchy wisps, carried by the Wind
                                     .noiseSize = 10.0f});
```

The renderer fills a froxel grid (cells of about 8x8 pixels, 64 slices spaced exponentially in depth) with
the fog and its light, reads the shadowed directional light's shadow cascades for the shafts, blends each frame
with the previous one so the shafts resolve smoothly, and integrates it front to back. The fog covers opaque
surfaces, the sky, blended surfaces and particles. Because of the blending a sudden change (a light switched
off) fades out over a few frames; call `SceneRenderer::resetTemporalHistory()` on a camera cut.
`RenderStats::fogFroxels` counts the froxels of the frame. Point lights with
[shadows](#point-light-shadows) cast them into the fog too; diagnostic views show the scene without fog. See
[ADR 0050](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0050-volumetric-fog.md).

### HDR and post-processing

The renderer shades into an internal HDR image and finishes each frame with post-processing:

1. A depth prepass for opaque and alpha-masked Meshes, which also removes overdraw from shading and writes
   the receiver mask of [decals](decals.md).
2. **Ambient occlusion** (GTAO) from the depth buffer darkens indirect light in creases and contacts; its bent
   normals occlude reflections that point into them ([specular occlusion](irradiance-volumes.md#specular-occlusion-and-normalised-reflections)).
3. The **decal pass** projects each visible `Decal` into the decal buffer; the shading below reads it.
4. Volumetric fog, opaque shading, the sky, the **decal emission pass** (glowing decals, added to the HDR
   colour before the fog covers it), blended Meshes, then [particles](particles.md#drawing).
5. **Temporal anti-aliasing** (optional) smooths edges and the noise of soft shadows by jittering the
   camera by a fraction of a pixel every frame and accumulating frames.
6. Automatic exposure meters the image (with a [PostEffects](#exposure-and-colour-grading)).
7. **Depth of field** (with a [DepthOfField](#depth-of-field)) blurs what is out of focus.
8. **Motion blur** (with a [MotionBlur](#motion-blur)) blurs what moves while the shutter is open.
9. **Bloom** spreads light from bright pixels.
10. Exposure (`Camera::exposure`), ACES tonemapping and, for UNORM targets, sRGB encoding into the
   target passed to `render()`.

```cpp
illusion::PostProcessSettings post = renderer->postProcessSettings();
post.ambientOcclusion.radius = 1.0f;
post.bloom.intensity = 0.06f;
post.temporalAntiAliasing.enabled = true;
renderer->setPostProcessSettings(post);

// After a camera cut, start the TAA history again so the old view does not smear into the new one.
renderer->resetTemporalHistory();
```

- `SceneRendererDesc::clearColor` is radiance: it goes through exposure and tonemapping like
  everything else.
- Bloom preserves energy: it replaces `bloom.intensity` of the image with its blurred copy instead of
  adding light.
- TAA follows moving objects with per-pixel motion vectors from the depth prepass. Each renderer keeps
  its own previous transforms, checked against Entity generation. Rendering does not modify the World.
  Use one renderer per view and call `resetTemporalHistory()` after teleporting objects or replacing
  a World. TAA is off by default.
- With `SceneRendererDesc::decals` (default true) the renderer draws [decals](decals.md). `stats().decals`
  counts the decals drawn, `stats().decalDrawCalls` the instanced draws of the two decal passes (one per run
  of decals with one material and sort order) and `stats().decalsDropped` the visible decals beyond
  `SceneRenderer::kMaxVisibleDecals` (4096). `RenderGpuTimings::decals` measures both passes together.
- `motionVectors()` returns the motion-vector texture for debug views.
- `stats().drawCalls` counts every draw: with occlusion culling, an opaque batch has one indirect draw
  per culling phase in both the depth prepass and shading.

### Depth of field

A `DepthOfField` Component (one per scene) blurs what lies in front of and behind the camera's focus, as a
real lens does. The blur is physical: the circle of confusion of a thin lens from the `Camera`'s
`focusDistance` (metres), `fStop` (the f-number: lower blurs more) and `sensorHeight` (24 mm for full frame),
whose focal length follows from `fovY` and the sensor. The same lens gives the same image at any resolution,
and a cinematographer's numbers (a 50 mm at f/1.8 on full frame) mean what they say. The f-number does not
change the exposure. Without an active `DepthOfField` nothing blurs; orthographic cameras never blur.

```cpp
illusion::Camera camera;
camera.fovY = 0.28f;         // an 85 mm lens on a full-frame sensor (sensorHeight 0.024 m)
camera.fStop = 1.8f;         // a wide aperture: a shallow depth of field
camera.focusDistance = 3.0f; // metres along the view axis
world.create(cameraTransform, camera);

illusion::DepthOfField dof;
dof.maxBlur = 0.02f;   // the largest blur radius: 2 % of the image height
dof.bladeCount = 6;    // hexagonal bokeh; 0 is round
dof.bokehAspect = 0.6f; // narrower than tall: anamorphic ovals
world.create(dof);

// Or keep what is at the centre of the image in focus, like a camera's autofocus:
dof.focusMode = illusion::FocusMode::ScreenPoint;
dof.focusPoint = illusion::Vec2(0.5f, 0.5f);
dof.focusSpeed = 4.0f; // per second
```

- **Focus**: `Manual` takes `Camera::focusDistance`. `ScreenPoint` meters the depth at `focusPoint` (0, 0 top
  left; 1, 1 bottom right) on the GPU, as the median of a small window, and follows it at `focusSpeed` per
  second in dioptres, the way a focus ring turns; `RenderView::cameraCut` (or `resetTemporalHistory()`) makes
  it snap.
- **Blur**: `maxBlur` limits the blur radius as a fraction of the image height (0.015 is 16 pixels at 1080p),
  `nearScale` and `farScale` scale the blur in front of and behind the focus (0 turns a side off).
- **Bokeh**: `bladeCount` aperture blades shape out-of-focus highlights (0 round, 3 to 9 a polygon) turned by
  `bladeRotation`; `bokehAspect` below 1 gives the ovals of anamorphic lenses.

The renderer runs it after TAA and the exposure metering and before bloom, so a blurred highlight blooms as
its bokeh and focus never changes the exposure. It computes the circle of confusion of every pixel, gathers a
near and a far field at half resolution over rings of samples placed on the aperture's shape (16x16 pixel
tiles of the largest blur let a blurred foreground spread over sharp pixels next to it), filters them with a
3x3 median and composites them at full resolution. Pixels that are sharp and that no near blur covers are
copied unchanged. `thinLensOf()`, `circleOfConfusion()` and `focusRange()` (the sharp distances, up to
infinity beyond the hyperfocal distance) give the same lens math on the CPU.

`PostProcessSettings::quality` sets the samples (`postQualityOf()`: 25, 49, 81 or 121 per half-resolution
pixel from `Low` to `Ultra`; `Low` skips the median), not the resolution, so the size and shape of the blur
are the same at every level; `PostProcessSettings::depthOfField = false` turns it off. Games set both through
`RenderSettings::quality` and `RenderSettings::depthOfField` ([project settings](runtime.md#project-settings)).
`stats().cinematicPasses` counts its dispatches, `RenderGpuTimings::depthOfField` measures them, and
`setDebugView(RenderDebugView::CircleOfConfusion)` shows the blur: blue in front of the focus, orange behind
it, black where sharp. Blended surfaces and particles write no depth, so they take the focus of what is behind
them. See [ADR 0067](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0067-cinematic-post-effects.md).

Game code pulls focus with `CameraService::setFocusDistance()`, `setFocusTarget()` (an Entity kept in focus, with
an offset) and `setAperture()` on a virtual camera ([Cameras](cameras.md#lens-and-focus)); the `DepthOfField`
singleton is plain data that a module writes like any Component. In the editor, the Scene view draws the focus
plane and the sharp range of the selected `Camera` or `VirtualCamera` inside its frustum (the **Cameras**
visualiser: the focus plane in magenta, the nearest and farthest sharp distance, at half a pixel of blur on a
1080p image, in a dimmer tone, capped at 200 m), the **Shading** menu has **Circle of confusion**
(`viewport.set_mode` with `circleOfConfusion`: blue in front of the focus, orange behind, black where sharp) and
the command `camera.focus` sets the focus distance from a distance, a point or an Entity, undoably. The Scene
views draw the depth of field with the quality and the switch of the [Rendering panel](editor/viewport.md#rendering-panel);
the Game view of a running game follows the game's own `RenderSettings`.

### Motion blur

A `MotionBlur` Component (one per scene) smears every pixel along its motion during the time the camera's
shutter is open. `Camera::shutterAngle` sets that time as in film: 180 degrees (pi radians, the default) opens
the shutter for half of each frame, 360 degrees for all of it, 0 closes it. A pixel's blur is its motion over
one frame times that fraction, so a higher frame rate gives shorter blur, as with a real camera at the same
angle. Moving objects, skinned meshes and the camera's own motion blur; without an active `MotionBlur` nothing
blurs.

```cpp
illusion::Camera camera;
camera.shutterAngle = glm::radians(180.0f); // open half of each frame, the film default
world.create(cameraTransform, camera);

illusion::MotionBlur blur;
blur.intensity = 1.0f;  // multiplies the shutter's blur
blur.cameraBlur = 0.3f; // a third of the camera's own motion; moving objects blur fully
blur.maxBlur = 0.04f;   // the longest blur radius: 4 % of the image height
world.create(blur);
```

- `intensity` multiplies the blur of the shutter (0 turns it off).
- `cameraBlur` is the share of the blur that comes from the camera's own motion: 0 blurs only what moves in the
  world (a turning camera leaves the still scene sharp), 1 blurs everything. Games often offer it as a separate
  "camera motion blur" option.
- `maxBlur` limits the blur radius as a fraction of the image height (0.04 is 43 pixels at 1080p), so a fast
  turn does not smear the whole image.

The renderer runs it after the [depth of field](#depth-of-field) and before bloom, so bokeh smears and a
blurred highlight blooms along its streak; exposure is metered before it. It takes each pixel's motion from the
motion vectors and splits off the camera's share by reprojecting the depth with the previous camera, finds the
longest blur of every tile (`motionBlurTileSize()`: the radius rounded up to 8 pixels) and of its 3x3
neighbours, and gathers samples along that direction and the pixel's own with soft depth tests, so a sharp
object in front keeps its edges while a blurred one spills past its silhouette. Tiles where nothing moves by
half a pixel are copied unchanged, so a still scene looks exactly as without motion blur. The first frame and
a frame with `RenderView::cameraCut` (or after `resetTemporalHistory()`) do not blur, since the previous camera
is unknown; the player and the editor's Game view set `cameraCut` when a [camera brain](cameras.md#the-camera-brain)
cuts (`CameraBrainState::cuts`). TAA's history never holds blurred pixels.

`PostProcessSettings::quality` sets the samples per pixel along the motion (`postQualityOf()`: 6, 8, 12 or 16
from `Low` to `Ultra`); `PostProcessSettings::motionBlur = false` turns it off, and games switch it with
`RenderSettings::motionBlur` ([project settings](runtime.md#project-settings)), an accessibility option. The
editor's Scene views blur motion only when **Motion blur** is on in the [Rendering panel](editor/viewport.md#rendering-panel)
(off by default: a flying Scene view camera would smear), and the Game view of a running game follows the game's
`RenderSettings`. `stats().cinematicPasses` counts its five dispatches and
`RenderGpuTimings::motionBlur` measures them. Blended surfaces and particles write no motion, so they take the
motion of what is behind them; a camera that game code teleports without a brain blurs by `maxBlur` for one
frame unless the host sets `cameraCut`. A cut through a [camera brain](cameras.md#the-camera-brain) never blurs.

### Lens effects

Bright light scatters inside a real lens: it lights the dust on the front glass and reflects between the lens
elements into ghost images and a halo. `PostEffects` draws both from the [bloom](#hdr-and-post-processing)
chain, so they need bloom on.

```cpp
illusion::PostEffects effects;
effects.lensDirt = illusion::AssetRef("game:/textures/lens_dirt.png");
effects.lensDirtIntensity = 0.5f;   // how brightly bloom and flares light the dirt
effects.flareIntensity = 0.8f;      // 0: no flares
effects.flareThreshold = 1.5f;      // only light brighter than this (after exposure) flares
effects.flareGhosts = 5;            // ghost images mirrored through the centre
effects.flareGhostSpacing = 0.3f;   // step between ghosts towards the centre
effects.flareHalo = 0.6f;           // ring radius: 60 % of the half diagonal
effects.flareChromaticShift = 0.01f; // red and blue 1 % of the width apart
world.create(effects);
```

- **Lens dirt**: `lensDirt` is a texture (an image file, loaded like a material texture through the
  `RenderAssetResolver`, which puts it in a `RenderLensDirt` Component) stretched over the image. The tonemap
  adds `(bloom + flares) * dirt * lensDirtIntensity`, so the dirt shows only where light reaches it and plain
  bloom stays energy-preserving without it. A texture that does not load is logged once and draws no dirt.
  Code that makes its own texture adds a `RenderLensDirt` next to a `PostEffects` without `lensDirt`.
- **Flares**: a compute pass at the size of bloom level 2 (an eighth of the image) takes the light above
  `flareThreshold` (after exposure, so the threshold means the same in a dark cave and in the sun) and sums
  `flareGhosts` copies of it mirrored through the image centre, each `flareGhostSpacing` closer to the centre,
  and a halo ring of radius `flareHalo`, with red and blue `flareChromaticShift` apart and faded towards the
  edges. The tonemap adds `flareIntensity` times its smooth upsample. Every light flares; no setup per light.

`lensFlares` in `PostQualitySettings` is off at `Low` (`postQualityOf()`), which skips the flares; lens dirt is
drawn at every quality. With `flareIntensity` and `lensDirtIntensity` at 0 (the defaults, and version 1 scene
files) the image is the same as without them. `stats().cinematicPasses` counts the flare pass; its time is part
of `RenderGpuTimings::post`.

### Quality levels

`RenderQuality` (`Low`, `Medium`, `High`, `Ultra`) sets how many samples the cinematic effects take. A level
changes the samples, never the resolution or the look's size, so a blur has the same radius at every level and
only its smoothness differs. `postQualityOf()` turns a level into `PostQualitySettings`:

| | Low | Medium | High | Ultra |
| --- | --- | --- | --- | --- |
| Depth of field rings (samples per half-resolution pixel) | 2 (25) | 3 (49) | 4 (81) | 5 (121) |
| Depth of field median filter | no | yes | yes | yes |
| Motion blur samples along the motion | 6 | 8 | 12 | 16 |
| Lens flares | no | yes | yes | yes |

```cpp
illusion::PostProcessSettings post = renderer->postProcessSettings();
post.quality = illusion::postQualityOf(illusion::RenderQuality::Medium);
post.motionBlur = false; // an accessibility option
renderer->setPostProcessSettings(post);
```

- **Games** set `quality`, `depthOfField` and `motionBlur` in `settings:/render.json`
  ([project settings](runtime.md#project-settings)); the player and the editor's Game view of a running game apply
  them. A module changes none of them yet.
- **The editor's Scene views** (and the Game view outside a play session) use the **Effects quality**, **Depth of
  field** and **Motion blur** items of the [Rendering panel](editor/viewport.md#rendering-panel), the
  `viewportQuality` preference (`postQuality`, `depthOfField`, `motionBlur`). Only the new effects follow the
  level; shadows, ambient occlusion, bloom and TAA keep their own settings.
- **Cost.** On the development desktop (RTX 4070 SUPER, High) depth of field takes 0.41 ms at 1080p and 1.6 ms at
  4K, motion blur 0.20 ms and 0.81 ms, and the flares and a dirt texture 0.025 ms at 1080p; the GPU benchmarks
  `render/depth-of-field-1080p`, `render/depth-of-field-4k`, `render/motion-blur-1080p`, `render/motion-blur-4k`
  and `render/lens-flares-1080p` keep them in budget. A scene without a `DepthOfField` or `MotionBlur` records no
  pass and creates no texture for them.

### Cameras and view filters

Camera schema v2 adds `projection`, `orthoHeight`, `farPlane` and `priority`; v3 adds the lens
(`focusDistance`, `fStop`, `sensorHeight`) of the [depth of field](#depth-of-field) and v4 the `shutterAngle` of
the [motion blur](#motion-blur). Old scenes retain perspective defaults, the default lens and shutter. Perspective uses `fovY` and an infinite far plane; orthographic uses a positive
`orthoHeight` and `farPlane > nearPlane`. `findMainCamera(world)` returns the active Camera with a
Transform and the highest priority (lowest Entity index breaks ties), or a null Entity.

```cpp
illusion::Camera camera;
camera.projection = illusion::CameraProjection::Orthographic;
camera.orthoHeight = 12.0f;
camera.farPlane = 200.0f;
camera.priority = 10;
auto view = illusion::RenderView::fromCamera(illusion::Transform{}, camera, 16.0f / 9.0f);
view.layerMask = 1u << 2;
```

`RenderMesh::kVisible`, its `layers & view.layerMask`, and `view.hiddenEntities` filter every pass.
The hidden bitset is borrowed until `render()` returns: bit `index % 64` in word `index / 64` hides an
Entity; missing words mean visible. Refresh it when Entity indices are reused. `kCastShadows` controls
shadow casting independently. Cascades support both projections and stop at the orthographic far plane.

### Entity IDs, readback and overlays

Set `SceneRendererDesc::entityIds = true` to allocate an RG32_UINT attachment containing Entity index
and generation. Background has both words `~0u`. Masked pixels obey alpha cutoff; blended pixels with
nonzero alpha select the nearest surface without changing the scene's opaque depth.

`viewTargets()` exposes borrowed `depth`, `ids`, `hdr`, `motion`, `renderSize`, `outputSize`,
`viewProjection` (jittered) and `unjitteredViewProjection`. They last until resize or renderer destruction.
Record overlays after `render()`, sample depth as an SRV and map output pixels to render pixels.

Header: `<illusion/render/ReadbackRing.hpp>`. Create the ring once and submit rendering before requesting
a copy. Poll on later frames; `Pending` leaves the destination unchanged. A full ring rejects requests.
Readbacks validate regions and destination sizes; a short destination does not consume its ticket.

```cpp
auto readback = illusion::ReadbackRing::create(*device, 3);
const auto ticket = readback->request(renderer->viewTargets().ids,
                                     illusion::UVec2(20, 30), illusion::UVec2(1));
if (ticket)
{
    illusion::UVec2 id;
    const auto result = readback->read(*ticket, std::as_writable_bytes(std::span(&id, 1)), true);
    // true waits for this copy only; interactive tools poll with false on later frames.
    if (result == illusion::ReadbackStatus::Ready)
    {
        // Validate index and generation against the current World before using the Entity.
    }
}
```

Each ticket occupies a slot until successfully read. Slots reuse staging storage for matching dimensions
and format. Both polling and blocking modes use event queries and never call `waitForIdle()`.

### Debug drawing and diagnostics

`DebugDraw` (`<illusion/render/DebugDraw.hpp>`) reserves line storage at construction. `line`, `box` and
`sphere` return false without appending on invalid input or insufficient space. Call `clear()` each frame.
Recording does not allocate; the `render/debugdraw-record` Benchmark budgets 20 ns per line for 100k lines.

```cpp
illusion::DebugDraw draw(16384);
draw.line(illusion::Vec3(0), illusion::Vec3(1, 0, 0), illusion::Vec4(1, 0, 0, 1),
          3.0f, illusion::DebugDepth::OnTop);
auto overlay = illusion::DebugDrawRenderer::create(*device, rendererDesc.colorFormat);
// While commands is open, after renderer->render(...):
overlay->render(commands, swapchain->currentBackBuffer(), renderer->viewTargets(), draw);
```

Create the overlay renderer once. Widths are output pixels, implemented with quads rather than wide-line
GPU support. `DebugDepth::Tested` samples reversed-Z scene depth; `OnTop` remains visible through geometry.
Separate render/output sizes keep occlusion correct when output resolution differs.

`setDebugView()` selects Lit, Unlit, Albedo, Normals, Roughness, Metallic, AmbientOcclusion,
ShadowCascades, MotionVectors, LevelOfDetail or CircleOfConfusion. Diagnostic modes bypass temporal accumulation, bloom, exposure and ACES,
while preserving output colour encoding. `setWireframeOverlay(true)` overlays opaque triangle edges and
returns false on GPUs without non-solid fill. `setClearColor()` changes background radiance.

Opt in with `SceneRendererDesc::gpuTimers`. `gpuTimings()` polls completed pass durations in milliseconds:
`available` reports timestamp support and `valid` reports a completed measurement. A busy query ring skips
measurement instead of waiting. `stats().lightsDropped` counts active lights exceeding the 4 directional
and 1024 local light limits. GPU regressions compare DebugDraw, orthographic shadows and normals against
`tests/data/render/` PNGs; `ILLUSION_UPDATE_GOLDENS=1` updates them, and `render-captures/` retains captures
in the test working directory for review.

### The glTF viewer

`illusion_gltf_viewer` shows a model with an orbit camera (left mouse drag or right stick to orbit,
mouse wheel or triggers to zoom). Without a model it shows a grid of spheres with increasing metallic
(left to right) and decreasing roughness (top to bottom). `--environment` lights the scene with an
HDR file instead of the built-in procedural sky, and `--taa` turns on temporal anti-aliasing.
`--screenshot` saves the final view as a 1280x720 PNG.

```bash
./build/linux-clang/samples/Debug/illusion_gltf_viewer path/to/model.glb
./build/linux-clang/samples/Debug/illusion_gltf_viewer path/to/model.glb --environment meadow_2k.hdr
./build/linux-clang/samples/Debug/illusion_gltf_viewer --frames 60 --screenshot scene.png
```

## UI pass

Headers: `<illusion/ui/UiDrawList.hpp>`, `<illusion/render/UiRenderer.hpp>`

`UiDrawList` records rectangles, images, nine-slice panels and text in canvas units as batched quads.
`UiRenderer::render()` draws the list over a colour target after `SceneRenderer::render()`, in one pipeline
for colour images and signed distance field text ([fonts](assets.md#fonts)). Recording does not allocate; a
primitive that does not fit is dropped and counted (`droppedPrimitives()`).

```cpp
auto ui = illusion::UiRenderer::create(device, resources);
const illusion::UiTextureId atlas = ui->addFont(font);

illusion::UiDrawList list;
// each frame, after the scene:
sceneRenderer->render(commands, target, world, view);
list.begin(illusion::canvasMetrics({}, targetSize));
list.rect({{24.0f, 24.0f}, {344.0f, 88.0f}}, {0.0f, 0.0f, 0.0f, 0.6f});
illusion::UiTextStyle style;
style.size = 32.0f;
list.text({&font, atlas}, {40.0f, 36.0f}, "Score 1200", style);
ui->render(commands, target, list.data());
```

- `addFont()` uploads a font's atlas and `addImage()` registers a Texture of the `RenderResources`; both
  return a `UiTextureId` that the list refers to. `remove()` forgets it.
- `pushClip()`, `setTransform()` and `measureText()` clip, transform and measure; `canvasMetrics()` maps
  canvas units to the target's pixels.

This is the low-level API. Games build their UI from Entities with `UiCanvas`, `UiElement`, `UiImage` and
`UiText`, which `UiWorld` lays out and records into a list like this one: see [Game UI](ui.md) and
[Game UI Architecture](../architecture/game-ui.md)
([ADR 0057](https://github.com/oguzhanaknc/illusion/blob/main/docs/adr/0057-game-ui.md)).

## Coordinate conventions

The renderer follows Direct3D-style clip space: **y points up** and depth goes from 0 to 1. NVRHI flips
the Vulkan viewport to achieve this, so projection matrices need no y flip. Texture coordinates have
their origin at the top-left.

World space is right-handed with y up; cameras look along their -z axis, and front faces are
counter-clockwise. Perspective rendering uses **reversed-Z** with an infinite far plane: the near plane
maps to depth 1 and infinity to 0, which keeps depth precision nearly uniform over distance. Build
projection matrices with `perspectiveReversedZ()` (or `RenderView::fromCamera()`), not
`glm::perspective()`.

## Shaders

Shaders are written in [Slang](https://shader-slang.org/) (an HLSL-compatible language) and compiled to
SPIR-V at build time. The compiled bytecode is embedded in the program, so there are no shader files to
ship or load.

```cmake
illusion_add_shaders(my_game
    NAMESPACE my_game::shaders
    HEADER my_game/Shaders.hpp
    SHADERS
        meshVertex shaders/Mesh.slang vertexMain vertex
        meshFragment shaders/Mesh.slang fragmentMain fragment)
```

Each line names a C++ function, the source file, the entry point and the stage. The generated header
declares `std::span<const std::byte> meshVertex() noexcept;` and so on; pass the bytes to
`nvrhi::IDevice::createShader()`. Shader warnings are errors, and the build tracks `#include`d files.

The Slang compiler is downloaded automatically (pinned version). Set `ILLUSION_SLANGC_EXECUTABLE` to use
another `slangc`.

[Material shaders](#material-shaders) can be compiled at build time too, which suits shaders a program always
needs (the engine embeds its built-in ones this way):

```cmake
illusion_add_material_shaders(my_game
    NAMESPACE my_game::shaders
    SHADERS
        glowShader shaders/Glow.shader game:/shaders/glow.shader)
```

Each line names a C++ function, the `.shader` file and the virtual path its diagnostics name. Declare
`std::span<const std::byte> glowShader() noexcept;` in the namespace and pass the bytes to
`deserializeShader()`, then to `RenderResources::createShader()`.

## Diagnostics

`DebugTriangle` draws a coloured triangle without any buffers. The `illusion_hello_triangle` sample uses it
to verify the whole path from shader compilation to presentation:

```bash
./build/linux-clang/samples/Debug/illusion_hello_triangle --frames 300
```
