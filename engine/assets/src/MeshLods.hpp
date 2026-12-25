#pragma once

#include <illusion/assets/Mesh.hpp>

#include <span>
#include <vector>

// Parts of generateLods() that the mesh and the model version share (ADR 0052).

namespace illusion::detail
{

/// A mesh where a node puts it.
struct MeshPlacement
{
    u32 mesh = 0; ///< Index into the meshes.
    Mat4 matrix{1.0f};
};

/// For every vertex of every mesh, whether a submesh of another placement, or another submesh of the same
/// one, has a vertex at the same place (to a hundred-thousandth of the size of the whole).
[[nodiscard]] std::vector<std::vector<u8>> findJoinedVertices(std::span<const MeshData* const> meshes,
                                                              std::span<const MeshPlacement> placements);

/// generateLods() for one mesh. @p joined has a flag per vertex for MeshLodMode::Assembly, else it is empty.
void generateMeshLods(MeshData& mesh, const MeshLodSettings& settings, std::span<const u8> joined);

} // namespace illusion::detail
