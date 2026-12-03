#pragma once

// The fight: damage applied to the World (hit reactions, head shots, armour, death into ragdoll), the cover
// points of the level, the outcome of the fight, and what every enemy does alike (perceive the player, turn
// to it, shoot at it).

#include "Effects.hpp"
#include "Enemies.hpp"

#include <illusion/core/Random.hpp>
#include <illusion/ecs/Entity.hpp>

#include <array>

namespace illusion
{
class AiService;
class ModuleContext;
struct Transform;
} // namespace illusion

namespace shooter
{

/// How the fight stands.
enum class Outcome : illusion::u8
{
    Fighting,
    Won,  ///< Every enemy is dead.
    Lost, ///< The player is dead.
};

/// The fight of the level (runtime, "shooter.Combat").
struct Combat
{
    u32 enemies = 0; ///< Enemies the level started with.
    u32 kills = 0;
    Outcome outcome = Outcome::Fighting;
    f32 seconds = 0.0f; ///< Game time of the fight.
    f32 endedAt = 0.0f; ///< When the outcome was decided.
    u32 coverCount = 0;
    std::array<CoverPoint, kMaxCoverPoints> covers{}; ///< The Entities tagged "cover".
    illusion::u64 coversTaken = 0;                    ///< Bit i: an enemy holds cover point i.
};

/// The cover points of the level: every Entity tagged "cover" (at most kMaxCoverPoints).
void findCoverPoints(illusion::ModuleContext& context, Combat& combat);

/// Physics layers of the range (settings/physics.json): character capsules, the enemies' hit volumes and the
/// player's.
inline constexpr u32 kCharacterLayer = 1;
inline constexpr u32 kHitboxLayer = 3;
inline constexpr u32 kPlayerHitboxLayer = 4;
/// What the player's shots and aim see: every layer but the capsules and its own hit volumes.
inline constexpr u32 kPlayerShotMask = ~((1u << kCharacterLayer) | (1u << kPlayerHitboxLayer));
/// What enemy shots see: every layer but the capsules (the shooter's own hit volumes are skipped).
inline constexpr u32 kEnemyShotMask = ~(1u << kCharacterLayer);

/// Hits @p target on @p part (the body part of the hit volume a shot struck; none for a bite) with @p amount
/// from @p from: nothing without a living Health. The part picks the multiplier of its zones; the target's
/// model plays its "hit" reaction, and the hit that kills turns its Ragdoll on and hides its AiStimulus.
DamageResult hurt(illusion::ModuleContext& context, illusion::Entity target, f32 amount,
                  const illusion::Vec3& from, illusion::BodyPart part);

/// Advances the fight by @p seconds: health regeneration and the outcome (decided once).
void updateCombat(illusion::ModuleContext& context, Combat& combat, illusion::Entity player, f32 seconds);

/// What an enemy perceives of the player this update.
struct Perceived
{
    bool sees = false;  ///< Sees the player now.
    bool hears = false; ///< Hears the player now.
};

/// What the AiPerception of @p self perceives of @p player now.
[[nodiscard]] Perceived perceive(const illusion::AiService& ai, illusion::Entity self,
                                 illusion::Entity player);

/// True from the moment @p self sees a living @p player until its perception forgets them (its "target" key
/// no longer holds them); @p wasEngaged is the last answer.
[[nodiscard]] bool stillEngaged(const illusion::AiService& ai, illusion::Entity self, illusion::Entity player,
                                bool sees, bool wasEngaged, bool playerAlive);

/// Turns @p transform about +y by at most @p maxTurn radians so that its +z axis points at @p point.
void turnTowards(illusion::Transform& transform, const illusion::Vec3& point, f32 maxTurn);

/// The eye of @p entity: its position raised by its AiPerception's eye height, else by @p fallback metres.
[[nodiscard]] illusion::Vec3 eyeOf(const illusion::ModuleContext& context, illusion::Entity entity,
                                   const illusion::Transform& transform, f32 fallback);

/// Fires one hitscan shot of @p weapon from @p eye at @p aim with its spread (from @p random), with its
/// flash, tracer, impact and @p sound; true if it hurt @p player.
bool shootAt(illusion::ModuleContext& context, const EnemyWeaponSpec& weapon, illusion::Entity shooter,
             const illusion::Vec3& eye, const illusion::Vec3& aim, illusion::Entity player,
             illusion::Random& random, Sound sound);

} // namespace shooter
