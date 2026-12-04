#pragma once

// The presentation of the fight (ADR 0069): muzzle flashes and their light, tracers, sparks and dust where
// shots land, bullet holes and scorch marks (DecalService), explosions, the sounds of shots, reloads,
// impacts, the mech's charge and the creature's bite (AudioService), and the music that turns to its combat
// section while shots are fired. The emitters are the roots of assets:/prefabs/effects.scene (built by
// tools/make_scene.py), instantiated with the level and Persistent; the module moves an emitter to where an
// effect happens and emits a burst there. Footsteps and the ambience are the scenes' own (Footsteps and
// AudioSource Components).

#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/render/DecalComponents.hpp>

#include <array>
#include <string_view>

namespace illusion
{
class ModuleContext;
class World;
struct RaycastHit;
} // namespace illusion

namespace shooter
{

using illusion::f32;
using illusion::u32;

inline constexpr std::string_view kEffectsScene = "assets:/prefabs/effects.scene";

/// The sounds the module plays, as the files assets:/audio/<name>.wav.
enum class Sound : illusion::u8
{
    RifleShot,
    PistolShot,
    MechCannon,
    Reload,
    Impact,
    Explosion,
    MechCharge,
    Bite,
};
inline constexpr u32 kSoundCount = 8;
inline constexpr std::array<std::string_view, kSoundCount> kSoundFiles{
    "assets:/audio/rifle_shot.wav",  "assets:/audio/pistol_shot.wav", "assets:/audio/mech_cannon.wav",
    "assets:/audio/reload.wav",      "assets:/audio/impact.wav",      "assets:/audio/explosion.wav",
    "assets:/audio/mech_charge.wav", "assets:/audio/bite.wav"};

/// The emitters of effects.scene, by the names of its roots.
enum class Emitter : illusion::u8
{
    MuzzleFlash,
    Tracer,
    Sparks,
    Dust,
    ExplosionFire,
    ExplosionSmoke,
};
inline constexpr u32 kEmitterCount = 6;
inline constexpr std::array<std::string_view, kEmitterCount> kEmitterNames{
    "Muzzle Flash", "Tracer", "Impact Sparks", "Impact Dust", "Explosion Fire", "Explosion Smoke"};
/// The point light of effects.scene that flashes with the muzzle.
inline constexpr std::string_view kMuzzleLightName = "Muzzle Light";
/// The Entity of a level scene with the MusicTrack (sections "explore" and "combat").
inline constexpr std::string_view kMusicName = "Music";

/// Seconds the muzzle light stays on after a shot.
inline constexpr f32 kMuzzleLightSeconds = 0.05f;
/// Seconds after the last shot that the music turns back to "explore".
inline constexpr f32 kCombatMusicSeconds = 8.0f;
/// Seconds a bullet hole stays before it fades.
inline constexpr f32 kBulletHoleSeconds = 30.0f;
/// Metres of the tracer's streak; shorter shots draw the whole way.
inline constexpr f32 kTracerLength = 6.0f;

/// What happened, for the tests and the music (runtime, kept in Effects).
struct EffectCounts
{
    u32 shots = 0; ///< Muzzle flashes.
    u32 tracers = 0;
    u32 impacts = 0; ///< Sparks and dust where a shot met the level.
    u32 decals = 0;  ///< Bullet holes and scorch marks spawned.
    u32 explosions = 0;
    u32 sounds = 0; ///< One-shot sounds started.
    std::array<u32, kSoundCount> bySound{};
};

/// The effects of the running game (runtime, "shooter.Effects", on the "Shooter" Entity).
struct Effects
{
    std::array<illusion::Entity, kEmitterCount> emitters{};
    illusion::Entity muzzleLight{};
    f32 muzzleIntensity = 0.0f; ///< The light's intensity in the scene, restored for every flash.
    f32 lightLeft = 0.0f;
    std::array<illusion::AudioClipHandle, kSoundCount> clips{};
    illusion::DecalMaterial bulletHole{};
    illusion::DecalMaterial scorch{};
    illusion::Entity music{};
    bool combatMusic = false;
    f32 sinceShot = 1.0e6f; ///< Seconds since the last shot of anyone.
    EffectCounts counts{};
};

/// Makes the effects of a level: instantiates effects.scene unless its emitters are there, makes its roots
/// Persistent, loads the sounds and the decal materials and starts the scene's music.
[[nodiscard]] Effects startEffects(illusion::ModuleContext& context);
/// The music and emitters of a scene that swapped in (the emitters came along; the music is the new scene's).
void enterEffects(illusion::ModuleContext& context, Effects& effects);

/// The Effects of the running game, null without one (the main menu, or tests without the module's level).
[[nodiscard]] Effects* findEffects(illusion::World& world);

/// A shot from @p muzzle along @p direction that ended at @p end: flash, light, tracer and @p sound; with @p
/// hit, the impact there (sparks, dust, a bullet hole on the level, not on characters).
void shotEffect(illusion::ModuleContext& context, Effects& effects, const illusion::Vec3& muzzle,
                const illusion::Vec3& direction, const illusion::Vec3& end, Sound sound,
                const illusion::RaycastHit* hit);
/// An explosion at @p position on the ground: fire, smoke, a scorch mark and its sound.
void explosionEffect(illusion::ModuleContext& context, Effects& effects, const illusion::Vec3& position);
/// Plays @p sound at @p position.
void playSound(illusion::ModuleContext& context, Effects& effects, Sound sound,
               const illusion::Vec3& position);
/// Advances the muzzle light and the music by @p seconds.
void updateEffects(illusion::ModuleContext& context, Effects& effects, f32 seconds);

/// Whether a hit on @p entity leaves a bullet hole: the level does, characters and their hit volumes do not.
[[nodiscard]] bool marksSurface(const illusion::World& world, illusion::Entity entity);
/// The music section for @p sinceShot seconds since the last shot.
[[nodiscard]] constexpr std::string_view musicSection(f32 sinceShot) noexcept
{
    return sinceShot < kCombatMusicSeconds ? "combat" : "explore";
}

} // namespace shooter
