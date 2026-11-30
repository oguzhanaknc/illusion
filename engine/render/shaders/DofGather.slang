// The half-resolution depth of field (scatter-as-gather with separate near and far fields, Jimenez 2014):
// a prefilter of colour and circle of confusion, a ring gather per field, an optional 3x3 median, and the
// full-resolution composite. Samples are loaded, not filtered, so that results do not depend on the
// sampler's precision.

#include "DofCommon.slang"

Texture2D g_source : register(t0);
Texture2D g_second : register(t1);
Texture2D g_far : register(t2);
Texture2D g_near : register(t3);
SamplerState g_linearClamp : register(s0);
[[vk::image_format("rgba16f")]] RWTexture2D<float4> g_output : register(u0);

// Half-resolution colour (rgb) and the circle of confusion (a) of its nearest pixel, from the 2x2 pixels it
// covers; colours weighted by how close their blur is to that one, so a sharp edge does not bleed.
[shader("compute")]
[numthreads(8, 8, 1)]
void prefilterMain(uint3 id: SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_output.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
    {
        return;
    }
    const int2 last = int2(g_post.size.xy) - 1;
    float3 colors[4];
    float cocs[4];
    float reference = 1.0e9;
    for (uint i = 0; i < 4; ++i)
    {
        const int2 pixel = min(int2(id.xy * 2 + uint2(i & 1, i >> 1)), last);
        colors[i] = g_source.Load(int3(pixel, 0)).rgb;
        cocs[i] = g_second.Load(int3(pixel, 0)).r;
        reference = min(reference, cocs[i]);
    }
    float3 sum = 0.0;
    float weights = 0.0;
    for (uint i = 0; i < 4; ++i)
    {
        const float w = 1.0 / (1.0 + abs(cocs[i] - reference));
        sum += colors[i] * w;
        weights += w;
    }
    g_output[id.xy] = float4(sum / weights, reference);
}

// The far field (g_push.level 0: rgb, a = 1) or the near field (1: rgb, a = coverage) of each half-resolution
// pixel, gathered from the prefiltered image (t0) over the rings of the dilated tiles (t1).
[shader("compute")]
[numthreads(8, 8, 1)]
void gatherMain(uint3 id: SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_output.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
    {
        return;
    }
    const bool nearField = g_push.level != 0;
    const float4 centre = g_source.Load(int3(id.xy, 0));
    const float2 tile = g_second.Load(int3(int2(id.xy * 2 / kDofTileSize), 0)).rg;
    const float radius = nearField ? tile.r : tile.g;
    if (radius < 0.5)
    {
        g_output[id.xy] = nearField ? float4(0.0, 0.0, 0.0, 0.0) : float4(centre.rgb, 1.0);
        return;
    }
    const int rings = int(g_post.dofBlur.w);
    const int2 last = int2(width, height) - 1;
    float3 sum = 0.0;
    float weights = 0.0;
    for (int j = -rings; j <= rings; ++j)
    {
        for (int i = -rings; i <= rings; ++i)
        {
            float ring = 0.0;
            const float2 offset = bokehPoint(i, j, float(rings), ring) * radius; // full-resolution pixels
            const int2 at = clamp(int2(floor(float2(id.xy) + 0.5 + offset * 0.5)), int2(0, 0), last);
            const float4 tap = g_source.Load(int3(at, 0));
            const float distance = ring * radius;
            float w = 0.0;
            if (nearField)
            {
                // Each sample spreads over its own bokeh: the smaller it is, the denser it covers this pixel.
                const float blur = -tap.a;
                w = blur >= 0.5 ? saturate(blur - distance + 1.0) * (radius * radius) / (blur * blur) : 0.0;
            }
            else
            {
                w = tap.a > 0.0 ? saturate(tap.a - distance + 1.0) : 0.0;
            }
            sum += tap.rgb * w;
            weights += w;
        }
    }
    if (nearField)
    {
        const float samples = float((2 * rings + 1) * (2 * rings + 1));
        g_output[id.xy] = weights > 0.0 ? float4(sum / weights, saturate(weights / samples)) : float4(0.0, 0.0, 0.0, 0.0);
    }
    else
    {
        g_output[id.xy] = float4(weights > 0.0 ? sum / weights : centre.rgb, 1.0);
    }
}

// Per-channel median of the 3x3 neighbourhood (Paeth's 19-exchange network, Graphics Gems).
[shader("compute")]
[numthreads(8, 8, 1)]
void medianMain(uint3 id: SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_output.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
    {
        return;
    }
    const int2 last = int2(width, height) - 1;
    float4 v[9];
    for (int k = 0; k < 9; ++k)
    {
        const int2 at = clamp(int2(id.xy) + int2(k % 3 - 1, k / 3 - 1), int2(0, 0), last);
        v[k] = g_source.Load(int3(at, 0));
    }
    const int2 exchanges[19] = {int2(1, 2), int2(4, 5), int2(7, 8), int2(0, 1), int2(3, 4), int2(6, 7), int2(1, 2),
                                int2(4, 5), int2(7, 8), int2(0, 3), int2(5, 8), int2(4, 7), int2(3, 6), int2(1, 4),
                                int2(2, 5), int2(4, 7), int2(4, 2), int2(6, 4), int2(4, 2)};
    for (int e = 0; e < 19; ++e)
    {
        const float4 a = v[exchanges[e].x];
        const float4 b = v[exchanges[e].y];
        v[exchanges[e].x] = min(a, b);
        v[exchanges[e].y] = max(a, b);
    }
    g_output[id.xy] = v[4];
}

// Full-resolution result: the far blur over the image by the pixel's circle of confusion, then the near blur
// over that by its coverage. Sharp pixels no near blur covers are copied unchanged. The circle of confusion
// view shows near blue, far orange and sharp black instead.
[shader("compute")]
[numthreads(8, 8, 1)]
void compositeMain(uint3 id: SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= g_post.size.xy))
    {
        return;
    }
    const float4 color = g_source.Load(int3(id.xy, 0));
    const float coc = g_second.Load(int3(id.xy, 0)).r;
    if (g_post.dofBokeh.w > 0.5)
    {
        const float amount = abs(coc) < 0.5 ? 0.0 : saturate(abs(coc) / max(g_post.dofBlur.z, 1.0));
        const float3 tint = coc < 0.0 ? float3(0.1, 0.35, 1.0) : float3(1.0, 0.55, 0.1);
        g_output[id.xy] = float4(tint * amount, 1.0);
        return;
    }
    uint halfWidth;
    uint halfHeight;
    g_far.GetDimensions(halfWidth, halfHeight);
    const float2 uv = (float2(id.xy) + 0.5) * 0.5 / float2(halfWidth, halfHeight);
    const float4 nearBlur = g_near.SampleLevel(g_linearClamp, uv, 0.0);
    if (abs(coc) < 0.5 && nearBlur.a <= 0.0)
    {
        g_output[id.xy] = color;
        return;
    }
    const float3 farBlur = g_far.SampleLevel(g_linearClamp, uv, 0.0).rgb;
    float3 result = lerp(color.rgb, farBlur, saturate((coc - 0.5) * 0.5));
    result = lerp(result, nearBlur.rgb, nearBlur.a);
    g_output[id.xy] = float4(result, color.a);
}
