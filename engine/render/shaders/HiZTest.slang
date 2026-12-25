// The occlusion test against a Hi-Z pyramid (HiZ.slang), shared by OcclusionCull.slang and Grass.slang.

#pragma once

// True if @p sphere (centre, radius) is certainly hidden behind the depth in @p hiz as seen through
// @p viewProjection. @p hizInfo: xy: size of Hi-Z level 0, z: level count.
bool occluded(float4 sphere, float4x4 viewProjection, Texture2D<float> hiz, float4 hizInfo)
{
    float2 lower = 1.0;
    float2 upper = 0.0;
    float closest = 0.0; // reversed-Z: larger is closer
    for (uint corner = 0; corner < 8; ++corner)
    {
        const float3 offset = float3((corner & 1u) != 0 ? 1.0 : -1.0, (corner & 2u) != 0 ? 1.0 : -1.0,
                                     (corner & 4u) != 0 ? 1.0 : -1.0);
        const float4 clip = mul(viewProjection, float4(sphere.xyz + offset * sphere.w, 1.0));
        if (clip.w <= 1e-5)
        {
            return false; // reaches the camera plane: cannot be bounded on screen
        }
        const float3 ndc = clip.xyz / clip.w;
        const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
        lower = min(lower, uv);
        upper = max(upper, uv);
        closest = max(closest, ndc.z);
    }
    lower = saturate(lower);
    upper = saturate(upper);
    if (any(upper <= lower))
    {
        return false; // off screen for this camera: no information
    }
    // The level where the rectangle covers at most two texels in each direction.
    const float2 sizePixels = (upper - lower) * hizInfo.xy;
    const float maxLevel = hizInfo.z - 1.0;
    const uint level = uint(clamp(ceil(log2(max(max(sizePixels.x, sizePixels.y), 1.0))), 0.0, maxLevel));
    const int2 levelSize = max(int2(hizInfo.xy) >> level, int2(1, 1));
    const int2 first = clamp(int2(lower * float2(levelSize)), int2(0, 0), levelSize - 1);
    const int2 last = clamp(int2(upper * float2(levelSize)), int2(0, 0), levelSize - 1);
    const float farthest =
        min(min(hiz.Load(int3(first, int(level))), hiz.Load(int3(int2(last.x, first.y), int(level)))),
            min(hiz.Load(int3(int2(first.x, last.y), int(level))), hiz.Load(int3(last, int(level)))));
    return closest < farthest;
}
