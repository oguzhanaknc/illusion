// Ripples for water surfaces (ADR 0078), shared by builtin:/shader/water and the water shaders of games, which
// include this file as "illusion/Water.slang". Positions are world-space X and Z in metres.

#pragma once

// Metres between neighbouring pixels at the surface, the longer way.
float waterFootprint(SurfaceInput input)
{
    const float2 dx = ddx(input.worldPosition.xz);
    const float2 dy = ddy(input.worldPosition.xz);
    return sqrt(max(dot(dx, dx), dot(dy, dy)));
}

// Slope of the ripples (height per metre along X and Z), and how much of it is too fine for the pixel.
struct WaterSlope
{
    float2 slope;
    float lost; // variance of the slope that was left out, for waterRoughness()
};

// Ripples at @p position: waves from @p size metres downwards that run with the wind (or along X without one), each
// as fast as its length makes water waves, @p steepness being the slope of the whole. Waves shorter than two pixels
// of @p footprint metres are left out. The wind reaches the water in patches, between which it is calmer.
WaterSlope waterRipples(float2 position, float time, float size, float steepness, float footprint)
{
    const float gravity = 9.81;
    const uint waves = 18;
    const float2 wind = dot(g_view.wind.xz, g_view.wind.xz) > 1e-6 ? normalize(g_view.wind.xz) : float2(1.0, 0.0);
    WaterSlope result;
    result.slope = float2(0.0, 0.0);
    result.lost = 0.0;
    float waveLength = max(size, 0.01);
    float2 p = position;
    const float gust = valueNoise(float3(position / (waveLength * 5.0), time * 0.12));
    float weight = steepness * 0.7 * lerp(0.35, 1.25, smoothstep(0.25, 0.75, gust));
    for (uint i = 0; i < waves; ++i)
    {
        // The waves keep their lines, spread by the golden ratio, whatever the wind does: turning them would push the
        // crests about far from the origin. The wind picks the ones along it, and which way they run; those that
        // turn round are flat as they do.
        const float angle = kPi * frac(float(i) * 0.61803399 + 0.31);
        const float2 direction = float2(cos(angle), sin(angle));
        const float along = dot(direction, wind);
        const float height = weight * abs(along);
        const float k = 2.0 * kPi / waveLength;
        const float phase =
            dot(direction, p) * k - (along < 0.0 ? -1.0 : 1.0) * sqrt(gravity * k) * time + float(i) * 2.399963;
        // exp(sin - 1) has narrow crests and wide troughs, as water does; its derivative is the slope.
        const float crest = exp(sin(phase) - 1.0);
        const float2 slope = direction * (height * crest * cos(phase) * 1.6);
        const float seen = smoothstep(2.0, 5.0, waveLength / max(footprint, 1e-6));
        result.slope += slope * seen;
        result.lost += height * height * 0.25 * (1.0 - seen * seen);
        // Longer waves drag the shorter ones along, which breaks up their regular pattern.
        p -= direction * (abs(along) * crest * cos(phase) * waveLength * 0.13);
        waveLength *= 0.80;
        weight *= 0.94;
    }
    return result;
}

// Tangent-space normal of a surface that rises by @p slope along the world's X and Z.
float3 waterNormal(SurfaceInput input, float2 slope)
{
    // The slope of a flat water surface; on a tilted one (rapids) it lies in the surface.
    const float side = input.frontFace ? 1.0 : -1.0;
    const float3 normal = normalize(input.normal * side - float3(slope.x, 0.0, slope.y)) * side;
    // Tangents made from UVs are neither of unit length nor at right angles where the UVs are stretched.
    const float t = dot(normal, input.tangent);
    const float b = dot(normal, input.bitangent);
    const float tt = dot(input.tangent, input.tangent);
    const float bb = dot(input.bitangent, input.bitangent);
    const float tb = dot(input.tangent, input.bitangent);
    const float determinant = tt * bb - tb * tb;
    const float2 inPlane =
        determinant > 1e-8 ? float2(bb * t - tb * b, tt * b - tb * t) / determinant : float2(t, b);
    return float3(inPlane, dot(normal, input.normal));
}

// Distance from @p p to the nearest edge between cells of size 1 whose points move with @p time.
float waterCells(float2 p, float time)
{
    const float2 cell = floor(p);
    float nearest = 9.0;
    float second = 9.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            const float2 corner = cell + float2(x, y);
            const float2 turn = 6.28318531 * float2(hash12(corner), hash12(corner + float2(37.2, 17.7)));
            const float2 offset = corner + 0.5 + 0.38 * float2(sin(time + turn.x), cos(time * 0.9 + turn.y)) - p;
            const float squared = dot(offset, offset);
            second = squared < nearest ? nearest : min(second, squared);
            nearest = min(nearest, squared);
        }
    }
    return sqrt(second) - sqrt(nearest);
}

// Share of the surface at @p position that foam covers where there is @p amount of it (0: none, 1: nearly closed):
// lace of bubbles that tears into patches.
float waterFoam(float2 position, float amount, float time, float footprint)
{
    if (amount <= 0.0)
    {
        return 0.0;
    }
    const float2 warp = float2(valueNoise(position * 5.0 + float2(3.0, 0.0)), valueNoise(position * 5.0 + float2(0.0, 9.0)));
    const float2 p = position + 0.16 * (warp - 0.5);
    const float patches = valueNoise(position * 2.6 + float2(7.0, 0.0)) * 0.6 +
                          valueNoise(position * 6.5 + float2(0.0, 3.0)) * 0.4;
    const float local = saturate(amount * 1.5 - 0.25 + (patches - 0.5) * 1.1) * saturate(amount * 8.0);
    // The small bubbles, 5 cm wide, become even before they are smaller than a pixel, then the large ones do.
    const float fine = smoothstep(0.008, 0.024, footprint);
    const float small = fine < 1.0 ? saturate(1.0 - waterCells(p * 21.0 + float2(5.0, 0.0), time) * 2.0) : 0.0;
    const float lace =
        saturate(1.0 - waterCells(p * 7.0, time * 0.7) * 2.6) * 0.65 + lerp(small, 0.4, fine) * 0.35;
    const float cover = smoothstep(0.0, 1.0, saturate((lace - (1.0 - local * 1.15)) / 0.32));
    return lerp(cover, local * local, smoothstep(0.025, 0.07, footprint));
}

// Roughness of a surface of @p roughness whose pixels hide ripples of the slope variance @p lost.
float waterRoughness(float roughness, float lost)
{
    const float alpha = roughness * roughness;
    return sqrt(sqrt(saturate(alpha * alpha + 2.0 * lost)));
}

// Extinction per metre that leaves @p color of white light after @p metres.
float3 waterAbsorption(float3 color, float metres)
{
    return -log(clamp(color, 0.001, 0.999)) / max(metres, 0.01);
}
