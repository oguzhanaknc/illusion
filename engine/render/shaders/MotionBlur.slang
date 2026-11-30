// Tile-based motion blur (McGuire 2012, with Jimenez 2014's second direction; docs/adr/0067): the blur of
// every pixel from its motion vector and the camera's reprojected motion, then (after the tiles of
// MotionBlurTiles.slang) a gather along the longest blur of the pixel's tile neighbourhood and its own, with
// soft depth tests. Blurs are radii in pixels: half the distance a pixel moves while the shutter is open.
// Samples are loaded, not filtered; the noise is fixed per pixel.

#include "PostCommon.slang"

// Largest view depth stored with a velocity (half floats end at 65504): the sky.
static const float kFarDepth = 60000.0;

Texture2D g_source : register(t0);
Texture2D g_second : register(t1);
Texture2D g_third : register(t2);
[[vk::image_format("rgba16f")]] RWTexture2D<float4> g_output : register(u0);

// The blur radius (xy, pixels) and view depth (z, metres) of every pixel. g_source: depth, g_second: motion.
[shader("compute")]
[numthreads(8, 8, 1)]
void velocityMain(uint3 id: SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= g_post.size.xy))
    {
        return;
    }
    const float2 uv = (float2(id.xy) + 0.5) * g_post.size.zw;
    const float depth = g_source.Load(int3(id.xy, 0)).r;
    const float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    const float4 current = mul(g_post.motionCurrent, clip);
    const float4 previous = mul(g_post.motionPrevious, clip);
    float2 camera = 0.0;
    if (current.w > 0.0 && previous.w > 0.0)
    {
        camera = (current.xy / current.w - previous.xy / previous.w) * float2(0.5, -0.5);
    }
    // The sky writes no motion vector: it moves with the camera alone.
    const float2 motion = depth > 0.0 ? g_second.Load(int3(id.xy, 0)).rg : camera;
    const float2 blended = g_post.motionBlur.y * camera + (motion - camera);
    float2 radius = blended * g_post.size.xy * g_post.motionBlur.x;
    const float length2 = dot(radius, radius);
    const float limit = g_post.motionBlur.z;
    if (length2 > limit * limit)
    {
        radius *= limit / sqrt(length2);
    }
    const float4 view = mul(g_post.inverseProjection, clip);
    const float viewDepth = view.z < 0.0 ? min(-view.z / max(view.w, 1.0 / kFarDepth), kFarDepth) : kFarDepth;
    g_output[id.xy] = float4(radius, viewDepth, 0.0);
}

// 1 where depth `b` is in front of depth `a` or near it, falling to 0 a few percent behind.
float softDepthCompare(float a, float b)
{
    const float extent = 0.02 * min(a, b) + 0.05;
    return saturate(1.0 - (b - a) / extent);
}

// How much a pixel blurred by `blur` reaches a pixel `distance` away: 1 at it, 0 at the blur's end.
float cone(float distance, float blur)
{
    return saturate(1.0 - distance / blur);
}

// 1 within a blur's reach, 0 beyond it, with a soft edge.
float cylinder(float distance, float blur)
{
    return 1.0 - smoothstep(0.95 * blur, 1.05 * blur, distance);
}

// The blurred image. g_source: the colour, g_second: the velocities, g_third: the neighbour tiles.
[shader("compute")]
[numthreads(8, 8, 1)]
void gatherMain(uint3 id: SV_DispatchThreadID)
{
    if (any(float2(id.xy) >= g_post.size.xy))
    {
        return;
    }
    const int2 pixel = int2(id.xy);
    const float4 color = g_source.Load(int3(pixel, 0));
    const float2 neighbour = g_third.Load(int3(pixel / int(g_post.motionTiles.x), 0)).rg;
    const float neighbourLength = length(neighbour);
    if (neighbourLength < 0.5)
    {
        g_output[id.xy] = color;
        return;
    }
    const float3 center = g_second.Load(int3(pixel, 0)).xyz;
    const float centerBlur = max(length(center.xy), 0.5);
    // Half the taps follow the pixel's own motion when it has one, so that it blurs along it inside a tile
    // that something faster dominates.
    const float2 own = centerBlur > 0.5 ? center.xy : neighbour;
    const int2 last = int2(g_post.size.xy) - 1;
    const float jitter = interleavedGradientNoise(float2(pixel)) - 0.5;
    const uint taps = uint(g_post.motionBlur.w);
    float weight = 1.0 / centerBlur;
    float3 sum = color.rgb * weight;
    for (uint i = 0; i < taps; ++i)
    {
        const float t = lerp(-1.0, 1.0, (float(i) + jitter + 1.0) / (float(taps) + 1.0));
        const float2 direction = (i & 1u) == 0u ? neighbour : own;
        const int2 at = clamp(int2(floor(float2(pixel) + 0.5 + direction * t)), int2(0, 0), last);
        const float distance = length(float2(at - pixel));
        const float3 tap = g_second.Load(int3(at, 0)).xyz;
        const float sampleBlur = max(length(tap.xy), 0.5);
        const float front = softDepthCompare(center.z, tap.z);
        const float back = softDepthCompare(tap.z, center.z);
        const float alpha = front * cone(distance, sampleBlur) + back * cone(distance, centerBlur) +
                            cylinder(distance, sampleBlur) * cylinder(distance, centerBlur) * 2.0;
        weight += alpha;
        sum += alpha * g_source.Load(int3(at, 0)).rgb;
    }
    g_output[id.xy] = float4(sum / weight, color.a);
}
