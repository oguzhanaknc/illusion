#pragma once

// The PlayerSpawn pass of GameSession (ADR 0068 addendum): spawning or placing the player of a scene.

#include <illusion/core/Base.hpp>
#include <illusion/ecs/Entity.hpp>

#include <span>

namespace illusion
{
class PhysicsWorld;
class SceneLoaderService;
class World;
} // namespace illusion

namespace illusion::detail
{

// What one pass did.
struct PlayerSpawnPass
{
    u32 spawned = 0; // prefabs instantiated
    u32 placed = 0;  // arriving players moved
};

// True if @p entity or one of its ancestors is Persistent.
[[nodiscard]] bool isPersistent(const World& world, Entity entity);

// Runs every active PlayerSpawn, in EntityGuid order, once per tag: when a Persistent Entity with its tag is
// in @p world, the first one in @p arrived (the Entities a scene change kept) is moved to the spawn with its
// root (placeArriving); otherwise its prefab is instantiated through @p scenes and its roots are placed
// relative to the spawn. Failures are logged.
PlayerSpawnPass runPlayerSpawns(World& world, SceneLoaderService& scenes, PhysicsWorld& physics,
                                std::span<const Entity> arrived);

} // namespace illusion::detail
