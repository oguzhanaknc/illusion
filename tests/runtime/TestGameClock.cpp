// The game clock of GameSession (ADR 0068): pause and time scale, set by modules through SceneService or by
// the host.

#include "TestSupport.hpp"
#include "physics/PhysicsTestSupport.hpp"

#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/modules/ModuleHost.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/particles/ParticleWorld.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/ProjectSettings.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <doctest/doctest.h>

#include <limits>
#include <memory>
#include <optional>

using namespace illusion;
using test::at;
using test::body;
using test::box;

namespace
{

constexpr f64 kStep = 1.0 / 60.0;

// What the clock module saw in its last update, and what it is asked to do in its next one.
struct ClockLog
{
    i32 updates = 0;
    f64 argument = -1.0; // deltaSeconds of update()
    f64 real = -1.0;
    f64 game = -1.0;
    bool paused = false;
    f32 timeScale = 0.0f;
    std::optional<bool> pause;
    std::optional<f32> scale;
};

ClockLog g_clock;

bool loadClock(ModuleContext&)
{
    return true;
}

void updateClock(ModuleContext& context, f64 deltaSeconds)
{
    ++g_clock.updates;
    g_clock.argument = deltaSeconds;
    g_clock.real = context.realDeltaSeconds();
    g_clock.game = context.gameDeltaSeconds();
    if (SceneService* scenes = context.service<SceneService>())
    {
        if (g_clock.pause)
        {
            scenes->setPaused(*g_clock.pause);
            g_clock.pause.reset();
        }
        if (g_clock.scale)
        {
            scenes->setTimeScale(*g_clock.scale);
            g_clock.scale.reset();
        }
        g_clock.paused = scenes->isPaused();
        g_clock.timeScale = scenes->timeScale();
    }
}

constexpr ModuleApi kClockModule =
    makeModuleApi("clock_test", "1.0.0", {.load = &loadClock, .update = &updateClock});

// A started fixed-step session with the clock module, a crate falling from 5 m and four sparks that fall with
// gravity.
struct ClockFixture
{
    explicit ClockFixture(const ProjectSettings& settings = {})
    {
        reflectCoreComponents();
        reflectPhysicsComponents();
        reflectAudioComponents();
        reflectParticleComponents();
        reflectRuntimeStructs();
        g_clock = {};
        REQUIRE(files.mount("assets", directory.path, MountAccess::ReadWrite) == FileError::None);
        REQUIRE_FALSE(modules.add(kClockModule));
        GameSessionDesc desc;
        desc.jobs = &jobs;
        desc.files = &files;
        desc.modules = &modules;
        desc.settings = settings;
        desc.audioOutput = AudioOutput::Offline;
        desc.fixedStep = true;
        auto created = GameSession::create(desc);
        REQUIRE(created.hasValue());
        session = std::move(*created);
        World& world = session->world();
        test::createGround(world);
        crate = world.create(at(Vec3(0.0f, 5.0f, 0.0f)), body(MotionType::Dynamic), box(Vec3(0.5f)));
        ParticleEmitter emitter;
        emitter.rate = 0.0f;
        emitter.burst = 4;
        emitter.speedMin = 0.0f;
        emitter.speedMax = 0.0f;
        emitter.lifetimeMin = 10.0f;
        emitter.lifetimeMax = 10.0f;
        emitter.gravityFactor = 1.0f;
        sparks = world.create(at(Vec3(2.0f, 5.0f, 0.0f)), emitter);
        session->start();
    }

    void update(int count)
    {
        for (int i = 0; i < count; ++i)
        {
            session->update(kStep);
        }
    }

    [[nodiscard]] f32 crateHeight() { return session->world().get<Transform>(crate).position.y; }
    [[nodiscard]] f32 sparkHeight() { return session->world().get<ParticlePool>(sparks).position(0).y; }

    test::TempDirectory directory;
    VirtualFileSystem files;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    ModuleHost modules{jobs};
    std::unique_ptr<GameSession> session;
    Entity crate{};
    Entity sparks{};
};

} // namespace

TEST_CASE("a paused game session stands still while modules run on real time, and resumes where it stopped")
{
    ClockFixture paused;
    paused.update(30);
    CHECK(g_clock.real == kStep);
    CHECK(g_clock.game == kStep);
    CHECK(g_clock.argument == kStep);

    // The module pauses the game; the update it asks in still runs.
    g_clock.pause = true;
    paused.update(1);
    CHECK(g_clock.game == kStep);
    CHECK(paused.session->isPaused());
    const f32 crate = paused.crateHeight();
    const f32 spark = paused.sparkHeight();
    const f64 gameTime = paused.session->time();
    const u64 steps = paused.session->physics().stepCount();
    CHECK(crate < 5.0f);
    CHECK(spark < 5.0f);

    paused.update(20);
    CHECK(g_clock.updates == 51);
    CHECK(g_clock.argument == kStep);
    CHECK(g_clock.real == kStep);
    CHECK(g_clock.game == 0.0);
    CHECK(g_clock.paused);
    CHECK(paused.crateHeight() == crate);
    CHECK(paused.sparkHeight() == spark);
    CHECK(paused.session->physics().stepCount() == steps);
    CHECK(paused.session->time() == gameTime);
    CHECK(paused.session->realTime() == doctest::Approx(51.0 * kStep));
    CHECK(paused.session->audio().isGamePaused());
    CHECK(paused.session->updateCount() == 51);

    // Resumed from the next update on: the game goes on as if the pause had not been.
    g_clock.pause = false;
    paused.update(1);
    CHECK(g_clock.game == 0.0);
    CHECK_FALSE(paused.session->isPaused());
    paused.update(29);
    CHECK(g_clock.game == kStep);
    CHECK_FALSE(paused.session->audio().isGamePaused());

    ClockFixture straight;
    straight.update(60);
    CHECK(paused.crateHeight() == straight.crateHeight());
    CHECK(paused.sparkHeight() == straight.sparkHeight());
    CHECK(paused.session->physics().stepCount() == straight.session->physics().stepCount());
    CHECK(paused.session->time() == doctest::Approx(straight.session->time()));
}

TEST_CASE("the host pauses a game session and a time scale of 0 stands it still too")
{
    ClockFixture f;
    f.update(10);
    f.session->setPaused(true);
    CHECK(f.session->scenes().isPaused());
    const f32 crate = f.crateHeight();
    f.update(5);
    CHECK(f.crateHeight() == crate);
    f.session->setPaused(false);
    f.session->setTimeScale(0.0f);
    f.update(5);
    CHECK(f.crateHeight() == crate);
    CHECK(g_clock.game == 0.0);
    CHECK(f.session->audio().isGamePaused());
    f.session->setTimeScale(1.0f);
    f.update(5);
    CHECK(f.crateHeight() < crate);
}

TEST_CASE("the time scale slows and speeds every simulation step and the modules' game time")
{
    SUBCASE("half speed: two updates move the game as far as one")
    {
        ClockFixture slow;
        g_clock.scale = 0.5f;
        slow.update(1);
        CHECK(g_clock.timeScale == 0.5f);
        slow.update(40);
        CHECK(g_clock.game == kStep * 0.5);
        CHECK(g_clock.real == kStep);
        ClockFixture straight;
        straight.update(21);
        CHECK(slow.session->physics().stepCount() == straight.session->physics().stepCount());
        CHECK(slow.crateHeight() == straight.crateHeight());
        CHECK(slow.session->time() == doctest::Approx(straight.session->time()));
        CHECK(slow.session->realTime() == doctest::Approx(41.0 * kStep));
    }
    SUBCASE("double speed: one update moves the game as far as two")
    {
        ClockFixture fast;
        fast.session->setTimeScale(2.0f);
        fast.update(10);
        CHECK(g_clock.game == kStep * 2.0);
        ClockFixture straight;
        straight.update(20);
        CHECK(fast.session->physics().stepCount() == straight.session->physics().stepCount());
        CHECK(fast.crateHeight() == straight.crateHeight());
    }
}

TEST_CASE("the time scale is clamped to 0 to kMaxTimeScale and ignores values that are not finite")
{
    ClockFixture f;
    SceneService& scenes = f.session->scenes();
    CHECK(scenes.timeScale() == 1.0f);
    scenes.setTimeScale(10.0f);
    CHECK(scenes.timeScale() == kMaxTimeScale);
    scenes.setTimeScale(-1.0f);
    CHECK(scenes.timeScale() == 0.0f);
    scenes.setTimeScale(0.25f);
    scenes.setTimeScale(std::numeric_limits<f32>::quiet_NaN());
    scenes.setTimeScale(std::numeric_limits<f32>::infinity());
    CHECK(f.session->timeScale() == 0.25f);
}

TEST_CASE("a game session pauses the audio buses its settings mark pausable")
{
    ProjectSettings settings;
    settings.audio.pausableBuses[static_cast<usize>(AudioBus::Sfx)] = false;
    settings.audio.pausableBuses[static_cast<usize>(AudioBus::Music)] = true;
    ClockFixture f(settings);
    CHECK_FALSE(f.session->audio().isBusPausable(AudioBus::Sfx));
    CHECK(f.session->audio().isBusPausable(AudioBus::Music));
    CHECK(f.session->audio().isBusPausable(AudioBus::Ambience));
    CHECK_FALSE(f.session->audio().isBusPausable(AudioBus::Ui));
    f.session->setPaused(true);
    f.update(1);
    CHECK(f.session->audio().isGamePaused());
    CHECK_FALSE(f.session->audio().isBusPaused(AudioBus::Music)); // paused with the game, not by its own flag
}
