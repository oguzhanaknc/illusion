// The terrain API (ADR 0074), included for terrain shaders. A terrain shader is a material shader whose
// Parameters carry [Terrain] and declare the textures the engine fills with each tile's heights and holes:
//
//     [Terrain]                                                    // no [Decal], no worldOffset(), opaque
//     struct Parameters
//     {
//         [Texture("black", "linear")] Texture2DSlot heights;      // required, set per tile by the engine
//         [Texture("white", "linear")] Texture2DSlot holes;        // required, set per tile with holes
//         ...
//     };
//     SurfaceOutput surface(SurfaceInput input);
//
// Its surface() runs on terrain nodes drawn with the terrain vertex stage (illusion/MaterialPass.slang):
// worldPosition is on the heightmap, normal is the heightmap's smooth normal, tangent follows +X, uv is the
// position in the tile (0 to 1 from its corner along X and Z) and color is white. Tiles with holes draw through
// the shader's masked variants, which discard the pixels over a hole whatever opacity surface() returns.
//
// To draw the Terrain's painted layers, a terrain shader also declares what the engine fills (as
// builtin:/shader/terrain does): `float resolution;` (height samples per tile edge), `int layerCount;`,
// `float4 layer0` to `layer7` (tiling in metres, cosine of the triplanar slope, normal scale), the weight maps
// `[Texture("black", "linear")] Texture2DSlot layerWeights0, layerWeights1;` (layers 0 to 3 and 4 to 7, sampled
// at terrainSampleUv()) and the arrays `[TextureArray("color")] Texture2DArraySlot layerBaseColor;`,
// `[TextureArray("normal")] ... layerNormal;` and `[TextureArray("linear")] ... layerOrm;` (occlusion, roughness,
// metallic, height).

#pragma once

#include "Surface.slang"

[__AttributeUsage(_AttributeTargets.Struct)]
struct TerrainAttribute
{
};

// Steepness of the ground at the pixel: 0 on flat ground, 1 on a vertical wall.
float terrainSlope(SurfaceInput input)
{
    return saturate(1.0 - input.normal.y);
}

// Samples @p texture projected onto the ground plane, one repeat every @p metres metres.
float4 terrainPlanar(SurfaceInput input, Texture2DSlot texture, float metres)
{
    return sampleTexture(input, texture, input.worldPosition.xz / max(metres, 1e-3));
}

// The UV of the texel centre that tile UV @p uv falls on in a texture with one texel per height sample
// (@p resolution per edge), such as the layer weights: bilinear filtering then interpolates between the samples
// as the heights do, and the tile's edges never wrap.
float2 terrainSampleUv(float2 uv, float resolution)
{
    const float texels = max(resolution, 2.0);
    return (uv * (texels - 1.0) + 0.5) / texels;
}

// One painted layer at a pixel (terrainLayer()): its base colour, world-space normal and occlusion, roughness,
// metallic and height.
struct TerrainLayerSample
{
    float3 baseColor;
    float3 normal;
    float4 orm;
};

// The projection weights of a layer at the pixel: from above only (0, 1, 0) where the ground is flatter than the
// layer's triplanar slope (@p slopeCosine, the cosine of its angle; -1 never), from all three axes on steeper
// ground, blended over a short band so that the change leaves no seam.
float3 terrainProjectionWeights(float3 normal, float slopeCosine)
{
    const float blend = smoothstep(slopeCosine + 0.05, slopeCosine - 0.05, normal.y);
    if (blend <= 0.0)
    {
        return float3(0.0, 1.0, 0.0);
    }
    float3 sides = pow(abs(normal), 4.0);
    sides /= max(sides.x + sides.y + sides.z, 1e-5);
    return lerp(float3(0.0, 1.0, 0.0), sides, blend);
}

// Samples layer @p layer of the texture arrays @p baseColor, @p normalMap and @p orm projected with @p weights
// (terrainProjectionWeights()), one repeat every @p metres, the normal map at @p normalScale. @p dpdx and @p dpdy
// are the screen derivatives of the world position, taken before any branch. Side projections are mirrored on
// their negative faces so that the texture reads the same way round on both, with image up along +Y; normals are
// blended with the whiteout method (UDN), tangent-space Y towards the image's top as in the material passes.
TerrainLayerSample terrainLayer(SurfaceInput input, Texture2DArraySlot baseColor, Texture2DArraySlot normalMap,
                                Texture2DArraySlot orm, float layer, float metres, float normalScale, float3 weights,
                                float3 dpdx, float3 dpdy)
{
    const float scale = 1.0 / max(metres, 1e-3);
    const float3 p = input.worldPosition * scale;
    const float3 dx = dpdx * scale;
    const float3 dy = dpdy * scale;
    const float3 n = input.normal;
    const float3 signs = float3(n.x < 0.0 ? -1.0 : 1.0, 1.0, n.z < 0.0 ? -1.0 : 1.0);
    TerrainLayerSample result;
    result.baseColor = float3(0.0, 0.0, 0.0);
    result.orm = float4(0.0, 0.0, 0.0, 0.0);
    float3 normal = float3(0.0, 0.0, 0.0);
    if (weights.y > 1e-3)
    {
        const float2 uv = p.xz;
        result.baseColor += sampleTextureArrayGrad(input, baseColor, uv, layer, dx.xz, dy.xz).rgb * weights.y;
        result.orm += sampleTextureArrayGrad(input, orm, uv, layer, dx.xz, dy.xz) * weights.y;
        const float3 t = unpackNormal(sampleTextureArrayGrad(input, normalMap, uv, layer, dx.xz, dy.xz), normalScale);
        normal += float3(t.x + n.x, n.y, n.z - t.y) * weights.y;
    }
    if (weights.x > 1e-3)
    {
        const float2 uv = float2(-p.z * signs.x, -p.y);
        const float2 gx = float2(-dx.z * signs.x, -dx.y);
        const float2 gy = float2(-dy.z * signs.x, -dy.y);
        result.baseColor += sampleTextureArrayGrad(input, baseColor, uv, layer, gx, gy).rgb * weights.x;
        result.orm += sampleTextureArrayGrad(input, orm, uv, layer, gx, gy) * weights.x;
        const float3 t = unpackNormal(sampleTextureArrayGrad(input, normalMap, uv, layer, gx, gy), normalScale);
        normal += float3(n.x, t.y + n.y, n.z - t.x * signs.x) * weights.x;
    }
    if (weights.z > 1e-3)
    {
        const float2 uv = float2(p.x * signs.z, -p.y);
        const float2 gx = float2(dx.x * signs.z, -dx.y);
        const float2 gy = float2(dy.x * signs.z, -dy.y);
        result.baseColor += sampleTextureArrayGrad(input, baseColor, uv, layer, gx, gy).rgb * weights.z;
        result.orm += sampleTextureArrayGrad(input, orm, uv, layer, gx, gy) * weights.z;
        const float3 t = unpackNormal(sampleTextureArrayGrad(input, normalMap, uv, layer, gx, gy), normalScale);
        normal += float3(n.x + t.x * signs.z, t.y + n.y, n.z) * weights.z;
    }
    result.normal = normalize(normal);
    return result;
}

// Height-based blending of up to four layers with weights @p weights (summing to 1) and heights @p heights:
// where the weights are close, the higher layer shows; @p depth (0 to 1) is how far below the highest a layer
// still blends in. Returns the blend factors, summing to 1.
float4 terrainHeightBlend(float4 weights, float4 heights, float depth)
{
    const float4 levels = heights + weights;
    const float top = max(max(levels.x, levels.y), max(levels.z, levels.w)) - max(depth, 1e-3);
    const float4 factors = max(levels - top, 0.0) * step(1e-4, weights);
    return factors / max(factors.x + factors.y + factors.z + factors.w, 1e-5);
}

// The tangent-space normal of world-space @p normal in the pixel's tangent frame (SurfaceOutput::normal).
float3 terrainTangentNormal(SurfaceInput input, float3 normal)
{
    return float3(dot(normal, input.tangent), dot(normal, input.bitangent), dot(normal, input.normal));
}
