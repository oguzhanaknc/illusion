#pragma once

/// @file
/// Post-processing settings of the SceneRenderer: screen-space ambient occlusion (GTAO), bloom,
/// temporal anti-aliasing, screen-space reflections, contact shadows and the cinematic effects with their
/// quality, plus the sub-pixel jitter sequence used by TAA.

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/render/CinematicEffects.hpp>

namespace illusion
{

/// Ground-truth ambient occlusion (GTAO) from the depth buffer, applied to indirect light.
struct AmbientOcclusionSettings
{
    bool enabled = true;  ///< Compute and apply screen-space ambient occlusion.
    f32 radius = 0.6f;    ///< World-space radius of the occlusion search.
    f32 intensity = 1.0f; ///< Exponent applied to the visibility; above 1 darkens.
};

/// Bloom: light from bright pixels spreading over the image, as in a real lens.
struct BloomSettings
{
    bool enabled = true;   ///< Add bloom.
    f32 intensity = 0.04f; ///< Fraction of the image replaced by its blurred copy (energy-preserving).
    u32 maxLevels = 6;     ///< Number of downsampled levels (wider bloom with more levels).
};

/// Temporal anti-aliasing: the camera jitters by a sub-pixel amount every frame and frames are
/// accumulated with reprojection.
struct TemporalAntiAliasingSettings
{
    bool enabled = false;          ///< Jitter and accumulate frames.
    f32 currentFrameWeight = 0.1f; ///< Weight of the newest frame (lower is smoother but slower to react).
};

/// Screen-space reflections (docs/adr/0072-clustered-lights-reflections-and-sky-lighting.md): glossy
/// surfaces trace their reflection through the depth buffer and reflect what the camera saw in the previous
/// frame there (lamps, buildings, characters); where the ray leaves the screen or finds nothing they keep the
/// environment's reflection. Rays are jittered over the surface's roughness every frame, so temporal
/// anti-aliasing smooths them.
struct ScreenSpaceReflectionSettings
{
    bool enabled = true; ///< Trace screen-space reflections.
    /// Surfaces at least this rough reflect only the environment; below it they fade in.
    f32 maxRoughness = 0.45f;
    f32 maxDistance = 60.0f; ///< Metres a reflected ray travels.
    u32 steps = 24;          ///< Steps of a ray through the depth buffer, 4 to 128 (each refined by 4 more).
    f32 thickness = 0.5f;    ///< Metres behind a surface of the depth buffer within which a ray hits it.
};

/// Contact shadows (docs/adr/0073-reflection-and-irradiance-probes.md): lights with `contactShadows` march a
/// short ray from each shaded point towards the light through the depth buffer, which adds the small shadows
/// that shadow maps are too coarse for (a cup on a table, the gap under a door) and shadows lights without a
/// shadow map.
struct ContactShadowSettings
{
    bool enabled = true;  ///< March contact shadows for the lights that ask for them.
    f32 length = 0.3f;    ///< Metres a ray travels towards the light.
    u32 steps = 12;       ///< Steps of a ray through the depth buffer, 8 to 32.
    f32 thickness = 0.1f; ///< Metres behind a surface of the depth buffer within which a ray is blocked.
    /// Metres from the camera beyond which point and spot lights skip the march, and surfaces skip it for the
    /// sun or moon, whose contact shadows fade out over the last fifth. Infinity is no limit; an orthographic
    /// view has none for the sun or moon.
    f32 maxDistance = 30.0f;
};

/// All post-processing settings.
struct PostProcessSettings
{
    AmbientOcclusionSettings ambientOcclusion;         ///< Screen-space ambient occlusion.
    BloomSettings bloom;                               ///< Bloom.
    TemporalAntiAliasingSettings temporalAntiAliasing; ///< Temporal anti-aliasing.
    ScreenSpaceReflectionSettings reflections;         ///< Screen-space reflections.
    ContactShadowSettings contactShadows;              ///< Contact shadows.
    /// Draw the scene's DepthOfField; false leaves every surface sharp (RenderSettings::depthOfField).
    bool depthOfField = true;
    /// Draw the scene's MotionBlur; false leaves moving surfaces sharp (RenderSettings::motionBlur).
    bool motionBlur = true;
    PostQualitySettings quality; ///< Sample counts of the cinematic effects (postQualityOf()).
};

/// Sub-pixel camera offset for frame @p frameIndex, in pixels within [-0.5, 0.5): the Halton (2, 3)
/// sequence, repeating every 8 frames.
[[nodiscard]] Vec2 temporalJitter(u32 frameIndex) noexcept;

/// @p projection with its image shifted by @p pixelOffset pixels on a target of @p size pixels (x right,
/// y down, as on screen).
[[nodiscard]] Mat4 jitterProjection(const Mat4& projection, Vec2 pixelOffset, Vec2 size) noexcept;

} // namespace illusion
