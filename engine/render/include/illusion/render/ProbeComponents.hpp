#pragma once

/// @file
/// Probes (docs/adr/0073-reflection-and-irradiance-probes.md): the saved ReflectionProbe Component, which
/// gives the surfaces inside its box reflections of their surroundings in place of the sky's, and the saved
/// IrradianceVolume, whose grid of baked probes gives them diffuse light in place of the sky's. This header
/// needs no GPU headers, so game modules use it through `USES render`.
///
/// @code
/// world.create(illusion::Transform{.position = {0.0f, 1.5f, 0.0f}},
///              illusion::ReflectionProbe{.size = {8.0f, 3.0f, 6.0f}, .blendDistance = 0.5f});
/// world.create(illusion::Transform{.position = {0.0f, 1.5f, 0.0f}},
///              illusion::IrradianceVolume{.size = {8.0f, 3.0f, 6.0f}, .probeCounts = {5, 3, 4}});
/// @endcode

#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Reflection.hpp>

#include <array>

namespace illusion
{

/// When a SceneRenderer captures a ReflectionProbe again.
enum class ReflectionProbeMode : u8
{
    /// Once, then only when the probe itself changes or SceneRenderer::refreshReflectionProbe() asks.
    Baked,
    /// Continuously, in turn with the other pending probes (SceneRendererDesc::reflectionProbes).
    Realtime,
};

/// Reflections of the surroundings captured at the Transform's position, for the surfaces inside a box
/// (reflected as "illusion.ReflectionProbe"). The box is centred on the Entity, turned by its rotation and
/// `size` times its scale.
struct ReflectionProbe
{
    Vec3 size{10.0f, 4.0f, 10.0f}; ///< Box size in metres along local x, y and z.
    /// Metres inside the box over which its weight falls from one at this distance from the nearest face to
    /// zero at the face.
    f32 blendDistance = 1.0f;
    /// Correct the reflection's parallax against the box (exact for a box-shaped room); false treats the
    /// surroundings as infinitely distant.
    bool boxProjection = true;
    f32 intensity = 1.0f; ///< Multiplier for the captured radiance.
    i32 priority = 0;     ///< Probes with a higher priority are blended over lower ones where boxes overlap.
    ReflectionProbeMode mode = ReflectionProbeMode::Baked; ///< When it is captured again.
    f32 nearPlane = 0.05f;   ///< Metres from the centre before which the capture sees nothing.
    u32 captureLayers = ~0u; ///< RenderMesh layer bits its capture draws.
    /// Baked data (a `.probes` file): once loaded it is uploaded in place of a capture, and the probe is
    /// captured only in Realtime mode or when refreshed. Empty: the renderer captures the probe.
    AssetRef data;
};

/// A grid of baked irradiance probes that lights the surfaces inside a box with the light around them, with
/// visibility so that light does not leak through walls (reflected as "illusion.IrradianceVolume"). The box
/// is centred on the Entity, turned by its rotation and `size` times its scale; probes sit at the corners of
/// its grid cells. Only baked `data` lights anything (bakeIrradianceVolumes()).
struct IrradianceVolume
{
    Vec3 size{10.0f, 4.0f, 10.0f}; ///< Box size in metres along local x, y and z.
    /// Probes along local x, y and z, each 2 to 32, at most 8192 in all.
    std::array<u32, 3> probeCounts{4, 2, 4};
    /// Metres inside the box over which its weight falls from one at this distance from the nearest face to
    /// zero at the face.
    f32 blendDistance = 1.0f;
    f32 intensity = 1.0f; ///< Multiplier for the baked irradiance.
    i32 priority = 0;     ///< Volumes with a higher priority are blended over lower ones where boxes overlap.
    f32 normalBias = 0.2f; ///< Metres the lookup point moves along the surface normal before sampling.
    f32 viewBias = 0.1f;   ///< Metres the lookup point moves towards the camera before sampling.
    /// Baked data (a `.probes` file of kind Irradiance); empty: the volume lights nothing.
    AssetRef data;
    /// Light the surfaces the probes saw in the bake again while the scene runs, so that the indirect light
    /// follows the sun, the lamps and the sky (docs/adr/0077-live-irradiance-volumes.md). Set it before the
    /// bake: the data then also holds those surfaces. False shows the light of the bake.
    bool live = false;
    /// What the probes see of a second state of the place (a `.probes` file baked with the scene in that
    /// state and `live` on). Live volumes show it inside the scene's AlternateLightRegion; empty: they have
    /// one state.
    AssetRef alternateData;
};

/// A sphere around its Entity in which the live IrradianceVolumes light the second state of the place
/// (IrradianceVolume::alternateData): a ruin that stands again, a room that burns. The renderer uses the
/// first active one with a radius above 0. It changes light only; showing the second state's meshes is up to
/// the scene.
struct AlternateLightRegion
{
    f32 radius = 5.0f; ///< Metres; 0: nothing shows the second state.
};

} // namespace illusion

/// Stable scene-file names of reflection probe modes.
template <>
struct illusion::EnumReflection<illusion::ReflectionProbeMode>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Baked", 0}, illusion::EnumValue{"Realtime", 1}};
};
