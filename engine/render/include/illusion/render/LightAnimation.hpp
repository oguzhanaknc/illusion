#pragma once

/// @file
/// Animated lights and the time of day (ADR 0068). A saved LightAnimator drives the PointLight of its Entity
/// (intensity and position) with a flicker, a pulse or noise, for fires, neon and torches; a saved
/// DayNightCycle runs the clock of the SkyAtmosphere of its Entity and tells day from night (DayNightState),
/// and the lights that follow it dim in the day and brighten at dusk. Both are deterministic: the same steps
/// give the same lights. GameSession runs them after the Characters step, before the AI step.
///
/// @code
/// illusion::LightAnimator fire;
/// fire.intensity = 40.0f; // the PointLight's intensity is replaced by this times the flicker
/// fire.wobble = illusion::Vec3(0.05f, 0.06f, 0.05f);
/// world.create(illusion::Transform{}, illusion::PointLight{}, fire);
/// world.create(illusion::SkyAtmosphere{}, illusion::DayNightCycle{.dayLength = 360.0f});
/// // every update, with the seconds of the game clock:
/// illusion::updateDayNight(world, seconds);
/// illusion::updateLightAnimators(world, seconds);
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Component.hpp>
#include <illusion/ecs/Reflection.hpp>

#include <array>

namespace illusion
{

class World;

/// The shape of a LightAnimator's brightness over time.
enum class LightPattern : u8
{
    Steady,  ///< No change: the brightness is level times the intensity.
    Flicker, ///< Three sine waves of different speeds added: a fire.
    Pulse,   ///< One sine wave: neon humming.
    Noise,   ///< Smooth random values from seed: a failing lamp.
};

/// Changes the intensity and position of the PointLight of its Entity every update (reflected as
/// "illusion.LightAnimator"): brightness = level + depth times the wave of the pattern, and the intensity
/// written to the PointLight is intensity (or, following the day and night, the mix of intensity and
/// nightIntensity) times the brightness.
struct LightAnimator
{
    LightPattern pattern = LightPattern::Flicker; ///< The shape of the wave.
    f32 intensity = 10.0f; ///< Intensity of the PointLight at brightness 1; replaces its own.
    f32 level = 0.82f;     ///< Average brightness, a multiple of the intensity.
    f32 depth = 0.1f;      ///< How far the wave swings the brightness; Flicker swings up to 1.8 times it.
    f32 frequency = 1.7507044f; ///< Speed of the main wave in Hz (11 radians per second).
    f32 phase = 0.0f;           ///< Start of the wave in radians; give each lamp of a row another one.
    u32 seed = 0;               ///< Noise: which random sequence.
    /// Metres the light moves about its starting point: x and z sway with two waves each, y rises with the
    /// brightness (metres per unit of brightness above level). Zero keeps the light where it is.
    Vec3 wobble{0.0f};
    f32 wobbleSpeed = 1.0f; ///< How fast the position sways, a multiple of its natural speed.
    bool followDayNight =
        false; ///< Mix intensity towards nightIntensity as the sun sets (DayNightState::dusk).
    f32 nightIntensity = 10.0f; ///< Intensity at full night when followDayNight is set.
};

/// Runtime state of a LightAnimator, added and kept by updateLightAnimators()
/// ("illusion.LightAnimatorState").
struct LightAnimatorState
{
    f64 time = 0.0;             ///< Seconds the animator has run.
    f32 brightness = 1.0f;      ///< The brightness of the last update.
    bool placed = false;        ///< basePosition and writtenPosition are set.
    Vec3 basePosition{0.0f};    ///< Where the light sits without the wobble.
    Vec3 writtenPosition{0.0f}; ///< The position the last update wrote; another value moves basePosition.
};

/// A clock on the SkyAtmosphere of its Entity (reflected as "illusion.DayNightCycle"): it advances the
/// sky's timeOfDay and keeps its DayNightState. Sun heights are the sine of the sun's elevation, 1 at
/// noon and below 0 at night.
struct DayNightCycle
{
    f32 dayLength = 360.0f; ///< Seconds of game time for 24 hours; 0 stops the clock.
    f32 speed = 1.0f;       ///< Multiplier of the clock's speed that game code may change (20: fast forward).
    f32 duskStart = 0.15f;  ///< Sun height at which dusk begins (DayNightState::dusk 0); above duskEnd.
    f32 duskEnd = -0.1f;    ///< Sun height at which it is fully dark for the lights (dusk 1).
    f32 nightFalls = -0.04f; ///< Sun height below which the day turns to night.
    f32 dayBreaks = 0.02f;   ///< Sun height above which the night turns to day; above nightFalls.
};

/// Runtime state of a DayNightCycle, added and kept by updateDayNight() ("illusion.DayNightState").
struct DayNightState
{
    bool night = false;   ///< It is night (with the hysteresis of nightFalls and dayBreaks).
    f32 sunHeight = 1.0f; ///< Sine of the sun's elevation.
    f32 dusk = 0.0f;      ///< 0 by day, 1 at night: the curve lights that follow the day and night use.
    u32 changes = 0;      ///< How many times it turned from day to night or back since the state was made.
    u32 days = 0;         ///< How many times the clock passed midnight.
};

/// Reflects LightAnimator and its state, DayNightCycle and DayNightState with @p registry; the render
/// Components do it already.
void registerLightAnimationComponents(ComponentRegistry& registry = ComponentRegistry::instance());

/// The brightness (level + depth times the wave) of @p animator after @p seconds of its own time; at least 0.
[[nodiscard]] f32 lightBrightness(const LightAnimator& animator, f64 seconds) noexcept;

/// Advances every active DayNightCycle by @p seconds of game time and updates its DayNightState.
/// Allocation-free after the first update of an Entity, which adds the state.
void updateDayNight(World& world, f32 seconds);

/// Animates every active LightAnimator with a PointLight and Transform by @p seconds of game time, after
/// updateDayNight(). Allocation-free after the first update of an Entity, which adds the state.
void updateLightAnimators(World& world, f32 seconds);

} // namespace illusion

/// Names of LightPattern values in scene files.
template <>
struct illusion::EnumReflection<illusion::LightPattern>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Steady", 0}, illusion::EnumValue{"Flicker", 1},
                                        illusion::EnumValue{"Pulse", 2}, illusion::EnumValue{"Noise", 3}};
};
