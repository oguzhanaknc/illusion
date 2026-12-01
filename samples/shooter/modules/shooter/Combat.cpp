#include "Combat.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/animation/AnimationService.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <span>

namespace shooter
{

using namespace illusion;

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
    const f32 height = transform != nullptr ? point.y - transform->position.y : 0.0f;
    const DamageResult result = applyDamage(*health, amount * hitMultiplier(health->zones, height));
    health->lastFrom = from;
    if (height >= health->zones.headHeight)
    {
        ++health->headHits;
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

} // namespace shooter
