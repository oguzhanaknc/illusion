#pragma once

// The heavy mechs: Entities tagged with the name of a mech of enemies.json, run by their behaviour tree
// (assets:/ai/mech.behavior). This code tells the tree when the mech is engaged and in range, serves its
// "volley" action (a telegraph with the cannons raised, then the shots at the point it locked, then a
// recovery), staggers it once it took enough damage, and plays its death sequence (the collapse, then the
// wreck). Its armour and weak points are the hit zones of its entry.

#include "Soldiers.hpp"

namespace shooter
{

/// Most mechs a level holds.
inline constexpr u32 kMaxMechs = 8;

/// A mech's state (runtime, "shooter.Mech").
struct Mech
{
    u32 kind = 0;           ///< Index into the Roster.
    u32 action = 0;         ///< The running "volley" action.
    bool volleying = false; ///< A volley action runs.
    Volley volley{};
    f32 staggerBuild = 0.0f; ///< Damage taken since the last stagger ended.
    f32 takenSeen = 0.0f;    ///< Health::taken already counted.
    f32 staggerLeft = 0.0f;  ///< Seconds it still reels.
    bool engaged = false;
    bool inRange = false;
    bool dead = false;
    f32 deathLeft = 0.0f; ///< Seconds of the death sequence still to play.
    bool wrecked = false; ///< The death sequence ended.
    illusion::Random random{0x3EC4'0011u};
    // What it did, for the HUD and the tests.
    bool heard = false;
    bool saw = false;
    u32 telegraphs = 0; ///< Volleys it began to charge.
    u32 volleys = 0;    ///< Volleys it fired to the end.
    u32 shots = 0;
    u32 hits = 0; ///< Shots that hit the player.
    u32 staggers = 0;
};

/// Makes a Mech and a Health for every Entity tagged with the name of a mech of @p roster that has no Health
/// yet; counts them all.
void startMechs(illusion::ModuleContext& context, const Roster& roster, Combat& combat);

/// One update of every mech by @p seconds of game time, fighting @p player; @p actions as for
/// updateSoldiers().
void updateMechs(illusion::ModuleContext& context, const Roster& roster, Combat& combat,
                 std::span<const illusion::AiActionRequest> actions, illusion::Entity player, f32 seconds);

} // namespace shooter
