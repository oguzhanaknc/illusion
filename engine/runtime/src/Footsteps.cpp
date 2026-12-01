#include "CharacterBodies.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/ai/AiWorld.hpp>
#include <illusion/ai/Perception.hpp>
#include <illusion/audio/AudioWorld.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/StructRegistry.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/runtime/Footsteps.hpp>

#include <algorithm>
#include <string_view>

namespace illusion
{
namespace
{

constexpr std::string_view kRequiresController[] = {"illusion.Transform", "illusion.CharacterController"};
// Entities given their runtime state per pass; more take another pass (only when they appear).
constexpr usize kAddBatch = 64;

void addMissingState(World& world, AudioWorld* audio)
{
    for (;;)
    {
        std::array<Entity, kAddBatch> batch{};
        usize count = 0;
        world.query<const Footsteps>().without<FootstepsState>().each([&](Entity entity, const Footsteps&) {
            if (count < batch.size())
            {
                batch.at(count++) = entity;
            }
        });
        for (usize i = 0; i < count; ++i)
        {
            const Entity entity = batch.at(i);
            const Footsteps& footsteps = world.get<Footsteps>(entity);
            FootstepsState state;
            state.soundCount = static_cast<u32>(std::min<usize>(footsteps.sounds.size(), kMaxFootstepSounds));
            for (u32 sound = 0; sound < state.soundCount; ++sound)
            {
                const FootstepSound& entry = footsteps.sounds[sound];
                state.surfaces.at(sound) = SurfaceType::fromName(entry.surface);
                if (audio != nullptr && entry.clip)
                {
                    state.clips.at(sound) = audio->requestClip(entry.clip.path());
                }
            }
            world.emplace<FootstepsState>(entity, state);
        }
        if (count < batch.size())
        {
            return;
        }
    }
}

// The clip for steps on @p surface: its own, else the one for every surface; invalid for none.
AudioClipHandle clipFor(const FootstepsState& state, SurfaceType surface) noexcept
{
    AudioClipHandle fallback{};
    for (u32 i = 0; i < state.soundCount; ++i)
    {
        if (state.surfaces.at(i) == surface && surface.valid())
        {
            return state.clips.at(i);
        }
        if (!state.surfaces.at(i).valid() && !fallback.valid())
        {
            fallback = state.clips.at(i);
        }
    }
    return fallback;
}

struct Step
{
    Entity entity;
    Vec3 position{0.0f};
    SurfaceType surface;
    bool running = false;
};

void takeStep(const World& world, const Footsteps& footsteps, FootstepsState& state, AudioWorld* audio,
              AiWorld* ai, const Step& step)
{
    ++state.steps;
    state.lastSurface = step.surface;
    state.lastRunning = step.running;
    const AudioClipHandle clip = clipFor(state, step.surface);
    if (audio != nullptr && clip.valid() && audio->clipState(clip) == AssetState::Ready)
    {
        AudioPlayParams params;
        params.volume = footsteps.volume;
        params.spatial = true;
        params.position = step.position;
        static_cast<void>(audio->playOneShot(clip, params));
    }
    const f32 radius = step.running ? footsteps.runNoise : footsteps.walkNoise;
    if (ai != nullptr && radius > 0.0f)
    {
        AiNoise noise;
        noise.position = step.position;
        noise.radius = radius;
        noise.instigator = step.entity;
        if (const AiStimulus* stimulus = world.tryGet<AiStimulus>(step.entity))
        {
            noise.team = stimulus->team;
        }
        static_cast<void>(ai->reportNoise(noise));
    }
}

} // namespace

void registerFootstepsComponents(ComponentRegistry& registry)
{
    reflectStruct<FootstepSound>("illusion.FootstepSound", 1, registry.structs())
        .meta({.displayName = "Footstep sound", .docsAnchor = "manual/characters.md#footsteps"})
        .field("surface", &FootstepSound::surface,
               {.description = "Surface type; empty for every surface without a sound of its own."})
        .field("clip", &FootstepSound::clip, {.assetKind = AssetKind::AudioClip});
    reflect<Footsteps>("illusion.Footsteps", 1, registry)
        .meta({.displayName = "Footsteps",
               .category = "Physics",
               .icon = "footprint",
               .description = "Plays a sound per surface type and makes an AI noise for each step.",
               .docsAnchor = "manual/characters.md#footsteps",
               .requiredComponents = kRequiresController})
        .field("source", &Footsteps::source)
        .field("stride", &Footsteps::stride,
               {.description = "Stride: distance walked per step.", .unit = Unit::Meters, .min = 0.0})
        .field("event", &Footsteps::event, {.description = "AnimationEvents: the animation event of a step."})
        .field("sounds", &Footsteps::sounds, {.description = "Sounds by surface type."})
        .field("volume", &Footsteps::volume, {.min = 0.0, .softMax = 2.0})
        .field("walkNoise", &Footsteps::walkNoise,
               {.description = "Distance at which AI hears a walking step; 0 is silent.",
                .unit = Unit::Meters,
                .min = 0.0})
        .field(
            "runNoise", &Footsteps::runNoise,
            {.description = "Distance at which AI hears a running step.", .unit = Unit::Meters, .min = 0.0})
        .field("runSpeed", &Footsteps::runSpeed,
               {.description = "Horizontal speed from which a step counts as running.",
                .unit = Unit::MetersPerSecond,
                .min = 0.0});
    reflectRuntime<FootstepsState>("illusion.FootstepsState", {.displayName = "Footsteps state"}, registry);
}

void updateFootsteps(World& world, const PhysicsWorld& physics, AudioWorld* audio, AiWorld* ai,
                     std::span<const AnimationEvent> events, f32 seconds)
{
    ILL_PROFILE_SCOPE();
    addMissingState(world, audio);
    world.query<const Transform, const Footsteps, FootstepsState>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const Footsteps& footsteps, FootstepsState& state) {
            const CharacterBody* body = world.tryGet<CharacterBody>(entity);
            if (body == nullptr || body->id == CharacterBody::kInvalidId)
            {
                return;
            }
            const Vec3 velocity = physics.characterVelocity(entity);
            const f32 speed = glm::length(Vec2(velocity.x, velocity.z));
            Step step;
            step.entity = entity;
            step.position = transform.position;
            step.surface = body->groundSurface;
            step.running = speed > footsteps.runSpeed;
            if (footsteps.source == FootstepSource::Stride)
            {
                if (!(footsteps.stride > 0.0f) || !physics.isCharacterGrounded(entity))
                {
                    return;
                }
                state.distance += speed * seconds;
                if (state.distance < footsteps.stride)
                {
                    return;
                }
                state.distance -= footsteps.stride;
                takeStep(world, footsteps, state, audio, ai, step);
                return;
            }
            for (const AnimationEvent& event : events)
            {
                if (event.name == footsteps.event && detail::partOf(world, event.entity, entity))
                {
                    takeStep(world, footsteps, state, audio, ai, step);
                }
            }
        });
}

} // namespace illusion
