// The terrain material, builtin:/shader/terrain (ADR 0074): a flat colour and a slope colour blended by the
// ground's steepness, times a detail texture repeated over the ground. TERRAIN-2 replaces it with painted layers.

[Terrain]
struct Parameters
{
    [Color(0.30, 0.38, 0.17, 1)] float3 flatColor;
    [Color(0.40, 0.36, 0.31, 1)] float3 slopeColor;
    [Default(0.12)] [Range(0, 1)] float slopeStart;
    [Default(0.30)] [Range(0, 1)] float slopeEnd;
    [Default(0.9)] [Range(0, 1)] float roughness;
    [Default(4)] float detailSize;
    [Texture("black", "linear")] Texture2DSlot heights;
    [Texture("white", "color")] Texture2DSlot detailTexture;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float slope = smoothstep(p.slopeStart, max(p.slopeEnd, p.slopeStart + 1e-3), terrainSlope(input));
    SurfaceOutput output = defaultSurface();
    output.baseColor = lerp(p.flatColor, p.slopeColor, slope) * terrainPlanar(input, p.detailTexture, p.detailSize).rgb;
    output.roughness = p.roughness;
    return output;
}
