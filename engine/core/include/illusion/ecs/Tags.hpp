#pragma once

/// @file
/// The Tags Component: a few labels that game code finds Entities by (SceneService::findTagged(), ADR 0068).
///
/// @code
/// world.create(illusion::Name{"Guard"}, illusion::Tags{{"enemy", "patrol"}});
/// if (illusion::hasTag(world.get<illusion::Tags>(entity), "enemy"))
/// {
///     // ...
/// }
/// @endcode

#include <illusion/core/Base.hpp>

#include <array>
#include <string>
#include <string_view>

namespace illusion
{

/// Tags one Entity can carry.
inline constexpr usize kMaxEntityTags = 4;

/// Labels of an Entity (reflected as "illusion.Tags"), saved with the scene. Empty entries are unused; a tag
/// follows the rules of entity names (entityNameError()). Game code that writes the values of an existing
/// Tags calls `world.markChanged<Tags>()` so that SceneService::findTagged() sees the change.
struct Tags
{
    std::array<std::string, kMaxEntityTags> values{}; ///< The tags, UTF-8; empty entries are unused.

    /// Tags are equal when their entries are.
    friend bool operator==(const Tags&, const Tags&) = default;
};

/// True if @p tags holds the non-empty tag @p tag.
[[nodiscard]] inline bool hasTag(const Tags& tags, std::string_view tag) noexcept
{
    if (tag.empty())
    {
        return false;
    }
    for (const std::string& value : tags.values)
    {
        if (value == tag)
        {
            return true;
        }
    }
    return false;
}

} // namespace illusion
