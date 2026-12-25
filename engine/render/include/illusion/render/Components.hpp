#pragma once

/// @file
/// Runtime ECS Components read by the SceneRenderer (the saved ones are in SceneComponents.hpp), their
/// reflection, and spawning models as entities. Combine them with illusion::Transform.

#include <illusion/assets/ProbeData.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Component.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneComponents.hpp>

#include <memory>
#include <string_view>
#include <vector>

namespace illusion
{

class World;
struct Entity;

/// What the SceneRenderer draws: one submesh of a GPU mesh with a material (runtime state, reflected as
/// "illusion.RenderMesh", TypeMeta::transient). A RenderAssetResolver writes it for every MeshRenderer;
/// procedural code writes it directly (leave sourceKey at 0 so no resolver touches it).
struct RenderMesh
{
    static constexpr u32 kVisible = 1u << 0;      ///< flags: drawn at all.
    static constexpr u32 kCastShadows = 1u << 1;  ///< flags: drawn into shadow maps.
    static constexpr u32 kShadowStill = 1u << 2;  ///< flags: ShadowMobility::Still.
    static constexpr u32 kShadowMoving = 1u << 3; ///< flags: ShadowMobility::Moving.

    MeshHandle mesh{};                     ///< Mesh to draw (none: nothing is drawn).
    u32 submesh = 0;                       ///< Submesh index.
    MaterialHandle material{};             ///< Material (0 = default material).
    u32 layers = 1;                        ///< Render layer bits (see MeshRenderer::layers).
    u32 flags = kVisible | kCastShadows;   ///< kVisible, kCastShadows, kShadowStill, kShadowMoving.
    u64 sourceKey = 0;                     ///< Key of the MeshRenderer it was resolved from; 0 for code.
    f32 lodBias = 1.0f;                    ///< Level-of-detail error multiplier (see MeshRenderer::lodBias).
    u32 decalLayers = kDefaultDecalLayers; ///< Decal layers it receives on (see MeshRenderer::decalLayers).
};

/// The material of a Decal on the GPU (runtime state, reflected as "illusion.RenderDecal",
/// TypeMeta::transient). A RenderAssetResolver writes it for every Decal; an empty material draws nothing.
struct RenderDecal
{
    MaterialHandle material{}; ///< A material of a decal shader (none: not drawn).
    u64 sourceKey = 0;         ///< Key of the Decal it was resolved from (renderSourceKey()).
};

/// The lighting environment of a SkyLight on the GPU (runtime state, reflected as "illusion.RenderSky",
/// TypeMeta::transient). A RenderAssetResolver writes it for a SkyLight with an environment asset; code that
/// bakes its own environment adds it next to a SkyLight without one.
struct RenderSky
{
    EnvironmentHandle environment{}; ///< Environment from RenderResources::createEnvironment().
    u64 sourceKey = 0;               ///< Key of the SkyLight it was resolved from; 0 for code.
};

/// The lens dirt texture of PostEffects on the GPU (runtime state, reflected as "illusion.RenderLensDirt",
/// TypeMeta::transient). A RenderAssetResolver writes it for a PostEffects with a lensDirt asset; code that
/// makes its own texture adds it next to a PostEffects without one.
struct RenderLensDirt
{
    TextureHandle texture{}; ///< Dirt texture (none: no dirt is drawn).
    u64 sourceKey = 0;       ///< Key of the texture it was resolved from; 0 for code.
};

/// The sprite of a ParticleEmitter on the GPU (runtime state, reflected as "illusion.RenderParticles",
/// TypeMeta::transient). A RenderAssetResolver writes it for an emitter with a texture; emitters without
/// one draw a soft round dot.
struct RenderParticles
{
    TextureHandle texture{}; ///< Sprite texture (none: the round dot).
    u64 sourceKey = 0;       ///< Key of the texture it was resolved from.
};

/// The tuft of a Grass on the GPU (runtime state, reflected as "illusion.RenderGrass",
/// TypeMeta::transient). A RenderAssetResolver writes it for every Grass with a mesh; code that makes its own
/// tuft adds it next to a Grass without one.
struct RenderGrass
{
    MeshHandle mesh{};         ///< The tuft (none: no grass is drawn).
    MaterialHandle material{}; ///< Material (0 = default material).
    u64 sourceKey = 0;         ///< Key of the Grass it was resolved from; 0 for code.
};

/// The loaded baked data of a ReflectionProbe (runtime state, reflected as "illusion.RenderReflectionProbe",
/// TypeMeta::transient). A RenderAssetResolver writes it for a ReflectionProbe with `data`; the SceneRenderer
/// uploads it into the probe's slot instead of capturing the probe. Code that bakes its own data adds it next
/// to a ReflectionProbe without `data`.
struct RenderReflectionProbe
{
    std::shared_ptr<const ProbeData> data; ///< The data (null: none, still loading or failed).
    u64 sourceKey = 0;                     ///< Key of the file it was resolved from; 0 for code.
};

/// The loaded baked data of an IrradianceVolume (runtime state, reflected as
/// "illusion.RenderIrradianceVolume", TypeMeta::transient). A RenderAssetResolver writes it for an
/// IrradianceVolume with `data`; the SceneRenderer copies it into its atlases. Code that bakes its own data
/// adds it next to an IrradianceVolume without `data`.
struct RenderIrradianceVolume
{
    std::shared_ptr<const ProbeData> data; ///< The data (null: none, still loading or failed).
    u64 sourceKey = 0;                     ///< Key of the file it was resolved from; 0 for code.
    /// The data of the second state (IrradianceVolume::alternateData; null: none, still loading or failed).
    std::shared_ptr<const ProbeData> alternate = nullptr;
    u64 alternateSourceKey = 0; ///< Key of the file it was resolved from; 0 for code.
};

/// What the SceneRenderer draws for a TerrainTile (runtime state, reflected as "illusion.RenderTerrainTile",
/// TypeMeta::transient; ADR 0074): its loaded heights, their height texture and the tile's material (the
/// Terrain's material with the texture). A RenderAssetResolver writes it and owns the GPU resources.
struct RenderTerrainTile
{
    std::shared_ptr<const TerrainTileData> data; ///< The heights and node bounds (null: none or failed).
    TextureHandle heights;   ///< Height texture (RGBA8: height high and low byte, normal X, Z).
    MaterialHandle material; ///< The tile's material, of a `[Terrain]` shader.
    u64 sourceKey = 0;       ///< Key of what it was resolved from; 0 for code.
};

/// The overview a streamed Terrain draws where its tiles are not resident (runtime state, reflected as
/// "illusion.RenderTerrainOverview", TypeMeta::transient; ADR 0074): the TerrainOverview of its first tile's
/// file as one tile over the square it covers. A RenderAssetResolver writes it and owns the GPU resources.
struct RenderTerrainOverview
{
    std::shared_ptr<const TerrainTileData> data; ///< The overview's heights (null: none, loading or failed).
    Vec3 corner{0.0f};                           ///< World corner of the covered square (smallest X and Z).
    f32 size = 0.0f;                             ///< Edge of the covered square in metres.
    TextureHandle heights;                       ///< Height texture, as RenderTerrainTile::heights.
    MaterialHandle material;                     ///< The overview's material, of the Terrain's shader.
    u64 sourceKey = 0;                           ///< Key of what it was resolved from; 0 for code.
};

/// Reflects the render Components of SceneComponents.hpp (MeshRenderer, Camera, DirectionalLight,
/// PointLight, SkyLight, ProceduralSky and Grass as "illusion.<Name>"), Decal (DecalComponents.hpp),
/// ReflectionProbe and IrradianceVolume (ProbeComponents.hpp) and DepthOfField (CinematicEffects.hpp) with
/// editor metadata, and RenderMesh, RenderSky, RenderParticles, RenderLensDirt, RenderDecal, RenderGrass,
/// RenderReflectionProbe, RenderIrradianceVolume, RenderTerrainTile and RenderTerrainOverview as runtime
/// state (TypeMeta::transient), and the terrain Components (registerTerrainComponents()). Also reflects the
/// structs ShadowSettings, PostProcessSettings (with AmbientOcclusionSettings, BloomSettings,
/// TemporalAntiAliasingSettings and PostQualitySettings) and EnvironmentDesc as "illusion.<Name>" in
/// registry.structs().
void reflectRenderComponents(ComponentRegistry& registry = ComponentRegistry::instance());

/// Creates the node hierarchy of @p model: one Entity per node with its Name, Hierarchy, LocalTransform and
/// Transform, placed relative to @p root (the model's roots become the World's last roots). A node with a
/// mesh of one submesh gets a MeshRenderer that refers to `<modelPath>#mesh/N` with the model's material
/// (an empty MeshRenderer::material); a mesh of several submeshes gets one child Entity per submesh, named
/// "<node> (<submesh>)". The entities are saved in scenes; a RenderAssetResolver loads the model. Returns
/// the created entities, parents before children.
std::vector<Entity> spawnModel(World& world, const ModelData& model, std::string_view modelPath,
                               const Mat4& root = Mat4(1.0f));

/// Like spawnModel() with a path, for a model uploaded by code: the entities get RenderMesh Components with
/// the GPU @p handles instead of MeshRenderers, so they are drawn at once but not saved in scenes.
std::vector<Entity> spawnModel(World& world, const ModelData& model, const ModelHandles& handles,
                               const Mat4& root = Mat4(1.0f));

} // namespace illusion
