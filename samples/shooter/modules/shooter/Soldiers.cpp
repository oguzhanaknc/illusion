#include "Soldiers.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/ai/AiService.hpp>
#include <illusion/animation/AnimationService.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/nav/NavComponents.hpp>
#include <illusion/nav/NavService.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <span>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr f32 kCoverReach = 0.75f; // metres from its cover point at which a soldier is in cover
constexpr f32 kDefaultEye = 1.6f;  // eye height without an AiPerception

void releaseCover(Combat& combat, Soldier& soldier)
{
    if (soldier.cover != kNoCover)
    {
        combat.coversTaken &= ~(u64{1} << soldier.cover);
        soldier.cover = kNoCover;
    }
}

// The services one update of the soldiers uses; any may be missing.
struct Services
{
    AiService* ai = nullptr;
    NavService* nav = nullptr;
    AnimationService* animation = nullptr;
};

void die(World& world, const Services& services, Combat& combat, Entity entity, Soldier& soldier)
{
    soldier.dead = true;
    soldier.shooting = false;
    soldier.engaged = false;
    releaseCover(combat, soldier);
    if (BehaviorAgent* agent = world.tryGet<BehaviorAgent>(entity))
    {
        agent->enabled = false;
    }
    if (services.nav != nullptr)
    {
        static_cast<void>(services.nav->stop(entity));
    }
    if (services.animation != nullptr)
    {
        static_cast<void>(services.animation->setBool(entity, "aim", false));
        static_cast<void>(services.animation->setBool(entity, "cover", false));
    }
    ++combat.kills;
}

// Fires one shot of the burst from the soldier's eye at the player.
void fire(ModuleContext& context, const EnemySpec& spec, Entity entity, const Transform& transform,
          Entity player, const Vec3& playerFeet, Soldier& soldier)
{
    const Vec3 eye = eyeOf(context, entity, transform, kDefaultEye);
    const Vec3 aim = playerFeet + Vec3(0.0f, spec.weapon.aimHeight, 0.0f);
    if (glm::length(aim - eye) < 1e-3f)
    {
        return;
    }
    ++soldier.shots;
    if (shootAt(context, spec.weapon, entity, eye, aim, player, soldier.random, Sound::RifleShot))
    {
        ++soldier.hits;
    }
}

// Serves the actions the soldier's tree started or aborted in the last update.
void serveActions(const Services& services, std::span<const AiActionRequest> actions, const EnemySpec& spec,
                  Combat& combat, Entity entity, const Vec3& position, const Vec3& playerFeet,
                  Soldier& soldier)
{
    AiService& ai = *services.ai;
    for (const AiActionRequest& request : actions)
    {
        if (request.entity != entity)
        {
            continue;
        }
        if (request.phase == AiActionPhase::Aborted)
        {
            if (soldier.shooting && request.action == soldier.action)
            {
                soldier.shooting = false;
            }
            continue;
        }
        if (request.name == "findCover")
        {
            releaseCover(combat, soldier);
            const std::optional<u32> cover =
                chooseCover(std::span(combat.covers).first(combat.coverCount), combat.coversTaken, position,
                            playerFeet, spec.cover);
            if (cover)
            {
                soldier.cover = *cover;
                combat.coversTaken |= u64{1} << *cover;
                static_cast<void>(ai.setVector(entity, "cover", combat.covers.at(*cover).position));
            }
            static_cast<void>(ai.finishAction(entity, request.action, cover.has_value()));
        }
        else if (request.name == "shoot")
        {
            if (!soldier.engaged)
            {
                static_cast<void>(ai.finishAction(entity, request.action, false));
                continue;
            }
            soldier.shooting = true;
            soldier.action = request.action;
            soldier.aimLeft = spec.weapon.aimSeconds;
            soldier.burstLeft = spec.weapon.burst;
            soldier.cooldown = 0.0f;
        }
    }
}

void updateSoldier(ModuleContext& context, const Services& services, std::span<const AiActionRequest> actions,
                   const EnemySpec& spec, Combat& combat, Entity entity, Entity player, f32 seconds)
{
    World& world = context.world();
    Soldier soldier = world.get<Soldier>(entity);
    const Health& health = world.get<Health>(entity);
    Transform* transform = world.tryGet<Transform>(entity);
    const Transform* target = world.isAlive(player) ? world.tryGet<Transform>(player) : nullptr;
    const Health* targetHealth = world.isAlive(player) ? world.tryGet<Health>(player) : nullptr;
    if (soldier.dead || transform == nullptr || services.ai == nullptr)
    {
        return;
    }
    if (health.dead)
    {
        die(world, services, combat, entity, soldier);
        world.get<Soldier>(entity) = soldier;
        return;
    }
    AiService& ai = *services.ai;
    const bool targetAlive = target != nullptr && (targetHealth == nullptr || !targetHealth->dead);
    const Vec3 playerFeet = target != nullptr ? target->position : Vec3(0.0f);

    // A hit staggers it; one it did not see coming tells it where the shot came from.
    if (health.hits != soldier.hitsSeen)
    {
        soldier.hitsSeen = health.hits;
        soldier.staggerLeft = spec.reactionSeconds;
        if (!soldier.engaged)
        {
            static_cast<void>(ai.setVector(entity, "lastKnown", health.lastFrom));
        }
    }
    soldier.staggerLeft = std::max(soldier.staggerLeft - seconds, 0.0f);

    // Engaged from the moment it sees the player until its perception forgets them.
    const Perceived perceived = perceive(ai, entity, player);
    soldier.saw = soldier.saw || perceived.sees;
    soldier.heard = soldier.heard || perceived.hears;
    soldier.engaged = stillEngaged(ai, entity, player, perceived.sees, soldier.engaged, targetAlive);
    static_cast<void>(ai.setBool(entity, "engaged", soldier.engaged));
    if (!soldier.engaged)
    {
        releaseCover(combat, soldier);
    }
    const Expected<BlackboardValue, AiError> lastKnown = ai.value(entity, "lastKnown");
    if (NavAgent* agent = world.tryGet<NavAgent>(entity))
    {
        const bool hurrying = soldier.engaged || (lastKnown.hasValue() && lastKnown->set);
        agent->maxSpeed = hurrying ? spec.runSpeed : spec.walkSpeed;
    }

    serveActions(services, actions, spec, combat, entity, transform->position, playerFeet, soldier);

    // A burst: stand up and aim, then fire its shots, then let the tree duck back.
    const bool moving = services.nav != nullptr &&
                        services.nav->status(entity).valueOr(NavAgentStatus::Idle) == NavAgentStatus::Moving;
    if (soldier.shooting && !soldier.engaged)
    {
        soldier.shooting = false;
        static_cast<void>(ai.finishAction(entity, soldier.action, false));
    }
    if (soldier.engaged && !moving)
    {
        turnTowards(*transform, playerFeet, spec.turnRate * seconds);
    }
    if (soldier.shooting)
    {
        soldier.aimLeft -= seconds;
        if (soldier.aimLeft <= 0.0f && soldier.staggerLeft <= 0.0f)
        {
            soldier.cooldown -= seconds;
            while (soldier.cooldown <= 0.0f && soldier.burstLeft > 0)
            {
                fire(context, spec, entity, *transform, player, playerFeet, soldier);
                --soldier.burstLeft;
                soldier.cooldown += spec.weapon.interval;
            }
            if (soldier.burstLeft == 0)
            {
                soldier.shooting = false;
                static_cast<void>(ai.finishAction(entity, soldier.action, true));
            }
        }
    }

    const bool inCover =
        soldier.cover != kNoCover &&
        flatDistance(transform->position, combat.covers.at(soldier.cover).position) <= kCoverReach;
    if (inCover && !soldier.inCover)
    {
        ++soldier.coversTaken;
    }
    soldier.inCover = inCover;
    if (services.animation != nullptr)
    {
        static_cast<void>(services.animation->setBool(entity, "cover", inCover && !soldier.shooting));
        static_cast<void>(services.animation->setBool(entity, "aim", soldier.shooting));
    }
    world.get<Soldier>(entity) = soldier;
}

} // namespace

void startSoldiers(ModuleContext& context, const Roster& roster, Combat& combat)
{
    const SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return;
    }
    World& world = context.world();
    for (u32 kind = 0; kind < roster.count; ++kind)
    {
        const EnemySpec& spec = roster.enemies.at(kind);
        if (spec.brain != EnemyBrain::Soldier)
        {
            continue;
        }
        std::array<Entity, kMaxSoldiers> found{};
        const u32 count = std::min(scenes->findTagged(spec.label(), found),
                                   kMaxSoldiers - std::min(combat.enemies, kMaxSoldiers));
        for (const Entity entity : std::span(found).first(count))
        {
            if (world.has<Health>(entity))
            {
                ++combat.enemies; // started before a load made the saved enemies anew
                continue;
            }
            Soldier soldier;
            soldier.kind = kind;
            soldier.random.seed(0x5017'D1E5u + combat.enemies);
            world.emplace<Soldier>(entity, soldier);
            Health health = makeHealth(spec.health, 0.0f, 0.0f, spec.zones);
            health.model = entity;
            world.emplace<Health>(entity, health);
            if (NavAgent* agent = world.tryGet<NavAgent>(entity))
            {
                agent->maxSpeed = spec.walkSpeed;
            }
            ++combat.enemies;
        }
    }
}

void updateSoldiers(ModuleContext& context, const Roster& roster, Combat& combat,
                    std::span<const AiActionRequest> actions, Entity player, f32 seconds)
{
    const Services services{.ai = context.service<AiService>(),
                            .nav = context.service<NavService>(),
                            .animation = context.service<AnimationService>()};
    World& world = context.world();
    std::array<Entity, kMaxSoldiers> soldiers{};
    u32 count = 0;
    world.query<const Soldier, const Health>().each(
        [&](Entity entity, const Soldier& soldier, const Health&) {
            if (count < kMaxSoldiers && soldier.kind < roster.count)
            {
                soldiers.at(count++) = entity;
            }
        });
    for (const Entity entity : std::span(soldiers).first(count))
    {
        updateSoldier(context, services, actions, roster.enemies.at(world.get<Soldier>(entity).kind), combat,
                      entity, player, seconds);
    }
}

} // namespace shooter
