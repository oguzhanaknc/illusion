// CharacterMovement (ADR 0068): walking, running, crouching, acceleration, air control, jumps, turning, the
// head bob, slopes and steps through the CharacterController, fixed-step repeats and allocation-free updates.

#include "TestSupport.hpp"
#include "physics/PhysicsTestSupport.hpp"

#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/physics/CharacterMovement.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>

using namespace illusion;
using namespace illusion::test;

namespace
{

constexpr f32 kSeconds = static_cast<f32>(kStep);

struct MovementFixture : PhysicsFixture
{
    MovementFixture()
    {
        reflectCoreComponents();
        reflectPhysicsComponents();
    }

    // A character with @p movement standing on the ground at @p position after settling.
    Entity character(const Vec3& position, const CharacterMovement& movement = instant())
    {
        const Entity entity = world.create(at(position), CharacterController{}, movement);
        step(30);
        return entity;
    }

    // Instant acceleration, full air control: the velocity follows the input at once.
    static CharacterMovement instant()
    {
        CharacterMovement movement;
        movement.acceleration = 0.0f;
        movement.airControl = 1.0f;
        return movement;
    }

    void step(u32 count = 1, bool simulating = true)
    {
        for (u32 i = 0; i < count; ++i)
        {
            updateCharacterMovement(world, physics, kSeconds, simulating);
            physics.update(kStep);
        }
    }

    CharacterMovementInput& input(Entity entity) { return world.get<CharacterMovementInput>(entity); }
    Vec3 position(Entity entity) { return world.get<Transform>(entity).position; }
};

// A static box ramp that rises along +x at @p angle radians, its top surface through (@p x, 0, 0).
Entity ramp(World& world, f32 angle, f32 x)
{
    constexpr f32 kHalfLength = 6.0f;
    constexpr f32 kHalfThickness = 0.1f;
    const Vec3 normal(-std::sin(angle), std::cos(angle), 0.0f);
    const Vec3 along(std::cos(angle), std::sin(angle), 0.0f);
    Transform transform = at(Vec3(x, 0.0f, 0.0f) + along * kHalfLength - normal * kHalfThickness);
    transform.rotation = glm::angleAxis(angle, Vec3(0.0f, 0.0f, 1.0f));
    return world.create(transform, body(MotionType::Static), box(Vec3(kHalfLength, kHalfThickness, 3.0f)));
}

} // namespace

TEST_CASE(
    "a CharacterMovement walks at its walk speed, runs while sprinting and crouching wins over sprinting")
{
    MovementFixture f;
    createGround(f.world);
    const Entity walker = f.character(Vec3(0.0f));
    REQUIRE(f.world.has<CharacterMovementState>(walker));
    f.input(walker).move = Vec2(0.0f, 1.0f);
    f.step(60);
    // Yaw 0 faces -z.
    CHECK(f.position(walker).z == doctest::Approx(-3.0).epsilon(0.03));
    CHECK(f.position(walker).x == doctest::Approx(0.0).epsilon(0.01));
    CHECK(f.world.get<CharacterMovementState>(walker).velocity.z == doctest::Approx(-3.0));

    f.input(walker).move = Vec2(1.0f, 0.0f);
    f.input(walker).sprint = true;
    f.step();
    CHECK(f.physics.characterVelocity(walker).x == doctest::Approx(6.0));
    CHECK(f.world.get<CharacterMovementState>(walker).running);

    f.input(walker).crouch = true;
    f.step();
    CHECK(f.physics.characterVelocity(walker).x == doctest::Approx(1.5));
    CHECK(f.world.get<CharacterMovementState>(walker).crouching);
    CHECK_FALSE(f.world.get<CharacterMovementState>(walker).running);

    // A diagonal longer than one is shortened to one.
    f.input(walker) = CharacterMovementInput{};
    f.input(walker).move = Vec2(1.0f, 1.0f);
    f.step();
    const Vec3 velocity = f.physics.characterVelocity(walker);
    CHECK(glm::length(Vec2(velocity.x, velocity.z)) == doctest::Approx(3.0));
}

TEST_CASE("a CharacterMovement accelerates on the ground and steers by its air control in the air")
{
    MovementFixture f;
    createGround(f.world);
    CharacterMovement movement;
    movement.acceleration = 6.0f;
    movement.airControl = 0.0f;
    const Entity walker = f.character(Vec3(0.0f), movement);
    f.input(walker).move = Vec2(0.0f, 1.0f);
    f.step();
    CHECK(f.physics.characterVelocity(walker).z == doctest::Approx(-0.1));
    f.step(29);
    CHECK(f.physics.characterVelocity(walker).z == doctest::Approx(-3.0));

    // In the air without air control the take-off velocity stays.
    f.input(walker).jump = true;
    f.step();
    CHECK_FALSE(f.input(walker).jump);
    f.input(walker).move = Vec2(1.0f, 0.0f);
    f.step(10);
    REQUIRE_FALSE(f.physics.isCharacterGrounded(walker));
    CHECK(f.physics.characterVelocity(walker).z == doctest::Approx(-3.0));
    CHECK(f.physics.characterVelocity(walker).x == doctest::Approx(0.0));

    // With half air control it steers at half the acceleration.
    f.world.get<CharacterMovement>(walker).airControl = 0.5f;
    f.step();
    REQUIRE_FALSE(f.physics.isCharacterGrounded(walker));
    const Vec3 steered = f.physics.characterVelocity(walker);
    CHECK(glm::length(Vec2(steered.x, steered.z + 3.0f)) == doctest::Approx(0.05).epsilon(0.01));
}

TEST_CASE("a CharacterMovement jumps from the ground only and falls with the controller's gravity")
{
    MovementFixture f;
    createGround(f.world);
    CharacterMovement movement = MovementFixture::instant();
    movement.jumpSpeed = 5.0f;
    const Entity jumper = f.character(Vec3(0.0f), movement);
    REQUIRE(f.physics.isCharacterGrounded(jumper));
    f.input(jumper).jump = true;
    f.step();
    CHECK_FALSE(f.physics.isCharacterGrounded(jumper));
    f.step(10);
    const f32 rising = f.position(jumper).y;
    CHECK(rising > 0.4f);
    // A second jump in the air does nothing.
    const f32 vertical = f.physics.characterVelocity(jumper).y;
    f.input(jumper).jump = true;
    f.step();
    CHECK(f.physics.characterVelocity(jumper).y < vertical);
    f.step(120);
    CHECK(f.physics.isCharacterGrounded(jumper));
    CHECK(f.position(jumper).y == doctest::Approx(0.0).epsilon(0.05));

    // A jump speed of 0 cannot jump.
    f.world.get<CharacterMovement>(jumper).jumpSpeed = 0.0f;
    f.input(jumper).jump = true;
    f.step(10);
    CHECK(f.position(jumper).y == doctest::Approx(0.0).epsilon(0.05));
}

TEST_CASE("a CharacterMovement walks up walkable slopes and steps, not up steep slopes or high steps")
{
    SUBCASE("a 20 degree slope is walked up")
    {
        MovementFixture f;
        createGround(f.world);
        ramp(f.world, 20.0f * std::numbers::pi_v<f32> / 180.0f, 1.0f);
        const Entity walker = f.character(Vec3(0.0f));
        f.world.get<Transform>(walker).rotation =
            glm::angleAxis(-0.5f * std::numbers::pi_v<f32>, Vec3(0, 1, 0));
        f.input(walker).move = Vec2(0.0f, 1.0f);
        f.step(120);
        CHECK(f.position(walker).x > 4.0f);
        // On the slope: x = 1 + d cos 20°, y = d sin 20°.
        CHECK(f.position(walker).y ==
              doctest::Approx((f.position(walker).x - 1.0f) * std::tan(0.349066f)).epsilon(0.1));
        CHECK(f.physics.isCharacterGrounded(walker));
    }
    SUBCASE("a 60 degree slope is not")
    {
        MovementFixture f;
        createGround(f.world);
        ramp(f.world, 60.0f * std::numbers::pi_v<f32> / 180.0f, 1.0f);
        const Entity walker = f.character(Vec3(0.0f));
        f.world.get<Transform>(walker).rotation =
            glm::angleAxis(-0.5f * std::numbers::pi_v<f32>, Vec3(0, 1, 0));
        f.input(walker).move = Vec2(0.0f, 1.0f);
        f.step(120);
        CHECK(f.position(walker).x < 1.2f);
        CHECK(f.position(walker).y < 0.4f);
    }
    SUBCASE("a step up to the step height is walked up, a higher one stops the walker")
    {
        MovementFixture f;
        createGround(f.world);
        // 0.3 m at x = 1.5 (CharacterController::stepHeight 0.35), 0.6 m from x = 5.
        f.world.create(at(Vec3(6.5f, 0.15f, 0.0f)), body(MotionType::Static), box(Vec3(5.0f, 0.15f, 5.0f)));
        f.world.create(at(Vec3(8.0f, 0.6f, 0.0f)), body(MotionType::Static), box(Vec3(3.0f, 0.3f, 5.0f)));
        const Entity walker = f.character(Vec3(0.0f));
        f.input(walker).move = Vec2(1.0f, 0.0f);
        f.step(180);
        CHECK(f.position(walker).y == doctest::Approx(0.3).epsilon(0.05));
        CHECK(f.position(walker).x > 4.0f);
        CHECK(f.position(walker).x < 5.0f);
    }
}

TEST_CASE("a CharacterMovement turns by its input, and a rotation written by game code sets its yaw")
{
    MovementFixture f;
    createGround(f.world);
    const Entity walker = f.character(Vec3(0.0f));
    f.input(walker).turn = 0.5f * std::numbers::pi_v<f32>;
    f.step();
    f.input(walker).turn = 0.0f;
    CHECK(f.world.get<CharacterMovementState>(walker).yaw == doctest::Approx(0.5 * std::numbers::pi));
    CHECK(yawOf(f.world.get<Transform>(walker).rotation) == doctest::Approx(0.5 * std::numbers::pi));
    // Turned left by 90°, forward is -x.
    f.input(walker).move = Vec2(0.0f, 1.0f);
    f.step();
    CHECK(f.physics.characterVelocity(walker).x == doctest::Approx(-3.0));
    CHECK(f.physics.characterVelocity(walker).z == doctest::Approx(0.0).epsilon(0.001));

    f.world.get<Transform>(walker).rotation = glm::angleAxis(std::numbers::pi_v<f32>, Vec3(0.0f, 1.0f, 0.0f));
    f.step();
    CHECK(std::abs(f.world.get<CharacterMovementState>(walker).yaw) == doctest::Approx(std::numbers::pi));
    CHECK(f.physics.characterVelocity(walker).z == doctest::Approx(3.0));
}

TEST_CASE("yawOf reads the turn about +y of a rotation and ignores its tilt")
{
    CHECK(yawOf(Quat(1.0f, 0.0f, 0.0f, 0.0f)) == doctest::Approx(0.0));
    CHECK(yawOf(glm::angleAxis(1.0f, Vec3(0.0f, 1.0f, 0.0f))) == doctest::Approx(1.0));
    CHECK(yawOf(glm::angleAxis(-2.0f, Vec3(0.0f, 1.0f, 0.0f)) *
                glm::angleAxis(0.3f, Vec3(1.0f, 0.0f, 0.0f))) == doctest::Approx(-2.0));
    // Looking straight down has no yaw.
    CHECK(yawOf(glm::angleAxis(-0.5f * std::numbers::pi_v<f32>, Vec3(1.0f, 0.0f, 0.0f))) ==
          doctest::Approx(0.0));
}

TEST_CASE("a CharacterMovement bobs its head child while walking and lowers it while crouching")
{
    MovementFixture f;
    createGround(f.world);
    const Entity walker = f.character(Vec3(0.0f));
    const Entity head = f.world.create(at(Vec3(0.0f, 1.0f, 0.0f)));
    REQUIRE(setParent(f.world, head, walker).hasValue());
    f.world.get<CharacterMovement>(walker).head = head;
    const Entity stranger = f.world.create(at(Vec3(5.0f, 1.0f, 0.0f)), LocalTransform{});
    f.step();
    CHECK(f.world.get<LocalTransform>(head).position.y == doctest::Approx(1.65));

    f.input(walker).move = Vec2(0.0f, 1.0f);
    f32 lowest = 10.0f;
    f32 highest = 0.0f;
    for (int i = 0; i < 60; ++i)
    {
        f.step();
        const f32 y = f.world.get<LocalTransform>(head).position.y;
        lowest = std::min(lowest, y);
        highest = std::max(highest, y);
    }
    CHECK(lowest == doctest::Approx(1.65 - 0.035).epsilon(0.002));
    CHECK(highest == doctest::Approx(1.65 + 0.035).epsilon(0.002));

    f.input(walker) = CharacterMovementInput{};
    f.input(walker).crouch = true;
    f.step(30);
    CHECK(f.world.get<CharacterMovementState>(walker).headHeight == doctest::Approx(1.0));
    // Not the character's child: left alone.
    f.world.get<CharacterMovement>(walker).head = stranger;
    f.step();
    CHECK(f.world.get<LocalTransform>(stranger).position.y == doctest::Approx(0.0));
}

TEST_CASE("a CharacterMovement stands still while not simulating and skips Inactive Entities")
{
    MovementFixture f;
    createGround(f.world);
    const Entity walker = f.character(Vec3(0.0f));
    f.input(walker).move = Vec2(0.0f, 1.0f);
    f.input(walker).jump = true;
    f.step(30, false);
    CHECK(f.position(walker).z == doctest::Approx(0.0).epsilon(0.001));
    CHECK(f.physics.characterVelocity(walker).y == doctest::Approx(0.0).epsilon(0.01));
    CHECK_FALSE(f.input(walker).jump);

    // Without a character (an Inactive Entity loses it) nothing moves.
    const Entity floating = f.world.create(at(Vec3(3.0f, 5.0f, 0.0f)), CharacterMovement{});
    f.step();
    CHECK(f.world.has<CharacterMovementState>(floating));
    CHECK(f.position(floating) == Vec3(3.0f, 5.0f, 0.0f));
}

TEST_CASE("fixed-step character movement repeats exactly")
{
    const auto run = [] {
        MovementFixture f;
        createGround(f.world);
        ramp(f.world, 0.3f, 2.0f);
        CharacterMovement movement;
        movement.acceleration = 20.0f;
        const Entity walker = f.character(Vec3(0.0f), movement);
        for (u32 i = 0; i < 240; ++i)
        {
            CharacterMovementInput& input = f.input(walker);
            input.move = Vec2(std::sin(static_cast<f32>(i) * 0.05f), 1.0f);
            input.turn = i < 60 ? -0.02f : 0.0f;
            input.jump = i == 100;
            input.sprint = i > 150;
            f.step();
        }
        return f.position(walker);
    };
    const Vec3 first = run();
    CHECK(run() == first);
    CHECK(first != Vec3(0.0f));
}

TEST_CASE("updateCharacterMovement does not allocate once the characters have their state")
{
    MovementFixture f;
    createGround(f.world);
    for (int i = 0; i < 8; ++i)
    {
        const Entity walker = f.character(Vec3(static_cast<f32>(i), 0.0f, 0.0f));
        const Entity head = f.world.create(at(Vec3(static_cast<f32>(i), 1.0f, 0.0f)));
        REQUIRE(setParent(f.world, head, walker).hasValue());
        f.world.get<CharacterMovement>(walker).head = head;
        f.input(walker).move = Vec2(0.5f, 1.0f);
    }
    f.step(2);
    const ScopedAllocationCounter allocations;
    for (int i = 0; i < 10; ++i)
    {
        updateCharacterMovement(f.world, f.physics, kSeconds, true);
    }
    CHECK(allocations.count() == 0);
}

TEST_CASE("CharacterMovement is saved in scenes and its input and state are not")
{
    MovementFixture f;
    CharacterMovement movement;
    movement.walkSpeed = 2.0f;
    movement.moveAction = "Move";
    const Entity walker = f.world.create(at(Vec3(0.0f)), CharacterController{}, movement);
    f.step();
    assignMissingGuids(f.world);
    REQUIRE(f.world.has<CharacterMovementState>(walker));
    SceneSaveOptions options;
    const std::array subset{walker};
    options.subset = std::span<const Entity>(subset);
    const SceneSaveResult saved = saveScene(f.world, options);
    REQUIRE(saved.ok());
    CHECK(saved.json.find("illusion.CharacterMovement\"") != std::string::npos);
    CHECK(saved.json.find("CharacterMovementState") == std::string::npos);
    CHECK(saved.json.find("CharacterMovementInput") == std::string::npos);

    World loaded;
    REQUIRE(loadScene(loaded, saved.json).ok());
    const auto [entity, read] = [&] {
        Entity found{};
        CharacterMovement value;
        loaded.query<const CharacterMovement>().each([&](Entity e, const CharacterMovement& m) {
            found = e;
            value = m;
        });
        return std::pair{found, value};
    }();
    CHECK(loaded.isAlive(entity));
    CHECK(read.walkSpeed == 2.0f);
    CHECK(read.moveAction == "Move");
}
