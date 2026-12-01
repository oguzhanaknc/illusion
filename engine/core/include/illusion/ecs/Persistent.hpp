#pragma once

/// @file
/// The Persistent tag: Entities that stay when the game changes scenes (SceneService::loadScene(), ADR 0068).
///
/// @code
/// world.emplace<illusion::Persistent>(player); // the player and its children move into the next scene
/// @endcode

namespace illusion
{

/// Tag of an Entity that a scene change keeps (reflected as "illusion.Persistent", saved with the scene): it
/// and its descendants move into the next scene, while every other Entity is replaced by the new scene's.
struct Persistent
{
};

} // namespace illusion
