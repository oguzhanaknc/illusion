// Caustics: the light that ripples gather on the bed (ADR 0078). Used by the Water shading model for a bed seen through
// the surface, and by the material shaders of games for what stands under water with the camera, which include this
// file as "illusion/WaterCaustics.slang".

#pragma once

// Slope and curvature of a sum of waves, for waterCaustics().
struct WaterLens
{
    float2 slope;
    float3 curvature; // along x and z, and mixed
};

WaterLens waterLens(float2 position, float time, float size)
{
    const uint waves = 6;
    WaterLens lens;
    lens.slope = float2(0.0, 0.0);
    lens.curvature = float3(0.0, 0.0, 0.0);
    float waveLength = size;
    float weight = 0.58;
    for (uint i = 0; i < waves; ++i)
    {
        const float angle = 6.28318531 * frac(float(i) * 0.61803399 + 0.17);
        const float2 direction = float2(cos(angle), sin(angle));
        const float k = 6.28318531 / waveLength;
        const float phase = dot(direction, position) * k - sqrt(9.81 * k) * time + float(i) * 2.399963;
        lens.slope += direction * (weight / k * cos(phase));
        lens.curvature -=
            weight * sin(phase) *
            float3(direction.x * direction.x, direction.y * direction.y, direction.x * direction.y);
        waveLength *= 0.82;
        weight *= 0.95;
    }
    return lens;
}

// How much brighter than evenly lit the bed is @p depth metres under a surface with ripples of @p size metres: 1 on
// the average, below 1 between the lines of light. @p position is the place of the surface that the light comes
// through (its world X and Z), @p footprint the size of a pixel in metres. Each ripple is a lens: the light needs a
// depth of about twice its size to gather, and is spread again far below.
float waterCaustics(float2 position, float depth, float time, float size, float footprint)
{
    const float scale = max(size, 0.05);
    const float contrast = (1.0 - smoothstep(0.08, 0.4, footprint / scale)) / (1.0 + depth * depth / (scale * scale * 64.0));
    if (depth <= 0.0 || contrast < 0.01)
    {
        return 1.0;
    }
    const float focus = 1.05 * saturate(depth / (scale * 1.8));
    // The light that meets the bed here came through the surface where the lens there bends it to: two steps find it.
    float2 through = position;
    through = position - focus * waterLens(through, time, scale).slope;
    through = position - focus * waterLens(through, time, scale).slope;
    const float3 c = focus * waterLens(through, time, scale).curvature;
    // Light is as much brighter as its bundle is narrower; the sun is not a point, so that no line is endlessly bright.
    const float bundle = abs((1.0 + c.x) * (1.0 + c.y) - c.z * c.z);
    const float light = 1.0 / max(bundle, 0.14) / (1.0 + 0.27 * focus * focus);
    return lerp(1.0, light, contrast);
}
