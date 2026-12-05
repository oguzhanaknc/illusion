#pragma once

/// @file
/// Heights and normals of a terrain tile on the CPU (docs/adr/0074-terrain.md), on the same triangles as the
/// height field collider and the finest drawn level: each quad is split along its diagonal from (x, z) to
/// (x + 1, z + 1).

#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <optional>

namespace illusion
{

/// Distance between neighbouring samples of a tile of @p tileSize metres and @p resolution samples (0 for an
/// invalid resolution).
[[nodiscard]] f32 terrainSampleSpacing(f32 tileSize, u32 resolution) noexcept;

/// Height in metres above the tile's corner at (@p x, @p z) metres from it, or std::nullopt outside the tile
/// or for invalid data.
[[nodiscard]] std::optional<f32> terrainHeightAt(const TerrainTileData& data, f32 tileSize, f32 x, f32 z) noexcept;

/// Unit normal of the triangle under (@p x, @p z) metres from the tile's corner, or std::nullopt outside the
/// tile or for invalid data.
[[nodiscard]] std::optional<Vec3> terrainNormalAt(const TerrainTileData& data, f32 tileSize, f32 x, f32 z) noexcept;

/// Smooth vertex normal of sample (@p x, @p z) from the central differences of its neighbours (one-sided at
/// the edges), as the renderer stores it; @p spacing is terrainSampleSpacing().
[[nodiscard]] Vec3 terrainSampleNormal(const TerrainTileData& data, f32 spacing, u32 x, u32 z) noexcept;

} // namespace illusion
