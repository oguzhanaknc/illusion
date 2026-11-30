// Tiles of the motion blur (docs/adr/0067): the longest blur of every 8x8 pixels (tilesMain), of every tile
// of motionTiles.x pixels from those blocks (reduceMain), and over each tile's 3x3 neighbours
// (neighbourMain), so that a blur spills past an object's silhouette into the tiles next to it.

#include "PostCommon.slang"

Texture2D g_source : register(t0);
[[vk::image_format("rg16f")]] RWTexture2D<float2> g_tiles : register(u0);

// The longer of two blurs; the first on a tie, so that every order of the same values gives one result.
float2 longer(float2 a, float2 b)
{
    return dot(b, b) > dot(a, a) ? b : a;
}

// The longest blur of every 8x8 pixels. g_source: the velocities.
[shader("compute")]
[numthreads(8, 8, 1)]
void tilesMain(uint3 id: SV_DispatchThreadID)
{
    const uint2 count = uint2((g_post.size.xy + 7.0) / 8.0);
    if (any(id.xy >= count))
    {
        return;
    }
    const int2 last = int2(g_post.size.xy) - 1;
    float2 result = 0.0;
    for (uint y = 0; y < 8; ++y)
    {
        for (uint x = 0; x < 8; ++x)
        {
            const int2 pixel = min(int2(id.xy * 8 + uint2(x, y)), last);
            result = longer(result, g_source.Load(int3(pixel, 0)).rg);
        }
    }
    g_tiles[id.xy] = result;
}

// The longest blur of every tile from the 8x8 blocks it covers (motionTiles.y per side). g_source: blocks.
[shader("compute")]
[numthreads(8, 8, 1)]
void reduceMain(uint3 id: SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= g_post.motionTiles.zw))
    {
        return;
    }
    const uint blocks = uint(g_post.motionTiles.y);
    const int2 last = int2((g_post.size.xy + 7.0) / 8.0) - 1;
    float2 result = 0.0;
    for (uint y = 0; y < blocks; ++y)
    {
        for (uint x = 0; x < blocks; ++x)
        {
            const int2 block = min(int2(id.xy * blocks + uint2(x, y)), last);
            result = longer(result, g_source.Load(int3(block, 0)).rg);
        }
    }
    g_tiles[id.xy] = result;
}

// The longest blur over every tile's 3x3 neighbours: no blur reaches farther than a tile. g_source: tiles.
[shader("compute")]
[numthreads(8, 8, 1)]
void neighbourMain(uint3 id: SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= g_post.motionTiles.zw))
    {
        return;
    }
    const int2 last = int2(g_post.motionTiles.zw) - 1;
    float2 result = 0.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            const int2 tile = clamp(int2(id.xy) + int2(x, y), int2(0, 0), last);
            result = longer(result, g_source.Load(int3(tile, 0)).rg);
        }
    }
    g_tiles[id.xy] = result;
}
