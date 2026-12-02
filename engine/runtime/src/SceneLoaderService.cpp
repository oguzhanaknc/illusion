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
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <utility>
#include <vector>

namespace illusion
{

namespace
{

constexpr std::string_view kSceneExtension = ".scene";
// The mounts modules may read with fileSize() and readFile(): the game's own read-only data.
constexpr std::array<std::string_view, 2> kDataMounts{"assets", "settings"};

[[nodiscard]] bool onDataMount(std::string_view virtualPath) noexcept
{
    const usize colon = virtualPath.find(':');
    if (colon == std::string_view::npos)
    {
        return false;
    }
    const std::string_view mount = virtualPath.substr(0, colon);
    return std::find(kDataMounts.begin(), kDataMounts.end(), mount) != kDataMounts.end();
}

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
    std::vector<Entity> entities;
    if (!instantiateAll(virtualPath, entities))
    {
        return std::nullopt;
    }
    std::copy_n(entities.begin(), std::min(created.size(), entities.size()), created.begin());
    return static_cast<u32>(entities.size());
}

bool SceneLoaderService::instantiateAll(std::string_view virtualPath, std::vector<Entity>& created)
{
    m_error.clear();
    created.clear();
    if (const FileError error = m_files.readText(virtualPath, m_text); error != FileError::None)
    {
        m_error = std::format("cannot read '{}': {}", virtualPath, fileErrorName(error));
        return false;
    }
    const PrefabSource prefabs = [this](std::string_view path) -> std::optional<std::string> {
        std::string text;
        return m_files.readText(path, text) == FileError::None ? std::optional<std::string>(std::move(text))
                                                               : std::nullopt;
    };
    GuidGenerator& guids = m_guids != nullptr ? *m_guids : GuidGenerator::shared();
    if (virtualPath.ends_with(kPrefabExtension))
    {
        PrefabInstantiateResult placed = instantiatePrefab(
            m_world, PrefabData{std::string(virtualPath), m_text}, Entity{}, guids.next(), prefabs);
        if (!placed.ok())
        {
            m_error = std::format("cannot load '{}': {}", virtualPath, placed.error);
            return false;
        }
        created = std::move(placed.entities);
        return true;
    }
    SceneLoadOptions options;
    options.ids = IdPolicy::Regenerate;
    options.guids = &guids;
    options.prefabs = prefabs;
    SceneLoadResult result = illusion::loadScene(m_world, m_text, options);
    if (!result.ok())
    {
        m_error = std::format("cannot load '{}': {}", virtualPath, result.error);
        return false;
    }
    created = std::move(result.entities);
    return true;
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

bool SceneLoaderService::isReady() const
{
    return m_ready;
}

f32 SceneLoaderService::loadingProgress() const
{
    return m_progress;
}

bool SceneLoaderService::loadScene(std::string_view virtualPath, const LoadSceneOptions& options)
{
    m_error.clear();
    if (!virtualPath.ends_with(kSceneExtension))
    {
        m_error = std::format("cannot load '{}': not a {} file", virtualPath, kSceneExtension);
        return false;
    }
    if (!m_files.exists(virtualPath))
    {
        m_error = std::format("cannot load '{}': there is no such file", virtualPath);
        return false;
    }
    m_request = SceneRequest{std::string(virtualPath), options};
    return true;
}

std::string_view SceneLoaderService::currentScene() const
{
    return m_currentScene;
}

u32 SceneLoaderService::pollEvents(std::span<SceneEvent> out)
{
    std::copy_n(m_events.begin(), std::min(out.size(), m_events.size()), out.begin());
    return static_cast<u32>(m_events.size());
}

std::optional<u64> SceneLoaderService::fileSize(std::string_view virtualPath) const
{
    m_error.clear();
    if (!onDataMount(virtualPath))
    {
        m_error =
            std::format("cannot read '{}': modules read only the assets: and settings: mounts", virtualPath);
        return std::nullopt;
    }
    FileStat stat;
    if (const FileError error = m_files.stat(virtualPath, stat); error != FileError::None)
    {
        m_error = std::format("cannot read '{}': {}", virtualPath, fileErrorName(error));
        return std::nullopt;
    }
    if (stat.isDirectory)
    {
        m_error = std::format("cannot read '{}': it is a directory", virtualPath);
        return std::nullopt;
    }
    return stat.size;
}

std::optional<u64> SceneLoaderService::readFile(std::string_view virtualPath, std::span<std::byte> out) const
{
    const std::optional<u64> size = fileSize(virtualPath);
    if (!size)
    {
        return std::nullopt;
    }
    if (*size > out.size())
    {
        m_error = std::format("cannot read '{}': the file has {} bytes, the buffer {}", virtualPath, *size,
                              out.size());
        return std::nullopt;
    }
    std::vector<std::byte> bytes;
    if (const FileError error = m_files.readFile(virtualPath, bytes); error != FileError::None)
    {
        m_error = std::format("cannot read '{}': {}", virtualPath, fileErrorName(error));
        return std::nullopt;
    }
    // The file may have grown since it was measured.
    if (bytes.size() > out.size())
    {
        m_error = std::format("cannot read '{}': the file has {} bytes, the buffer {}", virtualPath,
                              bytes.size(), out.size());
        return std::nullopt;
    }
    if (!bytes.empty())
    {
        std::memcpy(out.data(), bytes.data(), bytes.size());
    }
    return static_cast<u64>(bytes.size());
}

std::optional<SceneRequest> SceneLoaderService::takeSceneRequest()
{
    return std::exchange(m_request, std::nullopt);
}

void SceneLoaderService::setCurrentScene(std::string_view virtualPath)
{
    m_currentScene.assign(virtualPath);
}

void SceneLoaderService::setLoading(bool ready, f32 progress) noexcept
{
    m_ready = ready;
    m_progress = std::isfinite(progress) ? std::clamp(progress, 0.0f, 1.0f) : 0.0f;
}

void SceneLoaderService::addEvent(SceneEventType type, std::string_view scene, f32 progress,
                                  std::string_view error)
{
    if (m_addedCount == m_added.size())
    {
        m_added.emplace_back();
    }
    OwnedEvent& event = m_added[m_addedCount++];
    event.type = type;
    event.progress = progress;
    event.scene.assign(scene);
    event.error.assign(error);
}

void SceneLoaderService::publishEvents()
{
    std::swap(m_added, m_published);
    m_events.clear();
    for (usize i = 0; i < m_addedCount; ++i)
    {
        const OwnedEvent& event = m_published[i];
        m_events.push_back(SceneEvent{event.type, event.scene, event.progress, event.error});
    }
    m_addedCount = 0;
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
