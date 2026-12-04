#pragma once

// The runtime Components of the shooter module: what survives a hot reload. The tests read them too.

#include "Weapons.hpp"

#include <illusion/core/Random.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/input/InputActions.hpp>

#include <array>
#include <string_view>

namespace illusion
{
class World;
}

namespace shooter
{

using illusion::ActionId;
using illusion::Entity;

/// The child of a weapon that the off hand holds (tools/make_scene.py); mapping.json moves it onto a real
/// weapon's handguard.
inline constexpr std::string_view kGripName = "Grip";
/// The child of a character with the TwoBoneIk that puts its off hand on the grip of the weapon in hand.
inline constexpr std::string_view kLeftHandName = "Left Hand";

/// The first child of @p parent named @p name or ending in a space and @p name (a soldier's "Soldier A
/// Grip"), or the null Entity.
[[nodiscard]] Entity childNamed(illusion::World& world, Entity parent, std::string_view name);

/// The player's input actions.
struct PlayerActions
{
    ActionId move = 0;
    ActionId look = 0;
    ActionId lookStick = 0;
    ActionId sprint = 0;
    ActionId crouch = 0;
    ActionId roll = 0;
    ActionId aim = 0;
    ActionId fire = 0;
    ActionId reload = 0;
    ActionId swapShoulder = 0;
    ActionId weapon1 = 0;
    ActionId weapon2 = 0;
    ActionId nextWeapon = 0;
    ActionId interact = 0;
};

/// The player: its entities, view, roll and weapons (runtime, "shooter.Player").
struct Player
{
    Entity body{};      ///< "Player": the CharacterController and CharacterMovement.
    Entity model{};     ///< "Body": the Animator and Aim, a child of the body turned to face its -z.
    Entity camera{};    ///< "Shoulder Camera", the virtual camera that follows the body.
    Entity aimCamera{}; ///< "Aim Camera", raised while aiming.
    Entity view{};      ///< "Camera": the real Camera the CameraBrain moves; shots leave along its axis.
    std::array<Entity, kMaxWeapons> weaponModels{}; ///< Named as the weapons; shown while held.
    Entity leftHand{}; ///< "Left Hand", the TwoBoneIk child of the Body that puts the off hand on the grip.
    f32 gripWeight = 1.0f; ///< The off hand's IK weight: down through a roll, up again after it.
    PlayerActions actions{};
    f32 pitch = -0.1f;                   ///< Radians up (+) or down (-) of both cameras.
    f32 recoil = 0.0f;                   ///< Kick up in radians still to settle back.
    f32 rollLeft = 0.0f;                 ///< Seconds of the running roll; 0 when not rolling.
    illusion::Vec2 rollMove{0.0f, 1.0f}; ///< The move input held through the roll.
    bool aiming = false;
    u32 weapon = 0; ///< Index into the Arsenal.
    std::array<WeaponState, kMaxWeapons> weapons{};
    u32 weaponsReady = 0; ///< The Arsenal count the weapon states were made for.
    illusion::Random random{0x5400'7E12u};
    illusion::Vec3 aimPoint{0.0f}; ///< Where the crosshair points, in world space.
    u32 shots = 0;
    u32 hits = 0;      ///< Shots that hit a Target.
    u32 enemyHits = 0; ///< Shots that hurt an enemy.
    u32 rolls = 0;
};

/// A target of the range (runtime, "shooter.Target", on every Entity tagged "target").
struct Target
{
    u32 hits = 0;
    f32 damage = 0.0f;
};

} // namespace shooter
