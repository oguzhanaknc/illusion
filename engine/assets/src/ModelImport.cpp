#include "ModelImport.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string_view>
#include <unordered_set>

namespace illusion::detail
{

SkinVertex packInfluences(std::span<Influence> influences)
{
    // Largest first; equal weights by joint index, so the result does not depend on attribute order.
    // An insertion sort: std::sort over small arrays trips GCC's -Warray-bounds at -O3.
    for (usize i = 1; i < influences.size(); ++i)
    {
        const Influence key = influences[i];
        usize j = i;
        while (j > 0 && (key.weight != influences[j - 1].weight ? key.weight > influences[j - 1].weight
                                                                : key.joint < influences[j - 1].joint))
        {
            influences[j] = influences[j - 1];
            --j;
        }
        influences[j] = key;
    }
    const std::span<const Influence> kept =
        influences.first(std::min<usize>(influences.size(), kMaxJointInfluences));

    SkinVertex vertex;
    f32 sum = 0.0f;
    for (const Influence& influence : kept)
    {
        sum += influence.weight;
    }
    if (kept.empty() || !(sum > 0.0f))
    {
        vertex.weights[0] = 65535;
        return vertex;
    }
    std::array<i32, kMaxJointInfluences> quantized{};
    i32 total = 0;
    for (usize i = 0; i < kept.size(); ++i)
    {
        quantized.at(i) = static_cast<i32>(std::lround(kept[i].weight / sum * 65535.0f));
        total += quantized.at(i);
    }
    quantized[0] += 65535 - total;
    std::array<usize, kMaxJointInfluences> order{0, 1, 2, 3};
    std::stable_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(kept.size()),
                     [&](usize a, usize b) { return quantized.at(a) > quantized.at(b); });
    for (usize i = 0; i < kept.size(); ++i)
    {
        vertex.joints.at(i) = static_cast<u16>(kept[order.at(i)].joint);
        vertex.weights.at(i) = static_cast<u16>(quantized.at(order.at(i)));
    }
    return vertex;
}

u32 packColor(const Vec4& color) noexcept
{
    u32 packed = 0;
    for (glm::length_t i = 0; i < 4; ++i)
    {
        const f32 channel = std::isnan(color[i]) ? 0.0f : std::clamp(color[i], 0.0f, 1.0f);
        packed |= static_cast<u32>(std::lround(channel * 255.0f)) << (8 * i);
    }
    return packed;
}

std::string uniqueClipName(std::string base, usize index, const std::vector<AnimationClip>& earlier)
{
    std::replace_if(
        base.begin(), base.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; }, '_');
    if (base.empty())
    {
        base = std::format("animation{}", index);
    }
    const auto taken = [&](const std::string& name) {
        return std::any_of(earlier.begin(), earlier.end(),
                           [&](const AnimationClip& clip) { return clip.name == name; });
    };
    std::string name = base;
    for (u32 suffix = 2; taken(name); ++suffix)
    {
        name = std::format("{}.{}", base, suffix);
    }
    return name;
}

i32 sourceSkeleton(const AnimationClip& clip, const std::vector<Skeleton>& skins)
{
    i32 best = -1;
    usize bestHits = 0;
    for (usize s = 0; s < skins.size(); ++s)
    {
        std::unordered_set<std::string_view> names;
        for (const SkeletonJoint& joint : skins[s].joints)
        {
            names.insert(joint.name);
        }
        const auto hits = static_cast<usize>(
            std::count_if(clip.channels.begin(), clip.channels.end(),
                          [&](const AnimationChannel& channel) { return names.contains(channel.joint); }));
        if (hits > bestHits)
        {
            best = static_cast<i32>(s);
            bestHits = hits;
        }
    }
    return best;
}

void computeJointBounds(MeshData& mesh, usize jointCount)
{
    mesh.jointBounds.assign(jointCount, Aabb{});
    for (usize v = 0; v < mesh.skin.size(); ++v)
    {
        const SkinVertex& influences = mesh.skin[v];
        for (u32 i = 0; i < kMaxJointInfluences; ++i)
        {
            if (influences.weights.at(i) > 0)
            {
                mesh.jointBounds.at(influences.joints.at(i)).expand(mesh.vertices[v].position);
            }
        }
    }
}

std::string directoryOf(std::string_view virtualPath)
{
    const usize slash = virtualPath.rfind('/');
    return std::string(slash == std::string_view::npos ? virtualPath : virtualPath.substr(0, slash + 1));
}

} // namespace illusion::detail
