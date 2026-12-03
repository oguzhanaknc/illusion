#include "Mechs.hpp"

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

constexpr f32 kDefaultEye = 2.8f; // eye (and cannon) height without an AiPerception

// The services one update of the mechs uses; any may be missing.
struct Services
{
    AiService* ai = nullptr;
    NavService* nav = nullptr;
    AnimationService* animation = nullptr;
};

// The graph braces and raises the cannons through the telegraph and recoils while firing.
void showVolley(const Services& services, Entity entity, VolleyPhase phase)
{
    if (services.animation != nullptr)
    {
        static_cast<void>(services.animation->setBool(entity, "charge", phase == VolleyPhase::Telegraph));
        static_cast<void>(services.animation->setBool(entity, "firing", phase == VolleyPhase::Firing));
    }
}

// Ends the running volley action (if any) with @p success.
void endVolley(const Services& services, Entity entity, Mech& mech, bool success)
{
    if (mech.volleying && services.ai != nullptr)
    {
        static_cast<void>(services.ai->finishAction(entity, mech.action, success));
    }
    mech.volleying = false;
    mech.volley = Volley{};
    showVolley(services, entity, VolleyPhase::Idle);
}

// The killing hit begins the death sequence: the tree and the legs stop, the graph collapses.
void die(World& world, const Services& services, const EnemySpec& spec, Combat& combat, Entity entity,
         Mech& mech)
{
    endVolley(services, entity, mech, false);
    mech.dead = true;
    mech.engaged = false;
    mech.deathLeft = spec.mech.deathSeconds;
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
        static_cast<void>(services.animation->setBool(entity, "dead", true));
    }
    ++combat.kills;
}

// Damage taken outside a stagger adds up; enough of it staggers the mech out of its volley.
void takeDamage(const Services& services, const EnemySpec& spec, const Health& health, Entity entity,
                Mech& mech)
{
    const f32 taken = health.taken - mech.takenSeen;
    mech.takenSeen = health.taken;
    if (taken > 0.0f && !mech.engaged && services.ai != nullptr)
    {
        static_cast<void>(services.ai->setVector(entity, "lastKnown", health.lastFrom));
    }
    if (mech.staggerLeft > 0.0f)
    {
        return;
    }
    mech.staggerBuild += taken;
    if (mech.staggerBuild < spec.mech.staggerDamage)
    {
        return;
    }
    mech.staggerBuild = 0.0f;
    mech.staggerLeft = spec.mech.staggerSeconds;
    ++mech.staggers;
    endVolley(services, entity, mech, false);
    if (services.nav != nullptr)
    {
        static_cast<void>(services.nav->stop(entity));
    }
    if (services.ai != nullptr)
    {
        static_cast<void>(services.ai->setBool(entity, "staggered", true));
    }
    if (services.animation != nullptr)
    {
        static_cast<void>(services.animation->setTrigger(entity, "stagger"));
    }
}

// Serves the volley actions the mech's tree started or aborted in the last update.
void serveActions(const Services& services, std::span<const AiActionRequest> actions, const EnemySpec& spec,
                  Entity entity, const Vec3& aimPoint, Mech& mech)
{
    for (const AiActionRequest& request : actions)
    {
        if (request.entity != entity || request.name != "volley")
        {
            continue;
        }
        if (request.phase == AiActionPhase::Aborted)
        {
            if (mech.volleying && request.action == mech.action)
            {
                mech.volleying = false;
                mech.volley = Volley{};
                showVolley(services, entity, VolleyPhase::Idle);
            }
            continue;
        }
        if (!mech.engaged || mech.staggerLeft > 0.0f)
        {
            static_cast<void>(services.ai->finishAction(entity, request.action, false));
            continue;
        }
        mech.volleying = true;
        mech.action = request.action;
        startVolley(spec, mech.volley, aimPoint);
        ++mech.telegraphs;
        showVolley(services, entity, VolleyPhase::Telegraph);
    }
}

void updateMech(ModuleContext& context, const Services& services, std::span<const AiActionRequest> actions,
                const EnemySpec& spec, Combat& combat, Entity entity, Entity player, f32 seconds)
{
    World& world = context.world();
    Mech mech = world.get<Mech>(entity);
    const Health& health = world.get<Health>(entity);
    Transform* transform = world.tryGet<Transform>(entity);
    if (mech.wrecked || transform == nullptr || services.ai == nullptr)
    {
        return;
    }
    if (mech.dead)
    {
        mech.deathLeft -= seconds;
        if (mech.deathLeft <= 0.0f)
        {
            mech.deathLeft = 0.0f;
            mech.wrecked = true;
            ILL_LOG_INFO("Shooter", "mech {} is a wreck", entity.index);
            if (Effects* effects = findEffects(world))
            {
                explosionEffect(context, *effects, transform->position);
            }
        }
        world.get<Mech>(entity) = mech;
        return;
    }
    if (health.dead)
    {
        die(world, services, spec, combat, entity, mech);
        world.get<Mech>(entity) = mech;
        return;
    }
    AiService& ai = *services.ai;
    const Transform* target = world.isAlive(player) ? world.tryGet<Transform>(player) : nullptr;
    const Health* targetHealth = world.isAlive(player) ? world.tryGet<Health>(player) : nullptr;
    const bool targetAlive = target != nullptr && (targetHealth == nullptr || !targetHealth->dead);
    const Vec3 playerFeet = target != nullptr ? target->position : Vec3(0.0f);

    takeDamage(services, spec, health, entity, mech);
    if (mech.staggerLeft > 0.0f)
    {
        mech.staggerLeft -= seconds;
        if (mech.staggerLeft <= 0.0f)
        {
            mech.staggerLeft = 0.0f;
            static_cast<void>(ai.setBool(entity, "staggered", false));
        }
    }

    const Perceived perceived = perceive(ai, entity, player);
    mech.saw = mech.saw || perceived.sees;
    mech.heard = mech.heard || perceived.hears;
    mech.engaged = stillEngaged(ai, entity, player, perceived.sees, mech.engaged, targetAlive);
    mech.inRange = mech.engaged &&
                   withinRange(flatDistance(transform->position, playerFeet), spec.mech.range, mech.inRange);
    static_cast<void>(ai.setBool(entity, "engaged", mech.engaged));
    static_cast<void>(ai.setBool(entity, "inRange", mech.inRange));
    if (NavAgent* agent = world.tryGet<NavAgent>(entity))
    {
        const Expected<BlackboardValue, AiError> lastKnown = ai.value(entity, "lastKnown");
        const bool hurrying = mech.engaged || (lastKnown.hasValue() && lastKnown->set);
        agent->maxSpeed = hurrying ? spec.runSpeed : spec.walkSpeed;
    }

    const u32 telegraphs = mech.telegraphs;
    serveActions(services, actions, spec, entity, playerFeet + Vec3(0.0f, spec.weapon.aimHeight, 0.0f), mech);
    if (Effects* effects = findEffects(world); effects != nullptr && mech.telegraphs != telegraphs)
    {
        playSound(context, *effects, Sound::MechCharge, transform->position);
    }
    if (mech.volleying && !mech.engaged)
    {
        endVolley(services, entity, mech, false);
    }

    // The volley: it turns to the point it locked, fires at it and recovers; between volleys it faces the
    // player.
    const f32 maxTurn = spec.turnRate * seconds;
    if (mech.volleying)
    {
        turnTowards(*transform, mech.volley.aimPoint, maxTurn);
        const VolleyPhase before = mech.volley.phase;
        const u32 shots = stepVolley(spec, mech.volley, seconds);
        const Vec3 eye = eyeOf(context, entity, *transform, kDefaultEye);
        for (u32 shot = 0; shot < shots; ++shot)
        {
            ++mech.shots;
            if (shootAt(context, spec.weapon, entity, eye, mech.volley.aimPoint, player, mech.random,
                        Sound::MechCannon))
            {
                ++mech.hits;
            }
        }
        if (mech.volley.phase != before)
        {
            showVolley(services, entity, mech.volley.phase);
        }
        if (mech.volley.phase == VolleyPhase::Idle)
        {
            ++mech.volleys;
            endVolley(services, entity, mech, true);
        }
    }
    else if (mech.engaged && mech.inRange && mech.staggerLeft <= 0.0f)
    {
        turnTowards(*transform, playerFeet, maxTurn);
    }
    world.get<Mech>(entity) = mech;
}

} // namespace

void startMechs(ModuleContext& context, const Roster& roster, Combat& combat)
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
        if (spec.brain != EnemyBrain::Mech)
        {
            continue;
        }
        std::array<Entity, kMaxMechs> found{};
        const u32 count = std::min(scenes->findTagged(spec.label(), found), kMaxMechs);
        for (const Entity entity : std::span(found).first(count))
        {
            if (world.has<Health>(entity))
            {
                ++combat.enemies; // started before a load made the saved enemies anew
                continue;
            }
            Mech mech;
            mech.kind = kind;
            mech.random.seed(0x3EC4'0011u + combat.enemies);
            world.emplace<Mech>(entity, mech);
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

void updateMechs(ModuleContext& context, const Roster& roster, Combat& combat,
                 std::span<const AiActionRequest> actions, Entity player, f32 seconds)
{
    const Services services{.ai = context.service<AiService>(),
                            .nav = context.service<NavService>(),
                            .animation = context.service<AnimationService>()};
    World& world = context.world();
    std::array<Entity, kMaxMechs> mechs{};
    u32 count = 0;
    world.query<const Mech, const Health>().each([&](Entity entity, const Mech& mech, const Health&) {
        if (count < kMaxMechs && mech.kind < roster.count)
        {
            mechs.at(count++) = entity;
        }
    });
    for (const Entity entity : std::span(mechs).first(count))
    {
        updateMech(context, services, actions, roster.enemies.at(world.get<Mech>(entity).kind), combat,
                   entity, player, seconds);
    }
}

} // namespace shooter
