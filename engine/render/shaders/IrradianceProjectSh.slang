// Bake of irradiance volume probes: a capture projected into the probe's L2 SH, with the share of back faces
// that marks a dead probe (docs/adr/0073-reflection-and-irradiance-probes.md).

#include "IrradianceBakeCommon.slang"

Texture2DArray<float4> g_projectColor : register(t0);
RWStructuredBuffer<float4> g_shOutput : register(u0); // kShTexels per probe

groupshared float g_sums[kProjectThreads][29]; // 27 coefficients, back-face and total solid angle

[shader("compute")]
[numthreads(kProjectThreads, 1, 1)]
void projectShMain(uint3 thread: SV_GroupThreadID)
{
    float sums[29];
    for (uint k = 0; k < 29u; ++k)
    {
        sums[k] = 0.0;
    }
    const uint faceTexels = g_bake.size * g_bake.size;
    const float texelArea = 4.0 / float(faceTexels); // in the uv square of a face
    for (uint i = thread.x; i < 6u * faceTexels; i += kProjectThreads)
    {
        const uint face = i / faceTexels;
        const uint2 texel = uint2(i % g_bake.size, (i % faceTexels) / g_bake.size);
        const float3 ray = texelDirection(face, float2(texel));
        const float lengthSquared = dot(ray, ray);
        const float solidAngle = texelArea / (lengthSquared * sqrt(lengthSquared));
        const float3 d = ray * rsqrt(lengthSquared);
        const float4 sample = g_projectColor.Load(int4(int3(texel, face), 0));
        const float basis[9] = {0.282095,
                                0.488603 * d.y,
                                0.488603 * d.z,
                                0.488603 * d.x,
                                1.092548 * d.x * d.y,
                                1.092548 * d.y * d.z,
                                0.315392 * (3.0 * d.z * d.z - 1.0),
                                1.092548 * d.x * d.z,
                                0.546274 * (d.x * d.x - d.y * d.y)};
        for (uint c = 0; c < 9u; ++c)
        {
            const float weight = basis[c] * solidAngle;
            sums[c * 3u + 0u] += sample.r * weight;
            sums[c * 3u + 1u] += sample.g * weight;
            sums[c * 3u + 2u] += sample.b * weight;
        }
        sums[27] += sample.a * solidAngle;
        sums[28] += solidAngle;
    }
    for (uint k = 0; k < 29u; ++k)
    {
        g_sums[thread.x][k] = sums[k];
    }
    GroupMemoryBarrierWithGroupSync();
    for (uint stride = kProjectThreads / 2u; stride > 0u; stride /= 2u)
    {
        if (thread.x < stride)
        {
            for (uint k = 0; k < 29u; ++k)
            {
                g_sums[thread.x][k] += g_sums[thread.x + stride][k];
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (thread.x != 0u)
    {
        return;
    }
    // The texels' solid angles sum to a little less than 4 pi; the projection is rescaled to the whole
    // sphere.
    const float total = max(g_sums[0][28], 1e-6);
    const float scale = 4.0 * kPi / total;
    const float bands[9] = {kPi,       2.0 * kPi / 3.0, 2.0 * kPi / 3.0, 2.0 * kPi / 3.0, kPi / 4.0,
                            kPi / 4.0, kPi / 4.0,       kPi / 4.0,       kPi / 4.0};
    float packed[28];
    for (uint c = 0; c < 27u; ++c)
    {
        packed[c] = g_sums[0][c] * scale * bands[c / 3u];
    }
    // A probe that sees back faces in most directions is inside geometry: dead.
    packed[27] = g_sums[0][27] / total > 0.5 ? 0.0 : 1.0;
    for (uint t = 0; t < kShTexels; ++t)
    {
        g_shOutput[g_bake.probe * kShTexels + t] =
            float4(packed[t * 4u], packed[t * 4u + 1u], packed[t * 4u + 2u], packed[t * 4u + 3u]);
    }
}
