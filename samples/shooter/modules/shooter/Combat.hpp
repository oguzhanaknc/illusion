#pragma once

// The fight: damage applied to the World (hit reactions, head shots, death into ragdoll), the cover points of
// the level and the outcome of the fight.

#include "Enemies.hpp"

#include <illusion/ecs/Entity.hpp>

#include <array>

namespace illusion
{
class ModuleContext;
}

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

/// Hits @p target at @p point with @p amount from @p from: nothing without a living Health. The hit's height
/// above the target's feet picks its zone; the target's model plays its "hit" reaction, and the hit that
/// kills turns its Ragdoll on and hides its AiStimulus.
DamageResult hurt(illusion::ModuleContext& context, illusion::Entity target, f32 amount,
                  const illusion::Vec3& from, const illusion::Vec3& point);

/// Advances the fight by @p seconds: health regeneration and the outcome (decided once).
void updateCombat(illusion::ModuleContext& context, Combat& combat, illusion::Entity player, f32 seconds);

} // namespace shooter
