#include "Effects.hpp"

#include "Damage.hpp"

#include <illusion/audio/AudioService.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Persistent.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/particles/ParticleService.hpp>
#include <illusion/physics/HitVolumes.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsTypes.hpp>
#include <illusion/physics/Ragdoll.hpp>
#include <illusion/render/DecalService.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr u32 kMaxEffectRoots = 16;
constexpr u32 kFlashParticles = 6;
constexpr u32 kTracerParticles = 18;
constexpr u32 kSparkParticles = 14;
constexpr u32 kDustParticles = 5;
constexpr u32 kFireParticles = 60;
constexpr u32 kSmokeParticles = 30;
constexpr f32 kExplosionDecalSize = 4.0f;
constexpr f32 kBulletHoleSize = 0.16f;
constexpr f32 kMusicFadeSeconds = 1.5f;

// The rotation that turns +y onto @p direction (emitters spread about their +y).
Quat towards(const Vec3& direction)
{
    const Vec3 up(0.0f, 1.0f, 0.0f);
    const Vec3 axis = glm::cross(up, direction);
    const f32 sine = glm::length(axis);
    const f32 cosine = glm::dot(up, direction);
    if (sine < 1e-5f)
    {
        return cosine > 0.0f ? Quat(1.0f, 0.0f, 0.0f, 0.0f) : Quat(0.0f, 1.0f, 0.0f, 0.0f);
    }
    return glm::angleAxis(std::atan2(sine, cosine), axis / sine);
}

// Moves the emitter @p which to @p position facing @p direction and emits @p count particles there.
void burst(ModuleContext& context, const Effects& effects, Emitter which, const Vec3& position,
           const Vec3& direction, u32 count)
{
    ParticleService* particles = context.service<ParticleService>();
    const Entity emitter = effects.emitters.at(static_cast<u32>(which));
    World& world = context.world();
    Transform* transform = world.isAlive(emitter) ? world.tryGet<Transform>(emitter) : nullptr;
    if (particles == nullptr || transform == nullptr)
    {
        return;
    }
    transform->position = position;
    transform->rotation = towards(direction);
    static_cast<void>(particles->emit(emitter, count));
}

// The level's music: the scene's "Music" Entity with a MusicTrack.
Entity findMusic(ModuleContext& context)
{
    const SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return Entity{};
    }
    const Entity music = scenes->find(kMusicName);
    return context.world().isAlive(music) && context.world().has<MusicTrack>(music) ? music : Entity{};
}

void startMusic(ModuleContext& context, Effects& effects)
{
    effects.music = findMusic(context);
    effects.combatMusic = false;
    AudioService* audio = context.service<AudioService>();
    if (audio != nullptr && !effects.music.isNull())
    {
        static_cast<void>(
            audio->playMusic(effects.music, musicSection(kCombatMusicSeconds), kMusicFadeSeconds));
    }
}

} // namespace

Effects startEffects(ModuleContext& context)
{
    Effects effects{};
    World& world = context.world();
    SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return effects;
    }
    if (!world.isAlive(scenes->find(kEmitterNames.front())))
    {
        std::vector<Entity> created(kMaxEffectRoots);
        const std::optional<u32> count = scenes->instantiate(kEffectsScene, created);
        if (!count)
        {
            ILL_LOG_WARN("Shooter", "no effects: {}", scenes->lastError());
        }
        for (const Entity entity : std::span(created).first(std::min(count.value_or(0u), kMaxEffectRoots)))
        {
            if (parentOf(world, entity).isNull() && !world.has<Persistent>(entity))
            {
                world.emplace<Persistent>(entity);
            }
        }
    }
    for (u32 i = 0; i < kEmitterCount; ++i)
    {
        effects.emitters.at(i) = scenes->find(kEmitterNames.at(i));
    }
    // The pools exist from the start, so a burst never changes the structure of the World.
    if (ParticleService* particles = context.service<ParticleService>())
    {
        for (const Entity emitter : effects.emitters)
        {
            static_cast<void>(particles->emit(emitter, 0));
        }
    }
    effects.muzzleLight = scenes->find(kMuzzleLightName);
    if (PointLight* light =
            world.isAlive(effects.muzzleLight) ? world.tryGet<PointLight>(effects.muzzleLight) : nullptr)
    {
        effects.muzzleIntensity = light->intensity;
        light->intensity = 0.0f;
    }
    if (AudioService* audio = context.service<AudioService>())
    {
        for (u32 i = 0; i < kSoundCount; ++i)
        {
            effects.clips.at(i) = audio->requestClip(kSoundFiles.at(i), AudioClipMode::Decode);
        }
    }
    if (DecalService* decals = context.service<DecalService>())
    {
        effects.bulletHole =
            decals->material(AssetRef("assets:/materials/bullet_hole.material")).valueOr(DecalMaterial{});
        effects.scorch =
            decals->material(AssetRef("assets:/materials/scorch.material")).valueOr(DecalMaterial{});
    }
    startMusic(context, effects);
    return effects;
}

void enterEffects(ModuleContext& context, Effects& effects)
{
    effects.sinceShot = 1.0e6f;
    startMusic(context, effects);
}

Effects* findEffects(World& world)
{
    Effects* found = nullptr;
    world.query<Effects>().each([&found](Entity, Effects& effects) { found = &effects; });
    return found;
}

bool marksSurface(const World& world, Entity entity)
{
    return world.isAlive(entity) && !world.has<HitVolumes>(entity) && !world.has<Health>(entity) &&
           !world.has<CharacterController>(entity) && !world.has<Ragdoll>(entity);
}

void playSound(ModuleContext& context, Effects& effects, Sound sound, const Vec3& position)
{
    AudioService* audio = context.service<AudioService>();
    const u32 index = static_cast<u32>(sound);
    if (audio == nullptr || audio->clipState(effects.clips.at(index)) != AssetState::Ready)
    {
        return;
    }
    AudioPlayParams params;
    params.spatial = true;
    params.position = position;
    params.minDistance = 2.0f;
    params.maxDistance = 120.0f;
    params.reverbSend = 0.2f;
    static_cast<void>(audio->playOneShot(effects.clips.at(index), params));
    ++effects.counts.sounds;
    ++effects.counts.bySound.at(index);
}

void shotEffect(ModuleContext& context, Effects& effects, const Vec3& muzzle, const Vec3& direction,
                const Vec3& end, Sound sound, const RaycastHit* hit)
{
    World& world = context.world();
    burst(context, effects, Emitter::MuzzleFlash, muzzle, direction, kFlashParticles);
    ++effects.counts.shots;
    effects.sinceShot = 0.0f;
    if (Transform* light =
            world.isAlive(effects.muzzleLight) ? world.tryGet<Transform>(effects.muzzleLight) : nullptr)
    {
        light->position = muzzle + direction * 0.3f;
        effects.lightLeft = kMuzzleLightSeconds;
    }
    // The tracer: a streak of particles along the last metres of the shot, the box of the emitter laid along
    // it.
    const f32 length = glm::length(end - muzzle);
    const Entity tracer = effects.emitters.at(static_cast<u32>(Emitter::Tracer));
    if (ParticleEmitter* emitter =
            length > 0.5f && world.isAlive(tracer) ? world.tryGet<ParticleEmitter>(tracer) : nullptr)
    {
        const f32 streak = std::min(length, kTracerLength);
        const f32 along = std::min(length * 0.5f, 2.0f);
        emitter->boxExtents = Vec3(0.01f, streak * 0.5f, 0.01f);
        burst(context, effects, Emitter::Tracer, muzzle + direction * (along + streak * 0.5f), direction,
              kTracerParticles);
        ++effects.counts.tracers;
    }
    playSound(context, effects, sound, muzzle);
    if (hit == nullptr)
    {
        return;
    }
    const Vec3 normal = glm::length(hit->normal) > 0.5f ? glm::normalize(hit->normal) : -direction;
    burst(context, effects, Emitter::Sparks, hit->point, normal, kSparkParticles);
    burst(context, effects, Emitter::Dust, hit->point + normal * 0.05f, normal, kDustParticles);
    ++effects.counts.impacts;
    playSound(context, effects, Sound::Impact, hit->point);
    DecalService* decals = context.service<DecalService>();
    if (decals == nullptr || !marksSurface(world, hit->entity))
    {
        return;
    }
    const RigidBody* body = world.tryGet<RigidBody>(hit->entity);
    const bool moves = body != nullptr && body->motionType != MotionType::Static;
    const u32 serial = effects.counts.decals;
    DecalSpawn hole;
    hole.material = effects.bulletHole;
    hole.position = hit->point;
    hole.rotation = decalRotation(normal, static_cast<f32>(serial) * 2.3999632f); // the golden angle
    hole.size = Vec3(kBulletHoleSize, kBulletHoleSize, 0.1f);
    hole.lifetime = kBulletHoleSeconds;
    hole.fadeOutSeconds = 2.0f;
    hole.variant = serial % 4u;
    hole.attachTo = moves ? hit->entity : Entity{};
    const Expected<DecalHandle, DecalError> spawned = decals->spawn(hole);
    effects.counts.decals += spawned ? 1u : 0u;
}

void explosionEffect(ModuleContext& context, Effects& effects, const Vec3& position)
{
    const Vec3 up(0.0f, 1.0f, 0.0f);
    burst(context, effects, Emitter::ExplosionFire, position + up * 0.8f, up, kFireParticles);
    burst(context, effects, Emitter::ExplosionSmoke, position + up * 1.2f, up, kSmokeParticles);
    burst(context, effects, Emitter::Sparks, position + up * 0.5f, up, kSparkParticles * 3u);
    ++effects.counts.explosions;
    playSound(context, effects, Sound::Explosion, position);
    if (DecalService* decals = context.service<DecalService>())
    {
        DecalSpawn mark;
        mark.material = effects.scorch;
        mark.position = position;
        mark.rotation = decalRotation(up, 0.7f);
        mark.size = Vec3(kExplosionDecalSize, kExplosionDecalSize, 1.0f);
        const Expected<DecalHandle, DecalError> spawned = decals->spawn(mark);
        effects.counts.decals += spawned ? 1u : 0u;
    }
}

void updateEffects(ModuleContext& context, Effects& effects, f32 seconds)
{
    World& world = context.world();
    effects.sinceShot += seconds;
    if (PointLight* light =
            world.isAlive(effects.muzzleLight) ? world.tryGet<PointLight>(effects.muzzleLight) : nullptr)
    {
        light->intensity = effects.lightLeft > 0.0f ? effects.muzzleIntensity : 0.0f;
        effects.lightLeft = std::max(effects.lightLeft - seconds, 0.0f);
    }
    const bool combat = effects.sinceShot < kCombatMusicSeconds;
    AudioService* audio = context.service<AudioService>();
    if (combat != effects.combatMusic && audio != nullptr && !effects.music.isNull())
    {
        static_cast<void>(
            audio->playMusic(effects.music, musicSection(effects.sinceShot), kMusicFadeSeconds));
        effects.combatMusic = combat;
    }
}

} // namespace shooter
