#include <illusion/camera/CameraLens.hpp>
#include <illusion/camera/CameraPose.hpp>

#include <algorithm>
#include <cmath>

namespace illusion
{
namespace
{

// Floors that keep the dioptres and stops finite for degenerate lenses.
constexpr f32 kMinFocusDistance = 1e-4f;
constexpr f32 kMinFStop = 1e-3f;

} // namespace

CameraLens blendCameraLenses(const CameraLens& from, const CameraLens& to, f32 weight) noexcept
{
    if (!(weight > 0.0f))
    {
        return from;
    }
    if (weight >= 1.0f)
    {
        return to;
    }
    const f32 fromDioptres = 1.0f / std::max(from.focusDistance, kMinFocusDistance);
    const f32 toDioptres = 1.0f / std::max(to.focusDistance, kMinFocusDistance);
    const f32 fromStops = std::log2(std::max(from.fStop, kMinFStop));
    const f32 toStops = std::log2(std::max(to.fStop, kMinFStop));
    CameraLens lens;
    lens.focusDistance = 1.0f / std::max(glm::mix(fromDioptres, toDioptres, weight), 1e-12f);
    lens.fStop = std::exp2(glm::mix(fromStops, toStops, weight));
    lens.shutterAngle = glm::mix(from.shutterAngle, to.shutterAngle, weight);
    return lens;
}

f32 focusDistanceTo(const CameraPose& pose, Vec3 point) noexcept
{
    const f32 distance = glm::dot(point - pose.position, pose.rotation * Vec3(0.0f, 0.0f, -1.0f));
    return distance > pose.nearPlane && std::isfinite(distance) ? distance : pose.nearPlane;
}

} // namespace illusion
