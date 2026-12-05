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

#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/ecs/ComponentRegistry.hpp>

namespace illusion
{

/// Default decal layers a Terrain receives on (every layer, as MeshRenderer).
inline constexpr u32 kTerrainDefaultDecalLayers = 0xFFu;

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
};

/// One tile of the Terrain of its parent Entity (reflected as "illusion.TerrainTile"). The Entity's world
/// position is the tile's corner with the smallest X and Z; its rotation and scale are ignored.
struct TerrainTile
{
    AssetRef data{}; ///< The tile's `.terrain` heightmap.
};

/// Reflects Terrain ("illusion.Terrain") and TerrainTile ("illusion.TerrainTile") with editor metadata.
void registerTerrainComponents(ComponentRegistry& registry = ComponentRegistry::instance());

} // namespace illusion
