#include "ShadowCaster.hpp"

#include <illusion/core/Assert.hpp>

namespace illusion
{

ShadowClusters::ShadowClusters(const MeshData& mesh)
{
    // A skinned mesh takes its shape from the pose.
    if (!mesh.skin.empty())
    {
        return;
    }
    usize count = 0;
    for (const Submesh& submesh : mesh.submeshes)
    {
        for (u32 level = 0; level <= submesh.lodCount; ++level)
        {
            const u32 triangles = submesh.level(level).indexCount / 3;
            count += triangles >= kMinTriangles ? (triangles + kTriangles - 1) / kTriangles : 0u;
        }
    }
    if (count == 0)
    {
        return;
    }
    m_clusters.reserve(count);
    m_begins.reserve(mesh.submeshes.size() * (kMaxSubmeshLods + 1) + 1);
    for (const Submesh& submesh : mesh.submeshes)
    {
        for (u32 level = 0; level <= kMaxSubmeshLods; ++level)
        {
            m_begins.push_back(static_cast<u32>(m_clusters.size()));
            const SubmeshLod range = submesh.level(level);
            if (level > submesh.lodCount || range.indexCount / 3 < kMinTriangles)
            {
                continue;
            }
            for (u32 first = 0; first < range.indexCount; first += kTriangles * 3)
            {
                const u32 indices = std::min(range.indexCount - first, kTriangles * 3);
                Aabb bounds;
                for (u32 i = 0; i < indices; ++i)
                {
                    const u32 vertex = mesh.indices[usize{range.indexOffset} + first + i];
                    ILL_ASSERT(vertex < mesh.vertices.size(), "an index beyond the mesh's vertices");
                    bounds.expand(mesh.vertices[vertex].position);
                }
                m_clusters.push_back(
                    Cluster{bounds.center(), bounds.extents(), range.indexOffset + first, indices});
            }
        }
    }
    m_begins.push_back(static_cast<u32>(m_clusters.size()));
}

std::span<const ShadowClusters::Cluster> ShadowClusters::of(u32 submesh, u32 level) const noexcept
{
    const usize index = usize{submesh} * (kMaxSubmeshLods + 1) + level;
    if (level > kMaxSubmeshLods || index + 1 >= m_begins.size())
    {
        return {};
    }
    return std::span(m_clusters).subspan(m_begins[index], m_begins[index + 1] - m_begins[index]);
}

ShadowClusterTest::ShadowClusterTest(const Frustum& face, const ShadowCasterVolume& volume, f32 volumeMargin,
                                     const Mat4& matrix, f32 reach) noexcept
{
    const auto add = [&](const Vec4& plane, f32 margin) {
        Vec4& local = m_planes.at(m_count++);
        local = plane * matrix; // n . (M p) + w
        local.w += margin;
    };
    for (const Vec4& plane : face.planes)
    {
        add(plane, reach);
    }
    for (u32 i = 0; i < volume.count; ++i)
    {
        add(volume.planes[i], volumeMargin + reach);
    }
}

} // namespace illusion
