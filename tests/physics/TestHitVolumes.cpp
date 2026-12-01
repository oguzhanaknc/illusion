// Skeletal hit volumes: resolving HitVolumes against a skeleton, raycasts that report the body part on a
// posed and a moving skeleton, query bodies that nothing collides with, the hand-over to the ragdoll and
// back, removal with the Entity or Component, no allocation while posing and fixed-step determinism.

#include "TestSupport.hpp"
#include "physics/PhysicsTestSupport.hpp"

#include <illusion/assets/Animation.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/physics/HitVolumes.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/physics/Ragdoll.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kHitLayer = 3;
constexpr u32 kHitMask = 1u << kHitLayer;

// A figure standing at the origin: "hips" 0.92 m up, "spine" and "head" above it (the head at 1.47 m), and
// two legs of "thigh", "shin" and "foot".
Skeleton figure()
{
    struct Joint
    {
        std::string_view name;
        i32 parent;
        Vec3 translation;
    };
    const Joint joints[] = {
        {"hips", -1, Vec3(0.0f, 0.92f, 0.0f)},      {"spine", 0, Vec3(0.0f, 0.2f, 0.0f)},
        {"head", 1, Vec3(0.0f, 0.35f, 0.0f)},       {"thigh_l", 0, Vec3(0.12f, -0.04f, 0.0f)},
        {"shin_l", 3, Vec3(0.0f, -0.42f, 0.0f)},    {"foot_l", 4, Vec3(0.0f, -0.42f, 0.0f)},
        {"thigh_r", 0, Vec3(-0.12f, -0.04f, 0.0f)}, {"shin_r", 6, Vec3(0.0f, -0.42f, 0.0f)},
        {"foot_r", 7, Vec3(0.0f, -0.42f, 0.0f)},
    };
    Skeleton skeleton;
    std::vector<Vec3> model;
    for (const Joint& joint : joints)
    {
        SkeletonJoint entry;
        entry.name = joint.name;
        entry.parent = joint.parent;
        entry.translation = joint.translation;
        const Vec3 position =
            (joint.parent >= 0 ? model[static_cast<usize>(joint.parent)] : Vec3(0.0f)) + joint.translation;
        model.push_back(position);
        entry.inverseBind = glm::translate(Mat4(1.0f), -position);
        skeleton.joints.push_back(std::move(entry));
    }
    return skeleton;
}

// The model-space rest pose of @p skeleton.
std::vector<Mat4> restPose(const Skeleton& skeleton)
{
    std::vector<Mat4> joints;
    for (const SkeletonJoint& joint : skeleton.joints)
    {
        joints.push_back(glm::inverse(joint.inverseBind));
    }
    return joints;
}

RagdollProfile profile()
{
    RagdollProfile result;
    const auto part = [&](std::string_view joint, f32 radius, f32 halfHeight, Vec3 offset) {
        RagdollPart entry;
        entry.joint = joint;
        entry.radius = radius;
        entry.halfHeight = halfHeight;
        entry.offset = offset;
        result.parts.push_back(entry);
    };
    part("hips", 0.13f, 0.05f, Vec3(0.0f, 0.08f, 0.0f));
    part("spine", 0.12f, 0.08f, Vec3(0.0f, 0.15f, 0.0f));
    part("head", 0.1f, 0.0f, Vec3(0.0f, 0.1f, 0.0f));
    part("thigh_l", 0.07f, 0.14f, Vec3(0.0f, -0.21f, 0.0f));
    part("shin_l", 0.055f, 0.15f, Vec3(0.0f, -0.21f, 0.0f));
    part("thigh_r", 0.07f, 0.14f, Vec3(0.0f, -0.21f, 0.0f));
    part("shin_r", 0.055f, 0.15f, Vec3(0.0f, -0.21f, 0.0f));
    return result;
}

// Torso from the hips up, the head, legs, and a "weakpoint" sphere on the back of the spine, of metal.
HitVolumes hitVolumes()
{
    HitVolumes settings;
    settings.parts = {HitBodyPart{.joint = "hips", .part = "torso", .surface = ""},
                      HitBodyPart{.joint = "head", .part = "head", .surface = ""},
                      HitBodyPart{.joint = "thigh_l", .part = "leg", .surface = ""},
                      HitBodyPart{.joint = "thigh_r", .part = "leg", .surface = ""}};
    HitVolume weakPoint;
    weakPoint.joint = "spine";
    weakPoint.part = "weakpoint";
    weakPoint.radius = 0.08f;
    weakPoint.offset = Vec3(0.0f, 0.15f, -0.16f);
    settings.volumes.push_back(weakPoint);
    settings.layer = kHitLayer;
    return settings;
}

// A hit volume Entity at @p placement in a physics world with a ground, posed in its rest pose.
struct Scene
{
    Scene()
    {
        reflectPhysicsComponents();
        test::createGround(f.world);
    }

    Entity character(const Transform& placement)
    {
        const Entity entity = f.world.create(placement, hitVolumes());
        const ResolvedHitVolumes resolved = resolveHitVolumes(f.world.get<HitVolumes>(entity), rig, skeleton);
        REQUIRE(f.physics.startHitVolumes(entity, kHitLayer, resolved, placement.matrix(), pose));
        return entity;
    }

    // The body part a ray along +z at @p height through x = @p x hits on the hit volume layer.
    [[nodiscard]] std::optional<RaycastHit> shoot(f32 x, f32 height, u32 mask = kHitMask,
                                                  Entity ignore = kNullEntity) const
    {
        return f.physics.raycast(Vec3(x, height, -5.0f), Vec3(0.0f, 0.0f, 1.0f), 20.0f, mask, ignore);
    }

    test::PhysicsFixture f;
    Skeleton skeleton = figure();
    RagdollProfile rig = profile();
    std::vector<Mat4> pose = restPose(skeleton);
};

bool hits(const std::optional<RaycastHit>& hit, Entity entity, std::string_view part)
{
    return hit && hit->entity == entity && hit->bodyPart == BodyPart::fromName(part);
}

} // namespace

TEST_CASE("HitVolumes is reflected as a saved physics Component with its body parts and capsules")
{
    reflectPhysicsComponents();
    const ComponentRegistry& registry = ComponentRegistry::instance();
    const ComponentId id = registry.findByStableName("illusion.HitVolumes");
    REQUIRE(id != kInvalidComponentId);
    const TypeReflection* type = registry.reflection(id);
    REQUIRE(type != nullptr);
    CHECK_FALSE(type->meta.transient);
    CHECK(type->meta.docsAnchor == "manual/physics.md#hit-volumes");
    CHECK(type->field("layer")->meta.hint == FieldHint::Layer);
    CHECK(type->field("padding")->meta.unit == Unit::Meters);
    CHECK(type->field("parts") != nullptr);
    CHECK(type->field("volumes") != nullptr);
}

TEST_CASE("resolveHitVolumes hands body parts down the skeleton and adds the extra capsules")
{
    const Skeleton skeleton = figure();
    HitVolumes settings = hitVolumes();
    settings.padding = 0.02f;
    settings.parts.push_back(HitBodyPart{.joint = "wing", .part = "wing", .surface = ""});
    settings.parts.at(1).surface = "flesh";
    const ResolvedHitVolumes resolved = resolveHitVolumes(settings, profile(), skeleton);
    REQUIRE(resolved.joints.size() == skeleton.joints.size());
    CHECK(resolved.joints[1].part == BodyPart::fromName("torso")); // spine below the hips
    CHECK(resolved.joints[2].part == BodyPart::fromName("head"));
    CHECK(resolved.joints[2].surface == SurfaceType::fromName("flesh"));
    CHECK(resolved.joints[5].part == BodyPart::fromName("leg")); // foot below the thigh
    REQUIRE(resolved.shapes.size() == 8);                        // seven profile capsules and the weak point
    CHECK(resolved.shapes[0].joint == 0);
    CHECK(resolved.shapes[0].radius == doctest::Approx(0.15f));
    CHECK(resolved.shapes[7].part == BodyPart::fromName("weakpoint"));
    CHECK(resolved.shapes[7].joint == 1);

    settings.fromProfile = false;
    CHECK(resolveHitVolumes(settings, profile(), skeleton).shapes.size() == 1);
    CHECK(BodyPart::fromName("") == BodyPart{});
    CHECK_FALSE(BodyPart{}.valid());
}

TEST_CASE("raycasts report the body part of the posed skeleton's hit volumes")
{
    Scene scene;
    const Entity entity = scene.character(test::at(Vec3(0.0f, 0.0f, 0.0f)));
    scene.f.physics.update(test::kStep);
    CHECK(scene.f.physics.hasHitVolumes(entity));
    CHECK(scene.f.physics.hitVolumeCount() == 1);

    CHECK(hits(scene.shoot(0.0f, 1.57f), entity, "head"));
    CHECK(hits(scene.shoot(0.0f, 1.1f), entity, "torso"));
    CHECK(hits(scene.shoot(0.12f, 0.6f), entity, "leg"));
    const std::optional<RaycastHit> leg = scene.shoot(0.12f, 0.6f);
    REQUIRE(leg);
    CHECK(leg->point.z == doctest::Approx(-0.07f).epsilon(1e-3));
    CHECK(leg->normal.z == doctest::Approx(-1.0f).epsilon(1e-3));
    CHECK_FALSE(scene.shoot(0.5f, 1.2f).has_value()); // beside the figure

    // From the front the chest is torso; from behind, the weak point on the back of the spine comes first.
    const std::optional<RaycastHit> front = scene.f.physics.raycast(
        Vec3(0.0f, 1.27f, 5.0f), Vec3(0.0f, 0.0f, -1.0f), 20.0f, kHitMask, kNullEntity);
    CHECK(hits(front, entity, "torso"));
    const std::optional<RaycastHit> rear = scene.f.physics.raycast(
        Vec3(0.0f, 1.27f, -5.0f), Vec3(0.0f, 0.0f, 1.0f), 20.0f, kHitMask, kNullEntity);
    CHECK(hits(rear, entity, "weakpoint"));

    // Other layers do not see them, and the Entity's own queries skip them.
    CHECK_FALSE(scene.shoot(0.0f, 1.57f, ~kHitMask & ~1u).has_value());
    CHECK_FALSE(scene.shoot(0.0f, 1.57f, kHitMask, entity).has_value());
    // A plain body reports no body part.
    const std::optional<RaycastHit> ground =
        scene.f.physics.raycast(Vec3(3.0f, 1.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), 5.0f, 1u, kNullEntity);
    REQUIRE(ground);
    CHECK_FALSE(ground->bodyPart.valid());
}

TEST_CASE("hit volumes follow a moving and bending skeleton every update")
{
    Scene scene;
    Transform placement = test::at(Vec3(0.0f));
    const Entity entity = scene.character(placement);
    // Walking along +x: each update poses it 5 cm further.
    for (int i = 1; i <= 20; ++i)
    {
        placement.position.x = 0.05f * static_cast<f32>(i);
        scene.f.physics.poseHitVolumes(entity, placement.matrix(), scene.pose);
        scene.f.physics.update(test::kStep);
    }
    CHECK_FALSE(scene.shoot(0.0f, 1.57f).has_value());
    CHECK(hits(scene.shoot(1.0f, 1.57f), entity, "head"));

    // Turned to face +x, the weak point on its back faces -x.
    placement.rotation = glm::angleAxis(1.5707964f, Vec3(0.0f, 1.0f, 0.0f));
    scene.f.physics.poseHitVolumes(entity, placement.matrix(), scene.pose);
    const std::optional<RaycastHit> rear = scene.f.physics.raycast(
        Vec3(-4.0f, 1.27f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), 20.0f, kHitMask, kNullEntity);
    CHECK(hits(rear, entity, "weakpoint"));

    // The left leg raised forward: the shin is no longer where it stood.
    std::vector<Mat4> raised = scene.pose;
    const Mat4 hip = glm::translate(Mat4(1.0f), Vec3(raised[3][3])) *
                     glm::mat4_cast(glm::angleAxis(-1.5707964f, Vec3(1.0f, 0.0f, 0.0f))) *
                     glm::translate(Mat4(1.0f), -Vec3(raised[3][3]));
    for (const usize joint : {usize{3}, usize{4}, usize{5}})
    {
        raised[joint] = hip * raised[joint];
    }
    placement.rotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
    scene.f.physics.poseHitVolumes(entity, placement.matrix(), raised);
    // The thigh now points along +z at hip height: a vertical ray in front of the hips finds it.
    const std::optional<RaycastHit> thigh = scene.f.physics.raycast(
        Vec3(1.12f, 3.0f, 0.3f), Vec3(0.0f, -1.0f, 0.0f), 5.0f, kHitMask, kNullEntity);
    CHECK(hits(thigh, entity, "leg"));
    CHECK_FALSE(scene.shoot(1.12f, 0.3f).has_value()); // where the shin stood
}

TEST_CASE("nothing collides with hit volumes: bodies and characters pass through them")
{
    Scene scene;
    const Entity entity = scene.character(test::at(Vec3(0.0f)));
    const Entity ball = scene.f.world.create(test::at(Vec3(0.0f, 2.5f, 0.0f)),
                                             test::body(MotionType::Dynamic), test::sphere(0.1f));
    CharacterController controller;
    controller.radius = 0.3f;
    controller.height = 1.8f;
    const Entity walker = scene.f.world.create(test::at(Vec3(-1.5f, 0.0f, 0.0f)), controller);
    scene.f.physics.update(test::kStep);
    bool touched = false;
    for (int i = 0; i < 120; ++i)
    {
        scene.f.physics.setCharacterVelocity(walker, Vec3(1.5f, 0.0f, 0.0f));
        scene.f.physics.update(test::kStep);
        for (const ContactEvent& event : scene.f.physics.contactEvents())
        {
            touched = touched || event.a == entity || event.b == entity;
        }
    }
    CHECK_FALSE(touched);
    CHECK(scene.f.world.get<Transform>(ball).position.y ==
          doctest::Approx(0.1f).epsilon(0.02));                    // on the ground
    CHECK(scene.f.world.get<Transform>(walker).position.x > 1.0f); // walked past
}

TEST_CASE("a ragdoll takes over the hit volumes' body parts while it runs and hands them back")
{
    Scene scene;
    const Entity entity = scene.character(test::at(Vec3(0.0f)));
    scene.f.physics.update(test::kStep);
    const u32 bodies = scene.f.physics.bodyCount();

    Ragdoll ragdoll;
    ragdoll.active = true;
    ragdoll.layer = kHitLayer;
    scene.f.world.emplace<Ragdoll>(entity, ragdoll);
    REQUIRE(scene.f.physics.startRagdoll(entity, ragdoll, scene.rig, scene.skeleton, scene.pose));
    CHECK(scene.f.physics.hasHitVolumes(entity));
    // The ragdoll's parts stand where the capsules stood and answer for them.
    const std::optional<RaycastHit> head = scene.shoot(0.0f, 1.57f);
    CHECK(hits(head, entity, "head"));
    CHECK(hits(scene.shoot(0.12f, 0.6f), entity, "leg"));
    // The weak point has no ragdoll part: its ray reaches the torso part of the spine.
    const std::optional<RaycastHit> rear = scene.f.physics.raycast(
        Vec3(0.0f, 1.27f, -5.0f), Vec3(0.0f, 0.0f, 1.0f), 20.0f, kHitMask, kNullEntity);
    CHECK(hits(rear, entity, "torso"));
    CHECK(scene.f.physics.bodyCount() == bodies + 7);

    // The capsules stay out of the queries until the ragdoll ends, wherever they are posed.
    scene.f.physics.poseHitVolumes(entity, glm::translate(Mat4(1.0f), Vec3(5.0f, 0.0f, 0.0f)), scene.pose);
    CHECK_FALSE(scene.shoot(5.0f, 1.57f).has_value());
    scene.f.world.get<Ragdoll>(entity).active = false;
    scene.f.physics.update(test::kStep);
    CHECK_FALSE(scene.f.physics.hasRagdoll(entity));
    scene.f.physics.poseHitVolumes(entity, Mat4(1.0f), scene.pose);
    CHECK(hits(scene.shoot(0.0f, 1.57f), entity, "head"));
    CHECK(scene.f.physics.bodyCount() == bodies);

    // Hit volumes that start while the ragdoll runs wait for it too.
    scene.f.physics.stopHitVolumes(entity);
    scene.f.world.get<Ragdoll>(entity).active = true;
    REQUIRE(scene.f.physics.startRagdoll(entity, ragdoll, scene.rig, scene.skeleton, scene.pose));
    const std::optional<RaycastHit> unlabelled = scene.shoot(0.0f, 1.57f);
    REQUIRE(unlabelled);
    CHECK_FALSE(unlabelled->bodyPart.valid());
    const ResolvedHitVolumes resolved = resolveHitVolumes(hitVolumes(), scene.rig, scene.skeleton);
    REQUIRE(scene.f.physics.startHitVolumes(entity, kHitLayer, resolved, Mat4(1.0f), scene.pose));
    CHECK(hits(scene.shoot(0.0f, 1.57f), entity, "head"));
}

TEST_CASE("hit volumes go with their Entity, their Component, Inactive and rebuild()")
{
    Scene scene;
    const Entity first = scene.character(test::at(Vec3(0.0f)));
    const Entity second = scene.character(test::at(Vec3(2.0f, 0.0f, 0.0f)));
    const Entity third = scene.character(test::at(Vec3(4.0f, 0.0f, 0.0f)));
    const Entity fourth = scene.character(test::at(Vec3(6.0f, 0.0f, 0.0f)));
    scene.f.physics.update(test::kStep);
    CHECK(scene.f.physics.hitVolumeCount() == 4);

    scene.f.world.destroy(first);
    scene.f.world.remove<HitVolumes>(second);
    scene.f.world.emplace<Inactive>(third);
    scene.f.physics.rebuild(fourth);
    scene.f.physics.update(test::kStep);
    CHECK(scene.f.physics.hitVolumeCount() == 0);
    CHECK_FALSE(scene.shoot(6.0f, 1.57f).has_value());

    // Started again, the moved records still answer for the right Entity.
    const Entity fifth = scene.character(test::at(Vec3(8.0f, 0.0f, 0.0f)));
    const Entity sixth = scene.character(test::at(Vec3(10.0f, 0.0f, 0.0f)));
    scene.f.physics.stopHitVolumes(fifth);
    CHECK(hits(scene.shoot(10.0f, 1.57f), sixth, "head"));
    CHECK_FALSE(
        scene.f.physics.startHitVolumes(sixth, kHitLayer, ResolvedHitVolumes{}, Mat4(1.0f), scene.pose));
}

TEST_CASE("posing hit volumes allocates nothing and repeats exactly with fixed steps")
{
    const auto run = [] {
        Scene scene;
        std::vector<Entity> characters;
        for (int i = 0; i < 4; ++i)
        {
            characters.push_back(scene.character(test::at(Vec3(2.0f * static_cast<f32>(i), 0.0f, 0.0f))));
        }
        scene.f.physics.update(test::kStep);
        std::vector<f32> results;
        for (int step = 0; step < 30; ++step)
        {
            const f32 time = static_cast<f32>(step) * static_cast<f32>(test::kStep);
            {
                test::ScopedAllocationCounter allocations;
                for (usize i = 0; i < characters.size(); ++i)
                {
                    const Mat4 placement = glm::translate(Mat4(1.0f), Vec3(2.0f * static_cast<f32>(i) +
                                                                               0.3f * std::sin(3.0f * time),
                                                                           0.0f, 0.0f)) *
                                           glm::mat4_cast(glm::angleAxis(time, Vec3(0.0f, 1.0f, 0.0f)));
                    scene.f.physics.poseHitVolumes(characters[i], placement, scene.pose);
                }
                CHECK(allocations.count() == 0);
            }
            scene.f.physics.update(test::kStep);
            const std::optional<RaycastHit> hit = scene.shoot(0.05f, 1.2f);
            results.push_back(hit ? hit->point.z : 99.0f);
        }
        return results;
    };
    const std::vector<f32> first = run();
    const std::vector<f32> second = run();
    REQUIRE(first.size() == second.size());
    CHECK(std::memcmp(first.data(), second.data(), first.size() * sizeof(f32)) == 0);
}
