// The water material, builtin:/shader/water (ADR 0078): lakes, ponds, streams and canals on any mesh, seen through to
// the bed, coloured by its depth, rippled by the scene's wind and carried by a current.

#include "illusion/Water.slang"

[ShadingModel("Water")]
struct Parameters
{
    [Color(0.46, 0.66, 0.52, 1)] float3 clearColor;   // what is left of white light after `clearDepth` metres
    [Default(3)] [Range(0.1, 50)] float clearDepth;
    [Color(0.24, 0.32, 0.21, 1)] float3 murkColor;    // the light scattered by what floats in the water
    [Default(0.2)] [Range(0, 5)] float murk;          // how much of it, per metre
    [Default(1)] [Range(0, 1)] float refraction;
    [Default(0.05)] [Range(0, 1)] float roughness;
    [Default(0.1)] [Range(0, 1)] float shoreFade;     // metres of depth over which the surface fades in at the shore
    [Default(1.2)] [Range(0.05, 20)] float waveSize;  // metres from crest to crest of the longest ripples
    [Default(0.12)] [Range(0, 1)] float waveSteepness;
    [Default(1)] [Range(0, 4)] float waveSpeed;
    [Default2(0, 0)] float2 flow;                     // current in metres per second along the world's X and Z
    [Default(0)] [Range(0, 10)] float flowMapSpeed;   // metres per second where the flow map is full
    [Texture("normal", "linear")] Texture2DSlot flowMap; // red and green: current along X and Z, 0.5 for none
};

// The ripples carried by @p current. They would be stretched without end where the current differs from place to
// place, so two copies take turns: each starts anew while the other is seen.
WaterSlope carriedRipples(SurfaceInput input, Parameters p, float2 current, float footprint)
{
    const float2 position = input.worldPosition.xz;
    const float time = input.time * p.waveSpeed;
    if (p.flowMapSpeed <= 0.0)
    {
        return waterRipples(position - current * input.time, time, p.waveSize, p.waveSteepness, footprint);
    }
    const float period = 2.0 * max(p.waveSize, 0.01) / max(p.flowMapSpeed, 0.05);
    const float phase = input.time / period;
    const float first = frac(phase);
    const float second = frac(phase + 0.5);
    const WaterSlope a = waterRipples(position - current * (first * period) + floor(phase) * 7.31, time, p.waveSize,
                                      p.waveSteepness, footprint);
    const WaterSlope b = waterRipples(position - current * (second * period) + floor(phase + 0.5) * 7.31 + 3.7, time,
                                      p.waveSize, p.waveSteepness, footprint);
    const float weight = abs(first * 2.0 - 1.0);
    WaterSlope result;
    // Uncorrelated ripples lose height where they are mixed.
    result.slope = lerp(a.slope, b.slope, weight) / sqrt(weight * weight + (1.0 - weight) * (1.0 - weight));
    result.lost = lerp(a.lost, b.lost, weight);
    return result;
}

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float footprint = waterFootprint(input);
    const float2 mapped = sampleTexture(input, p.flowMap, input.uv).rg * 2.0 - 1.0;
    // 8-bit maps cannot hold 0.5: their nearest value is still water.
    const float2 current = p.flow + mapped * p.flowMapSpeed * step(0.01, max(abs(mapped.x), abs(mapped.y)));
    const WaterSlope ripples = carriedRipples(input, p, current, footprint);
    SurfaceOutput output = defaultSurface();
    output.normal = waterNormal(input, ripples.slope);
    output.roughness = waterRoughness(p.roughness, ripples.lost);
    output.absorption = waterAbsorption(p.clearColor, p.clearDepth);
    output.scattering = p.murkColor * p.murk;
    output.refraction = p.refraction;
    output.opacity = p.shoreFade > 0.0 ? smoothstep(0.0, p.shoreFade, input.waterDepth) : 1.0;
    return output;
}
