#pragma once

// Readers of the fields of the shooter's data files (weapons.json, enemies.json): each checks the range and
// names the JSON path in its error.

#include <illusion/core/Expected.hpp>
#include <illusion/core/Json.hpp>

#include <algorithm>
#include <array>
#include <format>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>

namespace shooter::data
{

using illusion::f32;
using illusion::u32;

inline constexpr f32 kRadiansPerDegree = std::numbers::pi_v<f32> / 180.0f;

/// Reads the number @p key of @p object into @p out (scaled by @p scale), within [low, high].
inline illusion::Expected<void, std::string> number(const illusion::JsonValue& object, std::string_view path,
                                                    std::string_view key, f32 low, f32 high, f32& out,
                                                    f32 scale = 1.0f)
{
    const std::optional<illusion::f64> value = object.find(key).asF64();
    if (!value || !(*value >= static_cast<illusion::f64>(low)) ||
        !(*value <= static_cast<illusion::f64>(high)))
    {
        return illusion::unexpected(
            std::format("{}/{}: expected a number from {} to {}", path, key, low, high));
    }
    out = static_cast<f32>(*value) * scale;
    return {};
}

/// Reads the number @p key of @p object like number(), or leaves @p out as it is when the key is missing.
inline illusion::Expected<void, std::string> optionalNumber(const illusion::JsonValue& object,
                                                            std::string_view path, std::string_view key,
                                                            f32 low, f32 high, f32& out, f32 scale = 1.0f)
{
    if (object.find(key).isAbsent())
    {
        return {};
    }
    return number(object, path, key, low, high, out, scale);
}

/// Reads the whole number @p key of @p object into @p out, within [low, high].
inline illusion::Expected<void, std::string> count(const illusion::JsonValue& object, std::string_view path,
                                                   std::string_view key, u32 low, u32 high, u32& out)
{
    const std::optional<illusion::u64> value = object.find(key).asU64();
    if (!value || *value < low || *value > high)
    {
        return illusion::unexpected(
            std::format("{}/{}: expected a whole number from {} to {}", path, key, low, high));
    }
    out = static_cast<u32>(*value);
    return {};
}

/// Reads the name @p key of @p object into the zero-terminated @p out.
template <illusion::usize N>
illusion::Expected<void, std::string> name(const illusion::JsonValue& object, std::string_view path,
                                           std::string_view key, std::array<char, N>& out)
{
    const std::optional<std::string_view> value = object.find(key).asString();
    if (!value || value->empty() || value->size() >= N)
    {
        return illusion::unexpected(std::format("{}/{}: expected a name of 1 to {} bytes", path, key, N - 1));
    }
    out.fill('\0');
    std::copy(value->begin(), value->end(), out.begin());
    return {};
}

/// The first error of @p reads, or success.
inline illusion::Expected<void, std::string>
firstError(std::initializer_list<illusion::Expected<void, std::string>> reads)
{
    for (const illusion::Expected<void, std::string>& read : reads)
    {
        if (!read)
        {
            return illusion::unexpected(read.error());
        }
    }
    return {};
}

} // namespace shooter::data
