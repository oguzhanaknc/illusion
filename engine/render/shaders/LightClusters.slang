// Clustered light lists (docs/adr/0072-clustered-lights-reflections-and-sky-lighting.md). Constants and the
// grid layout must match engine/render/src/LightClusters.hpp.

#pragma once

static const uint kClusterTilesX = 32;
static const uint kClusterTilesY = 18;
static const uint kClusterSlices = 32;
static const uint kClusterCount = kClusterTilesX * kClusterTilesY * kClusterSlices;
static const float kClusterNear = 0.25;
static const float kClusterFar = 400.0;
static const uint kClusterOffsetBits = 20;

// The cluster of a surface at screen position @p uv (0 to 1, y down) and @p viewDepth metres along the
// camera's forward axis.
uint clusterIndex(float2 uv, float viewDepth)
{
    const uint2 tile = min(uint2(saturate(uv) * float2(kClusterTilesX, kClusterTilesY)),
                           uint2(kClusterTilesX - 1, kClusterTilesY - 1));
    uint slice = 0u;
    if (viewDepth >= kClusterNear)
    {
        const float scale = float(kClusterSlices - 1) / log(kClusterFar / kClusterNear);
        slice = min(1u + uint(floor(log(viewDepth / kClusterNear) * scale)), kClusterSlices - 1u);
    }
    return (slice * kClusterTilesY + tile.y) * kClusterTilesX + tile.x;
}

// The light list of cluster @p cluster in @p grid: x the index of its first entry in @p grid, y its length.
uint2 clusterLights(StructuredBuffer<uint> grid, uint cluster)
{
    const uint entry = grid[cluster];
    return uint2(kClusterCount + (entry & ((1u << kClusterOffsetBits) - 1u)), entry >> kClusterOffsetBits);
}
