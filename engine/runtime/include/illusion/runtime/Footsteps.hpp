#pragma once

/// @file
/// Footsteps (ADR 0068): a character's steps, from the distance it walks or from its animation's events,
/// each playing a sound for the surface type it stands on (CharacterBody::groundSurface) through the
/// AudioWorld and reporting an AI noise that walking and running make heard at different distances.
/// GameSession runs it after CharacterMovement, before the AI step.
///
/// @code
/// illusion::Footsteps steps;
/// steps.sounds = {{"grass", illusion::AssetRef("assets:/audio/step_grass.wav")},
///                 {"", illusion::AssetRef("assets:/audio/step.wav")}}; // any other surface
/// world.emplace<illusion::Footsteps>(player, steps);
/// @endcode

#include <illusion/animation/AnimationService.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/SurfaceType.hpp>
#include <illusion/ecs/Component.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/ecs/Reflection.hpp>

#include <array>
#include <span>
#include <string>
#include <vector>

namespace illusion
{

class AiWorld;
class AudioWorld;
class PhysicsWorld;
class World;

/// What makes a step.
enum class FootstepSource : u8
{
    Stride,          ///< Every Footsteps::stride metres walked on the ground.
    AnimationEvents, ///< Each animation event named Footsteps::event of the Entity's Animators.
};

/// The sound of steps on one surface type (reflected as "illusion.FootstepSound").
struct FootstepSound
{
    std::string surface; ///< A surface type name; empty for every surface without a sound of its own.
    AssetRef clip{};     ///< The audio clip.
};

/// Most sounds of one Footsteps; more are ignored.
inline constexpr u32 kMaxFootstepSounds = 8;

/// Steps of the CharacterController of its Entity: a sound per surface type and an AI noise per step
/// (reflected as "illusion.Footsteps").
struct Footsteps
{
    FootstepSource source = FootstepSource::Stride; ///< What makes a step.
    f32 stride = 0.8f;                              ///< Stride: metres walked on the ground per step.
    std::string event = "footstep"; ///< AnimationEvents: the event of the Entity's or its children's graphs.
    std::vector<FootstepSound> sounds; ///< By surface type (at most kMaxFootstepSounds).
    f32 volume = 1.0f;                 ///< Linear gain of the sounds.
    f32 walkNoise = 7.0f; ///< Distance in m at which AI with hearing 1 hears a walking step; 0 is silent.
    f32 runNoise = 15.0f; ///< Distance in m at which a running step is heard.
    f32 runSpeed = 4.85f; ///< Horizontal speed in m/s from which a step counts as running.
};

/// Runtime state of a Footsteps, added and kept by updateFootsteps() ("illusion.FootstepsState").
struct FootstepsState
{
    f32 distance = 0.0f;                                     ///< Stride: metres walked since the last step.
    u32 steps = 0;                                           ///< Steps taken.
    SurfaceType lastSurface;                                 ///< The surface of the last step.
    bool lastRunning = false;                                ///< The last step was a running one.
    u32 soundCount = 0;                                      ///< Sounds in @ref surfaces and @ref clips.
    std::array<SurfaceType, kMaxFootstepSounds> surfaces{};  ///< Footsteps::sounds' surface types.
    std::array<AudioClipHandle, kMaxFootstepSounds> clips{}; ///< Footsteps::sounds' clips, requested once.
};

/// Reflects Footsteps, FootstepSound and the runtime FootstepsState with @p registry.
void registerFootstepsComponents(ComponentRegistry& registry = ComponentRegistry::instance());

/// The step-taking pass of one update: for every active Footsteps Entity with a character, takes the steps of
/// @p seconds (Stride) or of @p events (AnimationEvents, the animation events of the last update), plays the
/// clip for the ground's surface type on @p audio (spatial, at the feet, bus Sfx; skipped while it loads) and
/// reports a noise to @p ai (team of the Entity's AiStimulus). Either may be null. Allocation-free after the
/// first update of an Entity, which requests its clips.
void updateFootsteps(World& world, const PhysicsWorld& physics, AudioWorld* audio, AiWorld* ai,
                     std::span<const AnimationEvent> events, f32 seconds);

} // namespace illusion

/// Names of FootstepSource values in scene files.
template <>
struct illusion::EnumReflection<illusion::FootstepSource>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Stride", 0},
                                        illusion::EnumValue{"AnimationEvents", 1}};
};
