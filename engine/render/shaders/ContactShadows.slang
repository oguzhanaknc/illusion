// Contact shadows of the forward passes (docs/adr/0073-reflection-and-irradiance-probes.md): a short ray from the
// shaded point towards a light marches through the copy of this frame's depth buffer that the screen-space
// reflections use, and the light is blocked where the ray passes just behind a surface of it. Needs the bindings
// of ForwardBindings.slang and the helpers of ScreenSpaceReflections.slang.

#pragma once

#include "ScreenSpaceReflections.slang"

// Visibility in [0, 1] of a light seen from @p position along the unit vector @p toLight, at most @p maxLength
// metres away, for pixel @p pixel; @p normal is the geometric normal, which moves the start off the surface so
// that it does not shadow itself.
float contactShadow(float3 position, float3 normal, float3 toLight, float maxLength, float2 pixel)
{
    const float travel = min(g_view.contactShadows.y, maxLength);
    if (travel <= 1e-3)
    {
        return 1.0;
    }
    const float3 camera = g_view.cameraPosition.xyz;
    const float3 forward = g_view.cameraForward.xyz;
    // The depth is read at the centre of the pixel a step lands in, up to a pixel from the step: a start that far
    // off a front-facing surface, and a margin, stays in front of the surface's depth at any viewing angle.
    const float footprint = g_view.pixelFootprint.x * max(dot(position - camera, forward), 0.0) + g_view.pixelFootprint.y;
    const float3 start = position + normal * (0.002 + 1.5 * footprint);
    const float startDepth = dot(start - camera, forward);
    const float along = dot(toLight, forward);
    float rayLength = travel;
    if (along < 0.0)
    {
        rayLength = min(rayLength, max(startDepth - 0.05, 0.0) / -along);
    }
    if (rayLength <= 1e-3)
    {
        return 1.0;
    }
    const float3 end = start + toLight * rayLength;
    const float4 clipStart = mul(g_view.viewProjection, float4(start, 1.0));
    const float4 clipEnd = mul(g_view.viewProjection, float4(end, 1.0));
    const uint steps = uint(g_view.contactShadows.x);
    const float jitter = interleavedGradientNoise(floor(pixel) + float2(11.0, 23.0), g_view.effects.w);
    const float thickness = g_view.contactShadows.z + abs(along) * rayLength / float(steps);
    for (uint i = 0; i < steps; ++i)
    {
        const float t = (float(i) + jitter) / float(steps);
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
            const float behind = dot(lerp(start, end, t) - camera, forward) -
                                 dot(reflectionWorld(uv, sceneDepth) - camera, forward);
            if (behind > 0.0 && behind < thickness)
            {
                // Blockers near the end of the ray shadow less, which softens the shadow's far edge.
                return smoothstep(0.5, 1.0, t * rayLength / g_view.contactShadows.y);
            }
        }
    }
    return 1.0;
}
