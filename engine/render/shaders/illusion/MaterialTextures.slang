// The material's textures in space 1 of the bound passes: ILLUSION_MATERIAL_TEXTURES textures from t0, the texture
// arrays behind them and one sampler at s0. ShaderCompiler sets the define to shaderTextureBindings() of the shader
// (ShaderAsset.hpp), so that a shader with few textures binds no more than it did before the limit was raised;
// RenderResources makes a binding layout for each count.

#pragma once

#if !defined(ILLUSION_MATERIAL_TEXTURES)
#error "bound material passes need ILLUSION_MATERIAL_TEXTURES"
#elif ILLUSION_MATERIAL_TEXTURES == 8
#define ILLUSION_TEXTURE_ARRAY_REGISTER t8
#elif ILLUSION_MATERIAL_TEXTURES == 16
#define ILLUSION_TEXTURE_ARRAY_REGISTER t16
#else
#error "ILLUSION_MATERIAL_TEXTURES must be 8 or 16"
#endif

static const uint kMaxMaterialTextures = ILLUSION_MATERIAL_TEXTURES;
static const uint kMaxMaterialTextureArrays = 4;

Texture2D g_materialTextures[kMaxMaterialTextures] : register(t0, space1);
Texture2DArray g_materialTextureArrays[kMaxMaterialTextureArrays] : register(ILLUSION_TEXTURE_ARRAY_REGISTER, space1);
SamplerState g_materialSampler : register(s0, space1);
