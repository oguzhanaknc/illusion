#include "IrradianceRelighter.hpp"

#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/render/BuiltinShaders.hpp>

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace illusion
{
namespace
{

constexpr u64 kSurfaceMapBytes =
    static_cast<u64>(kIrradianceSurfaceTexels) * kIrradianceSurfaceTexels * sizeof(ProbeSurface);
constexpr u32 kDistanceTexels = kIrradianceDistanceTexels * kIrradianceDistanceTexels;
constexpr u32 kStateWords = kDistanceTexels + 1; // a distance map and whether the probe is alive
constexpr u64 kProbeShBytes = static_cast<u64>(kIrradianceShTexels) * sizeof(Vec4);

nvrhi::ComputePipelineHandle createPipeline(nvrhi::IDevice* device, nvrhi::IBindingLayout* layout,
                                            std::span<const std::byte> code, const char* name)
{
    nvrhi::ShaderHandle shader =
        device->createShader(nvrhi::ShaderDesc().setShaderType(nvrhi::ShaderType::Compute).setDebugName(name),
                             code.data(), code.size());
    if (!shader)
    {
        return nullptr;
    }
    return device->createComputePipeline(
        nvrhi::ComputePipelineDesc().setComputeShader(shader).addBindingLayout(layout));
}

nvrhi::BufferHandle createStructured(nvrhi::IDevice* device, u64 bytes, u32 stride, bool writable,
                                     const char* name)
{
    nvrhi::BufferDesc desc;
    desc.byteSize = bytes;
    desc.structStride = stride;
    desc.canHaveUAVs = writable;
    desc.debugName = name;
    desc.enableAutomaticStateTracking(writable ? nvrhi::ResourceStates::UnorderedAccess
                                               : nvrhi::ResourceStates::ShaderResource);
    return device->createBuffer(desc);
}

} // namespace

bool IrradianceRelighter::initialize(nvrhi::IDevice* device)
{
    m_device = device;
    nvrhi::BindingLayoutDesc relight;
    relight.visibility = nvrhi::ShaderType::Compute;
    relight.bindings = {
        nvrhi::BindingLayoutItem::VolatileConstantBuffer(0),
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::Texture_SRV(1),
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(2),
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(3),
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(4),
        nvrhi::BindingLayoutItem::Texture_SRV(5),
        nvrhi::BindingLayoutItem::Sampler(0),
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0),
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(Push)),
    };
    m_relightLayout = device->createBindingLayout(relight);
    nvrhi::BindingLayoutDesc resolve;
    resolve.visibility = nvrhi::ShaderType::Compute;
    resolve.bindings = {
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0),
        nvrhi::BindingLayoutItem::Texture_UAV(1),
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(Push)),
    };
    m_resolveLayout = device->createBindingLayout(resolve);
    nvrhi::BindingLayoutDesc states;
    states.visibility = nvrhi::ShaderType::Compute;
    states.bindings = {
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(2),
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(6),
        nvrhi::BindingLayoutItem::Texture_UAV(1),
        nvrhi::BindingLayoutItem::Texture_UAV(2),
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(Push)),
    };
    m_switchLayout = device->createBindingLayout(states);
    if (!m_relightLayout || !m_resolveLayout || !m_switchLayout)
    {
        return false;
    }
    m_relight = createPipeline(device, m_relightLayout, shaders::irradianceRelight(), "Irradiance relight");
    m_resolve = createPipeline(device, m_resolveLayout, shaders::irradianceResolve(), "Irradiance resolve");
    m_switch = createPipeline(device, m_switchLayout, shaders::irradianceSwitch(), "Irradiance switch");
    m_sampler = device->createSampler(
        nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::ClampToEdge));
    m_records = createStructured(
        device, static_cast<u64>(IrradianceVolumeSet::kMaxVolumes) * sizeof(GpuIrradianceVolume),
        sizeof(GpuIrradianceVolume), false, "Live irradiance volumes");
    m_lights = createStructured(device, static_cast<u64>(kMaxLights) * sizeof(Light), sizeof(Light), false,
                                "Live irradiance lights");
    return m_relight && m_resolve && m_switch && m_sampler && m_records && m_lights;
}

bool IrradianceRelighter::upload(nvrhi::ICommandList* commands, const IrradianceVolumeSet& volumes)
{
    ILL_PROFILE_SCOPE();
    m_liveCount = volumes.liveVolumes(m_live);
    m_liveProbes = 0;
    m_maps = 0;
    m_turn = 0;
    for (const LiveIrradianceVolume& volume : live())
    {
        m_liveProbes += volume.probes;
        m_maps += volume.alternate != nullptr ? 2 * volume.probes : volume.probes;
    }
    if (m_maps > m_capacity)
    {
        m_relightSet = nullptr;
        m_resolveSet = nullptr;
        m_switchSet = nullptr;
        m_capacity = 0;
        m_surfaces = createStructured(m_device, m_maps * kSurfaceMapBytes, sizeof(ProbeSurface), false,
                                      "Live irradiance surfaces");
        m_relit =
            createStructured(m_device, m_maps * kProbeShBytes, sizeof(Vec4), true, "Live irradiance SH");
        m_states = createStructured(m_device, static_cast<u64>(m_maps) * kStateWords * sizeof(u32),
                                    sizeof(u32), false, "Live irradiance states");
        if (!m_surfaces || !m_relit || !m_states)
        {
            ILL_LOG_ERROR("Render", "SceneRenderer: cannot create the buffers of live irradiance volumes");
            m_liveCount = 0;
            m_liveProbes = 0;
            m_maps = 0;
            return false;
        }
        m_capacity = m_maps;
    }
    u64 offset = 0;
    for (const LiveIrradianceVolume& volume : live())
    {
        const u64 bytes = volume.probes * kSurfaceMapBytes;
        for (const ProbeData* data : {volume.data, volume.alternate})
        {
            if (data != nullptr)
            {
                commands->writeBuffer(m_surfaces, std::span(data->payload).last(bytes).data(), bytes, offset);
                offset += bytes;
            }
        }
    }
    u64 states = 0;
    for (const LiveIrradianceVolume& volume : live())
    {
        if (volume.alternate == nullptr)
        {
            continue;
        }
        for (const ProbeData* data : {volume.data, volume.alternate})
        {
            m_stateScratch.resize(static_cast<usize>(volume.probes) * kStateWords);
            const std::byte* sh = data->payload.data();
            const std::byte* distances =
                sh + static_cast<usize>(volume.probes) * kIrradianceShTexels * sizeof(u64);
            for (usize probe = 0; probe < volume.probes; ++probe)
            {
                u32* target = m_stateScratch.data() + probe * kStateWords;
                std::memcpy(target, distances + probe * kDistanceTexels * sizeof(u32),
                            kDistanceTexels * sizeof(u32));
                u64 last = 0;
                std::memcpy(&last, sh + ((probe + 1) * kIrradianceShTexels - 1) * sizeof(u64), sizeof(last));
                target[kDistanceTexels] = glm::unpackHalf4x16(last).w > 0.5f ? 1u : 0u;
            }
            const usize bytes = m_stateScratch.size() * sizeof(u32);
            commands->writeBuffer(m_states, m_stateScratch.data(), bytes, states);
            states += bytes;
        }
    }
    return true;
}

bool IrradianceRelighter::createSets(const Frame& frame)
{
    const std::array<nvrhi::IResource*, 4> wanted{frame.viewConstants, frame.environment, frame.sh,
                                                  frame.distances};
    if (m_relightSet && m_resolveSet && m_switchSet && wanted == m_bound)
    {
        return true;
    }
    nvrhi::BindingSetDesc relight;
    relight.bindings = {
        nvrhi::BindingSetItem::ConstantBuffer(0, frame.viewConstants),
        nvrhi::BindingSetItem::Texture_SRV(0, frame.sh),
        nvrhi::BindingSetItem::Texture_SRV(1, frame.distances),
        nvrhi::BindingSetItem::StructuredBuffer_SRV(2, m_records),
        nvrhi::BindingSetItem::StructuredBuffer_SRV(3, m_surfaces),
        nvrhi::BindingSetItem::StructuredBuffer_SRV(4, m_lights),
        nvrhi::BindingSetItem::Texture_SRV(5, frame.environment),
        nvrhi::BindingSetItem::Sampler(0, m_sampler),
        nvrhi::BindingSetItem::StructuredBuffer_UAV(0, m_relit),
        nvrhi::BindingSetItem::PushConstants(1, sizeof(Push)),
    };
    m_relightSet = m_device->createBindingSet(relight, m_relightLayout);
    nvrhi::BindingSetDesc resolve;
    resolve.bindings = {
        nvrhi::BindingSetItem::StructuredBuffer_UAV(0, m_relit),
        nvrhi::BindingSetItem::Texture_UAV(1, frame.sh),
        nvrhi::BindingSetItem::PushConstants(1, sizeof(Push)),
    };
    m_resolveSet = m_device->createBindingSet(resolve, m_resolveLayout);
    nvrhi::BindingSetDesc states;
    states.bindings = {
        nvrhi::BindingSetItem::StructuredBuffer_SRV(2, m_records),
        nvrhi::BindingSetItem::StructuredBuffer_SRV(6, m_states),
        nvrhi::BindingSetItem::Texture_UAV(1, frame.sh),
        nvrhi::BindingSetItem::Texture_UAV(2, frame.distances),
        nvrhi::BindingSetItem::PushConstants(1, sizeof(Push)),
    };
    m_switchSet = m_device->createBindingSet(states, m_switchLayout);
    m_bound = wanted;
    return m_relightSet && m_resolveSet && m_switchSet;
}

u32 IrradianceRelighter::relight(nvrhi::ICommandList* commands, const IrradianceVolumeSet& volumes,
                                 const Frame& frame)
{
    ILL_PROFILE_SCOPE();
    if (m_liveProbes == 0 || frame.probes == 0 || !createSets(frame))
    {
        return 0;
    }
    std::array<GpuIrradianceVolume, IrradianceVolumeSet::kMaxVolumes> records;
    const u32 recordCount = volumes.buildAllRecords(records);
    for (GpuIrradianceVolume& record : std::span(records).first(recordCount))
    {
        // The volumes' light is lit into them again each frame: an intensity above one would never settle.
        record.params.x = std::min(record.params.x, 1.0f);
    }
    commands->writeBuffer(m_records, records.data(), recordCount * sizeof(GpuIrradianceVolume));
    const auto lights = static_cast<u32>(std::min<usize>(frame.lights.size(), kMaxLights));
    if (lights > 0)
    {
        commands->writeBuffer(m_lights, frame.lights.data(), lights * sizeof(Light));
    }

    // Every stride-th probe takes its turn, so the budget holds and neighbours are lit in different frames.
    const u32 budget = std::min(frame.probes, m_liveProbes);
    const u32 stride = (m_liveProbes + budget - 1) / budget;
    const f32 elapsed = frame.deltaSeconds * static_cast<f32>(stride);
    const f32 weight = frame.smoothing > 0.0f ? 1.0f - std::exp(-elapsed / frame.smoothing) : 1.0f;
    const u32 turn = m_turn % stride;
    m_turn = turn + 1;

    struct Share
    {
        Push push;
        u32 count;
    };
    std::array<Share, IrradianceVolumeSet::kMaxVolumes> shares;
    u32 shareCount = 0;
    u32 lit = 0;
    u32 before = 0; // live probes of the volumes before this one
    u32 maps = 0;   // their surface maps
    u32 states = 0; // the records of m_states before this volume's
    for (const LiveIrradianceVolume& volume : live())
    {
        // The probes are numbered through all live volumes; the turn takes those with number % stride ==
        // turn.
        const u32 first = (turn + stride - before % stride) % stride;
        const u32 count = first < volume.probes ? (volume.probes - first + stride - 1) / stride : 0;
        if (count > 0)
        {
            shares[shareCount++] = Share{Push{volume.record,
                                              recordCount,
                                              volume.firstProbe + first,
                                              stride,
                                              maps - volume.firstProbe,
                                              lights,
                                              lit,
                                              weight,
                                              volume.alternate != nullptr ? volume.probes : 0u,
                                              states - volume.firstProbe,
                                              {},
                                              frame.background,
                                              frame.alternateRegion},
                                         count};
            lit += count;
        }
        before += volume.probes;
        maps += volume.alternate != nullptr ? 2 * volume.probes : volume.probes;
        states += volume.alternate != nullptr ? 2 * volume.probes : 0u;
    }

    nvrhi::ComputeState state;
    // Probes that the region reached or left first take the distance map of their state.
    state.pipeline = m_switch;
    state.bindings = {m_switchSet};
    for (const Share& share : std::span(shares).first(shareCount))
    {
        if (share.push.alternateProbes > 0)
        {
            commands->setComputeState(state);
            commands->setPushConstants(&share.push, sizeof(Push));
            commands->dispatch(share.count);
        }
    }
    state.pipeline = m_relight;
    state.bindings = {m_relightSet};
    for (const Share& share : std::span(shares).first(shareCount))
    {
        commands->setComputeState(state);
        commands->setPushConstants(&share.push, sizeof(Push));
        commands->dispatch(share.count);
    }
    state.pipeline = m_resolve;
    state.bindings = {m_resolveSet};
    for (const Share& share : std::span(shares).first(shareCount))
    {
        commands->setComputeState(state);
        commands->setPushConstants(&share.push, sizeof(Push));
        commands->dispatch(share.count);
    }
    return lit;
}

} // namespace illusion
