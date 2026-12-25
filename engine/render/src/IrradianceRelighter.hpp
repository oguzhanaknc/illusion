#pragma once

// Internal: the passes that light the probes of live irradiance volumes while the scene runs
// (IrradianceVolume::live, docs/adr/0077-live-irradiance-volumes.md). The surfaces each probe saw in the bake
// (ProbeSurface) are lit by the frame's lights and by the volumes' own light of the last frame, projected
// into SH and blended into the SH atlas that the forward passes read. Layouts must match
// IrradianceRelight.slang.

#include "IrradianceVolumes.hpp"

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <nvrhi/nvrhi.h>

#include <array>
#include <span>
#include <vector>

namespace illusion
{

class IrradianceRelighter
{
public:
    // Point and spot lights that may light live volumes in one frame.
    static constexpr u32 kMaxLights = 64;

    // A light of the relight passes (LocalLightData in Common.slang; params.z: 1 when it casts shadows).
    struct Light
    {
        Vec4 positionRange;
        Vec4 color;
        Vec4 spot;
        Vec4 params;
    };

    // What the passes read and write, all owned by the renderer.
    struct Frame
    {
        nvrhi::IBuffer* viewConstants = nullptr; // written for this frame
        nvrhi::ITexture* environment = nullptr;  // the specular cube of the sky
        nvrhi::ITexture* sh = nullptr;           // the atlases of the volume set
        nvrhi::ITexture* distances = nullptr;
        std::span<const Light> lights; // at most kMaxLights
        u32 probes = 0;                // most probes lit
        f32 deltaSeconds = 0.0f;       // above 0
        f32 smoothing = 0.0f;          // time constant in seconds
        Vec4 background{0.0f}; // rgb: radiance where nothing is seen, if w is 1; else the environment's
        // xyz: centre, w: radius of the region where volumes show their second state (0: none).
        Vec4 alternateRegion{0.0f};
    };

    // Creates the pipelines; the buffers are made for the first live volume. False on failure.
    bool initialize(nvrhi::IDevice* device);

    // Takes over the live volumes of @p volumes after its atlases were filled again: uploads their surface
    // maps. Allocates only when they need more room. False (nothing is lit until the next call) on failure.
    bool upload(nvrhi::ICommandList* commands, const IrradianceVolumeSet& volumes);

    // The live volumes of the last upload().
    [[nodiscard]] std::span<const LiveIrradianceVolume> live() const noexcept
    {
        return std::span(m_live).first(m_liveCount);
    }

    // Lights this frame's share of the probes and blends them into the SH atlas; returns how many.
    u32 relight(nvrhi::ICommandList* commands, const IrradianceVolumeSet& volumes, const Frame& frame);

private:
    struct Push
    {
        u32 volume;
        u32 volumeCount;
        u32 firstProbe;
        u32 stride;
        u32 surfaceOffset;
        u32 lightCount;
        u32 firstOutput;
        f32 weight;
        u32 alternateProbes;
        u32 distanceOffset;
        u32 padding[2];
        Vec4 background;
        Vec4 region;
    };
    static_assert(sizeof(Push) == 80);

    [[nodiscard]] bool createSets(const Frame& frame);

    nvrhi::IDevice* m_device = nullptr;
    nvrhi::BindingLayoutHandle m_relightLayout;
    nvrhi::BindingLayoutHandle m_resolveLayout;
    nvrhi::BindingLayoutHandle m_switchLayout;
    nvrhi::ComputePipelineHandle m_relight;
    nvrhi::ComputePipelineHandle m_resolve;
    nvrhi::ComputePipelineHandle m_switch;
    nvrhi::SamplerHandle m_sampler;
    nvrhi::BufferHandle m_records; // GpuIrradianceVolume, IrradianceVolumeSet::kMaxVolumes
    nvrhi::BufferHandle m_lights;  // Light, kMaxLights
    // ProbeSurface maps of the live volumes, one volume after the other, each with those of its second state
    // behind the first.
    nvrhi::BufferHandle m_surfaces;
    // For volumes with a second state, in the same order: each probe's distance map and whether it is alive.
    nvrhi::BufferHandle m_states;
    nvrhi::BufferHandle m_relit; // the lit probes' SH before it is blended
    nvrhi::BindingSetHandle m_relightSet;
    nvrhi::BindingSetHandle m_resolveSet;
    nvrhi::BindingSetHandle m_switchSet;
    std::array<nvrhi::IResource*, 4> m_bound{}; // what the sets hold of the renderer's

    std::array<LiveIrradianceVolume, IrradianceVolumeSet::kMaxVolumes> m_live;
    u32 m_liveCount = 0;
    u32 m_liveProbes = 0;
    u32 m_maps = 0;     // surface maps of the live volumes, those of second states included
    u32 m_capacity = 0; // surface maps the buffers have room for
    std::vector<u32> m_stateScratch;
    u32 m_turn = 0; // which of the interleaved shares comes next
};

} // namespace illusion
