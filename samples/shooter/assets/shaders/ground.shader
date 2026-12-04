// The shooter's ground and wall marks, drawn from noise so that no two look alike (variant picks the mark):
// 0 a puddle, 1 an oil stain, 2 a worn painted line, 3 a worn dashed line, 4 a dirt patch, 5 leaf litter,
// 6 grime streaks running down a wall, 7 a meadow (grass and moss over leaves and soil, for hillsides). The decal's
// colour tints the paint, the dirt, the leaves and the meadow.
[Decal("BaseColor Normal ORM")]
struct Parameters
{
    [Default(1)] [Range(0, 2)] float strength;
};

// A ragged patch that fills the box: its outline follows noise in world space, so copies differ by place.
float blob(float2 centered, float3 position, float scale, float ragged)
{
    const float n = 0.65 * valueNoise(position * scale) + 0.35 * valueNoise(position * scale * 2.3 + 3.1);
    return saturate((1.0 - length(centered)) * 2.2 + (n - 0.55) * ragged);
}

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const uint variant = decalVariant(input);
    const float2 centered = input.uv * 2.0 - 1.0;
    const float3 seed = input.worldPosition + float(variant) * 13.7;
    const float fine = valueNoise(input.worldPosition * 9.0);
    SurfaceOutput output = defaultSurface();
    output.metallic = 0.0;
    float coverage = 0.0;
    if (variant == 0u)
    {
        const float body = blob(centered, seed, 0.9, 3.5);
        const float water = smoothstep(0.25, 0.7, body);
        output.baseColor = lerp(float3(0.05, 0.05, 0.055), float3(0.02, 0.022, 0.026), water);
        output.roughness = lerp(0.35, 0.03, water);
        output.occlusion = 1.0;
        coverage = smoothstep(0.0, 0.3, body) * 0.92;
    }
    else if (variant == 1u)
    {
        const float body = blob(centered, seed, 1.4, 4.0);
        output.baseColor = float3(0.025, 0.02, 0.016) * (0.7 + 0.6 * fine);
        output.roughness = 0.22;
        output.occlusion = 0.9;
        coverage = smoothstep(0.05, 0.55, body) * 0.85;
    }
    else if (variant == 2u || variant == 3u)
    {
        const float across = 1.0 - smoothstep(0.7, 0.95, abs(centered.y));
        const float dash = variant == 3u ? step(frac(input.uv.x * 4.0), 0.55) : 1.0;
        const float wear = smoothstep(0.25, 0.6, valueNoise(input.worldPosition * 3.0) * 0.6 + fine * 0.4);
        output.baseColor = input.color.rgb;
        output.roughness = 0.55;
        output.occlusion = 1.0;
        coverage = across * dash * wear;
    }
    else if (variant == 4u)
    {
        const float body = blob(centered, seed, 0.7, 3.0);
        output.baseColor = input.color.rgb * (0.65 + 0.5 * fine);
        output.roughness = 0.95;
        output.occlusion = 0.85;
        coverage = smoothstep(0.0, 0.6, body) * (0.55 + 0.45 * fine);
    }
    else if (variant == 5u)
    {
        const float body = blob(centered, seed, 0.7, 2.5);
        const float leaf = smoothstep(0.55, 0.75, valueNoise(input.worldPosition * 14.0));
        const float tone = valueNoise(input.worldPosition * 5.0 + 11.0);
        output.baseColor = lerp(input.color.rgb, float3(0.35, 0.22, 0.08), tone);
        output.roughness = 0.8;
        output.occlusion = 0.9;
        coverage = smoothstep(0.0, 0.4, body) * leaf;
    }
    else if (variant == 7u)
    {
        const float body = blob(centered, seed * 0.25, 0.12, 4.0);
        const float tone = valueNoise(input.worldPosition * 0.35 + 5.0);
        const float tufts = valueNoise(input.worldPosition * 3.0);
        output.baseColor = input.color.rgb * lerp(float3(0.7, 0.85, 0.6), float3(1.15, 1.05, 0.8), tone) *
                           (0.75 + 0.45 * tufts) * (0.85 + 0.3 * fine);
        output.roughness = 0.9;
        output.occlusion = 0.8 + 0.2 * tufts;
        coverage = smoothstep(0.0, 0.7, body) * (0.75 + 0.25 * tufts);
    }
    else
    {
        const float3 w = input.worldPosition;
        const float streak = valueNoise(float3((w.x + w.z) * 5.0, w.y * 0.6, 0.0));
        const float fromTop = saturate(input.uv.y * 1.4 - 0.2);
        output.baseColor = float3(0.04, 0.035, 0.03);
        output.roughness = 0.75;
        output.occlusion = 0.8;
        coverage = smoothstep(0.35, 0.8, streak) * fromTop * (1.0 - smoothstep(0.85, 1.0, abs(centered.x)));
    }
    output.opacity = saturate(coverage * p.strength * input.color.a);
    return output;
}
