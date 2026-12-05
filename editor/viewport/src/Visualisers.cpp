#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationWorld.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/camera/CameraComponents.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/editor/viewport/Visualisers.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/Ragdoll.hpp>
#include <illusion/render/CinematicEffects.hpp>
#include <illusion/render/DebugDraw.hpp>
#include <illusion/render/LightAnimation.hpp>
#include <illusion/render/SceneComponents.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace illusion::editor::viewport
{
namespace
{

// Segments of the circles of spheres, capsules, cylinders and discs.
constexpr u32 kSegments = 16;
constexpr f32 kTwoPi = 6.28318531f;
// Arcs of joint limits use at most this many segments per turn.
constexpr u32 kArcSegments = 32;
// Sizes of the markers, in world units.
constexpr f32 kAnchorSize = 0.1f;
constexpr f32 kAxisLength = 0.5f;
constexpr f32 kLimitRadius = 0.4f;
constexpr f32 kTickSize = 0.08f;
constexpr f32 kSunDisc = 0.5f;
constexpr f32 kSunRay = 2.0f;
// Joint markers are this fraction of the average bone length.
constexpr f32 kJointMarker = 0.12f;
// The circle of confusion that still looks sharp: half a pixel of a 1080p image, as a fraction of its height.
constexpr f32 kSharpRadius = 0.5f / 1080.0f;
// The sharp range is drawn to this distance at most (it reaches infinity beyond the hyperfocal distance).
constexpr f32 kMaxFocusDraw = 200.0f;
// The sharp range is drawn in the focus plane's colour times this.
constexpr f32 kSharpRangeDim = 0.5f;

// cos and sin of kSegments + 1 points around the unit circle (the last repeats the first).
const std::array<Vec2, kSegments + 1>& unitCircle() noexcept
{
    static const std::array<Vec2, kSegments + 1> points = [] {
        std::array<Vec2, kSegments + 1> out{};
        for (u32 i = 0; i <= kSegments; ++i)
        {
            const f32 angle = kTwoPi * static_cast<f32>(i) / static_cast<f32>(kSegments);
            out[i] = Vec2(std::cos(angle), std::sin(angle));
        }
        return out;
    }();
    return points;
}

bool bitSet(std::span<const u64> bits, u32 index) noexcept
{
    const usize word = index / 64;
    return word < bits.size() && (bits[word] >> (index % 64) & 1u) != 0;
}

Vec3 transformPoint(const Mat4& matrix, Vec3 point) noexcept
{
    return Vec3(matrix * Vec4(point, 1.0f));
}

// A unit vector perpendicular to the unit vector @p axis.
Vec3 perpendicular(Vec3 axis) noexcept
{
    const Vec3 other = std::abs(axis.y) < 0.9f ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
    return glm::normalize(glm::cross(axis, other));
}

// Records lines into the DebugDraw until it is full.
struct Recorder
{
    DebugDraw& draw;
    f32 width = 1.5f;
    bool full = false;
    DebugDepth depth = DebugDepth::Tested;

    void line(Vec3 a, Vec3 b, Vec4 color) noexcept
    {
        if (full)
        {
            return;
        }
        const Vec3 d = b - a;
        // Skips degenerate and non-finite lines (the comparison is false for NaN).
        if (!(glm::dot(d, d) > 1e-12f) || !std::isfinite(a.x + a.y + a.z + b.x + b.y + b.z))
        {
            return;
        }
        if (!draw.line(a, b, color, width, depth))
        {
            full = true;
        }
    }

    // A circle of @p radius around @p center in the plane of @p u and @p v, all in the space of @p matrix.
    void circle(const Mat4& matrix, Vec3 center, Vec3 u, Vec3 v, f32 radius, Vec4 color) noexcept
    {
        points(matrix, center, u, v, radius, 0, kSegments, color);
    }

    // Half of a circle: the points from @p first to @p first + kSegments / 2 of unitCircle().
    void halfCircle(const Mat4& matrix, Vec3 center, Vec3 u, Vec3 v, f32 radius, u32 first,
                    Vec4 color) noexcept
    {
        points(matrix, center, u, v, radius, first, first + kSegments / 2, color);
    }

    // Lines between the points @p first to @p last of unitCircle() scaled by @p radius in the plane of @p u
    // and
    // @p v around @p center. The matrix is affine, so the centre and the axes are transformed once.
    void points(const Mat4& matrix, Vec3 center, Vec3 u, Vec3 v, f32 radius, u32 first, u32 last,
                Vec4 color) noexcept
    {
        const std::array<Vec2, kSegments + 1>& unit = unitCircle();
        const Mat3 linear(matrix);
        const Vec3 origin = transformPoint(matrix, center);
        const Vec3 worldU = linear * (u * radius);
        const Vec3 worldV = linear * (v * radius);
        Vec3 previous = origin + worldU * unit[first].x + worldV * unit[first].y;
        for (u32 i = first + 1; i <= last; ++i)
        {
            const Vec3 next = origin + worldU * unit[i].x + worldV * unit[i].y;
            line(previous, next, color);
            previous = next;
        }
    }

    // An arc in world space from angle @p from to @p to (radians) around @p center.
    void arc(Vec3 center, Vec3 u, Vec3 v, f32 radius, f32 from, f32 to, Vec4 color) noexcept
    {
        const f32 span = std::min(std::abs(to - from), kTwoPi);
        const u32 segments = std::max(1u, static_cast<u32>(std::ceil(span / kTwoPi * kArcSegments)));
        const f32 step = (to - from) / static_cast<f32>(segments);
        Vec3 previous = center + (u * std::cos(from) + v * std::sin(from)) * radius;
        for (u32 i = 1; i <= segments; ++i)
        {
            const f32 angle = from + step * static_cast<f32>(i);
            const Vec3 next = center + (u * std::cos(angle) + v * std::sin(angle)) * radius;
            line(previous, next, color);
            previous = next;
        }
    }

    void sphere(const Mat4& matrix, f32 radius, Vec4 color) noexcept
    {
        const Vec3 x(1.0f, 0.0f, 0.0f);
        const Vec3 y(0.0f, 1.0f, 0.0f);
        const Vec3 z(0.0f, 0.0f, 1.0f);
        circle(matrix, Vec3(0.0f), x, y, radius, color);
        circle(matrix, Vec3(0.0f), y, z, radius, color);
        circle(matrix, Vec3(0.0f), z, x, radius, color);
    }

    void box(const Mat4& matrix, Vec3 half, Vec4 color) noexcept
    {
        std::array<Vec3, 8> corners{};
        for (u32 i = 0; i < 8; ++i)
        {
            const Vec3 corner((i & 1u) != 0 ? half.x : -half.x, (i & 2u) != 0 ? half.y : -half.y,
                              (i & 4u) != 0 ? half.z : -half.z);
            corners[i] = transformPoint(matrix, corner);
        }
        for (u32 i = 0; i < 8; ++i)
        {
            for (const u32 bit : {1u, 2u, 4u})
            {
                if ((i & bit) == 0)
                {
                    line(corners[i], corners[i | bit], color);
                }
            }
        }
    }

    // A capsule along the local y axis: the straight part is 2 * @p halfHeight long.
    void capsule(const Mat4& matrix, f32 radius, f32 halfHeight, Vec4 color) noexcept
    {
        const Vec3 x(1.0f, 0.0f, 0.0f);
        const Vec3 y(0.0f, 1.0f, 0.0f);
        const Vec3 z(0.0f, 0.0f, 1.0f);
        const Vec3 top(0.0f, halfHeight, 0.0f);
        circle(matrix, top, x, z, radius, color);
        circle(matrix, -top, x, z, radius, color);
        for (const Vec3 side : {x, -x, z, -z})
        {
            line(transformPoint(matrix, top + side * radius), transformPoint(matrix, -top + side * radius),
                 color);
        }
        // The caps: upper halves above the top circle, lower halves below the bottom one.
        halfCircle(matrix, top, x, y, radius, 0, color);
        halfCircle(matrix, top, z, y, radius, 0, color);
        halfCircle(matrix, -top, x, y, radius, kSegments / 2, color);
        halfCircle(matrix, -top, z, y, radius, kSegments / 2, color);
    }

    void cylinder(const Mat4& matrix, f32 radius, f32 halfHeight, Vec4 color) noexcept
    {
        const Vec3 x(1.0f, 0.0f, 0.0f);
        const Vec3 z(0.0f, 0.0f, 1.0f);
        const Vec3 top(0.0f, halfHeight, 0.0f);
        circle(matrix, top, x, z, radius, color);
        circle(matrix, -top, x, z, radius, color);
        for (const Vec3 side : {x, -x, z, -z})
        {
            line(transformPoint(matrix, top + side * radius), transformPoint(matrix, -top + side * radius),
                 color);
        }
    }

    void cross(Vec3 center, f32 size, Vec4 color) noexcept
    {
        line(center - Vec3(size, 0.0f, 0.0f), center + Vec3(size, 0.0f, 0.0f), color);
        line(center - Vec3(0.0f, size, 0.0f), center + Vec3(0.0f, size, 0.0f), color);
        line(center - Vec3(0.0f, 0.0f, size), center + Vec3(0.0f, 0.0f, size), color);
    }

    // A tick across the line along @p direction at @p point.
    void tick(Vec3 point, Vec3 direction, Vec4 color) noexcept
    {
        const Vec3 side = perpendicular(direction) * kTickSize;
        line(point - side, point + side, color);
    }

    // A cone from @p apex along the unit @p forward with half angle @p half, @p length long.
    void cone(Vec3 apex, Vec3 forward, Vec3 u, Vec3 v, f32 half, f32 length, Vec4 color) noexcept
    {
        const Vec3 center = apex + forward * (length * std::cos(half));
        const f32 radius = length * std::sin(half);
        circle(Mat4(1.0f), center, u, v, radius, color);
        for (const Vec3 side : {u, -u, v, -v})
        {
            line(apex, center + side * radius, color);
        }
    }
};

Mat4 rigidMatrix(const Transform& transform) noexcept
{
    Mat4 matrix = glm::mat4_cast(transform.rotation);
    matrix[3] = Vec4(transform.position, 1.0f);
    return matrix;
}

void recordCamera(Recorder& out, const Transform& transform, const Camera& camera,
                  const VisualiserOptions& options, Vec4 color) noexcept
{
    const Mat4 matrix = rigidMatrix(transform);
    const f32 aspect = options.cameraAspect > 0.0f ? options.cameraAspect : 16.0f / 9.0f;
    const f32 nearPlane = std::max(camera.nearPlane, 1e-4f);
    const bool orthographic = camera.projection == CameraProjection::Orthographic;
    const f32 farPlane = orthographic
                             ? std::max(std::min(camera.farPlane, options.frustumLength), nearPlane * 1.5f)
                             : std::max(options.frustumLength, nearPlane * 1.5f);
    const auto rectangle = [&](f32 depth, std::array<Vec3, 4>& corners) {
        const f32 halfHeight =
            orthographic ? camera.orthoHeight * 0.5f : depth * std::tan(camera.fovY * 0.5f);
        const f32 halfWidth = halfHeight * aspect;
        corners = {transformPoint(matrix, Vec3(-halfWidth, -halfHeight, -depth)),
                   transformPoint(matrix, Vec3(halfWidth, -halfHeight, -depth)),
                   transformPoint(matrix, Vec3(halfWidth, halfHeight, -depth)),
                   transformPoint(matrix, Vec3(-halfWidth, halfHeight, -depth))};
        for (u32 i = 0; i < 4; ++i)
        {
            out.line(corners[i], corners[(i + 1) % 4], color);
        }
        return halfHeight;
    };
    std::array<Vec3, 4> nearCorners{};
    std::array<Vec3, 4> farCorners{};
    (void)rectangle(nearPlane, nearCorners);
    const f32 farHalfHeight = rectangle(farPlane, farCorners);
    for (u32 i = 0; i < 4; ++i)
    {
        out.line(nearCorners[i], farCorners[i], color);
    }
    // A triangle above the far rectangle shows which way is up.
    const Vec3 left = farCorners[3];
    const Vec3 right = farCorners[2];
    const Vec3 apex = transformPoint(matrix, Vec3(0.0f, farHalfHeight * 1.4f, -farPlane));
    out.line(left + (right - left) * 0.3f, apex, color);
    out.line(apex, left + (right - left) * 0.7f, color);
    if (!orthographic)
    {
        const Vec3 eye = transform.position;
        for (const Vec3& corner : nearCorners)
        {
            out.line(eye, corner, color);
        }
    }
}

// The focus plane of a perspective @p camera's lens as a rectangle of the frustum's cross section, and the
// nearest and farthest sharp distances as dimmer ones joined by four lines (ADR 0067).
void recordFocus(Recorder& out, const Transform& transform, const Camera& camera,
                 const VisualiserOptions& options) noexcept
{
    if (camera.projection == CameraProjection::Orthographic)
    {
        return;
    }
    const Mat4 matrix = rigidMatrix(transform);
    const f32 aspect = options.cameraAspect > 0.0f ? options.cameraAspect : 16.0f / 9.0f;
    const f32 tanHalf = std::tan(camera.fovY * 0.5f);
    const ThinLens lens = thinLensOf(camera);
    const FocusRange range = focusRange(lens, kSharpRadius);
    const Vec4 plane = options.colors.focusPlane;
    const Vec4 sharp(Vec3(plane) * kSharpRangeDim, plane.w);
    const auto rectangle = [&](f32 depth, Vec4 color) {
        const f32 halfHeight = depth * tanHalf;
        const f32 halfWidth = halfHeight * aspect;
        const std::array<Vec3, 4> corners = {transformPoint(matrix, Vec3(-halfWidth, -halfHeight, -depth)),
                                             transformPoint(matrix, Vec3(halfWidth, -halfHeight, -depth)),
                                             transformPoint(matrix, Vec3(halfWidth, halfHeight, -depth)),
                                             transformPoint(matrix, Vec3(-halfWidth, halfHeight, -depth))};
        for (u32 i = 0; i < 4; ++i)
        {
            out.line(corners[i], corners[(i + 1) % 4], color);
        }
        return corners;
    };
    const f32 nearSharp = std::max(range.nearDistance, std::max(camera.nearPlane, 1e-4f));
    const f32 farSharp = std::min(range.farDistance, kMaxFocusDraw);
    if (nearSharp < lens.focusDistance)
    {
        const std::array<Vec3, 4> nearCorners = rectangle(nearSharp, sharp);
        if (farSharp > lens.focusDistance)
        {
            const std::array<Vec3, 4> farCorners = rectangle(farSharp, sharp);
            for (u32 i = 0; i < 4; ++i)
            {
                out.line(nearCorners[i], farCorners[i], sharp);
            }
        }
    }
    else if (farSharp > lens.focusDistance)
    {
        (void)rectangle(farSharp, sharp);
    }
    (void)rectangle(lens.focusDistance, plane);
}

void recordDirectionalLight(Recorder& out, const Transform& transform, Vec4 color) noexcept
{
    const Mat4 matrix = rigidMatrix(transform);
    const Vec3 x(1.0f, 0.0f, 0.0f);
    const Vec3 y(0.0f, 1.0f, 0.0f);
    out.circle(matrix, Vec3(0.0f), x, y, kSunDisc, color);
    const std::array<Vec2, kSegments + 1>& points = unitCircle();
    for (u32 i = 0; i < kSegments; i += kSegments / 4)
    {
        const Vec3 start(points[i].x * kSunDisc, points[i].y * kSunDisc, 0.0f);
        out.line(transformPoint(matrix, start), transformPoint(matrix, start + Vec3(0.0f, 0.0f, -kSunRay)),
                 color);
    }
    // The centre ray ends in an arrowhead.
    const Vec3 tip(0.0f, 0.0f, -kSunRay * 1.25f);
    out.line(transform.position, transformPoint(matrix, tip), color);
    out.line(transformPoint(matrix, tip), transformPoint(matrix, tip + Vec3(0.15f, 0.0f, 0.25f)), color);
    out.line(transformPoint(matrix, tip), transformPoint(matrix, tip + Vec3(-0.15f, 0.0f, 0.25f)), color);
}

void recordCollider(Recorder& out, const Transform& transform, const Collider& collider, Vec4 color) noexcept
{
    const Mat4 matrix =
        transform.matrix() * glm::translate(Mat4(1.0f), collider.offset) * glm::mat4_cast(collider.rotation);
    switch (collider.shape)
    {
    case ColliderShape::Box:
        out.box(matrix, collider.halfExtents, color);
        break;
    case ColliderShape::Sphere:
        out.sphere(matrix, collider.radius, color);
        break;
    case ColliderShape::Capsule:
        out.capsule(matrix, collider.radius, collider.halfHeight, color);
        break;
    case ColliderShape::Cylinder:
        out.cylinder(matrix, collider.radius, collider.halfHeight, color);
        break;
    case ColliderShape::ConvexHull:
    case ColliderShape::Mesh:
    case ColliderShape::HeightField:
        // The geometry lives in the PhysicsWorld: mark the shape's origin.
        out.cross(transformPoint(matrix, Vec3(0.0f)), kAnchorSize * 2.0f, color);
        break;
    }
}

void recordJoint(Recorder& out, World& world, const Transform& transform, const Joint& joint,
                 const VisualiserColors& colors) noexcept
{
    const Vec3 anchor = transformPoint(transform.matrix(), joint.anchor);
    out.cross(anchor, kAnchorSize, colors.joint);
    const Transform* other =
        world.isAlive(joint.connected) ? world.tryGet<Transform>(joint.connected) : nullptr;
    Vec3 end = other != nullptr ? other->position : anchor;
    if (joint.type == JointType::Distance)
    {
        end =
            other != nullptr ? transformPoint(other->matrix(), joint.connectedAnchor) : joint.connectedAnchor;
        out.cross(end, kAnchorSize, colors.joint);
    }
    out.line(anchor, end, colors.joint);
    const f32 axisLength = glm::length(joint.axis);
    const Vec3 axis = axisLength > 1e-6f ? glm::normalize(transform.rotation * (joint.axis / axisLength))
                                         : Vec3(1.0f, 0.0f, 0.0f);
    switch (joint.type)
    {
    case JointType::Hinge:
    {
        out.line(anchor - axis * kAxisLength, anchor + axis * kAxisLength, colors.joint);
        if (joint.limited)
        {
            const Vec3 u = perpendicular(axis);
            const Vec3 v = glm::cross(axis, u);
            out.arc(anchor, u, v, kLimitRadius, joint.minLimit, joint.maxLimit, colors.jointLimit);
            out.line(anchor,
                     anchor + (u * std::cos(joint.minLimit) + v * std::sin(joint.minLimit)) * kLimitRadius,
                     colors.jointLimit);
            out.line(anchor,
                     anchor + (u * std::cos(joint.maxLimit) + v * std::sin(joint.maxLimit)) * kLimitRadius,
                     colors.jointLimit);
        }
        break;
    }
    case JointType::Slider:
        out.line(anchor - axis * kAxisLength, anchor + axis * kAxisLength, colors.joint);
        if (joint.limited)
        {
            out.line(anchor + axis * joint.minLimit, anchor + axis * joint.maxLimit, colors.jointLimit);
            out.tick(anchor + axis * joint.minLimit, axis, colors.jointLimit);
            out.tick(anchor + axis * joint.maxLimit, axis, colors.jointLimit);
        }
        break;
    case JointType::Distance:
    {
        const Vec3 between = end - anchor;
        const f32 length = glm::length(between);
        if (length > 1e-6f)
        {
            const Vec3 direction = between / length;
            for (const f32 limit : {joint.minLimit, joint.maxLimit})
            {
                if (limit > 0.0f)
                {
                    out.tick(anchor + direction * limit, direction, colors.jointLimit);
                }
            }
        }
        break;
    }
    case JointType::Fixed:
    case JointType::Point:
        break;
    }
}

void recordAudio(Recorder& out, const Transform& transform, const AudioSource& source,
                 const VisualiserColors& colors) noexcept
{
    const Mat4 at = glm::translate(Mat4(1.0f), transform.position);
    out.sphere(at, source.minDistance, colors.audioNear);
    out.sphere(at, source.maxDistance, colors.audioFar);
    if (source.coneInnerAngle >= kAudioFullCone && source.coneOuterAngle >= kAudioFullCone)
    {
        return;
    }
    const Vec3 forward = glm::normalize(transform.rotation * Vec3(0.0f, 0.0f, -1.0f));
    const Vec3 u = glm::normalize(transform.rotation * Vec3(1.0f, 0.0f, 0.0f));
    const Vec3 v = glm::normalize(transform.rotation * Vec3(0.0f, 1.0f, 0.0f));
    const f32 length = std::max(source.minDistance, 0.5f);
    if (source.coneInnerAngle < kAudioFullCone)
    {
        out.cone(transform.position, forward, u, v, source.coneInnerAngle * 0.5f, length, colors.audioNear);
    }
    if (source.coneOuterAngle < kAudioFullCone)
    {
        out.cone(transform.position, forward, u, v, source.coneOuterAngle * 0.5f, length, colors.audioFar);
    }
}

// Index of the joint @p name in @p skeleton, or -1.
i32 findJoint(const Skeleton& skeleton, std::string_view name) noexcept
{
    if (name.empty())
    {
        return -1;
    }
    for (usize i = 0; i < skeleton.joints.size(); ++i)
    {
        if (skeleton.joints[i].name == name)
        {
            return static_cast<i32>(i);
        }
    }
    return -1;
}

// An octahedron of @p size around @p center (targets and poles).
void diamond(Recorder& out, Vec3 center, f32 size, Vec4 color) noexcept
{
    const std::array<Vec3, 6> tips = {center + Vec3(size, 0.0f, 0.0f), center - Vec3(size, 0.0f, 0.0f),
                                      center + Vec3(0.0f, size, 0.0f), center - Vec3(0.0f, size, 0.0f),
                                      center + Vec3(0.0f, 0.0f, size), center - Vec3(0.0f, 0.0f, size)};
    for (u32 a = 0; a < 2; ++a)
    {
        for (u32 b = 2; b < 6; ++b)
        {
            out.line(tips[a], tips[b], color);
        }
    }
    for (u32 a = 2; a < 4; ++a)
    {
        for (u32 b = 4; b < 6; ++b)
        {
            out.line(tips[a], tips[b], color);
        }
    }
}

// The world-space pose of one Animator: its skeleton, model-space joints and the Entity's matrix.
struct PosedSkeleton
{
    const Skeleton* skeleton = nullptr;
    std::span<const Mat4> joints;
    Mat4 world{1.0f};
    u32 slot = 0;
    f32 marker = 0.02f; // size of joint markers, from the bone lengths

    [[nodiscard]] Vec3 position(usize joint) const noexcept { return Vec3(world * joints[joint][3]); }
};

std::optional<PosedSkeleton> posed(const World& world, const AnimationWorld& animation,
                                   Entity entity) noexcept
{
    const Transform* transform = world.tryGet<Transform>(entity);
    const std::optional<u32> slot = animation.findSlot(entity);
    const Skeleton* skeleton = slot ? animation.skeleton(*slot) : nullptr;
    if (transform == nullptr || skeleton == nullptr)
    {
        return std::nullopt;
    }
    const std::span<const Mat4> joints = animation.jointMatrices(*slot);
    if (joints.size() != skeleton->joints.size() || joints.empty())
    {
        return std::nullopt;
    }
    PosedSkeleton out{skeleton, joints, transform->matrix(), *slot};
    f32 total = 0.0f;
    u32 bones = 0;
    for (usize i = 0; i < joints.size(); ++i)
    {
        const i32 parent = skeleton->joints[i].parent;
        if (parent >= 0)
        {
            total += glm::length(out.position(i) - out.position(static_cast<usize>(parent)));
            ++bones;
        }
    }
    if (bones > 0 && std::isfinite(total))
    {
        out.marker = std::clamp(total / static_cast<f32>(bones) * kJointMarker, 0.005f, 0.1f);
    }
    return out;
}

void recordBones(Recorder& out, const PosedSkeleton& pose, const VisualiserColors& colors) noexcept
{
    // A skeleton without a rig map has nothing to tell apart: it is drawn at full strength.
    const RigMap& rig = pose.skeleton->rig;
    const bool mapped = !rig.empty() && rig.bones.size() == pose.joints.size();
    const Vec4 dimmedBone(Vec3(colors.bone), colors.bone.a * colors.unmappedAlpha);
    const Vec4 dimmedJoint(Vec3(colors.skeletonJoint), colors.skeletonJoint.a * colors.unmappedAlpha);
    for (usize i = 0; i < pose.joints.size(); ++i)
    {
        const bool dimmed = mapped && rig.bones[i].empty();
        const Vec3 at = pose.position(i);
        const i32 parent = pose.skeleton->joints[i].parent;
        if (parent >= 0)
        {
            out.line(pose.position(static_cast<usize>(parent)), at, dimmed ? dimmedBone : colors.bone);
        }
        out.cross(at, pose.marker, dimmed ? dimmedJoint : colors.skeletonJoint);
    }
}

// The chain below SpringBone::root and its collider spheres.
void recordSpring(Recorder& out, const PosedSkeleton& pose, const SpringBone& spring,
                  const VisualiserColors& colors) noexcept
{
    const i32 root = findJoint(*pose.skeleton, spring.root);
    if (root < 0)
    {
        return;
    }
    const usize count = std::min<usize>(pose.joints.size(), kMaxJoints);
    std::array<u64, kMaxJoints / 64> chain{};
    const auto mark = [&](usize joint) {
        chain[joint / 64] |= u64{1} << (joint % 64);
    };
    const auto inChain = [&](usize joint) {
        return (chain[joint / 64] >> (joint % 64) & 1u) != 0;
    };
    mark(static_cast<usize>(root));
    for (usize i = static_cast<usize>(root) + 1; i < count; ++i)
    {
        const i32 parent = pose.skeleton->joints[i].parent;
        if (parent >= 0 && inChain(static_cast<usize>(parent)))
        {
            mark(i);
            const Vec3 at = pose.position(i);
            out.line(pose.position(static_cast<usize>(parent)), at, colors.spring);
            out.sphere(glm::translate(Mat4(1.0f), at), spring.radius, colors.spring);
        }
    }
    for (const SpringCollider& collider : spring.colliders)
    {
        const i32 joint = findJoint(*pose.skeleton, collider.joint);
        if (joint >= 0)
        {
            const Mat4& model = pose.joints[static_cast<usize>(joint)];
            const Vec3 center(pose.world * (model * Vec4(collider.offset, 1.0f)));
            out.sphere(glm::translate(Mat4(1.0f), center), collider.radius, colors.spring);
        }
    }
}

// The world-space position of @p target, or @p fallback without one.
Vec3 targetPosition(const World& world, Entity target, Vec3 fallback) noexcept
{
    if (!target.isNull() && world.isAlive(target))
    {
        if (const Transform* transform = world.tryGet<Transform>(target))
        {
            return transform->position;
        }
    }
    return fallback;
}

void recordLookAt(Recorder& out, const World& world, const PosedSkeleton& pose, const LookAt& look,
                  const VisualiserColors& colors) noexcept
{
    const i32 head = findJoint(*pose.skeleton, look.joint);
    if (head < 0 || !(look.weight > 0.0f))
    {
        return;
    }
    const Vec3 target = targetPosition(world, look.target, look.point);
    out.line(pose.position(static_cast<usize>(head)), target, colors.ikTarget);
    diamond(out, target, pose.marker * 2.0f, colors.ikTarget);
}

void recordLimb(Recorder& out, const World& world, const PosedSkeleton& pose, const TwoBoneIk& ik,
                const VisualiserColors& colors) noexcept
{
    const i32 end = findJoint(*pose.skeleton, ik.joint);
    if (end < 0 || !(ik.weight > 0.0f))
    {
        return;
    }
    const Vec3 target = targetPosition(world, ik.target, ik.point);
    out.line(pose.position(static_cast<usize>(end)), target, colors.ikTarget);
    diamond(out, target, pose.marker * 2.0f, colors.ikTarget);
    const i32 middle = pose.skeleton->joints[static_cast<usize>(end)].parent;
    if (middle < 0)
    {
        return;
    }
    // Without a pole Entity, polePoint is in the Animator's model space.
    const Vec3 modelPole(pose.world * Vec4(ik.polePoint, 1.0f));
    const Vec3 pole = targetPosition(world, ik.pole, modelPole);
    out.line(pose.position(static_cast<usize>(middle)), pole, colors.ikTarget);
    diamond(out, pole, pose.marker, colors.ikTarget);
}

void recordRagdoll(Recorder& out, const PosedSkeleton& pose, std::span<const RagdollPart> parts,
                   const VisualiserColors& colors) noexcept
{
    for (const RagdollPart& part : parts)
    {
        const i32 joint = findJoint(*pose.skeleton, part.joint);
        if (joint < 0)
        {
            continue;
        }
        Mat4 local = glm::mat4_cast(part.rotation);
        local[3] = Vec4(part.offset, 1.0f);
        out.capsule(pose.world * pose.joints[static_cast<usize>(joint)] * local, part.radius, part.halfHeight,
                    colors.ragdoll);
    }
}

// The frusta of the VirtualCameras: those a brain shows or blends from (and the previewed one) always, at the
// pose the brain evaluated; the others where @p wanted says, at their Transform.
template <typename Wanted>
u32 recordVirtualCameras(Recorder& out, World& world, const VisualiserOptions& options,
                         const Wanted& wanted) noexcept
{
    u32 recorded = 0;
    constexpr usize kMaxBrains = 8;
    std::array<Entity, kMaxBrains> live{};
    std::array<Entity, kMaxBrains> blendingFrom{};
    usize liveCount = 0;
    usize fromCount = 0;
    world.query<const CameraBrainState>().each([&](Entity, const CameraBrainState& state) {
        if (liveCount < kMaxBrains && !state.live.isNull())
        {
            live[liveCount++] = state.live;
        }
        if (fromCount < kMaxBrains && state.blending && !state.from.isNull())
        {
            blendingFrom[fromCount++] = state.from;
        }
    });
    const auto contains = [](const std::array<Entity, kMaxBrains>& list, usize count, Entity entity) {
        return std::find(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(count), entity) !=
               list.begin() + static_cast<std::ptrdiff_t>(count);
    };
    const VisualiserColors& colors = options.colors;
    world.query<const Transform, const VirtualCamera>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const VirtualCamera& camera) {
            const bool isLive = contains(live, liveCount, entity) || entity == options.previewCamera;
            const bool isFrom = contains(blendingFrom, fromCount, entity);
            if (bitSet(options.hidden, entity.index) || (!isLive && !isFrom && !wanted(entity)))
            {
                return;
            }
            CameraPose pose{.position = transform.position,
                            .rotation = transform.rotation,
                            .fovY = camera.fovY,
                            .nearPlane = camera.nearPlane,
                            .dutch = camera.dutch,
                            .lens = {.focusDistance = camera.focusDistance,
                                     .fStop = camera.fStop,
                                     .shutterAngle = camera.shutterAngle}};
            const VirtualCameraState* state = world.tryGet<VirtualCameraState>(entity);
            if (state != nullptr && state->evaluated != 0 && (isLive || isFrom) &&
                entity != options.previewCamera)
            {
                pose = state->pose;
            }
            const Transform placed{
                .position = pose.position, .rotation = cameraViewRotation(pose), .scale = Vec3(1.0f)};
            Camera lens;
            lens.fovY = pose.fovY;
            lens.nearPlane = pose.nearPlane;
            lens.focusDistance = pose.lens.focusDistance;
            lens.fStop = pose.lens.fStop;
            recordCamera(out, placed, lens, options,
                         isLive   ? colors.liveCamera
                         : isFrom ? colors.blendingCamera
                                  : colors.virtualCamera);
            if (bitSet(options.selection, entity.index) || entity == options.previewCamera)
            {
                recordFocus(out, placed, lens, options);
            }
            ++recorded;
        });
    return recorded;
}

// The box of a Decal and an arrow along its projection direction (local -z) from the back face to the front.
void recordDecal(Recorder& out, const Transform& transform, const Decal& decal, Vec4 color) noexcept
{
    const Mat4 matrix = transform.matrix();
    const Vec3 half = decal.size * 0.5f;
    out.box(matrix, half, color);
    const Vec3 tail(0.0f, 0.0f, half.z);
    const Vec3 tip(0.0f, 0.0f, -half.z);
    out.line(transformPoint(matrix, tail), transformPoint(matrix, tip), color);
    const f32 head = std::min(half.x, half.y) * 0.5f;
    const f32 back = std::min(head, half.z);
    for (const Vec3 side :
         {Vec3(head, 0.0f, 0.0f), Vec3(-head, 0.0f, 0.0f), Vec3(0.0f, head, 0.0f), Vec3(0.0f, -head, 0.0f)})
    {
        out.line(transformPoint(matrix, tip), transformPoint(matrix, tip + side + Vec3(0.0f, 0.0f, back)),
                 color);
    }
}

// The box of a probe or volume (its size times the scale, turned by its rotation) and, inside it, the box
// where its weight is one (@p blendDistance metres in from every face), dimmer.
void recordProbeBox(Recorder& out, const Transform& transform, Vec3 size, f32 blendDistance,
                    Vec4 color) noexcept
{
    const Mat4 matrix = rigidMatrix(transform);
    const Vec3 half = glm::abs(size * transform.scale) * 0.5f;
    out.box(matrix, half, color);
    const Vec3 inner = glm::max(half - Vec3(std::max(blendDistance, 0.0f)), Vec3(0.0f));
    if (inner.x > 0.0f && inner.y > 0.0f && inner.z > 0.0f && inner != half)
    {
        out.box(matrix, inner, Vec4(color.x, color.y, color.z, color.w * 0.4f));
    }
}

// The probes of an IrradianceVolume grid: a small cross at each corner of its cells (at most 1,024).
void recordVolumeProbes(Recorder& out, const Transform& transform, const IrradianceVolume& volume,
                        Vec4 color) noexcept
{
    const Mat4 matrix = rigidMatrix(transform);
    const Vec3 size = glm::abs(volume.size * transform.scale);
    const std::array<u32, 3>& counts = volume.probeCounts;
    if (counts[0] < 2 || counts[1] < 2 || counts[2] < 2 ||
        static_cast<u64>(counts[0]) * counts[1] * counts[2] > 1024)
    {
        return;
    }
    const f32 arm =
        std::max(std::min({size.x / static_cast<f32>(counts[0] - 1), size.y / static_cast<f32>(counts[1] - 1),
                           size.z / static_cast<f32>(counts[2] - 1)}) *
                     0.12f,
                 0.02f);
    for (u32 z = 0; z < counts[2]; ++z)
    {
        for (u32 y = 0; y < counts[1]; ++y)
        {
            for (u32 x = 0; x < counts[0]; ++x)
            {
                const Vec3 unit(static_cast<f32>(x) / static_cast<f32>(counts[0] - 1),
                                static_cast<f32>(y) / static_cast<f32>(counts[1] - 1),
                                static_cast<f32>(z) / static_cast<f32>(counts[2] - 1));
                const Vec3 local = (unit - Vec3(0.5f)) * size;
                for (const Vec3 axis : {Vec3(arm, 0.0f, 0.0f), Vec3(0.0f, arm, 0.0f), Vec3(0.0f, 0.0f, arm)})
                {
                    out.line(transformPoint(matrix, local - axis), transformPoint(matrix, local + axis),
                             color);
                }
            }
        }
    }
}

// A cross at the height of the head standing and another crouching, where a CharacterMovement puts its head.
void recordHead(Recorder& out, const Transform& transform, const CharacterMovement& movement, f32 radius,
                Vec4 color) noexcept
{
    const f32 arm = std::max(radius * 0.5f, 0.05f);
    for (const f32 height : {movement.headHeight, movement.crouchHeadHeight})
    {
        const Vec3 at = transform.position + Vec3(0.0f, height, 0.0f);
        out.line(at - Vec3(arm, 0.0f, 0.0f), at + Vec3(arm, 0.0f, 0.0f), color);
        out.line(at - Vec3(0.0f, 0.0f, arm), at + Vec3(0.0f, 0.0f, arm), color);
    }
}

// The Animator a TwoBoneIk acts on: the one of its own Entity, else its parent's.
Entity limbOwner(const World& world, Entity entity) noexcept
{
    if (world.has<Animator>(entity))
    {
        return entity;
    }
    const Hierarchy* hierarchy = world.tryGet<Hierarchy>(entity);
    return hierarchy != nullptr ? hierarchy->parent : Entity{};
}

} // namespace

VisualiserStats recordVisualisers(World& world, DebugDraw& draw, const VisualiserOptions& options) noexcept
{
    ILL_PROFILE_SCOPE();
    Recorder out{draw, options.lineWidth > 0.0f ? options.lineWidth : 1.0f};
    VisualiserStats stats;
    const auto wanted = [&](Entity entity) {
        return !out.full && !bitSet(options.hidden, entity.index) &&
               (options.all || bitSet(options.selection, entity.index));
    };
    const VisualiserColors& colors = options.colors;
    const ViewportVisualisers& kinds = options.kinds;
    if (kinds.lights)
    {
        world.query<Transform, PointLight>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const PointLight& light) {
                if (wanted(entity))
                {
                    out.sphere(glm::translate(Mat4(1.0f), transform.position), light.range, colors.light);
                    if (const LightAnimator* animator = world.tryGet<LightAnimator>(entity))
                    {
                        // The box the light sways in around the place it is saved at.
                        const Vec3 half = glm::abs(animator->wobble);
                        if (half.x + half.y + half.z > 0.0f)
                        {
                            out.box(glm::translate(Mat4(1.0f), transform.position), half, colors.light);
                        }
                    }
                    ++stats.objects;
                }
            });
        world.query<Transform, DirectionalLight>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const DirectionalLight&) {
                if (wanted(entity))
                {
                    recordDirectionalLight(out, transform, colors.light);
                    ++stats.objects;
                }
            });
    }
    if (kinds.cameras)
    {
        world.query<Transform, Camera>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const Camera& camera) {
                if (wanted(entity))
                {
                    recordCamera(out, transform, camera, options, colors.camera);
                    if (bitSet(options.selection, entity.index))
                    {
                        recordFocus(out, transform, camera, options);
                    }
                    ++stats.objects;
                }
            });
    }
    if (kinds.cameras)
    {
        stats.objects += recordVirtualCameras(out, world, options, wanted);
    }
    if (kinds.decals)
    {
        world.query<Transform, Decal>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const Decal& decal) {
                if (wanted(entity))
                {
                    recordDecal(out, transform, decal,
                                bitSet(options.selection, entity.index) ? colors.decalSelected
                                                                        : colors.decal);
                    ++stats.objects;
                }
            });
    }
    if (kinds.probes)
    {
        world.query<Transform, ReflectionProbe>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const ReflectionProbe& probe) {
                if (wanted(entity))
                {
                    recordProbeBox(out, transform, probe.size, probe.blendDistance, colors.reflectionProbe);
                    ++stats.objects;
                }
            });
        world.query<Transform, IrradianceVolume>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const IrradianceVolume& volume) {
                if (wanted(entity))
                {
                    recordProbeBox(out, transform, volume.size, volume.blendDistance,
                                   colors.irradianceVolume);
                    if (bitSet(options.selection, entity.index))
                    {
                        recordVolumeProbes(out, transform, volume, colors.irradianceVolume);
                    }
                    ++stats.objects;
                }
            });
    }
    if (kinds.colliders)
    {
        world.query<Transform, Collider>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const Collider& collider) {
                if (wanted(entity))
                {
                    const RigidBody* body = world.tryGet<RigidBody>(entity);
                    recordCollider(out, transform, collider,
                                   body != nullptr && body->sensor ? colors.sensor : colors.collider);
                    ++stats.objects;
                }
            });
    }
    if (kinds.characters)
    {
        world.query<Transform, CharacterController>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const CharacterController& character) {
                if (wanted(entity))
                {
                    const f32 halfHeight = std::max(character.height * 0.5f - character.radius, 0.0f);
                    const Vec3 center = transform.position + Vec3(0.0f, character.height * 0.5f, 0.0f);
                    out.capsule(glm::translate(Mat4(1.0f), center), character.radius, halfHeight,
                                colors.character);
                    if (const CharacterMovement* movement = world.tryGet<CharacterMovement>(entity))
                    {
                        recordHead(out, transform, *movement, character.radius, colors.character);
                    }
                    ++stats.objects;
                }
            });
    }
    if (kinds.joints)
    {
        world.query<Transform, Joint>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const Joint& joint) {
                if (wanted(entity))
                {
                    recordJoint(out, world, transform, joint, colors);
                    ++stats.objects;
                }
            });
    }
    if (kinds.audio)
    {
        world.query<Transform, AudioSource>().without<Inactive>().each(
            [&](Entity entity, const Transform& transform, const AudioSource& source) {
                if (wanted(entity) && source.spatial)
                {
                    recordAudio(out, transform, source, colors);
                    ++stats.objects;
                }
            });
    }
    if (kinds.skeleton && options.animation != nullptr)
    {
        const AnimationWorld& animation = *options.animation;
        // Skeletons are inside their meshes.
        out.depth = DebugDepth::OnTop;
        world.query<Animator>().without<Inactive>().each([&](Entity entity, const Animator&) {
            if (!wanted(entity))
            {
                return;
            }
            const std::optional<PosedSkeleton> pose = posed(world, animation, entity);
            if (!pose)
            {
                return;
            }
            recordBones(out, *pose, colors);
            if (const SpringBone* spring = world.tryGet<SpringBone>(entity))
            {
                recordSpring(out, *pose, *spring, colors);
            }
            if (const LookAt* look = world.tryGet<LookAt>(entity))
            {
                recordLookAt(out, world, *pose, *look, colors);
            }
            const Ragdoll* ragdoll = world.tryGet<Ragdoll>(entity);
            if (ragdoll != nullptr && options.ragdolls != nullptr)
            {
                const std::span<const RagdollPart> parts =
                    options.ragdolls->parts(*ragdoll, *pose->skeleton, animation.jointBounds(pose->slot));
                recordRagdoll(out, *pose, parts, colors);
            }
            ++stats.objects;
        });
        world.query<TwoBoneIk>().without<Inactive>().each([&](Entity entity, const TwoBoneIk& ik) {
            const Entity owner = limbOwner(world, entity);
            if (owner.isNull() || !world.isAlive(owner) || world.has<Inactive>(owner) || !wanted(owner))
            {
                return;
            }
            if (const std::optional<PosedSkeleton> pose = posed(world, animation, owner))
            {
                recordLimb(out, world, *pose, ik, colors);
            }
        });
        out.depth = DebugDepth::Tested;
    }
    stats.full = out.full;
    return stats;
}

} // namespace illusion::editor::viewport
