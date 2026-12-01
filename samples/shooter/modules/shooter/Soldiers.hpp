#pragma once

// The soldiers: Entities tagged with the name of an enemy of enemies.json, run by their behaviour tree
// (assets:/ai/soldier.behavior). Its AiPerception hears and sees the player; this code tells the tree when
// the soldier is engaged, serves its "findCover" and "shoot" actions, turns it to its target, staggers it
// when hit and lets it fall when it dies.

#include "Combat.hpp"

#include <illusion/ai/AiService.hpp>
#include <illusion/core/Random.hpp>

#include <span>

namespace shooter
{

/// Most soldiers a level holds.
inline constexpr u32 kMaxSoldiers = 32;
/// Most actions the behaviour trees of the enemies start or abort in one update.
inline constexpr u32 kMaxEnemyActions = 64;

/// A soldier's state (runtime, "shooter.Soldier").
struct Soldier
{
    u32 kind = 0;          ///< Index into the Roster.
    u32 cover = kNoCover;  ///< The cover point it holds.
    u32 action = 0;        ///< The running "shoot" action.
    bool shooting = false; ///< A burst runs: aiming, then firing.
    u32 burstLeft = 0;
    f32 aimLeft = 0.0f;     ///< Seconds until the first shot of the burst.
    f32 cooldown = 0.0f;    ///< Seconds until the next shot of the burst.
    f32 staggerLeft = 0.0f; ///< Seconds of a hit reaction: no shots.
    u32 hitsSeen = 0;       ///< Health::hits already reacted to.
    bool engaged = false;   ///< Has seen the player and not forgotten them.
    bool inCover = false;
    bool dead = false;
    illusion::Random random{0x5017'D1E5u};
    // What it did, for the HUD and the tests.
    bool heard = false;  ///< Heard the player.
    bool saw = false;    ///< Saw the player.
    u32 coversTaken = 0; ///< Times it reached cover.
    u32 shots = 0;
    u32 hits = 0; ///< Shots that hit the player.
};

/// Makes a Soldier and a Health for every Entity tagged with the name of a soldier of @p roster that has no
/// Health yet; counts them all.
void startSoldiers(illusion::ModuleContext& context, const Roster& roster, Combat& combat);

/// One update of every soldier by @p seconds of game time, fighting @p player; @p actions are those the AI
/// started or aborted in the last update (AiService::pollActions()).
void updateSoldiers(illusion::ModuleContext& context, const Roster& roster, Combat& combat,
                    std::span<const illusion::AiActionRequest> actions, illusion::Entity player, f32 seconds);

} // namespace shooter
