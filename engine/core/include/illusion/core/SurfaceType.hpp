#pragma once

/// @file
/// Surface types (ADR 0068): what a surface is made of ("concrete", "metal", "grass"), named on Colliders and
/// materials and reported by physics queries, so that footsteps, impacts and decals pick their sound and
/// effect. A SurfaceType is the hash of its name; the project lists the names for editors
/// (`PhysicsSettings::surfaceTypes`).

#include <illusion/core/Base.hpp>
#include <illusion/core/Hash.hpp>

#include <span>
#include <string>
#include <string_view>

namespace illusion
{

/// A surface type, compared by the hash of its name; the default value is "no surface type".
struct SurfaceType
{
    u64 id = 0; ///< fnv1a64() of the name; 0 for none.

    /// The surface type named @p name (case-sensitive); none for an empty name.
    [[nodiscard]] static constexpr SurfaceType fromName(std::string_view name) noexcept
    {
        if (name.empty())
        {
            return {};
        }
        const u64 hash = fnv1a64(name);
        return SurfaceType{hash != 0 ? hash : 1};
    }

    /// True for a named surface type.
    [[nodiscard]] constexpr bool valid() const noexcept { return id != 0; }

    /// Surface types are equal when their names are.
    friend constexpr bool operator==(const SurfaceType&, const SurfaceType&) noexcept = default;
};

/// The name of @p type among @p names (a project's `PhysicsSettings::surfaceTypes`), or empty when it is none
/// of them.
[[nodiscard]] inline std::string_view surfaceTypeName(std::span<const std::string> names,
                                                      SurfaceType type) noexcept
{
    if (!type.valid())
    {
        return {};
    }
    for (const std::string& name : names)
    {
        if (SurfaceType::fromName(name) == type)
        {
            return name;
        }
    }
    return {};
}

} // namespace illusion
