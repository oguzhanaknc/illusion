#pragma once

// The tuning of the player's health and of the enemies, from assets:/data/enemies.json, and the pure rules of
// the enemies: which cover point a soldier takes, how one shot leaves, the mech's telegraphed volley and the
// creature's flank. Soldiers.cpp, Mechs.cpp and Creatures.cpp apply them.

#include "Damage.hpp"

#include <illusion/core/Expected.hpp>
#include <illusion/core/Math.hpp>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace shooter
{

/// Most kinds of enemy enemies.json holds.
inline constexpr u32 kMaxEnemyKinds = 8;
/// Most cover points of a level.
inline constexpr u32 kMaxCoverPoints = 32;
/// No cover point.
inline constexpr u32 kNoCover = 0xFFFFFFFFu;
/// Metres beyond its range that an enemy already in range still counts as in range, so it does not dither.
inline constexpr f32 kRangeHysteresis = 2.0f;

/// The horizontal distance between @p a and @p b.
[[nodiscard]] inline f32 flatDistance(const illusion::Vec3& a, const illusion::Vec3& b) noexcept
{
    return glm::length(illusion::Vec2(a.x - b.x, a.z - b.z));
}

/// The player's health.
struct PlayerSpec
{
    f32 health = 100.0f;
    f32 regenDelay = 5.0f;
    f32 regenPerSecond = 10.0f;
    HitZones zones{};
};

/// The weapon of an enemy: bursts (a soldier) or volleys (a mech) of hitscan shots. Angles in radians
/// (degrees in the file).
struct EnemyWeaponSpec
{
    f32 damage = 10.0f;
    f32 interval = 0.15f; ///< Seconds between the shots of a burst.
    u32 burst = 3;
    f32 spread = 0.02f; ///< Cone half angle.
    f32 range = 60.0f;  ///< Metres.
    /// From standing up out of cover to the first shot; a mech's telegraph before its volley.
    f32 aimSeconds = 0.4f;
    f32 aimHeight = 1.3f; ///< Height above the target's feet it aims at, in metres.
};

/// Where an enemy may take cover: a cover point within @ref radius metres of it, at least @ref minDistance
/// from the threat, whose facing is within @ref maxAngle of the threat.
struct CoverSpec
{
    f32 radius = 15.0f;
    f32 minDistance = 6.0f;
    f32 maxAngle = 1.0471976f;
};

/// What a mech does besides shooting: how close it advances, how long it recovers after a volley, how much
/// damage staggers it and how long its death sequence lasts.
struct MechSpec
{
    f32 range = 14.0f;          ///< It advances until its target is this close, in metres.
    f32 recoverSeconds = 1.5f;  ///< After a volley, before the next.
    f32 staggerDamage = 120.0f; ///< Damage taken since the last stagger that staggers it.
    f32 staggerSeconds = 1.2f;
    f32 deathSeconds = 2.5f; ///< From the killing hit to the wreck.
};

/// The melee attack of a creature: it circles to a flank, closes in and lunges. Angles in radians (degrees in
/// the file).
struct MeleeSpec
{
    f32 damage = 25.0f;
    f32 reach = 1.6f;            ///< The bite lands within this distance of the target, in metres.
    f32 lungeRange = 4.0f;       ///< It lunges from this distance.
    f32 lungeSpeed = 11.0f;      ///< m/s of the leap.
    f32 windupSeconds = 0.35f;   ///< The crouch before the leap.
    f32 lungeSeconds = 0.4f;     ///< The leap.
    f32 recoverSeconds = 0.9f;   ///< After the leap, before it moves again.
    f32 flankRadius = 6.0f;      ///< Distance of the flank point from the target, in metres.
    f32 flankAngle = 1.0471976f; ///< Angle of the flank point from the line between the target and it.
};

/// Which code runs an enemy and which blocks of its entry it needs: a soldier ("cover", "weapon"), a mech
/// ("weapon", "mech") or a creature ("melee").
enum class EnemyBrain : illusion::u8
{
    Soldier,
    Mech,
    Creature,
};

/// The tuning of one kind of enemy; the entities tagged with its name are of that kind.
struct EnemySpec
{
    std::array<char, 16> name{}; ///< Zero-terminated.
    EnemyBrain brain = EnemyBrain::Soldier;
    f32 health = 100.0f;
    HitZones zones{};
    f32 walkSpeed = 1.8f;       ///< m/s while patrolling.
    f32 runSpeed = 4.5f;        ///< m/s while chasing and taking cover.
    f32 turnRate = 6.0f;        ///< rad/s it turns to face its target while it stands.
    f32 reactionSeconds = 0.3f; ///< A hit staggers it this long: it does not fire.
    CoverSpec cover{};
    EnemyWeaponSpec weapon{};
    MechSpec mech{};
    MeleeSpec melee{};

    [[nodiscard]] std::string_view label() const noexcept { return name.data(); }
};

/// The data of enemies.json (runtime, "shooter.Roster").
struct Roster
{
    PlayerSpec player{};
    u32 count = 0;
    std::array<EnemySpec, kMaxEnemyKinds> enemies{};
};

/// Reads an enemies.json document; the error names the JSON path of the problem.
[[nodiscard]] illusion::Expected<Roster, std::string> parseEnemies(std::string_view json);

/// A cover point of the level: its +z axis (@ref facing, horizontal and normalized) points at what it hides
/// behind.
struct CoverPoint
{
    illusion::Vec3 position{0.0f};
    illusion::Vec3 facing{0.0f, 0.0f, 1.0f};
};

/// The cover point an enemy at @p from takes against a threat at @p threat: the nearest of @p points that
/// @p spec allows and that @p taken (bit i: point i) does not hold; none when none fits.
[[nodiscard]] std::optional<u32> chooseCover(std::span<const CoverPoint> points, illusion::u64 taken,
                                             const illusion::Vec3& from, const illusion::Vec3& threat,
                                             const CoverSpec& spec) noexcept;

/// True if @p distance is within @p range, or within @p range plus kRangeHysteresis for an enemy that
/// @p wasWithin it.
[[nodiscard]] bool withinRange(f32 distance, f32 range, bool wasWithin) noexcept;

/// What a mech's volley is doing.
enum class VolleyPhase : illusion::u8
{
    Idle,
    Telegraph, ///< Braced with its cannons raised: the player sees it coming.
    Firing,
    Recover,
};

/// A mech's volley: a telegraph, then the shots of its weapon's burst at the point it locked when the
/// telegraph began, then a recovery.
struct Volley
{
    VolleyPhase phase = VolleyPhase::Idle;
    f32 left = 0.0f;               ///< Seconds left of the telegraph or the recovery.
    f32 cooldown = 0.0f;           ///< Seconds until the next shot while firing.
    u32 shotsLeft = 0;             ///< Shots still to fire.
    illusion::Vec3 aimPoint{0.0f}; ///< Locked when the telegraph began.
};

/// Starts the telegraph of a volley of @p spec at @p aimPoint.
void startVolley(const EnemySpec& spec, Volley& volley, const illusion::Vec3& aimPoint) noexcept;

/// Advances @p volley by @p seconds and returns how many shots leave in that time; it is Idle again once the
/// recovery ended.
u32 stepVolley(const EnemySpec& spec, Volley& volley, f32 seconds) noexcept;

/// The point a creature at @p from circles to before it closes in on @p target: on the navmesh's plane at
/// MeleeSpec::flankRadius from the target, MeleeSpec::flankAngle from the line between them, turned
/// from +x towards +z for @p side > 0 and the other way otherwise; none when it is already within
/// MeleeSpec::lungeRange.
[[nodiscard]] std::optional<illusion::Vec3> flankPoint(const MeleeSpec& spec, const illusion::Vec3& from,
                                                       const illusion::Vec3& target, f32 side) noexcept;

} // namespace shooter
