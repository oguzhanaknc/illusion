#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/PhysicsWorld.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

namespace illusion
{
namespace
{

constexpr std::string_view kRequiresController[] = {"illusion.Transform", "illusion.CharacterController"};
// How fast the head moves between its standing and crouching heights, in m/s.
constexpr f32 kHeadSpeed = 4.0f;
// Entities given their runtime state per pass; more take another pass (only when they appear).
constexpr usize kAddBatch = 64;

// Moves @p from towards @p to by at most @p maxStep (exactly to @p to once within reach).
Vec2 approach(Vec2 from, Vec2 to, f32 maxStep) noexcept
{
    const Vec2 difference = to - from;
    const f32 distance = glm::length(difference);
    if (distance <= maxStep)
    {
        return to;
    }
    return from + difference * (maxStep / distance);
}

// The new horizontal velocity: towards @p target at the acceleration, or at once without one.
Vec2 steer(const CharacterMovement& movement, Vec2 current, Vec2 target, bool grounded, f32 seconds) noexcept
{
    const f32 control = grounded ? 1.0f : std::clamp(movement.airControl, 0.0f, 1.0f);
    if (!(control > 0.0f))
    {
        return current;
    }
    if (!(movement.acceleration > 0.0f))
    {
        return target;
    }
    return approach(current, target, movement.acceleration * control * seconds);
}

void addMissingState(World& world)
{
    for (;;)
    {
        std::array<Entity, kAddBatch> batch{};
        usize count = 0;
        world.query<const Transform, const CharacterMovement>().without<CharacterMovementState>().each(
            [&](Entity entity, const Transform&, const CharacterMovement&) {
                if (count < batch.size())
                {
                    batch.at(count++) = entity;
                }
            });
        for (usize i = 0; i < count; ++i)
        {
            const Entity entity = batch.at(i);
            CharacterMovementState state;
            state.writtenRotation = world.get<Transform>(entity).rotation;
            state.yaw = yawOf(state.writtenRotation);
            state.headHeight = world.get<CharacterMovement>(entity).headHeight;
            world.emplace<CharacterMovementState>(entity, state);
            if (!world.has<CharacterMovementInput>(entity))
            {
                world.emplace<CharacterMovementInput>(entity);
            }
        }
        if (count < batch.size())
        {
            return;
        }
    }
}

// Sets the height of @p movement's head, a child of @p character, from @p state.
void placeHead(World& world, Entity character, const CharacterMovement& movement,
               const CharacterMovementState& state)
{
    if (movement.head.isNull() || !world.isAlive(movement.head))
    {
        return;
    }
    const Hierarchy* hierarchy = world.tryGet<Hierarchy>(movement.head);
    LocalTransform* local = world.tryGet<LocalTransform>(movement.head);
    if (hierarchy == nullptr || local == nullptr || hierarchy->parent != character)
    {
        return;
    }
    f32 bob = 0.0f;
    if (movement.bobAmplitude > 0.0f && movement.bobStride > 0.0f)
    {
        bob = movement.bobAmplitude *
              std::sin(2.0f * std::numbers::pi_v<f32> * state.bobDistance / movement.bobStride);
    }
    local->position.y = state.headHeight + bob;
}

} // namespace

void reflectCharacterMovement(ComponentRegistry& registry)
{
    reflect<CharacterMovement>("illusion.CharacterMovement", 1, registry)
        .meta({.displayName = "Character movement",
               .category = "Physics",
               .icon = "directions_run",
               .description = "Walks, runs, crouches, jumps and turns the character from input actions.",
               .docsAnchor = "manual/characters.md#character-movement",
               .requiredComponents = kRequiresController})
        .field("walkSpeed", &CharacterMovement::walkSpeed, {.unit = Unit::MetersPerSecond, .min = 0.0})
        .field("runSpeed", &CharacterMovement::runSpeed, {.unit = Unit::MetersPerSecond, .min = 0.0})
        .field("crouchSpeed", &CharacterMovement::crouchSpeed, {.unit = Unit::MetersPerSecond, .min = 0.0})
        .field(
            "acceleration", &CharacterMovement::acceleration,
            {.description = "Change of the speed on the ground in m/s²; 0 changes it at once.", .min = 0.0})
        .field("airControl", &CharacterMovement::airControl,
               {.description = "Share of the acceleration available in the air.",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("jumpSpeed", &CharacterMovement::jumpSpeed,
               {.description = "Upward speed of a jump; 0 cannot jump.",
                .unit = Unit::MetersPerSecond,
                .min = 0.0})
        .field("turnRate", &CharacterMovement::turnRate,
               {.description = "Turn in rad/s for the turn action at full tilt.", .min = 0.0})
        .field("head", &CharacterMovement::head,
               {.description = "Child Entity of the head (a first-person camera point) that bobs."})
        .field("headHeight", &CharacterMovement::headHeight, {.unit = Unit::Meters, .min = 0.0})
        .field("crouchHeadHeight", &CharacterMovement::crouchHeadHeight, {.unit = Unit::Meters, .min = 0.0})
        .field("bobAmplitude", &CharacterMovement::bobAmplitude,
               {.description = "Height of the head bob; 0 for none.", .unit = Unit::Meters, .min = 0.0})
        .field("bobStride", &CharacterMovement::bobStride,
               {.description = "Distance walked per bob cycle.", .unit = Unit::Meters, .min = 0.0})
        .field("moveAction", &CharacterMovement::moveAction,
               {.description = "Vector2 action that walks (empty: game code writes the input)."})
        .field("lookAction", &CharacterMovement::lookAction,
               {.description = "Delta action that turns, in radians."})
        .field("turnAction", &CharacterMovement::turnAction,
               {.description = "Stick action that turns at the turn rate."})
        .field("jumpAction", &CharacterMovement::jumpAction, {.description = "Button action that jumps."})
        .field("sprintAction", &CharacterMovement::sprintAction,
               {.description = "Button action held to run."})
        .field("crouchAction", &CharacterMovement::crouchAction,
               {.description = "Button action held to crouch."});
    reflectRuntime<CharacterMovementInput>("illusion.CharacterMovementInput",
                                           {.displayName = "Character movement input"}, registry);
    reflectRuntime<CharacterMovementState>("illusion.CharacterMovementState",
                                           {.displayName = "Character movement state"}, registry);
}

f32 yawOf(const Quat& rotation) noexcept
{
    const Vec3 forward = rotation * Vec3(0.0f, 0.0f, -1.0f);
    if (std::abs(forward.x) <= 1e-6f && std::abs(forward.z) <= 1e-6f)
    {
        return 0.0f;
    }
    return std::atan2(-forward.x, -forward.z);
}

void updateCharacterMovement(World& world, PhysicsWorld& physics, f32 seconds, bool simulating)
{
    ILL_PROFILE_SCOPE();
    addMissingState(world);
    const Vec3 up(0.0f, 1.0f, 0.0f);
    world.query<Transform, const CharacterMovement, CharacterMovementState, CharacterMovementInput>()
        .without<Inactive>()
        .each([&](Entity entity, Transform& transform, const CharacterMovement& movement,
                  CharacterMovementState& state, CharacterMovementInput& input) {
            const CharacterBody* body = world.tryGet<CharacterBody>(entity);
            if (body == nullptr || body->id == CharacterBody::kInvalidId)
            {
                return;
            }
            if (transform.rotation != state.writtenRotation)
            {
                state.yaw = yawOf(transform.rotation);
            }
            state.yaw += input.turn;
            transform.rotation = glm::angleAxis(state.yaw, up);
            state.writtenRotation = transform.rotation;
            const bool jump = std::exchange(input.jump, false);
            if (!simulating)
            {
                state.velocity = Vec3(0.0f);
                physics.setCharacterVelocity(entity, state.velocity);
                placeHead(world, entity, movement, state);
                return;
            }

            const bool grounded = physics.isCharacterGrounded(entity);
            state.grounded = grounded;
            state.crouching = input.crouch;
            state.running = input.sprint && !input.crouch;
            const f32 speed = state.crouching ? movement.crouchSpeed
                              : state.running ? movement.runSpeed
                                              : movement.walkSpeed;
            Vec2 move = input.move;
            if (const f32 length = glm::length(move); length > 1.0f)
            {
                move /= length;
            }
            const Vec3 forward(-std::sin(state.yaw), 0.0f, -std::cos(state.yaw));
            const Vec3 right(std::cos(state.yaw), 0.0f, -std::sin(state.yaw));
            const Vec3 walk = (forward * move.y + right * move.x) * speed;
            Vec3 velocity = physics.characterVelocity(entity);
            const Vec2 horizontal =
                steer(movement, Vec2(velocity.x, velocity.z), Vec2(walk.x, walk.z), grounded, seconds);
            velocity.x = horizontal.x;
            velocity.z = horizontal.y;
            if (grounded)
            {
                velocity.y = jump && movement.jumpSpeed > 0.0f ? movement.jumpSpeed : 0.0f;
                if (movement.bobStride > 0.0f)
                {
                    state.bobDistance = std::fmod(
                        state.bobDistance + glm::length(Vec2(walk.x, walk.z)) * seconds, movement.bobStride);
                }
            }
            physics.setCharacterVelocity(entity, velocity);
            state.velocity = velocity;

            const f32 headTarget = state.crouching ? movement.crouchHeadHeight : movement.headHeight;
            const f32 headStep = kHeadSpeed * seconds;
            state.headHeight =
                std::abs(headTarget - state.headHeight) <= headStep
                    ? headTarget
                    : state.headHeight + std::copysign(headStep, headTarget - state.headHeight);
            placeHead(world, entity, movement, state);
        });
}

} // namespace illusion
