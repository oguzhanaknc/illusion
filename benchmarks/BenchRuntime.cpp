#include "Budget.hpp"

#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/modules/ModuleHost.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/LightAnimation.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/runtime/Footsteps.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>

#include <array>
#include <format>

using namespace illusion;

namespace
{

bool loadEmpty(ModuleContext&)
{
    return true;
}

void updateEmpty(ModuleContext&, f64)
{
}

constexpr ModuleApi kEmptyModule = makeModuleApi("bench_empty", "1.0.0", &loadEmpty, nullptr, &updateEmpty);

} // namespace

// One update of a GameSession over an empty World with one module attached: the fixed cost of every step
// (input, module dispatch, guids, physics, hierarchy, audio) that every game pays.
ILL_BENCHMARK("runtime/session-step-empty", 50000.0)
{
    JobSystem jobs(JobSystemDesc{2, 1024});
    VirtualFileSystem files;
    ModuleHost modules(jobs);
    if (modules.add(kEmptyModule))
    {
        return;
    }
    GameSessionDesc desc;
    desc.jobs = &jobs;
    desc.files = &files;
    desc.modules = &modules;
    desc.audioOutput = AudioOutput::Offline;
    auto session = GameSession::create(desc);
    if (!session)
    {
        return;
    }
    (*session)->start();
    bench.unit("step").run("GameSession::update", [&] { (*session)->update(1.0 / 60.0); });
}

// SceneService::find() and findTagged() in a World of 10,000 named Entities, a tenth of them tagged, once the
// indexes are built: what a module pays to look up an Entity every update.
ILL_BENCHMARK("runtime/find-entity", 40000.0)
{
    World world;
    for (int i = 0; i < 10000; ++i)
    {
        Tags tags;
        if (i % 10 == 0)
        {
            tags.values[0] = "enemy";
        }
        world.create(Name{std::format("Entity {}", i)}, tags);
    }
    VirtualFileSystem files;
    SceneLoaderService scenes(world, files);
    std::array<Entity, 16> found{};
    u64 sum = 0;
    bench.unit("lookup").run("find + findTagged", [&] {
        sum += scenes.find("Entity 7777").index;
        sum += scenes.findTagged("enemy", found);
    });
    ankerl::nanobench::doNotOptimizeAway(sum);
}

namespace
{

// 100 characters with CharacterMovement and stride Footsteps walking in circles on a ground, each with its
// own input, in a 10 x 10 grid 3 m apart.
struct Walkers
{
    Walkers()
    {
        reflectCoreComponents();
        reflectPhysicsComponents();
        registerFootstepsComponents();
        Transform ground;
        ground.position = Vec3(0.0f, -0.5f, 0.0f);
        RigidBody groundBody;
        groundBody.motionType = MotionType::Static;
        Collider groundCollider;
        groundCollider.halfExtents = Vec3(100.0f, 0.5f, 100.0f);
        groundCollider.surface = "grass";
        world.create(ground, groundBody, groundCollider);
        Footsteps steps;
        steps.stride = 0.7f;
        for (u32 i = 0; i < kCount; ++i)
        {
            Transform transform;
            transform.position = Vec3(static_cast<f32>(i % 10) * 3.0f, 0.0f, static_cast<f32>(i / 10) * 3.0f);
            characters.at(i) = world.create(transform, CharacterController{}, CharacterMovement{}, steps);
        }
        updateCharacterMovement(world, physics, 0.0f, true); // gives every character its input and state
        for (int i = 0; i < 30; ++i)
        {
            step();
            physics.update(1.0 / 60.0); // land
        }
    }

    void step()
    {
        constexpr f32 kSeconds = 1.0f / 60.0f;
        ++frame;
        for (u32 i = 0; i < kCount; ++i)
        {
            CharacterMovementInput& input = world.get<CharacterMovementInput>(characters.at(i));
            input.move = Vec2(0.0f, 1.0f);
            input.turn = 0.02f;
            input.sprint = (frame / 60 + i) % 3 == 0;
        }
        updateCharacterMovement(world, physics, kSeconds, true);
        updateFootsteps(world, physics, nullptr, nullptr, {}, kSeconds);
    }

    static constexpr u32 kCount = 100;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    World world;
    PhysicsWorld physics{world, jobs};
    std::array<Entity, kCount> characters{};
    u32 frame = 0;
};

} // namespace

// Budget: ns per character per update for CharacterMovement and Footsteps alone (the systems' own cost).
ILL_BENCHMARK("runtime/characters-move-100", 800.0)
{
    Walkers walkers;
    bench.batch(Walkers::kCount).unit("character").run("move 100 characters", [&] { walkers.step(); });
}

// Budget: ns per character per update for 100 moving characters with the fixed physics step.
ILL_BENCHMARK("runtime/characters-walk-100", 60000.0)
{
    Walkers walkers;
    bench.batch(Walkers::kCount).unit("character").run("walk 100 characters", [&] {
        walkers.step();
        walkers.physics.update(1.0 / 60.0);
    });
}

// Budget: ns per light per update for the LightAnimators of 200 lights (flickering and swaying) and a clock.
ILL_BENCHMARK("runtime/lights-animate-200", 500.0)
{
    constexpr u32 kCount = 200;
    World world;
    world.create(SkyAtmosphere{}, DayNightCycle{});
    for (u32 i = 0; i < kCount; ++i)
    {
        LightAnimator animator;
        animator.wobble = Vec3(0.05f, 0.06f, 0.05f);
        animator.phase = static_cast<f32>(i);
        animator.followDayNight = i % 2 == 0;
        Transform transform;
        transform.position = Vec3(static_cast<f32>(i), 1.0f, 0.0f);
        world.create(transform, PointLight{}, animator);
    }
    updateDayNight(world, 1.0f / 60.0f);
    updateLightAnimators(world, 1.0f / 60.0f);
    bench.batch(kCount).unit("light").run("animate 200 lights", [&] {
        updateDayNight(world, 1.0f / 60.0f);
        updateLightAnimators(world, 1.0f / 60.0f);
    });
}
