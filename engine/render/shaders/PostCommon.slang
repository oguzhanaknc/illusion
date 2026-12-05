// Shared definitions of the post-processing passes. Layout must match PostProcessor.cpp. Compute passes
// bind t0-t3, s0 and u0; unused slots hold a placeholder texture.

static const float kPi = 3.14159265358979;

struct PostConstants
{
    float4x4 inverseProjection;      // clip -> view (jittered), for view-space reconstruction
    float4x4 inverseViewProjection;  // clip -> world (jittered)
    float4x4 previousViewProjection; // world -> clip of the previous frame (unjittered)
    float4 size;                     // xy: render size in pixels, zw: 1 / size
    float4
        ao; // x: radius (world), y: intensity, z: pixels per world unit at view distance 1, w: noise offset
    float4 temporal; // x: weight of the current frame, y: 1 if the history is valid
    float4 bloom;    // x: number of bloom levels, y: intensity, z: 1 if bloom is on
    float4 output; // x: exposure, y: 1 if the output needs sRGB encoding, z: 1 for diagnostic views, w: 1 for
                   // AgX
    float4 exposure; // x: 1 for automatic exposure, y: compensation, z: minimum, w: maximum (linear)
    float4 adapt;    // x: blend towards the metered exposure (1 snaps), y: grain seed
    float4 grading;  // x: contrast, y: saturation, z: vignette, w: grain
    float4 balance;  // rgb: white balance multipliers, w: chromatic aberration in pixels
    float4 dofLens;  // x: focal length (m), y: f-number, z: sensor height (m), w: image height in pixels
    float4 dofFocus; // x: manual focus distance (m), y: 1 to read the metered ScreenPoint focus
    float4 dofBlur;  // x: near scale, y: far scale, z: largest radius in pixels, w: gather rings
    float4 dofBokeh; // x: blades (0: circle), y: blade rotation, z: aspect, w: 1 for the circle of confusion
                     // view
    float4 dofMeter; // xy: focus point (uv), z: metering window in pixels, w: blend towards the metered focus
    float4x4 motionCurrent;  // jittered clip -> unjittered clip of this frame
    float4x4 motionPrevious; // jittered clip -> clip of the previous frame
    float4 motionBlur; // x: blur radius per pixel of motion, y: camera share, z: largest radius in pixels, w:
                       // taps
    float4 motionTiles; // x: tile size in pixels, y: 8x8 blocks per tile side, zw: tiles
    float4 lens;        // x: lens dirt intensity (0: none), y: flare intensity (0: none), z: dirt mip
    float4 flare; // x: threshold, y: ghosts, z: ghost spacing, w: halo radius (fraction of the half diagonal)
    float4 flareShift;    // x: red and blue offset (fraction of the width)
    float4 lift;          // rgb: lift of the colour grading (PostEffects)
    float4 gamma;         // rgb: 1 / gamma of the colour grading
    float4 gain;          // rgb: gain of the colour grading
    float4x4 inverseView; // view -> world (jittered), for the bent normals of GTAO
};

struct PostPush
{
    uint level;     // bloom level being written
    uint firstPass; // bloom: 1 when downsampling from the full-resolution image
    uint2 padding;
};

ConstantBuffer<PostConstants> g_post : register(b0);
[[vk::push_constant]] ConstantBuffer<PostPush> g_push;

// View-space position of the pixel at `uv` (origin top-left) with reversed-Z depth `depth`.
float3 viewPosition(float2 uv, float depth)
{
    const float4 position =
        mul(g_post.inverseProjection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return position.xyz / position.w;
}

float luminance(float3 color)
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

// Interleaved gradient noise (Jimenez 2014).
float interleavedGradientNoise(float2 pixel)
{
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}
