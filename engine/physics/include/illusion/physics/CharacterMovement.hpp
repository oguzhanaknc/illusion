#pragma once

/// @file
/// Character movement (ADR 0068): walking, running, crouching, jumping and turning a CharacterController,
/// with an optional first-person head bob. The saved CharacterMovement holds the speeds and the names of the
/// input actions; the host fills CharacterMovementInput from those actions (game code may write it for the
/// fields whose action name is empty), and updateCharacterMovement() turns it into the character's velocity.
/// Slopes and steps are the controller's: CharacterController::maxSlope and CharacterController::stepHeight.
///
/// @code
/// world.create(illusion::Transform{}, illusion::CharacterController{}, illusion::CharacterMovement{});
/// // every update, before PhysicsWorld::update():
/// illusion::updateCharacterMovement(world, physics, stepSeconds, true);
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Component.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/ecs/Reflection.hpp>

#include <string>

namespace illusion
{

class PhysicsWorld;
class World;

/// Moves the CharacterController of its Entity from input: walk, run and crouch speeds, jumps, air control
/// and turning about +y (the Entity's yaw; 0 faces -z). The host reads the input actions named by the
/// `...Action` fields; an empty name leaves that part of CharacterMovementInput to game code. Reflected as
/// "illusion.CharacterMovement".
struct CharacterMovement
{
    f32 walkSpeed = 3.0f;   ///< Speed in m/s at full input.
    f32 runSpeed = 6.0f;    ///< Speed in m/s while sprinting.
    f32 crouchSpeed = 1.5f; ///< Speed in m/s while crouching (crouching wins over sprinting).
    /// Change of the horizontal velocity on the ground in m/s²; 0 changes it at once.
    f32 acceleration = 40.0f;
    /// Share of the acceleration available in the air, in [0, 1]: 0 keeps the take-off velocity; with an
    /// acceleration of 0, any other value steers at once.
    f32 airControl = 0.3f;
    f32 jumpSpeed = 5.0f; ///< Upward speed in m/s of a jump from the ground; 0 cannot jump.
    f32 turnRate = 2.6f;  ///< Turn in rad/s for a turn action at full tilt.
    /// The child Entity of the head (a first-person camera's point); null for none. Its LocalTransform's
    /// height is set to headHeight (crouchHeadHeight while crouching) plus the bob.
    Entity head;
    f32 headHeight = 1.65f;      ///< Height of the head above the feet in m.
    f32 crouchHeadHeight = 1.0f; ///< Height of the head while crouching in m.
    f32 bobAmplitude = 0.035f;   ///< Height of the head bob in m; 0 for none.
    f32 bobStride = 1.428f;      ///< Distance in m walked on the ground per bob cycle.
    std::string moveAction;      ///< Vector2 action: x strafes right, y walks forward.
    std::string lookAction;      ///< Delta action: x turns right, in radians.
    std::string turnAction;      ///< Vector2 or Axis action: x turns right at turnRate.
    std::string jumpAction;      ///< Button action that jumps.
    std::string sprintAction;    ///< Button action held to run.
    std::string crouchAction;    ///< Button action held to crouch.
};

/// What a character is asked to do in the next update (runtime, "illusion.CharacterMovementInput"). The
/// host writes the fields whose CharacterMovement action name is set before each update; game code writes the
/// others (an AI-driven character names no actions).
struct CharacterMovementInput
{
    Vec2 move{0.0f};     ///< x right, y forward, each in [-1, 1] (longer vectors are shortened to 1).
    f32 turn = 0.0f;     ///< Radians to turn left (counter-clockwise seen from above) in this update.
    bool jump = false;   ///< Jump if grounded; cleared by updateCharacterMovement().
    bool sprint = false; ///< Run.
    bool crouch = false; ///< Crouch.
};

/// Runtime state of a CharacterMovement, added and kept by updateCharacterMovement()
/// ("illusion.CharacterMovementState").
struct CharacterMovementState
{
    f32 yaw = 0.0f;         ///< Radians about +y; 0 faces -z.
    f32 bobDistance = 0.0f; ///< Metres walked on the ground within the current bob cycle.
    f32 headHeight = 0.0f;  ///< Height of the head without the bob in m.
    Quat writtenRotation{1.0f, 0.0f, 0.0f, 0.0f}; ///< Rotation last written to the Transform.
    Vec3 velocity{0.0f};    ///< Velocity set on the character in the last update, in m/s.
    bool grounded = false;  ///< The character stood on walkable ground in the last update.
    bool crouching = false; ///< Crouching in the last update.
    bool running = false;   ///< Sprinting (and not crouching) in the last update.
};

/// Reflects CharacterMovement ("illusion.CharacterMovement") and the runtime CharacterMovementInput and
/// CharacterMovementState; reflectPhysicsComponents() calls it.
void reflectCharacterMovement(ComponentRegistry& registry = ComponentRegistry::instance());

/// The yaw of @p rotation about +y in radians (0 faces -z), ignoring any tilt.
[[nodiscard]] f32 yawOf(const Quat& rotation) noexcept;

/// Moves every active CharacterMovement Entity with a character by @p seconds of input: turns it (the
/// Transform's rotation; a rotation written by game code sets the yaw), sets its velocity on @p physics
/// (horizontal from CharacterMovementInput, a jump when grounded, gravity left to the controller) and places
/// its head. With @p simulating false (the scene is loading) the characters stand still. Allocation-free;
/// call it before PhysicsWorld::update().
void updateCharacterMovement(World& world, PhysicsWorld& physics, f32 seconds, bool simulating);

} // namespace illusion
