#include "LightClusters.hpp"
#include "TestSupport.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <vector>

using namespace illusion;

namespace
{

const Mat4 kView = glm::lookAt(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -1.0f), Vec3(0.0f, 1.0f, 0.0f));
const Mat4 kProjection = perspectiveReversedZ(1.0471976f, 16.0f / 9.0f, 0.1f);

// The cluster that holds world point @p point for the view and projection, as the shaders find it.
u32 clusterOfPoint(const Mat4& view, const Mat4& projection, Vec3 point)
{
    const Vec4 clip = projection * view * Vec4(point, 1.0f);
    const f32 u = std::clamp(clip.x / clip.w * 0.5f + 0.5f, 0.0f, 1.0f);
    const f32 v = std::clamp(0.5f - clip.y / clip.w * 0.5f, 0.0f, 1.0f);
    const u32 x = std::min(static_cast<u32>(u * kClusterTilesX), kClusterTilesX - 1);
    const u32 y = std::min(static_cast<u32>(v * kClusterTilesY), kClusterTilesY - 1);
    const f32 depth = -(view * Vec4(point, 1.0f)).z;
    return clusterIndex(x, y, clusterSlice(depth));
}

bool lists(const LightClusterBuilder& builder, u32 cluster, u32 light)
{
    const std::span<const u32> lights = builder.lightsOf(cluster);
    return std::find(lights.begin(), lights.end(), light) != lights.end();
}

bool onScreen(const Mat4& view, const Mat4& projection, Vec3 point)
{
    const Vec4 clip = projection * view * Vec4(point, 1.0f);
    return clip.w > 0.0f && std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w;
}

} // namespace

TEST_CASE("cluster slices grow exponentially from the near to the far depth")
{
    CHECK(clusterSlice(0.0f) == 0);
    CHECK(clusterSlice(kClusterNear * 0.5f) == 0);
    CHECK(clusterSlice(kClusterNear) == 1);
    CHECK(clusterSlice(kClusterFar * 2.0f) == kClusterSlices - 1);
    CHECK(clusterSlice(-1.0f) == 0);
    u32 previous = 0;
    for (f32 depth = 0.01f; depth < 1000.0f; depth *= 1.1f)
    {
        const u32 slice = clusterSlice(depth);
        CHECK(slice >= previous);
        previous = slice;
    }
    for (u32 slice = 1; slice + 1 < kClusterSlices; ++slice)
    {
        const f32 start = clusterSliceStart(slice);
        CHECK(clusterSlice(start * 1.001f) == slice);
        CHECK(clusterSlice(start * 0.999f) == slice - 1);
    }
}

TEST_CASE("a light cluster build without lights leaves every list empty")
{
    LightClusterBuilder builder(16);
    builder.build(kView, kProjection, {});
    CHECK(builder.indexCount() == 0);
    CHECK(builder.gridSize() == kClusterCount);
    for (u32 cluster = 0; cluster < kClusterCount; ++cluster)
    {
        CHECK(builder.lightsOf(cluster).empty());
    }
}

TEST_CASE("every point a light reaches on screen lies in a cluster that lists the light")
{
    std::mt19937 random(3);
    std::uniform_real_distribution<f32> unit(-1.0f, 1.0f);
    std::vector<Sphere> lights;
    for (u32 i = 0; i < 64; ++i)
    {
        lights.push_back(
            Sphere{Vec3(unit(random) * 20.0f, unit(random) * 5.0f, -2.0f - (unit(random) + 1.0f) * 60.0f),
                   1.0f + (unit(random) + 1.0f) * 6.0f});
    }
    lights.push_back(Sphere{Vec3(0.5f, 0.0f, -0.2f), 2.0f});     // around the camera
    lights.push_back(Sphere{Vec3(0.0f, 0.0f, -300.0f), 150.0f}); // beyond the far depth
    LightClusterBuilder builder(static_cast<u32>(lights.size()));
    builder.build(kView, kProjection, lights);
    CHECK(builder.droppedIndices() == 0);
    u32 tested = 0;
    for (u32 light = 0; light < lights.size(); ++light)
    {
        for (u32 sample = 0; sample < 400; ++sample)
        {
            Vec3 offset(unit(random), unit(random), unit(random));
            if (glm::dot(offset, offset) > 1.0f)
            {
                continue;
            }
            const Vec3 point = lights[light].center + offset * lights[light].radius;
            if (!onScreen(kView, kProjection, point) || -point.z < 0.1f)
            {
                continue;
            }
            ++tested;
            CHECK(lists(builder, clusterOfPoint(kView, kProjection, point), light));
        }
    }
    CHECK(tested > 1000);
}

TEST_CASE("a light behind the camera or outside the view is in no cluster")
{
    const std::array lights{Sphere{Vec3(0.0f, 0.0f, 10.0f), 3.0f}, Sphere{Vec3(500.0f, 0.0f, -10.0f), 3.0f}};
    LightClusterBuilder builder(2);
    builder.build(kView, kProjection, lights);
    CHECK(builder.indexCount() == 0);
}

TEST_CASE("a small distant light is listed by a few clusters only")
{
    const std::array lights{Sphere{Vec3(0.0f, 0.0f, -50.0f), 1.0f}};
    LightClusterBuilder builder(1);
    builder.build(kView, kProjection, lights);
    CHECK(builder.indexCount() >= 1);
    CHECK(builder.indexCount() <= 12);
    CHECK(lists(builder, clusterOfPoint(kView, kProjection, lights[0].center), 0));
}

TEST_CASE("a light around the camera covers every tile of the nearest slice")
{
    const std::array lights{Sphere{Vec3(0.0f, 0.0f, 0.0f), 5.0f}};
    LightClusterBuilder builder(1);
    builder.build(kView, kProjection, lights);
    for (u32 y = 0; y < kClusterTilesY; ++y)
    {
        for (u32 x = 0; x < kClusterTilesX; ++x)
        {
            CHECK(lists(builder, clusterIndex(x, y, 0), 0));
        }
    }
    CHECK(builder.lightsOf(clusterIndex(0, 0, kClusterSlices - 1)).empty());
}

TEST_CASE("orthographic views list lights by their screen rectangle and depth")
{
    const Mat4 view = glm::lookAt(Vec3(0.0f, 50.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -1.0f));
    const Mat4 projection = orthographicReversedZ(-20.0f, 20.0f, -10.0f, 10.0f, 0.1f, 200.0f);
    const std::array lights{Sphere{Vec3(10.0f, 0.0f, 5.0f), 2.0f}};
    LightClusterBuilder builder(1);
    builder.build(view, projection, lights);
    CHECK(lists(builder, clusterOfPoint(view, projection, lights[0].center), 0));
    CHECK(lists(builder, clusterOfPoint(view, projection, lights[0].center + Vec3(1.5f, 0.0f, 0.0f)), 0));
    CHECK_FALSE(lists(builder, clusterOfPoint(view, projection, Vec3(-10.0f, 0.0f, -5.0f)), 0));
}

TEST_CASE("full light clusters drop the highest light indices and say how many")
{
    // Lights around the camera fill every tile of several slices: more references than the grid holds.
    std::vector<Sphere> lights(1024, Sphere{Vec3(0.0f, 0.0f, -2.0f), 30.0f});
    LightClusterBuilder builder(1024);
    builder.build(kView, kProjection, lights);
    CHECK(builder.indexCount() == kMaxClusterLightIndices);
    CHECK(builder.droppedIndices() > 0);
    const std::span<const u32> first = builder.lightsOf(clusterIndex(0, 0, 0));
    REQUIRE(first.size() == 1024);
    CHECK(first[0] == 0);
    CHECK(first[1023] == 1023);
}

TEST_CASE("lights beyond the builder's room are ignored")
{
    const std::array lights{Sphere{Vec3(0.0f, 0.0f, -10.0f), 2.0f}, Sphere{Vec3(0.0f, 0.0f, -10.0f), 2.0f}};
    LightClusterBuilder builder(1);
    builder.build(kView, kProjection, lights);
    const std::span<const u32> listed =
        builder.lightsOf(clusterOfPoint(kView, kProjection, lights[0].center));
    REQUIRE(listed.size() == 1);
    CHECK(listed[0] == 0);
}

TEST_CASE("building light clusters does not allocate")
{
    std::vector<Sphere> lights;
    for (u32 i = 0; i < 256; ++i)
    {
        lights.push_back(Sphere{
            Vec3(static_cast<f32>(i % 16) * 3.0f - 24.0f, 1.0f, -5.0f - static_cast<f32>(i / 16) * 4.0f),
            5.0f});
    }
    LightClusterBuilder builder(256);
    test::ScopedAllocationCounter allocations;
    builder.build(kView, kProjection, lights);
    CHECK(allocations.count() == 0);
    CHECK(builder.indexCount() > 0);
}
