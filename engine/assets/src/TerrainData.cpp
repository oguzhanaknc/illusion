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
           validRange(data.minHeight, data.maxHeight);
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
    std::vector<std::byte> bytes;
    bytes.reserve(kHeaderSize + kChunkHeaderSize + paddedSize(heightBytes) + kChecksumSize);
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
