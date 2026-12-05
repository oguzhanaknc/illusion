#include <illusion/core/Log.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/ProbeBake.hpp>
#include <illusion/render/RenderDevice.hpp>

#include <algorithm>
#include <cmath>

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

} // namespace illusion
