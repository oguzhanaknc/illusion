#pragma once

/// @file
/// Skeletal hit volumes (docs/content/en/manual/physics.md#hit-volumes): capsules on the joints of an
/// animated character that queries see but nothing collides with. They follow the pose every update while the
/// character's ragdoll is off; while it is on, its parts answer queries with the same body parts. A query
/// that hits one reports the Entity and the volume's body part (RaycastHit::bodyPart).

#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/core/SurfaceType.hpp>
#include <illusion/physics/PhysicsTypes.hpp>

#include <string>
#include <vector>

namespace illusion
{

struct RagdollProfile;
struct Skeleton;

/// Names the body part and surface of a joint and of the joints below it, down to the next labelled one.
struct HitBodyPart
{
    std::string joint;   ///< A joint of the skeleton, or a rig bone name.
    std::string part;    ///< Body part reported by queries ("head", "torso", "weakpoint").
    std::string surface; ///< Surface type reported by queries; empty takes the Entity's.
};

/// An extra capsule of HitVolumes on a joint, for a part the ragdoll profile does not have (a weak point).
struct HitVolume
{
    std::string joint;                     ///< The joint it moves with.
    std::string part;                      ///< Body part; empty takes the joint's (HitVolumes::parts).
    f32 radius = 0.1f;                     ///< Capsule radius in metres.
    f32 halfHeight = 0.0f;                 ///< Half the capsule's cylinder length in metres; 0 is a sphere.
    Vec3 offset{0.0f};                     ///< Capsule centre in the joint's space, in metres.
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f}; ///< Capsule orientation (axis +y) in the joint's space.
};

/// Query-only capsules on the joints of the Entity's Animator, for hitscan weapons that need the body part
/// that was hit. Saved.
struct HitVolumes
{
    /// A `.ragdoll` profile whose parts are the capsules; none takes the Entity's Ragdoll profile, else one
    /// made from the skeleton (makeRagdollProfile()).
    AssetRef profile;
    bool fromProfile = true;        ///< Add a capsule per part of the profile.
    f32 padding = 0.0f;             ///< Metres added to the radius of the profile's capsules.
    std::vector<HitBodyPart> parts; ///< Body parts of joints; a joint takes the nearest labelled ancestor's.
    std::vector<HitVolume> volumes; ///< Capsules added to the profile's.
    u32 layer = 0; ///< Query layer in [0, kMaxPhysicsLayers): the bit of raycast layer masks.
};

/// One capsule of ResolvedHitVolumes.
struct HitVolumeShape
{
    u32 joint = 0;                         ///< Joint index in the skeleton.
    BodyPart part;                         ///< Reported body part.
    SurfaceType surface;                   ///< Reported surface type; none takes the Entity's.
    f32 radius = 0.1f;                     ///< Capsule radius in metres.
    f32 halfHeight = 0.0f;                 ///< Half the cylinder length in metres.
    Vec3 offset{0.0f};                     ///< Centre in the joint's space.
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f}; ///< Orientation (axis +y) in the joint's space.
};

/// Body part and surface of one joint (what a ragdoll part on it reports).
struct HitJointPart
{
    BodyPart part;       ///< Reported body part; none outside every labelled joint.
    SurfaceType surface; ///< Reported surface type; none takes the Entity's.
};

/// HitVolumes resolved against a skeleton, as PhysicsWorld::startHitVolumes() takes them.
struct ResolvedHitVolumes
{
    std::vector<HitVolumeShape> shapes; ///< The capsules, profile parts first, joints in skeleton order.
    std::vector<HitJointPart> joints;   ///< Per skeleton joint.
};

/// Resolves @p settings against @p skeleton: the capsules of @p profile (when HitVolumes::fromProfile) and
/// HitVolumes::volumes on joints the skeleton has, each with the body part and surface of its joint. Parts
/// and volumes on unknown joints are skipped and logged once here.
[[nodiscard]] ResolvedHitVolumes resolveHitVolumes(const HitVolumes& settings, const RagdollProfile& profile,
                                                   const Skeleton& skeleton);

} // namespace illusion
