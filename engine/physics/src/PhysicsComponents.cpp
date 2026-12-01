#include <illusion/ecs/StructRegistry.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/HitVolumes.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/Ragdoll.hpp>

namespace illusion
{
namespace
{

constexpr std::string_view kRigidBodyRequires[] = {"illusion.Transform", "illusion.Collider"};
constexpr std::string_view kRequiresTransform[] = {"illusion.Transform"};
constexpr std::string_view kRequiresAnimator[] = {"illusion.Animator"};
constexpr f64 kMaxLayer = static_cast<f64>(kMaxPhysicsLayers - 1);

} // namespace

void reflectPhysicsComponents(ComponentRegistry& registry)
{
    reflect<RigidBody>("illusion.RigidBody", 1, registry)
        .meta({.displayName = "Rigid body",
               .category = "Physics",
               .icon = "weight",
               .description = "Physical properties of a body simulated by the PhysicsWorld.",
               .docsAnchor = "manual/physics.md#bodies",
               .requiredComponents = kRigidBodyRequires})
        .field("motionType", &RigidBody::motionType)
        .field("mass", &RigidBody::mass,
               {.description = "Mass; 0 computes it from the collider volume (1000 kg/m³).",
                .unit = Unit::Kilograms,
                .min = 0.0})
        .field("friction", &RigidBody::friction, {.min = 0.0, .softMax = 1.0})
        .field("restitution", &RigidBody::restitution, {.min = 0.0, .max = 1.0, .hint = FieldHint::Slider})
        .field("linearDamping", &RigidBody::linearDamping, {.min = 0.0, .advanced = true})
        .field("angularDamping", &RigidBody::angularDamping, {.min = 0.0, .advanced = true})
        .field("gravityFactor", &RigidBody::gravityFactor)
        .field("layer", &RigidBody::layer, {.min = 0.0, .max = kMaxLayer, .hint = FieldHint::Layer})
        .field("sensor", &RigidBody::sensor)
        .field("allowSleeping", &RigidBody::allowSleeping, {.advanced = true})
        .field("continuousCollision", &RigidBody::continuousCollision, {.advanced = true});
    reflect<Collider>("illusion.Collider", 1, registry)
        .meta({.displayName = "Collider",
               .category = "Physics",
               .icon = "select_all",
               .description = "Collision shape of a body, relative to the Entity's Transform.",
               .docsAnchor = "manual/physics.md#colliders",
               .requiredComponents = kRequiresTransform})
        .field("shape", &Collider::shape)
        .field("halfExtents", &Collider::halfExtents, {.unit = Unit::Meters, .min = 0.0})
        .field("radius", &Collider::radius, {.unit = Unit::Meters, .min = 0.0})
        .field("halfHeight", &Collider::halfHeight, {.unit = Unit::Meters, .min = 0.0})
        .field("offset", &Collider::offset, {.unit = Unit::Meters})
        .field("rotation", &Collider::rotation)
        .field("mesh", &Collider::mesh,
               {.description = "ConvexHull, Mesh: the mesh asset the shape is built from.",
                .assetKind = AssetKind::Mesh})
        .field("meshIndex", &Collider::meshIndex,
               {.description = "Mesh of the model when the asset is a model file.", .advanced = true})
        .field("surface", &Collider::surface,
               {.description = "Surface type (footsteps, impacts); empty takes the material's."});
    reflect<CharacterController>("illusion.CharacterController", 1, registry)
        .meta({.displayName = "Character controller",
               .category = "Physics",
               .icon = "directions_walk",
               .description = "An upright capsule moved by game code that walks up steps and slopes.",
               .docsAnchor = "manual/physics.md#characters",
               .requiredComponents = kRequiresTransform})
        .field("radius", &CharacterController::radius, {.unit = Unit::Meters, .min = 0.0})
        .field("height", &CharacterController::height, {.unit = Unit::Meters, .min = 0.0})
        .field("maxSlope", &CharacterController::maxSlope,
               {.unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 1.5708,
                .hint = FieldHint::Angle})
        .field("stepHeight", &CharacterController::stepHeight, {.unit = Unit::Meters, .min = 0.0})
        .field("mass", &CharacterController::mass, {.unit = Unit::Kilograms, .min = 0.0})
        .field("maxPushForce", &CharacterController::maxPushForce, {.unit = Unit::Newtons, .min = 0.0})
        .field("gravityFactor", &CharacterController::gravityFactor)
        .field("layer", &CharacterController::layer,
               {.min = 0.0, .max = kMaxLayer, .hint = FieldHint::Layer});
    reflect<Joint>("illusion.Joint", 1, registry)
        .meta({.displayName = "Joint",
               .category = "Physics",
               .icon = "link",
               .description = "Connects the body of the Entity to another body or to the world.",
               .docsAnchor = "manual/physics.md#joints",
               .requiredComponents = kRigidBodyRequires})
        .field("type", &Joint::type)
        .field("connected", &Joint::connected)
        .field("anchor", &Joint::anchor, {.unit = Unit::Meters})
        .field("connectedAnchor", &Joint::connectedAnchor, {.unit = Unit::Meters})
        .field("axis", &Joint::axis)
        .field("limited", &Joint::limited)
        .field("minLimit", &Joint::minLimit, {.description = "Hinge: radians; Slider and Distance: m."})
        .field("maxLimit", &Joint::maxLimit, {.description = "Hinge: radians; Slider and Distance: m."})
        .field("motorSpeed", &Joint::motorSpeed, {.description = "Hinge: rad/s; Slider: m/s."})
        .field("motorMaxForce", &Joint::motorMaxForce,
               {.description = "Hinge: N·m; Slider: N. 0 turns the motor off.", .min = 0.0})
        .field("breakForce", &Joint::breakForce,
               {.description = "Force that breaks the joint; 0 never breaks.",
                .unit = Unit::Newtons,
                .min = 0.0});
    reflect<Ragdoll>("illusion.Ragdoll", 1, registry)
        .meta({.displayName = "Ragdoll",
               .category = "Animation",
               .icon = "personal_injury",
               .description = "Turns the Entity's animated character into a physics ragdoll while active.",
               .docsAnchor = "manual/animation.md#ragdolls",
               .requiredComponents = kRequiresAnimator})
        .field("profile", &Ragdoll::profile,
               {.description = "A .ragdoll profile of shapes and limits; none makes one from the skeleton.",
                .assetKind = AssetKind::RagdollProfile})
        .field("active", &Ragdoll::active, {.description = "Simulated by physics instead of animated."})
        .field("blendSeconds", &Ragdoll::blendSeconds,
               {.description = "Time to blend between the animated and the simulated pose, both ways.",
                .unit = Unit::Seconds,
                .min = 0.0})
        .field("mass", &Ragdoll::mass,
               {.description = "Total mass, shared by the parts.", .unit = Unit::Kilograms, .min = 0.0})
        .field("layer", &Ragdoll::layer, {.min = 0.0, .max = kMaxLayer, .hint = FieldHint::Layer});

    reflectStruct<HitBodyPart>("illusion.HitBodyPart", 1, registry.structs())
        .meta({.displayName = "Body part", .docsAnchor = "manual/physics.md#hit-volumes"})
        .field("joint", &HitBodyPart::joint,
               {.description = "A joint; the joints below it share its body part."})
        .field("part", &HitBodyPart::part, {.description = "Body part reported by queries (head, torso)."})
        .field("surface", &HitBodyPart::surface,
               {.description = "Surface type reported by queries; empty takes the Entity's."});
    reflectStruct<HitVolume>("illusion.HitVolume", 1, registry.structs())
        .meta({.displayName = "Hit volume", .docsAnchor = "manual/physics.md#hit-volumes"})
        .field("joint", &HitVolume::joint, {.description = "The joint the capsule moves with."})
        .field("part", &HitVolume::part, {.description = "Body part; empty takes the joint's."})
        .field("radius", &HitVolume::radius, {.unit = Unit::Meters, .min = 0.0})
        .field("halfHeight", &HitVolume::halfHeight,
               {.description = "Half the cylinder length; 0 is a sphere.", .unit = Unit::Meters, .min = 0.0})
        .field("offset", &HitVolume::offset,
               {.description = "Centre in the joint's space.", .unit = Unit::Meters})
        .field("rotation", &HitVolume::rotation, {.description = "Orientation of the capsule's +y axis."});
    reflect<HitVolumes>("illusion.HitVolumes", 1, registry)
        .meta({.displayName = "Hit volumes",
               .category = "Physics",
               .icon = "ads_click",
               .description = "Query-only capsules on the joints of the Animator that report the body part "
                              "hit by raycasts.",
               .docsAnchor = "manual/physics.md#hit-volumes",
               .requiredComponents = kRequiresAnimator})
        .field("profile", &HitVolumes::profile,
               {.description =
                    "A .ragdoll profile of capsules; none takes the Ragdoll's, else one made from the "
                    "skeleton.",
                .assetKind = AssetKind::RagdollProfile})
        .field("fromProfile", &HitVolumes::fromProfile,
               {.description = "Add a capsule per part of the profile."})
        .field("padding", &HitVolumes::padding,
               {.description = "Added to the radius of the profile's capsules.", .unit = Unit::Meters})
        .field("parts", &HitVolumes::parts,
               {.description = "Body parts of joints and the joints below them."})
        .field("volumes", &HitVolumes::volumes, {.description = "Capsules added to the profile's."})
        .field("layer", &HitVolumes::layer,
               {.description = "Layer that raycast masks select the capsules by.",
                .min = 0.0,
                .max = kMaxLayer,
                .hint = FieldHint::Layer});

    reflectCharacterMovement(registry);

    reflectRuntime<PhysicsBody>("illusion.PhysicsBody", {.displayName = "Physics body"}, registry);
    reflectRuntime<CharacterBody>("illusion.CharacterBody", {.displayName = "Character body"}, registry);
    reflectRuntime<PhysicsJoint>("illusion.PhysicsJoint", {.displayName = "Physics joint"}, registry);
}

} // namespace illusion
