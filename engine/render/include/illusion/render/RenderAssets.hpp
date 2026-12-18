#pragma once

/// @file
/// Resolving asset references for the renderer: MeshRenderer and SkyLight (SceneComponents.hpp) become
/// RenderMesh and RenderSky (Components.hpp) once their meshes, materials, textures and environments are
/// loaded and on the GPU; the baked data of a ReflectionProbe or an IrradianceVolume becomes a
/// RenderReflectionProbe or a RenderIrradianceVolume once loaded.
///
/// A RenderAssetCache owns the loaded assets and is shared by every World drawn with the same
/// RenderResources; each World gets a RenderAssetResolver. Call both once per frame on the render thread,
/// after AssetStreamer::update() and before SceneRenderer::render():
///
/// @code
/// illusion::RenderAssetCache cache(resources, streamer);
/// illusion::RenderAssetResolver resolver(cache);
/// while (running)
/// {
///     streamer.update();
///     cache.update();
///     resolver.update(world, &jobs);
///     renderer->render(commandList, target, world, view, &jobs);
/// }
/// @endcode
///
/// Renderers whose assets are still loading keep what they drew before (nothing for new ones). A mesh that
/// fails to load draws nothing; a material that fails draws with the default material. See
/// docs/adr/0035-asset-references.md.
///
/// Live reload: AssetStreamer::reload() of a file makes the cache load every asset made from it again. The
/// previous version stays on the GPU until the new one is there (and stays if the reload fails); material
/// files change in place through RenderResources::updateMaterial(), other assets get new handles and every
/// resolver resolves its renderers again. Assets no resolver uses are freed by evictUnused(). See
/// docs/adr/0045-asset-catalog-and-file-watching.md.
///
/// Bake cache: environments of image files are baked once and kept in the streamer's import cache
/// (AssetType::Environment, keyed by the image and its import settings sidecar and by the EnvironmentDesc),
/// so later runs upload the cube maps without baking. A bake is read back from the GPU, compressed to BC6H on
/// the streamer's Job System (EnvironmentDesc::compress) and stored a few frames after it was made;
/// waitIdle() finishes the pending ones. Material files ask for their textures compressed
/// (materialTextureUses()).
///
/// Material shaders: a material file with a `shader` loads it through RenderAssetCacheDesc::shaders and
/// waits for it; the shader's parameters and textures come from the file's "parameters" (checked against the
/// shader's layout, so a name it does not declare fails the material). A shader that did not build draws the
/// material with the error shader (RenderResources::errorShader()); when a `.shader` file changes the cache
/// builds it again on the loader's thread and swaps it in without a frame waiting, and the materials that use
/// it are checked against its new layout. See docs/adr/0063-material-shaders.md.
///
/// Terrain streaming: tiles of a Terrain with a streaming distance are drawn only while their
/// TerrainTileStreaming (written by TerrainStreaming) is resident; their files load nearest first, a few at a
/// time, one tile's textures are made per update, and a tile's GPU resources are freed when it stops being
/// resident. Each streamed Terrain gets a RenderTerrainOverview from its first tile's file. See
/// docs/adr/0074-terrain.md.
///
/// Mip streaming: with RenderAssetCacheDesc::textureBudgetBytes set, the textures of material files keep only
/// the levels the renderers that use them need. Resolvers given views (TextureStreamingView) report how large
/// each material appears; the cache keeps the textures within the budget (RenderResources::setTextureMips()),
/// loads an image again to add levels and drops levels only after a cooldown. See
/// docs/adr/0054-texture-compression.md.

#include <illusion/core/AssetId.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/render/RenderResources.hpp>

#include <memory>
#include <span>
#include <string_view>

namespace illusion
{

class AssetStreamer;
class DecalPool;
class JobSystem;
class ShaderLoader;
class World;
struct Decal;
struct MeshRenderer;
struct ProceduralSky;

/// Creation parameters of a RenderAssetCache.
struct RenderAssetCacheDesc
{
    /// GPU bytes of streamed models uploaded per update(), and separately of textures (new textures and
    /// levels added by mip streaming); at least one model and one texture per update, so that textures
    /// arriving together are spread over several frames.
    u64 uploadBytesPerUpdate = 64ull << 20;
    EnvironmentDesc environment{}; ///< Bake resolution of environments.
    /// GPU bytes the textures of material files may take; 0 keeps every level resident (no streaming).
    u64 textureBudgetBytes = 0;
    /// Updates of lower demand before a streamed texture drops levels.
    u32 textureStreamingCooldown = 120;
    /// Levels up to this many pixels on their longer side are always resident.
    u32 textureStreamingMinSize = 64;
    /// Builds the `.shader` files that material files name (ADR 0063); it must outlive the cache. The editor
    /// gives it one with a compiler, so a changed shader is recompiled on its thread and swapped in with
    /// RenderResources::updateShader(); the player gives it one that reads cooked shaders. Without one,
    /// materials that name a shader fail to load.
    ShaderLoader* shaders = nullptr;
};

/// A view whose renderers ask for texture levels (see RenderAssetResolver::update()).
///
/// For a perspective view, @p pixelsPerUnit is the viewport height / (2 tan(fovY / 2)): the size in pixels of
/// one world unit at distance one. For an orthographic view, place @p position far behind the camera (a
/// distance D much larger than the scene's depth) and pass the pixels per world unit times D.
struct TextureStreamingView
{
    Vec3 position{0.0f};      ///< Camera position in world space.
    f32 pixelsPerUnit = 0.0f; ///< Projected pixels of one world unit at distance one.
};

/// Counters of a RenderAssetCache.
struct RenderAssetCacheStatistics
{
    u32 models = 0;        ///< Models on the GPU.
    u32 meshes = 0;        ///< Mesh assets ready (built-in meshes and meshes of models).
    u32 materials = 0;     ///< Material assets ready.
    u32 shaders = 0;       ///< Material shaders ready (built-in ones named by material files included).
    u32 textures = 0;      ///< Textures of material files on the GPU.
    u32 environments = 0;  ///< Environments baked.
    u32 probes = 0;        ///< Baked probe files (`.probes`) loaded.
    u32 loading = 0;       ///< Assets still loading (first loads, reloads and files waiting to reload).
    u32 failed = 0;        ///< Assets that failed to load (see RenderAssetCache::error()).
    u32 reloads = 0;       ///< Reloads finished since construction (see AssetStreamer::reload()).
    u32 evicted = 0;       ///< Assets freed by RenderAssetCache::evictUnused() since construction.
    u32 bakeCacheHits = 0; ///< Environments created from the bake cache without baking, since construction.
    u32 bakes = 0;         ///< Environments baked from their image files, since construction.
    u32 streamedTextures = 0; ///< Textures of material files with levels left out now.
    u32 textureRaises = 0;    ///< Streamed textures that got levels added, since construction.
    u32 textureDrops = 0;     ///< Streamed textures that dropped levels, since construction.
};

/// The assets loaded for the renderer, shared by the RenderAssetResolvers of several Worlds. Assets are
/// requested by resolvers, loaded through an AssetStreamer and uploaded to RenderResources (streamed models
/// through an UploadQueue with a byte budget per update). It counts how many resolvers use each asset.
/// Use on the render thread.
class RenderAssetCache : NonCopyable
{
public:
    /// @p resources and @p streamer must outlive the cache.
    RenderAssetCache(RenderResources& resources, AssetStreamer& streamer,
                     const RenderAssetCacheDesc& desc = {});
    ~RenderAssetCache();

    /// Starts the reloads asked for by AssetStreamer::reload() since the last call, uploads loaded models
    /// within the byte budget, finishes materials and environments whose files are loaded, changes the
    /// resident levels of streamed textures from the demand resolvers reported since the last call and lets
    /// RenderResources free what was released (RenderResources::collect()). Call once per frame after
    /// AssetStreamer::update(). Does not allocate when nothing changes.
    void update();

    /// Frees the GPU resources of assets no resolver uses (see RenderAssetResolver::releaseUnused()), and of
    /// models and textures only those assets used. Assets still loading are kept. Returns the number of
    /// assets freed; requesting one again loads it again.
    u32 evictUnused();

    /// Updates the streamer and the cache until no asset is loading (for loading screens, tools, tests).
    void waitIdle();

    /// Number of assets still loading.
    [[nodiscard]] u32 loading() const noexcept;

    /// Counters.
    [[nodiscard]] RenderAssetCacheStatistics statistics() const noexcept;

    /// Number of resolvers that use the mesh, material or environment asset @p asset (0 if none or unknown).
    /// A resolver uses an asset from its first request until releaseUnused() finds no renderer with it.
    [[nodiscard]] u32 references(AssetId asset) const noexcept;

    /// Why @p asset failed to load (empty if it did not fail or is unknown).
    [[nodiscard]] std::string_view error(AssetId asset) const noexcept;

    /// @cond INTERNAL
    struct Impl;
    [[nodiscard]] Impl& impl() noexcept { return *m_impl; }
    /// @endcond

private:
    std::unique_ptr<Impl> m_impl;
};

/// Counters of a RenderAssetResolver.
struct RenderAssetResolverStatistics
{
    u32 resolved = 0;   ///< Renderers and sky lights (re)resolved by the last update().
    u32 reresolves = 0; ///< update() calls that resolved everything again after a reload, since construction.
    u32 pending = 0;    ///< Renderers and sky lights waiting for assets after the last update().
    u32 failures = 0;   ///< Renderers and sky lights resolved with an asset that failed, since construction.
};

/// Keeps the RenderMesh, RenderSky, RenderParticles, RenderLensDirt, RenderDecal, RenderReflectionProbe and
/// RenderIrradianceVolume Components of one World in step with its MeshRenderer, SkyLight, ParticleEmitter,
/// PostEffects, Decal, ReflectionProbe and IrradianceVolume Components. Every update()
/// compares each MeshRenderer with the key its RenderMesh was resolved from (in parallel when given a Job
/// System) and resolves only the ones that differ, so a World whose assets are all resolved costs a few
/// nanoseconds per renderer and allocates nothing. Entities with the Inactive tag are skipped. Use on the
/// render thread.
class RenderAssetResolver : NonCopyable
{
public:
    /// Resolves through @p cache, which must outlive the resolver.
    explicit RenderAssetResolver(RenderAssetCache& cache);

    /// Releases the resolver's references in the cache.
    ~RenderAssetResolver();

    /// Adds RenderMesh to new MeshRenderers (RenderSky to new SkyLights with an environment,
    /// RenderLensDirt to new PostEffects with a lens dirt texture, RenderDecal to new Decals,
    /// RenderReflectionProbe to new ReflectionProbes with baked data, its cooked BC6H version on devices
    /// with BC formats, RenderIrradianceVolume to new IrradianceVolumes with baked data), removes the
    /// ones whose source Component is gone, and re-resolves those whose source changed. A Decal whose
    /// material does not use a decal shader counts as a failure and draws nothing. Reports no texture
    /// demand: with a texture budget, the textures of materials not seen fall to their lowest levels.
    void update(World& world, JobSystem* jobs = nullptr);

    /// Calls update(world, jobs), then reports to the cache, per material, the largest projected size in
    /// pixels of the visible renderers that use it (bounds of the submesh, world scale, distance to the
    /// nearest of @p views), for mip streaming. Does not allocate.
    void update(World& world, JobSystem* jobs, std::span<const TextureStreamingView> views);

    /// Calls update() and RenderAssetCache::waitIdle() until nothing in @p world waits for assets.
    void waitIdle(World& world, JobSystem* jobs = nullptr);

    /// Resolves the materials interned by @p decals (DecalPool::setResolvedMaterial()): a material that is
    /// loading or failed, or whose shader is not a decal shader, leaves none. Call it after update(); the
    /// materials stay held until the resolver is destroyed. Allocates only on a material's first call.
    /// Returns the number of materials still loading.
    u32 resolveDecals(DecalPool& decals);

    /// Stops using the assets no MeshRenderer or SkyLight of @p world refers to any more, so that
    /// RenderAssetCache::evictUnused() can free them. Walks every renderer: call it when assets may have
    /// gone (a scene was replaced, a play session ended), not every frame. Returns the number of assets
    /// released.
    u32 releaseUnused(World& world);

    /// Counters.
    [[nodiscard]] const RenderAssetResolverStatistics& statistics() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

/// Key a RenderMesh resolved from @p renderer stores in RenderMesh::sourceKey (never 0).
[[nodiscard]] u64 renderSourceKey(const MeshRenderer& renderer) noexcept;

/// Key a RenderDecal resolved from @p decal stores in RenderDecal::sourceKey (never 0).
[[nodiscard]] u64 renderSourceKey(const Decal& decal) noexcept;

} // namespace illusion
