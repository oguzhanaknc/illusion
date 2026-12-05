// Bake of irradiance volume probes: one view into a face of the capture, its colour with a back-face flag and
// its distances (docs/adr/0073-reflection-and-irradiance-probes.md).

#include "IrradianceBakeCommon.slang"

Texture2D<float4> g_viewColor : register(t0);
Texture2D<float> g_viewDepth : register(t1);
[[vk::image_format("rgba16f")]] RWTexture2DArray<float4> g_captureColor : register(u0);
[[vk::image_format("r32f")]] RWTexture2DArray<float> g_captureDistance : register(u1);

[shader("compute")]
[numthreads(8, 8, 1)]
void captureFaceMain(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= g_bake.size))
    {
        return;
    }
    const float4 color = g_viewColor.Load(int3(id.xy, 0));
    const bool finite = all(color.rgb == color.rgb) && all(abs(color.rgb) < 65000.0);
    // The forward pass marks back faces of one-sided surfaces with alpha -1
    // (SceneRendererDesc::backFaceMask).
    const float backFace = color.a < -0.5 ? 1.0 : 0.0;
    g_captureColor[uint3(id.xy, g_bake.face)] = float4(finite ? max(color.rgb, 0.0) : 0.0, backFace);
    // Reversed infinite depth: depth = near / view distance along the axis.
    const float depth = g_viewDepth.Load(int3(id.xy, 0));
    const float axial = depth > 0.0 ? g_bake.nearPlane / depth : g_bake.maxDistance;
    const float radial = axial * length(texelDirection(g_bake.face, float2(id.xy)));
    g_captureDistance[uint3(id.xy, g_bake.face)] = min(radial, g_bake.maxDistance);
}
