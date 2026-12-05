// Reflection probes of the forward passes (docs/adr/0073-reflection-and-irradiance-probes.md): the view's
// probe records, sorted by priority and then by size, blended over each other and over the sky. Needs the
// bindings of ForwardBindings.slang.

#pragma once

#include "ForwardBindings.slang"

// The probes' reflected radiance at @p position along @p direction for a lobe of @p roughness (perceptual):
// rgb the sum of their samples, each weighted by how deep the point is inside its box and by the weight the
// probes before it left, a the total weight (0: no probe, the sky's reflection takes the rest). A probe whose
// record holds the irradiance volumes' average irradiance at its centre is scaled by @p average over it (0.25
// to 4), so that its reflection darkens where the volumes see less light than its centre did.
float4 reflectionProbeRadiance(float3 position, float3 direction, float roughness, float average)
{
    float3 sum = float3(0.0, 0.0, 0.0);
    float coverage = 0.0;
    const uint count = uint(g_view.probes.x);
    for (uint i = 0; i < count && coverage < 0.999; ++i)
    {
        const ReflectionProbeData probe = g_reflectionProbes[i];
        const float3 local = mul(probe.worldToBox, float4(position, 1.0)).xyz;
        const float3 toFaces = probe.halfSize.xyz - abs(local);
        const float inside = min(toFaces.x, min(toFaces.y, toFaces.z));
        if (inside <= 0.0)
        {
            continue;
        }
        const float weight = probe.halfSize.w > 0.0 ? saturate(inside / probe.halfSize.w) : 1.0;
        const float3x3 rotation = (float3x3)probe.worldToBox;
        float3 lookup = mul(rotation, direction);
        if (probe.params.z > 0.5)
        {
            // The reflected ray leaves the box where the nearest of its three exit planes cuts it; the cube
            // map seen from the capture point (the origin) shows what lies there.
            const float3 safe =
                float3(abs(lookup.x) > 1e-6 ? lookup.x : 1e-6, abs(lookup.y) > 1e-6 ? lookup.y : 1e-6,
                       abs(lookup.z) > 1e-6 ? lookup.z : 1e-6);
            const float3 exits =
                max((probe.halfSize.xyz - local) / safe, (-probe.halfSize.xyz - local) / safe);
            const float distance = min(exits.x, min(exits.y, exits.z));
            lookup = local + lookup * distance;
        }
        const float3 world = mul(transpose(rotation), lookup);
        const float3 radiance =
            g_probeCubes
                .SampleLevel(g_clampSampler, float4(world, probe.params.x), roughness * g_view.probes.y)
                .rgb;
        const float share = weight * (1.0 - coverage);
        const float normalisation =
            probe.params.w > 0.0 && average > 0.0 ? clamp(average / probe.params.w, 0.25, 4.0) : 1.0;
        sum += radiance * (probe.params.y * normalisation * share);
        coverage += share;
    }
    return float4(sum, coverage);
}
