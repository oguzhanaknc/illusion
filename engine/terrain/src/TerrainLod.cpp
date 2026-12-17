#include <illusion/terrain/TerrainLod.hpp>

#include <algorithm>
#include <cmath>

namespace illusion
{
namespace
{

// terrainLodDistance() from @p camera to the nearest point of the box's rectangle in X and Z.
f32 lodDistanceTo(const Vec3& camera, const Aabb& box, f32 morphHeight) noexcept
{
    return terrainLodDistance(camera, std::clamp(camera.x, box.min.x, box.max.x),
                              std::clamp(camera.z, box.min.z, box.max.z), morphHeight);
}

constexpr f32 kNoMorph = 3.0e38f;

struct PendingNode
{
    u32 level = 0;
    u32 x = 0;
    u32 z = 0;
};

} // namespace

TerrainLodRanges terrainLodRanges(const TerrainLodSettings& settings) noexcept
{
    TerrainLodRanges ranges;
    const u32 levels = terrainLodLevels(settings.resolution);
    if (levels == 0 || !(settings.tileSize > 0.0f) || !std::isfinite(settings.tileSize))
    {
        return ranges;
    }
    const f32 ratio =
        std::isfinite(settings.morphRatio) ? std::clamp(settings.morphRatio, 0.05f, 0.5f) : 0.35f;
    const f32 finestSize =
        settings.tileSize * static_cast<f32>(kTerrainPatchQuads) / static_cast<f32>(settings.resolution - 1u);
    // A node's parent reaches at most its diagonal (about 2.83 finest sizes, scaled by the level) beyond the
    // finer range; it must stay short of the coarser level's morph zone, or edges stop matching.
    const f32 minimum = 3.0f * finestSize / (1.0f - ratio);
    const f32 base = std::isfinite(settings.lodDistance) ? std::max(settings.lodDistance, minimum) : minimum;
    ranges.levels = levels;
    f32 previous = 0.0f;
    for (u32 level = 0; level < levels; ++level)
    {
        const f32 range = base * static_cast<f32>(1u << level);
        ranges.range[level] = range;
        ranges.morphStart[level] = range - ratio * (range - previous);
        previous = range;
    }
    return ranges;
}

f32 terrainMorphFactor(f32 distance, f32 morphStart, f32 morphEnd) noexcept
{
    const f32 span = morphEnd - morphStart;
    if (!(span > 0.0f))
    {
        return distance >= morphEnd ? 1.0f : 0.0f;
    }
    return std::clamp((distance - morphStart) / span, 0.0f, 1.0f);
}

u32 selectTerrainNodes(const TerrainLodSettings& settings, std::span<const TerrainSelectionTile> tiles,
                       const TerrainSelectionView& view, std::span<TerrainNode> out) noexcept
{
    const TerrainLodRanges ranges = terrainLodRanges(settings);
    if (ranges.levels == 0)
    {
        return 0;
    }
    const u32 resolution = settings.resolution;
    const u32 shadowViews = std::min(static_cast<u32>(view.shadowViews.size()), kMaxTerrainShadowViews);
    const u32 root = ranges.levels - 1u;
    const f32 finestSize =
        settings.tileSize * static_cast<f32>(kTerrainPatchQuads) / static_cast<f32>(resolution - 1u);
    const auto usable = [resolution](const TerrainSelectionTile& tile) {
        return tile.data != nullptr && tile.data->resolution == resolution &&
               tile.data->nodeBounds.size() == terrainNodeCount(resolution);
    };
    f32 lowest = 0.0f;
    f32 highest = 0.0f;
    bool any = false;
    for (const TerrainSelectionTile& tile : tiles)
    {
        if (usable(tile))
        {
            const f32 low = tile.corner.y + tile.data->minHeight;
            const f32 high = tile.corner.y + tile.data->maxHeight;
            lowest = any ? std::min(lowest, low) : low;
            highest = any ? std::max(highest, high) : high;
            any = true;
        }
    }
    const f32 morphHeight = view.camera.y - std::clamp(view.camera.y, lowest, highest);
    u32 count = 0;
    for (const TerrainSelectionTile& tile : tiles)
    {
        if (!usable(tile))
        {
            continue;
        }
        const TerrainTileData& data = *tile.data;
        const f32 heightScale = (data.maxHeight - data.minHeight) * (1.0f / 65535.0f);
        // Depth-first with children pushed in reverse, so nodes come out in quadrant order. Each level adds
        // at most three pending siblings.
        std::array<PendingNode, 4 * kMaxTerrainLodLevels> stack{};
        u32 top = 0;
        stack[top++] = PendingNode{root, 0, 0};
        while (top > 0)
        {
            const PendingNode node = stack[--top];
            const u32 edge = terrainNodesPerEdge(resolution, node.level);
            const TerrainNodeBounds& heights =
                data.nodeBounds[terrainNodeBoundsOffset(resolution, node.level) +
                                static_cast<usize>(node.z) * edge + node.x];
            const f32 size = finestSize * static_cast<f32>(1u << node.level);
            TerrainNode selected;
            selected.origin = Vec3(tile.corner.x + static_cast<f32>(node.x) * size, tile.corner.y,
                                   tile.corner.z + static_cast<f32>(node.z) * size);
            selected.size = size;
            selected.minY = tile.corner.y + data.minHeight + static_cast<f32>(heights.minimum) * heightScale;
            selected.maxY = tile.corner.y + data.minHeight + static_cast<f32>(heights.maximum) * heightScale;
            const Aabb box = selected.bounds();
            u32 passes = view.frustum != nullptr && view.frustum->intersects(box) ? 1u : 0u;
            for (u32 i = 0; i < shadowViews; ++i)
            {
                if ((view.shadowMask & (1u << i)) != 0 && view.shadowViews[i].intersects(box))
                {
                    passes |= 2u << i;
                }
            }
            if (passes == 0)
            {
                continue;
            }
            if (node.level > 0 &&
                lodDistanceTo(view.camera, box, morphHeight) < ranges.range[node.level - 1u])
            {
                for (u32 c = 4; c-- > 0;)
                {
                    stack[top++] =
                        PendingNode{node.level - 1u, node.x * 2u + (c & 1u), node.z * 2u + (c >> 1u)};
                }
                continue;
            }
            selected.tile = tile.id;
            selected.level = node.level;
            selected.passes = passes;
            selected.morphHeight = morphHeight;
            // The coarsest level has nothing to morph towards; its neighbours are of the same level.
            const bool coarsest = node.level == root;
            selected.morphStart = coarsest ? kNoMorph : ranges.morphStart[node.level];
            selected.morphEnd = coarsest ? kNoMorph : ranges.range[node.level];
            if (count < out.size())
            {
                out[count] = selected;
            }
            ++count;
        }
    }
    return count;
}

MeshData makeTerrainPatchMesh()
{
    constexpr u32 kEdge = kTerrainPatchQuads + 1u;
    MeshData mesh;
    mesh.vertices.reserve(static_cast<usize>(kEdge) * kEdge);
    for (u32 z = 0; z < kEdge; ++z)
    {
        for (u32 x = 0; x < kEdge; ++x)
        {
            const Vec2 uv(static_cast<f32>(x) / static_cast<f32>(kTerrainPatchQuads),
                          static_cast<f32>(z) / static_cast<f32>(kTerrainPatchQuads));
            mesh.vertices.push_back(Vertex{.position = Vec3(uv.x, 0.0f, uv.y),
                                           .normal = Vec3(0.0f, 1.0f, 0.0f),
                                           .tangent = Vec4(1.0f, 0.0f, 0.0f, 1.0f),
                                           .uv = uv});
        }
    }
    mesh.indices.reserve(static_cast<usize>(kTerrainPatchQuads) * kTerrainPatchQuads * 6u);
    for (u32 z = 0; z < kTerrainPatchQuads; ++z)
    {
        for (u32 x = 0; x < kTerrainPatchQuads; ++x)
        {
            const u32 a = z * kEdge + x;
            const u32 b = a + 1u;
            const u32 c = a + kEdge;
            const u32 d = c + 1u;
            for (const u32 index : {a, c, d, a, d, b})
            {
                mesh.indices.push_back(index);
            }
        }
    }
    Submesh submesh;
    submesh.indexCount = static_cast<u32>(mesh.indices.size());
    mesh.submeshes.push_back(submesh);
    mesh.computeBounds();
    return mesh;
}

} // namespace illusion
