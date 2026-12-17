// The terrain API (ADR 0074), included for terrain shaders. A terrain shader is a material shader whose
// Parameters carry [Terrain] and declare the texture the engine fills with each tile's heights:
//
//     [Terrain]                                                    // no [Decal], no worldOffset(), opaque
//     struct Parameters
//     {
//         [Texture("black", "linear")] Texture2DSlot heights;      // required, set per tile by the engine
//         ...
//     };
//     SurfaceOutput surface(SurfaceInput input);
//
// Its surface() runs on terrain nodes drawn with the terrain vertex stage (illusion/MaterialPass.slang):
// worldPosition is on the heightmap, normal is the heightmap's smooth normal, tangent follows +X, uv is the
// position in the tile (0 to 1 from its corner along X and Z) and color is white.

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
