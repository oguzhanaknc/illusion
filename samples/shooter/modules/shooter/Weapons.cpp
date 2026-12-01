#include "Weapons.hpp"

#include <illusion/core/Json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr f32 kRadiansPerDegree = std::numbers::pi_v<f32> / 180.0f;

// Reads the number @p key of @p object into @p out (scaled by @p scale), within [low, high].
Expected<void, std::string> number(const JsonValue& object, std::string_view path, std::string_view key,
                                   f32 low, f32 high, f32& out, f32 scale = 1.0f)
{
    const std::optional<f64> value = object.find(key).asF64();
    if (!value || !(*value >= static_cast<f64>(low)) || !(*value <= static_cast<f64>(high)))
    {
        return unexpected(std::format("{}/{}: expected a number from {} to {}", path, key, low, high));
    }
    out = static_cast<f32>(*value) * scale;
    return {};
}

Expected<void, std::string> count(const JsonValue& object, std::string_view path, std::string_view key,
                                  u32 low, u32 high, u32& out)
{
    const std::optional<u64> value = object.find(key).asU64();
    if (!value || *value < low || *value > high)
    {
        return unexpected(std::format("{}/{}: expected a whole number from {} to {}", path, key, low, high));
    }
    out = static_cast<u32>(*value);
    return {};
}

Expected<WeaponSpec, std::string> parseWeapon(const JsonValue& entry, const std::string& path)
{
    if (!entry.isObject())
    {
        return unexpected(path + ": expected an object");
    }
    WeaponSpec spec;
    const std::optional<std::string_view> name = entry.find("name").asString();
    if (!name || name->empty() || name->size() >= spec.name.size())
    {
        return unexpected(
            std::format("{}/name: expected a name of 1 to {} bytes", path, spec.name.size() - 1));
    }
    std::copy(name->begin(), name->end(), spec.name.begin());
    const std::optional<bool> automatic = entry.find("automatic").asBool();
    if (!automatic)
    {
        return unexpected(path + "/automatic: expected true or false");
    }
    spec.automatic = *automatic;
    f32 roundsPerMinute = 0.0f;
    f32 fieldOfView = 0.0f;
    const JsonValue spread = entry.find("spread");
    const JsonValue recoil = entry.find("recoil");
    const std::string spreadPath = path + "/spread";
    const std::string recoilPath = path + "/recoil";
    for (Expected<void, std::string> read :
         {number(entry, path, "damage", 0.0f, 10000.0f, spec.damage),
          number(entry, path, "roundsPerMinute", 1.0f, 6000.0f, roundsPerMinute),
          count(entry, path, "magazine", 1, 1000, spec.magazine),
          count(entry, path, "reserve", 0, 100000, spec.reserve),
          number(entry, path, "reloadSeconds", 0.0f, 60.0f, spec.reloadSeconds),
          number(entry, path, "range", 1.0f, 10000.0f, spec.range),
          number(entry, path, "aimFieldOfView", 5.0f, 120.0f, fieldOfView, kRadiansPerDegree),
          number(spread, spreadPath, "hip", 0.0f, 45.0f, spec.hipSpread, kRadiansPerDegree),
          number(spread, spreadPath, "aim", 0.0f, 45.0f, spec.aimSpread, kRadiansPerDegree),
          number(spread, spreadPath, "perShot", 0.0f, 45.0f, spec.spreadPerShot, kRadiansPerDegree),
          number(spread, spreadPath, "max", 0.0f, 45.0f, spec.maxSpread, kRadiansPerDegree),
          number(spread, spreadPath, "recovery", 0.0f, 3600.0f, spec.spreadRecovery, kRadiansPerDegree),
          number(recoil, recoilPath, "pitch", 0.0f, 45.0f, spec.recoilPitch, kRadiansPerDegree),
          number(recoil, recoilPath, "yaw", 0.0f, 45.0f, spec.recoilYaw, kRadiansPerDegree),
          number(recoil, recoilPath, "recovery", 0.0f, 3600.0f, spec.recoilRecovery, kRadiansPerDegree)})
    {
        if (!read)
        {
            return unexpected(std::move(read).error());
        }
    }
    if (spec.maxSpread < std::max(spec.hipSpread, spec.aimSpread))
    {
        return unexpected(path + "/spread/max: must not be less than hip and aim");
    }
    spec.interval = 60.0f / roundsPerMinute;
    spec.aimFieldOfView = fieldOfView;
    return spec;
}

} // namespace

Expected<Arsenal, std::string> parseWeapons(std::string_view json)
{
    const Expected<JsonDocument, JsonError> document = JsonDocument::parse(json);
    if (!document)
    {
        return unexpected(std::format("{}:{}: {}", document.error().line, document.error().column,
                                      document.error().message));
    }
    const JsonValue root = document->root();
    if (root.find("format").asString() != std::optional<std::string_view>("shooter.weapons") ||
        root.find("version").asU64() != std::optional<u64>(1))
    {
        return unexpected(std::string("/format: expected \"shooter.weapons\" version 1"));
    }
    const JsonValue weapons = root.find("weapons");
    if (!weapons.isArray() || weapons.size() == 0 || weapons.size() > kMaxWeapons)
    {
        return unexpected(std::format("/weapons: expected an array of 1 to {} weapons", kMaxWeapons));
    }
    Arsenal arsenal;
    for (const JsonValue entry : weapons.elements())
    {
        Expected<WeaponSpec, std::string> spec =
            parseWeapon(entry, std::format("/weapons/{}", arsenal.count));
        if (!spec)
        {
            return unexpected(std::move(spec).error());
        }
        for (u32 i = 0; i < arsenal.count; ++i)
        {
            if (arsenal.weapons.at(i).label() == spec->label())
            {
                return unexpected(
                    std::format("/weapons/{}/name: '{}' is taken", arsenal.count, spec->label()));
            }
        }
        arsenal.weapons.at(arsenal.count++) = *spec;
    }
    return arsenal;
}

WeaponState makeWeaponState(const WeaponSpec& spec) noexcept
{
    return {.ammo = spec.magazine,
            .reserve = spec.reserve,
            .cooldown = 0.0f,
            .reloadLeft = 0.0f,
            .spread = spec.hipSpread};
}

void stepWeapon(const WeaponSpec& spec, WeaponState& state, f32 seconds, bool aiming) noexcept
{
    state.cooldown = std::max(state.cooldown - seconds, 0.0f);
    if (state.reloadLeft > 0.0f)
    {
        state.reloadLeft -= seconds;
        if (state.reloadLeft <= 0.0f)
        {
            state.reloadLeft = 0.0f;
            const u32 moved = std::min(spec.magazine - std::min(state.ammo, spec.magazine), state.reserve);
            state.ammo += moved;
            state.reserve -= moved;
        }
    }
    const f32 rest = aiming ? spec.aimSpread : spec.hipSpread;
    const f32 recovery = spec.spreadRecovery * seconds;
    state.spread = state.spread > rest ? std::max(state.spread - recovery, rest)
                                       : std::min(state.spread + recovery, rest);
}

bool startReload(const WeaponSpec& spec, WeaponState& state) noexcept
{
    if (state.reloadLeft <= 0.0f && state.ammo < spec.magazine && state.reserve > 0)
    {
        state.reloadLeft = std::max(spec.reloadSeconds, 1e-4f);
    }
    return state.reloadLeft > 0.0f;
}

bool canFire(const WeaponState& state) noexcept
{
    return state.cooldown <= 0.0f && state.reloadLeft <= 0.0f && state.ammo > 0;
}

std::optional<Shot> fireWeapon(const WeaponSpec& spec, WeaponState& state, const Vec3& forward,
                               Random& random) noexcept
{
    if (!canFire(state))
    {
        return std::nullopt;
    }
    Shot shot;
    shot.direction = spreadDirection(forward, state.spread, random);
    shot.recoilPitch = spec.recoilPitch;
    shot.recoilYaw = spec.recoilYaw * (2.0f * random.uniformF32() - 1.0f);
    --state.ammo;
    state.cooldown = spec.interval;
    state.spread = std::min(state.spread + spec.spreadPerShot, spec.maxSpread);
    if (state.ammo == 0)
    {
        static_cast<void>(startReload(spec, state));
    }
    return shot;
}

Vec3 spreadDirection(const Vec3& forward, f32 angle, Random& random) noexcept
{
    // Uniform over the disc the cone cuts at unit distance, which for small angles is uniform over the cone.
    const f32 radius = std::tan(std::clamp(angle, 0.0f, 1.5f)) * std::sqrt(random.uniformF32());
    const f32 turn = 2.0f * std::numbers::pi_v<f32> * random.uniformF32();
    const Vec3 helper = std::abs(forward.y) < 0.99f ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
    const Vec3 right = glm::normalize(glm::cross(forward, helper));
    const Vec3 up = glm::cross(right, forward);
    return glm::normalize(forward + right * (radius * std::cos(turn)) + up * (radius * std::sin(turn)));
}

} // namespace shooter
