// Characters in a GameSession (ADR 0068): CharacterMovement driven by input actions, Footsteps that play a
// sound per surface type and make noises the AI hears, from stride or animation events; fixed-step repeats
// and allocation-free updates.

#include "TestSupport.hpp"
#include "audio/AudioTestSupport.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/ai/AiWorld.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/audio/AudioWorld.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/input/InputActions.hpp>
#include <illusion/nav/NavComponents.hpp>
#include <illusion/nav/NavWorld.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/Footsteps.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/ProjectSettings.hpp>

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <numbers>
#include <span>

using namespace illusion;
using test::at;

namespace
{

constexpr f64 kStep = 1.0 / 60.0;

RigidBody body(MotionType type)
{
    RigidBody rigidBody;
    rigidBody.motionType = type;
    return rigidBody;
}

Collider box(const Vec3& halfExtents)
{
    Collider collider;
    collider.halfExtents = halfExtents;
    return collider;
}

// A world with physics and a 100 x 1 x 100 static floor whose top is at y = 0.
struct GroundFixture
{
    GroundFixture()
    {
        world.create(at(Vec3(0.0f, -0.5f, 0.0f)), body(MotionType::Static), box(Vec3(50.0f, 0.5f, 50.0f)));
    }

    void simulate(f64 seconds)
    {
        for (f64 time = 0.0; time < seconds; time += kStep)
        {
            physics.update(kStep);
        }
    }

    JobSystem jobs{JobSystemDesc{2, 1024}};
    World world;
    PhysicsWorld physics{world, jobs};
};

void reflectAll()
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    reflectAudioComponents();
    registerNavComponents(ComponentRegistry::instance());
    registerAiComponents(ComponentRegistry::instance());
    registerFootstepsComponents();
    reflectRuntimeStructs();
}

Collider surfaced(Collider collider, std::string surface)
{
    collider.surface = std::move(surface);
    return collider;
}

// A fixed-step session over grass (x < 0) and metal (x > 0) floors, a walker facing +x on the grass driven by
// the actions Move (W) and Sprint (Left Shift), whose footsteps sound on metal only, and a blind listener 8 m
// beside its path.
struct WalkFixture
{
    WalkFixture()
    {
        reflectAll();
        REQUIRE(files.mount("assets", directory.path, MountAccess::ReadWrite) == FileError::None);
        const std::vector<f32> samples = test::constant(0.5f, test::kRate / 10);
        const std::vector<std::byte> wav = test::makeWav(samples, 1, test::kRate);
        REQUIRE(files.writeFile("assets:/metal.wav", wav) == FileError::None);
        GameSessionDesc desc;
        desc.jobs = &jobs;
        desc.files = &files;
        desc.audioOutput = AudioOutput::Offline;
        desc.fixedStep = true;
        auto created = GameSession::create(desc);
        REQUIRE(created.hasValue());
        session = std::move(*created);
        World& world = session->world();
        world.create(at(Vec3(-20.0f, -0.5f, 0.0f)), body(MotionType::Static),
                     surfaced(box(Vec3(20.0f, 0.5f, 20.0f)), "grass"));
        world.create(at(Vec3(20.0f, -0.5f, 0.0f)), body(MotionType::Static),
                     surfaced(box(Vec3(20.0f, 0.5f, 20.0f)), "metal"));
        Transform start = at(Vec3(-4.0f, 0.0f, 0.0f));
        start.rotation = glm::angleAxis(-0.5f * std::numbers::pi_v<f32>, Vec3(0.0f, 1.0f, 0.0f));
        CharacterMovement movement;
        movement.acceleration = 0.0f;
        movement.moveAction = "Move";
        movement.sprintAction = "Sprint";
        Footsteps steps;
        steps.stride = 1.0f;
        steps.walkNoise = 4.0f;
        steps.runNoise = 12.0f;
        steps.runSpeed = 4.5f;
        steps.sounds = {FootstepSound{.surface = "metal", .clip = AssetRef("assets:/metal.wav")}};
        walker = world.create(start, CharacterController{}, movement, steps);
        AiPerception ears;
        ears.sightRadius = 0.0f;
        listener = world.create(at(Vec3(-2.5f, 0.0f, 8.0f)), ears);
        InputActions& actions = session->actions();
        const ActionId move = actions.addAction("Move", ActionType::Vector2);
        const std::array moveKeys{InputBinding::keyVector(Key::W, Key::S, Key::A, Key::D)};
        actions.setBindings(move, moveKeys);
        const ActionId sprint = actions.addAction("Sprint", ActionType::Button);
        const std::array sprintKeys{InputBinding::key(Key::LeftShift)};
        actions.setBindings(sprint, sprintKeys);
        session->start();
        update(30); // settles on the grass
    }

    void update(int count)
    {
        for (int i = 0; i < count; ++i)
        {
            session->update(kStep);
        }
    }

    [[nodiscard]] const FootstepsState& steps() { return session->world().get<FootstepsState>(walker); }
    [[nodiscard]] Entity heard() { return session->world().get<AiAgentState>(listener).target; }

    test::TempDirectory directory;
    VirtualFileSystem files;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    std::unique_ptr<GameSession> session;
    Entity walker{};
    Entity listener{};
};

// What one walk saw.
struct WalkRun
{
    u32 walkingSteps = 0;
    u32 walkingVoices = 0;
    bool heardWalking = false;
    u32 steps = 0;
    u32 voices = 0;
    Entity heard{};
    Entity walker{};
    SurfaceType lastSurface;
    bool lastRunning = false;
    Vec3 end{0.0f};
};

// Walks for a second on the grass, then runs for a second onto the metal.
WalkRun walk()
{
    WalkFixture f;
    WalkRun run;
    run.walker = f.walker;
    f.session->keyboardMouse().setKey(Key::W, true);
    f.update(60);
    run.walkingSteps = f.steps().steps;
    run.walkingVoices = f.session->audio().stats().activeVoices;
    run.heardWalking = !f.heard().isNull();
    f.session->keyboardMouse().setKey(Key::LeftShift, true);
    f.update(60);
    run.steps = f.steps().steps;
    run.voices = f.session->audio().stats().activeVoices;
    run.heard = f.heard();
    run.lastSurface = f.steps().lastSurface;
    run.lastRunning = f.steps().lastRunning;
    run.end = f.session->world().get<Transform>(f.walker).position;
    return run;
}

} // namespace

TEST_CASE(
    "a session walks a character by its actions; its footsteps sound per surface type and the AI hears them")
{
    const WalkRun run = walk();
    // Three metres of walking on the grass: a step a metre, no sound for grass, too quiet to be heard 8 m
    // away.
    CHECK(run.walkingSteps >= 2);
    CHECK(run.walkingSteps <= 3);
    CHECK(run.walkingVoices == 0);
    CHECK_FALSE(run.heardWalking);
    // Six metres of running onto the metal: louder steps, heard, sounding on the metal.
    CHECK(run.steps >= 8);
    CHECK(run.steps <= 9);
    CHECK(run.voices >= 5);
    CHECK(run.voices <= 6);
    CHECK(run.heard == run.walker);
    CHECK(run.lastSurface == SurfaceType::fromName("metal"));
    CHECK(run.lastRunning);
    CHECK(run.end.x == doctest::Approx(5.0).epsilon(0.05));

    // Fixed steps repeat exactly.
    const WalkRun again = walk();
    CHECK(again.end == run.end);
    CHECK(again.steps == run.steps);
    CHECK(again.voices == run.voices);
}

TEST_CASE("a paused or loading session neither moves characters nor takes their steps")
{
    WalkFixture f;
    f.session->keyboardMouse().setKey(Key::W, true);
    f.session->setPaused(true);
    f.update(60);
    CHECK(f.session->world().get<Transform>(f.walker).position.x == doctest::Approx(-4.0).epsilon(0.01));
    CHECK(f.steps().steps == 0);
    f.session->setPaused(false);
    f.update(20);
    CHECK(f.steps().steps == 1);
}

TEST_CASE("footsteps from animation events step for the events of the Entity and its children only")
{
    reflectAll();
    GroundFixture f;
    Footsteps steps;
    steps.source = FootstepSource::AnimationEvents;
    steps.event = "step";
    const Entity walker = f.world.create(at(Vec3(0.0f)), CharacterController{}, steps);
    const Entity mesh = f.world.create(at(Vec3(0.0f)));
    REQUIRE(setParent(f.world, mesh, walker).hasValue());
    const Entity stranger = f.world.create(at(Vec3(3.0f, 0.0f, 0.0f)));
    f.simulate(0.5);
    const std::array events{
        AnimationEvent{.entity = mesh, .name = "step", .layer = "Base", .state = "Walk"},
        AnimationEvent{.entity = walker, .name = "step", .layer = "Base", .state = "Walk"},
        AnimationEvent{.entity = walker, .name = "land", .layer = "Base", .state = "Walk"},
        AnimationEvent{.entity = stranger, .name = "step", .layer = "Base", .state = "Walk"}};
    updateFootsteps(f.world, f.physics, nullptr, nullptr, events, static_cast<f32>(kStep));
    CHECK(f.world.get<FootstepsState>(walker).steps == 2);
    // Walking does not step by stride.
    f.physics.setCharacterVelocity(walker, Vec3(3.0f, 0.0f, 0.0f));
    for (int i = 0; i < 60; ++i)
    {
        updateFootsteps(f.world, f.physics, nullptr, nullptr, {}, static_cast<f32>(kStep));
    }
    CHECK(f.world.get<FootstepsState>(walker).steps == 2);
}

TEST_CASE("updateFootsteps does not allocate once the Entities have their state and clips")
{
    reflectAll();
    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("assets", directory.path, MountAccess::ReadWrite) == FileError::None);
    const std::vector<f32> samples = test::constant(0.5f, test::kRate / 10);
    REQUIRE(files.writeFile("assets:/step.wav", test::makeWav(samples, 1, test::kRate)) == FileError::None);
    GroundFixture f;
    AudioWorldDesc audioDesc;
    audioDesc.output = AudioOutput::Offline;
    AudioWorld audio(f.world, files, audioDesc);
    NavWorld navigation(f.world, nullptr);
    AiWorld ai(f.world, navigation, nullptr);
    Footsteps steps;
    steps.stride = 0.1f;
    steps.sounds = {FootstepSound{.surface = "", .clip = AssetRef("assets:/step.wav")}};
    std::array<Entity, 8> walkers{};
    for (u32 i = 0; i < walkers.size(); ++i)
    {
        walkers.at(i) =
            f.world.create(at(Vec3(static_cast<f32>(i), 0.0f, 0.0f)), CharacterController{}, steps);
    }
    f.simulate(0.5);
    updateFootsteps(f.world, f.physics, &audio, &ai, {}, static_cast<f32>(kStep));
    audio.update(kStep);
    for (const Entity walker : walkers)
    {
        f.physics.setCharacterVelocity(walker, Vec3(0.0f, 0.0f, 3.0f));
    }
    const test::ScopedAllocationCounter allocations;
    for (int i = 0; i < 10; ++i)
    {
        updateFootsteps(f.world, f.physics, &audio, &ai, {}, static_cast<f32>(kStep));
    }
    CHECK(allocations.count() == 0);
    CHECK(f.world.get<FootstepsState>(walkers.at(0)).steps == 5);
}

TEST_CASE("Footsteps is saved in scenes with its sounds and its state is not")
{
    reflectAll();
    World world;
    Footsteps steps;
    steps.source = FootstepSource::AnimationEvents;
    steps.sounds = {FootstepSound{.surface = "wood", .clip = AssetRef("assets:/wood.wav")}};
    const Entity walker = world.create(at(Vec3(0.0f)), CharacterController{}, steps, FootstepsState{});
    assignMissingGuids(world);
    SceneSaveOptions options;
    const std::array subset{walker};
    options.subset = std::span<const Entity>(subset);
    const SceneSaveResult saved = saveScene(world, options);
    REQUIRE(saved.ok());
    CHECK(saved.json.find("FootstepsState") == std::string::npos);
    World loaded;
    REQUIRE(loadScene(loaded, saved.json).ok());
    u32 found = 0;
    loaded.query<const Footsteps>().each([&](const Footsteps& read) {
        ++found;
        CHECK(read.source == FootstepSource::AnimationEvents);
        REQUIRE(read.sounds.size() == 1);
        CHECK(read.sounds[0].surface == "wood");
        CHECK(read.sounds[0].clip.path() == "assets:/wood.wav");
    });
    CHECK(found == 1);
}
