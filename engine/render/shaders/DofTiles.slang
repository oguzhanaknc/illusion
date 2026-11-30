// Tiles of the depth of field: the largest near (r) and far (g) circle of confusion radius of every 16x16
// pixels (tilesMain), then each tile's largest over its 3x3 neighbourhood (dilateMain), so that a blurred
// foreground spreads over the sharp pixels next to it.

#include "DofCommon.slang"

Texture2D g_source : register(t0); // tilesMain: the circle of confusion; dilateMain: the tiles
[[vk::image_format("rg16f")]] RWTexture2D<float2> g_tiles : register(u0);

[shader("compute")]
[numthreads(8, 8, 1)]
void tilesMain(uint3 id: SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_tiles.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
    {
        return;
    }
    const int2 last = int2(g_post.size.xy) - 1;
    float nearRadius = 0.0;
    float farRadius = 0.0;
    for (uint y = 0; y < kDofTileSize; ++y)
    {
        for (uint x = 0; x < kDofTileSize; ++x)
        {
            const int2 pixel = min(int2(id.xy * kDofTileSize + uint2(x, y)), last);
            const float coc = g_source.Load(int3(pixel, 0)).r;
            nearRadius = max(nearRadius, -coc);
            farRadius = max(farRadius, coc);
        }
    }
    g_tiles[id.xy] = float2(nearRadius, farRadius);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void dilateMain(uint3 id: SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_tiles.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
    {
        return;
    }
    const int2 last = int2(width, height) - 1;
    float2 largest = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            const int2 tile = clamp(int2(id.xy) + int2(x, y), int2(0, 0), last);
            largest = max(largest, g_source.Load(int3(tile, 0)).rg);
        }
    }
    g_tiles[id.xy] = largest;
}
