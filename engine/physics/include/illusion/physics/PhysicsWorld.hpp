#pragma once

/// @file
/// Rigid-body physics for a World, simulated with Jolt Physics at a fixed time step.
///
/// @code
/// illusion::PhysicsWorld physics(world, jobs);
/// world.create(illusion::Transform{}, illusion::RigidBody{}, illusion::Collider{});
/// // every frame:
/// physics.update(frameSeconds); // steps the simulation and writes Transforms of dynamic bodies
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsTypes.hpp>

#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace illusion
{

class JobSystem;
class World;
struct Ragdoll;
struct RagdollProfile;
struct ResolvedHitVolumes;
struct Skeleton;

/// A height of PhysicsWorld::createHeightField() that has no collision: the triangles touching it are left
/// out.
inline constexpr f32 kHeightFieldHole = std::numeric_limits<f32>::max();

/// Creation parameters for PhysicsWorld.
struct PhysicsWorldDesc
{
    Vec3 gravity{0.0f, -9.81f, 0.0f};  ///< Gravity in m/s².
    f64 stepSeconds = 1.0 / 60.0;      ///< Fixed simulation step.
    u32 maxStepsPerUpdate = 4;         ///< Steps per update() at most; longer frames slow the simulation.
    u32 maxBodies = 65536;             ///< Maximum number of bodies.
    u32 maxBodyPairs = 65536;          ///< Maximum number of body pairs in the broad phase.
    u32 maxContactConstraints = 16384; ///< Maximum number of contact constraints per step.
    u32 maxContactEvents = 4096;       ///< Contact events kept per update(); more are counted and dropped.
    usize tempMemoryBytes = usize{16} << 20; ///< Scratch memory for one step.
};

/// Simulates the RigidBody + Collider Entities of a World. The World must outlive the PhysicsWorld.
/// Not thread-safe: call it from one thread, outside of World queries. Simulation work runs on the
/// JobSystem.
class PhysicsWorld : NonCopyable
{
public:
    /// Creates an empty simulation for @p world. @p jobs runs the simulation work.
    PhysicsWorld(World& world, JobSystem& jobs, const PhysicsWorldDesc& desc = {});

    /// Removes every body and the PhysicsBody components.
    ~PhysicsWorld();

    /// Synchronizes bodies with the World, advances the simulation by @p deltaSeconds in fixed steps and
    /// writes the Transforms of dynamic bodies and characters, interpolated between the last two steps:
    /// - Entities with Transform, RigidBody and Collider get a body (and a PhysicsBody component);
    ///   Entities with Transform and CharacterController get a character (and a CharacterBody); Entities
    ///   with a Joint get a joint once its bodies exist (and a PhysicsJoint).
    /// - Bodies, characters and joints of destroyed Entities, of Entities that lost their components and of
    ///   Inactive Entities (Hierarchy.hpp) are removed; joints are also removed with their bodies. Inactive
    ///   Entities get them again when they become active; a joint waits while its connected Entity is
    ///   Inactive.
    /// - A ConvexHull or Mesh Collider with a mesh asset (Collider::mesh) gets its body once a
    ///   PhysicsAssetResolver has cooked the asset.
    /// - Dynamic bodies and characters get the WorldSpaceAuthority tag (removed with the body), so that
    ///   updateTransformHierarchy() lets their children follow them.
    /// - Kinematic and static bodies follow their Transforms; a dynamic body or a character whose
    ///   Transform was changed by game code is teleported there.
    void update(f64 deltaSeconds);

    /// Recreates the body, character and joint of @p entity on the next update(), applying changes to
    /// its RigidBody, Collider, CharacterController and Joint (and the Transform's scale). Joints
    /// attached to a rebuilt body are recreated too.
    void rebuild(Entity entity);

    /// Number of bodies (characters count one each).
    [[nodiscard]] u32 bodyCount() const noexcept;

    /// Number of characters.
    [[nodiscard]] u32 characterCount() const noexcept;

    /// Number of joints, including broken ones.
    [[nodiscard]] u32 jointCount() const noexcept;

    /// Number of fixed steps simulated so far.
    [[nodiscard]] u64 stepCount() const noexcept;

    /// The World whose bodies this PhysicsWorld simulates.
    [[nodiscard]] World& world() const noexcept;

    /// Sets gravity in m/s².
    void setGravity(const Vec3& gravity);

    /// Current gravity.
    [[nodiscard]] Vec3 gravity() const;

    /// Enables or disables collisions between bodies on layers @p a and @p b (all pairs collide by
    /// default). Takes effect immediately.
    void setLayersCollide(u32 a, u32 b, bool collide);

    /// True if bodies on layers @p a and @p b collide.
    [[nodiscard]] bool layersCollide(u32 a, u32 b) const;

    /// @name Body control
    /// These act on the body of @p entity and do nothing (returning zero) if it has no body yet.
    /// @{

    /// Sets the linear velocity in m/s.
    void setLinearVelocity(Entity entity, const Vec3& velocity);

    /// Linear velocity in m/s.
    [[nodiscard]] Vec3 linearVelocity(Entity entity) const;

    /// Sets the angular velocity in rad/s.
    void setAngularVelocity(Entity entity, const Vec3& velocity);

    /// Angular velocity in rad/s.
    [[nodiscard]] Vec3 angularVelocity(Entity entity) const;

    /// Applies a force in N at the centre of mass during the next step.
    void addForce(Entity entity, const Vec3& force);

    /// Applies a torque in N·m during the next step.
    void addTorque(Entity entity, const Vec3& torque);

    /// Changes the velocity immediately by @p impulse / mass (impulse in N·s).
    void addImpulse(Entity entity, const Vec3& impulse);

    /// Mass in kg (0 for static and kinematic bodies).
    [[nodiscard]] f32 mass(Entity entity) const;

    /// True if the body is simulated (dynamic or kinematic bodies that are not sleeping).
    [[nodiscard]] bool isAwake(Entity entity) const;

    /// @}

    /// @name Collision geometry
    /// @{

    /// Creates triangle-mesh geometry for Collider::geometry with ColliderShape::Mesh, from @p vertices and
    /// three indices per triangle (counter-clockwise seen from the front; both sides collide). Mesh
    /// colliders only work on static and kinematic bodies. Returns an invalid handle (and logs a warning)
    /// for empty or out-of-range input.
    PhysicsMeshHandle createMesh(std::span<const Vec3> vertices, std::span<const u32> indices);

    /// Creates the convex hull of @p points for Collider::geometry with ColliderShape::ConvexHull (any motion
    /// type). Returns an invalid handle (and logs a warning) if the points are degenerate, for example
    /// all on one plane.
    PhysicsMeshHandle createConvexHull(std::span<const Vec3> points);

    /// Creates a height field for Collider::geometry with ColliderShape::HeightField: @p sampleCount² heights
    /// in metres (row-major, rows along +Z), @p spacing metres apart, the first sample at the body's origin.
    /// Each quad is split along its diagonal from (x, z) to (x + 1, z + 1); a triangle with a corner at
    /// kHeightFieldHole is left out. Static and kinematic bodies only.
    /// Returns an invalid handle (and logs a warning) for fewer than two samples per side, a wrong count or a
    /// non-positive spacing.
    PhysicsMeshHandle createHeightField(std::span<const f32> heights, u32 sampleCount, f32 spacing);

    /// Releases geometry. Bodies already using it keep it until they are rebuilt or removed.
    void destroyMesh(PhysicsMeshHandle mesh);

    /// True if @p mesh is a live handle.
    [[nodiscard]] bool isMeshValid(PhysicsMeshHandle mesh) const noexcept;

    /// @}

    /// @name Characters
    /// These act on the CharacterController of @p entity and do nothing (returning zero) if it has no
    /// character yet.
    /// @{

    /// Sets the velocity in m/s. Gravity is added while the character is in the air, and a downward
    /// velocity stops on the ground; to walk, set the horizontal part every frame, to jump, set an upward
    /// one (see isCharacterGrounded()).
    void setCharacterVelocity(Entity entity, const Vec3& velocity);

    /// Velocity in m/s.
    [[nodiscard]] Vec3 characterVelocity(Entity entity) const;

    /// True if the character stands on walkable ground.
    [[nodiscard]] bool isCharacterGrounded(Entity entity) const;

    /// @}

    /// @name Joints
    /// @{

    /// Current hinge angle in radians, slider position in m or distance between the anchors in m, relative
    /// to the pose when the joint was created (Distance: absolute). 0 for other joints and Entities
    /// without a joint.
    [[nodiscard]] f32 jointPosition(Entity entity) const;

    /// Entities whose Joint broke during the last update() (see Joint::breakForce), sorted.
    [[nodiscard]] std::span<const Entity> brokenJoints() const noexcept;

    /// @}

    /// @name Ragdolls
    /// Ragdolls of skinned characters (docs/adr/0061-sockets-ik-and-ragdolls.md), started by the host when
    /// Ragdoll::active turns true (GameSession does this). update() removes the ragdoll of an Entity that is
    /// destroyed, becomes Inactive, loses its Ragdoll or whose Ragdoll::active is false.
    /// @{

    /// Starts a ragdoll for @p entity: a dynamic capsule per part of @p profile whose joint @p skeleton has
    /// (parts on unknown joints are skipped), each joined to the part of its nearest ancestor joint (or the
    /// first part) by a swing-twist constraint at its joint, collisions between joined parts off, on layer
    /// Ragdoll::layer with Ragdoll::mass shared by the parts. @p joints are the world-space matrices of every
    /// joint of the pose to start from; with @p previousJoints from @p seconds earlier, the parts start with
    /// that motion. While it runs, the Entity's character (CharacterController) is taken out of the
    /// simulation. Replaces a running ragdoll. False, logging why, if no part fits the skeleton, the inputs
    /// do not match it or the body limit is reached.
    bool startRagdoll(Entity entity, const Ragdoll& settings, const RagdollProfile& profile,
                      const Skeleton& skeleton, std::span<const Mat4> joints,
                      std::span<const Mat4> previousJoints = {}, f32 seconds = 0.0f);

    /// Removes the ragdoll of @p entity and gives its character back to the simulation.
    void stopRagdoll(Entity entity);

    /// True while @p entity has a ragdoll.
    [[nodiscard]] bool hasRagdoll(Entity entity) const;

    /// Number of running ragdolls.
    [[nodiscard]] u32 ragdollCount() const noexcept;

    /// World-space matrices of every joint of @p entity's ragdoll after the last update() (interpolated
    /// between the last two steps like dynamic bodies): a joint with a part follows its body, the others keep
    /// the transform they had relative to the part of their nearest ancestor (or the first part) at the
    /// start. Empty without a ragdoll.
    [[nodiscard]] std::span<const Mat4> ragdollJoints(Entity entity) const;

    /// True while a body of @p entity's ragdoll is awake.
    [[nodiscard]] bool isRagdollAwake(Entity entity) const;

    /// @}

    /// @name Hit volumes
    /// Query-only capsules on the joints of animated characters (HitVolumes.hpp), started by the host for
    /// Entities with HitVolumes (GameSession does this). They collide with nothing and are seen only by
    /// queries whose layer mask has their layer; while the Entity's ragdoll runs they leave the queries and
    /// its parts report the same body parts. update() removes the hit volumes of an Entity that is destroyed,
    /// becomes Inactive, loses its HitVolumes or is rebuilt.
    /// @{

    /// Starts the hit volumes of @p entity: one query body of the capsules of @p volumes on layer
    /// HitVolumes::layer, placed at @p placement (the Entity's world matrix) times the model-space @p joints.
    /// Replaces running hit volumes. False, logging why, without capsules, with joints that do not match them
    /// or when the body limit is reached.
    bool startHitVolumes(Entity entity, u32 layer, const ResolvedHitVolumes& volumes, const Mat4& placement,
                         std::span<const Mat4> joints);

    /// Moves the hit volumes of @p entity to @p placement times the model-space @p joints (as many as its
    /// skeleton has). Does not allocate.
    void poseHitVolumes(Entity entity, const Mat4& placement, std::span<const Mat4> joints);

    /// Removes the hit volumes of @p entity.
    void stopHitVolumes(Entity entity);

    /// True while @p entity has hit volumes.
    [[nodiscard]] bool hasHitVolumes(Entity entity) const;

    /// Number of Entities with hit volumes.
    [[nodiscard]] u32 hitVolumeCount() const noexcept;

    /// @}

    /// Casts a ray from @p origin along @p direction (need not be normalized) up to @p maxDistance and
    /// returns the closest hit on a body whose layer is in @p layerMask (bit i = layer i). Sensors and
    /// the bodies of @p ignore (its body, character, ragdoll and hit volumes) are skipped.
    [[nodiscard]] std::optional<RaycastHit> raycast(const Vec3& origin, const Vec3& direction,
                                                    f32 maxDistance, u32 layerMask = 0xFFFFFFFFu,
                                                    Entity ignore = kNullEntity) const;

    /// Moves @p shape (any shape except Mesh; Collider::offset and rotation apply) from @p position with
    /// @p rotation along @p direction (need not be normalized) up to @p maxDistance and returns the first
    /// body it touches whose layer is in @p layerMask. Sensors and the bodies of @p ignore are skipped.
    [[nodiscard]] std::optional<ShapeCastHit> shapeCast(const Collider& shape, const Vec3& position,
                                                        const Quat& rotation, const Vec3& direction,
                                                        f32 maxDistance, u32 layerMask = 0xFFFFFFFFu,
                                                        Entity ignore = kNullEntity) const;

    /// Like the shapeCast() above with @p shape scaled by @p scale, as a body with that Transform scale
    /// would scale it (offset included; spheres and capsules need a uniform scale). A scale other than one
    /// builds the shape for this call, so prefer the unscaled overload in per-frame code.
    [[nodiscard]] std::optional<ShapeCastHit> shapeCast(const Collider& shape, const Vec3& position,
                                                        const Quat& rotation, const Vec3& scale,
                                                        const Vec3& direction, f32 maxDistance,
                                                        u32 layerMask = 0xFFFFFFFFu,
                                                        Entity ignore = kNullEntity) const;

    /// Replaces @p out with the Entities whose bodies overlap @p shape (any shape except Mesh) placed at
    /// @p position with @p rotation, sorted, each once. Sensors, bodies outside @p layerMask and the body
    /// of @p ignore are skipped. Returns the count. Reuse @p out to avoid allocations.
    u32 overlap(const Collider& shape, const Vec3& position, const Quat& rotation, std::vector<Entity>& out,
                u32 layerMask = 0xFFFFFFFFu, Entity ignore = kNullEntity) const;

    /// The surface type of @p entity's body: its Collider::surface, else the surface of its MeshRenderer's
    /// material (Collider::materialSurface); none for Entities without a Collider.
    [[nodiscard]] SurfaceType surfaceOf(Entity entity) const;

    /// Contact events of the last update(), sorted by type and entities.
    [[nodiscard]] std::span<const ContactEvent> contactEvents() const noexcept;

    /// Contact events dropped in the last update() because PhysicsWorldDesc::maxContactEvents was
    /// reached.
    [[nodiscard]] u32 droppedContactEvents() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
