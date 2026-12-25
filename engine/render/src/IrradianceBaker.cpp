#include "IrradianceBaker.hpp"

#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/render/BuiltinShaders.hpp>

#include <glm/gtc/packing.hpp>

#include <cstring>
#include <span>

namespace illusion
{
namespace
{

constexpr u32 kGroupSize = 8;
constexpr u32 kSurfaceGroupSize = 4;
constexpr usize kDistanceProbeTexels =
    static_cast<usize>(kIrradianceDistanceTexels) * kIrradianceDistanceTexels;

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

nvrhi::BufferHandle createOutput(nvrhi::IDevice* device, usize elements, u32 stride, const char* name)
{
    nvrhi::BufferDesc desc;
    desc.byteSize = static_cast<u64>(elements) * stride;
    desc.structStride = stride;
    desc.canHaveUAVs = true;
    desc.debugName = name;
    desc.enableAutomaticStateTracking(nvrhi::ResourceStates::UnorderedAccess);
    return device->createBuffer(desc);
}

nvrhi::BufferHandle createStaging(nvrhi::IDevice* device, u64 bytes, const char* name)
{
    nvrhi::BufferDesc desc;
    desc.byteSize = bytes;
    desc.cpuAccess = nvrhi::CpuAccessMode::Read;
    desc.debugName = name;
    desc.enableAutomaticStateTracking(nvrhi::ResourceStates::CopyDest);
    return device->createBuffer(desc);
}

// Copies the contents of @p staging to @p target. Returns false when it cannot be mapped.
bool readBytes(nvrhi::IDevice* device, nvrhi::IBuffer* staging, std::span<std::byte> target)
{
    const void* data = device->mapBuffer(staging, nvrhi::CpuAccessMode::Read);
    if (data == nullptr)
    {
        return false;
    }
    std::memcpy(target.data(), data, target.size());
    device->unmapBuffer(staging);
    return true;
}

} // namespace

bool IrradianceBaker::initialize(nvrhi::IDevice* device)
{
    m_device = device;
    nvrhi::BindingLayoutDesc capture;
    capture.visibility = nvrhi::ShaderType::Compute;
    capture.bindings = {
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::Texture_SRV(1),
        nvrhi::BindingLayoutItem::Texture_UAV(0),
        nvrhi::BindingLayoutItem::Texture_UAV(1),
        nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Push)),
    };
    m_captureLayout = device->createBindingLayout(capture);
    nvrhi::BindingLayoutDesc resolve;
    resolve.visibility = nvrhi::ShaderType::Compute;
    resolve.bindings = {
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0),
        nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Push)),
    };
    m_resolveLayout = device->createBindingLayout(resolve);
    nvrhi::BindingLayoutDesc surface;
    surface.visibility = nvrhi::ShaderType::Compute;
    surface.bindings = {
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::Texture_SRV(1),
        nvrhi::BindingLayoutItem::Texture_SRV(2),
        nvrhi::BindingLayoutItem::Texture_SRV(3),
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0),
        nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Push)),
    };
    m_surfaceLayout = device->createBindingLayout(surface);
    if (!m_captureLayout || !m_resolveLayout || !m_surfaceLayout)
    {
        return false;
    }
    m_capture =
        createPipeline(device, m_captureLayout, shaders::irradianceCaptureFace(), "Irradiance capture");
    m_project = createPipeline(device, m_resolveLayout, shaders::irradianceProjectSh(), "Irradiance SH");
    m_distance =
        createPipeline(device, m_resolveLayout, shaders::irradianceDistanceMap(), "Irradiance distance map");
    m_surface =
        createPipeline(device, m_surfaceLayout, shaders::irradianceSurfaceMap(), "Irradiance surface map");
    if (!m_capture || !m_project || !m_distance || !m_surface)
    {
        return false;
    }
    nvrhi::TextureDesc color;
    color.dimension = nvrhi::TextureDimension::Texture2DArray;
    color.width = kCaptureSize;
    color.height = kCaptureSize;
    color.arraySize = 6;
    color.format = nvrhi::Format::RGBA16_FLOAT;
    color.isUAV = true;
    color.debugName = "Irradiance capture colour";
    color.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    for (nvrhi::TextureHandle& texture : m_captureColors)
    {
        texture = device->createTexture(color);
        if (!texture)
        {
            return false;
        }
    }
    nvrhi::TextureDesc distance = color;
    distance.format = nvrhi::Format::R32_FLOAT;
    distance.debugName = "Irradiance capture distances";
    m_captureDistance = device->createTexture(distance);
    distance.debugName = "Irradiance surface distances";
    m_surfaceDistance = device->createTexture(distance);
    return m_captureDistance && m_surfaceDistance;
}

bool IrradianceBaker::prepare(u32 probes, bool surfaces)
{
    m_probes = probes;
    m_sh = createOutput(m_device, static_cast<usize>(probes) * kIrradianceShTexels, sizeof(Vec4),
                        "Irradiance SH");
    m_distances = createOutput(m_device, static_cast<usize>(probes) * kDistanceProbeTexels, sizeof(Vec2),
                               "Irradiance distances");
    m_surfaces =
        surfaces
            ? createOutput(m_device,
                           static_cast<usize>(probes) * kIrradianceSurfaceTexels * kIrradianceSurfaceTexels,
                           sizeof(ProbeSurface), "Irradiance surfaces")
            : nullptr;
    m_surfaceSet = nullptr;
    if (!m_sh || !m_distances || (surfaces && !m_surfaces))
    {
        return false;
    }
    nvrhi::BindingSetDesc project;
    project.bindings = {
        nvrhi::BindingSetItem::Texture_SRV(0, m_captureColors[static_cast<usize>(Layer::Lit)]),
        nvrhi::BindingSetItem::StructuredBuffer_UAV(0, m_sh),
        nvrhi::BindingSetItem::PushConstants(0, sizeof(Push)),
    };
    m_projectSet = m_device->createBindingSet(project, m_resolveLayout);
    nvrhi::BindingSetDesc distance;
    distance.bindings = {
        nvrhi::BindingSetItem::Texture_SRV(0, m_captureDistance),
        nvrhi::BindingSetItem::StructuredBuffer_UAV(0, m_distances),
        nvrhi::BindingSetItem::PushConstants(0, sizeof(Push)),
    };
    m_distanceSet = m_device->createBindingSet(distance, m_resolveLayout);
    if (surfaces)
    {
        nvrhi::BindingSetDesc surface;
        surface.bindings = {
            nvrhi::BindingSetItem::Texture_SRV(0, m_captureColors[static_cast<usize>(Layer::Unlit)]),
            nvrhi::BindingSetItem::Texture_SRV(1, m_captureColors[static_cast<usize>(Layer::Normals)]),
            nvrhi::BindingSetItem::Texture_SRV(2, m_captureColors[static_cast<usize>(Layer::Emission)]),
            nvrhi::BindingSetItem::Texture_SRV(3, m_surfaceDistance),
            nvrhi::BindingSetItem::StructuredBuffer_UAV(0, m_surfaces),
            nvrhi::BindingSetItem::PushConstants(0, sizeof(Push)),
        };
        m_surfaceSet = m_device->createBindingSet(surface, m_surfaceLayout);
    }
    return m_projectSet && m_distanceSet && (!surfaces || m_surfaceSet);
}

nvrhi::BindingSetHandle IrradianceBaker::captureSet(nvrhi::ITexture* color, nvrhi::ITexture* depth,
                                                    Layer layer)
{
    if (color != m_captureSetColor || depth != m_captureSetDepth)
    {
        m_captureSets = {};
        m_captureSetColor = color;
        m_captureSetDepth = depth;
    }
    nvrhi::BindingSetHandle& set = m_captureSets[static_cast<usize>(layer)];
    if (!set)
    {
        nvrhi::BindingSetDesc desc;
        desc.bindings = {
            nvrhi::BindingSetItem::Texture_SRV(0, color),
            nvrhi::BindingSetItem::Texture_SRV(1, depth),
            nvrhi::BindingSetItem::Texture_UAV(0, m_captureColors[static_cast<usize>(layer)]),
            nvrhi::BindingSetItem::Texture_UAV(1,
                                               layer == Layer::Lit ? m_captureDistance : m_surfaceDistance),
            nvrhi::BindingSetItem::PushConstants(0, sizeof(Push)),
        };
        set = m_device->createBindingSet(desc, m_captureLayout);
    }
    return set;
}

void IrradianceBaker::captureFace(nvrhi::ICommandList* commands, nvrhi::ITexture* color,
                                  nvrhi::ITexture* depth, Layer layer, u32 face, f32 nearPlane,
                                  f32 maxDistance)
{
    nvrhi::ComputeState state;
    state.pipeline = m_capture;
    state.bindings = {captureSet(color, depth, layer)};
    commands->setComputeState(state);
    const Push push{kCaptureSize, face, 0, nearPlane, layer == Layer::Lit ? maxDistance : kSurfaceReach, {}};
    commands->setPushConstants(&push, sizeof(push));
    constexpr u32 kGroups = (kCaptureSize + kGroupSize - 1) / kGroupSize;
    commands->dispatch(kGroups, kGroups, 1);
}

void IrradianceBaker::finishProbe(nvrhi::ICommandList* commands, u32 probe)
{
    const Push push{kCaptureSize, 0, probe, 0.0f, kSurfaceReach, {}};
    nvrhi::ComputeState state;
    state.pipeline = m_project;
    state.bindings = {m_projectSet};
    commands->setComputeState(state);
    commands->setPushConstants(&push, sizeof(push));
    commands->dispatch(1, 1, 1);
    state.pipeline = m_distance;
    state.bindings = {m_distanceSet};
    commands->setComputeState(state);
    commands->setPushConstants(&push, sizeof(push));
    constexpr u32 kGroups = (kIrradianceDistanceTexels + kGroupSize - 1) / kGroupSize;
    commands->dispatch(kGroups, kGroups, 1);
    if (m_surfaceSet)
    {
        state.pipeline = m_surface;
        state.bindings = {m_surfaceSet};
        commands->setComputeState(state);
        commands->setPushConstants(&push, sizeof(push));
        constexpr u32 kSurfaceGroups = (kIrradianceSurfaceTexels + kSurfaceGroupSize - 1) / kSurfaceGroupSize;
        commands->dispatch(kSurfaceGroups, kSurfaceGroups, 1);
    }
}

std::optional<std::vector<std::byte>> IrradianceBaker::readPayload()
{
    ILL_PROFILE_SCOPE();
    const u64 shBytes = m_sh->getDesc().byteSize;
    const u64 distanceBytes = m_distances->getDesc().byteSize;
    const nvrhi::BufferHandle shStaging = createStaging(m_device, shBytes, "Irradiance SH read-back");
    const nvrhi::BufferHandle distanceStaging =
        createStaging(m_device, distanceBytes, "Irradiance distance read-back");
    const u64 surfaceBytes = m_surfaces ? m_surfaces->getDesc().byteSize : 0;
    const nvrhi::BufferHandle surfaceStaging =
        m_surfaces ? createStaging(m_device, surfaceBytes, "Irradiance surface read-back") : nullptr;
    const nvrhi::CommandListHandle commands = m_device->createCommandList();
    if (!shStaging || !distanceStaging || (m_surfaces && !surfaceStaging) || !commands)
    {
        return std::nullopt;
    }
    commands->open();
    commands->copyBuffer(shStaging, 0, m_sh, 0, shBytes);
    commands->copyBuffer(distanceStaging, 0, m_distances, 0, distanceBytes);
    if (m_surfaces)
    {
        commands->copyBuffer(surfaceStaging, 0, m_surfaces, 0, surfaceBytes);
    }
    commands->close();
    m_device->executeCommandList(commands);
    m_device->waitForIdle();

    std::vector<std::byte> payload(
        irradiancePayloadBytes(m_probes, m_surfaces ? kIrradianceSurfaceTexels : 0u));
    const auto* sh = static_cast<const Vec4*>(m_device->mapBuffer(shStaging, nvrhi::CpuAccessMode::Read));
    if (sh == nullptr)
    {
        return std::nullopt;
    }
    const usize shTexels = static_cast<usize>(m_probes) * kIrradianceShTexels;
    for (usize i = 0; i < shTexels; ++i)
    {
        const u64 texel = glm::packHalf4x16(sh[i]);
        std::memcpy(payload.data() + i * sizeof(u64), &texel, sizeof(texel));
    }
    m_device->unmapBuffer(shStaging);
    const auto* distances =
        static_cast<const Vec2*>(m_device->mapBuffer(distanceStaging, nvrhi::CpuAccessMode::Read));
    if (distances == nullptr)
    {
        return std::nullopt;
    }
    std::byte* target = payload.data() + shTexels * sizeof(u64);
    const usize distanceTexels = static_cast<usize>(m_probes) * kDistanceProbeTexels;
    for (usize i = 0; i < distanceTexels; ++i)
    {
        const u32 texel = glm::packHalf2x16(distances[i]);
        std::memcpy(target + i * sizeof(u32), &texel, sizeof(texel));
    }
    m_device->unmapBuffer(distanceStaging);
    if (m_surfaces &&
        !readBytes(m_device, surfaceStaging, std::span(payload).last(static_cast<usize>(surfaceBytes))))
    {
        return std::nullopt;
    }
    return payload;
}

} // namespace illusion
