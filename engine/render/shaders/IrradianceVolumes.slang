// Irradiance volumes of the forward passes (docs/adr/0073-reflection-and-irradiance-probes.md): the view's
// volume records, sorted by priority and then by size, each interpolating the eight probes around the shaded
// point with trilinear, back-face and Chebyshev visibility weights (Majercik et al. 2019), blended over each
// other. The including shader binds g_view, g_clampSampler, g_irradianceSh, g_irradianceDistance and
// g_irradianceVolumes first (ForwardBindings.slang, IrradianceRelight.slang). Atlas layouts must match
// IrradianceVolumes.hpp.

#pragma once

#include "Common.slang"
#include "Octahedral.slang"

static const uint kIrradianceShTexels = 7;
static const uint kIrradianceShProbesX = 64;      // probes per row of an SH atlas slice
static const uint kIrradianceShProbesY = 64;      // rows per SH atlas slice
static const uint kIrradianceDistanceTiles = 128; // distance maps per row of the distance atlas
static const uint kIrradianceDistanceTexels = 16; // side of a distance map, its one-texel border included

// The volumes' L2 SH irradiance in world space (convolved with the cosine lobe, the order of shIrradiance())
// at a point, and the total weight of the volumes (0: none, the sky takes the rest).
struct VolumeIrradiance
{
    float4 texels[kIrradianceShTexels]; // 27 floats of nine RGB coefficients, weighted by coverage
    float coverage;
};

// Coefficient @p index (0 to 8) of the SH held in @p texels.
float3 irradianceCoefficient(float4 texels[kIrradianceShTexels], uint index)
{
    float3 c;
    for (uint k = 0; k < 3u; ++k)
    {
        const uint f = index * 3u + k;
        c[k] = texels[f / 4u][f % 4u];
    }
    return c;
}

// Irradiance along @p n from the SH held in @p texels (shIrradiance() of Common.slang).
float3 irradianceFromTexels(float4 texels[kIrradianceShTexels], float3 n)
{
    float4 sh[9];
    for (uint i = 0; i < 9u; ++i)
    {
        sh[i] = float4(irradianceCoefficient(texels, i), 0.0);
    }
    return shIrradiance(sh, n);
}

uint3 irradianceShTexel(uint probe, uint texel)
{
    return uint3((probe % kIrradianceShProbesX) * kIrradianceShTexels + texel,
                 (probe / kIrradianceShProbesX) % kIrradianceShProbesY,
                 probe / (kIrradianceShProbesX * kIrradianceShProbesY));
}

// Mean and mean squared distance the probe @p probe sees along the world direction @p direction.
float2 irradianceDistance(uint probe, float3 direction)
{
    const float2 tile =
        float2(float(probe % kIrradianceDistanceTiles), float(probe / kIrradianceDistanceTiles)) *
        float(kIrradianceDistanceTexels);
    const float interior = float(kIrradianceDistanceTexels - 2u);
    const float2 texel = tile + 1.0 + (octahedralEncode(direction) * 0.5 + 0.5) * interior;
    return g_irradianceDistance.SampleLevel(g_clampSampler, texel * g_view.volumes.yz, 0.0);
}

// The eight probes around a point of a volume, with the share of each in the point's light.
struct IrradianceCorners
{
    uint probes[8];
    float3 positions[8]; // box space
    float weights[8];    // 0 for dead probes and those beyond the point's side of the grid
    float weightSum;
};

// The probes around the box-space point @p local (box-space normal @p normal, towards the camera @p view),
// weighted trilinearly, by their side of the surface and by whether they see the point. @p rotation turns
// world directions into box space.
IrradianceCorners irradianceCorners(IrradianceVolumeData volume, float3x3 rotation, float3 local, float3 normal,
                                    float3 view)
{
    IrradianceCorners corners;
    corners.weightSum = 0.0;
    const float3 counts = volume.counts.xyz;
    const float3 spacing = 2.0 * volume.halfSize.xyz / (counts - 1.0);
    const float3 biased = local + normal * volume.params.y + view * volume.params.z;
    const float3 grid = clamp((biased + volume.halfSize.xyz) / spacing, 0.0, counts - 1.0);
    const float3 base = min(floor(grid), counts - 2.0);
    const float3 fraction = grid - base;
    const uint first = uint(volume.counts.w);
    for (uint corner = 0; corner < 8u; ++corner)
    {
        const float3 offset =
            float3(float(corner & 1u), float((corner >> 1u) & 1u), float((corner >> 2u) & 1u));
        const float3 index = base + offset;
        const uint probe =
            first + uint(index.x) + uint(counts.x) * (uint(index.y) + uint(counts.y) * uint(index.z));
        const float3 probePosition = index * spacing - volume.halfSize.xyz;
        corners.probes[corner] = probe;
        corners.positions[corner] = probePosition;
        corners.weights[corner] = 0.0;
        const float3 trilinear = lerp(1.0 - fraction, fraction, offset);
        const float cornerWeight = trilinear.x * trilinear.y * trilinear.z;
        if (cornerWeight <= 0.0)
        {
            continue;
        }
        const float alive =
            g_irradianceSh.Load(int4(int3(irradianceShTexel(probe, kIrradianceShTexels - 1u)), 0)).w;
        if (alive < 0.5) // a dead probe, inside geometry
        {
            continue;
        }
        // Probes behind the surface see its other side: wrapped, so they still count a little.
        const float3 toProbe = probePosition - local;
        const float toProbeLength = length(toProbe);
        const float wrap = toProbeLength > 1e-5 ? (dot(toProbe / toProbeLength, normal) + 1.0) * 0.5 : 1.0;
        float weight = wrap * wrap + 0.2;
        // Chebyshev's inequality on the distances the probe saw: a point farther than the wall it saw is
        // hidden.
        const float3 fromProbe = biased - probePosition;
        const float distance = length(fromProbe);
        if (distance > 1e-5)
        {
            const float2 moments = irradianceDistance(probe, mul(transpose(rotation), fromProbe / distance));
            if (distance > moments.x)
            {
                const float variance = abs(moments.x * moments.x - moments.y);
                const float excess = distance - moments.x;
                const float chebyshev = variance / (variance + excess * excess);
                weight *= max(chebyshev * chebyshev * chebyshev, 0.05);
            }
        }
        // Tiny weights are crushed further, so that light from hidden probes cannot add up.
        weight = max(weight, 1e-6);
        if (weight < 0.2)
        {
            weight *= weight * weight / 0.04;
        }
        weight *= cornerWeight;
        corners.weights[corner] = weight;
        corners.weightSum += weight;
    }
    return corners;
}

// The SH of @p corners, their probes' weighted mean; false when no live probe sees the point.
bool irradianceOfCorners(IrradianceCorners corners, out float4 texels[kIrradianceShTexels])
{
    for (uint t = 0; t < kIrradianceShTexels; ++t)
    {
        texels[t] = float4(0.0, 0.0, 0.0, 0.0);
    }
    if (corners.weightSum <= 1e-5)
    {
        return false;
    }
    for (uint corner = 0; corner < 8u; ++corner)
    {
        const float share = corners.weights[corner] / corners.weightSum;
        if (share <= 0.0)
        {
            continue;
        }
        for (uint t = 0; t < kIrradianceShTexels; ++t)
        {
            texels[t] += g_irradianceSh.Load(int4(int3(irradianceShTexel(corners.probes[corner], t)), 0)) * share;
        }
    }
    return true;
}

// The irradiance of the volumes the point @p position (normal @p normal, @p view towards the camera) is
// inside of, each weighted by how deep the point is inside its box and by the weight the volumes before it
// left. @p count records are looked at.
VolumeIrradiance irradianceVolumes(float3 position, float3 normal, float3 view, uint count)
{
    VolumeIrradiance result;
    for (uint t = 0; t < kIrradianceShTexels; ++t)
    {
        result.texels[t] = float4(0.0, 0.0, 0.0, 0.0);
    }
    result.coverage = 0.0;
    for (uint i = 0; i < count && result.coverage < 0.999; ++i)
    {
        const IrradianceVolumeData volume = g_irradianceVolumes[i];
        const float3 local = mul(volume.worldToBox, float4(position, 1.0)).xyz;
        const float3 toFaces = volume.halfSize.xyz - abs(local);
        const float inside = min(toFaces.x, min(toFaces.y, toFaces.z));
        if (inside <= 0.0)
        {
            continue;
        }
        const float3x3 rotation = (float3x3)volume.worldToBox;
        float4 texels[kIrradianceShTexels];
        if (!irradianceOfCorners(
                irradianceCorners(volume, rotation, local, mul(rotation, normal), mul(rotation, view)), texels))
        {
            continue;
        }
        const float weight = volume.halfSize.w > 0.0 ? saturate(inside / volume.halfSize.w) : 1.0;
        const float share = weight * (1.0 - result.coverage);
        for (uint t = 0; t < kIrradianceShTexels; ++t)
        {
            result.texels[t] += texels[t] * (volume.params.x * share);
        }
        result.coverage += share;
    }
    return result;
}
