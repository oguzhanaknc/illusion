#pragma once

/// @file
/// The saved terrain Components (docs/adr/0074-terrain.md): a Terrain Entity holds the settings its tiles
/// share; each tile is a child Entity with a TerrainTile that names its `.terrain` heightmap. The renderer
/// draws the tiles with CDLOD through the terrain's material, and a static RigidBody with a HeightField
/// Collider on a tile makes it solid. GPU-free and physics-free.
///
/// @code
/// const illusion::Entity terrain = world.create();
/// world.add(terrain, illusion::Transform{});
/// world.add(terrain, illusion::Terrain{.tileSize = 256.0f, .resolution = 257});
/// const illusion::Entity tile = world.create();
/// world.add(tile, illusion::TerrainTile{.data = illusion::AssetRef("assets:/terrain/a.terrain")});
/// illusion::setParent(world, tile, terrain); // then place it at (x * tileSize, 0, z * tileSize)
/// @endcode

#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/ecs/Reflection.hpp>

#include <string>
#include <vector>

namespace illusion
{

/// Default decal layers a Terrain receives on (every layer, as MeshRenderer).
inline constexpr u32 kTerrainDefaultDecalLayers = 0xFFu;

/// One painted layer of a Terrain (reflected as "illusion.TerrainLayer"): a material of the standard shader
/// repeated over the ground where the tiles' `SPLT` weights paint it.
struct TerrainLayer
{
    /// A `.material` file of the standard shader: its base colour, normal, occlusion and metallic-roughness
    /// textures and factors; the base colour's luminance is the layer's height for height-based blending.
    AssetRef material{};
    f32 tiling = 4.0f; ///< Metres covered by one repeat of the textures.
    /// Steepness, in radians from the horizontal, above which the layer is projected along all three axes
    /// (triplanar) instead of from above; pi/2 or more never.
    f32 triplanarSlope = 0.7853982f;
    std::string
        surface{}; ///< Surface type (ADR 0068) where the layer is the heaviest; empty: the material's.

    /// Layers compare by every field.
    friend bool operator==(const TerrainLayer&, const TerrainLayer&) = default;
};

/// The settings shared by the tiles of one terrain (reflected as "illusion.Terrain"). The tiles are the
/// TerrainTile children of its Entity; all have the same size and resolution.
struct Terrain
{
    f32 tileSize = 256.0f; ///< Edge of every tile along X and Z, in metres.
    /// Height samples along a tile's edge: `2^k + 1` for k in 5 to 12 (isValidTerrainResolution()). Tiles
    /// whose data has another resolution are not drawn.
    u32 resolution = 257;
    /// A `.material` file whose shader is a `[Terrain]` shader; empty draws with builtin:/shader/terrain and
    /// its defaults.
    AssetRef material{};
    /// Distance in metres covered by the finest level of detail; each coarser level covers twice the previous
    /// distance. Raised to the smallest distance that keeps neighbouring levels crack-free
    /// (terrainLodRanges()).
    f32 lodDistance = 160.0f;
    f32 morphRatio = 0.35f;  ///< Part of each level's range over which vertices morph to the next level.
    bool castShadows = true; ///< Drawn into shadow maps.
    u32 layers = 1;          ///< Render layer bits, as MeshRenderer::layers.
    u32 decalLayers = kTerrainDefaultDecalLayers; ///< Decal layers it receives on (bits 0 to 7).
    /// Painted layers (the first kMaxTerrainLayers are drawn), blended by the tiles' weights; drawn by
    /// builtin:/shader/terrain and [Terrain] shaders that declare the layer parameters. None: the material's
    /// own look.
    std::vector<TerrainLayer> surfaceLayers{};
    /// Tiles whose rectangle is further than this many metres from every streaming view are not loaded
    /// (TerrainStreaming); 0 keeps every tile resident.
    f32 streamingDistance = 0.0f;
};

/// One tile of the Terrain of its parent Entity (reflected as "illusion.TerrainTile"). The Entity's world
/// position is the tile's corner with the smallest X and Z; its rotation and scale are ignored.
struct TerrainTile
{
    AssetRef data{}; ///< The tile's `.terrain` heightmap.
};

/// Reflects TerrainLayer ("illusion.TerrainLayer"), Terrain ("illusion.Terrain") and TerrainTile
/// ("illusion.TerrainTile") with editor metadata, and TerrainTileStreaming (TerrainStreaming.hpp) as runtime
/// state.
void registerTerrainComponents(ComponentRegistry& registry = ComponentRegistry::instance());

} // namespace illusion
