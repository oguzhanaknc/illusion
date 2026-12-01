#include "Damage.hpp"

#include <algorithm>

namespace shooter
{

Health makeHealth(f32 max, f32 regenDelay, f32 regenPerSecond, const HitZones& zones) noexcept
{
    Health health;
    health.current = max;
    health.max = max;
    health.regenDelay = regenDelay;
    health.regenPerSecond = regenPerSecond;
    health.zones = zones;
    return health;
}

f32 hitMultiplier(const HitZones& zones, illusion::BodyPart part) noexcept
{
    if (part == kHeadPart)
    {
        return zones.headMultiplier;
    }
    return part == kWeakPointPart ? zones.weakPointMultiplier : zones.bodyMultiplier;
}

DamageResult applyDamage(Health& health, f32 amount) noexcept
{
    DamageResult result;
    if (health.dead || !(amount > 0.0f))
    {
        return result;
    }
    result.applied = std::min(amount, health.current);
    health.current -= result.applied;
    health.taken += result.applied;
    health.sinceHit = 0.0f;
    ++health.hits;
    if (health.current <= 0.0f)
    {
        health.current = 0.0f;
        health.dead = true;
        result.killed = true;
    }
    return result;
}

void stepHealth(Health& health, f32 seconds) noexcept
{
    if (health.dead || !(seconds > 0.0f))
    {
        return;
    }
    health.sinceHit += seconds;
    if (health.regenDelay > 0.0f && health.sinceHit >= health.regenDelay)
    {
        health.current = std::min(health.current + health.regenPerSecond * seconds, health.max);
    }
}

} // namespace shooter
