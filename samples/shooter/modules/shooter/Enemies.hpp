#pragma once

// The tuning of the player's health and of the enemies, from assets:/data/enemies.json, and the pure rules of
// the soldiers: which cover point to take and how one shot leaves. Soldiers.cpp applies them.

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

/// The player's health.
struct PlayerSpec
{
    f32 health = 100.0f;
    f32 regenDelay = 5.0f;
    f32 regenPerSecond = 10.0f;
    HitZones zones{};
};

/// The weapon of an enemy: bursts of hitscan shots. Angles in radians (degrees in the file).
struct EnemyWeaponSpec
{
    f32 damage = 10.0f;
    f32 interval = 0.15f; ///< Seconds between the shots of a burst.
    u32 burst = 3;
    f32 spread = 0.02f;    ///< Cone half angle.
    f32 range = 60.0f;     ///< Metres.
    f32 aimSeconds = 0.4f; ///< From standing up out of cover to the first shot.
    f32 aimHeight = 1.3f;  ///< Height above the target's feet it aims at, in metres.
};

/// Where an enemy may take cover: a cover point within @ref radius metres of it, at least @ref minDistance
/// from the threat, whose facing is within @ref maxAngle of the threat.
struct CoverSpec
{
    f32 radius = 15.0f;
    f32 minDistance = 6.0f;
    f32 maxAngle = 1.0471976f;
};

/// The tuning of one kind of enemy; the entities tagged with its name are of that kind.
struct EnemySpec
{
    std::array<char, 16> name{}; ///< Zero-terminated.
    f32 health = 100.0f;
    HitZones zones{};
    f32 walkSpeed = 1.8f;       ///< m/s while patrolling.
    f32 runSpeed = 4.5f;        ///< m/s while chasing and taking cover.
    f32 turnRate = 6.0f;        ///< rad/s it turns to face its target while it stands.
    f32 reactionSeconds = 0.3f; ///< A hit staggers it this long: it does not fire.
    CoverSpec cover{};
    EnemyWeaponSpec weapon{};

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

} // namespace shooter
