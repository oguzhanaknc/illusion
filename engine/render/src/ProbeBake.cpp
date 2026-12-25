#include "IrradianceBaker.hpp"

#include <illusion/core/Log.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/ProbeBake.hpp>
#include <illusion/render/RenderDevice.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace illusion
{
namespace
{

constexpr u32 kMaxBakedProbes = 128;
constexpr u32 kBakeCapturesPerFrame = 16;

bool finite(Vec3 v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// The probes the renderer captures (ReflectionProbeScheduler::add() ignores the others).
bool finiteProbe(const Transform& transform, const ReflectionProbe& probe) noexcept
{
    return finite(transform.position) && finite(probe.size * transform.scale) &&
           finite(Vec3(transform.rotation.x, transform.rotation.y, transform.rotation.z)) &&
           std::isfinite(transform.rotation.w) && std::isfinite(probe.blendDistance) &&
           std::isfinite(probe.intensity) && std::isfinite(probe.nearPlane);
}

// An irradiance volume to bake, with the box of its probes.
struct BakeVolume
{
    Entity entity;
    Vec3 position{0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 halfSize{0.0f};
    std::array<u32, 3> counts{0, 0, 0};
    bool live = false;
};

bool finiteVolume(const Transform& transform, const IrradianceVolume& volume) noexcept
{
    const Vec3 size = volume.size * transform.scale;
    return finite(transform.position) && finite(size) && size.x != 0.0f && size.y != 0.0f && size.z != 0.0f &&
           finite(Vec3(transform.rotation.x, transform.rotation.y, transform.rotation.z)) &&
           std::isfinite(transform.rotation.w) && irradianceProbeCount(volume.probeCounts) != 0;
}

// The views of a capture look along the faces of a cube map (+x, -x, +y, -y, +z, -z), as
// IrradianceBakeCommon.slang expects.
constexpr std::array<Vec3, 6> kFaceForward{Vec3(1, 0, 0),  Vec3(-1, 0, 0), Vec3(0, 1, 0),
                                           Vec3(0, -1, 0), Vec3(0, 0, 1),  Vec3(0, 0, -1)};
constexpr std::array<Vec3, 6> kFaceUp{Vec3(0, 1, 0), Vec3(0, 1, 0), Vec3(0, 0, -1),
                                      Vec3(0, 0, 1), Vec3(0, 1, 0), Vec3(0, 1, 0)};

// The layers of a capture and the views that show them; volumes that are not live take the first alone.
constexpr std::array<std::pair<IrradianceBaker::Layer, RenderDebugView>, 4> kCaptureLayers{
    std::pair{IrradianceBaker::Layer::Lit, RenderDebugView::Lit},
    std::pair{IrradianceBaker::Layer::Unlit, RenderDebugView::Unlit},
    std::pair{IrradianceBaker::Layer::Emission, RenderDebugView::Emission},
    std::pair{IrradianceBaker::Layer::Normals, RenderDebugView::Normals}};

} // namespace

std::string_view reflectionProbeBakeErrorName(ReflectionProbeBakeError error) noexcept
{
    switch (error)
    {
    case ReflectionProbeBakeError::Renderer:
        return "Renderer";
    case ReflectionProbeBakeError::TooManyProbes:
        return "TooManyProbes";
    case ReflectionProbeBakeError::Readback:
        return "Readback";
    }
    return "Renderer";
}

Expected<std::vector<BakedReflectionProbe>, ReflectionProbeBakeError>
bakeReflectionProbes(RenderDevice& device, RenderResources& resources, World& world,
                     const ReflectionProbeBakeDesc& desc)
{
    ILL_PROFILE_SCOPE();
    std::vector<Entity> probes;
    world.query<const Transform, const ReflectionProbe>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const ReflectionProbe& probe) {
            if (finiteProbe(transform, probe))
            {
                probes.push_back(entity);
            }
        });
    std::sort(probes.begin(), probes.end(), [](Entity a, Entity b) { return a.index < b.index; });
    std::vector<BakedReflectionProbe> baked;
    if (probes.empty())
    {
        return baked;
    }
    if (probes.size() > kMaxBakedProbes)
    {
        return unexpected(ReflectionProbeBakeError::TooManyProbes);
    }

    SceneRendererDesc rendererDesc = desc.renderer;
    rendererDesc.reflectionProbes.enabled = true;
    rendererDesc.reflectionProbes.slots = static_cast<u32>(probes.size());
    rendererDesc.reflectionProbes.capturesPerFrame = kBakeCapturesPerFrame;
    rendererDesc.reflectionProbes.capturesSeeProbes = true;
    rendererDesc.maxGrassInstances = 0;
    rendererDesc.backgroundPipelines = false;
    const std::unique_ptr<SceneRenderer> renderer = SceneRenderer::create(device, resources, rendererDesc);
    nvrhi::TextureDesc targetDesc;
    targetDesc.width = 16;
    targetDesc.height = 16;
    targetDesc.format = rendererDesc.colorFormat;
    targetDesc.isRenderTarget = true;
    targetDesc.debugName = "Reflection probe bake target";
    targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
    const nvrhi::TextureHandle target = device.device()->createTexture(targetDesc);
    if (!renderer || !target)
    {
        return unexpected(ReflectionProbeBakeError::Renderer);
    }

    // The view only orders the captures; its own image is thrown away.
    RenderView view = RenderView::fromCamera(Transform{}, Camera{}, 1.0f);
    view.hiddenEntities = desc.hiddenEntities;
    view.animation = desc.animation;
    view.decals = desc.decals;
    const u32 bounces = std::clamp(desc.bounces, 1u, 4u);
    const auto frames = static_cast<u32>(probes.size() / kBakeCapturesPerFrame) + 2;
    for (u32 bounce = 0; bounce < bounces; ++bounce)
    {
        // Also before the first pass: probes with baked data are captured, not uploaded.
        renderer->refreshReflectionProbes();
        for (u32 frame = 0; frame < frames; ++frame)
        {
            const nvrhi::CommandListHandle commands = device.device()->createCommandList();
            commands->open();
            renderer->render(commands, target, world, view, desc.jobs);
            commands->close();
            device.device()->executeCommandList(commands);
            if (renderer->stats().reflectionProbesPending == 0)
            {
                break;
            }
        }
        device.waitIdle();
    }

    baked.reserve(probes.size());
    for (const Entity entity : probes)
    {
        std::optional<ProbeData> data = renderer->readReflectionProbe(entity);
        if (!data)
        {
            ILL_LOG_WARN("Render", "bakeReflectionProbes: cannot read back the probe of Entity {}",
                         entity.index);
            return unexpected(ReflectionProbeBakeError::Readback);
        }
        baked.push_back(BakedReflectionProbe{entity, std::move(*data)});
    }
    return baked;
}

std::string_view irradianceVolumeBakeErrorName(IrradianceVolumeBakeError error) noexcept
{
    switch (error)
    {
    case IrradianceVolumeBakeError::Renderer:
        return "Renderer";
    case IrradianceVolumeBakeError::Readback:
        return "Readback";
    }
    return "Renderer";
}

Expected<std::vector<BakedIrradianceVolume>, IrradianceVolumeBakeError>
bakeIrradianceVolumes(RenderDevice& device, RenderResources& resources, World& world,
                      const IrradianceVolumeBakeDesc& desc)
{
    ILL_PROFILE_SCOPE();
    std::vector<BakeVolume> volumes;
    world.query<const Transform, const IrradianceVolume>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const IrradianceVolume& volume) {
            if (finiteVolume(transform, volume))
            {
                volumes.push_back(BakeVolume{entity, transform.position, glm::normalize(transform.rotation),
                                             glm::abs(volume.size * transform.scale) * 0.5f,
                                             volume.probeCounts, volume.live});
            }
        });
    std::sort(volumes.begin(), volumes.end(),
              [](const BakeVolume& a, const BakeVolume& b) { return a.entity.index < b.entity.index; });
    std::vector<BakedIrradianceVolume> baked;
    if (volumes.empty())
    {
        return baked;
    }

    SceneRendererDesc rendererDesc = desc.renderer;
    rendererDesc.backFaceMask = true;
    // Tufts around a probe are not the inside of geometry, and they follow one camera (ADR 0076).
    rendererDesc.maxGrassInstances = 0;
    rendererDesc.post.ambientOcclusion.enabled = false;
    rendererDesc.post.temporalAntiAliasing.enabled = false;
    rendererDesc.post.bloom.enabled = false;
    rendererDesc.post.reflections.enabled = false;
    // They see one face at a time: a blocker across the edge of a face would leave a seam in the probe.
    rendererDesc.post.contactShadows.enabled = false;
    rendererDesc.post.depthOfField = false;
    rendererDesc.post.motionBlur = false;
    rendererDesc.occlusionCulling = false;
    rendererDesc.entityIds = false;
    rendererDesc.gpuTimers = false;
    rendererDesc.backgroundPipelines = false;
    rendererDesc.reflectionProbes.capturesPerFrame = kBakeCapturesPerFrame;
    rendererDesc.irradianceVolumes.liveProbesPerFrame = 0;
    const std::unique_ptr<SceneRenderer> renderer = SceneRenderer::create(device, resources, rendererDesc);
    nvrhi::TextureDesc targetDesc;
    targetDesc.width = IrradianceBaker::kCaptureSize;
    targetDesc.height = IrradianceBaker::kCaptureSize;
    targetDesc.format = rendererDesc.colorFormat;
    targetDesc.isRenderTarget = true;
    targetDesc.debugName = "Irradiance volume bake target";
    targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
    const nvrhi::TextureHandle target = device.device()->createTexture(targetDesc);
    IrradianceBaker baker;
    if (!renderer || !target || !baker.initialize(device.device()))
    {
        return unexpected(IrradianceVolumeBakeError::Renderer);
    }

    // The first pass sees no volume; later ones see the volumes of the pass before.
    std::vector<std::pair<Entity, std::optional<RenderIrradianceVolume>>> saved;
    saved.reserve(volumes.size());
    for (const BakeVolume& volume : volumes)
    {
        const RenderIrradianceVolume* existing = world.tryGet<RenderIrradianceVolume>(volume.entity);
        saved.emplace_back(volume.entity, existing != nullptr ? std::optional(*existing) : std::nullopt);
        world.remove<RenderIrradianceVolume>(volume.entity);
    }
    const auto restore = [&] {
        for (auto& [entity, component] : saved)
        {
            world.remove<RenderIrradianceVolume>(entity);
            if (component)
            {
                world.emplace<RenderIrradianceVolume>(entity, std::move(*component));
            }
        }
    };

    RenderView view;
    view.projection = perspectiveReversedZ(std::numbers::pi_v<f32> * 0.5f, 1.0f, 0.05f);
    view.lodFadeSeconds = 0.0f;
    view.hiddenEntities = desc.hiddenEntities;
    view.animation = desc.animation;
    view.decals = desc.decals;
    view.cameraCut = true;
    const auto submit = [&](auto&& record) {
        const nvrhi::CommandListHandle commands = device.device()->createCommandList();
        commands->open();
        record(commands.Get());
        commands->close();
        device.device()->executeCommandList(commands);
        // Waiting after each view (and retiring it) keeps the renderer's constant buffer versions within
        // bounds.
        device.waitIdle();
        device.collectGarbage();
    };
    // Reflection probes are captured (or uploaded) before any volume probe sees them.
    u32 reflectionProbes = 0;
    world.query<const ReflectionProbe>().without<Inactive>().each(
        [&](Entity, const ReflectionProbe&) { ++reflectionProbes; });
    for (u32 frame = 0; frame < reflectionProbes / kBakeCapturesPerFrame + 2; ++frame)
    {
        submit([&](nvrhi::ICommandList* commands) {
            renderer->render(commands, target, world, view, desc.jobs);
        });
        if (renderer->stats().reflectionProbesPending == 0)
        {
            break;
        }
    }

    const u32 bounces = std::clamp(desc.bounces, 1u, 4u);
    for (u32 bounce = 0; bounce < bounces; ++bounce)
    {
        baked.clear();
        for (const BakeVolume& volume : volumes)
        {
            const u32 probes = irradianceProbeCount(volume.counts);
            const Vec3 counts(static_cast<f32>(volume.counts[0]), static_cast<f32>(volume.counts[1]),
                              static_cast<f32>(volume.counts[2]));
            const Vec3 spacing = 2.0f * volume.halfSize / (counts - 1.0f);
            const f32 nearPlane = std::min(0.05f, 0.1f * std::min({spacing.x, spacing.y, spacing.z}));
            // Points are looked up within a cell of a probe; what lies much farther counts as open space.
            const f32 maxDistance = 2.0f * glm::length(spacing);
            // Live volumes also keep what the views show without light, which every pass sees the same.
            const bool surfaces = volume.live && bounce + 1 == bounces;
            if (!baker.prepare(probes, surfaces))
            {
                restore();
                return unexpected(IrradianceVolumeBakeError::Renderer);
            }
            view.projection = perspectiveReversedZ(std::numbers::pi_v<f32> * 0.5f, 1.0f, nearPlane);
            for (u32 probe = 0; probe < probes; ++probe)
            {
                const u32 x = probe % volume.counts[0];
                const u32 y = (probe / volume.counts[0]) % volume.counts[1];
                const u32 z = probe / (volume.counts[0] * volume.counts[1]);
                const Vec3 local =
                    Vec3(static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(z)) * spacing -
                    volume.halfSize;
                const Vec3 position = volume.position + volume.rotation * local;
                for (u32 face = 0; face < 6; ++face)
                {
                    view.view = glm::lookAt(position, position + kFaceForward[face], kFaceUp[face]);
                    view.position = position;
                    const usize layers = surfaces ? kCaptureLayers.size() : 1u;
                    for (usize layer = 0; layer < layers; ++layer)
                    {
                        renderer->setDebugView(kCaptureLayers[layer].second);
                        submit([&](nvrhi::ICommandList* commands) {
                            renderer->render(commands, target, world, view, desc.jobs);
                            const RenderViewTargets& targets = renderer->viewTargets();
                            baker.captureFace(commands, targets.hdr, targets.depth,
                                              kCaptureLayers[layer].first, face, nearPlane, maxDistance);
                            if (face == 5 && layer + 1 == layers)
                            {
                                baker.finishProbe(commands, probe);
                            }
                        });
                    }
                }
            }
            std::optional<std::vector<std::byte>> payload = baker.readPayload();
            if (!payload)
            {
                ILL_LOG_WARN("Render", "bakeIrradianceVolumes: cannot read back the volume of Entity {}",
                             volume.entity.index);
                restore();
                return unexpected(IrradianceVolumeBakeError::Readback);
            }
            ProbeData data;
            data.kind = ProbeKind::Irradiance;
            data.position = volume.position;
            data.rotation = volume.rotation;
            data.size = volume.halfSize * 2.0f;
            data.nearPlane = nearPlane;
            data.faceSize = kIrradianceDistanceTexels;
            data.mipCount = 1;
            data.probeCounts = volume.counts;
            data.surfaceTexels = surfaces ? kIrradianceSurfaceTexels : 0u;
            data.payload = std::move(*payload);
            baked.push_back(BakedIrradianceVolume{volume.entity, std::move(data)});
        }
        if (bounce + 1 < bounces)
        {
            for (const BakedIrradianceVolume& volume : baked)
            {
                world.set(volume.entity,
                          RenderIrradianceVolume{std::make_shared<const ProbeData>(volume.data), 0});
            }
        }
    }
    restore();
    return baked;
}

} // namespace illusion
