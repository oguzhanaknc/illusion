#include <illusion/render/Shadows.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <random>

using namespace illusion;

namespace
{

constexpr f32 kFovY = 1.0471976f; // 60 degrees
constexpr f32 kAspect = 16.0f / 9.0f;
constexpr f32 kNear = 0.1f;

Mat4 viewMatrix(Vec3 position, f32 yaw)
{
    const Mat4 cameraToWorld =
        glm::translate(Mat4(1.0f), position) * glm::rotate(Mat4(1.0f), yaw, Vec3(0.0f, 1.0f, 0.0f));
    return glm::inverse(cameraToWorld);
}

const Vec3 kLight = glm::normalize(Vec3(0.3f, -1.0f, 0.4f));

} // namespace

TEST_CASE("shadow cascades split the shadow distance from near to far")
{
    ShadowSettings settings;
    const ShadowCascades cascades = computeShadowCascades(
        viewMatrix(Vec3(0.0f), 0.0f), perspectiveReversedZ(kFovY, kAspect, kNear), kLight, settings);
    REQUIRE(cascades.count == 4);
    CHECK(cascades.cascades[0].splitNear == doctest::Approx(kNear));
    CHECK(cascades.cascades[3].splitFar == doctest::Approx(settings.maxDistance));
    for (u32 i = 1; i < cascades.count; ++i)
    {
        CHECK(cascades.cascades[i].splitNear == doctest::Approx(cascades.cascades[i - 1].splitFar));
        CHECK(cascades.cascades[i].splitFar > cascades.cascades[i].splitNear);
        CHECK(cascades.cascades[i].worldSize > cascades.cascades[i - 1].worldSize);
    }

    settings.splitLambda = 0.0f; // uniform
    settings.cascadeCount = 2;
    const ShadowCascades uniform = computeShadowCascades(
        viewMatrix(Vec3(0.0f), 0.0f), perspectiveReversedZ(kFovY, kAspect, kNear), kLight, settings);
    REQUIRE(uniform.count == 2);
    CHECK(uniform.cascades[0].splitFar == doctest::Approx((kNear + settings.maxDistance) * 0.5f));

    settings.cascadeCount = 9;
    CHECK(computeShadowCascades(Mat4(1.0f), perspectiveReversedZ(kFovY, kAspect, kNear), kLight, settings)
              .count == kMaxShadowCascades);
}

TEST_CASE("orthographic cascades contain off-centre frustum corners and respect the camera far plane")
{
    ShadowSettings settings;
    settings.resolution = 64;
    const Mat4 view = viewMatrix(Vec3(3, 2, -5), 0.7f);
    const Mat4 projection = orthographicReversedZ(-3, 9, -2, 4, 0.5f, 30);
    const ShadowCascades cascades = computeShadowCascades(view, projection, kLight, settings);
    CHECK(cascades.cascades[0].splitNear == doctest::Approx(0.5));
    CHECK(cascades.cascades[cascades.count - 1].splitFar == doctest::Approx(30));
    for (u32 c = 0; c < cascades.count; ++c)
    {
        const auto& cascade = cascades.cascades[c];
        for (const f32 depth : {cascade.splitNear, cascade.splitFar})
        {
            for (const f32 x : {-3.0f, 9.0f})
            {
                for (const f32 y : {-2.0f, 4.0f})
                {
                    const Vec4 clip = cascade.viewProjection * glm::inverse(view) * Vec4(x, y, -depth, 1);
                    CHECK(std::abs(clip.x) <= 1.0001f);
                    CHECK(std::abs(clip.y) <= 1.0001f);
                    CHECK(clip.z >= 0);
                    CHECK(clip.z <= 1);
                }
            }
        }
    }
}

TEST_CASE("each shadow cascade contains its slice of the view frustum")
{
    const ShadowSettings settings;
    const Vec3 position(3.0f, 2.0f, -5.0f);
    const f32 yaw = 0.7f;
    const Mat4 view = viewMatrix(position, yaw);
    const ShadowCascades cascades =
        computeShadowCascades(view, perspectiveReversedZ(kFovY, kAspect, kNear), kLight, settings);
    const Mat4 cameraToWorld = glm::inverse(view);
    const f32 tanY = std::tan(kFovY * 0.5f);
    const f32 tanX = tanY * kAspect;
    for (u32 c = 0; c < cascades.count; ++c)
    {
        const ShadowCascade& cascade = cascades.cascades[c];
        for (const f32 depth : {cascade.splitNear, cascade.splitFar})
        {
            for (const f32 sx : {-1.0f, 1.0f})
            {
                for (const f32 sy : {-1.0f, 1.0f})
                {
                    const Vec4 corner =
                        cameraToWorld * Vec4(sx * tanX * depth, sy * tanY * depth, -depth, 1.0f);
                    const Vec4 clip = cascade.viewProjection * corner;
                    CHECK(std::abs(clip.x) <= 1.0001f);
                    CHECK(std::abs(clip.y) <= 1.0001f);
                    CHECK(clip.z >= 0.0f);
                    CHECK(clip.z <= 1.0f);
                }
            }
        }
        // Casters up to casterDistance towards the light from the slice are inside the depth range.
        const Vec3 centre =
            Vec3(cameraToWorld * Vec4(0.0f, 0.0f, -(cascade.splitNear + cascade.splitFar) * 0.5f, 1.0f));
        const Vec4 caster =
            cascade.viewProjection * Vec4(centre - kLight * (settings.casterDistance * 0.9f), 1.0f);
        CHECK(caster.z >= 0.0f);
        CHECK(caster.z < 0.5f); // nearer the light than the slice
        CHECK(cascade.depthRange == doctest::Approx(cascade.worldSize + settings.casterDistance));
    }
}

TEST_CASE("shadow cascades do not change size when the camera turns and move in whole texels")
{
    const ShadowSettings settings;
    const Mat4 projection = perspectiveReversedZ(kFovY, kAspect, kNear);
    const ShadowCascades a =
        computeShadowCascades(viewMatrix(Vec3(0.0f), 0.0f), projection, kLight, settings);
    const ShadowCascades b =
        computeShadowCascades(viewMatrix(Vec3(0.0f), 2.1f), projection, kLight, settings);
    for (u32 c = 0; c < a.count; ++c)
    {
        CHECK(a.cascades[c].worldSize == doctest::Approx(b.cascades[c].worldSize));
    }

    // A fixed world point lands at the same sub-texel position after the camera moves by a fraction of a
    // texel, so shadow edges do not crawl.
    const ShadowCascades moved =
        computeShadowCascades(viewMatrix(Vec3(0.013f, 0.0f, 0.007f), 0.0f), projection, kLight, settings);
    const auto texelCoordinate = [&](const ShadowCascade& cascade, Vec3 point) {
        const Vec4 clip = cascade.viewProjection * Vec4(point, 1.0f);
        return (Vec2(clip) * 0.5f + 0.5f) * static_cast<f32>(settings.resolution);
    };
    for (u32 c = 0; c < a.count; ++c)
    {
        const Vec2 before = texelCoordinate(a.cascades[c], Vec3(1.234f, 0.5f, -3.21f));
        const Vec2 after = texelCoordinate(moved.cascades[c], Vec3(1.234f, 0.5f, -3.21f));
        const Vec2 shift = after - before;
        CHECK(std::abs(shift.x - std::round(shift.x)) < 0.01f);
        CHECK(std::abs(shift.y - std::round(shift.y)) < 0.01f);
    }
}

TEST_CASE("point shadow faces follow the Vulkan cube map layout with reversed depth")
{
    const Vec3 light(1.0f, 2.0f, -3.0f);
    constexpr f32 kNearPlane = 0.1f;
    // Direction, face, and the cube map coordinates (s, t) of the Vulkan specification's face table.
    struct Expected
    {
        Vec3 direction;
        u32 face;
        Vec2 st;
    };
    const Expected cases[] = {
        {{1.0f, 0.5f, 0.25f}, 0, {-0.25f, -0.5f}}, {{-1.0f, 0.5f, 0.25f}, 1, {0.25f, -0.5f}},
        {{0.5f, 1.0f, 0.25f}, 2, {0.5f, 0.25f}},   {{0.5f, -1.0f, 0.25f}, 3, {0.5f, -0.25f}},
        {{0.5f, 0.25f, 1.0f}, 4, {0.5f, -0.25f}},  {{0.5f, 0.25f, -1.0f}, 5, {-0.5f, -0.25f}},
    };
    for (const Expected& expected : cases)
    {
        CAPTURE(expected.face);
        CHECK(pointShadowFace(expected.direction) == expected.face);
        for (const f32 distance : {0.5f, 3.0f, 40.0f})
        {
            const Vec3 point = light + expected.direction * distance;
            const Vec4 clip = pointShadowFaceMatrix(light, expected.face, kNearPlane) * Vec4(point, 1.0f);
            REQUIRE(clip.w == doctest::Approx(distance));
            // Texel coordinates as the shaders compute them, against the cube map's (inside 90 degrees).
            const Vec2 uv(clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f);
            const Vec2 cube = (expected.st / kPointShadowFaceScale) * 0.5f + 0.5f;
            CHECK(uv.x == doctest::Approx(cube.x));
            CHECK(uv.y == doctest::Approx(cube.y));
            // Reversed, infinite depth: near / distance along the face axis.
            CHECK(clip.z / clip.w == doctest::Approx(kNearPlane / distance));
        }
    }
    // Ties go to the positive axis, then to x before y before z; the light's own position picks +x.
    CHECK(pointShadowFace(Vec3(1.0f, 1.0f, 1.0f)) == 0);
    CHECK(pointShadowFace(Vec3(0.0f, -1.0f, -1.0f)) == 3);
    CHECK(pointShadowFace(Vec3(0.0f)) == 0);
}

TEST_CASE("the six point shadow faces cover every direction with a border past 90 degrees")
{
    const Vec3 light(0.0f);
    for (u32 face = 0; face < kPointShadowFaces; ++face)
    {
        const Frustum frustum = Frustum::fromViewProjection(pointShadowFaceMatrix(light, face, 0.1f));
        // A small sphere just past the face's 45 degree edge is still inside (the border), one further
        // round is not, and anything closer than the near plane is culled.
        const Mat4 matrix = pointShadowFaceMatrix(light, face, 0.1f);
        const Vec3 forward(matrix[0][3], matrix[1][3], matrix[2][3]);
        const Vec3 right(matrix[0][0], matrix[1][0], matrix[2][0]);
        const Vec3 rightAxis = glm::normalize(right);
        CHECK(frustum.intersects(Sphere{forward * 10.0f + rightAxis * 10.4f, 0.01f}));
        CHECK_FALSE(frustum.intersects(Sphere{forward * 10.0f + rightAxis * 12.0f, 0.01f}));
        CHECK_FALSE(frustum.intersects(Sphere{forward * 0.05f, 0.01f}));
        CHECK_FALSE(frustum.intersects(Sphere{-forward * 10.0f, 1.0f}));
    }
    // Out-of-range faces clamp to the last one instead of reading past the table.
    CHECK(pointShadowFaceMatrix(light, 99, 0.1f) == pointShadowFaceMatrix(light, 5, 0.1f));
}

TEST_CASE("a caster volume holds everything between the light and the part of the view it covers")
{
    // Points of the view part, moved any distance towards the light, never leave the volume.
    std::mt19937 random(7);
    std::uniform_real_distribution<f32> unit(0.0f, 1.0f);
    const auto between = [&](f32 low, f32 high) {
        return low + (high - low) * unit(random);
    };
    const f32 tanY = std::tan(kFovY * 0.5f);
    const Mat4 projection = perspectiveReversedZ(kFovY, kAspect, kNear);
    for (u32 round = 0; round < 200; ++round)
    {
        const Vec3 eye(between(-500.0f, 500.0f), between(-20.0f, 80.0f), between(-500.0f, 500.0f));
        const Mat4 view = viewMatrix(eye, between(0.0f, 6.28f));
        const Mat4 cameraToWorld = glm::inverse(view);
        const f32 nearDistance = between(0.1f, 20.0f);
        const f32 farDistance = nearDistance + between(1.0f, 60.0f);
        const auto receiver = [&](f32 low, f32 high) {
            const f32 depth = between(low, high);
            return Vec3(cameraToWorld * Vec4(between(-1.0f, 1.0f) * depth * tanY * kAspect,
                                             between(-1.0f, 1.0f) * depth * tanY, -depth, 1.0f));
        };
        const Vec3 sun =
            glm::normalize(Vec3(between(-1.0f, 1.0f), between(-1.0f, -0.02f), between(-1.0f, 1.0f)));
        const Vec3 lamp = eye + Vec3(between(-8.0f, 8.0f), between(-4.0f, 4.0f), between(-8.0f, 8.0f));
        const f32 range = between(2.0f, 15.0f);
        const ShadowCasterVolume sunCasters =
            directionalCasterVolume(view, projection, nearDistance, farDistance, sun);
        const ShadowCasterVolume lampCasters = pointCasterVolume(view, projection, lamp, range);
        CHECK(sunCasters.count > 0);
        CHECK(lampCasters.count > 0);
        bool sunHolds = true;
        bool lampHolds = true;
        for (u32 i = 0; i < 100; ++i)
        {
            const Vec3 towardsSun = receiver(nearDistance, farDistance) - sun * between(0.0f, 200.0f);
            sunHolds = sunHolds && sunCasters.intersects(Sphere{towardsSun, 0.0f}, 0.01f);
            const Vec3 lit = receiver(kNear, 25.0f);
            if (glm::length(lit - lamp) <= range)
            {
                const Vec3 towardsLamp = glm::mix(lit, lamp, unit(random));
                lampHolds = lampHolds && lampCasters.intersects(Sphere{towardsLamp, 0.0f}, 0.01f);
            }
        }
        CHECK(sunHolds);
        CHECK(lampHolds);
    }
}

TEST_CASE("a caster volume leaves out casters whose shadow misses the view")
{
    const Mat4 view = viewMatrix(Vec3(0.0f), 0.0f); // looks along -z
    const Mat4 projection = perspectiveReversedZ(kFovY, kAspect, kNear);
    const Vec3 sun(0.0f, -1.0f, 0.0f);
    const ShadowCasterVolume casters = directionalCasterVolume(view, projection, 10.0f, 20.0f, sun);
    CHECK(casters.intersects(Sphere{Vec3(0.0f, 60.0f, -15.0f), 1.0f}, 0.0f));   // above the part of the view
    CHECK(!casters.intersects(Sphere{Vec3(0.0f, -60.0f, -15.0f), 1.0f}, 0.0f)); // below it
    CHECK(!casters.intersects(Sphere{Vec3(0.0f, 5.0f, -5.0f), 1.0f}, 0.0f));    // in front of it
    CHECK(!casters.intersects(Sphere{Vec3(0.0f, 5.0f, -25.0f), 1.0f}, 0.0f));   // beyond it
    CHECK(!casters.intersects(Sphere{Vec3(25.0f, 5.0f, -15.0f), 1.0f}, 0.0f));  // beside it
    CHECK(casters.intersects(Sphere{Vec3(25.0f, 5.0f, -15.0f), 1.0f}, 10.0f));  // within the margin

    // A light in the view: only what is in the view throws shadows into it.
    const ShadowCasterVolume inside = pointCasterVolume(view, projection, Vec3(0.3f, -0.3f, -0.7f), 10.0f);
    CHECK(inside.intersects(Sphere{Vec3(0.0f, 0.0f, -5.0f), 0.5f}, 0.0f));
    CHECK(!inside.intersects(Sphere{Vec3(0.0f, 0.0f, 3.0f), 0.5f}, 0.0f));
    CHECK(!inside.intersects(Sphere{Vec3(4.0f, 0.0f, -1.0f), 0.5f}, 0.0f));

    // A light behind the camera also needs the casters between it and the view.
    const ShadowCasterVolume behind = pointCasterVolume(view, projection, Vec3(0.0f, 0.0f, 5.0f), 15.0f);
    CHECK(behind.intersects(Sphere{Vec3(0.0f, 0.0f, 3.0f), 0.5f}, 0.0f));
    CHECK(!behind.intersects(Sphere{Vec3(0.0f, 0.0f, 7.0f), 0.5f}, 0.0f));
    CHECK(!behind.intersects(Sphere{Vec3(9.0f, 0.0f, 3.0f), 0.5f}, 0.0f));

    // A volume without planes holds everything.
    CHECK(ShadowCasterVolume{}.intersects(Sphere{Vec3(1e6f), 0.0f}, 0.0f));
}
