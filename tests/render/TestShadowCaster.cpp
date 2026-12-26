#include "ShadowCaster.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <vector>

using namespace illusion;

namespace
{

constexpr f32 kNear = 0.1f;

u32 facesOf(const ShadowCasterBox& box, Vec3 light)
{
    u32 faces = 0;
    for (u32 face = 0; face < kPointShadowFaces; ++face)
    {
        const Frustum frustum = Frustum::fromViewProjection(pointShadowFaceMatrix(light, face, kNear));
        faces |= box.intersects(frustum) ? 1u << face : 0u;
    }
    return faces;
}

} // namespace

TEST_CASE("a caster's box holds every point of the mesh's bounds under any matrix")
{
    std::mt19937 random(23);
    std::uniform_real_distribution<f32> unit(-1.0f, 1.0f);
    const auto vector = [&](f32 size) {
        return Vec3(unit(random), unit(random), unit(random)) * size;
    };
    const Vec3 light(0.4f, 1.3f, -0.8f);
    const Mat4 view = glm::lookAt(Vec3(0.0f, 1.7f, 1.0f), Vec3(1.0f, 1.5f, -6.0f), Vec3(0.0f, 1.0f, 0.0f));
    const ShadowCasterVolume volume =
        pointCasterVolume(view, perspectiveReversedZ(1.1f, 1.6f, kNear), light, 13.0f);
    bool volumeHolds = true;
    bool facesHold = true;
    bool gapHolds = true;
    for (u32 round = 0; round < 500; ++round)
    {
        Aabb bounds;
        bounds.expand(vector(2.0f));
        bounds.expand(vector(2.0f));
        // Rotated, scaled by axis and skewed, as a child of a scaled parent is.
        Mat4 matrix = glm::translate(Mat4(1.0f), vector(8.0f)) *
                      glm::scale(Mat4(1.0f), Vec3(1.0f) + vector(0.8f)) *
                      glm::mat4_cast(glm::normalize(Quat(unit(random), vector(1.0f))));
        const ShadowCasterBox box = ShadowCasterBox::fromAabb(bounds, matrix, 0.0f);
        const u32 faces = facesOf(box, light);
        const Vec3 gap = box.gap(light);
        for (u32 i = 0; i < 50; ++i)
        {
            const Vec3 at = (vector(1.0f) + 1.0f) * 0.5f;
            const Vec3 point = Vec3(matrix * Vec4(glm::mix(bounds.min, bounds.max, at), 1.0f));
            const Sphere dot{point, 0.0f};
            volumeHolds = volumeHolds && (!volume.intersects(dot, 0.0f) || box.intersects(volume, 0.001f));
            for (u32 face = 0; face < kPointShadowFaces; ++face)
            {
                const Frustum frustum =
                    Frustum::fromViewProjection(pointShadowFaceMatrix(light, face, kNear));
                facesHold = facesHold && (!frustum.intersects(dot) || (faces & (1u << face)) != 0);
            }
            const Vec3 away = glm::abs(point - light) + 0.001f;
            gapHolds = gapHolds && gap.x <= away.x && gap.y <= away.y && gap.z <= away.z;
        }
    }
    CHECK(volumeHolds);
    CHECK(facesHold);
    CHECK(gapHolds);
}

TEST_CASE("a wall is drawn only into the cube faces it reaches")
{
    // A wall 8 m long, 3 m high and 0.2 m thick, 4 m in front of the light (-z) and turned with its matrix.
    const Vec3 light(0.0f);
    const Aabb wall{Vec3(-0.1f, -1.5f, -4.0f), Vec3(0.1f, 1.5f, 4.0f)};
    const Mat4 matrix = glm::translate(Mat4(1.0f), Vec3(0.0f, 0.0f, -4.5f)) *
                        glm::rotate(Mat4(1.0f), 1.5707964f, Vec3(0.0f, 1.0f, 0.0f));
    CHECK(facesOf(ShadowCasterBox::fromAabb(wall, matrix, 0.0f), light) == 1u << 5);
    // Its bounding sphere reaches the light and with it every face.
    const Sphere sphere = Sphere::fromAabb(wall).transformed(matrix);
    CHECK(facesOf(ShadowCasterBox::fromSphere(Sphere{sphere.center, sphere.radius}), light) != 1u << 5);

    // Closer, it reaches past the corners into the faces beside it, but never into the one behind the light.
    const Mat4 near = glm::translate(Mat4(1.0f), Vec3(0.0f, 0.0f, 3.5f)) * matrix;
    const u32 faces = facesOf(ShadowCasterBox::fromAabb(wall, near, 0.0f), light);
    CHECK((faces & (1u << 5)) != 0);
    CHECK((faces & 0b11u) == 0b11u);
    CHECK((faces & (1u << 4)) == 0);
}

TEST_CASE("a caster's level of detail in a point light's map keeps its error below the texels allowed")
{
    Submesh submesh;
    submesh.lodCount = 3;
    submesh.lods[0].error = 0.004f;
    submesh.lods[1].error = 0.01f;
    submesh.lods[2].error = 0.05f;
    u32 previous = 0;
    for (f32 distance = 0.0f; distance < 20.0f; distance += 0.05f)
    {
        // The other axes do not count: a texel is as wide in the corner of a face as in its middle.
        const u32 level = pointShadowLod(submesh, 2.0f, Vec3(distance, 0.0f, 0.5f * distance), 512, 0.5f);
        CHECK(level >= previous);
        const f32 texel = 2.0f * kPointShadowFaceScale * distance / 512.0f;
        if (level > 0)
        {
            CHECK(submesh.lods[level - 1].error * 2.0f <= 0.5001f * texel);
        }
        if (level < 3)
        {
            CHECK(submesh.lods[level].error * 2.0f >= 0.4999f * texel);
        }
        previous = level;
    }
    CHECK(previous == 2);
    // Full detail around the light, where nothing is allowed, and without levels.
    CHECK(pointShadowLod(submesh, 1.0f, Vec3(0.0f), 512, 0.5f) == 0);
    CHECK(pointShadowLod(submesh, 1.0f, Vec3(9.0f), 512, 0.0f) == 0);
    submesh.lodCount = 0;
    CHECK(pointShadowLod(submesh, 1.0f, Vec3(9.0f), 512, 0.5f) == 0);
}

TEST_CASE("clusters split every level of large submeshes and hold their triangles")
{
    MeshData mesh = makeSphere(3.0f, 128, 64);
    const MeshData small = makeCube(1.0f);
    const auto firstVertex = static_cast<u32>(mesh.vertices.size());
    Submesh cube = small.submeshes[0];
    cube.indexOffset = static_cast<u32>(mesh.indices.size());
    mesh.vertices.insert(mesh.vertices.end(), small.vertices.begin(), small.vertices.end());
    for (const u32 index : small.indices)
    {
        mesh.indices.push_back(firstVertex + index);
    }
    mesh.submeshes.push_back(cube);
    generateLods(mesh);
    REQUIRE(mesh.submeshes[0].lodCount > 0);
    const ShadowClusters clusters(mesh);
    for (u32 level = 0; level <= mesh.submeshes[0].lodCount; ++level)
    {
        CAPTURE(level);
        const SubmeshLod range = mesh.submeshes[0].level(level);
        const std::span<const ShadowClusters::Cluster> parts = clusters.of(0, level);
        if (range.indexCount / 3 < ShadowClusters::kMinTriangles)
        {
            CHECK(parts.empty());
            continue;
        }
        u32 next = range.indexOffset;
        bool holds = true;
        for (const ShadowClusters::Cluster& part : parts)
        {
            CHECK(part.indexOffset == next);
            CHECK(part.indexCount % 3 == 0);
            CHECK(part.indexCount / 3 <= ShadowClusters::kTriangles);
            next += part.indexCount;
            for (u32 i = 0; i < part.indexCount; ++i)
            {
                const Vec3 away =
                    glm::abs(mesh.vertices[mesh.indices[part.indexOffset + i]].position - part.center);
                holds = holds && glm::all(glm::lessThanEqual(away, part.extents + 1e-5f));
            }
        }
        CHECK(next == range.indexOffset + range.indexCount);
        CHECK(holds);
    }
    // Small submeshes, levels that do not exist and meshes that take their shape from a pose are drawn whole.
    CHECK(clusters.of(1, 0).empty());
    CHECK(clusters.of(0, kMaxSubmeshLods + 1).empty());
    CHECK(clusters.of(2, 0).empty());
    CHECK(ShadowClusters{}.of(0, 0).empty());
    CHECK(ShadowClusters(small).of(0, 0).empty());
    mesh.skin.resize(mesh.vertices.size());
    CHECK(ShadowClusters(mesh).of(0, 0).empty());
}

TEST_CASE("the runs of a cube face hold every vertex that it or the view can see")
{
    std::mt19937 random(29);
    std::uniform_real_distribution<f32> unit(-1.0f, 1.0f);
    const auto vector = [&](f32 size) {
        return Vec3(unit(random), unit(random), unit(random)) * size;
    };
    const MeshData mesh = makeSphere(1.0f, 96, 48);
    const ShadowClusters clusters(mesh);
    const std::span<const ShadowClusters::Cluster> parts = clusters.of(0, 0);
    REQUIRE(parts.size() == 36);
    const Mat4 view = glm::lookAt(Vec3(0.0f, 1.7f, 1.0f), Vec3(1.0f, 1.5f, -6.0f), Vec3(0.0f, 1.0f, 0.0f));
    u32 drawn = 0;
    for (u32 round = 0; round < 60; ++round)
    {
        const Vec3 light = Vec3(0.0f, 1.3f, 0.5f) + vector(0.5f);
        const ShadowCasterVolume volume =
            pointCasterVolume(view, perspectiveReversedZ(1.1f, 1.6f, kNear), light, 13.0f);
        const Mat4 matrix = glm::translate(Mat4(1.0f), light + vector(3.0f)) *
                            glm::scale(Mat4(1.0f), Vec3(3.0f) + vector(2.0f)) *
                            glm::mat4_cast(glm::normalize(Quat(unit(random), vector(1.0f))));
        const f32 margin = 0.2f;
        const f32 reach = round % 2 == 0 ? 0.0f : 0.3f;
        for (u32 face = 0; face < kPointShadowFaces; ++face)
        {
            const Frustum frustum = Frustum::fromViewProjection(pointShadowFaceMatrix(light, face, kNear));
            std::vector<bool> inRun(mesh.indices.size());
            u32 previousEnd = 0;
            bool ordered = true;
            forEachShadowRun(
                parts, ShadowClusterTest(frustum, volume, margin, matrix, reach), [&](u32 offset, u32 count) {
                    ordered = ordered && count > 0 && (previousEnd == 0 || offset > previousEnd);
                    previousEnd = offset + count;
                    std::fill_n(inRun.begin() + static_cast<std::ptrdiff_t>(offset), count, true);
                    drawn += count / 3;
                });
            CHECK(ordered);
            bool holds = true;
            for (usize i = 0; i < mesh.indices.size(); ++i)
            {
                // Moved by its material as far as it may.
                const Vec3 moved = glm::normalize(vector(1.0f) + 0.001f) * reach * 0.999f;
                const Sphere vertex{
                    Vec3(matrix * Vec4(mesh.vertices[mesh.indices[i]].position, 1.0f)) + moved, 0.0f};
                const bool seen = frustum.intersects(vertex) && volume.intersects(vertex, margin - 0.001f);
                holds = holds && (!seen || inRun[i]);
            }
            CHECK(holds);
        }
    }
    // The balls are about as large as their distance: drawn whole they would cost all of their triangles in
    // each of the 60 * 6 faces.
    CHECK(drawn < 60u * 6u * 9216u / 2u);
}

TEST_CASE("a caster is split only where every draw call saves enough triangles")
{
    CHECK(ShadowRuns{0, 0}.worthwhile(3 * 600)); // nothing of it is needed
    CHECK_FALSE(ShadowRuns{3 * 256, 1}.worthwhile(3 * 600));
    CHECK(ShadowRuns{3 * 256, 1}.worthwhile(3 * 768));
    CHECK_FALSE(ShadowRuns{3 * 4000, 3}.worthwhile(3 * 5535));
    CHECK(ShadowRuns{3 * 4000, 3}.worthwhile(3 * 5536));

    const MeshData mesh = makeSphere(1.0f, 96, 48);
    const ShadowClusters clusters(mesh);
    const Mat4 beside = glm::translate(Mat4(1.0f), Vec3(5.0f, 0.0f, 0.0f));
    const auto count = [&](u32 face) {
        const Frustum frustum = Frustum::fromViewProjection(pointShadowFaceMatrix(Vec3(0.0f), face, kNear));
        return countShadowRuns(clusters.of(0, 0), ShadowClusterTest(frustum, {}, 0.0f, beside, 0.0f));
    };
    CHECK(count(0).draws == 1);
    CHECK(count(0).indexCount == mesh.indices.size());
    CHECK(count(1).draws == 0);
    CHECK(count(1).indexCount == 0);
}

TEST_CASE("a caster without known bounds is tested as its sphere, not as a cube around it")
{
    const Frustum face = Frustum::fromViewProjection(pointShadowFaceMatrix(Vec3(0.0f), 0, kNear));
    std::mt19937 random(31);
    std::uniform_real_distribution<f32> unit(-1.0f, 1.0f);
    for (u32 i = 0; i < 1000; ++i)
    {
        const Sphere sphere{Vec3(unit(random), unit(random), unit(random)) * 8.0f, 1.0f + unit(random)};
        const ShadowCasterBox box = ShadowCasterBox::fromSphere(sphere);
        CHECK(box.intersects(face) == face.intersects(sphere));
        CHECK(box.extents() == Vec3(sphere.radius));
    }
}
