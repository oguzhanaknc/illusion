#include "PlayerSpawns.hpp"

#include <illusion/core/Log.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Persistent.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/runtime/PlayerSpawn.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace illusion
{

void registerPlayerSpawnComponents(ComponentRegistry& registry)
{
    static constexpr std::string_view kRequiresTransform[] = {"illusion.Transform"};
    reflect<PlayerSpawn>("illusion.PlayerSpawn", 1, registry)
        .meta({.displayName = "Player spawn",
               .category = "Core",
               .icon = "person_pin_circle",
               .description = "Makes the player from a prefab here when no Persistent player came along.",
               .docsAnchor = "manual/runtime.md#player-spawns",
               .requiredComponents = kRequiresTransform})
        .field("prefab", &PlayerSpawn::prefab,
               {.description = "A .prefab or scene file whose roots are placed relative to the spawn."})
        .field("tag", &PlayerSpawn::tag,
               {.description = "Tag of the Persistent Entity that stands for the player."})
        .field("placeArriving", &PlayerSpawn::placeArriving,
               {.description = "Moves a player that came from the last scene to the spawn."});
}

namespace detail
{
namespace
{

// Ancestors looked at for a Persistent tag or a root; deeper chains stop there.
constexpr u32 kMaxDepth = 256;

[[nodiscard]] Entity rootOf(const World& world, Entity entity)
{
    for (u32 depth = 0; depth < kMaxDepth; ++depth)
    {
        const Hierarchy* place = world.tryGet<Hierarchy>(entity);
        if (place == nullptr || !world.isAlive(place->parent))
        {
            break;
        }
        entity = place->parent;
    }
    return entity;
}

[[nodiscard]] bool tagged(const World& world, Entity entity, std::string_view tag)
{
    const Tags* tags = world.tryGet<Tags>(entity);
    return tags != nullptr && hasTag(*tags, tag);
}

// True if a Persistent Entity (or one under a Persistent parent) other than a spawn carries @p tag.
[[nodiscard]] bool persistentTagged(World& world, std::string_view tag)
{
    bool found = false;
    world.query<const Tags>().each([&](Entity entity, const Tags& tags) {
        if (!found && hasTag(tags, tag) && !world.has<PlayerSpawn>(entity) && isPersistent(world, entity))
        {
            found = true;
        }
    });
    return found;
}

// Stands a root at @p at: its position and rotation, keeping its scale.
void setPlacement(World& world, Entity root, const Vec3& position, const Quat& rotation)
{
    Transform& transform = world.get<Transform>(root);
    transform.position = position;
    transform.rotation = rotation;
    if (LocalTransform* local = world.tryGet<LocalTransform>(root))
    {
        local->position = position;
        local->rotation = rotation;
    }
}

} // namespace

bool isPersistent(const World& world, Entity entity)
{
    for (u32 depth = 0; world.isAlive(entity) && depth < kMaxDepth; ++depth)
    {
        if (world.has<Persistent>(entity))
        {
            return true;
        }
        const Hierarchy* place = world.tryGet<Hierarchy>(entity);
        entity = place != nullptr ? place->parent : Entity{};
    }
    return false;
}

PlayerSpawnPass runPlayerSpawns(World& world, SceneLoaderService& scenes, PhysicsWorld& physics,
                                std::span<const Entity> arrived)
{
    ILL_PROFILE_SCOPE();
    PlayerSpawnPass pass;
    struct Spawn
    {
        u64 order = 0;
        Entity entity{};
    };
    std::vector<Spawn> spawns;
    world.query<const PlayerSpawn, const Transform>().without<Inactive, Disabled>().each(
        [&](Entity entity, const PlayerSpawn&, const Transform&) {
            const EntityGuid* guid = world.tryGet<EntityGuid>(entity);
            spawns.push_back(Spawn{guid != nullptr ? guid->value : 0, entity});
        });
    if (spawns.empty())
    {
        return pass;
    }
    std::ranges::sort(spawns, [](const Spawn& a, const Spawn& b) {
        return a.order != b.order ? a.order < b.order : a.entity.toBits() < b.entity.toBits();
    });
    std::vector<std::string> handled;
    std::vector<Entity> created;
    for (const Spawn& spawn : spawns)
    {
        // Copies: instantiating changes the structure of the World.
        const PlayerSpawn settings = world.get<PlayerSpawn>(spawn.entity);
        const Transform at = world.get<Transform>(spawn.entity);
        if (std::ranges::find(handled, settings.tag) != handled.end())
        {
            continue;
        }
        handled.push_back(settings.tag);
        if (persistentTagged(world, settings.tag))
        {
            if (!settings.placeArriving)
            {
                continue;
            }
            const auto player = std::ranges::find_if(arrived, [&](Entity entity) {
                return world.isAlive(entity) && tagged(world, entity, settings.tag);
            });
            if (player == arrived.end())
            {
                continue;
            }
            const Entity root = rootOf(world, *player);
            if (!world.has<Transform>(root))
            {
                continue;
            }
            setPlacement(world, root, at.position, at.rotation);
            if (world.has<CharacterController>(root))
            {
                physics.setCharacterVelocity(root, Vec3(0.0f));
            }
            ++pass.placed;
            continue;
        }
        if (settings.prefab.empty())
        {
            continue;
        }
        if (!scenes.instantiateAll(settings.prefab.path(), created))
        {
            ILL_LOG_ERROR("Game", "the player spawn cannot make '{}': {}", settings.prefab.path(),
                          scenes.lastError());
            continue;
        }
        for (const Entity entity : created)
        {
            const Hierarchy* place = world.tryGet<Hierarchy>(entity);
            if ((place != nullptr && !place->parent.isNull()) || !world.has<Transform>(entity))
            {
                continue;
            }
            const Transform own = world.get<Transform>(entity);
            setPlacement(world, entity, at.position + at.rotation * own.position, at.rotation * own.rotation);
        }
        ++pass.spawned;
    }
    if (pass.spawned + pass.placed > 0)
    {
        world.markChanged<Transform>();
        world.markChanged<LocalTransform>();
    }
    return pass;
}

} // namespace detail

} // namespace illusion
