#pragma once

// Conversions shared by the model importers (glTF, FBX): skin weights, vertex colours, clip names, the source
// skeleton of a clip and joint bounds.

#include <illusion/assets/Animation.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace illusion::detail
{

/// One joint moving a vertex, before the four largest are kept.
struct Influence
{
    f32 weight = 0.0f; ///< Weight, not normalised.
    u32 joint = 0;     ///< Joint index in the Skeleton.
};

/// The four largest of @p influences (sorted in place: largest first, equal weights by joint index) as
/// unorm16 weights summing to exactly 65535; a vertex without positive weights follows joint 0.
[[nodiscard]] SkinVertex packInfluences(std::span<Influence> influences);

/// @p color, clamped to [0, 1], as RGBA8 with red in the lowest byte (MeshData::colors).
[[nodiscard]] u32 packColor(const Vec4& color) noexcept;

/// A clip name from @p base (control characters replaced) that `#animation/<name>` accepts and no clip of
/// @p earlier has: "animation<index>" for an empty base, ".2", ".3", ... appended on clashes.
[[nodiscard]] std::string uniqueClipName(std::string base, usize index,
                                         const std::vector<AnimationClip>& earlier);

/// The skin of @p skins whose joint names the channels of @p clip hit most (the lowest index on ties), or -1.
[[nodiscard]] i32 sourceSkeleton(const AnimationClip& clip, const std::vector<Skeleton>& skins);

/// Sets MeshData::jointBounds of the skinned @p mesh for a skeleton of @p jointCount joints.
void computeJointBounds(MeshData& mesh, usize jointCount);

/// The directory part of @p virtualPath, with its trailing slash.
[[nodiscard]] std::string directoryOf(std::string_view virtualPath);

} // namespace illusion::detail
