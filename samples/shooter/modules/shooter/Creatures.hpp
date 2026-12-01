#pragma once

// The melee creatures: Entities tagged with the name of a creature of enemies.json, run by their behaviour
// tree (assets:/ai/creature.behavior). This code tells the tree when the creature hunts and when it is close
// enough to lunge, serves its "findFlank" action (a point beside the player, on alternating sides) and its
// "lunge" action (a crouch, a leap at the point it locked with a bite on the way, a recovery), staggers it
// when hit and lets it fall as a ragdoll when it dies.

#include "Soldiers.hpp"

namespace shooter
{

/// Most creatures a level holds.
inline constexpr u32 kMaxCreatures = 16;

/// What a creature's lunge is doing.
enum class LungePhase : illusion::u8
{
    Idle,
    Windup,  ///< Crouched, about to leap.
    Leap,    ///< Leaping at the point it locked; the bite lands on the way.
    Recover, ///< Landed; it stands before it moves again.
};

/// A creature's state (runtime, "shooter.Creature").
struct Creature
{
    u32 kind = 0;   ///< Index into the Roster.
    u32 action = 0; ///< The running "lunge" action.
    LungePhase phase = LungePhase::Idle;
    f32 phaseLeft = 0.0f;            ///< Seconds left of the phase.
    illusion::Vec3 leapTarget{0.0f}; ///< Where the leap goes, locked when it leaves the ground.
    bool bitten = false;             ///< The bite of this lunge landed.
    f32 flankSide = 1.0f;            ///< The side of the next flank; alternates.
    f32 acceleration = 0.0f;         ///< Its NavAgent's acceleration outside the leap (from the scene).
    f32 staggerLeft = 0.0f;          ///< Seconds of a hit reaction: the windup waits.
    u32 hitsSeen = 0;                ///< Health::hits already reacted to.
    bool engaged = false;
    bool inReach = false;
    bool dead = false;
    // What it did, for the HUD and the tests.
    bool heard = false;
    bool saw = false;
    u32 flanks = 0; ///< Flank points it chose.
    u32 lunges = 0; ///< Leaps.
    u32 bites = 0;  ///< Bites that hurt the player.
};

/// Makes a Creature and a Health for every Entity tagged with the name of a creature of @p roster that has no
/// Health yet; counts them all.
void startCreatures(illusion::ModuleContext& context, const Roster& roster, Combat& combat);

/// One update of every creature by @p seconds of game time, hunting @p player; @p actions as for
/// updateSoldiers().
void updateCreatures(illusion::ModuleContext& context, const Roster& roster, Combat& combat,
                     std::span<const illusion::AiActionRequest> actions, illusion::Entity player,
                     f32 seconds);

} // namespace shooter
