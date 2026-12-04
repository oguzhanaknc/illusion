#include "Creatures.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/ai/AiService.hpp>
#include <illusion/animation/AnimationService.hpp>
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

constexpr f32 kLeapAcceleration = 80.0f; // m/s² while it leaps
constexpr f32 kLeapOvershoot = 1.0f;     // metres past the player's feet that the leap aims at
constexpr f32 kMouthHeight = 0.6f;       // metres above its feet that the bite comes from

// The services one update of the creatures uses; any may be missing.
struct Services
{
    AiService* ai = nullptr;
    NavService* nav = nullptr;
    AnimationService* animation = nullptr;
};

// Ends the running lunge (if any): the creature stops, and the action finishes with @p success unless the
// tree aborted it (@p finish false).
void endLunge(const Services& services, Entity entity, Creature& creature, bool finish, bool success)
{
    if (creature.phase == LungePhase::Idle)
    {
        return;
    }
    if (finish && services.ai != nullptr)
    {
        static_cast<void>(services.ai->finishAction(entity, creature.action, success));
    }
    if (services.nav != nullptr)
    {
        static_cast<void>(services.nav->stop(entity));
    }
    creature.phase = LungePhase::Idle;
    creature.phaseLeft = 0.0f;
    creature.bitten = false;
}

void die(World& world, const Services& services, Combat& combat, Entity entity, Creature& creature)
{
    endLunge(services, entity, creature, true, false);
    creature.dead = true;
    creature.engaged = false;
    if (BehaviorAgent* agent = world.tryGet<BehaviorAgent>(entity))
    {
        agent->enabled = false;
    }
    if (services.nav != nullptr)
    {
        static_cast<void>(services.nav->stop(entity));
    }
    ++combat.kills;
}

// Serves the actions the creature's tree started or aborted in the last update.
void serveActions(const Services& services, std::span<const AiActionRequest> actions, const EnemySpec& spec,
                  Entity entity, const Vec3& position, const Vec3& playerFeet, Creature& creature)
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
            if (request.name == "lunge" && request.action == creature.action)
            {
                endLunge(services, entity, creature, false, false);
            }
            continue;
        }
        if (request.name == "findFlank")
        {
            std::optional<Vec3> point = flankPoint(spec.melee, position, playerFeet, creature.flankSide);
            if (point && services.nav != nullptr)
            {
                const Expected<Vec3, NavError> onMesh = services.nav->nearestPoint(*point, NavQueryFilter{});
                point = onMesh.hasValue() ? std::optional<Vec3>(*onMesh) : std::nullopt;
            }
            if (point)
            {
                static_cast<void>(ai.setVector(entity, "flank", *point));
                creature.flankSide = -creature.flankSide;
                ++creature.flanks;
            }
            static_cast<void>(ai.finishAction(entity, request.action, point.has_value()));
        }
        else if (request.name == "lunge")
        {
            if (!creature.engaged)
            {
                static_cast<void>(ai.finishAction(entity, request.action, false));
                continue;
            }
            creature.action = request.action;
            creature.phase = LungePhase::Windup;
            creature.phaseLeft = spec.melee.windupSeconds;
            creature.bitten = false;
            if (services.nav != nullptr)
            {
                static_cast<void>(services.nav->stop(entity));
            }
            if (services.animation != nullptr)
            {
                static_cast<void>(services.animation->setTrigger(entity, "lunge"));
            }
        }
    }
}

// Advances the lunge: the windup waits out a stagger, the leap bites once in reach, the recovery ends it.
void stepLunge(ModuleContext& context, const Services& services, const EnemySpec& spec, Entity entity,
               Transform& transform, Entity player, const Vec3& playerFeet, bool playerAlive,
               Creature& creature, f32 seconds)
{
    const MeleeSpec& melee = spec.melee;
    switch (creature.phase)
    {
    case LungePhase::Idle:
        return;
    case LungePhase::Windup:
        turnTowards(transform, playerFeet, spec.turnRate * seconds);
        if (creature.staggerLeft > 0.0f)
        {
            return;
        }
        creature.phaseLeft -= seconds;
        if (creature.phaseLeft <= 0.0f)
        {
            const f32 distance = flatDistance(transform.position, playerFeet);
            const Vec3 ahead = distance > 1e-3f ? (playerFeet - transform.position) / distance : Vec3(0.0f);
            creature.leapTarget = playerFeet + Vec3(ahead.x, 0.0f, ahead.z) * kLeapOvershoot;
            creature.phase = LungePhase::Leap;
            creature.phaseLeft = melee.lungeSeconds;
            ++creature.lunges;
            if (services.nav != nullptr)
            {
                static_cast<void>(services.nav->setDestination(entity, creature.leapTarget));
            }
        }
        return;
    case LungePhase::Leap:
        creature.phaseLeft -= seconds;
        if (!creature.bitten && playerAlive && flatDistance(transform.position, playerFeet) <= melee.reach)
        {
            creature.bitten = true;
            const Vec3 mouth = transform.position + Vec3(0.0f, kMouthHeight, 0.0f);
            if (Effects* effects = findEffects(context.world()))
            {
                playSound(context, *effects, Sound::Bite, mouth);
            }
            if (hurt(context, player, melee.damage, mouth, BodyPart{}).applied > 0.0f)
            {
                ++creature.bites;
            }
        }
        if (creature.phaseLeft <= 0.0f)
        {
            creature.phase = LungePhase::Recover;
            creature.phaseLeft = melee.recoverSeconds;
            if (services.nav != nullptr)
            {
                static_cast<void>(services.nav->stop(entity));
            }
        }
        return;
    case LungePhase::Recover:
        turnTowards(transform, playerFeet, spec.turnRate * seconds);
        creature.phaseLeft -= seconds;
        if (creature.phaseLeft <= 0.0f)
        {
            endLunge(services, entity, creature, true, true);
        }
        return;
    }
}

void updateCreature(ModuleContext& context, const Services& services,
                    std::span<const AiActionRequest> actions, const EnemySpec& spec, Combat& combat,
                    Entity entity, Entity player, f32 seconds)
{
    World& world = context.world();
    Creature creature = world.get<Creature>(entity);
    const Health& health = world.get<Health>(entity);
    Transform* transform = world.tryGet<Transform>(entity);
    if (creature.dead || transform == nullptr || services.ai == nullptr)
    {
        return;
    }
    if (health.dead)
    {
        die(world, services, combat, entity, creature);
        world.get<Creature>(entity) = creature;
        return;
    }
    AiService& ai = *services.ai;
    const Transform* target = world.isAlive(player) ? world.tryGet<Transform>(player) : nullptr;
    const Health* targetHealth = world.isAlive(player) ? world.tryGet<Health>(player) : nullptr;
    const bool targetAlive = target != nullptr && (targetHealth == nullptr || !targetHealth->dead);
    const Vec3 playerFeet = target != nullptr ? target->position : Vec3(0.0f);

    // A hit staggers it; one it did not see coming tells it where the shot came from.
    if (health.hits != creature.hitsSeen)
    {
        creature.hitsSeen = health.hits;
        creature.staggerLeft = spec.reactionSeconds;
        if (!creature.engaged)
        {
            static_cast<void>(ai.setVector(entity, "lastKnown", health.lastFrom));
        }
    }
    creature.staggerLeft = std::max(creature.staggerLeft - seconds, 0.0f);

    const Perceived perceived = perceive(ai, entity, player);
    creature.saw = creature.saw || perceived.sees;
    creature.heard = creature.heard || perceived.hears;
    creature.engaged = stillEngaged(ai, entity, player, perceived.sees, creature.engaged, targetAlive);
    creature.inReach = creature.engaged && withinRange(flatDistance(transform->position, playerFeet),
                                                       spec.melee.lungeRange, false);
    static_cast<void>(ai.setBool(entity, "engaged", creature.engaged));
    static_cast<void>(ai.setBool(entity, "inReach", creature.inReach));
    if (NavAgent* agent = world.tryGet<NavAgent>(entity))
    {
        const Expected<BlackboardValue, AiError> lastKnown = ai.value(entity, "lastKnown");
        const bool hurrying = creature.engaged || (lastKnown.hasValue() && lastKnown->set);
        const bool leaping = creature.phase == LungePhase::Leap;
        agent->maxSpeed = leaping ? spec.melee.lungeSpeed : hurrying ? spec.runSpeed : spec.walkSpeed;
        agent->maxAcceleration = leaping ? kLeapAcceleration : creature.acceleration;
    }

    serveActions(services, actions, spec, entity, transform->position, playerFeet, creature);
    if (creature.phase != LungePhase::Idle && !creature.engaged)
    {
        endLunge(services, entity, creature, true, false);
    }
    const LungePhase before = creature.phase;
    stepLunge(context, services, spec, entity, *transform, player, playerFeet, targetAlive, creature,
              seconds);
    if (before != LungePhase::Leap && creature.phase == LungePhase::Leap)
    {
        if (NavAgent* agent = world.tryGet<NavAgent>(entity))
        {
            agent->maxSpeed = spec.melee.lungeSpeed;
            agent->maxAcceleration = kLeapAcceleration;
        }
    }
    world.get<Creature>(entity) = creature;
}

} // namespace

void startCreatures(ModuleContext& context, const Roster& roster, Combat& combat)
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
        if (spec.brain != EnemyBrain::Creature)
        {
            continue;
        }
        std::array<Entity, kMaxCreatures> found{};
        const u32 count = std::min(scenes->findTagged(spec.label(), found), kMaxCreatures);
        for (const Entity entity : std::span(found).first(count))
        {
            if (world.has<Health>(entity))
            {
                ++combat.enemies; // started before a load made the saved enemies anew
                continue;
            }
            Creature creature;
            creature.kind = kind;
            if (NavAgent* agent = world.tryGet<NavAgent>(entity))
            {
                agent->maxSpeed = spec.walkSpeed;
                creature.acceleration = agent->maxAcceleration;
            }
            world.emplace<Creature>(entity, creature);
            Health health = makeHealth(spec.health, 0.0f, 0.0f, spec.zones);
            health.model = entity;
            world.emplace<Health>(entity, health);
            ++combat.enemies;
        }
    }
}

void updateCreatures(ModuleContext& context, const Roster& roster, Combat& combat,
                     std::span<const AiActionRequest> actions, Entity player, f32 seconds)
{
    const Services services{.ai = context.service<AiService>(),
                            .nav = context.service<NavService>(),
                            .animation = context.service<AnimationService>()};
    World& world = context.world();
    std::array<Entity, kMaxCreatures> creatures{};
    u32 count = 0;
    world.query<const Creature, const Health>().each(
        [&](Entity entity, const Creature& creature, const Health&) {
            if (count < kMaxCreatures && creature.kind < roster.count)
            {
                creatures.at(count++) = entity;
            }
        });
    for (const Entity entity : std::span(creatures).first(count))
    {
        updateCreature(context, services, actions, roster.enemies.at(world.get<Creature>(entity).kind),
                       combat, entity, player, seconds);
    }
}

} // namespace shooter
