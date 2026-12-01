#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/LightAnimation.hpp>
#include <illusion/render/SceneComponents.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>

namespace illusion
{
namespace
{

constexpr std::string_view kRequiresLight[] = {"illusion.Transform", "illusion.PointLight"};
constexpr std::string_view kRequiresSky[] = {"illusion.SkyAtmosphere"};
// Entities given their runtime state per pass; more take another pass (only when they appear).
constexpr usize kAddBatch = 64;
constexpr f64 kTwoPi = 2.0 * std::numbers::pi;

// The three waves of a flicker run at these multiples of the main one, with these weights and phases.
constexpr std::array<f64, 3> kFlickerRatio{1.0, 23.0 / 11.0, 41.0 / 11.0};
constexpr std::array<f64, 3> kFlickerWeight{1.0, 0.5, 0.3};
constexpr std::array<f64, 3> kFlickerPhase{0.0, 1.7, 0.4};

// Random values in [-1, 1] at the whole numbers; the same on every platform.
f64 lattice(u32 index, u32 seed) noexcept
{
    u32 h = index * 0x9E3779B1u ^ (seed + 0x85EBCA6Bu) * 0xC2B2AE35u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<f64>(h) / 2147483647.5 - 1.0;
}

f64 valueNoise(f64 x, u32 seed) noexcept
{
    const f64 whole = std::floor(x);
    const f64 fraction = x - whole;
    const f64 blend = fraction * fraction * (3.0 - 2.0 * fraction);
    const auto index = static_cast<u32>(static_cast<i64>(whole));
    return lattice(index, seed) + (lattice(index + 1u, seed) - lattice(index, seed)) * blend;
}

// The wave of a pattern at @p seconds, about -1.8 to 1.8.
f64 wave(const LightAnimator& animator, f64 seconds) noexcept
{
    const f64 angle = kTwoPi * static_cast<f64>(animator.frequency) * seconds;
    const f64 phase = static_cast<f64>(animator.phase);
    switch (animator.pattern)
    {
    case LightPattern::Steady:
        return 0.0;
    case LightPattern::Pulse:
        return std::sin(angle + phase);
    case LightPattern::Noise:
        return valueNoise((angle + phase) / kTwoPi, animator.seed);
    case LightPattern::Flicker:
        break;
    }
    f64 sum = 0.0;
    for (usize i = 0; i < kFlickerRatio.size(); ++i)
    {
        sum += kFlickerWeight.at(i) * std::sin(angle * kFlickerRatio.at(i) + kFlickerPhase.at(i) + phase);
    }
    return sum;
}

// The sway of the light in x and z, natural speeds in radians per second.
Vec3 sway(const LightAnimator& animator, f64 seconds, f32 lift) noexcept
{
    const f64 t = seconds * static_cast<f64>(animator.wobbleSpeed);
    const f64 p = static_cast<f64>(animator.phase);
    const f64 x = std::sin(7.3 * t + p) + 0.6 * std::sin(17.0 * t + 0.6 + p);
    const f64 z = std::sin(5.9 * t + 2.1 + p) + 0.6 * std::sin(13.0 * t + p);
    return {animator.wobble.x * static_cast<f32>(x), animator.wobble.y * lift,
            animator.wobble.z * static_cast<f32>(z)};
}

// The Vec3 that places @p entity: its LocalTransform below a parent, else its Transform (the truth of roots).
Vec3* positionOf(World& world, Entity entity, Transform& transform) noexcept
{
    const Hierarchy* hierarchy = world.tryGet<Hierarchy>(entity);
    if (hierarchy != nullptr && !hierarchy->parent.isNull())
    {
        if (LocalTransform* local = world.tryGet<LocalTransform>(entity))
        {
            return &local->position;
        }
    }
    return &transform.position;
}

template <typename Component, typename State>
void addMissingState(World& world)
{
    for (;;)
    {
        std::array<Entity, kAddBatch> batch{};
        usize count = 0;
        world.query<const Component>().template without<State>().each([&](Entity entity, const Component&) {
            if (count < batch.size())
            {
                batch.at(count++) = entity;
            }
        });
        for (usize i = 0; i < count; ++i)
        {
            world.emplace<State>(batch.at(i), State{});
        }
        if (count < batch.size())
        {
            return;
        }
    }
}

} // namespace

void registerLightAnimationComponents(ComponentRegistry& registry)
{
    reflect<LightAnimator>("illusion.LightAnimator", 1, registry)
        .meta({.displayName = "Light animator",
               .category = "Rendering/Lights",
               .icon = "flare",
               .description =
                   "Flickers, pulses or wavers the intensity and position of the Entity's point light.",
               .docsAnchor = "manual/rendering.md#animated-lights",
               .requiredComponents = kRequiresLight})
        .field("pattern", &LightAnimator::pattern)
        .field("intensity", &LightAnimator::intensity,
               {.description = "Intensity at brightness 1; it replaces the point light's own.", .min = 0.0})
        .field(
            "level", &LightAnimator::level,
            {.description = "Average brightness, a multiple of the intensity.", .min = 0.0, .softMax = 2.0})
        .field("depth", &LightAnimator::depth,
               {.description = "How far the wave swings the brightness.", .min = 0.0, .softMax = 1.0})
        .field("frequency", &LightAnimator::frequency,
               {.description = "Speed of the main wave.", .unit = Unit::Hertz, .min = 0.0, .softMax = 20.0})
        .field("phase", &LightAnimator::phase,
               {.description = "Start of the wave.",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .hint = FieldHint::Angle})
        .field("seed", &LightAnimator::seed, {.description = "Noise: which random sequence."})
        .field("wobble", &LightAnimator::wobble,
               {.description = "How far the light sways (x, z) and rises with the brightness (y).",
                .category = "Position",
                .unit = Unit::Meters,
                .min = 0.0,
                .softMax = 1.0})
        .field("wobbleSpeed", &LightAnimator::wobbleSpeed,
               {.description = "How fast the position sways, a multiple of its natural speed.",
                .category = "Position",
                .min = 0.0,
                .softMax = 4.0})
        .field("followDayNight", &LightAnimator::followDayNight,
               {.description = "Mix towards nightIntensity as the sun sets.", .category = "Day and night"})
        .field("nightIntensity", &LightAnimator::nightIntensity,
               {.description = "Intensity at full night.", .category = "Day and night", .min = 0.0});
    reflectRuntime<LightAnimatorState>("illusion.LightAnimatorState", {.displayName = "Light animator state"},
                                       registry);
    reflect<DayNightCycle>("illusion.DayNightCycle", 1, registry)
        .meta({.displayName = "Day-night cycle",
               .category = "Rendering/Lights",
               .icon = "schedule",
               .description = "Runs the clock of the Entity's sky atmosphere and tells day from night.",
               .docsAnchor = "manual/rendering.md#day-and-night",
               .requiredComponents = kRequiresSky,
               .singleton = true})
        .field("dayLength", &DayNightCycle::dayLength,
               {.description = "Seconds of game time for 24 hours; 0 stops the clock.",
                .unit = Unit::Seconds,
                .min = 0.0,
                .softMax = 3600.0})
        .field("speed", &DayNightCycle::speed,
               {.description = "Multiplier of the clock's speed.", .min = 0.0, .softMax = 100.0})
        .field("duskStart", &DayNightCycle::duskStart,
               {.description = "Sun height at which dusk begins.",
                .category = "Thresholds",
                .min = -1.0,
                .max = 1.0})
        .field("duskEnd", &DayNightCycle::duskEnd,
               {.description = "Sun height at which it is fully dark for the lights.",
                .category = "Thresholds",
                .min = -1.0,
                .max = 1.0})
        .field("nightFalls", &DayNightCycle::nightFalls,
               {.description = "Sun height below which the day turns to night.",
                .category = "Thresholds",
                .min = -1.0,
                .max = 1.0})
        .field("dayBreaks", &DayNightCycle::dayBreaks,
               {.description = "Sun height above which the night turns to day.",
                .category = "Thresholds",
                .min = -1.0,
                .max = 1.0});
    reflectRuntime<DayNightState>("illusion.DayNightState", {.displayName = "Day-night state"}, registry);
}

f32 lightBrightness(const LightAnimator& animator, f64 seconds) noexcept
{
    const f64 value =
        static_cast<f64>(animator.level) + static_cast<f64>(animator.depth) * wave(animator, seconds);
    return static_cast<f32>(std::max(value, 0.0));
}

void updateDayNight(World& world, f32 seconds)
{
    ILL_PROFILE_SCOPE();
    addMissingState<DayNightCycle, DayNightState>(world);
    world.query<const DayNightCycle, SkyAtmosphere, DayNightState>().without<Inactive>().each(
        [&](const DayNightCycle& cycle, SkyAtmosphere& sky, DayNightState& state) {
            if (cycle.dayLength > 0.0f)
            {
                const f32 before = sky.timeOfDay;
                sky.timeOfDay =
                    std::fmod(sky.timeOfDay + (24.0f / cycle.dayLength) * cycle.speed * seconds, 24.0f);
                if (sky.timeOfDay < before)
                {
                    ++state.days;
                }
            }
            state.sunHeight = sky.sunDirection().y;
            const bool night =
                state.night ? state.sunHeight < cycle.dayBreaks : state.sunHeight < cycle.nightFalls;
            if (night != state.night)
            {
                state.night = night;
                ++state.changes;
            }
            const f32 span = cycle.duskEnd - cycle.duskStart;
            const f32 x = span != 0.0f ? std::clamp((state.sunHeight - cycle.duskStart) / span, 0.0f, 1.0f)
                                       : (state.sunHeight < cycle.duskStart ? 1.0f : 0.0f);
            state.dusk = x * x * (3.0f - 2.0f * x);
        });
}

void updateLightAnimators(World& world, f32 seconds)
{
    ILL_PROFILE_SCOPE();
    addMissingState<LightAnimator, LightAnimatorState>(world);
    f32 dusk = 0.0f;
    bool found = false;
    world.query<const DayNightState>().without<Inactive>().each([&](const DayNightState& state) {
        if (!found)
        {
            found = true;
            dusk = state.dusk;
        }
    });
    world.query<const LightAnimator, LightAnimatorState, PointLight, Transform>().without<Inactive>().each(
        [&](Entity entity, const LightAnimator& animator, LightAnimatorState& state, PointLight& light,
            Transform& transform) {
            state.time += static_cast<f64>(seconds);
            const f64 value = wave(animator, state.time);
            state.brightness = lightBrightness(animator, state.time);
            const f32 base = animator.followDayNight
                                 ? animator.intensity + (animator.nightIntensity - animator.intensity) * dusk
                                 : animator.intensity;
            light.intensity = base * state.brightness;

            Vec3& position = *positionOf(world, entity, transform);
            if (!state.placed || position != state.writtenPosition)
            {
                state.basePosition = position;
                state.placed = true;
            }
            position = state.basePosition +
                       sway(animator, state.time, static_cast<f32>(static_cast<f64>(animator.depth) * value));
            state.writtenPosition = position;
        });
}

} // namespace illusion
