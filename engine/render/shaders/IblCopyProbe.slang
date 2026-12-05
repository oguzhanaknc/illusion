// Baked reflection probe data (docs/adr/0073-reflection-and-irradiance-probes.md) copied into a slot of the probe
// cube map array: the six faces of a 2D array texture (RGBA16F or BC6H), one output mip per dispatch.
// BakeParams::roughness holds the source level of the same roughness, BakeParams::sourceSize its mip 0 size; when
// the sizes match a texel is copied, otherwise the source is resampled within its face.

#include "IblCommon.slang"

Texture2DArray<float4> g_source : register(t0);
SamplerState g_sampler : register(s0);
[[vk::image_format("rgba16f")]] RWTexture2DArray<float4> g_outputCube : register(u0);

[shader("compute")]
[numthreads(8, 8, 1)]
void copyProbe(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= g_params.size))
    {
        return;
    }
    const float lod = g_params.roughness;
    const uint sourceSize = uint(g_params.sourceSize);
    const uint level = uint(lod);
    float3 color;
    if (float(level) == lod && max(sourceSize >> level, 1u) == g_params.size)
    {
        color = g_source.Load(int4(int2(id.xy), int(id.z), int(level))).rgb;
    }
    else
    {
        // Clamped half a texel inside the coarser of the two levels, so the face never wraps around.
        const float coarse = float(max(sourceSize >> uint(ceil(lod)), 1u));
        const float2 uv = clamp((float2(id.xy) + 0.5) / float(g_params.size), 0.5 / coarse, 1.0 - 0.5 / coarse);
        color = g_source.SampleLevel(g_sampler, float3(uv, float(id.z)), lod).rgb;
    }
    const bool finite = all(color == color) && all(abs(color) < 65000.0);
    g_outputCube[id] = float4(finite ? max(color, 0.0) : 0.0, 1.0);
}
