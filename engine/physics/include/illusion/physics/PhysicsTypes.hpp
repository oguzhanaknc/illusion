#pragma once

/// @file
/// Plain results of physics queries and events, shared by PhysicsWorld and PhysicsService.

#include <illusion/core/Base.hpp>
#include <illusion/core/Hash.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/core/SurfaceType.hpp>
#include <illusion/ecs/Entity.hpp>

#include <string_view>

namespace illusion
{

/// A body part of a character ("head", "torso", "weakpoint"), named on its HitVolumes and reported by
/// queries that hit them; compared by the hash of its name, the default value is "no body part".
struct BodyPart
{
    u64 id = 0; ///< fnv1a64() of the name; 0 for none.

    /// The body part named @p name (case-sensitive); none for an empty name.
    [[nodiscard]] static constexpr BodyPart fromName(std::string_view name) noexcept
    {
        if (name.empty())
        {
            return {};
        }
        const u64 hash = fnv1a64(name);
        return BodyPart{hash != 0 ? hash : 1};
    }

    /// True for a named body part.
    [[nodiscard]] constexpr bool valid() const noexcept { return id != 0; }

    /// Body parts are equal when their names are.
    friend constexpr bool operator==(const BodyPart&, const BodyPart&) noexcept = default;
};

/// Kind of contact event.
enum class ContactEventType : u8
{
    Begin, ///< Two bodies started touching.
    End,   ///< Two bodies stopped touching.
};

/// A change in contact between two bodies, reported by PhysicsWorld::contactEvents().
struct ContactEvent
{
    ContactEventType type = ContactEventType::Begin; ///< Began or ended.
    Entity a;                                        ///< First Entity (a.toBits() < b.toBits()).
    Entity b;                                        ///< Second Entity.
    bool sensor = false;                             ///< True if one of the bodies is a sensor.
    Vec3 point{0.0f};                                ///< Begin: a contact point in world space.
    Vec3 normal{0.0f};                               ///< Begin: contact normal, pointing from a to b.
    /// Begin: speed in m/s at which the bodies approached each other along the normal when they touched
    /// (0 if they were moving apart), for impact sounds and effects.
    f32 speed = 0.0f;
    SurfaceType surfaceA; ///< Surface type of @ref a (PhysicsWorld::surfaceOf()).
    SurfaceType surfaceB; ///< Surface type of @ref b.
};

/// Result of PhysicsWorld::raycast().
struct RaycastHit
{
    Entity entity;       ///< The Entity that was hit.
    Vec3 point{0.0f};    ///< Hit point in world space.
    Vec3 normal{0.0f};   ///< Surface normal at the hit point.
    f32 distance = 0.0f; ///< Distance from the ray origin.
    /// Surface type of the hit body: its hit volume's (HitVolumes.hpp), else PhysicsWorld::surfaceOf().
    SurfaceType surface;
    BodyPart bodyPart; ///< Body part of a hit volume or ragdoll part that was hit; none for other bodies.
};

/// Result of PhysicsWorld::shapeCast().
struct ShapeCastHit
{
    Entity entity;       ///< The Entity that was hit.
    Vec3 point{0.0f};    ///< Contact point on the hit body in world space.
    Vec3 normal{0.0f};   ///< Contact normal, pointing from the hit body towards the cast shape.
    f32 distance = 0.0f; ///< How far the shape moved before touching (0 if it started overlapping).
    SurfaceType surface; ///< Surface type of the hit body, as in RaycastHit.
    BodyPart bodyPart;   ///< Body part of a hit volume or ragdoll part that was hit; none for other bodies.
};

} // namespace illusion
