#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/Hash.hpp>
#include <illusion/core/Serialization.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace illusion
{
namespace
{

constexpr std::array<char, 8> kMagic{'I', 'L', 'T', 'E', 'R', 'R', 'A', 'N'};
constexpr std::array<char, 4> kHeightChunk{'H', 'G', 'H', 'T'};
constexpr std::array<char, 4> kLayerChunk{'S', 'P', 'L', 'T'};
constexpr std::array<char, 4> kHoleChunk{'H', 'O', 'L', 'E'};
constexpr std::array<char, 4> kOverviewChunk{'O', 'V', 'R', 'V'};
constexpr usize kOverviewSamples =
    static_cast<usize>(kTerrainOverviewResolution) * kTerrainOverviewResolution;
// Origin X and Z, tiles, height range, then the samples.
constexpr usize kOverviewBytes = 5 * sizeof(u32) + kOverviewSamples * sizeof(u16);
constexpr usize kChecksumSize = sizeof(u64);
constexpr usize kHeaderSize = kMagic.size() + 4 * sizeof(u32);
constexpr usize kChunkHeaderSize = 8;

usize paddedSize(usize size) noexcept
{
    return (size + 3u) & ~usize{3};
}

bool validRange(f32 minimum, f32 maximum) noexcept
{
    return std::isfinite(minimum) && std::isfinite(maximum) && minimum <= maximum;
}

} // namespace

bool isValidTerrainResolution(u32 resolution) noexcept
{
    if (resolution < kMinTerrainResolution || resolution > kMaxTerrainResolution)
    {
        return false;
    }
    return std::has_single_bit(resolution - 1u);
}

u32 terrainLodLevels(u32 resolution) noexcept
{
    if (!isValidTerrainResolution(resolution))
    {
        return 0;
    }
    return static_cast<u32>(std::countr_zero((resolution - 1u) / kTerrainPatchQuads)) + 1u;
}

u32 terrainNodesPerEdge(u32 resolution, u32 level) noexcept
{
    if (level >= terrainLodLevels(resolution))
    {
        return 0;
    }
    return ((resolution - 1u) / kTerrainPatchQuads) >> level;
}

usize terrainNodeBoundsOffset(u32 resolution, u32 level) noexcept
{
    usize offset = 0;
    for (u32 l = 0; l < level; ++l)
    {
        const usize edge = terrainNodesPerEdge(resolution, l);
        offset += edge * edge;
    }
    return offset;
}

usize terrainNodeCount(u32 resolution) noexcept
{
    return terrainNodeBoundsOffset(resolution, terrainLodLevels(resolution));
}

bool isValidTerrainData(const TerrainTileData& data) noexcept
{
    return isValidTerrainResolution(data.resolution) &&
           data.heights.size() == static_cast<usize>(data.resolution) * data.resolution &&
           validRange(data.minHeight, data.maxHeight) &&
           (data.layerWeights.empty() ||
            data.layerWeights.size() == terrainLayerWeightBytes(data.resolution)) &&
           (data.holes.empty() || data.holes.size() == terrainHoleBytes(data.resolution)) &&
           (data.overview.tiles == 0 || isValidTerrainOverview(data.overview));
}

bool isValidTerrainOverview(const TerrainOverview& overview) noexcept
{
    return std::has_single_bit(overview.tiles) && overview.tiles <= kMaxTerrainOverviewTiles &&
           validRange(overview.minHeight, overview.maxHeight) && overview.heights.size() == kOverviewSamples;
}

TerrainOverview makeTerrainOverview(std::span<const TerrainOverviewSource> tiles)
{
    TerrainOverview overview;
    const auto valid = [](const TerrainOverviewSource& tile) {
        return tile.data != nullptr && isValidTerrainData(*tile.data);
    };
    const auto first = std::ranges::find_if(tiles, valid);
    if (first == tiles.end() || !valid(tiles.front()))
    {
        return overview;
    }
    i32 minX = first->x;
    i32 minZ = first->z;
    i32 maxX = first->x;
    i32 maxZ = first->z;
    f32 lowest = first->data->minHeight;
    f32 highest = first->data->maxHeight;
    for (const TerrainOverviewSource& tile : tiles)
    {
        if (!valid(tile))
        {
            continue;
        }
        minX = std::min(minX, tile.x);
        minZ = std::min(minZ, tile.z);
        maxX = std::max(maxX, tile.x);
        maxZ = std::max(maxZ, tile.z);
        lowest = std::min(lowest, tile.data->minHeight);
        highest = std::max(highest, tile.data->maxHeight);
    }
    const i64 extent = std::max(i64{maxX} - minX, i64{maxZ} - minZ) + 1;
    if (extent > i64{kMaxTerrainOverviewTiles})
    {
        return overview;
    }
    overview.tiles = std::bit_ceil(static_cast<u32>(extent));
    overview.originX = minX - tiles.front().x;
    overview.originZ = minZ - tiles.front().z;
    overview.minHeight = lowest;
    overview.maxHeight = highest;
    overview.heights.resize(kOverviewSamples);
    std::vector<const TerrainTileData*> grid(static_cast<usize>(overview.tiles) * overview.tiles, nullptr);
    for (const TerrainOverviewSource& tile : tiles)
    {
        if (valid(tile))
        {
            grid[static_cast<usize>(tile.z - minZ) * overview.tiles + static_cast<usize>(tile.x - minX)] =
                tile.data;
        }
    }
    const f32 range = highest - lowest;
    const f32 scale = range > 0.0f ? 65535.0f / range : 0.0f;
    const f32 last = static_cast<f32>(kTerrainOverviewResolution - 1u);
    for (u32 sz = 0; sz < kTerrainOverviewResolution; ++sz)
    {
        for (u32 sx = 0; sx < kTerrainOverviewResolution; ++sx)
        {
            // Position in tiles from the square's corner; the far edge of the square belongs to its last
            // tile.
            const f32 px = static_cast<f32>(sx) / last * static_cast<f32>(overview.tiles);
            const f32 pz = static_cast<f32>(sz) / last * static_cast<f32>(overview.tiles);
            const u32 column = std::min(static_cast<u32>(px), overview.tiles - 1u);
            const u32 row = std::min(static_cast<u32>(pz), overview.tiles - 1u);
            f32 height = lowest;
            if (const TerrainTileData* data = grid[static_cast<usize>(row) * overview.tiles + column])
            {
                const f32 edge = static_cast<f32>(data->resolution - 1u);
                const f32 fx = std::clamp((px - static_cast<f32>(column)) * edge, 0.0f, edge);
                const f32 fz = std::clamp((pz - static_cast<f32>(row)) * edge, 0.0f, edge);
                const u32 x0 = std::min(static_cast<u32>(fx), data->resolution - 2u);
                const u32 z0 = std::min(static_cast<u32>(fz), data->resolution - 2u);
                const f32 tx = fx - static_cast<f32>(x0);
                const f32 tz = fz - static_cast<f32>(z0);
                const f32 front =
                    std::lerp(terrainSampleHeight(*data, x0, z0), terrainSampleHeight(*data, x0 + 1, z0), tx);
                const f32 back = std::lerp(terrainSampleHeight(*data, x0, z0 + 1),
                                           terrainSampleHeight(*data, x0 + 1, z0 + 1), tx);
                height = std::lerp(front, back, tz);
            }
            const f32 value = std::round((height - lowest) * scale);
            overview.heights[static_cast<usize>(sz) * kTerrainOverviewResolution + sx] =
                static_cast<u16>(std::clamp(value, 0.0f, 65535.0f));
        }
    }
    return overview;
}

TerrainTileData makeTerrainOverviewTile(const TerrainOverview& overview)
{
    TerrainTileData data;
    if (!isValidTerrainOverview(overview))
    {
        return data;
    }
    data.resolution = kTerrainOverviewResolution;
    data.minHeight = overview.minHeight;
    data.maxHeight = overview.maxHeight;
    data.heights = overview.heights;
    buildTerrainNodeBounds(data);
    return data;
}

bool terrainQuadIsHole(const TerrainTileData& data, u32 x, u32 z) noexcept
{
    if (data.holes.empty())
    {
        return false;
    }
    const usize quad = static_cast<usize>(z) * (data.resolution - 1u) + x;
    return (data.holes[quad / 8u] & (1u << (quad % 8u))) != 0;
}

void setTerrainHole(TerrainTileData& data, u32 x, u32 z, bool hole)
{
    if (data.holes.empty())
    {
        if (!hole)
        {
            return;
        }
        data.holes.assign(terrainHoleBytes(data.resolution), 0);
    }
    const usize quad = static_cast<usize>(z) * (data.resolution - 1u) + x;
    const auto bit = static_cast<u8>(1u << (quad % 8u));
    data.holes[quad / 8u] =
        static_cast<u8>(hole ? data.holes[quad / 8u] | bit : data.holes[quad / 8u] & ~bit);
}

bool terrainHasHoles(const TerrainTileData& data) noexcept
{
    return std::ranges::any_of(data.holes, [](u8 bits) { return bits != 0; });
}

bool terrainSampleIsHole(const TerrainTileData& data, u32 x, u32 z) noexcept
{
    if (data.holes.empty())
    {
        return false;
    }
    const u32 last = data.resolution - 1u;
    for (u32 qz = z == 0 ? 0 : z - 1u; qz <= std::min(z, last - 1u); ++qz)
    {
        for (u32 qx = x == 0 ? 0 : x - 1u; qx <= std::min(x, last - 1u); ++qx)
        {
            if (!terrainQuadIsHole(data, qx, qz))
            {
                return false;
            }
        }
    }
    return true;
}

std::vector<std::byte> makeTerrainHoleTexels(const TerrainTileData& data)
{
    std::vector<std::byte> texels;
    if (!terrainHasHoles(data))
    {
        return texels;
    }
    const u32 quads = data.resolution - 1u;
    texels.resize(static_cast<usize>(quads) * quads * 4u);
    for (u32 z = 0; z < quads; ++z)
    {
        for (u32 x = 0; x < quads; ++x)
        {
            const std::byte value = terrainQuadIsHole(data, x, z) ? std::byte{0} : std::byte{255};
            std::fill_n(texels.begin() +
                            static_cast<std::ptrdiff_t>((static_cast<usize>(z) * quads + x) * 4u),
                        4, value);
        }
    }
    return texels;
}

u8 terrainLayerWeight(const TerrainTileData& data, u32 x, u32 z, u32 layer) noexcept
{
    if (data.layerWeights.empty())
    {
        return layer == 0 ? u8{255} : u8{0};
    }
    const usize texels = static_cast<usize>(data.resolution) * data.resolution;
    const usize texel = static_cast<usize>(z) * data.resolution + x;
    return data.layerWeights[(layer / 4u) * texels * 4u + texel * 4u + layer % 4u];
}

void normalizeTerrainLayerWeights(u32 resolution, std::span<u8> weights) noexcept
{
    if (weights.size() != terrainLayerWeightBytes(resolution))
    {
        return;
    }
    const usize texels = static_cast<usize>(resolution) * resolution;
    const auto at = [&](usize texel, u32 layer) -> u8& {
        return weights[(layer / 4u) * texels * 4u + texel * 4u + layer % 4u];
    };
    for (usize texel = 0; texel < texels; ++texel)
    {
        u32 total = 0;
        for (u32 layer = 0; layer < kMaxTerrainLayers; ++layer)
        {
            total += at(texel, layer);
        }
        if (total == 255u)
        {
            continue;
        }
        if (total == 0u)
        {
            at(texel, 0) = 255;
            continue;
        }
        // Largest remainder: floor every share, then give the missing units to the largest remainders (lower
        // layers first on ties).
        std::array<u32, kMaxTerrainLayers> share{};
        std::array<u32, kMaxTerrainLayers> remainder{};
        u32 assigned = 0;
        for (u32 layer = 0; layer < kMaxTerrainLayers; ++layer)
        {
            const u32 scaled = static_cast<u32>(at(texel, layer)) * 255u;
            share[layer] = scaled / total;
            remainder[layer] = scaled % total;
            assigned += share[layer];
        }
        for (; assigned < 255u; ++assigned)
        {
            u32 best = 0;
            for (u32 layer = 1; layer < kMaxTerrainLayers; ++layer)
            {
                best = remainder[layer] > remainder[best] ? layer : best;
            }
            ++share[best];
            remainder[best] = 0;
        }
        for (u32 layer = 0; layer < kMaxTerrainLayers; ++layer)
        {
            at(texel, layer) = static_cast<u8>(share[layer]);
        }
    }
}

f32 terrainSampleHeight(const TerrainTileData& data, u32 x, u32 z) noexcept
{
    const u16 sample = data.heights[static_cast<usize>(z) * data.resolution + x];
    return data.minHeight + static_cast<f32>(sample) * (1.0f / 65535.0f) * (data.maxHeight - data.minHeight);
}

TerrainTileData makeTerrainTileData(u32 resolution, std::span<const f32> heights)
{
    TerrainTileData data;
    if (!isValidTerrainResolution(resolution) ||
        heights.size() != static_cast<usize>(resolution) * resolution)
    {
        return data;
    }
    f32 minimum = 0.0f;
    f32 maximum = 0.0f;
    for (usize i = 0; i < heights.size(); ++i)
    {
        if (!std::isfinite(heights[i]))
        {
            return data;
        }
        minimum = i == 0 ? heights[i] : std::min(minimum, heights[i]);
        maximum = i == 0 ? heights[i] : std::max(maximum, heights[i]);
    }
    return makeTerrainTileData(resolution, heights, minimum, maximum);
}

TerrainTileData makeTerrainTileData(u32 resolution, std::span<const f32> heights, f32 minHeight,
                                    f32 maxHeight)
{
    TerrainTileData data;
    if (!isValidTerrainResolution(resolution) ||
        heights.size() != static_cast<usize>(resolution) * resolution || !validRange(minHeight, maxHeight) ||
        !std::ranges::all_of(heights, [](f32 height) { return std::isfinite(height); }))
    {
        return data;
    }
    data.resolution = resolution;
    data.minHeight = minHeight;
    data.maxHeight = maxHeight;
    data.heights.resize(heights.size());
    const f32 range = maxHeight - minHeight;
    const f32 scale = range > 0.0f ? 65535.0f / range : 0.0f;
    for (usize i = 0; i < heights.size(); ++i)
    {
        const f32 value = std::round((heights[i] - minHeight) * scale);
        data.heights[i] = static_cast<u16>(std::clamp(value, 0.0f, 65535.0f));
    }
    buildTerrainNodeBounds(data);
    return data;
}

void buildTerrainNodeBounds(TerrainTileData& data)
{
    data.nodeBounds.clear();
    if (!isValidTerrainData(data))
    {
        return;
    }
    const u32 resolution = data.resolution;
    data.nodeBounds.resize(terrainNodeCount(resolution));
    const u32 finest = terrainNodesPerEdge(resolution, 0);
    for (u32 nz = 0; nz < finest; ++nz)
    {
        for (u32 nx = 0; nx < finest; ++nx)
        {
            u16 minimum = 0xFFFFu;
            u16 maximum = 0;
            for (u32 z = nz * kTerrainPatchQuads; z <= (nz + 1u) * kTerrainPatchQuads; ++z)
            {
                const u16* row = data.heights.data() + static_cast<usize>(z) * resolution;
                for (u32 x = nx * kTerrainPatchQuads; x <= (nx + 1u) * kTerrainPatchQuads; ++x)
                {
                    minimum = std::min(minimum, row[x]);
                    maximum = std::max(maximum, row[x]);
                }
            }
            data.nodeBounds[static_cast<usize>(nz) * finest + nx] = TerrainNodeBounds{minimum, maximum};
        }
    }
    const u32 levels = terrainLodLevels(resolution);
    for (u32 level = 1; level < levels; ++level)
    {
        const u32 edge = terrainNodesPerEdge(resolution, level);
        const u32 childEdge = edge * 2u;
        const usize offset = terrainNodeBoundsOffset(resolution, level);
        const usize childOffset = terrainNodeBoundsOffset(resolution, level - 1u);
        for (u32 nz = 0; nz < edge; ++nz)
        {
            for (u32 nx = 0; nx < edge; ++nx)
            {
                TerrainNodeBounds bounds{0xFFFFu, 0};
                for (u32 c = 0; c < 4; ++c)
                {
                    const u32 cx = nx * 2u + (c & 1u);
                    const u32 cz = nz * 2u + (c >> 1u);
                    const TerrainNodeBounds& child =
                        data.nodeBounds[childOffset + static_cast<usize>(cz) * childEdge + cx];
                    bounds.minimum = std::min(bounds.minimum, child.minimum);
                    bounds.maximum = std::max(bounds.maximum, child.maximum);
                }
                data.nodeBounds[offset + static_cast<usize>(nz) * edge + nx] = bounds;
            }
        }
    }
}

Expected<std::vector<std::byte>, TerrainDataError> encodeTerrainData(const TerrainTileData& data)
{
    if (!isValidTerrainData(data))
    {
        return unexpected(TerrainDataError::Invalid);
    }
    const usize heightBytes = data.heights.size() * sizeof(u16);
    const usize layerBytes = data.layerWeights.size();
    const usize holeBytes = terrainHasHoles(data) ? data.holes.size() : 0u;
    const usize overviewBytes = data.overview.tiles != 0 ? kOverviewBytes : 0u;
    std::vector<std::byte> bytes;
    bytes.reserve(kHeaderSize + 4 * kChunkHeaderSize + paddedSize(heightBytes) + layerBytes +
                  paddedSize(holeBytes) + paddedSize(overviewBytes) + kChecksumSize);
    BinaryWriter writer(bytes);
    writer.writeBytes(std::as_bytes(std::span(kMagic)));
    writer.write(kTerrainDataFormatVersion);
    writer.write(data.resolution);
    writer.write(data.minHeight);
    writer.write(data.maxHeight);
    writer.writeBytes(std::as_bytes(std::span(kHeightChunk)));
    writer.write(static_cast<u32>(heightBytes));
    for (const u16 height : data.heights)
    {
        writer.write(height);
    }
    for (usize pad = heightBytes; pad < paddedSize(heightBytes); ++pad)
    {
        writer.write(u8{0});
    }
    if (layerBytes != 0)
    {
        std::vector<u8> weights = data.layerWeights;
        normalizeTerrainLayerWeights(data.resolution, weights);
        writer.writeBytes(std::as_bytes(std::span(kLayerChunk)));
        writer.write(static_cast<u32>(layerBytes));
        writer.writeBytes(std::as_bytes(std::span(weights)));
    }
    if (holeBytes != 0)
    {
        writer.writeBytes(std::as_bytes(std::span(kHoleChunk)));
        writer.write(static_cast<u32>(holeBytes));
        writer.writeBytes(std::as_bytes(std::span(data.holes)));
        for (usize pad = holeBytes; pad < paddedSize(holeBytes); ++pad)
        {
            writer.write(u8{0});
        }
    }
    if (overviewBytes != 0)
    {
        const TerrainOverview& overview = data.overview;
        writer.writeBytes(std::as_bytes(std::span(kOverviewChunk)));
        writer.write(static_cast<u32>(overviewBytes));
        writer.write(overview.originX);
        writer.write(overview.originZ);
        writer.write(overview.tiles);
        writer.write(overview.minHeight);
        writer.write(overview.maxHeight);
        for (const u16 height : overview.heights)
        {
            writer.write(height);
        }
        for (usize pad = overviewBytes; pad < paddedSize(overviewBytes); ++pad)
        {
            writer.write(u8{0});
        }
    }
    writer.write(xxhash64(bytes));
    return bytes;
}

Expected<TerrainTileData, TerrainDataError> decodeTerrainData(std::span<const std::byte> bytes)
{
    if (bytes.size() < kMagic.size() || std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) != 0)
    {
        return unexpected(TerrainDataError::NotTerrain);
    }
    BinaryReader reader(bytes.subspan(kMagic.size()));
    u32 version = 0;
    if (!reader.read(version))
    {
        return unexpected(TerrainDataError::Truncated);
    }
    if (version != kTerrainDataFormatVersion)
    {
        return unexpected(TerrainDataError::Version);
    }
    if (bytes.size() < kHeaderSize + kChecksumSize)
    {
        return unexpected(TerrainDataError::Truncated);
    }
    u64 checksum = 0;
    std::memcpy(&checksum, bytes.data() + bytes.size() - kChecksumSize, kChecksumSize);
    if (checksum != xxhash64(bytes.first(bytes.size() - kChecksumSize)))
    {
        return unexpected(TerrainDataError::Checksum);
    }
    TerrainTileData data;
    reader.read(data.resolution);
    reader.read(data.minHeight);
    reader.read(data.maxHeight);
    if (!isValidTerrainResolution(data.resolution) || !validRange(data.minHeight, data.maxHeight))
    {
        return unexpected(TerrainDataError::Invalid);
    }
    const usize heightBytes = static_cast<usize>(data.resolution) * data.resolution * sizeof(u16);
    bool haveHeights = false;
    while (reader.remaining() > kChecksumSize)
    {
        if (reader.remaining() < kChecksumSize + kChunkHeaderSize)
        {
            return unexpected(TerrainDataError::Truncated);
        }
        std::array<char, 4> code{};
        u32 size = 0;
        reader.readBytes(std::as_writable_bytes(std::span(code)));
        reader.read(size);
        if (paddedSize(size) > reader.remaining() - kChecksumSize)
        {
            return unexpected(TerrainDataError::Truncated);
        }
        const std::span<const std::byte> payload = reader.view(paddedSize(size)).first(size);
        if (code == kLayerChunk)
        {
            if (!data.layerWeights.empty() || size != terrainLayerWeightBytes(data.resolution))
            {
                return unexpected(TerrainDataError::Invalid);
            }
            data.layerWeights.resize(size);
            std::memcpy(data.layerWeights.data(), payload.data(), size);
            continue;
        }
        if (code == kHoleChunk)
        {
            if (!data.holes.empty() || size != terrainHoleBytes(data.resolution))
            {
                return unexpected(TerrainDataError::Invalid);
            }
            data.holes.resize(size);
            std::memcpy(data.holes.data(), payload.data(), size);
            continue;
        }
        if (code == kOverviewChunk)
        {
            if (data.overview.tiles != 0 || size != kOverviewBytes)
            {
                return unexpected(TerrainDataError::Invalid);
            }
            BinaryReader chunk(payload);
            TerrainOverview overview;
            chunk.read(overview.originX);
            chunk.read(overview.originZ);
            chunk.read(overview.tiles);
            chunk.read(overview.minHeight);
            chunk.read(overview.maxHeight);
            overview.heights.resize(kOverviewSamples);
            std::memcpy(overview.heights.data(), payload.data() + 5 * sizeof(u32),
                        kOverviewSamples * sizeof(u16));
            if (!isValidTerrainOverview(overview))
            {
                return unexpected(TerrainDataError::Invalid);
            }
            data.overview = std::move(overview);
            continue;
        }
        if (code != kHeightChunk)
        {
            continue;
        }
        if (haveHeights || size != heightBytes)
        {
            return unexpected(TerrainDataError::Invalid);
        }
        haveHeights = true;
        data.heights.resize(heightBytes / sizeof(u16));
        std::memcpy(data.heights.data(), payload.data(), heightBytes);
    }
    if (!haveHeights)
    {
        return unexpected(TerrainDataError::Invalid);
    }
    buildTerrainNodeBounds(data);
    return data;
}

} // namespace illusion
