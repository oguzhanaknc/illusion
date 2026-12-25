// Lighting of the Water shading model (docs/adr/0078-water.md): the light that comes through a water surface, bent by
// its ripples, absorbed and scattered on its way, and what the surface mirrors. Blended surfaces are drawn after the
// opaque ones, whose depth and colour (g_reflectionDepth, g_previousColor) show what lies behind the water. Needs the
// bindings of ForwardBindings.slang and the helpers of ScreenSpaceReflections.slang and ForwardLighting.slang.

#pragma once

#include "ForwardLighting.slang"
#include "ScreenSpaceReflections.slang"
#include "illusion/WaterCaustics.slang"

// Index of refraction and reflectance at normal incidence of water in air.
static const float kWaterIor = 1.333;
static const float kWaterF0 = 0.02;
// Metres of the bent view that are followed to look up the bed; deeper beds are hardly seen, and a longer way would
// leave the screen.
static const float kWaterLookup = 10.0;

float viewDepthOf(float3 position)
{
    return dot(position - g_view.cameraPosition.xyz, g_view.cameraForward.xyz);
}

// Metres of water behind pixel @p pixel of the surface at @p position, along its normal @p normal.
float waterDepthAt(float3 position, float3 normal, float2 pixel)
{
    const float2 uv = pixel * g_view.fogScreen.xy;
    const float depth = reflectionDepthAt(uv);
    return depth > 0.0 ? max(dot(position - reflectionWorld(uv, depth), normal), 0.0) : kNoWaterBed;
}

// What the view meets beyond a point of the surface.
struct WaterView
{
    float3 direction; // of the view behind the surface, unit length
    float3 position;  // seen there
    float3 radiance;  // from there, without the fog in front of it
    float distance;   // from the surface to it, in metres
};

// The view through the surface at @p position with normal @p normal for pixel @p pixel, going on along
// @p direction for about @p travel metres. @p side is the geometric normal on the viewer's side.
WaterView lookThrough(float3 position, float3 side, float3 direction, float travel, float2 pixel)
{
    const float2 straight = pixel * g_view.fogScreen.xy;
    float2 offset = float2(0.0, 0.0);
    const float4 clip = mul(g_view.viewProjection, float4(position + direction * travel, 1.0));
    if (clip.w > 1e-4)
    {
        const float2 uv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
        offset = uv - straight;
        // Nothing is known beyond the edge of the screen: towards it the view straightens, slowly enough not to fold the
        // image nor to smear it.
        const float2 room = select(offset < 0.0, straight, 1.0 - straight);
        offset *= saturate(room / max(3.0 * abs(offset), 1e-5));
    }
    const float surfaceDepth = viewDepthOf(position);
    float2 uv = straight;
    float depth = reflectionDepthAt(straight);
    // Where the bent view would show something in front of the surface or on the viewer's side of it (a post in the
    // water, the bank), a less bent one does not.
    for (uint attempt = 0; attempt < 3 && any(offset != 0.0); ++attempt)
    {
        const float bentDepth = reflectionDepthAt(straight + offset);
        const float3 seen = reflectionWorld(straight + offset, bentDepth);
        if (bentDepth <= 0.0 || (viewDepthOf(seen) > surfaceDepth && dot(seen - position, side) < 0.0))
        {
            uv = straight + offset;
            depth = bentDepth;
            break;
        }
        offset *= 0.4;
    }
    WaterView result;
    result.direction = direction;
    // The sky lies far behind.
    result.position = depth > 0.0 ? reflectionWorld(uv, depth) : position + direction * kNoWaterBed;
    result.distance = distance(result.position, position);
    // Beside something in front of the surface, filtering would mix in its colour: the texel of the depth alone counts.
    const float4 around = g_reflectionDepth.GatherRed(g_clampSampler, uv);
    const float nearest = max(max(around.x, around.y), max(around.z, around.w));
    if (nearest > 0.0 && viewDepthOf(reflectionWorld(uv, nearest)) <= surfaceDepth)
    {
        uv = (floor(uv * g_view.fogScreen.zw) + 0.5) * g_view.fogScreen.xy;
    }
    result.radiance = max(g_previousColor.SampleLevel(g_clampSampler, uv, 0.0).rgb, 0.0);
    if (g_view.fog.x > 0.0)
    {
        // The colour has the fog up to what it shows; the surface gets the fog in front of it afterwards.
        const float4 fog = sampleFog(g_fogVolume, g_clampSampler, g_view.fog, uv, viewDepthOf(result.position));
        result.radiance = max(result.radiance - fog.rgb, 0.0) / max(fog.a, 0.05);
    }
    return result;
}

// The water between the surface and what is seen through it.
struct WaterColumn
{
    float3 scattering;
    float3 extinction; // per metre: absorption and scattering
    float distance;    // metres the view passes through it
    float viewCosine;  // of the view in the water with the surface's normal
};

// Fraction of the light arriving at the surface with cosine @p cosine to its normal that the water scatters into the
// view, isotropically and once: the integral of what is left of it along both ways, down with the light and up with
// the view.
float3 waterScatter(WaterColumn water, float cosine)
{
    // The light is bent in the water too, so its way down is never longer than 1.5 times the depth.
    const float inWater = sqrt(1.0 - (1.0 - cosine * cosine) / (kWaterIor * kWaterIor));
    const float3 rate = max(water.extinction * (1.0 + water.viewCosine / inWater), 1e-5);
    return water.scattering * (1.0 - exp(-rate * water.distance)) / (rate * 4.0 * kPi);
}

// How much brighter than evenly lit the bed seen as @p bed is, for a light from @p toLight that enters the water
// through the surface of normal @p side at @p surface. @p size is that of the ripples at the time @p time, @p pixelSize
// a pixel's there.
float bedCaustics(float3 bed, float3 surface, float3 side, float3 toLight, float size, float time, float pixelSize)
{
    const float depth = dot(surface - bed, side);
    const float3 up = -refract(-toLight, side, 1.0 / kWaterIor);
    const float3 through = bed + up * (depth / max(dot(up, side), 0.1));
    return waterCaustics(through.xz, depth, time, size, pixelSize);
}

// The same for a light of irradiance @p irradiance on a plane facing it, from direction @p toLight.
float3 waterScatteredLight(WaterColumn water, float3 normal, float3 toLight, float3 irradiance)
{
    const float cosine = dot(normal, toLight);
    if (cosine <= 0.0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    return irradiance * waterScatter(water, cosine) * (1.0 - fresnelSchlick(kWaterF0.xxx, cosine).x);
}

// The mean radiance of the sky over a plane facing @p normal.
float3 skyAmbient(float3 normal)
{
    return max(shIrradiance(g_view.sh, mul((float3x3)g_view.skyRotation, normal)) / kPi, 0.0);
}

// The diffuse light of the surroundings on a plane at @p position facing @p normal, over pi: the irradiance volumes
// and, for the weight they leave, the sky.
float3 waterAmbient(float3 position, float3 normal, float3 view)
{
    const float3 sky = skyAmbient(normal);
    if (g_view.volumes.x < 0.5)
    {
        return sky;
    }
    const VolumeIrradiance volumes = irradianceVolumes(position, normal, view);
    return irradianceFromTexels(volumes.texels, normal) / kPi + sky * (1.0 - volumes.coverage);
}

// What the surface mirrors on the screen: rgb this frame's opaque colour where the mirrored view meets it, a its
// weight against the environment's reflection. @p side is the geometric normal on the viewer's side.
float4 waterReflection(float3 position, float3 side, float3 mirrored, float roughness, float2 pixel)
{
    if (g_view.reflectionParams.z < 0.5 || roughness >= g_view.reflections.y)
    {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    const ScreenHit hit = traceScreen(position, side, mirrored, pixel, true);
    if (hit.weight > 0.0)
    {
        result = float4(max(g_previousColor.SampleLevel(g_clampSampler, hit.uv, 0.0).rgb, 0.0), hit.weight);
    }
    // What stands far away (hills, a tree line, the sky) looks the same from the surface as from the camera: where the
    // ray fades out, it is found in the ray's direction.
    const float4 clip = mul(g_view.viewProjection, float4(mirrored, 0.0));
    if (result.a < 1.0 && clip.w > 1e-4)
    {
        const float2 uv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
        const float2 border = min(uv, 1.0 - uv);
        const float edge = saturate(min(border.x, border.y) * 10.0);
        const float depth = edge > 0.0 ? reflectionDepthAt(uv) : 0.0;
        if (edge > 0.0 && (depth <= 0.0 || distance(reflectionWorld(uv, depth), position) > 0.5 * g_view.reflections.z))
        {
            const float3 distant = max(g_previousColor.SampleLevel(g_clampSampler, uv, 0.0).rgb, 0.0);
            float weight = edge * (1.0 - result.a);
            if (depth <= 0.0)
            {
                // The disc of the sun is a light, whose highlight the lights' loop adds: only the environment's sky,
                // which has no disc, is mirrored where the sky is far brighter than its mean.
                const float3 sky = skyAmbient(side);
                weight *= saturate(8.0 * max(max(sky.r, sky.g), sky.b) /
                                   max(max(max(distant.r, distant.g), distant.b), 1e-4));
            }
            result.rgb = (result.rgb * result.a + distant * weight) / max(result.a + weight, 1e-4);
            result.a += weight;
        }
    }
    const float rough = 1.0 - smoothstep(g_view.reflections.y * 0.6, g_view.reflections.y, roughness);
    result.a = saturate(result.a * rough * g_view.reflectionParams.y);
    return result;
}

// @p direction turned up where it points below the plane of @p side, as the mirrored view of steep ripples does; the
// ripples in front of it would mirror it once more.
float3 aboveSurface(float3 direction, float3 side)
{
    const float up = dot(direction, side);
    return up < 0.02 ? normalize(direction + side * (0.02 - up)) : direction;
}

// Reflectance of the surface seen from the water, where @p cosine is the view's with the normal and @p outside that of
// the bent view in the air (0 or less: all light is mirrored).
float reflectanceFromBelow(float cosine, float outside)
{
    if (outside <= 0.0)
    {
        return 1.0;
    }
    const float perpendicular = (kWaterIor * cosine - outside) / (kWaterIor * cosine + outside);
    const float parallel = (cosine - kWaterIor * outside) / (cosine + kWaterIor * outside);
    return 0.5 * (perpendicular * perpendicular + parallel * parallel);
}
