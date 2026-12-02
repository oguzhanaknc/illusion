#pragma once

/// @file
/// PlayerSpawn (ADR 0068, addendum "Player spawns and saved Persistent Entities"): where a level makes its
/// player. When a scene starts or swaps in and no Persistent Entity with the spawn's tag is there,
/// GameSession instantiates the spawn's prefab at the spawn; a Persistent player that came along from the
/// last scene is moved to the spawn instead. So every level plays on its own and after another one.
///
/// @code
/// illusion::PlayerSpawn spawn;
/// spawn.prefab = illusion::AssetRef("assets:/prefabs/player.scene"); // the player and its cameras
/// world.create(illusion::Name{"Player Start"}, illusion::Transform{}, spawn);
/// @endcode

#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/ecs/Component.hpp>

#include <string>

namespace illusion
{

/// Where a level makes its player (reflected as "illusion.PlayerSpawn"): the prefab instantiated at the
/// Entity's Transform when no Persistent Entity tagged @ref tag is in the World.
struct PlayerSpawn
{
    /// A `.prefab` or a scene file; each of its roots is placed relative to the spawn.
    AssetRef prefab{};
    /// The tag (illusion.Tags) of the Entity that stands for the player; a Persistent Entity, or one under a
    /// Persistent parent, with this tag makes the spawn place it instead of instantiating.
    std::string tag = "player";
    /// Moves a player that came along through a scene change to the spawn.
    bool placeArriving = true;
};

/// Reflects PlayerSpawn with @p registry.
void registerPlayerSpawnComponents(ComponentRegistry& registry = ComponentRegistry::instance());

} // namespace illusion
