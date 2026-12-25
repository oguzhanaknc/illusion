// Bake of irradiance volume probes: the surfaces a probe sees, resampled into its octahedral surface map
// (ProbeSurface in ProbeData.hpp), which IrradianceRelight.slang lights while the game runs
// (docs/adr/0077-live-irradiance-volumes.md).

#include "IrradianceBakeCommon.slang"
#include "Octahedral.slang"

Texture2DArray<float4> g_unlitCapture : register(t0);    // rgb: base colour + emission, a: 1 for a back face
Texture2DArray<float4> g_normalCapture : register(t1);   // rgb: world normal * 0.5 + 0.5
Texture2DArray<float4> g_emissionCapture : register(t2); // rgb: emission, of unlit materials the whole colour
Texture2DArray<float> g_surfaceDistance : register(t3);  // metres, g_bake.maxDistance for the sky
RWStructuredBuffer<uint4> g_surfaceOutput : register(u0); // kSurfaceTexels squared per probe

static const uint kSurfaceTexels = 12;
static const uint kSamples = 4; // squared per texel

uint packUnorm8(float3 color, float alpha)
{
    const uint4 bytes = uint4(round(saturate(float4(color, alpha)) * 255.0));
    return bytes.x | (bytes.y << 8) | (bytes.z << 16) | (bytes.w << 24);
}

// R11G11B10 float, as glm::packF2x11_1x10: the half's sign dropped and its mantissa cut to 6 (5) bits.
uint packRadiance(float3 color)
{
    const float3 bounded = clamp(color, 0.0, 64000.0);
    const uint redGreen = packHalf2x16(bounded.xy);
    const uint blue = packHalf2x16(float2(bounded.z, 0.0));
    return ((redGreen & 0xFFFFu) >> 4) | ((redGreen >> 20) << 11) | ((blue >> 5) << 22);
}

[shader("compute")]
[numthreads(4, 4, 1)]
void surfaceMapMain(uint3 id: SV_DispatchThreadID)
{
    float3 albedo = float3(0.0, 0.0, 0.0);
    float3 emission = float3(0.0, 0.0, 0.0);
    float3 normal = float3(0.0, 0.0, 0.0);
    float distance = 0.0;
    float surfaces = 0.0;
    for (uint i = 0; i < kSamples * kSamples; ++i)
    {
        const float2 offset = (float2(float(i % kSamples), float(i / kSamples)) + 0.5) / float(kSamples);
        const float3 direction = octahedralDecode((float2(id.xy) + offset) / float(kSurfaceTexels) * 2.0 - 1.0);
        const int4 texel = int4(int3(directionTexel(direction)), 0);
        const float seen = g_surfaceDistance.Load(texel);
        if (seen >= g_bake.maxDistance)
        {
            continue;
        }
        surfaces += 1.0;
        distance += seen;
        const float4 unlit = g_unlitCapture.Load(texel);
        if (unlit.a > 0.5) // the inside of geometry is black
        {
            normal -= direction;
            continue;
        }
        // Decals and particles that glow are in both captures, so they are light and not colour.
        const float3 emitted = g_emissionCapture.Load(texel).rgb;
        albedo += saturate(unlit.rgb - emitted);
        emission += emitted;
        normal += g_normalCapture.Load(texel).rgb * 2.0 - 1.0;
    }
    uint4 packed = uint4(0u, 0u, 0u, 0u);
    if (surfaces > 0.0)
    {
        const float normalLength = length(normal);
        const float2 centre = (float2(id.xy) + 0.5) / float(kSurfaceTexels) * 2.0 - 1.0;
        const float3 facing = normalLength > 1e-4 ? normal / normalLength : -octahedralDecode(centre);
        const uint2 encoded = uint2(round(saturate(octahedralEncode(facing) * 0.5 + 0.5) * 65535.0));
        packed = uint4(packUnorm8(albedo / surfaces, surfaces / float(kSamples * kSamples)),
                       encoded.x | (encoded.y << 16), asuint(distance / surfaces), packRadiance(emission / surfaces));
    }
    g_surfaceOutput[(g_bake.probe * kSurfaceTexels + id.y) * kSurfaceTexels + id.x] = packed;
}
