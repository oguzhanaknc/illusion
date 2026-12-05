// Bake of irradiance volume probes: a capture's distances resampled into the probe's octahedral map
// (docs/adr/0073-reflection-and-irradiance-probes.md).

#include "IrradianceBakeCommon.slang"

Texture2DArray<float> g_distanceCapture : register(t0);
RWStructuredBuffer<float2> g_distanceOutput : register(u0); // kDistanceTexels squared per probe

float2 signNotZero(float2 v)
{
    return float2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}

float3 octahedralDecode(float2 e)
{
    float3 v = float3(e, 1.0 - abs(e.x) - abs(e.y));
    if (v.z < 0.0)
    {
        v.xy = (1.0 - abs(v.yx)) * signNotZero(v.xy);
    }
    return normalize(v);
}

// The interior texel whose value the texel @p texel of the map holds: itself, or for a border texel the one
// across the octahedron's fold, so that bilinear filtering is continuous over the edges.
uint2 interiorTexel(uint2 texel)
{
    const uint last = kDistanceTexels - 1u;
    const bool left = texel.x == 0u;
    const bool right = texel.x == last;
    const bool top = texel.y == 0u;
    const bool bottom = texel.y == last;
    if ((left || right) && (top || bottom))
    {
        return uint2(left ? last - 1u : 1u, top ? last - 1u : 1u);
    }
    if (top || bottom)
    {
        return uint2(last - texel.x, top ? 1u : last - 1u);
    }
    if (left || right)
    {
        return uint2(left ? 1u : last - 1u, last - texel.y);
    }
    return texel;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void distanceMapMain(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= kDistanceTexels))
    {
        return;
    }
    const float interior = float(kDistanceTexels - 2u);
    const float2 centre = float2(interiorTexel(id.xy)) - 1.0 + 0.5;
    // 4 x 4 samples over two texels around the centre filter the distances, which Chebyshev's test needs.
    float2 moments = float2(0.0, 0.0);
    for (uint j = 0; j < 4u; ++j)
    {
        for (uint i = 0; i < 4u; ++i)
        {
            const float2 offset = (float2(float(i), float(j)) + 0.5) / 4.0 * 2.0 - 1.0;
            const float2 e = clamp((centre + offset) / interior, 0.0, 1.0) * 2.0 - 1.0;
            const float distance = g_distanceCapture.Load(int4(int3(directionTexel(octahedralDecode(e))), 0));
            moments += float2(distance, distance * distance);
        }
    }
    g_distanceOutput[g_bake.probe * kDistanceTexels * kDistanceTexels + id.y * kDistanceTexels + id.x] =
        moments / 16.0;
}
