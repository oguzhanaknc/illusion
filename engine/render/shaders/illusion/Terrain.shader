// The terrain material, builtin:/shader/terrain (ADR 0074). With painted layers (Terrain::surfaceLayers) it
// blends the four heaviest layers of each pixel by their weights and heights, each projected from above, or from
// all three axes where the ground is steeper than the layer's triplanar slope. Without layers it shades with a
// flat and a slope colour blended by the ground's steepness, times a detail texture repeated over the ground.

[Terrain]
struct Parameters
{
    [Color(0.30, 0.38, 0.17, 1)] float3 flatColor;
    [Color(0.40, 0.36, 0.31, 1)] float3 slopeColor;
    [Default(0.12)] [Range(0, 1)] float slopeStart;
    [Default(0.30)] [Range(0, 1)] float slopeEnd;
    [Default(0.9)] [Range(0, 1)] float roughness;
    [Default(4)] float detailSize;
    [Default(0.2)] [Range(0.01, 1)] float heightBlend; // how far below the highest layer another blends in
    float resolution;                                  // the engine sets the fields from here on
    int layerCount;
    float4 layer0;
    float4 layer1;
    float4 layer2;
    float4 layer3;
    float4 layer4;
    float4 layer5;
    float4 layer6;
    float4 layer7;
    [Texture("black", "linear")] Texture2DSlot heights;
    [Texture("white", "linear")] Texture2DSlot holes;
    [Texture("white", "color")] Texture2DSlot detailTexture;
    [Texture("black", "linear")] Texture2DSlot layerWeights0;
    [Texture("black", "linear")] Texture2DSlot layerWeights1;
    [TextureArray("color")] Texture2DArraySlot layerBaseColor;
    [TextureArray("normal")] Texture2DArraySlot layerNormal;
    [TextureArray("linear")] Texture2DArraySlot layerOrm;
};

SurfaceOutput unpainted(SurfaceInput input, Parameters p)
{
    const float slope = smoothstep(p.slopeStart, max(p.slopeEnd, p.slopeStart + 1e-3), terrainSlope(input));
    SurfaceOutput output = defaultSurface();
    output.baseColor = lerp(p.flatColor, p.slopeColor, slope) * terrainPlanar(input, p.detailTexture, p.detailSize).rgb;
    output.roughness = p.roughness;
    return output;
}

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    // Derivatives before any branch: the layers sample with them inside their projections.
    const float3 dpdx = ddx(input.worldPosition);
    const float3 dpdy = ddy(input.worldPosition);
    const float2 weightUv = terrainSampleUv(input.uv, p.resolution);
    const float4 low = sampleTexture(input, p.layerWeights0, weightUv);
    const float4 high = sampleTexture(input, p.layerWeights1, weightUv);
    if (p.layerCount <= 0)
    {
        return unpainted(input, p);
    }
    const float4 settings[8] = {p.layer0, p.layer1, p.layer2, p.layer3, p.layer4, p.layer5, p.layer6, p.layer7};
    float weights[8] = {low.x, low.y, low.z, low.w, high.x, high.y, high.z, high.w};
    float total = 0.0;
    for (uint i = 0; i < 8; ++i)
    {
        weights[i] = i < uint(p.layerCount) ? weights[i] : 0.0;
        total += weights[i];
    }
    if (total <= 1e-4)
    {
        weights[0] = 1.0; // a tile without weights shows its first layer
        total = 1.0;
    }

    // The four heaviest layers, heaviest first.
    uint chosen[4] = {0, 0, 0, 0};
    float4 strength = float4(0.0, 0.0, 0.0, 0.0);
    for (uint k = 0; k < 4; ++k)
    {
        uint best = 0;
        float most = -1.0;
        for (uint i = 0; i < 8; ++i)
        {
            if (weights[i] > most)
            {
                most = weights[i];
                best = i;
            }
        }
        chosen[k] = best;
        strength[k] = max(most, 0.0) / total;
        weights[best] = -1.0;
    }
    strength /= max(strength.x + strength.y + strength.z + strength.w, 1e-5);

    TerrainLayerSample samples[4];
    float4 heights = float4(0.0, 0.0, 0.0, 0.0);
    for (uint k = 0; k < 4; ++k)
    {
        const float4 layer = settings[chosen[k]];
        if (strength[k] > 1e-3)
        {
            samples[k] = terrainLayer(input, p.layerBaseColor, p.layerNormal, p.layerOrm, float(chosen[k]), layer.x,
                                      layer.z, terrainProjectionWeights(input.normal, layer.y), dpdx, dpdy);
        }
        else
        {
            samples[k].baseColor = float3(0.0, 0.0, 0.0);
            samples[k].normal = input.normal;
            samples[k].orm = float4(1.0, 1.0, 0.0, 0.0);
        }
        heights[k] = samples[k].orm.w;
    }
    const float4 blend = terrainHeightBlend(strength, heights, p.heightBlend);

    float3 baseColor = float3(0.0, 0.0, 0.0);
    float3 normal = float3(0.0, 0.0, 0.0);
    float4 orm = float4(0.0, 0.0, 0.0, 0.0);
    for (uint k = 0; k < 4; ++k)
    {
        baseColor += samples[k].baseColor * blend[k];
        normal += samples[k].normal * blend[k];
        orm += samples[k].orm * blend[k];
    }
    SurfaceOutput output = defaultSurface();
    output.baseColor = baseColor;
    output.normal = terrainTangentNormal(input, normalize(normal));
    output.occlusion = orm.x;
    output.roughness = orm.y;
    output.metallic = orm.z;
    return output;
}
