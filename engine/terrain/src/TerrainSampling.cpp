#include <illusion/terrain/TerrainSampling.hpp>

#include <algorithm>
#include <cmath>

namespace illusion
{
namespace
{

struct Cell
{
    u32 x = 0;
    u32 z = 0;
    f32 fx = 0.0f;
    f32 fz = 0.0f;
};

std::optional<Cell> cellAt(const TerrainTileData& data, f32 tileSize, f32 x, f32 z) noexcept
{
    const f32 spacing = terrainSampleSpacing(tileSize, data.resolution);
    if (!(spacing > 0.0f) || !isValidTerrainData(data) || !std::isfinite(x) || !std::isfinite(z) ||
        x < 0.0f || z < 0.0f || x > tileSize || z > tileSize)
    {
        return std::nullopt;
    }
    const u32 last = data.resolution - 2u;
    const f32 sx = x / spacing;
    const f32 sz = z / spacing;
    Cell cell;
    cell.x = std::min(static_cast<u32>(sx), last);
    cell.z = std::min(static_cast<u32>(sz), last);
    cell.fx = std::clamp(sx - static_cast<f32>(cell.x), 0.0f, 1.0f);
    cell.fz = std::clamp(sz - static_cast<f32>(cell.z), 0.0f, 1.0f);
    return cell;
}

} // namespace

f32 terrainSampleSpacing(f32 tileSize, u32 resolution) noexcept
{
    return isValidTerrainResolution(resolution) ? tileSize / static_cast<f32>(resolution - 1u) : 0.0f;
}

std::optional<f32> terrainHeightAt(const TerrainTileData& data, f32 tileSize, f32 x, f32 z) noexcept
{
    const std::optional<Cell> cell = cellAt(data, tileSize, x, z);
    if (!cell)
    {
        return std::nullopt;
    }
    const f32 h00 = terrainSampleHeight(data, cell->x, cell->z);
    const f32 h11 = terrainSampleHeight(data, cell->x + 1u, cell->z + 1u);
    if (cell->fz >= cell->fx)
    {
        const f32 h01 = terrainSampleHeight(data, cell->x, cell->z + 1u);
        return h00 + cell->fz * (h01 - h00) + cell->fx * (h11 - h01);
    }
    const f32 h10 = terrainSampleHeight(data, cell->x + 1u, cell->z);
    return h00 + cell->fx * (h10 - h00) + cell->fz * (h11 - h10);
}

std::optional<Vec3> terrainNormalAt(const TerrainTileData& data, f32 tileSize, f32 x, f32 z) noexcept
{
    const std::optional<Cell> cell = cellAt(data, tileSize, x, z);
    if (!cell)
    {
        return std::nullopt;
    }
    const f32 spacing = terrainSampleSpacing(tileSize, data.resolution);
    const f32 h00 = terrainSampleHeight(data, cell->x, cell->z);
    const f32 h11 = terrainSampleHeight(data, cell->x + 1u, cell->z + 1u);
    Vec3 normal;
    if (cell->fz >= cell->fx)
    {
        const f32 h01 = terrainSampleHeight(data, cell->x, cell->z + 1u);
        normal = Vec3((h01 - h11) / spacing, 1.0f, (h00 - h01) / spacing);
    }
    else
    {
        const f32 h10 = terrainSampleHeight(data, cell->x + 1u, cell->z);
        normal = Vec3((h00 - h10) / spacing, 1.0f, (h10 - h11) / spacing);
    }
    return glm::normalize(normal);
}

Vec3 terrainSampleNormal(const TerrainTileData& data, f32 spacing, u32 x, u32 z) noexcept
{
    const u32 last = data.resolution - 1u;
    const u32 x0 = x > 0 ? x - 1u : x;
    const u32 x1 = x < last ? x + 1u : x;
    const u32 z0 = z > 0 ? z - 1u : z;
    const u32 z1 = z < last ? z + 1u : z;
    const f32 dx = (terrainSampleHeight(data, x1, z) - terrainSampleHeight(data, x0, z)) /
                   (static_cast<f32>(x1 - x0) * spacing);
    const f32 dz = (terrainSampleHeight(data, x, z1) - terrainSampleHeight(data, x, z0)) /
                   (static_cast<f32>(z1 - z0) * spacing);
    return glm::normalize(Vec3(-dx, 1.0f, -dz));
}

std::vector<std::byte> makeTerrainHeightTexels(const TerrainTileData& data, f32 tileSize)
{
    std::vector<std::byte> texels;
    const f32 spacing = terrainSampleSpacing(tileSize, data.resolution);
    if (!isValidTerrainData(data) || !(spacing > 0.0f))
    {
        return texels;
    }
    const u32 resolution = data.resolution;
    texels.resize(static_cast<usize>(resolution) * resolution * 4u);
    const auto unorm = [](f32 value) {
        return static_cast<std::byte>(
            static_cast<u32>(std::lround(std::clamp(value * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f)));
    };
    for (u32 z = 0; z < resolution; ++z)
    {
        for (u32 x = 0; x < resolution; ++x)
        {
            const usize index = static_cast<usize>(z) * resolution + x;
            const u32 height = data.heights[index];
            const Vec3 normal = terrainSampleNormal(data, spacing, x, z);
            std::byte* texel = texels.data() + index * 4u;
            texel[0] = static_cast<std::byte>(height >> 8u);
            texel[1] = static_cast<std::byte>(height & 0xFFu);
            texel[2] = unorm(normal.x);
            texel[3] = unorm(normal.z);
        }
    }
    return texels;
}

} // namespace illusion
