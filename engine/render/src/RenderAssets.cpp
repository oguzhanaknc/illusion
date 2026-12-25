#include "TextureStreamingPolicy.hpp"

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/Environment.hpp>
#include <illusion/assets/MaterialAsset.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/ShaderLoader.hpp>
#include <illusion/assets/TerrainLayerPack.hpp>
#include <illusion/assets/TextureCompression.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/EventBus.hpp>
#include <illusion/core/Hash.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/DecalPool.hpp>
#include <illusion/render/RenderAssets.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/render/UploadQueue.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainSampling.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace illusion
{
namespace
{

enum class Status : u8
{
    Loading,
    Ready,
    Failed,
};

constexpr std::string_view kProceduralSky = "builtin:/sky/procedural";
constexpr std::string_view kDefaultMaterial = "builtin:/material/default";

// Entries being reloaded keep their status: a Ready entry keeps its GPU data until the new data is on the GPU
// (and keeps it if the reload fails); a Failed one is Loading again until the reload ends.
struct Reload
{
    bool active = false; // a reload is loading
    bool again = false;  // the file changed again while it loaded: reload once more when it ends
};

// A glTF model on the GPU. Only what meshes and materials of the model need is kept after the upload.
struct ModelEntry
{
    Status status = Status::Loading;
    Reload reload;
    std::string file;                          // the glTF file (its id may have no recorded path)
    AssetHandle<ModelData> model;              // until uploaded
    std::shared_ptr<const ModelUpload> upload; // until uploaded
    ModelHandles handles;
    std::vector<std::vector<i32>> submeshMaterials; // material index of every submesh of every mesh
    std::vector<std::pair<std::string, i32>> nodes; // name and mesh index of every node
    std::string error;
};

struct MeshEntry
{
    Status status = Status::Loading;
    u64 model = 0; // ModelEntry key; 0 for built-in meshes
    AssetFragment fragment = AssetFragment::None;
    u32 index = 0;
    std::string node;
    MeshHandle mesh;
    std::vector<MaterialHandle> materials; // the model's material of every submesh
    u32 references = 0;
};

constexpr u32 kNotStreamed = ~0u;

struct TextureEntry
{
    Status status = Status::Loading;
    Reload reload;
    AssetHandle<Image> image; // until uploaded
    TextureHandle handle;
    AssetId asset;
    bool srgb = true;
    TextureCompression compression = TextureCompression::None;
    // Resolvers that drew it on particles or lens dirt (material textures are kept by materials).
    u32 references = 0;
    // Mip streaming (material textures with a texture budget).
    bool material = false;          // requested by a material file
    detail::StreamedTexture levels; // size, levels and bytes of the image on the GPU
    AssetHandle<Image> stream;      // the image to add levels from: loading, or kept one update after a load
    bool streamFresh = false;       // `stream` was loaded to create the texture: keep it for one more update
    bool streamFailed = false;      // loading `stream` failed: no more levels are added until a reload
    u32 streamSlot = kNotStreamed;  // index in RenderAssetCache::Impl::streamed
    u32 streamCooldown = 0;         // detail::StreamedTexture::cooldown between rebuilds of the table
};

struct MaterialEntry
{
    Status status = Status::Loading;
    Reload reload;
    u64 model = 0; // ModelEntry key of a `#material/N` reference
    u32 index = 0;
    bool fromFile = false;           // a .material file (owns its GPU material)
    AssetHandle<MaterialAsset> file; // until created
    bool texturesRequested = false;
    std::array<u64, 5> textures{}; // TextureEntry keys; 0 for none
    u64 shader = 0;                // ShaderEntry key of the file's `shader`; 0 for none
    bool shaderTexturesRequested = false;
    std::vector<u64> shaderTextures; // TextureEntry keys of desc.shaderTextures, in the same order
    MaterialDesc desc;               // of a .material file, kept for updateMaterial()
    MaterialHandle handle;
    u32 references = 0;
};

// A material shader (a .shader file or a built-in one) on the GPU, built by the ShaderLoader.
struct ShaderEntry
{
    Status status = Status::Loading;
    Reload reload;
    ShaderHandle handle;  // empty until the first build that worked
    u64 completed = 0;    // the loader's count of finished builds when this entry asked for one
    bool builtin = false; // owned by RenderResources
};

struct EnvironmentEntry
{
    Status status = Status::Loading;
    Reload reload;
    AssetId asset;
    AssetHandle<CookedAsset> cooked;      // the bake cache lookup, until answered
    AssetHandle<Image> image;             // after a cache miss, until baked
    std::vector<AssetDependency> sources; // of a miss, recorded in the bake stored after the readback
    EnvironmentHandle handle;
    u32 references = 0;
};

// The baked data of reflection probes (a `.probes` file): its cooked BC6H version from the import cache on
// devices with BC formats, else (or on a miss) the file as the editor wrote it.
struct ProbeEntry
{
    Status status = Status::Loading;
    Reload reload;
    AssetId asset;
    AssetHandle<CookedAsset> cooked; // the cooked lookup, until answered
    AssetHandle<ProbeData> file;     // the file, until decoded
    std::shared_ptr<const ProbeData> data;
    u32 references = 0;
};

constexpr std::string_view kProbeDecoderName = "illusion.probes";

AssetFileDecoder<ProbeData> probeDecoder()
{
    return [](std::vector<std::byte>&& bytes, std::string& error) -> std::optional<ProbeData> {
        Expected<ProbeData, ProbeDataError> data = decodeProbeData(bytes);
        if (!data)
        {
            error = std::format("not a valid .probes file ({})", probeDataErrorName(data.error()));
            return std::nullopt;
        }
        return std::move(*data);
    };
}

// Cache key of the probe file @p id.
u64 probeKey(AssetId id) noexcept
{
    const u64 key = hashCombine(id.value, u64{2});
    return key == 0 ? 1 : key;
}

// A `.terrain` file loaded for the tiles of one resolver (ADR 0074).
struct TerrainFileEntry
{
    Status status = Status::Loading;
    AssetHandle<TerrainTileData> load; // until decoded
    std::shared_ptr<const TerrainTileData> data;
    bool used = false; // by a resident tile in the last update()
};

// The overview of a streamed Terrain (ADR 0074), read from its first tile's file and drawn with a material
// of its own where tiles are not resident.
struct TerrainOverviewEntry
{
    Status status = Status::Loading;
    AssetHandle<TerrainTileData> load;           // until decoded
    std::shared_ptr<const TerrainTileData> data; // the overview as a tile of kTerrainOverviewResolution
    i32 originX = 0;
    i32 originZ = 0;
    u32 tiles = 0;
    TextureHandle heights;
    MaterialHandle material;
    bool used = false; // by a Terrain in the last update()
};

// A streamed tile waiting for its file request, in TerrainTileStreaming::order.
struct TerrainLoadRequest
{
    u32 order = 0;
    Entity entity;
};

// The first tile (smallest Hierarchy::order) of a streamed Terrain in one update.
struct TerrainFirstTile
{
    Entity terrain;
    Entity tile;
    u32 order = 0;
};

// The height texture, layer weight textures and tile material made from one terrain file, terrain material,
// tile size, resolution and painted layers.
struct TerrainTileEntry
{
    TextureHandle heights;
    TextureHandle holes;                                          // empty for a tile without holes
    std::array<TextureHandle, kTerrainLayerWeightMaps> weights{}; // empty for a tile without weights
    MaterialHandle material;
    AssetId file;
    AssetId terrainMaterial;
    bool used = false; // by a tile in the last update()
};

// The textures of a tile made from its data (on a background Job for streamed tiles).
struct TerrainTexels
{
    std::shared_ptr<const TerrainTileData> data;
    f32 tileSize = 0.0f;
    Image heights;
    Image holes;                                        // empty for a tile without holes
    std::array<Image, kTerrainLayerWeightMaps> weights; // empty for a tile without weights
    JobCounter done;
    bool used = false; // by a resident tile in the last update()
};

void makeTerrainTexels(TerrainTexels& texels)
{
    const TerrainTileData& data = *texels.data;
    texels.heights.format = ImageFormat::RGBA8;
    texels.heights.data = makeTerrainHeightTexels(data, texels.tileSize);
    texels.heights.mips.push_back(ImageMip{.width = data.resolution,
                                           .height = data.resolution,
                                           .offset = 0,
                                           .size = texels.heights.data.size()});
    if (terrainHasHoles(data))
    {
        const u32 quads = data.resolution - 1u;
        texels.holes.format = ImageFormat::RGBA8;
        texels.holes.data = makeTerrainHoleTexels(data);
        texels.holes.mips.push_back(
            ImageMip{.width = quads, .height = quads, .offset = 0, .size = texels.holes.data.size()});
    }
    const usize mapBytes = data.layerWeights.size() / kTerrainLayerWeightMaps;
    for (usize map = 0; map < kTerrainLayerWeightMaps && mapBytes != 0; ++map)
    {
        Image& weights = texels.weights[map];
        weights.format = ImageFormat::RGBA8;
        weights.data.resize(mapBytes);
        std::memcpy(weights.data.data(), data.layerWeights.data() + map * mapBytes, mapBytes);
        weights.mips.push_back(
            ImageMip{.width = data.resolution, .height = data.resolution, .offset = 0, .size = mapBytes});
    }
}

// The images of one painted layer's material while they load, and what packTerrainLayers() reads.
struct TerrainLayerLoad
{
    AssetHandle<MaterialAsset> file; // until read
    MaterialAsset material;
    std::array<AssetHandle<Image>, 4> images{}; // base colour, normal, metallic-roughness, occlusion
};

// The layer arrays packed on a background Job.
struct TerrainLayerPacking
{
    std::vector<TerrainLayerSource> sources;
    TerrainLayerArrays arrays;
    JobCounter done;
};

// The texture arrays made from one ordered list of layer materials (TerrainLayerSet keys), shared by the
// terrains that paint with them (ADR 0074).
struct TerrainLayerSet
{
    Status status = Status::Loading;
    std::vector<TerrainLayerLoad> layers;
    bool imagesRequested = false;
    std::unique_ptr<TerrainLayerPacking> packing;
    std::array<TextureHandle, 3> arrays{}; // kTerrainLayerTextureArrays order
    std::array<f32, kMaxTerrainLayers> normalScale{};
    bool used = false;
};

constexpr f32 kHalfPi = 1.5707964f;

// Streamed tiles whose textures and material one update makes (ADR 0074: within 2 ms of frame time).
constexpr u32 kTerrainUploadsPerUpdate = 1;

// Key of the layer arrays of @p layers (0 for none).
u64 terrainLayerSetKey(std::span<const TerrainLayer> layers) noexcept
{
    if (layers.empty())
    {
        return 0;
    }
    u64 key = layers.size();
    for (const TerrainLayer& layer : layers)
    {
        key = hashCombine(key, layer.material.id.value);
    }
    return key == 0 ? 1 : key;
}

AssetFileDecoder<TerrainTileData> terrainDecoder()
{
    return [](std::vector<std::byte>&& bytes, std::string& error) -> std::optional<TerrainTileData> {
        Expected<TerrainTileData, TerrainDataError> data = decodeTerrainData(bytes);
        if (!data)
        {
            error = std::format("not a valid .terrain file ({})", terrainDataErrorName(data.error()));
            return std::nullopt;
        }
        return std::move(*data);
    };
}

// Key of the GPU resources of a tile.
u64 terrainTileKey(AssetId file, AssetId material, const Terrain& terrain) noexcept
{
    u64 key = hashCombine(file.value, material.value);
    key = hashCombine(key, std::bit_cast<u32>(terrain.tileSize));
    key = hashCombine(key, terrain.resolution);
    key = hashCombine(key, terrainLayerSetKey(terrain.surfaceLayers));
    for (const TerrainLayer& layer : terrain.surfaceLayers)
    {
        key = hashCombine(key, std::bit_cast<u32>(layer.tiling));
        key = hashCombine(key, std::bit_cast<u32>(layer.triplanarSlope));
    }
    return key == 0 ? 1 : key;
}

// A bake compressed to BC6H on the Job System before it is stored.
struct EnvironmentCompression
{
    BakedEnvironment baked; // the half-float bake, then the compressed one when `compressed`
    bool compressed = false;
    JobCounter done;
};

// A bake being read back from the GPU (and compressed) to be stored in the bake cache.
struct EnvironmentStore
{
    u64 ticket = 0;
    AssetId asset;
    std::string importKey;
    std::vector<AssetDependency> sources;
    std::unique_ptr<EnvironmentCompression> compression; // after the readback, when compressing
};

// Bump when the baker's output changes for the same image and EnvironmentDesc (shaders, layout).
constexpr u32 kEnvironmentBakeVersion = 1;

// Largest projected size reported for a renderer (in pixels; more than any texture side).
constexpr f32 kMaxDemand = 65536.0f;

// The format a texture of @p format takes on the GPU (block formats are decoded without BC support).
ImageFormat gpuFormat(ImageFormat format, bool compressedTextures) noexcept
{
    if (compressedTextures || !isBlockCompressed(format))
    {
        return format;
    }
    switch (format)
    {
    case ImageFormat::BC6H:
        return ImageFormat::RGBA32F;
    case ImageFormat::BC7Srgb:
        return ImageFormat::RGBA8Srgb;
    default:
        return ImageFormat::RGBA8;
    }
}

// Largest projected size in pixels of @p bounds placed by @p transform, over @p views (the nearest wins).
f32 projectedSize(const Aabb& bounds, const Transform& transform,
                  std::span<const TextureStreamingView> views) noexcept
{
    const Vec3 scale = glm::abs(transform.scale);
    const f32 radius = 0.5f * glm::length(bounds.max - bounds.min) * std::max({scale.x, scale.y, scale.z});
    const Vec3 center = transform.position + transform.rotation * (transform.scale * bounds.center());
    f32 size = 0.0f;
    for (const TextureStreamingView& view : views)
    {
        const f32 gap = glm::distance(center, view.position) - radius;
        size = std::max(size, gap > 1e-3f ? 2.0f * radius * view.pixelsPerUnit / gap : kMaxDemand);
    }
    return std::isfinite(size) ? std::min(size, kMaxDemand) : 0.0f;
}

// Raises the demand in @p slot (the bits of a non-negative f32, which order like the values) to @p value.
void raiseDemand(std::atomic<u32>& slot, f32 value) noexcept
{
    const u32 bits = std::bit_cast<u32>(value);
    u32 current = slot.load(std::memory_order_relaxed);
    while (current < bits && !slot.compare_exchange_weak(current, bits, std::memory_order_relaxed))
    {
    }
}

bool endsWithIgnoreCase(std::string_view text, std::string_view suffix) noexcept
{
    if (text.size() < suffix.size())
    {
        return false;
    }
    for (usize i = 0; i < suffix.size(); ++i)
    {
        char c = text[text.size() - suffix.size() + i];
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        if (c != suffix[i])
        {
            return false;
        }
    }
    return true;
}

// Removes the keys of entries that are no longer loading; @p advance returns false while one still loads.
template <class Advance>
void advanceAll(std::vector<u64>& loading, Advance advance)
{
    for (usize i = 0; i < loading.size();)
    {
        if (advance(loading[i]))
        {
            loading[i] = loading.back();
            loading.pop_back();
        }
        else
        {
            ++i;
        }
    }
}

// The texture field of @p desc for texture @p slot of materialTextureUses().
TextureHandle& materialTexture(MaterialDesc& desc, usize slot) noexcept
{
    switch (slot)
    {
    case 0:
        return desc.baseColor;
    case 1:
        return desc.metallicRoughness;
    case 2:
        return desc.normal;
    case 3:
        return desc.occlusion;
    default:
        return desc.emissive;
    }
}

// Cache key of the sRGB texture @p id: particle sprites are colour textures.
u64 particleTextureKey(AssetId id) noexcept
{
    return hashCombine(id.value, u64{1});
}

u64 skyKey(AssetId environment, const ProceduralSky* sky) noexcept
{
    const u64 parameters =
        sky != nullptr ? fnv1a64(std::as_bytes(std::span<const ProceduralSky, 1>(sky, 1))) : u64{0};
    const u64 key = hashCombine(environment.value, parameters);
    return key == 0 ? 1 : key;
}

} // namespace

struct RenderAssetCache::Impl
{
    Impl(RenderResources& gpuResources, AssetStreamer& assetStreamer, const RenderAssetCacheDesc& cacheDesc)
        : resources(&gpuResources)
        , streamer(&assetStreamer)
        , desc(cacheDesc)
        , uploads(gpuResources)
    {
        reloaded = streamer->events().subscribe<AssetReloadedEvent>(
            [this](const AssetReloadedEvent& event) { reloads.emplace_back(event.asset, event.mode); });
        // The bake cache key holds the EnvironmentDesc the baker actually uses.
        bakeKey = std::format("envbake:{}:{}:{}:{}:{}", kEnvironmentBakeVersion,
                              std::bit_floor(std::max(desc.environment.cubeSize, 1u)),
                              std::bit_floor(std::max(desc.environment.specularSize, 1u)),
                              std::max(desc.environment.sampleCount, 1u),
                              desc.environment.compress ? "bc6h" : "half");
    }

    ~Impl()
    {
        // Compression jobs write into the stores.
        for (EnvironmentStore& store : stores)
        {
            if (store.compression)
            {
                streamer->jobs().wait(store.compression->done);
            }
        }
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    RenderResources* resources;
    AssetStreamer* streamer;
    RenderAssetCacheDesc desc;
    UploadQueue uploads;
    std::unordered_map<u64, ModelEntry> models;
    std::unordered_map<u64, MeshEntry> meshes;
    std::unordered_map<u64, TextureEntry> textures;
    std::unordered_map<u64, MaterialEntry> materials;
    std::unordered_map<u64, ShaderEntry> shaders;
    std::unordered_map<u64, EnvironmentEntry> environments;
    std::unordered_map<u64, ProbeEntry> probes;  // by asset id
    std::unordered_map<u64, std::string> errors; // by asset id
    std::vector<u64> loadingModels;
    std::vector<u64> loadingTextures;
    u64 textureUploaded = 0; // bytes of texture levels uploaded by this update()
    std::vector<u64> loadingMeshes;
    std::vector<u64> loadingShaders;
    std::vector<u64> loadingMaterials;
    std::vector<u64> loadingEnvironments;
    std::vector<u64> loadingProbes;
    std::vector<std::pair<AssetId, AssetReloadMode>> reloads; // files reloaded since the last update()
    Subscription reloaded;
    std::string bakeKey; // import key of baked environments in the streamer's cache
    std::vector<EnvironmentStore> stores;
    u32 bakeCacheHits = 0;
    u32 bakes = 0;
    // Increments when handles that resolvers wrote into RenderMesh or RenderSky change, or when an asset
    // that failed is loading again: resolvers then resolve every renderer again.
    u64 epoch = 0;
    u32 reloadsDone = 0;
    u32 evicted = 0;

    // Mip streaming: the streamed textures (the textures of ready material files) and the materials that use
    // them, rebuilt when materials or textures change. Resolvers raise the demand of each material, indexed
    // by material handle, between two updates.
    struct StreamLink
    {
        u32 material = 0; // material handle index
        u32 texture = 0;  // index in `streamed`
    };
    std::vector<detail::StreamedTexture> streamed;
    std::vector<TextureEntry*> streamEntries; // indexed like `streamed`
    std::vector<StreamLink> streamLinks;
    std::unique_ptr<std::atomic<u32>[]> materialDemand;
    u32 materialDemandCapacity = 0;
    bool streamingDirty = false;
    u32 streamingBias = 0;
    u32 textureRaises = 0;
    u32 textureDrops = 0;

    void fail(Status& status, AssetId asset, std::string message)
    {
        status = Status::Failed;
        ILL_LOG_WARN("Render", "cannot load asset '{}': {}", AssetPathTable::instance().path(asset), message);
        errors.insert_or_assign(asset.value, std::move(message));
    }

    // Models ---------------------------------------------------------------------------------------------

    u64 requestModel(std::string_view file)
    {
        const u64 key = AssetId::fromPath(file).value;
        const auto [entry, inserted] = models.try_emplace(key);
        if (inserted)
        {
            entry->second.file = file;
            entry->second.model = streamer->loadModel(file);
            entry->second.upload = uploads.upload(entry->second.model);
            loadingModels.push_back(key);
        }
        return key;
    }

    // A load that ended without data: a reload of a Ready entry keeps the previous version.
    void failReload(Status& status, bool replacing, AssetId asset, std::string message)
    {
        if (!replacing)
        {
            fail(status, asset, std::move(message));
            return;
        }
        ILL_LOG_WARN("Render", "cannot reload asset '{}', keeping the previous version: {}",
                     AssetPathTable::instance().path(asset), message);
        errors.insert_or_assign(asset.value, std::move(message));
    }

    bool advanceModel(u64 key)
    {
        ModelEntry& entry = models.at(key);
        const bool replacing = entry.reload.active && entry.status == Status::Ready;
        if (entry.upload->failed)
        {
            failReload(entry.status, replacing, AssetId{key},
                       entry.model.error().empty() ? std::string("the upload failed") : entry.model.error());
            if (!replacing)
            {
                entry.error = errors.at(key);
            }
        }
        else if (entry.upload->uploaded)
        {
            const ModelData& model = entry.model.value();
            ModelHandles previous = std::exchange(entry.handles, entry.upload->handles);
            entry.submeshMaterials.assign(model.meshes.size(), {});
            for (usize m = 0; m < model.meshes.size(); ++m)
            {
                for (const Submesh& submesh : model.meshes[m].submeshes)
                {
                    entry.submeshMaterials[m].push_back(submesh.material);
                }
            }
            entry.nodes.clear();
            for (const ModelNode& node : model.nodes)
            {
                entry.nodes.emplace_back(node.name, node.mesh);
            }
            entry.status = Status::Ready;
            entry.error.clear();
            errors.erase(key);
            if (replacing)
            {
                refreshModelUsers(key);
                resources->releaseModel(previous);
            }
        }
        else
        {
            return false;
        }
        entry.model = {};
        entry.upload.reset();
        if (entry.reload.active)
        {
            entry.reload.active = false;
            ++reloadsDone;
            ++epoch; // new mesh and material handles, or a model that failed before
            if (std::exchange(entry.reload.again, false))
            {
                reloads.emplace_back(AssetId{key}, AssetReloadMode::IfChanged);
            }
        }
        return true;
    }

    // Points the mesh and material entries of a reloaded model at its new handles.
    void refreshModelUsers(u64 key)
    {
        for (auto& [meshKey, mesh] : meshes)
        {
            if (mesh.model == key && mesh.status != Status::Loading)
            {
                mesh.status = Status::Loading;
                mesh.mesh = {};
                mesh.materials.clear();
                advanceMesh(meshKey); // the model is ready, so this ends now
            }
        }
        for (auto& [materialKey, material] : materials)
        {
            if (material.model == key && material.status != Status::Loading)
            {
                material.status = Status::Loading;
                advanceMaterial(materialKey);
            }
        }
    }

    // Meshes ---------------------------------------------------------------------------------------------

    MeshEntry& requestMesh(AssetId id)
    {
        const auto [found, inserted] = meshes.try_emplace(id.value);
        MeshEntry& entry = found->second;
        if (!inserted)
        {
            return entry;
        }
        const std::string_view path = AssetPathTable::instance().path(id);
        const std::optional<AssetPathParts> parts = splitAssetPath(path);
        if (!parts)
        {
            fail(entry.status, id, "the asset id has no recorded path");
        }
        else if (isOnBuiltinMount(parts->file))
        {
            std::optional<MeshData> data =
                parts->fragment == AssetFragment::None ? makeBuiltinMesh(parts->file) : std::nullopt;
            if (!data)
            {
                fail(entry.status, id, "not a built-in mesh (see builtinAssetPaths())");
            }
            else
            {
                entry.mesh = resources->createMesh(*data, std::string(path).c_str());
                entry.materials.assign(data->submeshes.size(), resources->defaultMaterial());
                entry.status = Status::Ready;
            }
        }
        else if (parts->fragment != AssetFragment::None && parts->fragment != AssetFragment::Mesh &&
                 parts->fragment != AssetFragment::Node)
        {
            fail(entry.status, id, "refers to a material, skin or animation, not a mesh");
        }
        else
        {
            entry.model = requestModel(parts->file);
            entry.fragment = parts->fragment;
            entry.index = parts->index;
            entry.node = parts->node;
            if (!advanceMesh(id.value))
            {
                loadingMeshes.push_back(id.value);
            }
        }
        return entry;
    }

    bool advanceMesh(u64 key)
    {
        MeshEntry& entry = meshes.at(key);
        const ModelEntry& model = models.at(entry.model);
        if (model.status == Status::Loading)
        {
            return false;
        }
        if (model.status == Status::Failed)
        {
            fail(entry.status, AssetId{key}, model.error);
            return true;
        }
        i32 mesh = static_cast<i32>(entry.index);
        if (entry.fragment == AssetFragment::Node)
        {
            mesh = -1;
            for (const auto& [name, nodeMesh] : model.nodes)
            {
                if (name == entry.node)
                {
                    mesh = nodeMesh;
                    break;
                }
            }
            if (mesh < 0)
            {
                fail(entry.status, AssetId{key},
                     std::format("the model has no node '{}' with a mesh", entry.node));
                return true;
            }
        }
        const auto index = static_cast<usize>(mesh);
        if (index >= model.handles.meshes.size() || model.handles.meshes[index].index == 0)
        {
            fail(entry.status, AssetId{key}, std::format("the model has no mesh {} with triangles", index));
            return true;
        }
        entry.mesh = model.handles.meshes[index];
        for (const i32 material : model.submeshMaterials[index])
        {
            entry.materials.push_back(material >= 0 &&
                                              static_cast<usize>(material) < model.handles.materials.size()
                                          ? model.handles.materials[static_cast<usize>(material)]
                                          : resources->defaultMaterial());
        }
        entry.status = Status::Ready;
        return true;
    }

    // Textures and materials -----------------------------------------------------------------------------

    // Particle sprites and lens dirt are uncompressed sRGB textures; material textures ask for their
    // compression.
    u64 requestTexture(AssetId id, bool srgb, TextureCompression compression = TextureCompression::None)
    {
        const u64 key =
            srgb && compression == TextureCompression::None
                ? particleTextureKey(id)
                : hashCombine(id.value, u64{2} + (srgb ? 1u : 0u) + 2u * static_cast<u64>(compression));
        const auto [found, inserted] = textures.try_emplace(key);
        if (inserted)
        {
            TextureEntry& entry = found->second;
            entry.asset = id;
            entry.srgb = srgb;
            entry.compression = compression;
            entry.image = streamer->loadImage(AssetPathTable::instance().path(id),
                                              {.srgb = srgb, .compression = compression});
            loadingTextures.push_back(key);
        }
        return key;
    }

    // The first level to create the texture @p key with from @p image: 0 unless it is a streamed material
    // texture, else the level the demand of its materials and the current bias ask for.
    u32 streamedFirstMip(u64 key, TextureEntry& entry, const Image& image)
    {
        entry.levels = detail::prepareStreamedTexture(
            image.width(), image.height(), static_cast<u32>(image.mips.size()),
            gpuFormat(image.format, resources->compressedTextures()), desc.textureStreamingMinSize);
        if (desc.textureBudgetBytes == 0 || !entry.material || entry.references > 0 ||
            image.mips.size() > detail::kMaxStreamedMips)
        {
            return 0;
        }
        f32 demand = 0.0f;
        for (const auto& [materialKey, material] : materials)
        {
            const u32 index = material.handle.index;
            if (material.fromFile && index != 0 && index < materialDemandCapacity &&
                std::find(material.textures.begin(), material.textures.end(), key) != material.textures.end())
            {
                demand = std::max(demand,
                                  std::bit_cast<f32>(materialDemand[index].load(std::memory_order_relaxed)));
            }
        }
        return std::min(detail::wantedFirstMip(entry.levels, demand) + streamingBias,
                        entry.levels.lowestFirstMip);
    }

    bool advanceTexture(u64 key)
    {
        TextureEntry& entry = textures.at(key);
        if (entry.image.state() == AssetState::Loading)
        {
            return false;
        }
        const bool replacing = entry.reload.active && entry.status == Status::Ready;
        if (entry.image.ready())
        {
            const Image& image = entry.image.value();
            const u32 firstMip = streamedFirstMip(key, entry, image);
            // Large textures arriving together are created over several updates, so no frame uploads them
            // all.
            const u64 bytes =
                image.data.size() - image.mips[std::min<usize>(firstMip, image.mips.size() - 1)].offset;
            if (textureUploaded > 0 && textureUploaded + bytes > desc.uploadBytesPerUpdate)
            {
                return false;
            }
            textureUploaded += bytes;
            const TextureHandle texture = resources->createTexture(
                image, firstMip, std::string(AssetPathTable::instance().path(entry.asset)).c_str());
            const TextureHandle previous = std::exchange(entry.handle, texture);
            entry.status = Status::Ready;
            errors.erase(entry.asset.value);
            entry.stream = firstMip > 0 ? entry.image : AssetHandle<Image>{};
            entry.streamFresh = firstMip > 0;
            entry.streamFailed = false;
            streamingDirty = true;
            if (replacing)
            {
                // Materials made from files that use it switch to the new texture, then the old one goes.
                for (auto& [materialKey, material] : materials)
                {
                    if (!material.fromFile || material.status != Status::Ready)
                    {
                        continue;
                    }
                    bool uses = false;
                    for (usize t = 0; t < material.textures.size(); ++t)
                    {
                        if (material.textures[t] == key)
                        {
                            materialTexture(material.desc, t) = texture;
                            uses = true;
                        }
                    }
                    for (usize t = 0; t < material.shaderTextures.size(); ++t)
                    {
                        if (material.shaderTextures[t] == key && t < material.desc.shaderTextures.size())
                        {
                            material.desc.shaderTextures[t].texture = texture;
                            uses = true;
                        }
                    }
                    if (uses)
                    {
                        resources->updateMaterial(material.handle, material.desc);
                    }
                }
                // Particles and lens dirt drawn with it hold the handle: resolve them again.
                epoch += entry.references > 0 ? 1u : 0u;
                resources->releaseTexture(previous);
            }
        }
        else
        {
            failReload(entry.status, replacing, entry.asset, entry.image.error());
        }
        entry.image = {};
        if (entry.reload.active)
        {
            entry.reload.active = false;
            ++reloadsDone;
            if (std::exchange(entry.reload.again, false))
            {
                reloads.emplace_back(entry.asset, AssetReloadMode::IfChanged);
            }
        }
        return true;
    }

    MaterialEntry& requestMaterial(AssetId id)
    {
        const auto [found, inserted] = materials.try_emplace(id.value);
        MaterialEntry& entry = found->second;
        if (!inserted)
        {
            return entry;
        }
        const std::string_view path = AssetPathTable::instance().path(id);
        const std::optional<AssetPathParts> parts = splitAssetPath(path);
        if (!parts)
        {
            fail(entry.status, id, "the asset id has no recorded path");
        }
        else if (isOnBuiltinMount(parts->file))
        {
            if (path == kDefaultMaterial)
            {
                entry.handle = resources->defaultMaterial();
                entry.status = Status::Ready;
            }
            else
            {
                fail(entry.status, id, "not a built-in material (see builtinAssetPaths())");
            }
        }
        else if (parts->fragment == AssetFragment::Material)
        {
            entry.model = requestModel(parts->file);
            entry.index = parts->index;
            loadingMaterials.push_back(id.value);
        }
        else if (parts->fragment == AssetFragment::None &&
                 endsWithIgnoreCase(parts->file, kMaterialAssetExtension))
        {
            entry.fromFile = true;
            entry.file =
                streamer->loadFile<MaterialAsset>(parts->file, kMaterialDecoderName, materialAssetDecoder());
            loadingMaterials.push_back(id.value);
        }
        else
        {
            fail(entry.status, id,
                 "not a material (a .material file, model#material/N or builtin:/material/default)");
        }
        return entry;
    }

    // Shaders ---------------------------------------------------------------------------------------------

    u64 requestShader(AssetId id)
    {
        const auto [found, inserted] = shaders.try_emplace(id.value);
        if (!inserted)
        {
            return id.value;
        }
        ShaderEntry& entry = found->second;
        const std::string_view path = AssetPathTable::instance().path(id);
        if (isOnBuiltinMount(path))
        {
            entry.builtin = true;
            if (path == "builtin:/shader/standard")
            {
                entry.handle = resources->standardShader();
            }
            else if (path == "builtin:/shader/foliage")
            {
                entry.handle = resources->foliageShader();
            }
            else if (path == "builtin:/shader/error")
            {
                entry.handle = resources->errorShader();
            }
            else if (path == "builtin:/shader/decal")
            {
                entry.handle = resources->decalShader();
            }
            else if (path == "builtin:/shader/terrain")
            {
                entry.handle = resources->terrainShader();
            }
            if (entry.handle.index != 0)
            {
                entry.status = Status::Ready;
            }
            else
            {
                fail(entry.status, id,
                     "not a built-in shader (builtin:/shader/standard, foliage, error, decal or terrain)");
            }
        }
        else if (!endsWithIgnoreCase(path, kShaderAssetExtension))
        {
            fail(entry.status, id, "not a shader (a .shader file or a builtin:/shader/ one)");
        }
        else if (desc.shaders == nullptr)
        {
            fail(entry.status, id,
                 "this renderer cannot load shaders (RenderAssetCacheDesc::shaders is unset)");
        }
        else
        {
            entry.completed = desc.shaders->state(path).completed;
            desc.shaders->request(path);
            loadingShaders.push_back(id.value);
        }
        return id.value;
    }

    bool advanceShader(u64 key)
    {
        ShaderEntry& entry = shaders.at(key);
        const AssetId id{key};
        const std::string_view path = AssetPathTable::instance().path(id);
        const ShaderLoader::State state = desc.shaders->state(path);
        if (state.building || state.completed <= entry.completed)
        {
            return false;
        }
        const bool replacing = entry.reload.active && entry.status == Status::Ready;
        bool changed = false;
        if (state.build && state.build->succeeded())
        {
            const ShaderAsset& asset = *state.build->shader;
            const std::string name(path);
            if (entry.handle.index != 0)
            {
                changed = resources->updateShader(entry.handle, asset);
                if (!changed)
                {
                    failReload(entry.status, true, id, "the renderer rejected the new version of the shader");
                }
            }
            else
            {
                entry.handle = resources->createShader(asset, name.c_str());
                changed = entry.handle.index != 0;
                if (!changed)
                {
                    fail(entry.status, id, "the renderer rejected the shader");
                }
            }
            if (changed)
            {
                entry.status = Status::Ready;
                errors.erase(key);
            }
        }
        else
        {
            // The compiler's diagnostics are in the log; a shader that drew before keeps its last version.
            failReload(entry.status, replacing, id,
                       state.build ? state.build->error : std::string("the shader was not built"));
        }
        if (changed)
        {
            // Materials made with it are laid out and checked against the new version.
            for (auto& [materialKey, material] : materials)
            {
                if (material.shader == key && material.fromFile && material.status != Status::Loading)
                {
                    reloadMaterial(materialKey);
                }
            }
        }
        if (entry.reload.active)
        {
            entry.reload.active = false;
            ++reloadsDone;
            if (std::exchange(entry.reload.again, false))
            {
                reloads.emplace_back(id, AssetReloadMode::IfChanged);
            }
        }
        return true;
    }

    void reloadShader(u64 key)
    {
        ShaderEntry& entry = shaders.at(key);
        if (entry.builtin || desc.shaders == nullptr || !beginReload(entry))
        {
            return;
        }
        const std::string_view path = AssetPathTable::instance().path(AssetId{key});
        entry.completed = desc.shaders->state(path).completed;
        desc.shaders->request(path);
        loadingShaders.push_back(key);
    }

    bool advanceMaterial(u64 key)
    {
        MaterialEntry& entry = materials.at(key);
        const AssetId id{key};
        if (entry.model != 0)
        {
            const ModelEntry& model = models.at(entry.model);
            if (model.status == Status::Loading)
            {
                return false;
            }
            if (model.status == Status::Failed)
            {
                fail(entry.status, id, model.error);
            }
            else if (entry.index >= model.handles.materials.size())
            {
                fail(entry.status, id, std::format("the model has no material {}", entry.index));
            }
            else
            {
                entry.handle = model.handles.materials[entry.index];
                entry.status = Status::Ready;
            }
            return true;
        }
        if (entry.file.state() == AssetState::Loading)
        {
            return false;
        }
        const bool replacing = entry.reload.active && entry.status == Status::Ready;
        if (!entry.file.ready())
        {
            failReload(entry.status, replacing, id, entry.file.error());
            entry.file = {};
            finishMaterialReload(key, replacing);
            return true;
        }
        const MaterialAsset& asset = entry.file.value();
        const std::array<MaterialTextureUse, 5> uses = materialTextureUses(asset.textures);
        if (!entry.texturesRequested)
        {
            for (usize t = 0; t < uses.size(); ++t)
            {
                entry.textures[t] =
                    uses[t].texture ? requestTexture(uses[t].texture.id, uses[t].srgb, uses[t].compression)
                                    : 0;
                if (entry.textures[t] != 0)
                {
                    textures.at(entry.textures[t]).material = true;
                }
            }
            entry.texturesRequested = true;
        }
        std::array<TextureHandle, 5> handles{};
        for (usize t = 0; t < uses.size(); ++t)
        {
            if (entry.textures[t] == 0)
            {
                continue;
            }
            const TextureEntry& texture = textures.at(entry.textures[t]);
            if (texture.status == Status::Loading)
            {
                return false;
            }
            if (texture.status == Status::Failed)
            {
                failReload(entry.status, replacing, id,
                           std::format("texture '{}' failed to load",
                                       AssetPathTable::instance().path(texture.asset)));
                entry.file = {};
                finishMaterialReload(key, replacing);
                return true;
            }
            handles[t] = texture.handle;
        }
        MaterialDesc material;
        material.parameters = asset.material;
        material.receiveDecals = asset.receiveDecals;
        for (usize t = 0; t < handles.size(); ++t)
        {
            materialTexture(material, t) = handles[t];
        }
        std::string shaderProblem;
        if (!asset.shader.empty())
        {
            entry.shader = requestShader(asset.shader.id);
            const ShaderEntry& shader = shaders.at(entry.shader);
            if (busy(shader))
            {
                return false;
            }
            const ShaderAsset* layout =
                shader.status == Status::Ready ? resources->shaderLayout(shader.handle) : nullptr;
            if (layout == nullptr)
            {
                // A shader that did not build: the material draws with the error shader until it does.
                material.shader = resources->errorShader();
                shaderProblem = std::format("its shader '{}' did not build", asset.shader.path());
                entry.shaderTextures.clear();
                entry.shaderTexturesRequested = false;
            }
            else
            {
                Expected<MaterialParameters, std::string> parameters =
                    resolveMaterialParameters(asset, *layout);
                if (!parameters)
                {
                    failReload(entry.status, replacing, id, std::move(parameters.error()));
                    entry.file = {};
                    finishMaterialReload(key, replacing);
                    return true;
                }
                if (!entry.shaderTexturesRequested)
                {
                    entry.shaderTextures.clear();
                    for (const MaterialTextureParameter& texture : parameters->textures)
                    {
                        entry.shaderTextures.push_back(
                            texture.texture ? requestTexture(texture.texture.id, texture.use.srgb,
                                                             texture.use.compression)
                                            : 0);
                    }
                    entry.shaderTexturesRequested = true;
                }
                material.shader = shader.handle;
                for (const MaterialParameterValue& value : parameters->values)
                {
                    if (value.set)
                    {
                        material.shaderParameters.push_back({value.name, value.value});
                    }
                }
                for (usize t = 0; t < parameters->textures.size(); ++t)
                {
                    const MaterialTextureParameter& texture = parameters->textures[t];
                    TextureHandle handle;
                    if (entry.shaderTextures[t] != 0)
                    {
                        const TextureEntry& image = textures.at(entry.shaderTextures[t]);
                        if (image.status == Status::Loading)
                        {
                            return false;
                        }
                        if (image.status == Status::Failed)
                        {
                            failReload(entry.status, replacing, id,
                                       std::format("texture '{}' failed to load",
                                                   AssetPathTable::instance().path(image.asset)));
                            entry.file = {};
                            finishMaterialReload(key, replacing);
                            return true;
                        }
                        handle = image.handle;
                    }
                    if (texture.set || handle.index != 0)
                    {
                        material.shaderTextures.push_back({texture.name, handle});
                    }
                }
            }
        }
        else
        {
            entry.shader = 0;
            entry.shaderTextures.clear();
        }
        if (replacing)
        {
            resources->updateMaterial(entry.handle, material); // the handle stays: nothing to resolve again
        }
        else
        {
            entry.handle = resources->createMaterial(material);
        }
        entry.desc = material;
        entry.status = Status::Ready;
        streamingDirty = true;
        errors.erase(key);
        if (!shaderProblem.empty())
        {
            errors.insert_or_assign(key, std::move(shaderProblem));
        }
        entry.file = {};
        finishMaterialReload(key, replacing);
        return true;
    }

    void finishMaterialReload(u64 key, bool replacing)
    {
        MaterialEntry& entry = materials.at(key);
        if (!entry.reload.active)
        {
            return;
        }
        entry.reload.active = false;
        ++reloadsDone;
        epoch += replacing ? 0u : 1u; // a material that failed before resolves to a new handle
        if (std::exchange(entry.reload.again, false))
        {
            reloads.emplace_back(AssetId{key}, AssetReloadMode::IfChanged);
        }
    }

    // Environments ---------------------------------------------------------------------------------------

    std::pair<u64, EnvironmentEntry*> requestEnvironment(AssetId id, const ProceduralSky* sky)
    {
        const std::string_view path = AssetPathTable::instance().path(id);
        const bool procedural = path == kProceduralSky;
        const u64 key = procedural ? skyKey(id, sky) : id.value;
        const auto [found, inserted] = environments.try_emplace(key);
        EnvironmentEntry& entry = found->second;
        if (!inserted)
        {
            return {key, &entry};
        }
        entry.asset = id;
        const std::optional<AssetPathParts> parts = splitAssetPath(path);
        if (procedural)
        {
            const ProceduralSky parameters = sky != nullptr ? *sky : ProceduralSky{};
            const Image image = makeSkyImage(std::max(parameters.resolution, 8u), parameters.desc());
            entry.handle = resources->createEnvironment(image, desc.environment, "Procedural sky");
            entry.status = Status::Ready;
        }
        else if (!parts || isOnBuiltinMount(parts->file) || parts->fragment != AssetFragment::None)
        {
            fail(entry.status, id, "not an environment (an image file or builtin:/sky/procedural)");
        }
        else
        {
            entry.cooked =
                streamer->loadCooked(parts->file, bakeKey, AssetType::Environment, kEnvironmentFormatVersion);
            loadingEnvironments.push_back(key);
        }
        return {key, &entry};
    }

    // The bake cache answered: a hit becomes the environment, a miss loads the image to bake.
    void answerBakeCache(EnvironmentEntry& entry, EnvironmentHandle& created)
    {
        if (entry.cooked.ready() && entry.cooked.value().file)
        {
            if (std::optional<BakedEnvironment> baked =
                    deserializeEnvironment(entry.cooked.value().file->payload))
            {
                created = resources->createEnvironment(
                    *baked, std::string(AssetPathTable::instance().path(entry.asset)).c_str());
                ++bakeCacheHits;
                entry.cooked = {};
                return;
            }
        }
        if (entry.cooked.ready())
        {
            entry.sources = entry.cooked.value().sources;
        }
        entry.cooked = {};
        entry.image = streamer->loadImage(AssetPathTable::instance().path(entry.asset),
                                          {.srgb = true, .generateMips = false});
    }

    // Bakes `entry.image` and, when the bake cache missed, starts reading the bake back to store it.
    EnvironmentHandle bake(EnvironmentEntry& entry)
    {
        const EnvironmentHandle handle =
            resources->createEnvironment(entry.image.value(), desc.environment,
                                         std::string(AssetPathTable::instance().path(entry.asset)).c_str());
        ++bakes;
        if (!entry.sources.empty())
        {
            if (const u64 ticket = resources->requestEnvironmentReadback(handle); ticket != 0)
            {
                stores.push_back(
                    EnvironmentStore{ticket, entry.asset, bakeKey, std::move(entry.sources), nullptr});
            }
        }
        entry.sources.clear();
        return handle;
    }

    void writeBake(EnvironmentStore& store, const BakedEnvironment& baked)
    {
        AssetFile file;
        file.type = AssetType::Environment;
        file.version = kEnvironmentFormatVersion;
        file.dependencies = std::move(store.sources);
        file.payload = serializeEnvironment(baked);
        streamer->storeCooked(AssetPathTable::instance().path(store.asset), store.importKey, file);
    }

    // Writes the bakes whose readbacks (and compressions) finished into the bake cache (all of them with
    // `block`). Compression runs on the Job System, so the frame never waits for it without `block`.
    void storeBakes(bool block)
    {
        JobSystem& jobs = streamer->jobs();
        std::erase_if(stores, [&](EnvironmentStore& store) {
            if (!store.compression)
            {
                BakedEnvironment baked;
                const ReadbackStatus status = resources->readEnvironment(store.ticket, baked, block);
                if (status == ReadbackStatus::Pending)
                {
                    return false;
                }
                if (status == ReadbackStatus::Invalid)
                {
                    return true;
                }
                if (!desc.environment.compress)
                {
                    writeBake(store, baked);
                    return true;
                }
                store.compression = std::make_unique<EnvironmentCompression>();
                EnvironmentCompression* work = store.compression.get();
                work->baked = std::move(baked);
                jobs.submitBackground(
                    [work, pool = &jobs] {
                        if (std::optional<BakedEnvironment> compressed =
                                compressEnvironment(work->baked, TextureQuality::Normal, pool))
                        {
                            work->baked = std::move(*compressed);
                            work->compressed = true;
                        }
                    },
                    &work->done);
            }
            if (block)
            {
                jobs.wait(store.compression->done);
            }
            else if (!store.compression->done.isDone())
            {
                return false;
            }
            if (store.compression->compressed)
            {
                writeBake(store, store.compression->baked);
            }
            return true;
        });
    }

    bool advanceEnvironment(u64 key)
    {
        EnvironmentEntry& entry = environments.at(key);
        EnvironmentHandle created;
        if (entry.cooked)
        {
            if (entry.cooked.state() == AssetState::Loading)
            {
                return false;
            }
            answerBakeCache(entry, created);
            if (created.index == 0)
            {
                return false; // the image is loading
            }
        }
        else if (entry.image.state() == AssetState::Loading)
        {
            return false;
        }
        const bool replacing = entry.reload.active && entry.status == Status::Ready;
        if (created.index != 0 || entry.image.ready())
        {
            if (created.index == 0)
            {
                created = bake(entry);
            }
            const EnvironmentHandle previous = std::exchange(entry.handle, created);
            entry.status = Status::Ready;
            errors.erase(entry.asset.value);
            if (replacing)
            {
                resources->releaseEnvironment(previous);
            }
        }
        else
        {
            failReload(entry.status, replacing, entry.asset, entry.image.error());
        }
        entry.image = {};
        if (entry.reload.active)
        {
            entry.reload.active = false;
            ++reloadsDone;
            ++epoch; // a new handle, or an environment that failed before
            if (std::exchange(entry.reload.again, false))
            {
                reloads.emplace_back(entry.asset, AssetReloadMode::IfChanged);
            }
        }
        return true;
    }

    // Probes ---------------------------------------------------------------------------------------------

    ProbeEntry& requestProbes(AssetId id)
    {
        const auto [found, inserted] = probes.try_emplace(probeKey(id));
        ProbeEntry& entry = found->second;
        if (!inserted)
        {
            return entry;
        }
        entry.asset = id;
        const std::string_view path = AssetPathTable::instance().path(id);
        const std::optional<AssetPathParts> parts = splitAssetPath(path);
        if (!parts || isOnBuiltinMount(parts->file) || parts->fragment != AssetFragment::None ||
            !endsWithIgnoreCase(path, kProbeDataExtension))
        {
            fail(entry.status, id, "not a .probes file");
            return entry;
        }
        startProbeLoad(entry, AssetReloadMode::IfChanged);
        loadingProbes.push_back(probeKey(id));
        return entry;
    }

    void startProbeLoad(ProbeEntry& entry, AssetReloadMode mode)
    {
        const std::string_view path = AssetPathTable::instance().path(entry.asset);
        if (resources->compressedTextures())
        {
            entry.cooked = streamer->loadCooked(path, kProbeDataCookKey, AssetType::Probes,
                                                kProbeDataFormatVersion, mode);
        }
        else
        {
            entry.file = streamer->loadFile<ProbeData>(path, kProbeDecoderName, probeDecoder());
        }
    }

    bool advanceProbes(u64 key)
    {
        ProbeEntry& entry = probes.at(key);
        std::shared_ptr<const ProbeData> loaded;
        if (entry.cooked)
        {
            if (entry.cooked.state() == AssetState::Loading)
            {
                return false;
            }
            if (entry.cooked.ready() && entry.cooked.value().file)
            {
                Expected<ProbeData, ProbeDataError> data =
                    decodeProbeData(entry.cooked.value().file->payload);
                if (data && isCookedProbeData(*data))
                {
                    loaded = std::make_shared<const ProbeData>(std::move(*data));
                }
            }
            entry.cooked = {};
            if (!loaded)
            {
                entry.file = streamer->loadFile<ProbeData>(AssetPathTable::instance().path(entry.asset),
                                                           kProbeDecoderName, probeDecoder());
                return false;
            }
        }
        else if (entry.file.state() == AssetState::Loading)
        {
            return false;
        }
        else if (entry.file.ready())
        {
            loaded = std::make_shared<const ProbeData>(entry.file.value());
        }
        const bool replacing = entry.reload.active && entry.status == Status::Ready;
        if (loaded)
        {
            entry.data = std::move(loaded);
            entry.status = Status::Ready;
            errors.erase(entry.asset.value);
        }
        else
        {
            failReload(entry.status, replacing, entry.asset, entry.file.error());
        }
        entry.file = {};
        if (entry.reload.active)
        {
            entry.reload.active = false;
            ++reloadsDone;
            ++epoch; // new data, or data that failed before
            if (std::exchange(entry.reload.again, false))
            {
                reloads.emplace_back(entry.asset, AssetReloadMode::IfChanged);
            }
        }
        return true;
    }

    void reloadProbes(u64 key, AssetReloadMode mode)
    {
        ProbeEntry& entry = probes.at(key);
        if (!beginReload(entry))
        {
            return;
        }
        startProbeLoad(entry, mode);
        loadingProbes.push_back(key);
    }

    // Reloads -------------------------------------------------------------------------------------------

    // Starts loading @p entry's file again; returns false when a load is already running (it reloads once
    // more when that ends). A Failed entry becomes Loading.
    template <class Entry>
    static bool beginReload(Entry& entry)
    {
        if (entry.status == Status::Loading || entry.reload.active)
        {
            entry.reload.again = true;
            return false;
        }
        entry.reload.active = true;
        if (entry.status == Status::Failed)
        {
            entry.status = Status::Loading;
        }
        return true;
    }

    void reloadModel(u64 key)
    {
        ModelEntry& entry = models.at(key);
        const bool failed = entry.status == Status::Failed;
        if (!beginReload(entry))
        {
            return;
        }
        entry.model = streamer->loadModel(entry.file);
        entry.upload = uploads.upload(entry.model);
        loadingModels.push_back(key);
        if (!failed)
        {
            return;
        }
        // Meshes and materials that failed with the model wait for it again.
        for (auto& [meshKey, mesh] : meshes)
        {
            if (mesh.model == key && mesh.status == Status::Failed)
            {
                mesh.status = Status::Loading;
                mesh.materials.clear();
                loadingMeshes.push_back(meshKey);
            }
        }
        for (auto& [materialKey, material] : materials)
        {
            if (material.model == key && material.status == Status::Failed)
            {
                material.status = Status::Loading;
                loadingMaterials.push_back(materialKey);
            }
        }
    }

    void reloadTexture(u64 key)
    {
        TextureEntry& entry = textures.at(key);
        const bool failed = entry.status == Status::Failed;
        if (!beginReload(entry))
        {
            return;
        }
        entry.image = streamer->loadImage(AssetPathTable::instance().path(entry.asset),
                                          {.srgb = entry.srgb, .compression = entry.compression});
        entry.stream = {}; // levels of the previous version: the reload creates the texture again
        entry.streamFresh = false;
        loadingTextures.push_back(key);
        if (!failed)
        {
            return;
        }
        // Material files that failed because of this texture load again.
        for (auto& [materialKey, material] : materials)
        {
            if (material.fromFile && material.status == Status::Failed &&
                std::find(material.textures.begin(), material.textures.end(), key) != material.textures.end())
            {
                reloadMaterial(materialKey);
            }
        }
    }

    void reloadMaterial(u64 key)
    {
        MaterialEntry& entry = materials.at(key);
        if (!entry.fromFile || !beginReload(entry))
        {
            return;
        }
        entry.file = streamer->loadFile<MaterialAsset>(AssetPathTable::instance().path(AssetId{key}),
                                                       kMaterialDecoderName, materialAssetDecoder());
        entry.texturesRequested = false;
        entry.shaderTexturesRequested = false;
        loadingMaterials.push_back(key);
    }

    void reloadEnvironment(u64 key, AssetReloadMode mode)
    {
        EnvironmentEntry& entry = environments.at(key);
        if (!beginReload(entry))
        {
            return;
        }
        // Reimport bakes again (and replaces the cache entry) even when the image did not change.
        entry.cooked = streamer->loadCooked(AssetPathTable::instance().path(entry.asset), bakeKey,
                                            AssetType::Environment, kEnvironmentFormatVersion, mode);
        loadingEnvironments.push_back(key);
    }

    // Starts reloading every entry made from a file in `reloads`.
    void startReloads()
    {
        ILL_PROFILE_SCOPE();
        std::vector<std::pair<AssetId, AssetReloadMode>> files;
        files.swap(reloads);
        std::vector<u64> keys;
        for (const auto& [file, mode] : files)
        {
            if (models.contains(file.value))
            {
                reloadModel(file.value);
            }
            keys.clear();
            for (const auto& [key, texture] : textures)
            {
                if (texture.asset == file)
                {
                    keys.push_back(key);
                }
            }
            for (const u64 key : keys)
            {
                reloadTexture(key);
            }
            if (shaders.contains(file.value))
            {
                reloadShader(file.value);
            }
            if (materials.contains(file.value))
            {
                reloadMaterial(file.value);
            }
            // Procedural skies are keyed by their parameters, so a file's environment has the file's id.
            if (environments.contains(file.value))
            {
                reloadEnvironment(file.value, mode);
            }
            if (probes.contains(probeKey(file)))
            {
                reloadProbes(probeKey(file), mode);
            }
        }
    }

    // Eviction -------------------------------------------------------------------------------------------

    template <class Entry>
    static bool busy(const Entry& entry) noexcept
    {
        return entry.status == Status::Loading || entry.reload.active;
    }

    u32 evictUnused()
    {
        ILL_PROFILE_SCOPE();
        u32 count = 0;
        std::erase_if(meshes, [&](auto& item) {
            MeshEntry& mesh = item.second;
            if (mesh.references != 0 || mesh.status == Status::Loading)
            {
                return false;
            }
            if (mesh.model == 0 && mesh.status == Status::Ready)
            {
                resources->releaseMesh(mesh.mesh); // built-in meshes own theirs; models own the others
            }
            ++count;
            return true;
        });
        std::erase_if(materials, [&](auto& item) {
            MaterialEntry& material = item.second;
            if (material.references != 0 || busy(material))
            {
                return false;
            }
            if (material.fromFile && material.status == Status::Ready)
            {
                resources->releaseMaterial(material.handle);
            }
            ++count;
            return true;
        });
        std::unordered_set<u64> used;
        for (const auto& [key, material] : materials)
        {
            used.insert(material.shader);
        }
        std::erase_if(shaders, [&](auto& item) {
            ShaderEntry& shader = item.second;
            if (used.contains(item.first) || busy(shader))
            {
                return false;
            }
            if (!shader.builtin && shader.handle.index != 0)
            {
                resources->releaseShader(shader.handle);
            }
            ++count;
            return true;
        });
        used.clear();
        for (const auto& [key, mesh] : meshes)
        {
            used.insert(mesh.model);
        }
        for (const auto& [key, material] : materials)
        {
            used.insert(material.model);
        }
        std::erase_if(models, [&](auto& item) {
            ModelEntry& model = item.second;
            if (used.contains(item.first) || busy(model))
            {
                return false;
            }
            if (model.status == Status::Ready)
            {
                resources->releaseModel(model.handles);
            }
            ++count;
            return true;
        });
        used.clear();
        for (const auto& [key, material] : materials)
        {
            used.insert(material.textures.begin(), material.textures.end());
            used.insert(material.shaderTextures.begin(), material.shaderTextures.end());
        }
        std::erase_if(textures, [&](auto& item) {
            TextureEntry& texture = item.second;
            if (used.contains(item.first) || texture.references != 0 || busy(texture))
            {
                return false;
            }
            if (texture.status == Status::Ready)
            {
                resources->releaseTexture(texture.handle);
            }
            ++count;
            return true;
        });
        std::erase_if(environments, [&](auto& item) {
            EnvironmentEntry& environment = item.second;
            if (environment.references != 0 || busy(environment))
            {
                return false;
            }
            if (environment.status == Status::Ready)
            {
                resources->releaseEnvironment(environment.handle);
            }
            ++count;
            return true;
        });
        std::erase_if(probes, [&](auto& item) {
            const ProbeEntry& probe = item.second;
            if (probe.references != 0 || busy(probe))
            {
                return false;
            }
            ++count;
            return true;
        });
        evicted += count;
        streamingDirty = streamingDirty || count > 0;
        // RenderMesh and RenderSky Components written by resolvers that are gone may hold freed handles.
        epoch += count > 0 ? 1u : 0u;
        return count;
    }

    [[nodiscard]] u32 loading() const noexcept
    {
        return static_cast<u32>(loadingModels.size() + loadingTextures.size() + loadingMeshes.size() +
                                loadingShaders.size() + loadingMaterials.size() + loadingEnvironments.size() +
                                loadingProbes.size() + reloads.size());
    }

    // Mip streaming --------------------------------------------------------------------------------------

    void rebuildStreaming()
    {
        streamingDirty = false;
        streamed.clear();
        streamEntries.clear();
        streamLinks.clear();
        for (auto& [key, texture] : textures)
        {
            texture.streamSlot = kNotStreamed;
        }
        u32 capacity = 0;
        for (const auto& [materialKey, material] : materials)
        {
            if (!material.fromFile || material.status != Status::Ready || material.handle.index == 0)
            {
                continue;
            }
            for (const u64 textureKey : material.textures)
            {
                const auto found = textureKey != 0 ? textures.find(textureKey) : textures.end();
                if (found == textures.end() || found->second.status != Status::Ready ||
                    resources->textureMipCount(found->second.handle) > detail::kMaxStreamedMips)
                {
                    continue;
                }
                TextureEntry& texture = found->second;
                if (texture.streamSlot == kNotStreamed)
                {
                    texture.streamSlot = static_cast<u32>(streamed.size());
                    streamed.push_back(texture.levels);
                    streamed.back().cooldown = texture.streamCooldown;
                    streamEntries.push_back(&texture);
                }
                streamLinks.push_back(StreamLink{material.handle.index, texture.streamSlot});
                capacity = std::max(capacity, material.handle.index + 1);
            }
        }
        for (auto& [key, texture] : textures)
        {
            if (texture.streamSlot == kNotStreamed)
            {
                texture.stream = {}; // not used by a ready material: raised again once it is
                texture.streamFresh = false;
            }
        }
        if (capacity > materialDemandCapacity)
        {
            materialDemand = std::make_unique<std::atomic<u32>[]>(capacity);
            materialDemandCapacity = capacity;
        }
        for (u32 i = 0; i < materialDemandCapacity; ++i)
        {
            materialDemand[i].store(0, std::memory_order_relaxed);
        }
    }

    // Applies the policy's target to streamed texture @p slot; @p uploaded counts the bytes of added levels.
    void streamTexture(u32 slot, u64& uploaded)
    {
        const detail::StreamedTexture& levels = streamed[slot];
        TextureEntry& entry = *streamEntries[slot];
        entry.streamCooldown = levels.cooldown;
        bool keep = false; // the image is loading or waits for the upload budget
        if (levels.target > levels.firstMip)
        {
            textureDrops += resources->setTextureMips(entry.handle, levels.target) ? 1u : 0u;
        }
        else if (levels.target < levels.firstMip && !entry.streamFailed)
        {
            const u64 added = levels.residentBytes[levels.target] - levels.residentBytes[levels.firstMip];
            if (!entry.stream)
            {
                entry.stream = streamer->loadImage(AssetPathTable::instance().path(entry.asset),
                                                   {.srgb = entry.srgb, .compression = entry.compression});
                keep = true;
            }
            else if (entry.stream.state() == AssetState::Loading)
            {
                keep = true;
            }
            else if (!entry.stream.ready())
            {
                ILL_LOG_WARN("Render", "cannot load asset '{}' to add texture levels: {}",
                             AssetPathTable::instance().path(entry.asset), entry.stream.error());
                entry.streamFailed = true;
            }
            else if (uploaded > 0 && uploaded + added > desc.uploadBytesPerUpdate)
            {
                keep = true;
            }
            else if (resources->setTextureMips(entry.handle, levels.target, &entry.stream.value()))
            {
                ++textureRaises;
                uploaded += added;
                entry.streamFresh = false;
            }
        }
        if (entry.stream && !keep && !std::exchange(entry.streamFresh, false))
        {
            entry.stream = {};
        }
    }

    void updateStreaming()
    {
        if (desc.textureBudgetBytes == 0)
        {
            return;
        }
        ILL_PROFILE_SCOPE_N("RenderAssetCache::updateStreaming");
        if (streamingDirty)
        {
            rebuildStreaming();
        }
        for (u32 slot = 0; slot < streamed.size(); ++slot)
        {
            const TextureEntry& entry = *streamEntries[slot];
            streamed[slot].demand = 0.0f;
            streamed[slot].pinned = entry.references > 0;
            streamed[slot].firstMip = resources->textureFirstMip(entry.handle);
        }
        for (const StreamLink& link : streamLinks)
        {
            const f32 demand =
                std::bit_cast<f32>(materialDemand[link.material].load(std::memory_order_relaxed));
            streamed[link.texture].demand = std::max(streamed[link.texture].demand, demand);
        }
        for (const StreamLink& link : streamLinks)
        {
            materialDemand[link.material].store(0, std::memory_order_relaxed);
        }
        const detail::TextureStreamingSettings settings{
            desc.textureBudgetBytes, desc.textureStreamingCooldown, desc.textureStreamingMinSize};
        streamingBias = detail::updateTextureStreaming(streamed, settings);
        for (u32 slot = 0; slot < streamed.size(); ++slot)
        {
            streamTexture(slot, textureUploaded);
        }
    }

    void update()
    {
        ILL_PROFILE_SCOPE_N("RenderAssetCache::update");
        textureUploaded = 0;
        resources->collect();
        if (!stores.empty())
        {
            storeBakes(false);
        }
        if (!reloads.empty())
        {
            startReloads();
        }
        if (loading() != 0)
        {
            uploads.process(desc.uploadBytesPerUpdate);
            advanceAll(loadingModels, [this](u64 key) { return advanceModel(key); });
            advanceAll(loadingTextures, [this](u64 key) { return advanceTexture(key); });
            advanceAll(loadingMeshes, [this](u64 key) { return advanceMesh(key); });
            advanceAll(loadingShaders, [this](u64 key) { return advanceShader(key); });
            advanceAll(loadingMaterials, [this](u64 key) { return advanceMaterial(key); });
            advanceAll(loadingEnvironments, [this](u64 key) { return advanceEnvironment(key); });
            advanceAll(loadingProbes, [this](u64 key) { return advanceProbes(key); });
        }
        updateStreaming();
    }
};

RenderAssetCache::RenderAssetCache(RenderResources& resources, AssetStreamer& streamer,
                                   const RenderAssetCacheDesc& desc)
    : m_impl(std::make_unique<Impl>(resources, streamer, desc))
{
}

RenderAssetCache::~RenderAssetCache() = default;

void RenderAssetCache::update()
{
    m_impl->update();
}

u32 RenderAssetCache::evictUnused()
{
    return m_impl->evictUnused();
}

void RenderAssetCache::waitIdle()
{
    // Every step starts reloads, publishes loads or uploads at least one model, so this ends.
    while (m_impl->loading() > 0)
    {
        if (m_impl->desc.shaders != nullptr)
        {
            m_impl->desc.shaders->waitIdle();
        }
        m_impl->streamer->waitIdle();
        m_impl->update();
    }
    m_impl->storeBakes(true); // queued for writing; the streamer writes them before it stops
}

u32 RenderAssetCache::loading() const noexcept
{
    return m_impl->loading();
}

RenderAssetCacheStatistics RenderAssetCache::statistics() const noexcept
{
    RenderAssetCacheStatistics statistics;
    const auto count = [&statistics](const auto& entries, u32& ready) {
        for (const auto& [key, entry] : entries)
        {
            ready += entry.status == Status::Ready ? 1u : 0u;
            statistics.failed += entry.status == Status::Failed ? 1u : 0u;
        }
    };
    count(m_impl->models, statistics.models);
    count(m_impl->meshes, statistics.meshes);
    count(m_impl->materials, statistics.materials);
    count(m_impl->shaders, statistics.shaders);
    count(m_impl->textures, statistics.textures);
    count(m_impl->environments, statistics.environments);
    count(m_impl->probes, statistics.probes);
    statistics.loading = m_impl->loading();
    statistics.reloads = m_impl->reloadsDone;
    statistics.evicted = m_impl->evicted;
    statistics.bakeCacheHits = m_impl->bakeCacheHits;
    statistics.bakes = m_impl->bakes;
    for (const auto& [key, texture] : m_impl->textures)
    {
        statistics.streamedTextures +=
            texture.status == Status::Ready && m_impl->resources->textureFirstMip(texture.handle) > 0 ? 1u
                                                                                                      : 0u;
    }
    statistics.textureRaises = m_impl->textureRaises;
    statistics.textureDrops = m_impl->textureDrops;
    return statistics;
}

u32 RenderAssetCache::references(AssetId asset) const noexcept
{
    u32 references = 0;
    if (const auto mesh = m_impl->meshes.find(asset.value); mesh != m_impl->meshes.end())
    {
        references += mesh->second.references;
    }
    if (const auto material = m_impl->materials.find(asset.value); material != m_impl->materials.end())
    {
        references += material->second.references;
    }
    for (const auto& [key, environment] : m_impl->environments)
    {
        references += environment.asset == asset ? environment.references : 0;
    }
    if (const auto probe = m_impl->probes.find(probeKey(asset)); probe != m_impl->probes.end())
    {
        references += probe->second.references;
    }
    return references;
}

std::string_view RenderAssetCache::error(AssetId asset) const noexcept
{
    const auto found = m_impl->errors.find(asset.value);
    return found != m_impl->errors.end() ? std::string_view(found->second) : std::string_view{};
}

u64 renderSourceKey(const MeshRenderer& renderer) noexcept
{
    u64 key = hashCombine(renderer.mesh.id.value, renderer.material.id.value);
    key = hashCombine(key, (u64{renderer.submesh} << 32) | renderer.layers);
    key = hashCombine(key, (renderer.castShadows ? 1u : 0u) | (renderer.visible ? 2u : 0u));
    key = hashCombine(key, std::bit_cast<u32>(renderer.lodBias));
    key = hashCombine(key, renderer.decalLayers);
    key = hashCombine(key, static_cast<u64>(renderer.shadowMobility));
    return key == 0 ? 1 : key;
}

u64 renderSourceKey(const Decal& decal) noexcept
{
    const u64 key = hashCombine(decal.material.id.value, 0x6465'6361'6cull);
    return key == 0 ? 1 : key;
}

struct RenderAssetResolver::Impl
{
    explicit Impl(RenderAssetCache& assetCache)
        : owner(&assetCache)
        , cache(&assetCache.impl())
    {
    }

    ~Impl()
    {
        for (const u64 key : heldMeshes)
        {
            --cache->meshes.at(key).references;
        }
        for (const u64 key : heldMaterials)
        {
            --cache->materials.at(key).references;
        }
        for (const u64 key : heldEnvironments)
        {
            --cache->environments.at(key).references;
        }
        for (const u64 key : heldTextures)
        {
            --cache->textures.at(key).references;
        }
        for (const u64 key : heldPoolMaterials)
        {
            --cache->materials.at(key).references;
        }
        for (const u64 key : heldProbes)
        {
            --cache->probes.at(key).references;
        }
        for (const auto& [key, tile] : terrainTiles)
        {
            releaseTerrainTile(tile);
        }
        for (auto& [key, set] : terrainLayerSets)
        {
            releaseTerrainLayerSet(set);
        }
        for (const auto& [key, overview] : terrainOverviews)
        {
            releaseTerrainOverview(overview);
        }
        for (auto& [key, texels] : terrainTexelJobs)
        {
            cache->streamer->jobs().wait(texels->done);
        }
    }

    void releaseTerrainTile(const TerrainTileEntry& tile) const
    {
        cache->resources->releaseMaterial(tile.material);
        cache->resources->releaseTexture(tile.heights);
        cache->resources->releaseTexture(tile.holes);
        for (const TextureHandle weights : tile.weights)
        {
            cache->resources->releaseTexture(weights);
        }
    }

    void releaseTerrainLayerSet(TerrainLayerSet& set) const
    {
        if (set.packing)
        {
            cache->streamer->jobs().wait(set.packing->done);
        }
        for (const TextureHandle array : set.arrays)
        {
            cache->resources->releaseTexture(array);
        }
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    static void hold(std::unordered_set<u64>& held, u64 key, u32& references)
    {
        if (held.insert(key).second)
        {
            ++references;
        }
    }

    // Brings @p target up to date with @p renderer, or leaves it unchanged while assets load.
    void resolve(const MeshRenderer& renderer, RenderMesh& target)
    {
        const u64 key = renderSourceKey(renderer);
        bool failed = false;
        MeshHandle mesh;
        MaterialHandle material = cache->resources->defaultMaterial();
        if (renderer.mesh)
        {
            MeshEntry& meshEntry = cache->requestMesh(renderer.mesh.id);
            hold(heldMeshes, renderer.mesh.id.value, meshEntry.references);
            if (meshEntry.status == Status::Loading)
            {
                ++statistics.pending;
                return;
            }
            failed = meshEntry.status == Status::Failed;
            mesh = meshEntry.mesh;
            if (!failed && renderer.submesh < meshEntry.materials.size())
            {
                material = meshEntry.materials[renderer.submesh];
            }
        }
        if (renderer.material)
        {
            MaterialEntry& materialEntry = cache->requestMaterial(renderer.material.id);
            hold(heldMaterials, renderer.material.id.value, materialEntry.references);
            if (materialEntry.status == Status::Loading)
            {
                ++statistics.pending;
                return;
            }
            failed = failed || materialEntry.status == Status::Failed;
            material = materialEntry.status == Status::Ready ? materialEntry.handle
                                                             : cache->resources->defaultMaterial();
        }
        target.mesh = mesh;
        target.submesh = renderer.submesh;
        target.material = material;
        target.layers = renderer.layers;
        target.flags = (renderer.visible ? RenderMesh::kVisible : 0u) |
                       (renderer.castShadows ? RenderMesh::kCastShadows : 0u) |
                       (renderer.shadowMobility == ShadowMobility::Still ? RenderMesh::kShadowStill : 0u) |
                       (renderer.shadowMobility == ShadowMobility::Moving ? RenderMesh::kShadowMoving : 0u);
        target.sourceKey = key;
        target.lodBias = std::isfinite(renderer.lodBias) ? std::max(renderer.lodBias, 0.0f) : 1.0f;
        target.decalLayers = renderer.decalLayers & kAllDecalLayers;
        ++statistics.resolved;
        statistics.failures += failed ? 1u : 0u;
    }

    void updateMeshes(World& world, JobSystem* jobs, bool everything)
    {
        // Structural changes first: RenderMesh for new renderers, none for removed ones.
        scratch.clear();
        world.query<const MeshRenderer>().without<RenderMesh, Inactive>().each(
            [this](Entity entity, const MeshRenderer&) { scratch.push_back(entity); });
        for (const Entity entity : scratch)
        {
            world.emplace<RenderMesh>(entity, RenderMesh{});
        }
        scratch.clear();
        world.query<const RenderMesh>().without<MeshRenderer>().each(
            [this](Entity entity, const RenderMesh& mesh) {
                if (mesh.sourceKey != 0)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.remove<RenderMesh>(entity);
        }

        // Find the renderers whose source changed (in parallel), then resolve them.
        auto query = world.query<const MeshRenderer, const RenderMesh>().without<Inactive>();
        const u32 count = query.count();
        if (count > mismatchCapacity)
        {
            mismatches = std::make_unique<Entity[]>(count);
            mismatchCapacity = count;
        }
        std::atomic<u32> found{0};
        Entity* const out = mismatches.get();
        const auto compare = [out, &found, everything](Entity entity, const MeshRenderer& renderer,
                                                       const RenderMesh& mesh) {
            if (everything || renderSourceKey(renderer) != mesh.sourceKey)
            {
                out[found.fetch_add(1, std::memory_order_relaxed)] = entity;
            }
        };
        if (jobs != nullptr)
        {
            query.parallelEach(*jobs, compare);
        }
        else
        {
            query.each(compare);
        }
        const u32 mismatchCount = found.load(std::memory_order_relaxed);
        for (u32 i = 0; i < mismatchCount; ++i)
        {
            const Entity entity = mismatches[i];
            resolve(world.get<MeshRenderer>(entity), world.get<RenderMesh>(entity));
        }
    }

    void updateSkies(World& world, bool everything)
    {
        scratch.clear();
        world.query<const SkyLight>().without<RenderSky, Inactive>().each(
            [this](Entity entity, const SkyLight& sky) {
                if (sky.environment)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.emplace<RenderSky>(entity, RenderSky{});
        }
        scratch.clear();
        world.query<const RenderSky>().without<SkyLight>().each([this](Entity entity, const RenderSky& sky) {
            if (sky.sourceKey != 0)
            {
                scratch.push_back(entity);
            }
        });
        world.query<const SkyLight, RenderSky>().without<Inactive>().each(
            [this, &world, everything](Entity entity, const SkyLight& sky, RenderSky& target) {
                if (!sky.environment)
                {
                    if (target.sourceKey != 0)
                    {
                        scratch.push_back(entity); // the environment was cleared: the RenderSky was ours
                    }
                    return;
                }
                const ProceduralSky* procedural = world.tryGet<ProceduralSky>(entity);
                const u64 key = skyKey(sky.environment.id, procedural);
                if (key == target.sourceKey && !everything)
                {
                    return;
                }
                const auto [cacheKey, environment] =
                    cache->requestEnvironment(sky.environment.id, procedural);
                hold(heldEnvironments, cacheKey, environment->references);
                if (environment->status == Status::Loading)
                {
                    ++statistics.pending;
                    return;
                }
                target.environment =
                    environment->status == Status::Ready ? environment->handle : EnvironmentHandle{};
                target.sourceKey = key;
                ++statistics.resolved;
                statistics.failures += environment->status == Status::Failed ? 1u : 0u;
            });
        for (const Entity entity : scratch)
        {
            world.remove<RenderSky>(entity);
        }
    }

    // Keeps the RenderParticles of emitters with a sprite texture in step with it, as updateSkies() does.
    void updateParticles(World& world, bool everything)
    {
        scratch.clear();
        world.query<const ParticleEmitter>().without<RenderParticles, Inactive>().each(
            [this](Entity entity, const ParticleEmitter& emitter) {
                if (emitter.texture)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.emplace<RenderParticles>(entity, RenderParticles{});
        }
        scratch.clear();
        world.query<const RenderParticles>().without<ParticleEmitter>().each(
            [this](Entity entity, const RenderParticles&) { scratch.push_back(entity); });
        world.query<const ParticleEmitter, RenderParticles>().without<Inactive>().each(
            [this, everything](Entity entity, const ParticleEmitter& emitter, RenderParticles& target) {
                if (!emitter.texture)
                {
                    scratch.push_back(entity);
                    return;
                }
                const u64 key = particleTextureKey(emitter.texture.id);
                if (key == target.sourceKey && !everything)
                {
                    return;
                }
                const u64 cacheKey = cache->requestTexture(emitter.texture.id, true);
                TextureEntry& texture = cache->textures.at(cacheKey);
                hold(heldTextures, cacheKey, texture.references);
                if (texture.status == Status::Loading)
                {
                    ++statistics.pending;
                    return;
                }
                target.texture = texture.status == Status::Ready ? texture.handle : TextureHandle{};
                target.sourceKey = key;
                ++statistics.resolved;
                statistics.failures += texture.status == Status::Failed ? 1u : 0u;
            });
        for (const Entity entity : scratch)
        {
            world.remove<RenderParticles>(entity);
        }
    }

    // Keeps the RenderGrass of Grass with a mesh in step with it, as updateMeshes() does for MeshRenderers.
    void updateGrass(World& world, bool everything)
    {
        scratch.clear();
        world.query<const Grass>().without<RenderGrass, Inactive>().each(
            [this](Entity entity, const Grass& grass) {
                if (grass.mesh)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.emplace<RenderGrass>(entity, RenderGrass{});
        }
        scratch.clear();
        world.query<const RenderGrass>().without<Grass>().each(
            [this](Entity entity, const RenderGrass& tuft) {
                if (tuft.sourceKey != 0)
                {
                    scratch.push_back(entity);
                }
            });
        world.query<const Grass, RenderGrass>().without<Inactive>().each(
            [this, everything](Entity entity, const Grass& grass, RenderGrass& target) {
                if (!grass.mesh)
                {
                    if (target.sourceKey != 0)
                    {
                        scratch.push_back(entity); // the mesh was cleared: the RenderGrass was ours
                    }
                    return;
                }
                MeshRenderer renderer;
                renderer.mesh = grass.mesh;
                renderer.material = grass.material;
                if (renderSourceKey(renderer) == target.sourceKey && !everything)
                {
                    return;
                }
                RenderMesh tuft;
                resolve(renderer, tuft);
                if (tuft.sourceKey != 0)
                {
                    target = RenderGrass{tuft.mesh, tuft.material, tuft.sourceKey};
                }
            });
        for (const Entity entity : scratch)
        {
            world.remove<RenderGrass>(entity);
        }
    }

    // Keeps the RenderLensDirt of PostEffects with a lens dirt texture in step with it, as updateSkies()
    // does: a texture that failed to load (logged once by the cache) leaves no dirt.
    void updateLensDirt(World& world, bool everything)
    {
        scratch.clear();
        world.query<const PostEffects>().without<RenderLensDirt, Inactive>().each(
            [this](Entity entity, const PostEffects& effects) {
                if (effects.lensDirt)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.emplace<RenderLensDirt>(entity, RenderLensDirt{});
        }
        scratch.clear();
        world.query<const RenderLensDirt>().without<PostEffects>().each(
            [this](Entity entity, const RenderLensDirt& dirt) {
                if (dirt.sourceKey != 0)
                {
                    scratch.push_back(entity);
                }
            });
        world.query<const PostEffects, RenderLensDirt>().without<Inactive>().each(
            [this, everything](Entity entity, const PostEffects& effects, RenderLensDirt& target) {
                if (!effects.lensDirt)
                {
                    if (target.sourceKey != 0)
                    {
                        scratch.push_back(entity); // the texture was cleared: the RenderLensDirt was ours
                    }
                    return;
                }
                const u64 key = particleTextureKey(effects.lensDirt.id);
                if (key == target.sourceKey && !everything)
                {
                    return;
                }
                const u64 cacheKey = cache->requestTexture(effects.lensDirt.id, true);
                TextureEntry& texture = cache->textures.at(cacheKey);
                hold(heldTextures, cacheKey, texture.references);
                if (texture.status == Status::Loading)
                {
                    ++statistics.pending;
                    return;
                }
                target.texture = texture.status == Status::Ready ? texture.handle : TextureHandle{};
                target.sourceKey = key;
                ++statistics.resolved;
                statistics.failures += texture.status == Status::Failed ? 1u : 0u;
            });
        for (const Entity entity : scratch)
        {
            world.remove<RenderLensDirt>(entity);
        }
    }

    // Keeps the RenderReflectionProbe of probes and the RenderIrradianceVolume of volumes with baked data in
    // step with it, as updateSkies() does: data that failed to load (logged once by the cache) leaves a probe
    // to be captured and a volume dark.
    void updateProbes(World& world, bool everything)
    {
        updateProbeData<ReflectionProbe, RenderReflectionProbe>(world, everything);
        updateProbeData<IrradianceVolume, RenderIrradianceVolume>(world, everything);
        updateAlternateProbeData(world, everything);
    }

    // The second state of the volumes whose data updateProbeData() resolves
    // (IrradianceVolume::alternateData).
    void updateAlternateProbeData(World& world, bool everything)
    {
        world.query<const IrradianceVolume, RenderIrradianceVolume>().without<Inactive>().each(
            [this, everything](const IrradianceVolume& volume, RenderIrradianceVolume& target) {
                if (!volume.alternateData)
                {
                    if (target.alternateSourceKey != 0)
                    {
                        target.alternate = nullptr;
                        target.alternateSourceKey = 0;
                    }
                    return;
                }
                const u64 key = probeKey(volume.alternateData.id);
                if (key == target.alternateSourceKey && !everything)
                {
                    return;
                }
                ProbeEntry& entry = cache->requestProbes(volume.alternateData.id);
                hold(heldProbes, key, entry.references);
                if (entry.status == Status::Loading)
                {
                    ++statistics.pending;
                    return;
                }
                target.alternate = entry.status == Status::Ready ? entry.data : nullptr;
                target.alternateSourceKey = key;
                ++statistics.resolved;
                statistics.failures += entry.status == Status::Failed ? 1u : 0u;
            });
    }

    template <class Saved, class Runtime>
    void updateProbeData(World& world, bool everything)
    {
        scratch.clear();
        world.query<const Saved>().template without<Runtime, Inactive>().each(
            [this](Entity entity, const Saved& probe) {
                if (probe.data)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.emplace<Runtime>(entity, Runtime{});
        }
        scratch.clear();
        world.query<const Runtime>().template without<Saved>().each(
            [this](Entity entity, const Runtime& baked) {
                if (baked.sourceKey != 0)
                {
                    scratch.push_back(entity);
                }
            });
        world.query<const Saved, Runtime>().template without<Inactive>().each(
            [this, everything](Entity entity, const Saved& probe, Runtime& target) {
                if (!probe.data)
                {
                    if (target.sourceKey != 0)
                    {
                        scratch.push_back(entity); // the data was cleared: the runtime Component was ours
                    }
                    return;
                }
                const u64 key = probeKey(probe.data.id);
                if (key == target.sourceKey && !everything)
                {
                    return;
                }
                ProbeEntry& entry = cache->requestProbes(probe.data.id);
                hold(heldProbes, key, entry.references);
                if (entry.status == Status::Loading)
                {
                    ++statistics.pending;
                    return;
                }
                target.data = entry.status == Status::Ready ? entry.data : nullptr;
                target.sourceKey = key;
                ++statistics.resolved;
                statistics.failures += entry.status == Status::Failed ? 1u : 0u;
            });
        for (const Entity entity : scratch)
        {
            world.remove<Runtime>(entity);
        }
    }

    // Requests the files of the streamed tiles that wait for one, nearest first, keeping at most
    // kTerrainLoadsInFlight terrain files loading.
    void startTerrainLoads(World& world)
    {
        if (terrainLoadRequests.empty())
        {
            return;
        }
        u32 loading = 0;
        for (const auto& [key, file] : terrainFiles)
        {
            loading += file.status == Status::Loading ? 1u : 0u;
        }
        std::sort(terrainLoadRequests.begin(), terrainLoadRequests.end(),
                  [](const TerrainLoadRequest& a, const TerrainLoadRequest& b) {
                      return a.order < b.order || (a.order == b.order && a.entity.index < b.entity.index);
                  });
        for (const TerrainLoadRequest& request : terrainLoadRequests)
        {
            if (loading >= kTerrainLoadsInFlight)
            {
                break;
            }
            const AssetRef& data = world.get<TerrainTile>(request.entity).data;
            if (terrainFiles.contains(data.id.value))
            {
                continue; // another tile of the same file asked first
            }
            TerrainFileEntry& file = requestTerrainFile(data);
            file.used = true;
            loading += file.status == Status::Loading ? 1u : 0u;
        }
    }

    // Gives every streamed Terrain a RenderTerrainOverview and takes it from the others; frees the overviews
    // no Terrain uses.
    void updateOverviews(World& world, bool everything)
    {
        scratch.clear();
        world.query<const RenderTerrainOverview>().each([this](Entity entity, const RenderTerrainOverview&) {
            if (std::ranges::none_of(terrainFirstTiles, [entity](const TerrainFirstTile& first) {
                    return first.terrain == entity;
                }))
            {
                scratch.push_back(entity);
            }
        });
        for (const Entity entity : scratch)
        {
            world.remove<RenderTerrainOverview>(entity);
        }
        for (auto& [key, overview] : terrainOverviews)
        {
            overview.used = false;
        }
        for (const TerrainFirstTile& first : terrainFirstTiles)
        {
            if (!world.has<RenderTerrainOverview>(first.terrain))
            {
                world.emplace<RenderTerrainOverview>(first.terrain, RenderTerrainOverview{});
            }
            resolveOverview(world, first, everything);
        }
        std::erase_if(terrainOverviews, [this](const auto& item) {
            if (item.second.used)
            {
                return false;
            }
            releaseTerrainOverview(item.second);
            return true;
        });
    }

    // The decoded `.terrain` file @p data, loaded on the first call.
    TerrainFileEntry& requestTerrainFile(const AssetRef& data)
    {
        const auto [found, inserted] = terrainFiles.try_emplace(data.id.value);
        TerrainFileEntry& entry = found->second;
        if (inserted)
        {
            const std::string_view path = data.path();
            if (!path.ends_with(kTerrainDataExtension) || isOnBuiltinMount(path))
            {
                entry.status = Status::Failed;
                ILL_LOG_WARN("Render", "cannot draw terrain tile '{}': not a .terrain file", path);
            }
            else
            {
                entry.load =
                    cache->streamer->loadFile<TerrainTileData>(path, kTerrainDataDecoder, terrainDecoder());
            }
        }
        if (entry.status == Status::Loading && entry.load.state() != AssetState::Loading)
        {
            if (const TerrainTileData* tile = entry.load.get())
            {
                entry.data = std::make_shared<const TerrainTileData>(*tile);
                entry.status = Status::Ready;
            }
            else
            {
                entry.status = Status::Failed;
                ILL_LOG_WARN("Render", "cannot draw terrain tile '{}': {}", data.path(), entry.load.error());
            }
            entry.load = {};
        }
        return entry;
    }

    // The material description tiles of @p terrain copy (with their height texture), or std::nullopt while
    // its material loads. A material that failed or is not of a [Terrain] shader gives the built-in terrain
    // shader.
    std::optional<MaterialDesc> terrainMaterial(const Terrain& terrain, bool& failed)
    {
        MaterialDesc desc;
        desc.shader = cache->resources->terrainShader();
        if (!terrain.material)
        {
            return desc;
        }
        MaterialEntry& entry = cache->requestMaterial(terrain.material.id);
        hold(heldMaterials, terrain.material.id.value, entry.references);
        if (entry.status == Status::Loading)
        {
            return std::nullopt;
        }
        const ShaderAsset* layout =
            entry.status == Status::Ready
                ? cache->resources->shaderLayout(cache->resources->materialShader(entry.handle))
                : nullptr;
        if (entry.fromFile && layout != nullptr && layout->terrain)
        {
            desc = entry.desc;
            std::erase_if(desc.shaderTextures, [](const ShaderTextureValue& texture) {
                return texture.name == kTerrainHeightsTexture || texture.name == kTerrainHolesTexture ||
                       std::ranges::find(kTerrainLayerWeightTextures, texture.name) !=
                           kTerrainLayerWeightTextures.end() ||
                       std::ranges::find(kTerrainLayerTextureArrays, texture.name) !=
                           kTerrainLayerTextureArrays.end();
            });
            std::erase_if(desc.shaderParameters, [](const ShaderParameterValue& parameter) {
                return parameter.name == kTerrainLayerCountParameter ||
                       parameter.name == kTerrainResolutionParameter ||
                       std::ranges::find(kTerrainLayerParameters, parameter.name) !=
                           kTerrainLayerParameters.end();
            });
            return desc;
        }
        failed = true;
        ILL_LOG_WARN("Render",
                     "terrain material '{}' is not a .material file of a [Terrain] shader; the terrain "
                     "draws with builtin:/shader/terrain",
                     terrain.material.path());
        return desc;
    }

    // The layer arrays of @p terrain, loaded and packed over the calls that follow the first: their
    // materials, then their images, then a background Job packs them. nullptr for a terrain without layers.
    TerrainLayerSet* requestTerrainLayers(const Terrain& terrain)
    {
        const u64 key = terrainLayerSetKey(terrain.surfaceLayers);
        if (key == 0)
        {
            return nullptr;
        }
        const auto [found, inserted] = terrainLayerSets.try_emplace(key);
        TerrainLayerSet& set = found->second;
        set.used = true;
        const usize count = std::min<usize>(terrain.surfaceLayers.size(), kMaxTerrainLayers);
        if (inserted)
        {
            set.layers.resize(count);
            for (usize i = 0; i < count; ++i)
            {
                const AssetRef& material = terrain.surfaceLayers[i].material;
                if (material && material.path().ends_with(kMaterialAssetExtension))
                {
                    set.layers[i].file = cache->streamer->loadFile<MaterialAsset>(
                        material.path(), kMaterialDecoderName, materialAssetDecoder());
                }
                else if (material)
                {
                    ILL_LOG_WARN("Render", "terrain layer '{}' is not a .material file; it draws white",
                                 material.path());
                }
            }
        }
        if (set.status != Status::Loading)
        {
            return &set;
        }
        if (!set.imagesRequested)
        {
            for (usize i = 0; i < count; ++i)
            {
                TerrainLayerLoad& layer = set.layers[i];
                if (layer.file.state() == AssetState::Loading)
                {
                    return &set;
                }
            }
            for (usize i = 0; i < count; ++i)
            {
                TerrainLayerLoad& layer = set.layers[i];
                if (const MaterialAsset* asset = layer.file.get())
                {
                    layer.material = *asset;
                    if (layer.material.shader)
                    {
                        ILL_LOG_WARN("Render",
                                     "terrain layer '{}' names a shader; layers take only the textures and "
                                     "factors of the standard shader",
                                     terrain.surfaceLayers[i].material.path());
                    }
                }
                else if (terrain.surfaceLayers[i].material.path().ends_with(kMaterialAssetExtension))
                {
                    ILL_LOG_WARN("Render", "terrain layer '{}' cannot be read: {}",
                                 terrain.surfaceLayers[i].material.path(), layer.file.error());
                }
                layer.file = {};
                const std::array<MaterialTextureUse, 5> uses = materialTextureUses(layer.material.textures);
                // baseColor, metallicRoughness, normal, occlusion (materialTextureUses() order) as the packer
                // reads them, uncompressed so that they are compressed once.
                constexpr std::array<usize, 4> kUse = {0, 2, 1, 3};
                for (usize image = 0; image < kUse.size(); ++image)
                {
                    const MaterialTextureUse& use = uses[kUse[image]];
                    if (use.texture)
                    {
                        layer.images[image] = cache->streamer->loadImage(
                            use.texture.path(), {.srgb = use.srgb, .compression = TextureCompression::None});
                    }
                }
            }
            set.imagesRequested = true;
        }
        if (!set.packing)
        {
            for (const TerrainLayerLoad& layer : set.layers)
            {
                for (const AssetHandle<Image>& image : layer.images)
                {
                    if (image.state() == AssetState::Loading)
                    {
                        return &set;
                    }
                }
            }
            set.packing = std::make_unique<TerrainLayerPacking>();
            for (usize i = 0; i < count; ++i)
            {
                const TerrainLayerLoad& layer = set.layers[i];
                const MaterialData& data = layer.material.material;
                set.packing->sources.push_back(
                    TerrainLayerSource{.baseColor = layer.images[0].get(),
                                       .normal = layer.images[1].get(),
                                       .metallicRoughness = layer.images[2].get(),
                                       .occlusion = layer.images[3].get(),
                                       .baseColorFactor = data.baseColorFactor,
                                       .metallicFactor = data.metallicFactor,
                                       .roughnessFactor = data.roughnessFactor,
                                       .occlusionStrength = data.occlusionStrength});
                set.normalScale[i] = data.normalScale;
            }
            TerrainLayerPacking* work = set.packing.get();
            JobSystem& jobs = cache->streamer->jobs();
            jobs.submitBackground(
                [work, pool = &jobs] {
                    work->arrays = packTerrainLayers(work->sources, kTerrainLayerMaxSize, true, pool);
                },
                &work->done);
        }
        if (!set.packing->done.isDone())
        {
            return &set;
        }
        const TerrainLayerArrays& arrays = set.packing->arrays;
        set.arrays = {cache->resources->createTextureArray(arrays.baseColor, "Terrain layers (base colour)"),
                      cache->resources->createTextureArray(arrays.normal, "Terrain layers (normal)"),
                      cache->resources->createTextureArray(arrays.orm, "Terrain layers (ORM)")};
        set.status = std::ranges::all_of(set.arrays, [](TextureHandle array) { return array.index != 0; })
                         ? Status::Ready
                         : Status::Failed;
        set.packing.reset();
        for (TerrainLayerLoad& layer : set.layers)
        {
            layer.images = {};
        }
        return &set;
    }

    // Waits for the layer arrays being packed (waitIdle()).
    void waitTerrainLayers()
    {
        for (auto& [key, set] : terrainLayerSets)
        {
            if (set.packing)
            {
                cache->streamer->jobs().wait(set.packing->done);
            }
        }
    }

    // The material of a tile (or an overview) with the textures of @p entry: @p base with the heights, holes,
    // layer weights and the painted layers of @p terrain.
    static MaterialDesc terrainTileMaterial(const MaterialDesc& base, const Terrain& terrain,
                                            const TerrainLayerSet* layers, const TerrainTileEntry& entry,
                                            u32 resolution)
    {
        MaterialDesc desc = base;
        // Only tiles with holes take the masked pipelines; the others keep the opaque ones and early depth.
        desc.parameters.alphaMode = entry.holes.index != 0 ? AlphaMode::Mask : AlphaMode::Opaque;
        desc.shaderTextures.push_back(ShaderTextureValue{std::string(kTerrainHeightsTexture), entry.heights});
        if (entry.holes.index != 0)
        {
            desc.shaderTextures.push_back(ShaderTextureValue{std::string(kTerrainHolesTexture), entry.holes});
        }
        for (usize map = 0; map < kTerrainLayerWeightMaps; ++map)
        {
            desc.shaderTextures.push_back(
                ShaderTextureValue{std::string(kTerrainLayerWeightTextures[map]), entry.weights[map]});
        }
        const bool painted = layers != nullptr && layers->status == Status::Ready;
        const usize layerCount =
            painted ? std::min<usize>(terrain.surfaceLayers.size(), kMaxTerrainLayers) : 0;
        desc.shaderParameters.push_back(
            ShaderParameterValue{std::string(kTerrainResolutionParameter), {static_cast<f32>(resolution)}});
        desc.shaderParameters.push_back(
            ShaderParameterValue{std::string(kTerrainLayerCountParameter), {static_cast<f32>(layerCount)}});
        for (usize i = 0; i < layerCount; ++i)
        {
            const TerrainLayer& layer = terrain.surfaceLayers[i];
            const f32 slope = std::clamp(layer.triplanarSlope, 0.0f, kHalfPi);
            desc.shaderParameters.push_back(ShaderParameterValue{std::string(kTerrainLayerParameters[i]),
                                                                 {std::max(layer.tiling, 0.01f),
                                                                  slope >= kHalfPi ? -1.0f : std::cos(slope),
                                                                  layers->normalScale[i], 0.0f}});
        }
        for (usize array = 0; array < kTerrainLayerTextureArrays.size() && painted; ++array)
        {
            desc.shaderTextures.push_back(
                ShaderTextureValue{std::string(kTerrainLayerTextureArrays[array]), layers->arrays[array]});
        }
        desc.receiveDecals = terrain.decalLayers != 0;
        return desc;
    }

    // Remembers @p tile as the first tile of the streamed @p terrain when it comes before the one noted.
    void noteFirstTile(Entity terrain, Entity tile, u32 order)
    {
        for (TerrainFirstTile& first : terrainFirstTiles)
        {
            if (first.terrain == terrain)
            {
                if (order < first.order)
                {
                    first.tile = tile;
                    first.order = order;
                }
                return;
            }
        }
        terrainFirstTiles.push_back(TerrainFirstTile{terrain, tile, order});
    }

    // Brings @p target up to date with the TerrainTile of @p entity, as resolve() does for renderers.
    void resolve(World& world, Entity entity, const TerrainTile& tile, RenderTerrainTile& target,
                 bool everything)
    {
        const Hierarchy* hierarchy = world.tryGet<Hierarchy>(entity);
        const Terrain* terrain = hierarchy != nullptr && world.isAlive(hierarchy->parent)
                                     ? world.tryGet<Terrain>(hierarchy->parent)
                                     : nullptr;
        const TerrainTileStreaming* streaming = world.tryGet<TerrainTileStreaming>(entity);
        if (streaming != nullptr && terrain != nullptr)
        {
            noteFirstTile(hierarchy->parent, entity, hierarchy->order);
        }
        if (terrain == nullptr || !tile.data || (streaming != nullptr && !streaming->resident))
        {
            if (target.sourceKey != 0)
            {
                target = RenderTerrainTile{};
            }
            return;
        }
        const u64 key = terrainTileKey(tile.data.id, terrain->material.id, *terrain);
        if (const auto found = terrainTiles.find(key); found != terrainTiles.end())
        {
            found->second.used = true;
        }
        const auto existing = terrainFiles.find(tile.data.id.value);
        if (existing != terrainFiles.end())
        {
            existing->second.used = true;
        }
        if (key == target.sourceKey && !everything)
        {
            return;
        }
        // Streamed tiles start their loads nearest first, a few at a time (updateTerrain()).
        if (streaming != nullptr && existing == terrainFiles.end())
        {
            terrainLoadRequests.push_back(TerrainLoadRequest{streaming->order, entity});
            ++statistics.pending;
            return;
        }
        TerrainFileEntry& file = requestTerrainFile(tile.data);
        file.used = true;
        bool failed = false;
        const std::optional<MaterialDesc> material = terrainMaterial(*terrain, failed);
        const TerrainLayerSet* layers = requestTerrainLayers(*terrain);
        if (file.status == Status::Loading || !material ||
            (layers != nullptr && layers->status == Status::Loading))
        {
            ++statistics.pending;
            return;
        }
        if (layers != nullptr && layers->status == Status::Failed)
        {
            failed = true;
        }
        RenderTerrainTile resolved;
        resolved.sourceKey = key;
        if (file.status == Status::Ready && file.data->resolution != terrain->resolution)
        {
            ILL_LOG_WARN("Render",
                         "terrain tile '{}' has {} samples per edge, its Terrain {}; it is not drawn",
                         tile.data.path(), file.data->resolution, terrain->resolution);
            failed = true;
        }
        else if (file.status == Status::Ready)
        {
            // A streamed tile's texels are made on a background Job and its textures within the frame's
            // upload budget.
            TerrainTexels* texels = nullptr;
            if (streaming != nullptr && !terrainTiles.contains(key))
            {
                auto [job, started] = terrainTexelJobs.try_emplace(key);
                if (started)
                {
                    job->second = std::make_unique<TerrainTexels>();
                    TerrainTexels* work = job->second.get();
                    work->data = file.data;
                    work->tileSize = terrain->tileSize;
                    cache->streamer->jobs().submitBackground([work] { makeTerrainTexels(*work); },
                                                             &work->done);
                }
                job->second->used = true;
                if (!job->second->done.isDone() || terrainUploadsLeft == 0)
                {
                    ++statistics.pending;
                    return;
                }
                texels = job->second.get();
            }
            auto [found, inserted] = terrainTiles.try_emplace(key);
            TerrainTileEntry& entry = found->second;
            if (inserted)
            {
                TerrainTexels made;
                if (texels == nullptr)
                {
                    made.data = file.data;
                    made.tileSize = terrain->tileSize;
                    makeTerrainTexels(made);
                    texels = &made;
                }
                else
                {
                    --terrainUploadsLeft;
                }
                entry.heights = cache->resources->createTexture(texels->heights, "Terrain heights");
                entry.file = tile.data.id;
                entry.terrainMaterial = terrain->material.id;
                if (!texels->holes.data.empty())
                {
                    entry.holes = cache->resources->createTexture(texels->holes, "Terrain holes");
                }
                for (usize map = 0; map < kTerrainLayerWeightMaps; ++map)
                {
                    if (!texels->weights[map].data.empty())
                    {
                        entry.weights[map] =
                            cache->resources->createTexture(texels->weights[map], "Terrain layer weights");
                    }
                }
                terrainTexelJobs.erase(key);
            }
            const MaterialDesc desc =
                terrainTileMaterial(*material, *terrain, layers, entry, file.data->resolution);
            if (entry.material.index == 0)
            {
                entry.material = cache->resources->createMaterial(desc);
            }
            else
            {
                cache->resources->updateMaterial(entry.material, desc);
            }
            entry.used = true;
            resolved.data = file.data;
            resolved.heights = entry.heights;
            resolved.material = entry.material;
        }
        else
        {
            failed = true;
        }
        target = std::move(resolved);
        ++statistics.resolved;
        statistics.failures += failed ? 1u : 0u;
    }

    // The overview of the streamed Terrain of @p first, read from the first tile's file, into the Terrain's
    // RenderTerrainOverview.
    void resolveOverview(World& world, const TerrainFirstTile& first, bool everything)
    {
        const Terrain* terrain = world.tryGet<Terrain>(first.terrain);
        const TerrainTile* tile = world.tryGet<TerrainTile>(first.tile);
        RenderTerrainOverview* target = world.tryGet<RenderTerrainOverview>(first.terrain);
        if (terrain == nullptr || tile == nullptr || !tile->data || target == nullptr)
        {
            return;
        }
        const u64 key =
            hashCombine(terrainTileKey(tile->data.id, terrain->material.id, *terrain), u64{0x4F565256});
        const auto [found, inserted] = terrainOverviews.try_emplace(key);
        TerrainOverviewEntry& entry = found->second;
        entry.used = true;
        if (inserted)
        {
            const std::string_view path = tile->data.path();
            if (!path.ends_with(kTerrainDataExtension) || isOnBuiltinMount(path))
            {
                entry.status = Status::Failed;
            }
            else
            {
                entry.load =
                    cache->streamer->loadFile<TerrainTileData>(path, kTerrainDataDecoder, terrainDecoder());
            }
        }
        if (entry.status == Status::Loading && entry.load && entry.load.state() != AssetState::Loading)
        {
            const TerrainTileData* data = entry.load.get();
            if (data != nullptr && data->overview.tiles != 0)
            {
                entry.data = std::make_shared<const TerrainTileData>(makeTerrainOverviewTile(data->overview));
                entry.originX = data->overview.originX;
                entry.originZ = data->overview.originZ;
                entry.tiles = data->overview.tiles;
            }
            else
            {
                entry.status = Status::Failed;
                ILL_LOG_WARN(
                    "Render",
                    "terrain tile '{}' holds no overview; tiles of its streamed Terrain draw nothing "
                    "while they are not loaded",
                    tile->data.path());
            }
            entry.load = {};
        }
        if (entry.status == Status::Failed)
        {
            if (target->sourceKey != 0)
            {
                *target = RenderTerrainOverview{};
            }
            return;
        }
        if (entry.data == nullptr)
        {
            ++statistics.pending;
            return;
        }
        if (entry.material.index == 0 || everything)
        {
            bool failed = false;
            const std::optional<MaterialDesc> material = terrainMaterial(*terrain, failed);
            const TerrainLayerSet* layers = requestTerrainLayers(*terrain);
            if (!material || (layers != nullptr && layers->status == Status::Loading))
            {
                ++statistics.pending;
                return;
            }
            if (entry.heights.index == 0)
            {
                Image image;
                image.format = ImageFormat::RGBA8;
                image.data =
                    makeTerrainHeightTexels(*entry.data, static_cast<f32>(entry.tiles) * terrain->tileSize);
                image.mips.push_back(ImageMip{.width = entry.data->resolution,
                                              .height = entry.data->resolution,
                                              .offset = 0,
                                              .size = image.data.size()});
                entry.heights = cache->resources->createTexture(image, "Terrain overview heights");
            }
            TerrainTileEntry textures;
            textures.heights = entry.heights;
            const MaterialDesc desc =
                terrainTileMaterial(*material, *terrain, layers, textures, entry.data->resolution);
            if (entry.material.index == 0)
            {
                entry.material = cache->resources->createMaterial(desc);
            }
            else
            {
                cache->resources->updateMaterial(entry.material, desc);
            }
            entry.status = Status::Ready;
        }
        const Vec3 corner = world.get<Transform>(first.tile).position;
        target->data = entry.data;
        target->heights = entry.heights;
        target->material = entry.material;
        target->corner = corner + Vec3(static_cast<f32>(entry.originX) * terrain->tileSize, 0.0f,
                                       static_cast<f32>(entry.originZ) * terrain->tileSize);
        target->size = static_cast<f32>(entry.tiles) * terrain->tileSize;
        target->sourceKey = key;
    }

    void releaseTerrainOverview(const TerrainOverviewEntry& overview) const
    {
        cache->resources->releaseMaterial(overview.material);
        cache->resources->releaseTexture(overview.heights);
    }

    // Keeps the RenderTerrainTile of every TerrainTile in step with it (streamed tiles only while resident,
    // loaded nearest first and uploaded within the frame's budget), the RenderTerrainOverview of every
    // streamed Terrain, and frees the GPU resources of tiles no longer drawn.
    void updateTerrain(World& world, bool everything)
    {
        scratch.clear();
        world.query<const TerrainTile>().without<RenderTerrainTile, Inactive>().each(
            [this](Entity entity, const TerrainTile&) { scratch.push_back(entity); });
        for (const Entity entity : scratch)
        {
            world.emplace<RenderTerrainTile>(entity, RenderTerrainTile{});
        }
        scratch.clear();
        world.query<const RenderTerrainTile>().without<TerrainTile>().each(
            [this](Entity entity, const RenderTerrainTile& tile) {
                if (tile.sourceKey != 0)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.remove<RenderTerrainTile>(entity);
        }
        if (terrainTiles.empty() && terrainFiles.empty() && terrainOverviews.empty() &&
            world.query<const TerrainTile>().count() == 0)
        {
            return;
        }
        for (auto& [key, tile] : terrainTiles)
        {
            tile.used = false;
        }
        for (auto& [key, file] : terrainFiles)
        {
            file.used = false;
        }
        terrainLoadRequests.clear();
        terrainFirstTiles.clear();
        terrainUploadsLeft = kTerrainUploadsPerUpdate;
        world.query<const TerrainTile, RenderTerrainTile>().without<Inactive>().each(
            [&](Entity entity, const TerrainTile& tile, RenderTerrainTile& target) {
                resolve(world, entity, tile, target, everything);
            });
        startTerrainLoads(world);
        world.query<const RenderTerrainTile>().each([&](Entity, const RenderTerrainTile& tile) {
            if (const auto found = terrainTiles.find(tile.sourceKey); found != terrainTiles.end())
            {
                found->second.used = true;
            }
        });
        std::erase_if(terrainTiles, [this](const auto& item) {
            if (item.second.used)
            {
                return false;
            }
            releaseTerrainTile(item.second);
            return true;
        });
        std::erase_if(terrainFiles, [](const auto& item) { return !item.second.used; });
        std::erase_if(terrainTexelJobs, [this](auto& item) {
            if (item.second->used)
            {
                item.second->used = false;
                return false;
            }
            cache->streamer->jobs().wait(item.second->done);
            return true;
        });
        updateOverviews(world, everything);
        for (auto& [key, set] : terrainLayerSets)
        {
            set.used = false;
        }
        world.query<const Terrain>().without<Inactive>().each([&](Entity, const Terrain& terrain) {
            if (const auto found = terrainLayerSets.find(terrainLayerSetKey(terrain.surfaceLayers));
                found != terrainLayerSets.end())
            {
                found->second.used = true;
            }
        });
        std::erase_if(terrainLayerSets, [this](auto& item) {
            if (item.second.used)
            {
                return false;
            }
            releaseTerrainLayerSet(item.second);
            return true;
        });
    }

    // Brings @p target up to date with @p decal, as resolve() does for renderers: a material that failed or
    // whose shader is not a decal shader leaves the decal without a material, which draws nothing.
    void resolve(const Decal& decal, RenderDecal& target)
    {
        const u64 key = renderSourceKey(decal);
        MaterialHandle material;
        bool failed = false;
        if (decal.material)
        {
            MaterialEntry& entry = cache->requestMaterial(decal.material.id);
            hold(heldMaterials, decal.material.id.value, entry.references);
            if (entry.status == Status::Loading)
            {
                ++statistics.pending;
                return;
            }
            failed = entry.status == Status::Failed;
            if (!failed)
            {
                const ShaderAsset* layout =
                    cache->resources->shaderLayout(cache->resources->materialShader(entry.handle));
                failed = layout == nullptr || layout->decalChannels == DecalChannels::None;
                if (failed)
                {
                    ILL_LOG_WARN("Render",
                                 "decal material '{}' does not use a decal shader; the decal draws nothing",
                                 decal.material.path());
                }
                else
                {
                    material = entry.handle;
                }
            }
        }
        target.material = material;
        target.sourceKey = key;
        ++statistics.resolved;
        statistics.failures += failed ? 1u : 0u;
    }

    // Keeps the RenderDecal of every Decal in step with it, as updateSkies() does.
    void updateDecals(World& world, bool everything)
    {
        scratch.clear();
        world.query<const Decal>().without<RenderDecal, Inactive>().each(
            [this](Entity entity, const Decal&) { scratch.push_back(entity); });
        for (const Entity entity : scratch)
        {
            world.emplace<RenderDecal>(entity, RenderDecal{});
        }
        scratch.clear();
        world.query<const RenderDecal>().without<Decal>().each(
            [this](Entity entity, const RenderDecal& decal) {
                if (decal.sourceKey != 0)
                {
                    scratch.push_back(entity);
                }
            });
        for (const Entity entity : scratch)
        {
            world.remove<RenderDecal>(entity);
        }
        world.query<const Decal, RenderDecal>().without<Inactive>().each(
            [this, everything](const Decal& decal, RenderDecal& target) {
                if (everything || renderSourceKey(decal) != target.sourceKey)
                {
                    resolve(decal, target);
                }
            });
    }

    // Resolves the materials of a DecalPool as resolve() does for a Decal; a warning per material and load.
    u32 resolveDecals(DecalPool& decals)
    {
        const std::span<const AssetRef> materials = decals.materials();
        if (poolWarned.size() < materials.size())
        {
            poolWarned.resize(materials.size(), 0);
        }
        u32 pending = 0;
        for (u32 i = 0; i < materials.size(); ++i)
        {
            const DecalMaterial handle{i + 1};
            MaterialEntry& entry = cache->requestMaterial(materials[i].id);
            if (!heldPoolMaterials.contains(materials[i].id.value))
            {
                hold(heldPoolMaterials, materials[i].id.value, entry.references);
            }
            MaterialHandle material;
            if (entry.status == Status::Loading)
            {
                ++pending;
            }
            else if (entry.status == Status::Ready)
            {
                const ShaderAsset* layout =
                    cache->resources->shaderLayout(cache->resources->materialShader(entry.handle));
                if (layout != nullptr && layout->decalChannels != DecalChannels::None)
                {
                    material = entry.handle;
                }
                else if (poolWarned[i] != epoch + 1)
                {
                    poolWarned[i] = epoch + 1;
                    ILL_LOG_WARN("Render",
                                 "decal material '{}' does not use a decal shader; its decals draw nothing",
                                 materials[i].path());
                }
            }
            decals.setResolvedMaterial(handle, material);
        }
        return pending;
    }

    // Raises the cache's demand of the material of every visible renderer to its projected size.
    void reportDemand(World& world, JobSystem* jobs, std::span<const TextureStreamingView> views)
    {
        if (views.empty() || cache->materialDemandCapacity == 0)
        {
            return;
        }
        ILL_PROFILE_SCOPE_N("RenderAssetResolver::reportDemand");
        const auto report = [demand = cache->materialDemand.get(), capacity = cache->materialDemandCapacity,
                             resources = cache->resources,
                             views](Entity, const RenderMesh& mesh, const Transform& transform) {
            if ((mesh.flags & RenderMesh::kVisible) == 0 || mesh.material.index == 0 ||
                mesh.material.index >= capacity)
            {
                return;
            }
            const Aabb& bounds = resources->submeshBounds(mesh.mesh, mesh.submesh);
            if (bounds.isValid())
            {
                raiseDemand(demand[mesh.material.index], projectedSize(bounds, transform, views));
            }
        };
        auto query = world.query<const RenderMesh, const Transform>().without<Inactive>();
        if (jobs != nullptr)
        {
            query.parallelEach(*jobs, report);
        }
        else
        {
            query.each(report);
        }
        // The nearest tufts stand at the camera's feet.
        world.query<const RenderGrass>().without<Inactive>().each([&](Entity, const RenderGrass& tuft) {
            const Aabb& bounds = cache->resources->submeshBounds(tuft.mesh, 0);
            if (tuft.material.index == 0 || tuft.material.index >= cache->materialDemandCapacity ||
                !bounds.isValid())
            {
                return;
            }
            for (const TextureStreamingView& view : views)
            {
                const f32 size = glm::length(bounds.max - bounds.min) * view.pixelsPerUnit;
                if (std::isfinite(size))
                {
                    raiseDemand(cache->materialDemand[tuft.material.index], std::min(size, kMaxDemand));
                }
            }
        });
    }

    u32 releaseUnused(World& world)
    {
        ILL_PROFILE_SCOPE_N("RenderAssetResolver::releaseUnused");
        std::unordered_set<u64> meshesInUse;
        std::unordered_set<u64> materialsInUse;
        std::unordered_set<u64> environmentsInUse;
        std::unordered_set<u64> texturesInUse;
        world.query<const ParticleEmitter>().each([&](Entity, const ParticleEmitter& emitter) {
            if (emitter.texture)
            {
                texturesInUse.insert(particleTextureKey(emitter.texture.id));
            }
        });
        world.query<const PostEffects>().each([&](Entity, const PostEffects& effects) {
            if (effects.lensDirt)
            {
                texturesInUse.insert(particleTextureKey(effects.lensDirt.id));
            }
        });
        world.query<const MeshRenderer>().each([&](Entity, const MeshRenderer& renderer) {
            meshesInUse.insert(renderer.mesh.id.value);
            materialsInUse.insert(renderer.material.id.value);
        });
        world.query<const Grass>().each([&](Entity, const Grass& grass) {
            meshesInUse.insert(grass.mesh.id.value);
            materialsInUse.insert(grass.material.id.value);
        });
        world.query<const Decal>().each(
            [&](Entity, const Decal& decal) { materialsInUse.insert(decal.material.id.value); });
        world.query<const Terrain>().each(
            [&](Entity, const Terrain& terrain) { materialsInUse.insert(terrain.material.id.value); });
        std::erase_if(terrainFiles, [&](const auto& item) {
            bool used = false;
            world.query<const TerrainTile>().each(
                [&](Entity, const TerrainTile& tile) { used = used || tile.data.id.value == item.first; });
            return !used && item.second.status != Status::Loading;
        });
        std::unordered_set<u64> probesInUse;
        world.query<const ReflectionProbe>().each([&](Entity, const ReflectionProbe& probe) {
            if (probe.data)
            {
                probesInUse.insert(probeKey(probe.data.id));
            }
        });
        world.query<const IrradianceVolume>().each([&](Entity, const IrradianceVolume& volume) {
            if (volume.data)
            {
                probesInUse.insert(probeKey(volume.data.id));
                if (volume.alternateData)
                {
                    probesInUse.insert(probeKey(volume.alternateData.id));
                }
            }
        });
        world.query<const SkyLight>().each([&](Entity entity, const SkyLight& sky) {
            if (sky.environment)
            {
                const ProceduralSky* procedural = world.tryGet<ProceduralSky>(entity);
                const bool isProcedural =
                    AssetPathTable::instance().path(sky.environment.id) == kProceduralSky;
                environmentsInUse.insert(isProcedural ? skyKey(sky.environment.id, procedural)
                                                      : sky.environment.id.value);
            }
        });
        u32 released = 0;
        const auto release = [&released](std::unordered_set<u64>& held, const std::unordered_set<u64>& inUse,
                                         auto& entries) {
            std::erase_if(held, [&](u64 key) {
                if (inUse.contains(key))
                {
                    return false;
                }
                --entries.at(key).references;
                ++released;
                return true;
            });
        };
        release(heldMeshes, meshesInUse, cache->meshes);
        release(heldMaterials, materialsInUse, cache->materials);
        release(heldEnvironments, environmentsInUse, cache->environments);
        release(heldTextures, texturesInUse, cache->textures);
        release(heldProbes, probesInUse, cache->probes);
        return released;
    }

    RenderAssetCache* owner;
    RenderAssetCache::Impl* cache;
    u64 epoch = 0; // the cache's epoch at the last update()
    RenderAssetResolverStatistics statistics;
    std::vector<Entity> scratch;
    std::unique_ptr<Entity[]> mismatches;
    u32 mismatchCapacity = 0;
    std::unordered_set<u64> heldMeshes;
    std::unordered_set<u64> heldMaterials;
    std::unordered_set<u64> heldEnvironments;
    std::unordered_set<u64> heldTextures;
    std::unordered_set<u64> heldProbes;
    std::unordered_set<u64> heldPoolMaterials; // of resolveDecals(), never released by releaseUnused()
    std::vector<u64> poolWarned;               // per pool material: epoch + 1 of its last warning
    std::unordered_map<u64, TerrainFileEntry> terrainFiles;         // by the file's AssetId
    std::unordered_map<u64, TerrainTileEntry> terrainTiles;         // by terrainTileKey()
    std::unordered_map<u64, TerrainLayerSet> terrainLayerSets;      // by terrainLayerSetKey()
    std::unordered_map<u64, TerrainOverviewEntry> terrainOverviews; // by the first tile's terrainTileKey()
    std::unordered_map<u64, std::unique_ptr<TerrainTexels>> terrainTexelJobs; // by terrainTileKey()
    std::vector<TerrainLoadRequest> terrainLoadRequests;
    std::vector<TerrainFirstTile> terrainFirstTiles;
    u32 terrainUploadsLeft = 0; // streamed tiles whose textures this update may still make
};

RenderAssetResolver::RenderAssetResolver(RenderAssetCache& cache)
    : m_impl(std::make_unique<Impl>(cache))
{
}

RenderAssetResolver::~RenderAssetResolver() = default;

void RenderAssetResolver::update(World& world, JobSystem* jobs)
{
    update(world, jobs, {});
}

void RenderAssetResolver::update(World& world, JobSystem* jobs, std::span<const TextureStreamingView> views)
{
    ILL_PROFILE_SCOPE_N("RenderAssetResolver::update");
    Impl& impl = *m_impl;
    impl.statistics.resolved = 0;
    impl.statistics.pending = 0;
    // After a reload, handles may be stale and failed assets may load now: resolve everything again.
    const bool everything = impl.epoch != impl.cache->epoch;
    impl.epoch = impl.cache->epoch;
    impl.statistics.reresolves += everything ? 1u : 0u;
    impl.updateMeshes(world, jobs, everything);
    impl.updateSkies(world, everything);
    impl.updateParticles(world, everything);
    impl.updateLensDirt(world, everything);
    impl.updateGrass(world, everything);
    impl.updateDecals(world, everything);
    impl.updateProbes(world, everything);
    impl.updateTerrain(world, everything);
    impl.reportDemand(world, jobs, views);
}

u32 RenderAssetResolver::releaseUnused(World& world)
{
    return m_impl->releaseUnused(world);
}

void RenderAssetResolver::waitIdle(World& world, JobSystem* jobs)
{
    update(world, jobs);
    while (m_impl->statistics.pending > 0)
    {
        m_impl->owner->waitIdle();
        // Terrain files and layers load for the resolver, not the cache.
        m_impl->cache->streamer->waitIdle();
        m_impl->waitTerrainLayers();
        update(world, jobs);
    }
}

u32 RenderAssetResolver::resolveDecals(DecalPool& decals)
{
    ILL_PROFILE_SCOPE_N("RenderAssetResolver::resolveDecals");
    return m_impl->resolveDecals(decals);
}

const RenderAssetResolverStatistics& RenderAssetResolver::statistics() const noexcept
{
    return m_impl->statistics;
}

} // namespace illusion
