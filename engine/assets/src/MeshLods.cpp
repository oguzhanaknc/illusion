#include "MeshLods.hpp"

#include <illusion/assets/Model.hpp>
#include <illusion/core/Hash.hpp>
#include <illusion/core/Profiler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace illusion
{

namespace detail
{

namespace
{

// Vertices are at the same place within this fraction of the size of the whole: exporters round the
// transforms of parts that were cut apart.
constexpr f64 kJoinTolerance = 1.0e-5;

struct Cell
{
    i64 x = 0;
    i64 y = 0;
    i64 z = 0;
    friend bool operator==(const Cell&, const Cell&) = default;
};

struct CellHash
{
    usize operator()(const Cell& cell) const noexcept
    {
        return static_cast<usize>(hashCombine(hashCombine(static_cast<u64>(cell.x), static_cast<u64>(cell.y)),
                                              static_cast<u64>(cell.z)));
    }
};

[[nodiscard]] bool isFinite(Vec3 p) noexcept
{
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

// Calls `visit(vertex, position)` once for every vertex that @p submesh uses at full detail.
template <typename Visit>
void forEachVertex(const MeshData& mesh, const Submesh& submesh, const Mat4& matrix, std::vector<u32>& seen,
                   u32 stamp, const Visit& visit)
{
    const usize end =
        std::min(static_cast<usize>(submesh.indexOffset) + submesh.indexCount, mesh.indices.size());
    for (usize i = submesh.indexOffset; i < end; ++i)
    {
        const u32 vertex = mesh.indices[i];
        if (vertex >= mesh.vertices.size() || seen[vertex] == stamp)
        {
            continue;
        }
        seen[vertex] = stamp;
        const Vec3 position = Vec3(matrix * Vec4(mesh.vertices[vertex].position, 1.0f));
        if (isFinite(position))
        {
            visit(vertex, position);
        }
    }
}

} // namespace

std::vector<std::vector<u8>> findJoinedVertices(std::span<const MeshData* const> meshes,
                                                std::span<const MeshPlacement> placements)
{
    constexpr u32 kSeveral = ~0u;
    std::vector<std::vector<u8>> joined(meshes.size());
    std::vector<std::vector<u32>> seen(meshes.size());
    for (usize m = 0; m < meshes.size(); ++m)
    {
        joined[m].assign(meshes[m]->vertices.size(), 0);
        seen[m].assign(meshes[m]->vertices.size(), 0);
    }
    // Numbers every submesh of every placement, from 1.
    const auto forEachSubmesh = [&](const auto& visit) {
        u32 owner = 0;
        for (const MeshPlacement& placement : placements)
        {
            for (const Submesh& submesh : meshes[placement.mesh]->submeshes)
            {
                visit(placement, submesh, ++owner);
            }
        }
        return owner;
    };

    Aabb bounds;
    const u32 owners = forEachSubmesh([&](const MeshPlacement& placement, const Submesh& submesh, u32 owner) {
        forEachVertex(*meshes[placement.mesh], submesh, placement.matrix, seen[placement.mesh], owner,
                      [&](u32, Vec3 position) { bounds.expand(position); });
    });
    if (owners < 2)
    {
        return joined;
    }
    const Vec3 extent = bounds.max - bounds.min;
    const f64 tolerance =
        std::max(static_cast<f64>(std::max({extent.x, extent.y, extent.z})) * kJoinTolerance, 1.0e-12);
    const f64 cellSize = 4.0 * tolerance;
    const auto cellOf = [&](f32 coordinate, f32 origin, f64 offset) {
        const f64 distance = static_cast<f64>(coordinate) - static_cast<f64>(origin) + offset;
        return static_cast<i64>(std::floor(distance / cellSize));
    };

    // Each cell remembers the submesh whose vertices are in it.
    std::unordered_map<Cell, u32, CellHash> cells;
    forEachSubmesh([&](const MeshPlacement& placement, const Submesh& submesh, u32 owner) {
        forEachVertex(*meshes[placement.mesh], submesh, placement.matrix, seen[placement.mesh],
                      owners + owner, [&](u32, Vec3 position) {
                          const Cell cell{cellOf(position.x, bounds.min.x, 0.0),
                                          cellOf(position.y, bounds.min.y, 0.0),
                                          cellOf(position.z, bounds.min.z, 0.0)};
                          u32& known = cells.try_emplace(cell, owner).first->second;
                          known = known == owner ? owner : kSeveral;
                      });
    });
    // A vertex looks into every cell that a point within the tolerance may be in: mostly its own only.
    forEachSubmesh([&](const MeshPlacement& placement, const Submesh& submesh, u32 owner) {
        forEachVertex(*meshes[placement.mesh], submesh, placement.matrix, seen[placement.mesh],
                      2 * owners + owner, [&](u32 vertex, Vec3 position) {
                          const Cell low{cellOf(position.x, bounds.min.x, -tolerance),
                                         cellOf(position.y, bounds.min.y, -tolerance),
                                         cellOf(position.z, bounds.min.z, -tolerance)};
                          const Cell high{cellOf(position.x, bounds.min.x, tolerance),
                                          cellOf(position.y, bounds.min.y, tolerance),
                                          cellOf(position.z, bounds.min.z, tolerance)};
                          for (i64 x = low.x; x <= high.x; ++x)
                          {
                              for (i64 y = low.y; y <= high.y; ++y)
                              {
                                  for (i64 z = low.z; z <= high.z; ++z)
                                  {
                                      const auto found = cells.find(Cell{x, y, z});
                                      if (found != cells.end() && found->second != owner)
                                      {
                                          joined[placement.mesh][vertex] = 1;
                                      }
                                  }
                              }
                          }
                      });
    });
    return joined;
}

} // namespace detail

void generateLods(MeshData& mesh, const MeshLodSettings& settings)
{
    ILL_PROFILE_SCOPE();
    clearLods(mesh);
    std::vector<std::vector<u8>> joined(1);
    if (settings.mode == MeshLodMode::Assembly)
    {
        const std::array<const MeshData*, 1> meshes{&mesh};
        const std::array<detail::MeshPlacement, 1> placements{};
        joined = detail::findJoinedVertices(meshes, placements);
    }
    detail::generateMeshLods(mesh, settings, joined.front());
}

void generateLods(ModelData& model, const MeshLodSettings& settings)
{
    ILL_PROFILE_SCOPE();
    std::vector<std::vector<u8>> joined(model.meshes.size());
    for (MeshData& mesh : model.meshes)
    {
        clearLods(mesh);
    }
    if (settings.mode == MeshLodMode::Assembly)
    {
        std::vector<const MeshData*> meshes;
        std::vector<detail::MeshPlacement> placements;
        std::vector<bool> placed(model.meshes.size(), false);
        const std::vector<Mat4> matrices = model.worldMatrices();
        for (usize n = 0; n < model.nodes.size(); ++n)
        {
            const i32 mesh = model.nodes[n].mesh;
            if (mesh >= 0 && static_cast<usize>(mesh) < model.meshes.size())
            {
                placements.push_back({static_cast<u32>(mesh), matrices[n]});
                placed[static_cast<usize>(mesh)] = true;
            }
        }
        for (usize m = 0; m < model.meshes.size(); ++m)
        {
            meshes.push_back(&model.meshes[m]);
            if (!placed[m])
            {
                placements.push_back({static_cast<u32>(m), Mat4(1.0f)});
            }
        }
        joined = detail::findJoinedVertices(meshes, placements);
    }
    for (usize m = 0; m < model.meshes.size(); ++m)
    {
        detail::generateMeshLods(model.meshes[m], settings, joined[m]);
    }
}

} // namespace illusion
