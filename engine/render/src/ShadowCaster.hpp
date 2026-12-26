#pragma once

#include <illusion/assets/Mesh.hpp>
#include <illusion/render/Shadows.hpp>

#include <array>
#include <span>
#include <vector>

// Tight bounds of the casters of a point light's shadow map and their level of detail in it (ADR 0077). No
// GPU code. A bounding sphere reaches into faces of the cube that a wall or a beam does not touch, and a tree
// over the light touches all six: large casters are drawn in clusters, so that each face gets its part.

namespace illusion
{

/// A box in the world: a Mesh's bounds under any affine matrix.
struct ShadowCasterBox
{
    Vec3 center{0.0f};
    std::array<Vec3, 3> axes{}; ///< From the centre to the middle of three faces.
    f32 padding = 0.0f;         ///< Added on every side: how far a material moves the vertices.

    [[nodiscard]] static ShadowCasterBox fromAabb(const Aabb& box, const Mat4& matrix, f32 padding) noexcept
    {
        const Vec3 half = box.extents();
        return {Vec3(matrix * Vec4(box.center(), 1.0f)),
                {Vec3(matrix[0]) * half.x, Vec3(matrix[1]) * half.y, Vec3(matrix[2]) * half.z},
                padding};
    }
    /// @p sphere itself: a point with padding, tested against planes as exactly as a sphere is.
    [[nodiscard]] static ShadowCasterBox fromSphere(const Sphere& sphere) noexcept
    {
        return {sphere.center, {}, sphere.radius};
    }

    /// False only if the box is more than @p margin behind @p plane (xyz: normal, w: distance).
    [[nodiscard]] bool reaches(const Vec4& plane, f32 margin) const noexcept
    {
        const Vec3 normal(plane);
        const f32 reach = std::abs(glm::dot(normal, axes[0])) + std::abs(glm::dot(normal, axes[1])) +
                          std::abs(glm::dot(normal, axes[2]));
        return glm::dot(normal, center) + plane.w >= -(reach + padding + margin);
    }
    [[nodiscard]] bool intersects(const Frustum& frustum) const noexcept
    {
        bool inside = true;
        for (const Vec4& plane : frustum.planes)
        {
            inside &= reaches(plane, 0.0f);
        }
        return inside;
    }
    [[nodiscard]] bool intersects(const ShadowCasterVolume& volume, f32 margin) const noexcept
    {
        for (u32 i = 0; i < volume.count; ++i)
        {
            if (!reaches(volume.planes[i], margin))
            {
                return false;
            }
        }
        return true;
    }
    /// Half size along the world axes.
    [[nodiscard]] Vec3 extents() const noexcept
    {
        return glm::abs(axes[0]) + glm::abs(axes[1]) + glm::abs(axes[2]) + padding;
    }
    /// Along each world axis, how far the box is from @p point (0 where it spans the point's coordinate). The
    /// box is at least as far away as this vector is long.
    [[nodiscard]] Vec3 gap(Vec3 point) const noexcept
    {
        return glm::max(glm::abs(center - point) - extents(), Vec3(0.0f));
    }
};

/// The coarsest level of @p submesh whose error, at the part of the caster nearest to the light, stays within
/// @p texels of a cube face of @p resolution texels. @p gap is ShadowCasterBox::gap() of the light, @p scale
/// the Mesh's scale in the world.
[[nodiscard]] inline u32 pointShadowLod(const Submesh& submesh, f32 scale, Vec3 gap, u32 resolution,
                                        f32 texels) noexcept
{
    // A texel grows with the distance along the axis of the face, which is the longest of the three.
    const f32 distance = std::max(std::max(gap.x, gap.y), gap.z);
    const f32 texel = 2.0f * kPointShadowFaceScale * distance / static_cast<f32>(std::max(resolution, 1u));
    return submesh.lodCount != 0 && texel > 0.0f ? selectLod(submesh, scale / texel, texels) : 0u;
}

/// The triangles of a rigid mesh in runs of consecutive ones, each with its bounds. The index order is kept:
/// triangles next to each other in it are close together in space, more so after generateLods().
class ShadowClusters
{
public:
    static constexpr u32 kTriangles = 256; ///< Per cluster.
    /// Index ranges with fewer triangles are drawn whole.
    static constexpr u32 kMinTriangles = 2 * kTriangles;

    struct Cluster
    {
        Vec3 center{0.0f};
        Vec3 extents{0.0f};
        u32 indexOffset = 0; ///< In the mesh.
        u32 indexCount = 0;
    };

    ShadowClusters() = default;
    explicit ShadowClusters(const MeshData& mesh);

    /// The clusters of a level of detail of a submesh, in index order; none when it is drawn whole.
    [[nodiscard]] std::span<const Cluster> of(u32 submesh, u32 level) const noexcept;

private:
    std::vector<Cluster> m_clusters;
    std::vector<u32> m_begins; // per submesh and level, and the end; empty without clusters
};

/// Decides which clusters of one caster a cube face draws. The planes are moved into the mesh's space, where
/// the clusters' boxes are aligned with the axes.
class ShadowClusterTest
{
public:
    /// @p volumeMargin is the margin of ShadowCasterVolume::intersects() for the whole caster; @p reach how
    /// far, in the world, a material moves the vertices.
    ShadowClusterTest(const Frustum& face, const ShadowCasterVolume& volume, f32 volumeMargin,
                      const Mat4& matrix, f32 reach) noexcept;

    [[nodiscard]] bool intersects(const ShadowClusters::Cluster& cluster) const noexcept
    {
        for (u32 i = 0; i < m_count; ++i)
        {
            const Vec3 normal(m_planes[i]);
            if (glm::dot(normal, cluster.center) + glm::dot(glm::abs(normal), cluster.extents) +
                    m_planes[i].w <
                0.0f)
            {
                return false;
            }
        }
        return true;
    }

private:
    std::array<Vec4, 18> m_planes{};
    u32 m_count = 0;
};

/// Calls @p draw(indexOffset, indexCount) for the index ranges that hold every cluster of @p clusters that
/// passes @p test. A gap of up to kMaxGap clusters is drawn too: that costs less than another draw call.
template <typename Draw>
void forEachShadowRun(std::span<const ShadowClusters::Cluster> clusters, const ShadowClusterTest& test,
                      Draw&& draw)
{
    constexpr usize kMaxGap = 2;
    usize begin = 0;
    usize end = 0; // of the open run; begin == end: none
    const auto close = [&] {
        if (begin != end)
        {
            const ShadowClusters::Cluster& last = clusters[end - 1];
            draw(clusters[begin].indexOffset,
                 last.indexOffset + last.indexCount - clusters[begin].indexOffset);
        }
    };
    for (usize i = 0; i < clusters.size(); ++i)
    {
        if (!test.intersects(clusters[i]))
        {
            continue;
        }
        if (begin == end || i - end > kMaxGap)
        {
            close();
            begin = i;
        }
        end = i + 1;
    }
    close();
}

/// What forEachShadowRun() draws of a caster.
struct ShadowRuns
{
    u32 indexCount = 0;
    u32 draws = 0;

    /// Whether to draw these runs and not the whole caster of @p wholeIndexCount indices, which can share a
    /// draw call with other instances: every draw call has to save kMinSaved triangles.
    [[nodiscard]] constexpr bool worthwhile(u32 wholeIndexCount) const noexcept
    {
        constexpr u32 kMinSaved = 512;
        return (wholeIndexCount - indexCount) / 3 >= kMinSaved * draws;
    }
};

[[nodiscard]] inline ShadowRuns countShadowRuns(std::span<const ShadowClusters::Cluster> clusters,
                                                const ShadowClusterTest& test)
{
    ShadowRuns runs;
    forEachShadowRun(clusters, test, [&](u32, u32 indexCount) {
        runs.indexCount += indexCount;
        ++runs.draws;
    });
    return runs;
}

} // namespace illusion
