#pragma once

// The shooter's weapons: the tuning data of assets:/data/weapons.json and the rules that use it (fire rate,
// magazine and reserve, reload, spread, recoil). Plain data and pure functions; the player code applies them.

#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/core/Random.hpp>

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace shooter
{

using illusion::f32;
using illusion::u32;

/// Most weapons the arsenal holds.
inline constexpr u32 kMaxWeapons = 4;

/// The tuning of one weapon, from weapons.json. Angles are in radians here (degrees in the file).
struct WeaponSpec
{
    std::array<char, 16> name{}; ///< Zero-terminated.
    f32 damage = 10.0f;
    f32 interval = 0.1f; ///< Seconds between shots.
    bool automatic = false;
    u32 magazine = 10;
    u32 reserve = 30; ///< Rounds carried besides the magazine at the start.
    f32 reloadSeconds = 1.5f;
    f32 range = 100.0f;         ///< Metres.
    f32 noise = 30.0f;          ///< Metres at which AI with hearing 1 hears a shot; 0 is silent.
    f32 aimFieldOfView = 0.8f;  ///< Vertical field of view of the aim camera.
    f32 hipSpread = 0.04f;      ///< Cone half angle when not aiming.
    f32 aimSpread = 0.01f;      ///< Cone half angle when aiming.
    f32 spreadPerShot = 0.005f; ///< Added by each shot.
    f32 maxSpread = 0.1f;
    f32 spreadRecovery = 0.1f; ///< Radians per second back towards the resting spread.
    f32 recoilPitch = 0.01f;   ///< Kick up per shot.
    f32 recoilYaw = 0.005f;    ///< Largest kick sideways per shot.
    f32 recoilRecovery = 0.1f; ///< Radians per second the kick up settles back.

    [[nodiscard]] std::string_view label() const noexcept { return name.data(); }
};

/// The weapons of the game (runtime, "shooter.Arsenal").
struct Arsenal
{
    u32 count = 0;
    std::array<WeaponSpec, kMaxWeapons> weapons{};
};

/// The live state of one weapon the player carries.
struct WeaponState
{
    u32 ammo = 0;          ///< Rounds in the magazine.
    u32 reserve = 0;       ///< Rounds carried besides.
    f32 cooldown = 0.0f;   ///< Seconds until the next shot may leave.
    f32 reloadLeft = 0.0f; ///< Seconds until the reload ends; 0 when not reloading.
    f32 spread = 0.0f;     ///< Current cone half angle in radians.
};

/// What one call to fireWeapon() did.
struct Shot
{
    illusion::Vec3 direction{0.0f, 0.0f, -1.0f}; ///< Of the bullet, normalized.
    f32 recoilPitch = 0.0f;                      ///< Kick up in radians.
    f32 recoilYaw = 0.0f;                        ///< Kick to the right (negative: left) in radians.
};

/// Reads the weapons of a weapons.json document; the error names the JSON path of the problem.
[[nodiscard]] illusion::Expected<Arsenal, std::string> parseWeapons(std::string_view json);

/// A full magazine and the starting reserve of @p spec.
[[nodiscard]] WeaponState makeWeaponState(const WeaponSpec& spec) noexcept;

/// Advances the cooldown, the reload (which fills the magazine from the reserve when it ends) and the
/// spread's recovery towards the resting spread (aimed or from the hip) by @p seconds.
void stepWeapon(const WeaponSpec& spec, WeaponState& state, f32 seconds, bool aiming) noexcept;

/// Starts a reload if the magazine is not full and rounds are left; true if one runs afterwards.
bool startReload(const WeaponSpec& spec, WeaponState& state) noexcept;

/// True if a shot may leave now: no cooldown, no reload, a round in the magazine.
[[nodiscard]] bool canFire(const WeaponState& state) noexcept;

/// Fires one round along @p forward (normalized) if canFire(): the bullet leaves within the current spread
/// cone, the spread grows, the cooldown starts and an empty magazine starts a reload.
[[nodiscard]] std::optional<Shot> fireWeapon(const WeaponSpec& spec, WeaponState& state,
                                             const illusion::Vec3& forward,
                                             illusion::Random& random) noexcept;

/// @p forward turned by at most @p angle radians, uniformly over the cone's disc.
[[nodiscard]] illusion::Vec3 spreadDirection(const illusion::Vec3& forward, f32 angle,
                                             illusion::Random& random) noexcept;

} // namespace shooter
