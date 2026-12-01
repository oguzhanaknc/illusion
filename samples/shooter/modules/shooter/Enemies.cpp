#include "Enemies.hpp"

#include "DataFields.hpp"

#include <illusion/core/Json.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace shooter
{

using namespace illusion;

namespace
{

using data::count;
using data::firstError;
using data::kRadiansPerDegree;
using data::number;

Expected<void, std::string> zones(const JsonValue& object, std::string_view path, HitZones& out)
{
    return firstError({number(object, path, "headHeight", 0.0f, 5.0f, out.headHeight),
                       number(object, path, "headMultiplier", 0.0f, 100.0f, out.headMultiplier)});
}

Expected<PlayerSpec, std::string> parsePlayer(const JsonValue& entry)
{
    constexpr std::string_view path = "/player";
    if (!entry.isObject())
    {
        return unexpected(std::string(path) + ": expected an object");
    }
    PlayerSpec spec;
    Expected<void, std::string> read =
        firstError({number(entry, path, "health", 1.0f, 10000.0f, spec.health),
                    number(entry, path, "regenDelay", 0.0f, 3600.0f, spec.regenDelay),
                    number(entry, path, "regenPerSecond", 0.0f, 10000.0f, spec.regenPerSecond),
                    zones(entry, path, spec.zones)});
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    return spec;
}

Expected<EnemySpec, std::string> parseEnemy(const JsonValue& entry, const std::string& path)
{
    if (!entry.isObject())
    {
        return unexpected(path + ": expected an object");
    }
    EnemySpec spec;
    const JsonValue cover = entry.find("cover");
    const JsonValue weapon = entry.find("weapon");
    const std::string coverPath = path + "/cover";
    const std::string weaponPath = path + "/weapon";
    f32 roundsPerMinute = 0.0f;
    Expected<void, std::string> read = firstError({
        data::name(entry, path, "name", spec.name),
        number(entry, path, "health", 1.0f, 10000.0f, spec.health),
        zones(entry, path, spec.zones),
        number(entry, path, "walkSpeed", 0.0f, 50.0f, spec.walkSpeed),
        number(entry, path, "runSpeed", 0.0f, 50.0f, spec.runSpeed),
        number(entry, path, "turnRate", 0.0f, 3600.0f, spec.turnRate, kRadiansPerDegree),
        number(entry, path, "reactionSeconds", 0.0f, 60.0f, spec.reactionSeconds),
        number(cover, coverPath, "radius", 0.0f, 1000.0f, spec.cover.radius),
        number(cover, coverPath, "minDistance", 0.0f, 1000.0f, spec.cover.minDistance),
        number(cover, coverPath, "maxAngle", 0.0f, 180.0f, spec.cover.maxAngle, kRadiansPerDegree),
        number(weapon, weaponPath, "damage", 0.0f, 10000.0f, spec.weapon.damage),
        number(weapon, weaponPath, "roundsPerMinute", 1.0f, 6000.0f, roundsPerMinute),
        count(weapon, weaponPath, "burst", 1, 1000, spec.weapon.burst),
        number(weapon, weaponPath, "spread", 0.0f, 45.0f, spec.weapon.spread, kRadiansPerDegree),
        number(weapon, weaponPath, "range", 1.0f, 10000.0f, spec.weapon.range),
        number(weapon, weaponPath, "aimSeconds", 0.0f, 60.0f, spec.weapon.aimSeconds),
        number(weapon, weaponPath, "aimHeight", 0.0f, 5.0f, spec.weapon.aimHeight),
    });
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    spec.weapon.interval = 60.0f / roundsPerMinute;
    return spec;
}

f32 flatDistance(const Vec3& a, const Vec3& b) noexcept
{
    return glm::length(Vec2(a.x - b.x, a.z - b.z));
}

} // namespace

Expected<Roster, std::string> parseEnemies(std::string_view json)
{
    const Expected<JsonDocument, JsonError> document = JsonDocument::parse(json);
    if (!document)
    {
        return unexpected(std::format("{}:{}: {}", document.error().line, document.error().column,
                                      document.error().message));
    }
    const JsonValue root = document->root();
    if (root.find("format").asString() != std::optional<std::string_view>("shooter.enemies") ||
        root.find("version").asU64() != std::optional<u64>(1))
    {
        return unexpected(std::string("/format: expected \"shooter.enemies\" version 1"));
    }
    Roster roster;
    Expected<PlayerSpec, std::string> player = parsePlayer(root.find("player"));
    if (!player)
    {
        return unexpected(std::move(player).error());
    }
    roster.player = *player;
    const JsonValue enemies = root.find("enemies");
    if (!enemies.isArray() || enemies.size() == 0 || enemies.size() > kMaxEnemyKinds)
    {
        return unexpected(std::format("/enemies: expected an array of 1 to {} enemies", kMaxEnemyKinds));
    }
    for (const JsonValue entry : enemies.elements())
    {
        Expected<EnemySpec, std::string> spec = parseEnemy(entry, std::format("/enemies/{}", roster.count));
        if (!spec)
        {
            return unexpected(std::move(spec).error());
        }
        for (u32 i = 0; i < roster.count; ++i)
        {
            if (roster.enemies.at(i).label() == spec->label())
            {
                return unexpected(
                    std::format("/enemies/{}/name: '{}' is taken", roster.count, spec->label()));
            }
        }
        roster.enemies.at(roster.count++) = *spec;
    }
    return roster;
}

std::optional<u32> chooseCover(std::span<const CoverPoint> points, u64 taken, const Vec3& from,
                               const Vec3& threat, const CoverSpec& spec) noexcept
{
    const f32 minCosine = std::cos(spec.maxAngle);
    std::optional<u32> best;
    f32 bestDistance = 0.0f;
    const usize count = std::min<usize>(points.size(), kMaxCoverPoints);
    for (usize i = 0; i < count; ++i)
    {
        const CoverPoint& point = points[i];
        if (((taken >> i) & 1u) != 0)
        {
            continue;
        }
        const f32 distance = flatDistance(point.position, from);
        const f32 threatDistance = flatDistance(point.position, threat);
        if (distance > spec.radius || threatDistance < spec.minDistance || !(threatDistance > 0.0f))
        {
            continue;
        }
        const Vec2 toThreat = Vec2(threat.x - point.position.x, threat.z - point.position.z) / threatDistance;
        if (glm::dot(toThreat, Vec2(point.facing.x, point.facing.z)) < minCosine)
        {
            continue;
        }
        if (!best || distance < bestDistance)
        {
            best = static_cast<u32>(i);
            bestDistance = distance;
        }
    }
    return best;
}

} // namespace shooter
