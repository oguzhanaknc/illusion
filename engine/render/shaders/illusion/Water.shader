// The water material, builtin:/shader/water (ADR 0078): lakes, ponds, streams and canals on any mesh, seen through to
// the bed, coloured by its depth, rippled by the scene's wind and carried by a current, with foam at its edges and caustics on its
// bed.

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
    [Default(0)] [Range(0, 1)] float foam;            // how much of it gathers at the shore and around what stands in it
    [Default(0.15)] [Range(0.01, 5)] float foamDepth; // metres of depth up to which it does
    [Color(0.8, 0.82, 0.8, 1)] float3 foamColor;
    [Texture("black", "linear")] Texture2DSlot foamMap; // red: foam in open water, below a weir or a mill wheel
    [Default(1)] [Range(0, 2)] float caustics;        // strength of the lines of light on the bed
    [Default(0.6)] [Range(0.05, 10)] float causticsSize; // metres between them
};

// Where the ripples and the foam of a place started that @p current has carried there. They would be stretched without
// end where the current differs from place to place, so two copies take turns: each starts anew while the other is
// seen.
struct Carried
{
    float2 first;
    float2 second;
    float weight; // of the second
};

Carried carriedPositions(SurfaceInput input, Parameters p, float2 current)
{
    const float2 position = input.worldPosition.xz;
    Carried carried;
    if (p.flowMapSpeed <= 0.0)
    {
        carried.first = position - current * input.time;
        carried.second = carried.first;
        carried.weight = 0.0;
        return carried;
    }
    const float period = 2.0 * max(p.waveSize, 0.01) / max(p.flowMapSpeed, 0.05);
    const float phase = input.time / period;
    const float first = frac(phase);
    const float second = frac(phase + 0.5);
    carried.first = position - current * (first * period) + floor(phase) * 7.31;
    carried.second = position - current * (second * period) + floor(phase + 0.5) * 7.31 + 3.7;
    carried.weight = abs(first * 2.0 - 1.0);
    return carried;
}

WaterSlope carriedRipples(SurfaceInput input, Parameters p, Carried at, float footprint)
{
    const float time = input.time * p.waveSpeed;
    const WaterSlope a = waterRipples(at.first, time, p.waveSize, p.waveSteepness, footprint);
    if (at.weight <= 0.0)
    {
        return a;
    }
    const WaterSlope b = waterRipples(at.second, time, p.waveSize, p.waveSteepness, footprint);
    WaterSlope result;
    // Uncorrelated ripples lose height where they are mixed.
    result.slope =
        lerp(a.slope, b.slope, at.weight) / sqrt(at.weight * at.weight + (1.0 - at.weight) * (1.0 - at.weight));
    result.lost = lerp(a.lost, b.lost, at.weight);
    return result;
}

// Share of the surface that is covered with foam: where the water is shallow, breathing with the waves that wash the
// shore, and where the foam map says.
float carriedFoam(SurfaceInput input, Parameters p, Carried at, float footprint)
{
    const float wash = 0.75 + 0.25 * sin(input.time * 0.9 + 9.0 * valueNoise(input.worldPosition.xz * 0.5));
    const float shore = p.foam * wash * saturate(1.0 - input.waterDepth / max(p.foamDepth, 1e-3));
    const float amount = saturate(max(shore, sampleTexture(input, p.foamMap, input.uv).r));
    if (amount <= 0.0)
    {
        return 0.0;
    }
    const float a = waterFoam(at.first, amount, input.time, footprint);
    return at.weight <= 0.0 ? a : lerp(a, waterFoam(at.second, amount, input.time, footprint), at.weight);
}

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float footprint = waterFootprint(input);
    const float2 mapped = sampleTexture(input, p.flowMap, input.uv).rg * 2.0 - 1.0;
    // 8-bit maps cannot hold 0.5: their nearest value is still water.
    const float2 current = p.flow + mapped * p.flowMapSpeed * step(0.01, max(abs(mapped.x), abs(mapped.y)));
    const Carried carried = carriedPositions(input, p, current);
    const WaterSlope ripples = carriedRipples(input, p, carried, footprint);
    SurfaceOutput output = defaultSurface();
    output.normal = waterNormal(input, ripples.slope);
    output.roughness = waterRoughness(p.roughness, ripples.lost);
    output.absorption = waterAbsorption(p.clearColor, p.clearDepth);
    output.scattering = p.murkColor * p.murk;
    output.refraction = p.refraction;
    output.foam = carriedFoam(input, p, carried, footprint);
    output.baseColor = p.foamColor;
    output.roughness = lerp(output.roughness, 0.8, output.foam);
    // Still water gathers no light.
    output.caustics = p.caustics * saturate(p.waveSteepness / 0.05);
    output.causticsSize = p.causticsSize;
    output.causticsTime = input.time * p.waveSpeed;
    // Foam lies on the water and ends where it does.
    output.opacity = p.shoreFade > 0.0 ? max(smoothstep(0.0, p.shoreFade, input.waterDepth),
                                             output.foam * smoothstep(0.0, 0.1 * p.shoreFade, input.waterDepth))
                                       : 1.0;
    return output;
}
