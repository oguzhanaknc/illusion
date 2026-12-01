// Animated lights and the time of day (ADR 0068): the waves of LightAnimator, its writes to PointLight and
// position, DayNightCycle's clock and day-night state, the GameSession step and the saved scenes.

#include "TestSupport.hpp"

#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/LightAnimation.hpp>
#include <illusion/runtime/GameSession.hpp>

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <span>

using namespace illusion;

namespace
{

Transform at(const Vec3& position)
{
    Transform transform;
    transform.position = position;
    return transform;
}

constexpr f32 kStep = 1.0f / 60.0f;

void reflectAll()
{
    reflectCoreComponents();
    reflectRenderComponents();
    reflectRuntimeStructs();
}

// The campfire of the tech demo: its light flickers around 40 and dances around its place.
LightAnimator fire()
{
    LightAnimator animator;
    animator.intensity = 40.0f;
    animator.wobble = Vec3(0.05f, 0.06f, 0.05f);
    return animator;
}

// What the tech demo module computed by hand for the fire at @p t seconds.
f32 handFlicker(f32 t)
{
    return 0.82f + 0.1f * std::sin(t * 11.0f) + 0.05f * std::sin(t * 23.0f + 1.7f) +
           0.03f * std::sin(t * 41.0f + 0.4f);
}

Vec3 handFirePosition(const Vec3& base, f32 t)
{
    const f32 flicker = handFlicker(t);
    return base + Vec3(0.05f * std::sin(t * 7.3f) + 0.03f * std::sin(t * 17.0f + 0.6f),
                       0.06f * (flicker - 0.82f),
                       0.05f * std::sin(t * 5.9f + 2.1f) + 0.03f * std::sin(t * 13.0f));
}

SkyAtmosphere skyAt(f32 hours)
{
    SkyAtmosphere sky;
    sky.timeOfDay = hours;
    return sky;
}

} // namespace

TEST_CASE("a flickering light follows the wave the tech demo wrote by hand")
{
    World world;
    const Vec3 base(1.0f, 0.8f, -2.0f);
    const Entity light = world.create(at(base), PointLight{}, fire());
    f32 t = 0.0f;
    for (int i = 0; i < 600; ++i)
    {
        updateLightAnimators(world, kStep);
        t += kStep;
        CHECK(world.get<PointLight>(light).intensity ==
              doctest::Approx(40.0f * handFlicker(t)).epsilon(1e-3));
        const Vec3 expected = handFirePosition(base, t);
        const Vec3 position = world.get<Transform>(light).position;
        CHECK(position.x == doctest::Approx(expected.x).epsilon(1e-3));
        CHECK(position.y == doctest::Approx(expected.y).epsilon(1e-3));
        CHECK(position.z == doctest::Approx(expected.z).epsilon(1e-3));
    }
}

TEST_CASE("pulsing lights hum around their level and a phase moves the hum")
{
    World world;
    LightAnimator neon;
    neon.pattern = LightPattern::Pulse;
    neon.intensity = 26.0f;
    neon.level = 0.9f;
    neon.depth = 0.1f;
    neon.frequency = 2.0f / (2.0f * std::numbers::pi_v<f32>);
    const Entity first = world.create(at(Vec3(0.0f)), PointLight{}, neon);
    neon.phase = 1.3f;
    const Entity second = world.create(at(Vec3(0.0f)), PointLight{}, neon);
    f32 t = 0.0f;
    for (int i = 0; i < 300; ++i)
    {
        updateLightAnimators(world, kStep);
        t += kStep;
        CHECK(world.get<PointLight>(first).intensity ==
              doctest::Approx(26.0f * (0.9f + 0.1f * std::sin(t * 2.0f))).epsilon(1e-3));
        CHECK(world.get<PointLight>(second).intensity ==
              doctest::Approx(26.0f * (0.9f + 0.1f * std::sin(t * 2.0f + 1.3f))).epsilon(1e-3));
        CHECK(world.get<Transform>(first).position == Vec3(0.0f));
    }
}

TEST_CASE("a steady light keeps its level and noise stays within its depth, smooth and by seed")
{
    LightAnimator steady;
    steady.pattern = LightPattern::Steady;
    steady.level = 0.7f;
    for (f64 t = 0.0; t < 3.0; t += 0.37)
    {
        CHECK(lightBrightness(steady, t) == doctest::Approx(0.7f));
    }

    LightAnimator noise;
    noise.pattern = LightPattern::Noise;
    noise.level = 0.6f;
    noise.depth = 0.3f;
    noise.frequency = 3.0f;
    LightAnimator other = noise;
    other.seed = 5;
    f32 last = lightBrightness(noise, 0.0);
    bool differs = false;
    f32 smallest = 10.0f;
    f32 largest = -10.0f;
    for (int i = 1; i <= 2000; ++i)
    {
        const f64 t = static_cast<f64>(i) * 0.005;
        const f32 value = lightBrightness(noise, t);
        CHECK(value >= 0.3f - 1e-5f);
        CHECK(value <= 0.9f + 1e-5f);
        CHECK(std::abs(value - last) < 0.05f);
        differs = differs || lightBrightness(other, t) != value;
        smallest = std::min(smallest, value);
        largest = std::max(largest, value);
        last = value;
    }
    CHECK(differs);
    CHECK(largest - smallest > 0.3f);
    CHECK(lightBrightness(noise, 1.234) == lightBrightness(noise, 1.234));
}

TEST_CASE("brightness never drops below zero")
{
    LightAnimator wide;
    wide.level = 0.0f;
    wide.depth = 2.0f;
    for (f64 t = 0.0; t < 2.0; t += 0.01)
    {
        CHECK(lightBrightness(wide, t) >= 0.0f);
    }
}

TEST_CASE("an animator that follows the day and night mixes towards its night intensity with the dusk")
{
    World world;
    LightAnimator lantern;
    lantern.pattern = LightPattern::Steady;
    lantern.level = 1.0f;
    lantern.depth = 0.0f;
    lantern.intensity = 1.5f;
    lantern.nightIntensity = 7.0f;
    lantern.followDayNight = true;
    const Entity light = world.create(at(Vec3(0.0f)), PointLight{}, lantern);
    LightAnimator ignoring = lantern;
    ignoring.followDayNight = false;
    const Entity plain = world.create(at(Vec3(0.0f)), PointLight{}, ignoring);

    updateLightAnimators(world, kStep); // no clock: day
    CHECK(world.get<PointLight>(light).intensity == doctest::Approx(1.5f));

    DayNightState state;
    state.dusk = 0.5f;
    world.create(state);
    updateLightAnimators(world, kStep);
    CHECK(world.get<PointLight>(light).intensity == doctest::Approx(4.25f));
    CHECK(world.get<PointLight>(plain).intensity == doctest::Approx(1.5f));
}

TEST_CASE("the light's position goes back to where another system put it and children sway locally")
{
    World world;
    LightAnimator sway = fire();
    sway.pattern = LightPattern::Steady;
    sway.wobble = Vec3(0.3f, 0.0f, 0.3f);
    const Entity light = world.create(at(Vec3(1.0f, 2.0f, 3.0f)), PointLight{}, sway);
    for (int i = 0; i < 30; ++i)
    {
        updateLightAnimators(world, kStep);
    }
    CHECK(world.get<Transform>(light).position != Vec3(1.0f, 2.0f, 3.0f));
    // Game code moves the light: the sway continues about the new place.
    world.get<Transform>(light).position = Vec3(10.0f, 0.0f, 0.0f);
    updateLightAnimators(world, kStep);
    CHECK(glm::length(world.get<Transform>(light).position - Vec3(10.0f, 0.0f, 0.0f)) < 0.7f);
    CHECK(world.get<LightAnimatorState>(light).basePosition == Vec3(10.0f, 0.0f, 0.0f));

    // Below a parent the LocalTransform sways and the hierarchy places the light.
    const Entity parent = world.create(at(Vec3(5.0f, 0.0f, 0.0f)));
    LocalTransform local;
    local.position = Vec3(0.0f, 1.0f, 0.0f);
    const Entity child = world.create(at(Vec3(5.0f, 1.0f, 0.0f)), local, PointLight{}, sway);
    REQUIRE(setParent(world, child, parent).hasValue());
    HierarchyIndex index;
    for (int i = 0; i < 30; ++i)
    {
        updateLightAnimators(world, kStep);
        updateTransformHierarchy(world, index);
    }
    const Vec3 offset = world.get<LocalTransform>(child).position - Vec3(0.0f, 1.0f, 0.0f);
    CHECK(glm::length(offset) > 0.01f);
    CHECK(glm::length(offset) < 0.7f);
    CHECK(world.get<Transform>(child).position.x == doctest::Approx(5.0f + offset.x).epsilon(1e-3));
    CHECK(world.get<LightAnimatorState>(child).basePosition == Vec3(0.0f, 1.0f, 0.0f));
}

TEST_CASE("inactive lights are not animated and the same steps give the same lights")
{
    World world;
    PointLight dim;
    dim.intensity = 3.0f;
    const Entity off = world.create(at(Vec3(0.0f)), dim, fire(), Inactive{});
    updateLightAnimators(world, kStep);
    CHECK(world.get<PointLight>(off).intensity == 3.0f);

    const auto run = [] {
        World w;
        const Entity light = w.create(at(Vec3(1.0f)), PointLight{}, fire());
        for (int i = 0; i < 500; ++i)
        {
            updateLightAnimators(w, kStep);
        }
        return std::pair{w.get<PointLight>(light).intensity, w.get<Transform>(light).position};
    };
    CHECK(run() == run());
}

TEST_CASE("the clock runs a day in dayLength seconds, wraps and counts the days")
{
    World world;
    DayNightCycle cycle;
    cycle.dayLength = 24.0f; // an hour a second
    const Entity sky = world.create(skyAt(10.0f), cycle);
    updateDayNight(world, 2.0f);
    CHECK(world.get<SkyAtmosphere>(sky).timeOfDay == doctest::Approx(12.0f));
    CHECK(world.get<DayNightState>(sky).days == 0);
    updateDayNight(world, 13.0f);
    CHECK(world.get<SkyAtmosphere>(sky).timeOfDay == doctest::Approx(1.0f));
    CHECK(world.get<DayNightState>(sky).days == 1);

    world.get<DayNightCycle>(sky).speed = 20.0f;
    updateDayNight(world, 0.5f);
    CHECK(world.get<SkyAtmosphere>(sky).timeOfDay == doctest::Approx(11.0f));
    world.get<DayNightCycle>(sky).dayLength = 0.0f;
    updateDayNight(world, 5.0f);
    CHECK(world.get<SkyAtmosphere>(sky).timeOfDay == doctest::Approx(11.0f));
}

TEST_CASE("night falls below nightFalls and breaks above dayBreaks, once each way")
{
    World world;
    DayNightCycle cycle;
    cycle.dayLength = 24.0f;
    const Entity sky = world.create(skyAt(17.0f), cycle);
    u32 lastChanges = 0;
    // From 17 h to 31 h (7 h): night falls near 18.2 h and breaks near 6.1 h.
    f32 fell = -1.0f;
    f32 broke = -1.0f;
    for (int i = 0; i < 1400; ++i)
    {
        updateDayNight(world, 0.01f);
        const DayNightState& state = world.get<DayNightState>(sky);
        if (state.changes != lastChanges)
        {
            lastChanges = state.changes;
            (state.night ? fell : broke) = world.get<SkyAtmosphere>(sky).timeOfDay;
        }
    }
    CHECK(lastChanges == 2);
    CHECK(fell == doctest::Approx(18.19f).epsilon(0.01));
    CHECK(broke == doctest::Approx(6.09f).epsilon(0.01));
    CHECK_FALSE(world.get<DayNightState>(sky).night);
    CHECK(world.get<DayNightState>(sky).days == 1);
}

TEST_CASE("the dusk curve is 0 above duskStart, 1 below duskEnd and smooth between")
{
    World world;
    DayNightCycle cycle;
    cycle.dayLength = 0.0f;
    const Entity sky = world.create(skyAt(12.0f), cycle);
    updateDayNight(world, 0.0f);
    CHECK(world.get<DayNightState>(sky).dusk == 0.0f);
    CHECK(world.get<DayNightState>(sky).sunHeight == doctest::Approx(std::cos(0.6f)));
    world.get<SkyAtmosphere>(sky).timeOfDay = 0.0f;
    updateDayNight(world, 0.0f);
    CHECK(world.get<DayNightState>(sky).dusk == 1.0f);
    CHECK(world.get<DayNightState>(sky).night);
    f32 last = 0.0f;
    for (f32 hours = 14.0f; hours < 20.0f; hours += 0.05f)
    {
        world.get<SkyAtmosphere>(sky).timeOfDay = hours;
        updateDayNight(world, 0.0f);
        const f32 dusk = world.get<DayNightState>(sky).dusk;
        CHECK(dusk >= last);
        last = dusk;
    }
    CHECK(last == 1.0f);
}

TEST_CASE("the day-night and light updates do not allocate once the Entities have their state")
{
    World world;
    DayNightCycle cycle;
    world.create(skyAt(17.0f), cycle);
    std::array<Entity, 16> lights{};
    for (Entity& light : lights)
    {
        light = world.create(at(Vec3(0.0f)), PointLight{}, fire());
    }
    updateDayNight(world, kStep);
    updateLightAnimators(world, kStep);
    const test::ScopedAllocationCounter allocations;
    for (int i = 0; i < 100; ++i)
    {
        updateDayNight(world, kStep);
        updateLightAnimators(world, kStep);
    }
    CHECK(allocations.count() == 0);
}

TEST_CASE("a session advances the sky and animates the lights, the same on every run")
{
    reflectAll();
    const auto run = [](bool paused) {
        test::TempDirectory directory;
        VirtualFileSystem files;
        REQUIRE(files.mount("assets", directory.path, MountAccess::ReadWrite) == FileError::None);
        JobSystem jobs{JobSystemDesc{2, 1024}};
        GameSessionDesc desc;
        desc.jobs = &jobs;
        desc.files = &files;
        desc.audioOutput = AudioOutput::Offline;
        desc.fixedStep = true;
        auto created = GameSession::create(desc);
        REQUIRE(created.hasValue());
        std::unique_ptr<GameSession> session = std::move(*created);
        World& world = session->world();
        DayNightCycle cycle;
        cycle.dayLength = 240.0f; // 0.1 hour a second
        const Entity sky = world.create(skyAt(17.0f), cycle);
        LightAnimator lantern;
        lantern.pattern = LightPattern::Steady;
        lantern.level = 1.0f;
        lantern.intensity = 1.5f;
        lantern.nightIntensity = 7.0f;
        lantern.followDayNight = true;
        const Entity lantern0 = world.create(at(Vec3(0.0f)), PointLight{}, lantern);
        const Entity flame = world.create(at(Vec3(0.0f)), PointLight{}, fire());
        session->start();
        session->setPaused(paused);
        for (int i = 0; i < 600; ++i)
        {
            session->update(1.0 / 60.0);
        }
        struct Result
        {
            f32 hours;
            f32 lantern;
            f32 flame;
            bool night;
        };
        const DayNightState* state = world.tryGet<DayNightState>(sky);
        return Result{world.get<SkyAtmosphere>(sky).timeOfDay, world.get<PointLight>(lantern0).intensity,
                      world.get<PointLight>(flame).intensity, state != nullptr && state->night};
    };
    const auto first = run(false);
    CHECK(first.hours == doctest::Approx(18.0f).epsilon(1e-3)); // ten seconds
    CHECK(first.lantern > 1.5f);
    CHECK(first.lantern < 7.0f);
    CHECK(first.flame > 0.0f);
    const auto again = run(false);
    CHECK(again.hours == first.hours);
    CHECK(again.lantern == first.lantern);
    CHECK(again.flame == first.flame);
    const auto paused = run(true);
    CHECK(paused.hours == doctest::Approx(17.0f));
}

TEST_CASE("LightAnimator and DayNightCycle are saved in scenes and their states are not")
{
    reflectAll();
    World world;
    LightAnimator animator = fire();
    animator.pattern = LightPattern::Noise;
    animator.seed = 9;
    animator.followDayNight = true;
    animator.nightIntensity = 3.0f;
    animator.phase = 0.5f;
    DayNightCycle cycle;
    cycle.dayLength = 120.0f;
    cycle.nightFalls = -0.1f;
    const Entity light = world.create(at(Vec3(0.0f)), PointLight{}, animator, LightAnimatorState{});
    const Entity sky = world.create(skyAt(5.0f), cycle, DayNightState{});
    assignMissingGuids(world);
    SceneSaveOptions options;
    const std::array subset{light, sky};
    options.subset = std::span<const Entity>(subset);
    const SceneSaveResult saved = saveScene(world, options);
    REQUIRE(saved.ok());
    CHECK(saved.json.find("LightAnimatorState") == std::string::npos);
    CHECK(saved.json.find("DayNightState") == std::string::npos);
    World loaded;
    REQUIRE(loadScene(loaded, saved.json).ok());
    u32 lights = 0;
    loaded.query<const LightAnimator>().each([&](const LightAnimator& read) {
        ++lights;
        CHECK(read.pattern == LightPattern::Noise);
        CHECK(read.seed == 9);
        CHECK(read.intensity == 40.0f);
        CHECK(read.wobble == Vec3(0.05f, 0.06f, 0.05f));
        CHECK(read.followDayNight);
        CHECK(read.nightIntensity == 3.0f);
        CHECK(read.phase == 0.5f);
    });
    u32 skies = 0;
    loaded.query<const DayNightCycle>().each([&](const DayNightCycle& read) {
        ++skies;
        CHECK(read.dayLength == 120.0f);
        CHECK(read.nightFalls == doctest::Approx(-0.1f));
    });
    CHECK(lights == 1);
    CHECK(skies == 1);
}
