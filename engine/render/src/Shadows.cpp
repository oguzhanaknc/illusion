#include "ShadowCache.hpp"

#include <illusion/render/Shadows.hpp>

#include <algorithm>
#include <cmath>

namespace illusion
{

namespace
{

// Corners of the part of the view between two view distances, in view space: corner 4 z + 2 x + y, where each
// of z (far), x (right) and y (top) is 0 or 1. Each corner ray is reconstructed from the inverse projection
// and intersected with the split planes, which also handles orthographic and off-centre projections.
std::array<Vec3, 8> viewSliceCorners(const Mat4& inverseProjection, f32 nearDistance,
                                     f32 farDistance) noexcept
{
    std::array<Vec3, 8> corners{};
    usize index = 0;
    for (const f32 z : {nearDistance, farDistance})
    {
        for (const f32 x : {-1.0f, 1.0f})
        {
            for (const f32 y : {-1.0f, 1.0f})
            {
                const Vec4 a = inverseProjection * Vec4(x, y, 1.0f, 1.0f);
                const Vec4 b = inverseProjection * Vec4(x, y, 0.5f, 1.0f);
                const Vec3 origin = Vec3(a) / a.w;
                const Vec3 delta = Vec3(b) / b.w - origin;
                corners[index++] = origin + delta * ((-z - origin.z) / delta.z);
            }
        }
    }
    return corners;
}

// The convex hull of a view part and the light it is lit by. `worldLight` is the light's position (w = 1) or
// the direction towards it (w = 0); then the hull reaches infinitely far to the light. The planes are found
// in view space, where the small near face keeps its precision far from the world's origin.
ShadowCasterVolume casterVolume(const Mat4& view, const Mat4& projection, f32 nearDistance, f32 farDistance,
                                const Vec4& worldLight) noexcept
{
    const std::array<Vec3, 8> corners = viewSliceCorners(glm::inverse(projection), nearDistance, farDistance);
    const Vec4 light = view * worldLight;
    Vec3 centre(0.0f);
    for (const Vec3 corner : corners)
    {
        centre += corner / 8.0f;
    }
    ShadowCasterVolume volume;
    // The plane through three points with the centre on its inner side; false when they are nearly in line.
    const auto planeThrough = [&centre](Vec3 a, Vec3 ab, Vec3 ac, Vec4& plane) {
        const Vec3 normal = glm::cross(ab, ac);
        const f32 length = glm::length(normal);
        if (!(length > 1e-6f * glm::length(ab) * glm::length(ac)))
        {
            return false;
        }
        const Vec3 unit = normal / length;
        const f32 inside = glm::dot(unit, centre - a);
        plane = (inside >= 0.0f ? 1.0f : -1.0f) * Vec4(unit, -glm::dot(unit, a));
        return true;
    };
    // Corner index weights of the axes z, x and y. Face 2 * axis + side has that axis fixed to the side.
    constexpr std::array<usize, 3> kWeights{4, 2, 1};
    std::array<bool, 6> facesLight{};
    for (usize axis = 0; axis < 3; ++axis)
    {
        const usize u = kWeights[(axis + 1) % 3];
        const usize v = kWeights[(axis + 2) % 3];
        for (usize side = 0; side < 2; ++side)
        {
            const usize base = side * kWeights[axis];
            Vec4 plane(0.0f);
            if (!planeThrough(corners[base], corners[base + u] - corners[base],
                              corners[base + v] - corners[base], plane))
            {
                return {}; // a view without volume: keep every caster
            }
            // A face with the light on its inner side stays a face of the hull; the others are inside it.
            facesLight[2 * axis + side] = glm::dot(plane, light) >= 0.0f;
            if (facesLight[2 * axis + side])
            {
                volume.planes[volume.count++] = plane;
            }
        }
    }
    // The outline seen from the light: edges between a face of the hull and one inside it.
    for (usize axis = 0; axis < 3; ++axis)
    {
        const usize a = (axis + 1) % 3;
        const usize b = (axis + 2) % 3;
        for (usize edge = 0; edge < 4; ++edge)
        {
            const usize sideA = edge & 1;
            const usize sideB = edge >> 1;
            if (facesLight[2 * a + sideA] == facesLight[2 * b + sideB])
            {
                continue;
            }
            const Vec3 from = corners[sideA * kWeights[a] + sideB * kWeights[b]];
            const Vec3 to = corners[sideA * kWeights[a] + sideB * kWeights[b] + kWeights[axis]];
            Vec4 plane(0.0f);
            if (volume.count < volume.planes.size() &&
                planeThrough(from, to - from, Vec3(light) - from * light.w, plane))
            {
                volume.planes[volume.count++] = plane;
            }
        }
    }
    // dot(plane, view * p) == dot(transpose(view) * plane, p)
    const Mat4 planeToWorld = glm::transpose(view);
    for (u32 i = 0; i < volume.count; ++i)
    {
        volume.planes[i] = planeToWorld * volume.planes[i];
    }
    return volume;
}

} // namespace

Mat4 shadowLightRotation(Vec3 direction) noexcept
{
    const Vec3 forward = glm::normalize(direction);
    const Vec3 up = std::abs(forward.y) > 0.99f ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f);
    return glm::lookAt(Vec3(0.0f), forward, up);
}

ShadowCascades computeShadowCascades(const Mat4& view, const Mat4& projection, Vec3 lightDirection,
                                     const ShadowSettings& settings) noexcept
{
    ShadowCascades result;
    const Mat4 inverseProjection = glm::inverse(projection);
    const Vec4 nearPoint = inverseProjection * Vec4(0.0f, 0.0f, 1.0f, 1.0f);
    const Vec4 farPoint = inverseProjection * Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    const f32 nearPlane = std::max(-nearPoint.z / nearPoint.w, 0.0001f);
    const f32 cameraFar = std::abs(farPoint.w) > 1e-7f ? -farPoint.z / farPoint.w : settings.maxDistance;
    const f32 farPlane = std::max(std::min(settings.maxDistance, cameraFar), nearPlane + 0.001f);
    const u32 count = std::clamp(settings.cascadeCount, 1u, kMaxShadowCascades);
    const f32 resolution = static_cast<f32>(std::max(settings.resolution, 1u));
    const Mat4 cameraToWorld = glm::inverse(view);

    // Light-space rotation: looks along the light direction.
    const Mat4 lightRotation = shadowLightRotation(lightDirection);

    f32 sliceNear = nearPlane;
    for (u32 i = 0; i < count; ++i)
    {
        const f32 t = static_cast<f32>(i + 1) / static_cast<f32>(count);
        const f32 uniform = nearPlane + (farPlane - nearPlane) * t;
        const f32 logarithmic = nearPlane * std::pow(farPlane / nearPlane, t);
        const f32 sliceFar = i + 1 == count ? farPlane : glm::mix(uniform, logarithmic, settings.splitLambda);

        const std::array<Vec3, 8> corners = viewSliceCorners(inverseProjection, sliceNear, sliceFar);
        Vec3 centreView(0.0f);
        for (const Vec3 corner : corners)
        {
            centreView += corner / 8.0f;
        }
        f32 radius = 0.0f;
        for (const Vec3 corner : corners)
        {
            radius = std::max(radius, glm::length(corner - centreView));
        }
        // Leave a texel around the sphere for the centre snap, including very small test maps.
        radius = std::ceil(radius * 16.0f) / 16.0f;
        radius *= resolution > 2.0f ? resolution / (resolution - 2.0f) : 3.0f;
        const Vec3 centre = Vec3(cameraToWorld * Vec4(centreView, 1.0f));

        // Snap the centre to whole texels in light space.
        const f32 texel = 2.0f * radius / resolution;
        Vec3 lightCentre = Vec3(lightRotation * Vec4(centre, 1.0f));
        lightCentre.x = std::floor(lightCentre.x / texel) * texel;
        lightCentre.y = std::floor(lightCentre.y / texel) * texel;

        // Orthographic box in light view space (looking down -z): depth 0 at the light side.
        const f32 nearZ = lightCentre.z + radius + settings.casterDistance;
        const f32 farZ = lightCentre.z - radius;
        Mat4 ortho(0.0f);
        ortho[0][0] = 1.0f / radius;
        ortho[3][0] = -lightCentre.x / radius;
        ortho[1][1] = 1.0f / radius;
        ortho[3][1] = -lightCentre.y / radius;
        ortho[2][2] = -1.0f / (nearZ - farZ);
        ortho[3][2] = nearZ / (nearZ - farZ);
        ortho[3][3] = 1.0f;

        ShadowCascade& cascade = result.cascades[i];
        cascade.viewProjection = ortho * lightRotation;
        cascade.splitNear = sliceNear;
        cascade.splitFar = sliceFar;
        cascade.worldSize = 2.0f * radius;
        cascade.depthRange = nearZ - farZ;
        cascade.centre = lightCentre;
        sliceNear = sliceFar;
    }
    result.count = count;
    return result;
}

ShadowCasterVolume directionalCasterVolume(const Mat4& view, const Mat4& projection, f32 nearDistance,
                                           f32 farDistance, Vec3 lightDirection) noexcept
{
    return casterVolume(view, projection, nearDistance, farDistance,
                        Vec4(-glm::normalize(lightDirection), 0.0f));
}

ShadowCasterVolume pointCasterVolume(const Mat4& view, const Mat4& projection, Vec3 position,
                                     f32 range) noexcept
{
    const Mat4 inverseProjection = glm::inverse(projection);
    const Vec4 nearPoint = inverseProjection * Vec4(0.0f, 0.0f, 1.0f, 1.0f);
    const f32 nearPlane = std::max(-nearPoint.z / nearPoint.w, 0.0001f);
    // Nothing beyond the light's range along the view direction is lit; the volumetric fog is lit in front of
    // the near plane too.
    const f32 lightDistance = -(view * Vec4(position, 1.0f)).z;
    return casterVolume(view, projection, nearPlane * 0.1f, std::max(lightDistance + range, nearPlane * 2.0f),
                        Vec4(position, 1.0f));
}

Mat4 pointShadowFaceMatrix(Vec3 position, u32 face, f32 nearPlane) noexcept
{
    // Right, up and forward axes of each face, chosen so that the image matches the Vulkan cube map
    // layout (the bases are mirrored, which does not matter: casters are drawn with both faces).
    struct Basis
    {
        Vec3 right;
        Vec3 up;
        Vec3 forward;
    };
    static constexpr std::array<Basis, kPointShadowFaces> kBases = {{
        {{0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}},
        {{0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, -1.0f, 0.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
        {{-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}},
    }};
    const Basis& basis = kBases[std::min(face, kPointShadowFaces - 1)];
    const f32 scale = 1.0f / kPointShadowFaceScale;
    // Rows: x = right / scale, y = up / scale, z = near, w = forward (all relative to the light).
    Mat4 m(0.0f);
    for (int axis = 0; axis < 3; ++axis)
    {
        m[axis][0] = basis.right[axis] * scale;
        m[axis][1] = basis.up[axis] * scale;
        m[axis][3] = basis.forward[axis];
    }
    m[3][0] = -glm::dot(basis.right, position) * scale;
    m[3][1] = -glm::dot(basis.up, position) * scale;
    m[3][2] = nearPlane;
    m[3][3] = -glm::dot(basis.forward, position);
    return m;
}

u32 pointShadowFace(Vec3 direction) noexcept
{
    const Vec3 a = glm::abs(direction);
    if (a.x >= a.y && a.x >= a.z)
    {
        return direction.x >= 0.0f ? 0u : 1u;
    }
    if (a.y >= a.z)
    {
        return direction.y >= 0.0f ? 2u : 3u;
    }
    return direction.z >= 0.0f ? 4u : 5u;
}

} // namespace illusion
