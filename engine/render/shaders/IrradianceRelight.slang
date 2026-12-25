// Live irradiance volumes (docs/adr/0077-live-irradiance-volumes.md): the surfaces each probe saw in the bake
// (ProbeSurface in ProbeData.hpp) lit again by the frame's sun, moon, lamps and sky and by the light the
// volume's probes held after the last frame, which adds one bounce a frame.
//   relightMain: lights the surface map of every probe of its share of a volume and projects it into L2 SH.
//   resolveMain: blends the result into the SH atlas that the forward passes read.
//   switchMain: gives the probes of volumes with two states (docs/adr/0078-irradiance-volumes-with-two-states.md)
//     the distance map of the state that shows around them.
// Neither reads shadow maps, which hold only what the camera's view needs: whether a surface sees the sun or a
// lamp is taken from the surface maps of the probes around it, so the light does not change with the camera.
// Layouts must match IrradianceRelighter.cpp.

#include "Common.slang"

ConstantBuffer<ViewConstants> g_view : register(b0, space0);
Texture3D<float4> g_irradianceSh : register(t0, space0); // as the last frame left it
Texture2D<float2> g_irradianceDistance : register(t1, space0);
StructuredBuffer<IrradianceVolumeData> g_irradianceVolumes : register(t2, space0); // all resident ones
StructuredBuffer<uint4> g_surfaces : register(t3, space0); // ProbeSurface maps of the live volumes
StructuredBuffer<LocalLightData> g_relightLights : register(t4, space0); // params.z: 1 when it casts shadows
TextureCube g_environment : register(t5, space0);
StructuredBuffer<uint> g_states : register(t6, space0); // distance maps and live flags of volumes with two states
SamplerState g_clampSampler : register(s0, space0);
RWStructuredBuffer<float4> g_relit : register(u0, space0); // kIrradianceShTexels per probe of the share
[[vk::image_format("rgba16f")]] RWTexture3D<float4> g_shAtlas : register(u1, space0); // resolve and switch
[[vk::image_format("rg16f")]] RWTexture2D<float2> g_distanceAtlas : register(u2, space0); // switch

#include "IrradianceVolumes.slang"

struct RelightPush
{
    uint volume;       // index in g_irradianceVolumes
    uint volumeCount;  // records in g_irradianceVolumes
    uint firstProbe;   // the share: this probe of the atlases, then every stride-th
    uint stride;
    uint surfaceOffset; // added to a probe of the volume (modulo 2^32): its map in g_surfaces
    uint lightCount;   // lights in g_relightLights
    uint firstOutput;  // probe of g_relit that takes the share's first
    float weight;      // resolve: of the new light against the old
    uint alternateProbes; // probes of the volume when it has a second state, whose maps follow the first's; or 0
    uint distanceOffset;  // added to a probe of the volume (modulo 2^32): its record in g_states
    uint2 padding;
    float4 background; // rgb: radiance where nothing is seen, if w is 1; else the environment's
    float4 region; // xyz: centre, w: radius of the region that shows the second state (0: none)
};

[[vk::push_constant]] ConstantBuffer<RelightPush> g_push : register(b1, space0);

static const uint kSurfaceTexels = 12;
static const uint kRelightThreads = 72; // half of a surface map
static const float kSunDistance = 1e30;
static const float kMaxReturnedAlbedo = 0.9;
static const float kMinLampDistanceSquared = 0.04;

struct ProbeSurfaceData
{
    float3 albedo;
    float coverage; // of the texel; the rest is sky
    float3 normal;
    float distance;
    float3 emission;
};

float3 unpackRadiance(uint packed)
{
    const uint redGreen = ((packed & 0x7FFu) << 4) | (((packed >> 11) & 0x7FFu) << 20);
    return float3(unpackHalf2x16ToFloat(redGreen), unpackHalf2x16ToFloat((packed >> 22) << 5).x);
}

ProbeSurfaceData unpackSurface(uint4 packed)
{
    ProbeSurfaceData surface;
    surface.albedo = float3(float(packed.x & 0xFFu), float((packed.x >> 8) & 0xFFu), float((packed.x >> 16) & 0xFFu)) / 255.0;
    surface.coverage = float(packed.x >> 24) / 255.0;
    surface.normal =
        octahedralDecode(float2(float(packed.y & 0xFFFFu), float(packed.y >> 16)) / 65535.0 * 2.0 - 1.0);
    surface.distance = asfloat(packed.z);
    surface.emission = unpackRadiance(packed.w);
    return surface;
}

uint surfaceIndex(uint probe, uint2 texel)
{
    return ((probe + g_push.surfaceOffset) * kSurfaceTexels + texel.y) * kSurfaceTexels + texel.x;
}

// World position of a probe of the volume.
float3 probePosition(uint probe)
{
    const IrradianceVolumeData volume = g_irradianceVolumes[g_push.volume];
    const uint3 counts = uint3(volume.counts.xyz);
    const uint index = probe - uint(volume.counts.w);
    const float3 cell =
        float3(float(index % counts.x), float((index / counts.x) % counts.y), float(index / (counts.x * counts.y)));
    const float3 local = cell * (2.0 * volume.halfSize.xyz / (volume.counts.xyz - 1.0)) - volume.halfSize.xyz;
    const float3 translation = float3(volume.worldToBox[0].w, volume.worldToBox[1].w, volume.worldToBox[2].w);
    return mul(transpose((float3x3)volume.worldToBox), local - translation);
}

// Whether the world position @p position shows the second state.
bool inRegion(float3 position)
{
    const float3 offset = position - g_push.region.xyz;
    return dot(offset, offset) < g_push.region.w * g_push.region.w;
}

// The surface that shows in the texel @p texel of the probe @p probe. With two states, each state's surface
// shows only on its side of the region's edge: the nearer of those that show, and where neither does, what lies
// farther, which the other state's surface hid.
uint4 visibleSurface(uint probe, uint2 texel)
{
    const uint index = surfaceIndex(probe, texel);
    const uint4 first = g_surfaces[index];
    if (g_push.alternateProbes == 0u)
    {
        return first;
    }
    const uint4 second = g_surfaces[index + g_push.alternateProbes * kSurfaceTexels * kSurfaceTexels];
    const float3 origin = probePosition(probe);
    const float3 direction = octahedralDecode((float2(texel) + 0.5) / float(kSurfaceTexels) * 2.0 - 1.0);
    // Sky lies outside of every region.
    const bool firstIsSky = (first.x >> 24) == 0u;
    const bool secondIsSky = (second.x >> 24) == 0u;
    const float firstDistance = firstIsSky ? kSunDistance : asfloat(first.z);
    const float secondDistance = secondIsSky ? kSunDistance : asfloat(second.z);
    const bool firstShows = firstIsSky || !inRegion(origin + direction * firstDistance);
    const bool secondShows = !secondIsSky && inRegion(origin + direction * secondDistance);
    if (firstShows != secondShows)
    {
        return firstShows ? first : second;
    }
    return (firstDistance < secondDistance) == firstShows ? first : second;
}

// How much the probe @p probe sees of something @p distance metres away along the world direction
// @p direction, interpolated between texels so that the light of a moving lamp changes smoothly.
float probeSees(uint probe, float3 direction, float distance)
{
    const float last = float(kSurfaceTexels) - 1.0;
    const float2 position =
        clamp((octahedralEncode(direction) * 0.5 + 0.5) * float(kSurfaceTexels) - 0.5, 0.0, last);
    const float2 base = min(floor(position), last - 1.0);
    const float2 fraction = position - base;
    float seen = 0.0;
    for (uint i = 0; i < 4u; ++i)
    {
        const float2 offset = float2(float(i & 1u), float(i >> 1u));
        const uint4 packed = visibleSurface(probe, uint2(base + offset));
        const float2 share = lerp(1.0 - fraction, fraction, offset);
        // A lamp on a wall or a little behind its texel's mean distance still counts as seen.
        const float beyond = 1.0 - float(packed.x >> 24) / 255.0;
        seen += share.x * share.y * (distance <= asfloat(packed.z) * 1.05 + 0.1 ? 1.0 : beyond);
    }
    return seen;
}

// Whether the point of @p corners sees the world position @p target, or the direction @p direction with @p
// target at infinity (@p sun): the weighted verdict of the probes that see the point.
float cornersSee(IrradianceCorners corners, IrradianceVolumeData volume, float3 target, float3 direction, bool sun)
{
    float seen = 0.0;
    for (uint corner = 0; corner < 8u; ++corner)
    {
        if (corners.weights[corner] <= 0.0)
        {
            continue;
        }
        float3 toTarget = direction;
        float distance = kSunDistance;
        if (!sun)
        {
            const float3x3 rotation = (float3x3)volume.worldToBox;
            const float3 targetBox = mul(volume.worldToBox, float4(target, 1.0)).xyz;
            toTarget = mul(transpose(rotation), targetBox - corners.positions[corner]);
            distance = max(length(toTarget), 1e-4);
            toTarget /= distance;
        }
        seen += corners.weights[corner] * probeSees(corners.probes[corner], toTarget, distance);
    }
    return seen / corners.weightSum;
}

float3 skyRadiance(float3 direction)
{
    if (g_push.background.w > 0.5)
    {
        return g_push.background.rgb;
    }
    // A texel spans about 15 degrees: a rough mip of the sky's specular chain.
    return g_environment.SampleLevel(g_clampSampler, mul((float3x3)g_view.skyRotation, direction), 0.6 * g_view.sky.y).rgb *
           g_view.sky.x;
}

// Radiance leaving the surface at @p position towards the probe that saw it.
float3 surfaceRadiance(ProbeSurfaceData surface, float3 position)
{
    const IrradianceVolumeData volume = g_irradianceVolumes[g_push.volume];
    const float3x3 rotation = (float3x3)volume.worldToBox;
    const float3 local = mul(volume.worldToBox, float4(position, 1.0)).xyz;
    const IrradianceCorners corners =
        irradianceCorners(volume, rotation, local, mul(rotation, surface.normal), float3(0.0, 0.0, 0.0));
    const bool known = corners.weightSum > 1e-5;
    float3 irradiance = float3(0.0, 0.0, 0.0);

    const uint shadowedLight = uint(max(g_view.shadow.y, 0.0));
    const bool shadowed = g_view.shadow.y >= 0.0;
    for (uint i = 0; i < g_view.directionalCount; ++i)
    {
        const DirectionalLightData light = g_view.directional[i];
        const float cosine = dot(surface.normal, -light.direction.xyz);
        if (cosine <= 0.0)
        {
            continue;
        }
        float seen = 1.0;
        if (shadowed && i == shadowedLight)
        {
            seen = known ? cornersSee(corners, volume, float3(0.0, 0.0, 0.0), -light.direction.xyz, true) : 0.0;
        }
        irradiance += light.color.rgb * (cosine * seen);
    }
    for (uint k = 0; k < g_push.lightCount; ++k)
    {
        const LocalLightData light = g_relightLights[k];
        float3 toLight;
        const float attenuation = localLightAttenuation(light, position, kMinLampDistanceSquared, toLight);
        const float cosine = dot(surface.normal, toLight * rsqrt(max(dot(toLight, toLight), 1e-8)));
        if (attenuation <= 0.0 || cosine <= 0.0)
        {
            continue;
        }
        float seen = 1.0;
        if (light.params.z > 0.5)
        {
            seen = known ? cornersSee(corners, volume, light.positionRange.xyz, float3(0.0, 0.0, 0.0), false) : 0.0;
        }
        irradiance += light.color.rgb * (attenuation * cosine * seen);
    }

    // What the volumes and, outside of them, the sky give: the light after the last frame's bounce.
    const VolumeIrradiance volumes =
        irradianceVolumes(position, surface.normal, float3(0.0, 0.0, 0.0), g_push.volumeCount);
    const float3 sky = shIrradiance(g_view.sh, mul((float3x3)g_view.skyRotation, surface.normal));
    const float3 indirect =
        irradianceFromTexels(volumes.texels, surface.normal) + sky * (1.0 - volumes.coverage);
    // The indirect light comes back every frame: it must lose something on the way, even between white walls.
    const float3 returned = min(surface.albedo, kMaxReturnedAlbedo) * indirect;
    return (surface.albedo * irradiance + returned) / kPi + surface.emission;
}

groupshared float g_sums[kRelightThreads][28]; // 27 coefficients and the solid angle
groupshared float g_totals[28];

[shader("compute")]
[numthreads(kRelightThreads, 1, 1)]
void relightMain(uint3 group: SV_GroupID, uint3 thread: SV_GroupThreadID)
{
    const uint probe = g_push.firstProbe + group.x * g_push.stride;
    const float3 origin = probePosition(probe);

    float sums[28];
    for (uint k = 0; k < 28u; ++k)
    {
        sums[k] = 0.0;
    }
    for (uint i = thread.x; i < kSurfaceTexels * kSurfaceTexels; i += kRelightThreads)
    {
        const uint2 texel = uint2(i % kSurfaceTexels, i / kSurfaceTexels);
        const float2 e = (float2(texel) + 0.5) / float(kSurfaceTexels) * 2.0 - 1.0;
        const float3 d = octahedralDecode(e);
        // The map's texels cover equal areas of the octahedron |x| + |y| + |z| = 1, seen from its centre.
        const float onOctahedron = 1.0 / (abs(d.x) + abs(d.y) + abs(d.z));
        const float solidAngle = 1.0 / (onOctahedron * onOctahedron * onOctahedron);
        const ProbeSurfaceData surface = unpackSurface(visibleSurface(probe, texel));
        float3 radiance = skyRadiance(d) * (1.0 - surface.coverage);
        if (surface.coverage > 0.0)
        {
            radiance += surfaceRadiance(surface, origin + d * surface.distance) * surface.coverage;
        }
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
            sums[c * 3u + 0u] += radiance.r * weight;
            sums[c * 3u + 1u] += radiance.g * weight;
            sums[c * 3u + 2u] += radiance.b * weight;
        }
        sums[27] += solidAngle;
    }
    for (uint k = 0; k < 28u; ++k)
    {
        g_sums[thread.x][k] = sums[k];
    }
    GroupMemoryBarrierWithGroupSync();
    // Each of the first threads adds up one value.
    if (thread.x < 28u)
    {
        float sum = 0.0;
        for (uint t = 0; t < kRelightThreads; ++t)
        {
            sum += g_sums[t][thread.x];
        }
        g_totals[thread.x] = sum;
    }
    GroupMemoryBarrierWithGroupSync();
    if (thread.x < kIrradianceShTexels)
    {
        const float scale = 4.0 * kPi / max(g_totals[27], 1e-6);
        const float bands[9] = {kPi,       2.0 * kPi / 3.0, 2.0 * kPi / 3.0, 2.0 * kPi / 3.0, kPi / 4.0,
                                kPi / 4.0, kPi / 4.0,       kPi / 4.0,       kPi / 4.0};
        float4 packed = float4(0.0, 0.0, 0.0, 1.0);
        for (uint k = 0; k < 4u; ++k)
        {
            const uint value = thread.x * 4u + k;
            if (value < 27u)
            {
                packed[k] = g_totals[value] * scale * bands[value / 3u];
            }
        }
        g_relit[(g_push.firstOutput + group.x) * kIrradianceShTexels + thread.x] = packed;
    }
}

[shader("compute")]
[numthreads(kIrradianceShTexels, 1, 1)]
void resolveMain(uint3 group: SV_GroupID, uint3 thread: SV_GroupThreadID)
{
    const uint3 texel = irradianceShTexel(g_push.firstProbe + group.x * g_push.stride, thread.x);
    const float4 old = g_shAtlas[texel];
    float4 light = g_relit[(g_push.firstOutput + group.x) * kIrradianceShTexels + thread.x];
    light = all(isfinite(light)) ? clamp(light, -64000.0, 64000.0) : old;
    float4 blended = lerp(old, light, g_push.weight);
    if (thread.x == kIrradianceShTexels - 1u)
    {
        blended.w = old.w; // whether the probe is alive
    }
    g_shAtlas[texel] = blended;
}

static const uint kStateWords = kIrradianceDistanceTexels * kIrradianceDistanceTexels + 1u;

[shader("compute")]
[numthreads(kIrradianceDistanceTexels, kIrradianceDistanceTexels, 1)]
void switchMain(uint3 group: SV_GroupID, uint3 thread: SV_GroupThreadID)
{
    const uint probe = g_push.firstProbe + group.x * g_push.stride;
    const bool alternate = inRegion(probePosition(probe));
    const uint record = probe + g_push.distanceOffset + (alternate ? g_push.alternateProbes : 0u);
    const uint2 tile =
        uint2(probe % kIrradianceDistanceTiles, probe / kIrradianceDistanceTiles) * kIrradianceDistanceTexels;
    g_distanceAtlas[tile + thread.xy] =
        unpackHalf2x16ToFloat(g_states[record * kStateWords + thread.y * kIrradianceDistanceTexels + thread.x]);
    if (all(thread.xy == 0u))
    {
        const uint3 last = irradianceShTexel(probe, kIrradianceShTexels - 1u);
        g_shAtlas[last] = float4(g_shAtlas[last].xyz, float(g_states[record * kStateWords + kStateWords - 1u]));
    }
}
