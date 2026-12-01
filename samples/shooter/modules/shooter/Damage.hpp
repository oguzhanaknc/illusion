#pragma once

// Health and damage: plain data and pure rules. Combat.cpp applies them to the World (hit reactions, death
// into ragdoll); the tuning comes from assets:/data/enemies.json.

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>

namespace shooter
{

using illusion::f32;
using illusion::u32;

/// How much a hit counts: above @ref headHeight metres over the feet it is a head shot; elsewhere armour
/// multiplies it by @ref bodyMultiplier, or by @ref rearMultiplier from behind (vents, a back pack).
struct HitZones
{
    f32 headHeight = 1.5f;
    f32 headMultiplier = 2.0f;
    f32 bodyMultiplier = 1.0f;
    f32 rearMultiplier = 1.0f;
};

/// The health of the player or an enemy (runtime, "shooter.Health").
struct Health
{
    f32 current = 100.0f;
    f32 max = 100.0f;
    f32 regenDelay = 0.0f;     ///< Seconds after the last hit before health comes back; 0 never.
    f32 regenPerSecond = 0.0f; ///< Health per second once it comes back.
    HitZones zones{};
    illusion::Entity model{};      ///< The Animator that reacts to hits and the Ragdoll it dies into.
    illusion::Vec3 lastFrom{0.0f}; ///< Where the last hit came from, in world space.
    f32 sinceHit = 0.0f;           ///< Seconds since the last hit.
    u32 hits = 0;                  ///< Hits taken.
    u32 headHits = 0;              ///< Of which head shots.
    u32 rearHits = 0;              ///< Of which hits from behind below the head.
    f32 taken = 0.0f;              ///< Damage taken.
    bool dead = false;
};

/// What one applyDamage() did.
struct DamageResult
{
    f32 applied = 0.0f; ///< Health removed (no more than was left).
    bool killed = false;
};

/// Health from the tuning of one character: full, with its regeneration and hit zones.
[[nodiscard]] Health makeHealth(f32 max, f32 regenDelay, f32 regenPerSecond, const HitZones& zones) noexcept;

/// The damage multiplier of a hit @p height metres above the feet, @p fromBehind or not.
[[nodiscard]] f32 hitMultiplier(const HitZones& zones, f32 height, bool fromBehind = false) noexcept;

/// Removes @p amount (not negative) from a living @p health; the hit that empties it kills.
DamageResult applyDamage(Health& health, f32 amount) noexcept;

/// Advances @p seconds: health comes back at its rate once @ref Health::regenDelay passed without a hit.
void stepHealth(Health& health, f32 seconds) noexcept;

} // namespace shooter
