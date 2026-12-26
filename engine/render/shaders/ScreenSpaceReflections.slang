// Screen-space reflections of the forward passes (docs/adr/0072-clustered-lights-reflections-and-sky-lighting.md):
// a ray from the shaded point marches through a copy of this frame's depth buffer, which the depth prepass has
// completed; at a hit it reads the previous frame's HDR colour at the hit point's reprojected position. Needs
// the bindings of ForwardBindings.slang.

#pragma once

#include "ForwardBindings.slang"

// World position of the depth-buffer sample @p depth at screen position @p uv.
float3 reflectionWorld(float2 uv, float depth)
{
    const float4 world = mul(g_view.inverseViewProjection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return world.xyz / world.w;
}

float reflectionDepthAt(float2 uv)
{
    const int2 last = int2(g_view.fogScreen.zw) - 1;
    return g_reflectionDepth.Load(int3(clamp(int2(uv * g_view.fogScreen.zw), int2(0, 0), last), 0));
}

// Where a ray of traceScreen() meets the depth buffer.
struct ScreenHit
{
    float2 uv;
    float depth;  // of the depth buffer at uv
    float weight; // of what is seen there, fading towards the edges of the screen and the end of the ray (0: no hit)
};

// Follows @p ray (unit length) from the surface at @p position with normal @p normal through the depth buffer, for
// pixel @p pixel. @p nearer is for mirrors that stand among small things: it packs the steps towards the surface, and
// takes what lies farther away as solid. Otherwise all steps are equally long.
ScreenHit traceScreen(float3 position, float3 normal, float3 ray, float2 pixel, bool nearer)
{
    ScreenHit hit;
    hit.uv = float2(0.0, 0.0);
    hit.depth = 0.0;
    hit.weight = 0.0;
    const float3 camera = g_view.cameraPosition.xyz;
    const float3 forward = g_view.cameraForward.xyz;
    const float3 start = position + normal * (0.01 + 0.002 * length(position - camera));
    const float startDepth = dot(start - camera, forward);
    const float along = dot(ray, forward);
    float travel = g_view.reflections.z;
    if (along < 0.0)
    {
        // Rays towards the camera stop before they pass its near plane.
        travel = min(travel, max(startDepth - 0.05, 0.0) / -along);
    }
    if (travel <= 1e-3)
    {
        return hit;
    }
    const float3 end = start + ray * travel;
    const float4 clipStart = mul(g_view.viewProjection, float4(start, 1.0));
    const float4 clipEnd = mul(g_view.viewProjection, float4(end, 1.0));
    const uint steps = uint(g_view.reflections.w);
    const float jitter = interleavedGradientNoise(floor(pixel) + float2(7.0, 3.0), g_view.effects.w + 7.0);
    // A ray hits within the thickness behind a surface, and within the depth one step covers.
    const float stepDepth = abs(along) * travel / float(steps);

    float previous = 0.0;
    float hitT = -1.0;
    for (uint i = 0; i < steps; ++i)
    {
        const float even = (float(i) + jitter) / float(steps);
        const float t = nearer ? even * even : even;
        const float thickness = g_view.reflectionParams.x + stepDepth * (nearer ? 2.0 * even : 1.0);
        const float4 clip = lerp(clipStart, clipEnd, t);
        if (clip.w <= 1e-4)
        {
            break;
        }
        const float2 uv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
        if (any(uv < 0.0) || any(uv > 1.0))
        {
            break;
        }
        const float sceneDepth = reflectionDepthAt(uv);
        if (sceneDepth > 0.0)
        {
            const float surface = dot(reflectionWorld(uv, sceneDepth) - camera, forward);
            const float behind = dot(lerp(start, end, t) - camera, forward) - surface;
            // What lies behind something farther away than the ray's start is not on the screen: its front stands for
            // it, or the leaves of a tree would be hit at some pixels and missed at others.
            if (behind > 0.0 && (behind < thickness || (nearer && surface > startDepth)))
            {
                // Bisection between the last step in front of the surface and this one.
                float low = previous;
                float high = t;
                for (uint refine = 0; refine < 4; ++refine)
                {
                    const float middle = (low + high) * 0.5;
                    const float4 c = lerp(clipStart, clipEnd, middle);
                    const float2 m = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
                    const float d = reflectionDepthAt(m);
                    const float b = dot(lerp(start, end, middle) - camera, forward) -
                                    dot(reflectionWorld(m, d) - camera, forward);
                    if (d > 0.0 && b > 0.0)
                    {
                        high = middle;
                    }
                    else
                    {
                        low = middle;
                    }
                }
                hitT = high;
                break;
            }
        }
        previous = t;
    }
    if (hitT < 0.0)
    {
        return hit;
    }

    const float4 hitClip = lerp(clipStart, clipEnd, hitT);
    const float2 hitUv = float2(hitClip.x / hitClip.w * 0.5 + 0.5, 0.5 - hitClip.y / hitClip.w * 0.5);
    const float hitDepth = reflectionDepthAt(hitUv);
    if (hitDepth <= 0.0)
    {
        return hit;
    }
    // Fade out towards the screen's edges and the end of the ray, where rays start to miss.
    const float2 border = min(hitUv, 1.0 - hitUv);
    hit.uv = hitUv;
    hit.depth = hitDepth;
    hit.weight = saturate(min(border.x, border.y) * 10.0) * (1.0 - smoothstep(0.75, 1.0, hitT));
    return hit;
}

// The reflection of the surface at @p position with normal @p normal, seen along @p view (towards the eye), for
// pixel @p pixel: rgb the radiance found on screen, a its weight against the environment's reflection (0: none).
float4 screenSpaceReflection(float3 position, float3 normal, float3 view, float roughness, float2 pixel)
{
    const float maxRoughness = g_view.reflections.y;
    if (g_view.reflections.x < 0.5 || roughness >= maxRoughness)
    {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    const float frame = g_view.effects.w;
    // A microfacet normal sampled from the GGX distribution of the surface's roughness: over frames, temporal
    // anti-aliasing averages the rays into a glossy reflection.
    float3 facet = normal;
    const float alpha = roughness * roughness;
    if (alpha > 1e-3)
    {
        const float u = interleavedGradientNoise(floor(pixel), frame);
        const float v = interleavedGradientNoise(floor(pixel.yx) + float2(17.0, 31.0), frame + 3.0);
        const float phi = 2.0 * kPi * u;
        const float cosTheta = sqrt((1.0 - v) / (1.0 + (alpha * alpha - 1.0) * v));
        const float sinTheta = sqrt(saturate(1.0 - cosTheta * cosTheta));
        const float3 up = abs(normal.y) < 0.999 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        const float3 tangent = normalize(cross(up, normal));
        const float3 bitangent = cross(normal, tangent);
        facet = normalize(tangent * (cos(phi) * sinTheta) + bitangent * (sin(phi) * sinTheta) + normal * cosTheta);
    }
    float3 ray = reflect(-view, facet);
    if (dot(ray, normal) <= 0.0)
    {
        ray = reflect(-view, normal);
    }

    const ScreenHit hit = traceScreen(position, normal, ray, pixel, false);
    if (hit.weight <= 0.0)
    {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    // The hit point where the previous frame saw it.
    const float4 previousClip = mul(g_view.previousViewProjection, float4(reflectionWorld(hit.uv, hit.depth), 1.0));
    if (previousClip.w <= 1e-4)
    {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    const float2 previousUv =
        float2(previousClip.x / previousClip.w * 0.5 + 0.5, 0.5 - previousClip.y / previousClip.w * 0.5);
    if (any(previousUv < 0.0) || any(previousUv > 1.0))
    {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    const float3 radiance = g_previousColor.SampleLevel(g_clampSampler, previousUv, 0.0).rgb;
    // Fade out towards the roughness limit.
    const float rough = 1.0 - smoothstep(maxRoughness * 0.6, maxRoughness, roughness);
    const float weight = saturate(hit.weight * rough * g_view.reflectionParams.y);
    return float4(max(radiance, 0.0) * (weight > 0.0 ? 1.0 : 0.0), weight);
}
