// Lens flares (PostEffects::flareIntensity, ADR 0067): the light of a bloom level above the threshold, as
// ghosts mirrored through the image centre and a halo ring, with red and blue shifted apart and faded towards
// the image edges. Written at the resolution of that level; Tonemap.slang adds its B-spline upsample.

#include "PostCommon.slang"

Texture2D g_bloom : register(t0);           // a bloom level as the downsample left it
Texture2D<float> g_exposure : register(t1); // automatic exposure, 1x1
SamplerState g_linearClamp : register(s0);
[[vk::image_format("rgba16f")]] RWTexture2D<float4> g_output : register(u0);

static const uint kMaxGhosts = 8;

float currentExposure()
{
    float exposure = g_post.output.x * g_post.exposure.y;
    if (g_post.exposure.x > 0.5)
    {
        exposure *= g_exposure.Load(int3(0, 0, 0));
    }
    return max(exposure, 1e-6);
}

// The light at `uv` above the threshold (scene units, before exposure), red and blue taken `shift` apart.
float3 brightLight(float2 uv, float2 shift, float exposure)
{
    float3 color;
    color.r = g_bloom.SampleLevel(g_linearClamp, uv + shift, 0.0).r;
    color.g = g_bloom.SampleLevel(g_linearClamp, uv, 0.0).g;
    color.b = g_bloom.SampleLevel(g_linearClamp, uv - shift, 0.0).b;
    const float exposed = luminance(color) * exposure;
    return color * (max(exposed - g_post.flare.x, 0.0) / max(exposed, 1e-6));
}

// Weight of light taken at `uv`: 1 at the centre, falling to 0 at the corners and outside the image.
float edgeFade(float2 uv, float aspect, float halfDiagonal, float power)
{
    const float distance = length((uv - 0.5) * float2(aspect, 1.0)) / halfDiagonal;
    const float2 inside = saturate(min(uv, 1.0 - uv) * 16.0);
    return pow(saturate(1.0 - distance), power) * inside.x * inside.y;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void flareMain(uint3 id: SV_DispatchThreadID)
{
    uint width;
    uint height;
    g_output.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
    {
        return;
    }
    const float2 uv = (float2(id.xy) + 0.5) / float2(width, height);
    const float aspect = g_post.size.x * g_post.size.w;
    const float halfDiagonal = 0.5 * sqrt(aspect * aspect + 1.0); // in image heights
    const float exposure = currentExposure();
    const float2 mirrored = 1.0 - uv;
    const float2 toCentre = 0.5 - mirrored;
    // Towards the centre in image heights; the colour shift is a fraction of the width along it.
    const float2 square = toCentre * float2(aspect, 1.0);
    const float length2 = dot(square, square);
    const float2 direction = length2 > 1e-12 ? square * rsqrt(length2) : float2(0.0, 0.0);
    const float2 shift = direction * float2(1.0, aspect) * g_post.flareShift.x;

    float3 sum = 0.0;
    const uint ghosts = min(uint(g_post.flare.y), kMaxGhosts);
    for (uint i = 0; i < ghosts; ++i)
    {
        const float2 at = mirrored + toCentre * (g_post.flare.z * float(i));
        sum += brightLight(at, shift, exposure) * edgeFade(at, aspect, halfDiagonal, 2.0);
    }
    const float halo = g_post.flare.w;
    if (halo > 0.0)
    {
        // Light near the centre lands on a ring of this radius around it.
        const float2 at = mirrored + direction * float2(1.0 / aspect, 1.0) * (halo * halfDiagonal);
        sum += brightLight(at, shift, exposure) * edgeFade(at, aspect, halfDiagonal, 3.0);
    }
    g_output[id.xy] = float4(sum, 1.0);
}
