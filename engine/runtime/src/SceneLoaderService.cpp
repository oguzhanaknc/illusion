#include <illusion/core/Hash.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Prefab.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <vector>

namespace illusion
{

namespace
{

template <class Entry>
void sortIndex(std::vector<Entry>& index)
{
    std::sort(index.begin(), index.end(), [](const Entry& a, const Entry& b) {
        return a.hash != b.hash ? a.hash < b.hash : a.entity.index < b.entity.index;
    });
}

template <class Entry>
std::span<const Entry> equalRange(const std::vector<Entry>& index, u64 hash)
{
    const auto first = std::lower_bound(index.begin(), index.end(), hash,
                                        [](const Entry& entry, u64 value) { return entry.hash < value; });
    const auto last = std::upper_bound(first, index.end(), hash,
                                       [](u64 value, const Entry& entry) { return value < entry.hash; });
    return {first, last};
}

// Writes the Entities of @p range that @p matches accepts into @p found (as many as fit); returns how many.
template <class Entry, class Matches>
u32 collect(std::span<const Entry> range, std::span<Entity> found, Matches&& matches)
{
    u32 count = 0;
    for (const Entry& entry : range)
    {
        if (matches(entry.entity))
        {
            if (count < found.size())
            {
                found[count] = entry.entity;
            }
            ++count;
        }
    }
    return count;
}

} // namespace

// Out of line so that the vtable is emitted in the library, which only the host links.
SceneLoaderService::~SceneLoaderService() = default;

bool SceneLoaderService::exists(std::string_view virtualPath) const
{
    return m_files.exists(virtualPath);
}

std::optional<u32> SceneLoaderService::instantiate(std::string_view virtualPath, std::span<Entity> created)
{
    m_error.clear();
    if (const FileError error = m_files.readText(virtualPath, m_text); error != FileError::None)
    {
        m_error = std::format("cannot read '{}': {}", virtualPath, fileErrorName(error));
        return std::nullopt;
    }
    const PrefabSource prefabs = [this](std::string_view path) -> std::optional<std::string> {
        std::string text;
        return m_files.readText(path, text) == FileError::None ? std::optional<std::string>(std::move(text))
                                                               : std::nullopt;
    };
    GuidGenerator& guids = m_guids != nullptr ? *m_guids : GuidGenerator::shared();
    std::vector<Entity> entities;
    if (virtualPath.ends_with(kPrefabExtension))
    {
        PrefabInstantiateResult placed = instantiatePrefab(
            m_world, PrefabData{std::string(virtualPath), m_text}, Entity{}, guids.next(), prefabs);
        if (!placed.ok())
        {
            m_error = std::format("cannot load '{}': {}", virtualPath, placed.error);
            return std::nullopt;
        }
        entities = std::move(placed.entities);
    }
    else
    {
        SceneLoadOptions options;
        options.ids = IdPolicy::Regenerate;
        options.guids = &guids;
        options.prefabs = prefabs;
        SceneLoadResult result = loadScene(m_world, m_text, options);
        if (!result.ok())
        {
            m_error = std::format("cannot load '{}': {}", virtualPath, result.error);
            return std::nullopt;
        }
        entities = std::move(result.entities);
    }
    std::copy_n(entities.begin(), std::min(created.size(), entities.size()), created.begin());
    return static_cast<u32>(entities.size());
}

std::string_view SceneLoaderService::lastError() const
{
    return m_error;
}

void SceneLoaderService::requestExit()
{
    m_exitRequested = true;
}

void SceneLoaderService::setPaused(bool paused)
{
    m_paused = paused;
}

bool SceneLoaderService::isPaused() const
{
    return m_paused;
}

void SceneLoaderService::setTimeScale(f32 scale)
{
    if (std::isfinite(scale))
    {
        m_timeScale = std::clamp(scale, 0.0f, kMaxTimeScale);
    }
}

f32 SceneLoaderService::timeScale() const
{
    return m_timeScale;
}

Entity SceneLoaderService::find(std::string_view name) const
{
    for (const IndexEntry& entry : nameRange(name))
    {
        if (named(entry.entity, name))
        {
            return entry.entity;
        }
    }
    return Entity{};
}

u32 SceneLoaderService::findAll(std::string_view name, std::span<Entity> found) const
{
    return collect(nameRange(name), found, [&](Entity entity) { return named(entity, name); });
}

u32 SceneLoaderService::findTagged(std::string_view tag, std::span<Entity> found) const
{
    if (tag.empty())
    {
        return 0;
    }
    return collect(tagRange(tag), found, [&](Entity entity) { return tagged(entity, tag); });
}

std::span<const SceneLoaderService::IndexEntry> SceneLoaderService::nameRange(std::string_view name) const
{
    if (const u64 version = m_world.componentVersion<Name>(); version != m_namesVersion)
    {
        ILL_PROFILE_SCOPE_N("Name index");
        m_names.clear();
        m_world.query<const Name>().each([this](Entity entity, const Name& entityName) {
            m_names.push_back({fnv1a64(entityName.value), entity});
        });
        sortIndex(m_names);
        m_namesVersion = version;
    }
    return equalRange(m_names, fnv1a64(name));
}

std::span<const SceneLoaderService::IndexEntry> SceneLoaderService::tagRange(std::string_view tag) const
{
    if (const u64 version = m_world.componentVersion<Tags>(); version != m_tagsVersion)
    {
        ILL_PROFILE_SCOPE_N("Tag index");
        m_tags.clear();
        m_world.query<const Tags>().each([this](Entity entity, const Tags& tags) {
            for (usize i = 0; i < tags.values.size(); ++i)
            {
                const std::string& value = tags.values[i];
                const bool repeated =
                    std::find(tags.values.begin(), tags.values.begin() + static_cast<std::ptrdiff_t>(i),
                              value) != tags.values.begin() + static_cast<std::ptrdiff_t>(i);
                if (!value.empty() && !repeated)
                {
                    m_tags.push_back({fnv1a64(value), entity});
                }
            }
        });
        sortIndex(m_tags);
        m_tagsVersion = version;
    }
    return equalRange(m_tags, fnv1a64(tag));
}

bool SceneLoaderService::named(Entity entity, std::string_view name) const
{
    const Name* entityName = m_world.isAlive(entity) ? m_world.tryGet<Name>(entity) : nullptr;
    return entityName != nullptr && entityName->value == name;
}

bool SceneLoaderService::tagged(Entity entity, std::string_view tag) const
{
    const Tags* tags = m_world.isAlive(entity) ? m_world.tryGet<Tags>(entity) : nullptr;
    return tags != nullptr && illusion::hasTag(*tags, tag);
}

} // namespace illusion
