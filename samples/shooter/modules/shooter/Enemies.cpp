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
using data::optionalNumber;

Expected<void, std::string> zones(const JsonValue& object, std::string_view path, HitZones& out)
{
    return firstError({number(object, path, "headHeight", 0.0f, 5.0f, out.headHeight),
                       number(object, path, "headMultiplier", 0.0f, 100.0f, out.headMultiplier),
                       optionalNumber(object, path, "bodyMultiplier", 0.0f, 100.0f, out.bodyMultiplier),
                       optionalNumber(object, path, "rearMultiplier", 0.0f, 100.0f, out.rearMultiplier)});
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

Expected<void, std::string> brain(const JsonValue& entry, const std::string& path, EnemyBrain& out)
{
    const std::optional<std::string_view> value = entry.find("brain").asString();
    constexpr std::array<std::string_view, 3> kNames{"soldier", "mech", "creature"};
    for (usize i = 0; i < kNames.size(); ++i)
    {
        if (value == kNames.at(i))
        {
            out = static_cast<EnemyBrain>(i);
            return {};
        }
    }
    return unexpected(path + "/brain: expected \"soldier\", \"mech\" or \"creature\"");
}

Expected<void, std::string> cover(const JsonValue& entry, const std::string& path, CoverSpec& out)
{
    const JsonValue cover = entry.find("cover");
    const std::string coverPath = path + "/cover";
    return firstError({number(cover, coverPath, "radius", 0.0f, 1000.0f, out.radius),
                       number(cover, coverPath, "minDistance", 0.0f, 1000.0f, out.minDistance),
                       number(cover, coverPath, "maxAngle", 0.0f, 180.0f, out.maxAngle, kRadiansPerDegree)});
}

Expected<void, std::string> weapon(const JsonValue& entry, const std::string& path, EnemyWeaponSpec& out)
{
    const JsonValue weapon = entry.find("weapon");
    const std::string weaponPath = path + "/weapon";
    f32 roundsPerMinute = 0.0f;
    Expected<void, std::string> read = firstError({
        number(weapon, weaponPath, "damage", 0.0f, 10000.0f, out.damage),
        number(weapon, weaponPath, "roundsPerMinute", 1.0f, 6000.0f, roundsPerMinute),
        count(weapon, weaponPath, "burst", 1, 1000, out.burst),
        number(weapon, weaponPath, "spread", 0.0f, 45.0f, out.spread, kRadiansPerDegree),
        number(weapon, weaponPath, "range", 1.0f, 10000.0f, out.range),
        number(weapon, weaponPath, "aimSeconds", 0.0f, 60.0f, out.aimSeconds),
        number(weapon, weaponPath, "aimHeight", 0.0f, 5.0f, out.aimHeight),
    });
    out.interval = 60.0f / std::max(roundsPerMinute, 1.0f);
    return read;
}

Expected<void, std::string> mech(const JsonValue& entry, const std::string& path, MechSpec& out)
{
    const JsonValue mech = entry.find("mech");
    const std::string mechPath = path + "/mech";
    return firstError({number(mech, mechPath, "range", 1.0f, 1000.0f, out.range),
                       number(mech, mechPath, "recoverSeconds", 0.0f, 60.0f, out.recoverSeconds),
                       number(mech, mechPath, "staggerDamage", 1.0f, 10000.0f, out.staggerDamage),
                       number(mech, mechPath, "staggerSeconds", 0.0f, 60.0f, out.staggerSeconds),
                       number(mech, mechPath, "deathSeconds", 0.0f, 60.0f, out.deathSeconds)});
}

Expected<void, std::string> melee(const JsonValue& entry, const std::string& path, MeleeSpec& out)
{
    const JsonValue melee = entry.find("melee");
    const std::string meleePath = path + "/melee";
    Expected<void, std::string> read = firstError({
        number(melee, meleePath, "damage", 0.0f, 10000.0f, out.damage),
        number(melee, meleePath, "reach", 0.1f, 100.0f, out.reach),
        number(melee, meleePath, "lungeRange", 0.1f, 100.0f, out.lungeRange),
        number(melee, meleePath, "lungeSpeed", 0.1f, 100.0f, out.lungeSpeed),
        number(melee, meleePath, "windupSeconds", 0.0f, 60.0f, out.windupSeconds),
        number(melee, meleePath, "lungeSeconds", 0.01f, 60.0f, out.lungeSeconds),
        number(melee, meleePath, "recoverSeconds", 0.0f, 60.0f, out.recoverSeconds),
        number(melee, meleePath, "flankRadius", 0.0f, 1000.0f, out.flankRadius),
        number(melee, meleePath, "flankAngle", 0.0f, 180.0f, out.flankAngle, kRadiansPerDegree),
    });
    if (read && out.reach > out.lungeRange)
    {
        return unexpected(meleePath + "/reach: must not be more than lungeRange");
    }
    return read;
}

Expected<EnemySpec, std::string> parseEnemy(const JsonValue& entry, const std::string& path)
{
    if (!entry.isObject())
    {
        return unexpected(path + ": expected an object");
    }
    EnemySpec spec;
    Expected<void, std::string> read = firstError({
        data::name(entry, path, "name", spec.name),
        brain(entry, path, spec.brain),
        number(entry, path, "health", 1.0f, 10000.0f, spec.health),
        zones(entry, path, spec.zones),
        number(entry, path, "walkSpeed", 0.0f, 50.0f, spec.walkSpeed),
        number(entry, path, "runSpeed", 0.0f, 50.0f, spec.runSpeed),
        number(entry, path, "turnRate", 0.0f, 3600.0f, spec.turnRate, kRadiansPerDegree),
        number(entry, path, "reactionSeconds", 0.0f, 60.0f, spec.reactionSeconds),
    });
    if (read)
    {
        switch (spec.brain)
        {
        case EnemyBrain::Soldier:
            read = firstError({cover(entry, path, spec.cover), weapon(entry, path, spec.weapon)});
            break;
        case EnemyBrain::Mech:
            read = firstError({weapon(entry, path, spec.weapon), mech(entry, path, spec.mech)});
            break;
        case EnemyBrain::Creature:
            read = melee(entry, path, spec.melee);
            break;
        }
    }
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    return spec;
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

bool withinRange(f32 distance, f32 range, bool wasWithin) noexcept
{
    return distance <= range + (wasWithin ? kRangeHysteresis : 0.0f);
}

void startVolley(const EnemySpec& spec, Volley& volley, const Vec3& aimPoint) noexcept
{
    volley.phase = VolleyPhase::Telegraph;
    volley.left = spec.weapon.aimSeconds;
    volley.cooldown = 0.0f;
    volley.shotsLeft = spec.weapon.burst;
    volley.aimPoint = aimPoint;
}

u32 stepVolley(const EnemySpec& spec, Volley& volley, f32 seconds) noexcept
{
    u32 shots = 0;
    f32 time = seconds;
    if (volley.phase == VolleyPhase::Telegraph)
    {
        volley.left -= time;
        if (volley.left > 0.0f)
        {
            return 0;
        }
        time = -volley.left;
        volley.phase = VolleyPhase::Firing;
        volley.cooldown = 0.0f;
    }
    if (volley.phase == VolleyPhase::Firing)
    {
        volley.cooldown -= time;
        while (volley.cooldown <= 0.0f && volley.shotsLeft > 0)
        {
            ++shots;
            --volley.shotsLeft;
            volley.cooldown += spec.weapon.interval;
        }
        if (volley.shotsLeft > 0)
        {
            return shots;
        }
        volley.phase = VolleyPhase::Recover;
        volley.left = spec.mech.recoverSeconds;
        return shots;
    }
    if (volley.phase == VolleyPhase::Recover)
    {
        volley.left -= time;
        if (volley.left <= 0.0f)
        {
            volley.phase = VolleyPhase::Idle;
            volley.left = 0.0f;
        }
    }
    return shots;
}

std::optional<Vec3> flankPoint(const MeleeSpec& spec, const Vec3& from, const Vec3& target, f32 side) noexcept
{
    const f32 distance = flatDistance(from, target);
    if (distance <= spec.lungeRange || !(distance > 0.0f))
    {
        return std::nullopt;
    }
    const Vec2 away = Vec2(from.x - target.x, from.z - target.z) / distance;
    const f32 angle = side > 0.0f ? spec.flankAngle : -spec.flankAngle;
    const f32 c = std::cos(angle);
    const f32 s = std::sin(angle);
    const Vec2 turned(away.x * c - away.y * s, away.x * s + away.y * c);
    return Vec3(target.x + turned.x * spec.flankRadius, target.y, target.z + turned.y * spec.flankRadius);
}

} // namespace shooter
