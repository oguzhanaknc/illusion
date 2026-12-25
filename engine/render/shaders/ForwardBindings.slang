// Bindings of the forward passes of material shaders (illusion/MaterialPass.slang): push constants, the view,
// instances and the frame's lighting resources in space 0. Must match the C++ layouts in SceneRenderer.cpp and
// RenderResources.cpp.

#pragma once

#include "Common.slang"
#include "LightClusters.slang"

struct PushConstants
{
    uint instanceOffset;
    // bit 0: apply screen-space ambient occlusion, reflections and contact shadows (off for blended surfaces); bit 1: apply
    // the fog; bit 2: a skinned instance, whose previous positions start at previousVertex in
    // g_previousPositions; bit 3: a back face of a one-sided surface is drawn black with alpha -1
    // (SceneRendererDesc::backFaceMask)
    uint flags;
    uint previousVertex;
    uint padding;
};

static const uint kForwardSkinned = 4u;
static const uint kForwardBackFaceMask = 8u;

ConstantBuffer<ViewConstants> g_view : register(b0, space0);
StructuredBuffer<InstanceData> g_instances : register(t0, space0);
// Instance indices per draw: written by GPU culling for opaque batches, by the CPU for blended items.
StructuredBuffer<uint> g_drawList : register(t6, space0);
TextureCube g_specularCube : register(t1, space0);
Texture2D g_brdfLut : register(t2, space0);
// Screen-space ambient occlusion (Gtao.slang): xyz the bent normal (world space, zero for none), w
// visibility.
Texture2D<float4> g_ambientOcclusion : register(t5, space0);
SamplerState g_clampSampler : register(s0, space0);
// Integrated volumetric fog; opaque surfaces get it in VolumetricFog.slang, blended ones here.
Texture3D<float4> g_fogVolume : register(t8, space0);
// Model-space positions of skinned vertices under the previous frame's pose (Skinning.slang).
StructuredBuffer<float4> g_previousPositions : register(t10, space0);
// The decal buffer (ADR 0066, illusion/DecalPass.slang), read while ViewConstants::decals is 1: premultiplied
// base colour, world normal (n / 2 + 1/2) and occlusion, roughness, metallic, each with the weight the surface
// keeps in alpha.
Texture2D<float4> g_decalBaseColor : register(t12, space0);
Texture2D<float4> g_decalNormal : register(t13, space0);
Texture2D<float4> g_decalOrm : register(t14, space0);
// The frame's point and spot lights and their clustered lists (LightClusters.slang).
StructuredBuffer<LocalLightData> g_localLights : register(t7, space0);
StructuredBuffer<uint> g_lightGrid : register(t15, space0);
// Screen-space reflections (ScreenSpaceReflections.slang) and contact shadows (ContactShadows.slang): this frame's
// depth after the prepass; the reflections also read the previous frame's HDR colour. When water is in the view, the
// colour is replaced by this frame's behind the water before the blended surfaces are drawn (WaterShading.slang).
Texture2D<float> g_reflectionDepth : register(t16, space0);
Texture2D<float4> g_previousColor : register(t17, space0);
// Reflection probes (ReflectionProbes.slang): the prefiltered cube maps of their slots and the view's records.
TextureCubeArray g_probeCubes : register(t18, space0);
StructuredBuffer<ReflectionProbeData> g_reflectionProbes : register(t19, space0);
// Irradiance volumes (IrradianceVolumes.slang): the SH atlas, the distance atlas and the view's records.
Texture3D<float4> g_irradianceSh : register(t20, space0);
Texture2D<float2> g_irradianceDistance : register(t21, space0);
StructuredBuffer<IrradianceVolumeData> g_irradianceVolumes : register(t22, space0);
[[vk::push_constant]] ConstantBuffer<PushConstants> g_push;

#include "FogSample.slang"
#include "ShadowReceiver.slang"
