#pragma once

/// @file
/// Baking probes (docs/adr/0073-reflection-and-irradiance-probes.md): every active ReflectionProbe of a World
/// captured by a SceneRenderer, twice by default so that the second pass sees the probes of the first (a
/// second bounce of light), and read back as ProbeData for `.probes` files; and every probe of every active
/// IrradianceVolume captured the same way and turned into SH and distance maps. The editor calls them; a
/// probe's file then holds what a capture at run time would show, without the capture.
///
/// @code
/// auto volumes = illusion::bakeIrradianceVolumes(device, resources, world);
/// auto baked = illusion::bakeReflectionProbes(device, resources, world);
/// for (const illusion::BakedReflectionProbe& probe : *baked)
/// {
///     const auto bytes = illusion::encodeProbeData(probe.data);
///     // write bytes to assets/probes/<scene>/<EntityGuid>.probes and set ReflectionProbe::data
/// }
/// @endcode

#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <span>
#include <string_view>
#include <vector>

namespace illusion
{

class AnimationWorld;
class DecalPool;
class JobSystem;
class RenderDevice;
class RenderResources;
class World;

/// Settings of bakeReflectionProbes().
struct ReflectionProbeBakeDesc
{
    /// The renderer whose captures are baked; its reflection probe settings keep only `resolution` (enabled,
    /// with a slot for every probe, 16 captures per frame and captures that see the probes).
    SceneRendererDesc renderer{};
    u32 bounces = 2; ///< Passes over every probe, 1 to 4; each pass sees the probes of the one before.
    /// Borrowed bitset of hidden entities (RenderView::hiddenEntities): the captures do not draw them.
    std::span<const u64> hiddenEntities{};
    const AnimationWorld* animation = nullptr; ///< Poses of skinned meshes (RenderView::animation), or null.
    const DecalPool* decals = nullptr;         ///< Decals spawned at run time (RenderView::decals), or null.
    JobSystem* jobs = nullptr;                 ///< Culling jobs of the captures, or null.
};

/// One baked probe.
struct BakedReflectionProbe
{
    Entity entity;  ///< The ReflectionProbe's Entity.
    ProbeData data; ///< Its cube map (RGBA16F) with its box and capture fields.
};

/// Why bakeReflectionProbes() failed.
enum class ReflectionProbeBakeError : u8
{
    Renderer,      ///< The SceneRenderer or its target could not be created.
    TooManyProbes, ///< More active probes than a renderer has slots (128).
    Readback,      ///< A captured probe could not be read back from the GPU.
};

/// Stable name of @p error, e.g. "TooManyProbes".
[[nodiscard]] std::string_view reflectionProbeBakeErrorName(ReflectionProbeBakeError error) noexcept;

/// Captures every active ReflectionProbe with a Transform of @p world (its baked data ignored) @p
/// desc.bounces times and reads each back, in Entity order. Probes with non-finite values are left out.
/// Records and submits its own command lists and waits for the GPU: call it on the render thread between
/// frames. An empty result for a World without probes.
[[nodiscard]] Expected<std::vector<BakedReflectionProbe>, ReflectionProbeBakeError>
bakeReflectionProbes(RenderDevice& device, RenderResources& resources, World& world,
                     const ReflectionProbeBakeDesc& desc = {});

/// Settings of bakeIrradianceVolumes().
struct IrradianceVolumeBakeDesc
{
    /// The renderer whose views capture the probes; the bake turns on its back-face mask and turns off what
    /// needs a history or a larger image (ambient occlusion, temporal anti-aliasing, bloom, screen-space
    /// reflections, depth of field, motion blur, occlusion culling).
    SceneRendererDesc renderer{};
    u32 bounces = 2; ///< Passes over every volume, 1 to 4; each pass sees the volumes of the one before.
    /// Borrowed bitset of hidden entities (RenderView::hiddenEntities): the captures do not draw them.
    std::span<const u64> hiddenEntities{};
    const AnimationWorld* animation = nullptr; ///< Poses of skinned meshes (RenderView::animation), or null.
    const DecalPool* decals = nullptr;         ///< Decals spawned at run time (RenderView::decals), or null.
    JobSystem* jobs = nullptr;                 ///< Culling jobs of the captures, or null.
};

/// One baked irradiance volume.
struct BakedIrradianceVolume
{
    Entity entity;  ///< The IrradianceVolume's Entity.
    ProbeData data; ///< Its probes (ProbeKind::Irradiance) with its box.
};

/// Why bakeIrradianceVolumes() failed.
enum class IrradianceVolumeBakeError : u8
{
    Renderer, ///< The SceneRenderer, its target or the bake passes could not be created.
    Readback, ///< A volume's probes could not be read back from the GPU.
};

/// Stable name of @p error, e.g. "Readback".
[[nodiscard]] std::string_view irradianceVolumeBakeErrorName(IrradianceVolumeBakeError error) noexcept;

/// Captures every probe of every active IrradianceVolume with a Transform and valid probe counts of
/// @p world (its baked data ignored) @p desc.bounces times, each probe from six 32-texel views, and returns
/// their SH (cosine-convolved), octahedral distance maps and live flags (a probe that sees back faces of
/// one-sided surfaces in most directions is inside geometry: dead), in Entity order. While it runs, the
/// RenderIrradianceVolume Components of the volumes hold the data of the pass before (none in the first);
/// the ones they had are restored after. Records and submits its own command lists and waits for the GPU:
/// call it on the render thread between frames. An empty result for a World without volumes.
[[nodiscard]] Expected<std::vector<BakedIrradianceVolume>, IrradianceVolumeBakeError>
bakeIrradianceVolumes(RenderDevice& device, RenderResources& resources, World& world,
                      const IrradianceVolumeBakeDesc& desc = {});

} // namespace illusion
