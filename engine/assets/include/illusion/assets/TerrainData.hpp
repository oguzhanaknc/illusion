#pragma once

/// @file
/// The heightmap of one terrain tile and its `.terrain` file (docs/adr/0074-terrain.md): 16-bit heights over
/// a square of `resolution²` samples mapped onto a height range in metres, stored in chunks so that later
/// data (layer weights, holes, vegetation, grass) is added without breaking older files. Decoding also
/// builds the min/max heights of the tile's CDLOD nodes. Plain data and the container's encoder and decoder;
/// no GPU code.
///
/// @code
/// const auto tile = illusion::decodeTerrainData(bytes);
/// if (!tile)
/// {
///     ILL_LOG_WARN("Game", "bad terrain tile: {}", illusion::terrainDataErrorName(tile.error()));
/// }
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace illusion
{

/// File extension of terrain tiles.
inline constexpr std::string_view kTerrainDataExtension = ".terrain";

/// Name of the AssetStreamer decoder of `.terrain` files.
inline constexpr std::string_view kTerrainDataDecoder = "illusion.terrain";

/// Version of the `.terrain` container that encodeTerrainData() writes and decodeTerrainData() reads.
inline constexpr u32 kTerrainDataFormatVersion = 1;

/// Quads along the edge of the patch every CDLOD node is drawn with; the finest node spans this many samples.
inline constexpr u32 kTerrainPatchQuads = 32;

/// Fewest height samples along a tile's edge (one finest node).
inline constexpr u32 kMinTerrainResolution = kTerrainPatchQuads + 1;

/// Most height samples along a tile's edge.
inline constexpr u32 kMaxTerrainResolution = 4097;

/// Most painted layers of a terrain (Terrain::surfaceLayers); the `SPLT` chunk holds a weight for each.
inline constexpr u32 kMaxTerrainLayers = 8;

/// Weight maps of the `SPLT` chunk: RGBA8, four layers each.
inline constexpr u32 kTerrainLayerWeightMaps = 2;

/// Samples along the edge of a terrain's overview (TerrainOverview).
inline constexpr u32 kTerrainOverviewResolution = 65;

/// Most tiles along the edge of the square an overview covers.
inline constexpr u32 kMaxTerrainOverviewTiles = 64;

/// Bytes of the hole bits (the `HOLE` chunk) of a tile of @p resolution samples: one bit per quad.
[[nodiscard]] constexpr usize terrainHoleBytes(u32 resolution) noexcept
{
    const usize quads = resolution > 1u ? static_cast<usize>(resolution - 1u) * (resolution - 1u) : 0u;
    return (quads + 7u) / 8u;
}

/// True if @p resolution is `2^k + 1` for k in 5 to 12.
[[nodiscard]] bool isValidTerrainResolution(u32 resolution) noexcept;

/// CDLOD levels of a tile of @p resolution samples: 1 for 33 up to 8 for 4097; 0 for an invalid resolution.
[[nodiscard]] u32 terrainLodLevels(u32 resolution) noexcept;

/// Nodes along the edge of a tile of @p resolution samples at @p level (0 the finest).
[[nodiscard]] u32 terrainNodesPerEdge(u32 resolution, u32 level) noexcept;

/// Index of the first node of @p level in TerrainTileData::nodeBounds.
[[nodiscard]] usize terrainNodeBoundsOffset(u32 resolution, u32 level) noexcept;

/// Nodes of every level of a tile of @p resolution samples (the size of TerrainTileData::nodeBounds).
[[nodiscard]] usize terrainNodeCount(u32 resolution) noexcept;

/// The lowest and highest height sample of one CDLOD node, in the tile's 16-bit units.
struct TerrainNodeBounds
{
    u16 minimum = 0; ///< Lowest sample.
    u16 maximum = 0; ///< Highest sample.

    /// Bounds compare by both fields.
    friend bool operator==(const TerrainNodeBounds&, const TerrainNodeBounds&) = default;
};

/// The low-resolution heights of a whole terrain (the `OVRV` chunk, baked into its first tile's file;
/// docs/adr/0074-terrain.md): kTerrainOverviewResolution² samples over a square of `tiles` x `tiles` tiles,
/// drawn where streamed tiles are not resident. Sample `(x, z)` is `heights[z * 65 + x]`, at
/// `origin + (x, z) / 64 * tiles` tiles from the corner of the tile whose file holds it.
struct TerrainOverview
{
    i32 originX = 0; ///< Tiles along X from the holding tile to the covered square's corner.
    i32 originZ = 0; ///< Tiles along Z from the holding tile to the covered square's corner.
    /// Tiles along the square's edge: a power of two up to kMaxTerrainOverviewTiles; 0 for no overview.
    u32 tiles = 0;
    f32 minHeight = 0.0f;     ///< Height of sample value 0, in metres.
    f32 maxHeight = 0.0f;     ///< Height of sample value 65535, in metres.
    std::vector<u16> heights; ///< kTerrainOverviewResolution² samples (empty for no overview).

    /// Overviews compare by every field.
    friend bool operator==(const TerrainOverview&, const TerrainOverview&) = default;
};

/// The heightmap of one tile.
///
/// Sample `(x, z)` is `heights[z * resolution + x]`: X along the tile's +X axis from its corner, rows along
/// +Z. A sample `h` is `minHeight + h / 65535 * (maxHeight - minHeight)` metres. Neighbouring tiles share
/// their edge samples.
struct TerrainTileData
{
    u32 resolution = 0;       ///< Samples along an edge (isValidTerrainResolution()).
    f32 minHeight = 0.0f;     ///< Height of sample value 0, in metres.
    f32 maxHeight = 0.0f;     ///< Height of sample value 65535, in metres (at least minHeight).
    std::vector<u16> heights; ///< `resolution²` samples.
    /// The painted layer weights (the `SPLT` chunk), empty for none (the first layer everywhere): two RGBA8
    /// maps of `resolution²` texels one after the other, the first with layers 0 to 3, the second with 4 to 7
    /// (terrainLayerWeight()); the eight weights of a texel sum to 255 (normalizeTerrainLayerWeights()).
    std::vector<u8> layerWeights;
    /// The quads without ground (the `HOLE` chunk), empty for none: one bit per quad, quad `(x, z)` (between
    /// samples x and x + 1, z and z + 1) at bit `i % 8` of byte `i / 8` with `i = z * (resolution - 1) + x`;
    /// terrainHoleBytes() bytes (terrainQuadIsHole(), setTerrainHole()).
    std::vector<u8> holes;
    /// The terrain's overview (the `OVRV` chunk) when this is the file that holds it; `tiles` 0 otherwise.
    TerrainOverview overview;
    /// Derived, not stored: the bounds of every CDLOD node, level 0 (finest) first, each level row-major
    /// (terrainNodeBoundsOffset(), terrainNodesPerEdge()); a node covers its edge samples. Filled by
    /// decodeTerrainData() and buildTerrainNodeBounds().
    std::vector<TerrainNodeBounds> nodeBounds;
};

/// Why encodeTerrainData() or decodeTerrainData() rejected data.
enum class TerrainDataError : u8
{
    NotTerrain, ///< The magic is missing.
    Version,    ///< Another container version.
    Truncated,  ///< The file ends early or a chunk runs past the end.
    Checksum,   ///< The checksum does not match.
    Invalid, ///< A value is out of range (resolution, heights, chunk sizes), a chunk is listed twice or the
             ///< height chunk is missing.
};

/// Stable name of @p error, e.g. "Checksum".
[[nodiscard]] constexpr std::string_view terrainDataErrorName(TerrainDataError error) noexcept
{
    switch (error)
    {
    case TerrainDataError::NotTerrain:
        return "NotTerrain";
    case TerrainDataError::Version:
        return "Version";
    case TerrainDataError::Truncated:
        return "Truncated";
    case TerrainDataError::Checksum:
        return "Checksum";
    case TerrainDataError::Invalid:
        return "Invalid";
    }
    return "Invalid";
}

/// True when @p data has a valid resolution, `resolution²` heights, a finite height range, either no layer
/// weights or terrainLayerWeightBytes() of them, either no hole bits or terrainHoleBytes() of them, and no
/// overview or a valid one (isValidTerrainOverview()).
[[nodiscard]] bool isValidTerrainData(const TerrainTileData& data) noexcept;

/// True when @p overview has a power-of-two `tiles` up to kMaxTerrainOverviewTiles, a finite height range and
/// kTerrainOverviewResolution² heights.
[[nodiscard]] bool isValidTerrainOverview(const TerrainOverview& overview) noexcept;

/// One tile given to makeTerrainOverview(): its place on the terrain's tile grid and its heights.
struct TerrainOverviewSource
{
    i32 x = 0;                             ///< Column of the tile (its corner / tileSize along X).
    i32 z = 0;                             ///< Row of the tile (its corner / tileSize along Z).
    const TerrainTileData* data = nullptr; ///< Its heights (skipped when null or invalid).
};

/// The overview of the tiles @p tiles, to be held by the first one (its origin is relative to it): the
/// smallest power-of-two square of tiles from their smallest column and row that holds them all, each sample
/// the bilinear height of the tile under it (the lowest height of all tiles where there is none). An empty
/// overview (`tiles` 0) for no valid tile or a square wider than kMaxTerrainOverviewTiles.
[[nodiscard]] TerrainOverview makeTerrainOverview(std::span<const TerrainOverviewSource> tiles);

/// The overview as a tile of kTerrainOverviewResolution samples (node bounds built) to draw it with the
/// terrain shaders; an empty tile (resolution 0) for an invalid overview.
[[nodiscard]] TerrainTileData makeTerrainOverviewTile(const TerrainOverview& overview);

/// Bytes of the layer weights of a tile of @p resolution samples (both maps).
[[nodiscard]] constexpr usize terrainLayerWeightBytes(u32 resolution) noexcept
{
    return static_cast<usize>(resolution) * resolution * 4u * kTerrainLayerWeightMaps;
}

/// Weight (0 to 255) of @p layer at sample (@p x, @p z): 255 for layer 0 and 0 for the others in a tile
/// without weights. The coordinates must be below the resolution and @p layer below kMaxTerrainLayers.
[[nodiscard]] u8 terrainLayerWeight(const TerrainTileData& data, u32 x, u32 z, u32 layer) noexcept;

/// Scales the eight weights of each texel of @p weights (laid out as TerrainTileData::layerWeights for
/// @p resolution samples) to sum to 255, rounding so that the largest remainders round up; a texel without
/// weight gets 255 on layer 0. Does nothing when the size is not terrainLayerWeightBytes(@p resolution).
void normalizeTerrainLayerWeights(u32 resolution, std::span<u8> weights) noexcept;

/// True if quad (@p x, @p z) of @p data is a hole; both must be below `resolution - 1`.
[[nodiscard]] bool terrainQuadIsHole(const TerrainTileData& data, u32 x, u32 z) noexcept;

/// Marks quad (@p x, @p z) of @p data as a hole or as ground, creating the hole bits on the first hole; both
/// must be below `resolution - 1` of valid data.
void setTerrainHole(TerrainTileData& data, u32 x, u32 z, bool hole);

/// True if any quad of @p data is a hole: such a tile draws through the masked variant of its terrain shader.
[[nodiscard]] bool terrainHasHoles(const TerrainTileData& data) noexcept;

/// True if every quad of @p data around sample (@p x, @p z) is a hole (quads outside the tile do not
/// count): the height field collider has no collision there. Both must be below the resolution.
[[nodiscard]] bool terrainSampleIsHole(const TerrainTileData& data, u32 x, u32 z) noexcept;

/// The hole mask of @p data as RGBA8 texels, one per quad (`(resolution - 1)²`, row-major): 255 in every
/// channel for ground, 0 for a hole. Empty for a tile without holes.
[[nodiscard]] std::vector<std::byte> makeTerrainHoleTexels(const TerrainTileData& data);

/// Height of sample (@p x, @p z) in metres; both must be below the resolution.
[[nodiscard]] f32 terrainSampleHeight(const TerrainTileData& data, u32 x, u32 z) noexcept;

/// A tile of @p resolution samples from heights in metres (`resolution²`, row-major as
/// TerrainTileData::heights), quantised to 16 bits over their range; node bounds built. An invalid
/// resolution, a wrong count or a non-finite height gives an empty tile (resolution 0).
[[nodiscard]] TerrainTileData makeTerrainTileData(u32 resolution, std::span<const f32> heights);

/// makeTerrainTileData() over the given range: heights outside [@p minHeight, @p maxHeight] are clamped to
/// it. Neighbouring tiles quantised over one range have bit-identical edge samples, so their border is
/// watertight. An invalid range (not finite, or @p maxHeight below @p minHeight) gives an empty tile.
[[nodiscard]] TerrainTileData makeTerrainTileData(u32 resolution, std::span<const f32> heights, f32 minHeight,
                                                  f32 maxHeight);

/// Fills @p data.nodeBounds from its heights (nothing for invalid data).
void buildTerrainNodeBounds(TerrainTileData& data);

/// Writes @p data as a `.terrain` file: magic `ILTERRAN`, version, resolution, height range, the `HGHT`
/// chunk, the `SPLT` chunk of its layer weights (normalised as normalizeTerrainLayerWeights() does; left out
/// when there are none), the `HOLE` chunk of its hole bits (left out without holes), the `OVRV` chunk of its
/// overview (left out without one) and an xxhash64 checksum.
/// Fails with TerrainDataError::Invalid when isValidTerrainData() is false.
[[nodiscard]] Expected<std::vector<std::byte>, TerrainDataError>
encodeTerrainData(const TerrainTileData& data);

/// Reads a `.terrain` file written by encodeTerrainData() and builds its node bounds. Unknown chunks are
/// skipped; layer weights are kept as stored (a `SPLT`, `HOLE` or `OVRV` chunk of the wrong size, or an
/// invalid overview, is TerrainDataError::Invalid).
/// Never asserts on malformed bytes.
[[nodiscard]] Expected<TerrainTileData, TerrainDataError> decodeTerrainData(std::span<const std::byte> bytes);

} // namespace illusion
