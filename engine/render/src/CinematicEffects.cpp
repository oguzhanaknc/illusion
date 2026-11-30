#include <illusion/render/CinematicEffects.hpp>
#include <illusion/render/SceneComponents.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace illusion
{
namespace
{

constexpr f32 kMinFStop = 0.7f;
constexpr f32 kMaxFStop = 64.0f;
constexpr f32 kMinSensorHeight = 1.0e-4f;
// The focus never comes closer than this multiple of the focal length, where the image would form at
// infinity.
constexpr f32 kMinFocusOverFocalLength = 1.01f;

f32 finiteOr(f32 value, f32 fallback) noexcept
{
    return std::isfinite(value) ? value : fallback;
}

// The circle of confusion is coc(d) = scale * (1/S - 1/d) / (1 - f/S): this gives `scale`, in fractions of
// the image height per dioptre.
f32 cocScale(const ThinLens& lens) noexcept
{
    return lens.focalLength * lens.focalLength / (2.0f * lens.sensorHeight * lens.fStop);
}

} // namespace

PostQualitySettings postQualityOf(RenderQuality quality) noexcept
{
    switch (quality)
    {
    case RenderQuality::Low:
        return PostQualitySettings{
            .depthOfFieldRings = 2, .depthOfFieldMedian = false, .motionBlurSamples = 6, .lensFlares = false};
    case RenderQuality::Medium:
        return PostQualitySettings{
            .depthOfFieldRings = 3, .depthOfFieldMedian = true, .motionBlurSamples = 8, .lensFlares = true};
    case RenderQuality::High:
        break;
    case RenderQuality::Ultra:
        return PostQualitySettings{
            .depthOfFieldRings = 5, .depthOfFieldMedian = true, .motionBlurSamples = 16, .lensFlares = true};
    }
    return PostQualitySettings{
        .depthOfFieldRings = 4, .depthOfFieldMedian = true, .motionBlurSamples = 12, .lensFlares = true};
}

f32 focalLengthOf(f32 fovY, f32 sensorHeight) noexcept
{
    const f32 fov = std::clamp(finiteOr(fovY, 1.0471976f), 0.001f, 3.14f);
    return std::max(finiteOr(sensorHeight, 0.024f), kMinSensorHeight) / (2.0f * std::tan(fov * 0.5f));
}

ThinLens thinLensOf(const Camera& camera) noexcept
{
    ThinLens lens;
    lens.sensorHeight = std::max(finiteOr(camera.sensorHeight, 0.024f), kMinSensorHeight);
    lens.focalLength = focalLengthOf(camera.fovY, lens.sensorHeight);
    lens.fStop = std::clamp(finiteOr(camera.fStop, 5.6f), kMinFStop, kMaxFStop);
    lens.focusDistance =
        std::max(finiteOr(camera.focusDistance, 10.0f), lens.focalLength * kMinFocusOverFocalLength);
    return lens;
}

f32 circleOfConfusion(const ThinLens& lens, f32 depth) noexcept
{
    const f32 focus = std::max(lens.focusDistance, lens.focalLength * kMinFocusOverFocalLength);
    const f32 focusDioptres = 1.0f / focus;
    // A depth at or behind the lens blurs as much as one a micrometre away.
    const f32 depthDioptres = 1.0f / std::max(finiteOr(depth, std::numeric_limits<f32>::infinity()), 1.0e-6f);
    return cocScale(lens) * (focusDioptres - depthDioptres) / (1.0f - lens.focalLength * focusDioptres);
}

FocusRange focusRange(const ThinLens& lens, f32 sharpRadius) noexcept
{
    const f32 focus = std::max(lens.focusDistance, lens.focalLength * kMinFocusOverFocalLength);
    const f32 focusDioptres = 1.0f / focus;
    // The dioptres either side of the focus within which |coc| <= sharpRadius.
    const f32 spread =
        std::max(sharpRadius, 0.0f) * (1.0f - lens.focalLength * focusDioptres) / cocScale(lens);
    FocusRange range;
    range.nearDistance = 1.0f / (focusDioptres + spread);
    range.farDistance =
        focusDioptres > spread ? 1.0f / (focusDioptres - spread) : std::numeric_limits<f32>::infinity();
    return range;
}

f32 shutterFraction(f32 shutterAngle) noexcept
{
    return std::clamp(finiteOr(shutterAngle, 0.0f) / (2.0f * std::numbers::pi_v<f32>), 0.0f, 1.0f);
}

u32 motionBlurTileSize(f32 maxBlur, u32 imageHeight) noexcept
{
    const f32 radius = std::max(finiteOr(maxBlur, 0.0f), 0.0f) * static_cast<f32>(imageHeight);
    const f32 tiles = std::ceil(std::min(radius, 128.0f) / 8.0f);
    return std::clamp(static_cast<u32>(tiles) * 8u, 8u, 128u);
}

} // namespace illusion
