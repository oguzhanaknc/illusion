// ScreenPoint focus of the depth of field: the median of 5x5 depth samples over a window at the focus
// point, followed in dioptres (as a camera's focus ring turns) and kept in a 1x1 texture between frames.
// One thread does the work, so the result does not depend on the GPU.

#include "DofCommon.slang"

Texture2D g_depth : register(t0);
[[vk::image_format("r32f")]] RWTexture2D<float> g_focus : register(u0);

[shader("compute")]
[numthreads(8, 8, 1)]
void focusMain(uint3 thread: SV_GroupThreadID)
{
    if (thread.x != 0 || thread.y != 0)
    {
        return;
    }
    const float2 size = g_post.size.xy;
    const float2 centre = g_post.dofMeter.xy * size;
    const float window = g_post.dofMeter.z;
    float samples[25] = {};
    for (uint i = 0; i < 25; ++i)
    {
        const float2 offset = (float2(float(i % 5), float(i / 5)) - 2.0) * 0.25 * window;
        const int2 pixel = int2(clamp(floor(centre + offset), float2(0.0, 0.0), size - 1.0));
        const float2 uv = (float2(pixel) + 0.5) * g_post.size.zw;
        const float value = dioptresAt(uv, g_depth.Load(int3(pixel, 0)).r);
        // Insertion sort: the median is the 13th value.
        uint at = i;
        while (at > 0 && samples[at - 1] > value)
        {
            samples[at] = samples[at - 1];
            --at;
        }
        samples[at] = value;
    }
    const float target = samples[12];
    const float blend = g_post.dofMeter.w;
    g_focus[uint2(0, 0)] = blend >= 1.0 ? target : lerp(g_focus[uint2(0, 0)], target, blend);
}
