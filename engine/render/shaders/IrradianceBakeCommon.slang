// Shared by the passes of the bake of irradiance volume probes
// (docs/adr/0073-reflection-and-irradiance-probes.md): the six 90-degree views of a probe are copied into a
// capture (colour with a back-face flag, and the distance to what each texel sees), projected into L2 SH
// convolved with the cosine lobe (the order and band factors of assets/Environment.cpp), and resampled into
// an octahedral map of the mean and mean squared distance with a one-texel border. The capture keeps the
// views' pixel layout: texel (x, y) of face f looks along kFaceForward[f] + u kFaceRight[f] + v kFaceUp[f]
// with u = (x + 1/2) / size * 2 - 1 and v = 1 - (y + 1/2) / size * 2, as the views of ProbeBake.cpp are made.

#pragma once

static const float kPi = 3.14159265358979;
static const uint kShTexels = 7;
static const uint kDistanceTexels = 16; // one-texel border included
static const uint kProjectThreads = 64;

static const float3 kFaceForward[6] = {float3(1, 0, 0),  float3(-1, 0, 0), float3(0, 1, 0),
                                       float3(0, -1, 0), float3(0, 0, 1),  float3(0, 0, -1)};
static const float3 kFaceUp[6] = {float3(0, 1, 0), float3(0, 1, 0), float3(0, 0, -1),
                                  float3(0, 0, 1), float3(0, 1, 0), float3(0, 1, 0)};

struct BakePush
{
    uint size;         // face size in texels
    uint face;         // captureFaceMain: the face being copied
    uint probe;        // projectShMain and distanceMapMain: the probe's index in the output buffers
    float nearPlane;   // near plane of the views (m)
    float maxDistance; // distances are clamped to it (m)
    float padding0;
    float padding1;
    float padding2;
};

[[vk::push_constant]] ConstantBuffer<BakePush> g_bake;

float3 faceRight(uint face)
{
    return cross(kFaceForward[face], kFaceUp[face]);
}

// Direction (not normalised) of texel @p texel of face @p face.
float3 texelDirection(uint face, float2 texel)
{
    const float2 uv = (texel + 0.5) / float(g_bake.size) * 2.0 - 1.0;
    return kFaceForward[face] + faceRight(face) * uv.x - kFaceUp[face] * uv.y;
}

// Face and texel of the capture that look along @p direction.
uint3 directionTexel(float3 direction)
{
    uint face = 0;
    float best = -2.0;
    for (uint f = 0; f < 6u; ++f)
    {
        const float d = dot(direction, kFaceForward[f]);
        if (d > best)
        {
            best = d;
            face = f;
        }
    }
    const float u = dot(direction, faceRight(face)) / best;
    const float v = dot(direction, kFaceUp[face]) / best;
    const float2 texel = float2(u * 0.5 + 0.5, 0.5 - v * 0.5) * float(g_bake.size);
    const uint2 clamped = uint2(clamp(texel, 0.0, float(g_bake.size) - 1.0));
    return uint3(clamped, face);
}
