#pragma once

// The player: input actions, movement on its CharacterMovement (sprint, crouch, roll), the over-the-shoulder
// cameras (pitch, aim, shoulder swap), the aim layer of its Animator and the weapons of the Arsenal.

#include "Shooter.hpp"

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

/// One update of the player by @p seconds of game time; @p arsenal is null until the weapons are loaded.
void updatePlayer(illusion::ModuleContext& context, Player& player, const Arsenal* arsenal, f32 seconds);

} // namespace shooter
