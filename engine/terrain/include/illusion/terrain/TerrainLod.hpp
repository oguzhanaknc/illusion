#pragma once

/// @file
/// CDLOD node selection (docs/adr/0074-terrain.md): which nodes of a terrain's tile quadtrees a view draws,
/// at which level, into which passes and with which morph range. Pure, deterministic and allocation-free.
///
/// @code
/// std::vector<illusion::TerrainNode> nodes(1024);
/// u32 count = illusion::selectTerrainNodes(settings, tiles, view, nodes);
/// if (count > nodes.size())
/// {
///     nodes.resize(count);
///     count = illusion::selectTerrainNodes(settings, tiles, view, nodes);
/// }
/// @endcode

#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <array>
#include <cmath>
#include <span>

namespace illusion
{

/// Most CDLOD levels of a tile (a 4097-sample tile has eight).
inline constexpr u32 kMaxTerrainLodLevels = 8;

/// Most shadow views a selection tests (bit 1 to 31 of TerrainNode::passes).
inline constexpr u32 kMaxTerrainShadowViews = 31;

/// The terrain settings the selection needs (from a Terrain).
struct TerrainLodSettings
{
    f32 tileSize = 256.0f;    ///< Edge of a tile in metres.
    u32 resolution = 257;     ///< Height samples along a tile's edge.
    f32 lodDistance = 160.0f; ///< Distance covered by the finest level, in metres.
    f32 morphRatio = 0.35f;   ///< Part of each range over which vertices morph to the next level.
};

/// The distances of each level of a terrain.
struct TerrainLodRanges
{
    u32 levels = 0; ///< Levels of a tile (terrainLodLevels()); 0 for invalid settings.
    /// Distance from the camera within which level `L - 1` is used: a node at level `L` is split when its box
    /// is nearer than `range[L - 1]` (terrainLodDistance() to its rectangle). `range[L]` = `lodDistance *
    /// 2^L` after the crack-free clamp.
    std::array<f32, kMaxTerrainLodLevels> range{};
    /// Distance at which vertices of level `L` start to morph towards level `L + 1` (they are fully morphed
    /// at `range[L]`).
    std::array<f32, kMaxTerrainLodLevels> morphStart{};
};

/// The ranges of @p settings. The finest range is raised to `3 * finest node size / (1 - morphRatio)` and
/// the morph ratio clamped to [0.05, 0.5].
[[nodiscard]] TerrainLodRanges terrainLodRanges(const TerrainLodSettings& settings) noexcept;

/// A resident tile of a terrain for selectTerrainNodes().
struct TerrainSelectionTile
{
    Vec3 corner{0.0f};                     ///< World position of the corner with the smallest X and Z.
    const TerrainTileData* data = nullptr; ///< Its heights and node bounds (the terrain's resolution).
    u32 id = 0;                            ///< The caller's id of the tile, copied into its nodes.
};

/// The view a selection is made for.
struct TerrainSelectionView
{
    Vec3 camera{0.0f};                      ///< Camera position: levels and morphing depend on it.
    const Frustum* frustum = nullptr;       ///< The camera's frustum (null: the camera draws no node).
    std::span<const Frustum> shadowViews{}; ///< Shadow views, at most kMaxTerrainShadowViews.
    u32 shadowMask = 0;                     ///< Bit i: shadowViews[i] draws terrain.
};

/// A node to draw: one patch of kTerrainPatchQuads² quads scaled over its area.
struct TerrainNode
{
    Vec3 origin{0.0f};     ///< World corner with the smallest X and Z, at the tile's height.
    f32 size = 0.0f;       ///< Edge in metres.
    f32 minY = 0.0f;       ///< Lowest world height of the node.
    f32 maxY = 0.0f;       ///< Highest world height of the node.
    u32 tile = 0;          ///< TerrainSelectionTile::id.
    u32 level = 0;         ///< Level (0 the finest).
    u32 passes = 0;        ///< Bit 0: the camera; bit 1 + i: shadow view i.
    f32 morphStart = 0.0f; ///< Distance at which its vertices start to morph (3e38 at the coarsest level).
    f32 morphEnd = 0.0f;   ///< Distance at which they are fully morphed.
    /// Height of the camera above (or below) the height range of all tiles, the same for every node of a
    /// selection; levels and morphing measure terrainLodDistance() with it.
    f32 morphHeight = 0.0f;

    /// The node's world box.
    [[nodiscard]] Aabb bounds() const noexcept
    {
        return Aabb{Vec3(origin.x, minY, origin.z), Vec3(origin.x + size, maxY, origin.z + size)};
    }
};

/// Selects the nodes of @p tiles that @p view draws, in tile order then depth-first, and writes the first
/// `out.size()` of them. Tiles without data or with another resolution are skipped. Returns the number of
/// nodes selected, which may exceed `out.size()`: grow the buffer and call again.
[[nodiscard]] u32 selectTerrainNodes(const TerrainLodSettings& settings,
                                     std::span<const TerrainSelectionTile> tiles,
                                     const TerrainSelectionView& view, std::span<TerrainNode> out) noexcept;

/// The distance levels and morphing use between @p camera and the point at (@p x, @p z): the horizontal
/// distance combined with TerrainNode::morphHeight. It ignores the point's own height, so tiles whose shared
/// edge samples differ by quantisation still morph alike.
[[nodiscard]] inline f32 terrainLodDistance(const Vec3& camera, f32 x, f32 z, f32 morphHeight) noexcept
{
    const f32 dx = camera.x - x;
    const f32 dz = camera.z - z;
    return std::sqrt(dx * dx + dz * dz + morphHeight * morphHeight);
}

/// Morph factor (0 to 1) of a vertex at @p distance from the camera in a node with @p morphStart and
/// @p morphEnd, as the terrain vertex stage computes it.
[[nodiscard]] f32 terrainMorphFactor(f32 distance, f32 morphStart, f32 morphEnd) noexcept;

/// The patch every node is drawn with: (kTerrainPatchQuads + 1)² vertices over [0, 1] in X and Z at height 0,
/// each quad split along its diagonal from (x, z) to (x + 1, z + 1), counter-clockwise seen from above.
[[nodiscard]] MeshData makeTerrainPatchMesh();

} // namespace illusion
