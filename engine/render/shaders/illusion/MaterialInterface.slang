// The interface check of material shaders (ADR 0063): ShaderCompiler compiles illusion/Surface.slang, the
// `.shader` source and this file first, for the reflection of Parameters (its layout and attributes) and to
// check that surface() exists with its signature. With ILLUSION_PROBE_WORLD_OFFSET it also calls
// worldOffset(), which tells whether the shader has one.

// The compiler does not know the shader's textures before this check.
#define ILLUSION_MATERIAL_TEXTURES 16

#include "Surface.slang"
#include "MaterialTextures.slang"

// The view constants of the passes, for the surface API's helpers (windOffset()).
ConstantBuffer<ViewConstants> g_view : register(b0, space0);
ConstantBuffer<Parameters> illusionParameters : register(b0, space1);

Parameters illusionMaterialParameters(uint material)
{
    return illusionParameters;
}

float4 illusionSampleTexture(uint material, Texture2DSlot texture, float2 uv)
{
    return g_materialTextures[min(texture, kMaxMaterialTextures - 1)].Sample(g_materialSampler, uv);
}

float4 illusionSampleTextureLevel(uint material, Texture2DSlot texture, float2 uv, float level)
{
    return g_materialTextures[min(texture, kMaxMaterialTextures - 1)].SampleLevel(g_materialSampler, uv, level);
}

float4 illusionSampleTextureArray(uint material, Texture2DArraySlot texture, float3 uv)
{
    return g_materialTextureArrays[min(texture, kMaxMaterialTextureArrays - 1)].Sample(g_materialSampler, uv);
}

float4 illusionSampleTextureArrayGrad(uint material, Texture2DArraySlot texture, float3 uv, float2 dx, float2 dy)
{
    return g_materialTextureArrays[min(texture, kMaxMaterialTextureArrays - 1)].SampleGrad(g_materialSampler, uv, dx,
                                                                                           dy);
}

[shader("fragment")]
float4 illusionInterface(float4 position: SV_Position) : SV_Target
{
    SurfaceInput input = (SurfaceInput)0;
    input.uv = position.xy;
    const SurfaceOutput output = surface(input);
    float4 result = float4(output.baseColor, output.opacity);
#if defined(ILLUSION_PROBE_WORLD_OFFSET)
    WorldOffsetInput offset = (WorldOffsetInput)0;
    offset.uv = position.xy;
    result.xyz += worldOffset(offset);
#endif
    return result;
}
