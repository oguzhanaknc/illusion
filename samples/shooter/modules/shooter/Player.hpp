#pragma once

// The player: input actions, movement on its CharacterMovement (sprint, crouch, roll), the over-the-shoulder
// cameras (pitch, aim, shoulder swap), the aim layer of its Animator and the weapons of the Arsenal.

#include "Shooter.hpp"

#include <span>

namespace illusion
{
class ModuleContext;
}

namespace shooter
{

/// Seconds a roll lasts (the roll clip of tools/make_assets.py).
inline constexpr f32 kRollSeconds = 0.6f;

/// Makes the player's actions and finds its entities.
[[nodiscard]] Player startPlayer(illusion::ModuleContext& context);

/// Finds the saved entities of the player again after a load made them anew (the Player, its Body and the
/// weapons), lets both cameras follow the new Player and arms it with @p weapon in hand and the rounds of
/// @p ammo and @p reserve (per weapon of @p arsenal).
void restorePlayer(illusion::ModuleContext& context, Player& player, const Arsenal& arsenal, u32 weapon,
                   std::span<const u32> ammo, std::span<const u32> reserve);

/// One update of the player by @p seconds of game time; @p arsenal is null until the weapons are loaded.
void updatePlayer(illusion::ModuleContext& context, Player& player, const Arsenal* arsenal, f32 seconds);

} // namespace shooter
