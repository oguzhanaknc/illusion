// Places the tufts of one Grass for a view (ADR 0076). Every cell of a grid over the world holds one tuft whose
// place, size and turn come from the cell's number alone, so that it stands still while the camera moves. A
// thread takes one cell: it finds the ground under it, leaves out what the view does not show, thins with
// distance, and appends an instance to the batch of its level of detail. Must match GrassConstants in
// GrassRenderer.cpp; the thinning matches GrassPlacement.cpp.

#include "Common.slang"
#include "HiZTest.slang"

struct GrassConstants
{
    float4x4 viewProjection; // unjittered
    float4 planes[6];        // of the view's frustum, inside positive
    float4 camera;           // xyz: position, w: reach (m)
    float4 hiz;              // xy: size of Hi-Z level 0, z: level count, w: 1 with occlusion culling
    float4 lods;             // xyz: distance from which levels 1 to 3 are drawn, for a tuft of scale 1
    float4 bounds;           // xyz: centre, w: radius of the tuft's bounding sphere, in its mesh
    float4 shape;            // x: cell size (m), y: smallest and z: largest scale, w: lean with the ground
    float4 thinning;         // x: full distance (m), y: density factor, z: cosine and w: tangent of the slope limit
    float4 ground;           // xy: smallest X and Z of the maps, z: texels per metre
    int4 grid;               // xy: first cell, zw: number of cells
    uint4 instance;          // xyz: InstanceData::extra.xyz, w: seed
    uint4 slots;             // x: first instance, y: their number, z: first draw-list slot, w: slots per level
    uint4 batches;           // x: batch of level 0, y: number of levels, z: the instance counter in g_arguments
};

ConstantBuffer<GrassConstants> g_grass : register(b0);
Texture2D<float> g_height : register(t0);
Texture2D<float4> g_surface : register(t1);
Texture2D<float> g_hiz : register(t2);
RWStructuredBuffer<InstanceData> g_instances : register(u0);
RWStructuredBuffer<uint> g_drawList : register(u1);
// Indirect arguments, 5 words per batch, then the counter of placed instances.
RWStructuredBuffer<uint> g_arguments : register(u2);

static const float kRankFade = 0.15;     // kGrassRankFade
static const float kLodMinDistance = 0.1;
static const float kSwayMargin = 1.25;   // of the bounding sphere, for tufts bent by the wind
static const float kReachFade = 0.15;    // part of the reach over which the last tufts shrink
static const float kLodSpread = 0.15;    // tufts change their level within this part of the distance

// Three-dimensional PCG hash (Jarzynski and Olano 2020), as numbers in [0, 1).
float3 hash(uint3 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return float3(v >> 8u) / 16777216.0;
}

float grassKeep(float distance, float fullDistance)
{
    return min(fullDistance / max(distance, 1e-3), 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void placeMain(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(g_grass.grid.zw)))
    {
        return;
    }
    const int2 cell = g_grass.grid.xy + int2(id.xy);
    const uint seed = g_grass.instance.w * 2u;
    const float3 place = hash(uint3(uint2(cell), seed));      // xy: in the cell, z: against the density
    const float3 shape = hash(uint3(uint2(cell), seed + 1u)); // x: size, y: turn, z: rank
    const float2 xz = (float2(cell) + place.xy) * g_grass.shape.x;

    // The ground, interpolated between the texels around the tuft; all of them must be covered.
    uint2 size;
    g_height.GetDimensions(size.x, size.y);
    const float2 texel = (xz - g_grass.ground.xy) * g_grass.ground.z - 0.5;
    const int2 base = int2(floor(texel));
    if (any(base < 0) || any(base + 1 >= int2(size)))
    {
        return;
    }
    const float2 f = texel - float2(base);
    const float4 a = g_surface.Load(int3(base, 0));
    const float4 b = g_surface.Load(int3(base + int2(1, 0), 0));
    const float4 c = g_surface.Load(int3(base + int2(0, 1), 0));
    const float4 d = g_surface.Load(int3(base + int2(1, 1), 0));
    if (min(min(a.w, b.w), min(c.w, d.w)) < 0.5)
    {
        return;
    }
    const float4 surface = lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
    if (place.z >= surface.z)
    {
        return;
    }
    const float2 tilt = surface.xy * 2.0 - 1.0;
    const float3 normal = float3(tilt.x, sqrt(saturate(1.0 - dot(tilt, tilt))), tilt.y);
    if (normal.y < g_grass.thinning.z)
    {
        return;
    }
    const float4 heights = float4(g_height.Load(int3(base, 0)), g_height.Load(int3(base + int2(1, 0), 0)),
                                  g_height.Load(int3(base + int2(0, 1), 0)), g_height.Load(int3(base + int2(1, 1), 0)));
    // A step between two texels is a wall or an edge: nothing hangs in the air beside it.
    const float low = min(min(heights.x, heights.y), min(heights.z, heights.w));
    const float high = max(max(heights.x, heights.y), max(heights.z, heights.w));
    if ((high - low) * g_grass.ground.z > 1.5 * g_grass.thinning.w + 0.01)
    {
        return;
    }
    const float height = lerp(lerp(heights.x, heights.y, f.x), lerp(heights.z, heights.w, f.x), f.y);
    const float3 position = float3(xz.x, height, xz.y);

    // Thinning: tufts leave by rank, each shrinking into the ground, and those that stay grow wider.
    const float distance = length(position - g_grass.camera.xyz);
    const float reach = g_grass.camera.w;
    const float keep = grassKeep(distance, g_grass.thinning.x) * g_grass.thinning.y;
    const float shrink = saturate(((1.0 + kRankFade) * keep - shape.z) / kRankFade) *
                         saturate((reach - distance) / (kReachFade * reach));
    if (shrink < 0.02)
    {
        return;
    }
    const float scale = lerp(g_grass.shape.y, g_grass.shape.z, shape.x) * shrink;
    const float width = scale * min(rsqrt(max(keep, 1e-4)), 2.0);

    // Its axes: up between vertical and the ground's normal, turned about it.
    const float3 up = normalize(lerp(float3(0.0, 1.0, 0.0), normal, g_grass.shape.w));
    float sine;
    float cosine;
    sincos(shape.y * 2.0 * kPi, sine, cosine);
    const float3 heading = float3(cosine, 0.0, sine);
    const float3 right = normalize(heading - up * dot(heading, up));
    const float3 back = cross(right, up);

    const float3 center = position + right * (g_grass.bounds.x * width) + up * (g_grass.bounds.y * scale) +
                          back * (g_grass.bounds.z * width);
    const float radius = g_grass.bounds.w * width * kSwayMargin;
    for (uint i = 0; i < 6; ++i)
    {
        if (dot(g_grass.planes[i], float4(center, 1.0)) < -radius)
        {
            return;
        }
    }
    if (g_grass.hiz.w > 0.0 && occluded(float4(center, radius), g_grass.viewProjection, g_hiz, g_grass.hiz))
    {
        return;
    }

    uint level = 0;
    // Coarser levels only ever start later than the pixel error allows, spread so that no line shows.
    const float lodDistance = max(distance - radius, kLodMinDistance) / (1.0 + kLodSpread * place.z);
    while (level + 1u < g_grass.batches.y && lodDistance >= g_grass.lods[level] * width)
    {
        ++level;
    }

    uint slot;
    InterlockedAdd(g_arguments[g_grass.batches.z], 1u, slot);
    if (slot >= g_grass.slots.y)
    {
        return;
    }
    uint draw;
    InterlockedAdd(g_arguments[(g_grass.batches.x + level) * 5u + 1u], 1u, draw);
    const uint index = g_grass.slots.x + slot;
    g_drawList[g_grass.slots.z + level * g_grass.slots.w + draw] = index;

    InstanceData instance;
    instance.world = float4x4(float4(right.x * width, up.x * scale, back.x * width, position.x),
                              float4(right.y * width, up.y * scale, back.y * width, position.y),
                              float4(right.z * width, up.z * scale, back.z * width, position.z),
                              float4(0.0, 0.0, 0.0, 1.0));
    // The fourth column is SurfaceInput::customData: a number per tuft, for materials that vary them. The low
    // bits of a hash are independent of its size and rank, so that the mix stays the same at every distance.
    instance.normalMatrix = float4x4(float4(right.x / width, up.x / scale, back.x / width, frac(shape.x * 4096.0)),
                                     float4(right.y / width, up.y / scale, back.y / width, 0.0),
                                     float4(right.z / width, up.z / scale, back.z / width, 0.0),
                                     float4(0.0, 0.0, 0.0, 0.0));
    instance.previousWorld = instance.world;
    instance.extra = uint4(g_grass.instance.xyz, level << kLodFadeLevelShift);
    g_instances[index] = instance;
}
