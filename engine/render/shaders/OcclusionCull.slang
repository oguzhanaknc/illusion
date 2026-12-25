// Two-phase GPU occlusion culling (after Haar and Aaltonen 2015). Candidates already passed the CPU
// frustum test. Phase 1 tests each one against last frame's Hi-Z with last frame's camera and draws the
// survivors; phase 2, after a Hi-Z of the phase-1 depth is built, re-tests only the rejected candidates
// with the current camera. Anything visible this frame is drawn in one of the phases, so nothing pops.
// Visible instances are appended to their batch's region of the draw list and counted in the batch's
// indirect draw arguments.

#include "HiZTest.slang"

struct CullConstants
{
    float4x4 viewProjection;         // current, unjittered
    float4x4 previousViewProjection; // previous frame, unjittered
    float4 hiz;                      // xy: size of Hi-Z level 0, z: level count
    uint candidateCount;
    uint batchCount;
    uint phase2Offset; // start of the phase-2 region of the draw list
    uint flags;        // bit 0: occlusion culling on, bit 1: the previous Hi-Z is valid
};

struct Candidate
{
    float4 sphere; // world-space centre and radius
    uint batch;
    uint batchStart; // first draw-list slot of the batch
    uint2 padding;
};

struct CullPush
{
    uint phase; // 1 or 2
    uint padding0; // scalars: a uint3 would be aligned to 16 bytes
    uint padding1;
    uint padding2;
};

ConstantBuffer<CullConstants> g_cull : register(b0);
[[vk::push_constant]] ConstantBuffer<CullPush> g_push;
StructuredBuffer<Candidate> g_candidates : register(t0);
Texture2D<float> g_hiz : register(t1);
// Indirect arguments: 5 words per batch (index count, instance count, first index, vertex offset, first
// instance) for phase 1, then the same for phase 2, then one counter of drawn instances.
RWStructuredBuffer<uint> g_arguments : register(u0);
RWStructuredBuffer<uint> g_drawList : register(u1);
RWStructuredBuffer<uint> g_rejected : register(u2);

void emit(uint candidate, Candidate data, uint phase)
{
    const uint argumentBase = (phase == 1 ? 0u : g_cull.batchCount * 5u) + data.batch * 5u;
    uint slot;
    InterlockedAdd(g_arguments[argumentBase + 1u], 1u, slot);
    const uint region = phase == 1 ? 0u : g_cull.phase2Offset;
    g_drawList[region + data.batchStart + slot] = candidate;
    uint unused;
    InterlockedAdd(g_arguments[g_cull.batchCount * 10u], 1u, unused);
}

[shader("compute")]
[numthreads(64, 1, 1)]
void cullMain(uint3 id: SV_DispatchThreadID)
{
    const uint candidate = id.x;
    if (candidate >= g_cull.candidateCount)
    {
        return;
    }
    const Candidate data = g_candidates[candidate];
    const bool occlusion = (g_cull.flags & 1u) != 0u;
    if (g_push.phase == 1)
    {
        const bool test = occlusion && (g_cull.flags & 2u) != 0u;
        const bool hidden = test && occluded(data.sphere, g_cull.previousViewProjection, g_hiz, g_cull.hiz);
        // Without a valid history, everything is drawn in phase 1 and nothing is re-tested.
        g_rejected[candidate] = hidden ? 1u : 0u;
        if (!hidden)
        {
            emit(candidate, data, 1);
        }
    }
    else if (occlusion && g_rejected[candidate] != 0u && !occluded(data.sphere, g_cull.viewProjection, g_hiz, g_cull.hiz))
    {
        emit(candidate, data, 2);
    }
}
