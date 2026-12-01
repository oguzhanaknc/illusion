#include <illusion/assets/Animation.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/physics/HitVolumes.hpp>
#include <illusion/physics/Ragdoll.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace illusion
{
namespace
{

// A joint of that name, else the joint with that rig bone (ADR 0065), as ragdoll parts are found.
i32 findJoint(const Skeleton& skeleton, std::string_view name)
{
    const auto found = std::ranges::find(skeleton.joints, name, &SkeletonJoint::name);
    if (found != skeleton.joints.end())
    {
        return static_cast<i32>(found - skeleton.joints.begin());
    }
    const i32 bone = skeleton.rig.find(name);
    return bone >= 0 && static_cast<usize>(bone) < skeleton.joints.size() ? bone : -1;
}

} // namespace

ResolvedHitVolumes resolveHitVolumes(const HitVolumes& settings, const RagdollProfile& profile,
                                     const Skeleton& skeleton)
{
    ResolvedHitVolumes resolved;
    const usize jointCount = skeleton.joints.size();
    resolved.joints.resize(jointCount);
    std::vector<bool> labelled(jointCount, false);
    for (const HitBodyPart& label : settings.parts)
    {
        const i32 joint = findJoint(skeleton, label.joint);
        if (joint < 0)
        {
            ILL_LOG_WARN("Physics",
                         "the hit volume body part on '{}' is skipped: the skeleton has no such joint",
                         label.joint);
            continue;
        }
        resolved.joints[static_cast<usize>(joint)] = HitJointPart{
            .part = BodyPart::fromName(label.part), .surface = SurfaceType::fromName(label.surface)};
        labelled[static_cast<usize>(joint)] = true;
    }
    // Parents come before their children (Skeleton), so one pass hands labels down.
    for (usize j = 0; j < jointCount; ++j)
    {
        const i32 parent = skeleton.joints[j].parent;
        if (!labelled[j] && parent >= 0 && static_cast<usize>(parent) < j)
        {
            resolved.joints[j] = resolved.joints[static_cast<usize>(parent)];
        }
    }

    const auto add = [&](u32 joint, BodyPart part, f32 radius, f32 halfHeight, const Vec3& offset,
                         const Quat& rotation) {
        const f32 length = glm::length(rotation);
        resolved.shapes.push_back(HitVolumeShape{.joint = joint,
                                                 .part = part.valid() ? part : resolved.joints[joint].part,
                                                 .surface = resolved.joints[joint].surface,
                                                 .radius = std::max(radius, 0.01f),
                                                 .halfHeight = std::max(halfHeight, 0.0f),
                                                 .offset = offset,
                                                 .rotation = length > 0.0f && std::isfinite(length)
                                                                 ? rotation / length
                                                                 : Quat{1.0f, 0.0f, 0.0f, 0.0f}});
    };
    if (settings.fromProfile)
    {
        for (const RagdollPart& part : profile.parts)
        {
            const i32 joint = findJoint(skeleton, part.joint);
            const bool taken =
                joint >= 0 && std::ranges::any_of(resolved.shapes, [joint](const HitVolumeShape& s) {
                    return s.joint == static_cast<u32>(joint);
                });
            if (joint >= 0 && !taken)
            {
                add(static_cast<u32>(joint), {}, part.radius + settings.padding, part.halfHeight, part.offset,
                    part.rotation);
            }
        }
        std::ranges::sort(resolved.shapes, {}, &HitVolumeShape::joint);
    }
    for (const HitVolume& volume : settings.volumes)
    {
        const i32 joint = findJoint(skeleton, volume.joint);
        if (joint < 0)
        {
            ILL_LOG_WARN("Physics", "the hit volume on '{}' is skipped: the skeleton has no such joint",
                         volume.joint);
            continue;
        }
        add(static_cast<u32>(joint), BodyPart::fromName(volume.part), volume.radius, volume.halfHeight,
            volume.offset, volume.rotation);
    }
    return resolved;
}

} // namespace illusion
