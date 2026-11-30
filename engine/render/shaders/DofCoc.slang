// Circle of confusion of every full-resolution pixel from its depth and the lens, scaled by the near and
// far scales and clamped to the largest blur.

#include "DofCommon.slang"

Texture2D g_depth : register(t0);
Texture2D g_focus : register(t1); // 1x1: the metered ScreenPoint focus in dioptres
[[vk::image_format("r16f")]] RWTexture2D<float> g_coc : register(u0);

[shader("compute")]
[numthreads(8, 8, 1)]
void cocMain(uint3 id: SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= g_post.size.xy))
    {
        return;
    }
    const float focus = g_post.dofFocus.y > 0.5 ? g_focus.Load(int3(0, 0, 0)).r : 1.0 / g_post.dofFocus.x;
    const float2 uv = (float2(id.xy) + 0.5) * g_post.size.zw;
    const float depth = dioptresAt(uv, g_depth.Load(int3(id.xy, 0)).r);
    const float coc = circleOfConfusionPixels(clampFocusDioptres(focus), depth);
    const float scaled = coc * (coc < 0.0 ? g_post.dofBlur.x : g_post.dofBlur.y);
    g_coc[id.xy] = clamp(scaled, -g_post.dofBlur.z, g_post.dofBlur.z);
}
