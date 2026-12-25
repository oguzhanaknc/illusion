#include "GrassPlacement.hpp"

#include <illusion/core/Math.hpp>

#include <doctest/doctest.h>

#include <cmath>

using namespace illusion;

TEST_CASE("grass keeps every tuft up to the full distance and ever fewer beyond")
{
    CHECK(grassKeep(0.0f, 15.0f) == 1.0f);
    CHECK(grassKeep(15.0f, 15.0f) == 1.0f);
    CHECK(grassKeep(30.0f, 15.0f) == doctest::Approx(0.5f));
    f32 last = 1.0f;
    for (f32 distance = 16.0f; distance < 200.0f; distance += 1.0f)
    {
        CHECK(grassKeep(distance, 15.0f) < last);
        last = grassKeep(distance, 15.0f);
    }
}

TEST_CASE("the expected tufts are the sum of what the distances keep")
{
    // Rings around the camera, as fine as the bound is expected to be.
    f32 sum = 0.0f;
    for (f32 radius = 0.005f; radius < 60.0f; radius += 0.01f)
    {
        sum += 8.0f * 6.2831853f * radius * 0.01f * grassKeep(radius, 15.0f);
    }
    // More than those are drawn: the ones that are leaving.
    const f32 all = sum * (1.0f + kGrassRankFade);
    CHECK(grassInView(8.0f, 15.0f, 60.0f, 1.0e9f, 0.0f, 60.0f) == doctest::Approx(all).epsilon(0.01));
    CHECK(grassInView(8.0f, 15.0f, 60.0f, 1.0e9f, 0.0f, 0.0f) == doctest::Approx(0.5f * all).epsilon(0.01));
    // A small ground holds no more than its own tufts, fewer when it is far away, none out of reach. It may
    // be in view as a whole.
    CHECK(grassInView(8.0f, 15.0f, 60.0f, 10.0f, 0.0f, 0.0f) == doctest::Approx(92.0f));
    CHECK(grassInView(8.0f, 15.0f, 60.0f, 10.0f, 30.0f, 0.0f) == doctest::Approx(46.0f));
    CHECK(grassInView(8.0f, 15.0f, 60.0f, 10.0f, 60.0f, 0.0f) == 0.0f);
}

TEST_CASE("no view draws more tufts than expected, whichever way it turns")
{
    constexpr f32 kReach = 40.0f;
    constexpr f32 kFullDistance = 12.0f;
    constexpr f32 kStep = 0.5f;
    for (const f32 fovY : {0.7f, 1.2f, 2.0f})
    {
        const Mat4 projection = perspectiveReversedZ(fovY, 1.6f, 0.1f);
        for (const f32 height : {2.0f, 15.0f, 30.0f})
        {
            const f32 expected = grassInView(1.0f / (kStep * kStep), kFullDistance, kReach, 1.0e9f, height,
                                             grassBehind(projection, height));
            for (const f32 pitch : {0.2f, -0.4f, -0.9f, -1.5f})
            {
                for (const f32 factor : {1.0f, 0.3f})
                {
                    CAPTURE(fovY);
                    CAPTURE(height);
                    CAPTURE(pitch);
                    CAPTURE(factor);
                    const Vec3 eye(0.0f, height, 0.0f);
                    const Vec3 forward(0.0f, std::sin(pitch), -std::cos(pitch));
                    const Mat4 view = glm::lookAt(eye, eye + forward, Vec3(0.0f, 1.0f, 0.0f));
                    const Frustum frustum = Frustum::fromViewProjection(projection * view);
                    f32 drawn = 0.0f;
                    for (f32 z = -kReach; z < kReach; z += kStep)
                    {
                        for (f32 x = -kReach; x < kReach; x += kStep)
                        {
                            const Vec3 root(x, 0.0f, z);
                            const f32 distance = glm::distance(root, eye);
                            if (distance < kReach && frustum.intersects(Sphere{root, 0.0f}))
                            {
                                const f32 keep = grassKeep(distance, kFullDistance) * factor;
                                drawn += std::min((1.0f + kGrassRankFade) * keep, 1.0f);
                            }
                        }
                    }
                    CHECK(drawn <= expected * factor);
                }
            }
        }
    }
    CHECK(grassBehind(perspectiveReversedZ(1.0f, 1.6f, 0.1f), 0.0f) == 0.0f);
    CHECK(std::isinf(grassBehind(Mat4(1.0f), 1.0f)));
}

TEST_CASE("grass that fits its room is not thinned, and what does not fit leaves some of it free")
{
    CHECK(grassRoomFactor(0.0f, 1000) == 1.0f);
    CHECK(grassRoomFactor(800.0f, 1000) == 1.0f);
    CHECK(2000.0f * grassRoomFactor(2000.0f, 1000) < 900.0f);
    CHECK(2000.0f * grassRoomFactor(2000.0f, 1000) > 850.0f);
    CHECK(grassRoomFactor(100.0f, 4) == 0.0f);
}

TEST_CASE("very dense grass reaches no further than the placement grid")
{
    CHECK(grassReach(8.0f, 60.0f) == 60.0f);
    const f32 reach = grassReach(400.0f, 500.0f);
    CHECK(reach < 60.0f);
    const GrassGrid grid = grassGrid(GrassArea{Vec2(-reach), Vec2(reach)}, 1.0f / 20.0f);
    CHECK(grid.count.x <= kMaxGrassGridEdge);
    CHECK(static_cast<f32>(grid.count.x) / 20.0f >= 2.0f * reach);
}

TEST_CASE("the placement grid covers what the view sees")
{
    const Mat4 projection = perspectiveReversedZ(1.0f, 1.6f, 0.1f);
    constexpr f32 kReach = 40.0f;
    for (const f32 pitch : {0.0f, -0.4f, -1.4f, 0.8f})
    {
        for (f32 yaw = 0.0f; yaw < 6.2f; yaw += 0.37f)
        {
            const Vec3 eye(12.0f, 3.0f, -7.0f);
            const Vec3 forward(std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                               std::cos(pitch) * std::cos(yaw));
            const Mat4 view = glm::lookAt(eye, eye + forward, Vec3(0.0f, 1.0f, 0.0f));
            const GrassArea area = grassViewArea(view, projection, eye, kReach, 0.0f);
            const Frustum frustum = Frustum::fromViewProjection(projection * view);
            u32 seen = 0;
            for (i32 z = -45; z <= 45; z += 3)
            {
                for (i32 x = -45; x <= 45; x += 3)
                {
                    for (const f32 y : {-6.0f, 0.0f, 8.0f})
                    {
                        const Vec3 point = eye + Vec3(static_cast<f32>(x), y, static_cast<f32>(z));
                        if (glm::distance(point, eye) < kReach && frustum.intersects(Sphere{point, 0.0f}))
                        {
                            ++seen;
                            CHECK(area.distance(Vec2(point.x, point.z)) < 1.0e-3f);
                        }
                    }
                }
            }
            CHECK((seen > 0 || pitch < -1.0f));
            CHECK(area.area() <= 4.0f * kReach * kReach * 1.001f);
        }
    }
    // Level views look at a part of the ground only.
    const Mat4 ahead = glm::lookAt(Vec3(0.0f), Vec3(0.0f, 0.0f, -1.0f), Vec3(0.0f, 1.0f, 0.0f));
    CHECK(grassViewArea(ahead, projection, Vec3(0.0f), kReach, 0.0f).max.y == doctest::Approx(0.0f));
}

TEST_CASE("cells of the placement grid keep their number when the area moves")
{
    const GrassGrid grid = grassGrid(GrassArea{Vec2(-1.0f, 2.1f), Vec2(1.0f, 3.9f)}, 0.5f);
    CHECK(grid.first == IVec2(-2, 4));
    CHECK(grid.count == UVec2(5, 4));
    CHECK(grassGrid(GrassArea{Vec2(1.0f), Vec2(1.0f)}, 0.5f).count == UVec2(0));
    CHECK(grassGrid(GrassArea{Vec2(-1.0f), Vec2(1.0f)}, 0.0f).count == UVec2(0));
    const GrassArea apart = GrassArea{Vec2(0.0f), Vec2(1.0f)}.intersection(GrassArea{Vec2(2.0f), Vec2(3.0f)});
    CHECK(apart.empty());
    CHECK(apart.area() == 0.0f);
}
