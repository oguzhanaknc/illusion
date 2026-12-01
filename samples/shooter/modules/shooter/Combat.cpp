#include "Combat.hpp"

#include "Weapons.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/ai/AiService.hpp>
#include <illusion/animation/AnimationService.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/physics/PhysicsService.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr u32 kAllLayers = 0xFFFFFFFFu;
// A hit comes from behind when the direction to the shooter is within 60 degrees of the model's back.
constexpr f32 kRearCosine = -0.5f;

bool fromBehind(const Transform& model, const Vec3& from)
{
    const Vec3 axis = model.rotation * Vec3(0.0f, 0.0f, 1.0f);
    const Vec2 forward(axis.x, axis.z);
    const Vec2 toShooter(from.x - model.position.x, from.z - model.position.z);
    if (glm::length(forward) < 1e-4f || glm::length(toShooter) < 1e-4f)
    {
        return false;
    }
    return glm::dot(glm::normalize(forward), glm::normalize(toShooter)) < kRearCosine;
}

} // namespace

void findCoverPoints(ModuleContext& context, Combat& combat)
{
    const SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return;
    }
    const World& world = context.world();
    std::array<Entity, kMaxCoverPoints> found{};
    const u32 count = std::min(scenes->findTagged("cover", found), kMaxCoverPoints);
    combat.coverCount = 0;
    for (const Entity entity : std::span(found).first(count))
    {
        const Transform* transform = world.tryGet<Transform>(entity);
        if (transform == nullptr)
        {
            continue;
        }
        const Vec3 axis = transform->rotation * Vec3(0.0f, 0.0f, 1.0f);
        const Vec2 flat(axis.x, axis.z);
        CoverPoint& point = combat.covers.at(combat.coverCount++);
        point.position = transform->position;
        point.facing = glm::length(flat) > 1e-4f ? Vec3(flat.x, 0.0f, flat.y) / glm::length(flat)
                                                 : Vec3(0.0f, 0.0f, 1.0f);
    }
}

DamageResult hurt(ModuleContext& context, Entity target, f32 amount, const Vec3& from, const Vec3& point)
{
    World& world = context.world();
    Health* health = world.isAlive(target) ? world.tryGet<Health>(target) : nullptr;
    const Transform* transform = world.isAlive(target) ? world.tryGet<Transform>(target) : nullptr;
    if (health == nullptr || health->dead)
    {
        return {};
    }
    const Transform* model = world.isAlive(health->model) ? world.tryGet<Transform>(health->model) : nullptr;
    const f32 height = transform != nullptr ? point.y - transform->position.y : 0.0f;
    const bool behind = model != nullptr && fromBehind(*model, from);
    const DamageResult result = applyDamage(*health, amount * hitMultiplier(health->zones, height, behind));
    health->lastFrom = from;
    if (height >= health->zones.headHeight)
    {
        ++health->headHits;
    }
    else if (behind)
    {
        ++health->rearHits;
    }
    AnimationService* animation = context.service<AnimationService>();
    if (animation != nullptr && world.isAlive(health->model))
    {
        static_cast<void>(animation->setTrigger(health->model, "hit"));
        if (result.killed)
        {
            static_cast<void>(animation->setRagdoll(health->model, true));
        }
    }
    if (result.killed)
    {
        if (AiStimulus* stimulus = world.tryGet<AiStimulus>(target))
        {
            stimulus->visible = false;
        }
        ILL_LOG_INFO("Shooter", "entity {} died after {} hits", target.index, health->hits);
    }
    return result;
}

void updateCombat(ModuleContext& context, Combat& combat, Entity player, f32 seconds)
{
    World& world = context.world();
    world.query<Health>().each([seconds](Entity, Health& health) { stepHealth(health, seconds); });
    combat.seconds += seconds;
    if (combat.outcome != Outcome::Fighting)
    {
        return;
    }
    const Health* health = world.isAlive(player) ? world.tryGet<Health>(player) : nullptr;
    if (health != nullptr && health->dead)
    {
        combat.outcome = Outcome::Lost;
    }
    else if (combat.enemies > 0 && combat.kills >= combat.enemies)
    {
        combat.outcome = Outcome::Won;
    }
    if (combat.outcome != Outcome::Fighting)
    {
        combat.endedAt = combat.seconds;
        ILL_LOG_INFO("Shooter", "the fight is {} after {:.1f} s",
                     combat.outcome == Outcome::Won ? "won" : "lost", combat.seconds);
    }
}

Perceived perceive(const AiService& ai, Entity self, Entity player)
{
    std::array<AiPerceived, kMaxPerceived> perceived{};
    const u32 count = std::min(ai.perceived(self, perceived).valueOr(0u), kMaxPerceived);
    Perceived result;
    for (const AiPerceived& entry : std::span(perceived).first(count))
    {
        if (entry.entity != player || !entry.current)
        {
            continue;
        }
        (entry.sense == AiSense::Sight ? result.sees : result.hears) = true;
    }
    return result;
}

bool stillEngaged(const AiService& ai, Entity self, Entity player, bool sees, bool wasEngaged,
                  bool playerAlive)
{
    const Expected<BlackboardValue, AiError> remembered = ai.value(self, "target");
    const bool tracking = remembered.hasValue() && remembered->set && remembered->entity == player;
    return playerAlive && (sees || (wasEngaged && tracking));
}

void turnTowards(Transform& transform, const Vec3& point, f32 maxTurn)
{
    const Vec2 to(point.x - transform.position.x, point.z - transform.position.z);
    if (glm::length(to) < 1e-3f)
    {
        return;
    }
    const Vec3 axis = transform.rotation * Vec3(0.0f, 0.0f, 1.0f);
    const f32 current = std::atan2(axis.x, axis.z);
    const f32 wanted = std::atan2(to.x, to.y);
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    f32 delta = std::remainder(wanted - current, 2.0f * kPi);
    delta = std::clamp(delta, -maxTurn, maxTurn);
    transform.rotation = glm::angleAxis(current + delta, Vec3(0.0f, 1.0f, 0.0f));
}

Vec3 eyeOf(const ModuleContext& context, Entity entity, const Transform& transform, f32 fallback)
{
    const AiPerception* perception = context.world().tryGet<AiPerception>(entity);
    return transform.position + Vec3(0.0f, perception != nullptr ? perception->eyeHeight : fallback, 0.0f);
}

bool shootAt(ModuleContext& context, const EnemyWeaponSpec& weapon, Entity shooter, const Vec3& eye,
             const Vec3& aim, Entity player, Random& random)
{
    if (glm::length(aim - eye) < 1e-3f)
    {
        return false;
    }
    const Vec3 direction = spreadDirection(glm::normalize(aim - eye), weapon.spread, random);
    const PhysicsService* physics = context.service<PhysicsService>();
    const std::optional<RaycastHit> hit =
        physics != nullptr ? physics->raycast(eye, direction, weapon.range, kAllLayers, shooter)
                           : std::nullopt;
    return hit && hit->entity == player &&
           hurt(context, player, weapon.damage, eye, hit->point).applied > 0.0f;
}

} // namespace shooter
