// One face of a reflection probe capture (docs/adr/0073-reflection-and-irradiance-probes.md): the HDR colour of
// a 90-degree view copied into a cube map face. Cube faces are left-handed, so the copy mirrors the view
// horizontally; BakeParams::sampleCount holds the face.

#include "IblCommon.slang"

Texture2D<float4> g_view : register(t0);
[[vk::image_format("rgba16f")]] RWTexture2DArray<float4> g_outputCube : register(u0);

[shader("compute")]
[numthreads(8, 8, 1)]
void captureFace(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= g_params.size))
    {
        return;
    }
    const float3 color = g_view.Load(int3(int(g_params.size - 1u - id.x), int(id.y), 0)).rgb;
    // A NaN or infinity in the view would spread over every mip of the prefilter.
    const bool finite = all(color == color) && all(abs(color) < 65000.0);
    g_outputCube[uint3(id.xy, g_params.sampleCount)] = float4(finite ? max(color, 0.0) : 0.0, 1.0);
}
