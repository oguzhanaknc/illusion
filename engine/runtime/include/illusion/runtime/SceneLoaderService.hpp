#pragma once

/// @file
/// The host's implementation of SceneService over a World and a VirtualFileSystem.
///
/// @code
/// illusion::SceneLoaderService scenes(world, files);
/// services.provide<illusion::SceneService>(scenes);
/// @endcode

#include <illusion/runtime/SceneService.hpp>

#include <optional>
#include <string>
#include <vector>

namespace illusion
{

class GuidGenerator;
class VirtualFileSystem;
class World;

/// A scene change asked for with SceneService::loadScene(), taken by the host with
/// SceneLoaderService::takeSceneRequest().
struct SceneRequest
{
    std::string path;           ///< Virtual path of the scene file.
    LoadSceneOptions options{}; ///< The options of the call.
};

/// SceneService that reads scene files from a VirtualFileSystem and loads them into a World with
/// loadScene(); both must outlive it. Created by the host; a shared module that constructs one fails to
/// link, since only the host has the library's code (ADR 0041).
///
/// find(), findAll() and findTagged() look names and tags up in indexes that are rebuilt when
/// World::componentVersion() of Name or Tags changed since the last lookup: Entities created or destroyed,
/// the Component added or removed, or values written and announced with World::markChanged(). A lookup
/// without such a change does not allocate. The clock (setPaused(), setTimeScale()), the scene changes asked
/// for (loadScene()) and the loading state are only stored here: the GameSession reads the clock and the
/// requests, changes the scene and sets the loading state and the events through the host functions below.
/// fileSize() and readFile() read only the mounts `assets` and `settings` of the VirtualFileSystem; a read
/// allocates a buffer of the file's size for the file system.

class SceneLoaderService final : public SceneService
{
public:
    /// Loads scenes from @p files into @p world. The new EntityGuids of instantiated entities come from
    /// @p guids (which must outlive the service), or from GuidGenerator::shared() when it is null; a seeded
    /// generator makes them repeat from run to run.
    SceneLoaderService(World& world, const VirtualFileSystem& files, GuidGenerator* guids = nullptr) noexcept
        : m_world(world)
        , m_files(files)
        , m_guids(guids)
    {
    }
    ~SceneLoaderService() override;

    /// @name SceneService
    /// @{
    [[nodiscard]] bool exists(std::string_view virtualPath) const override;
    std::optional<u32> instantiate(std::string_view virtualPath, std::span<Entity> created) override;
    [[nodiscard]] std::string_view lastError() const override;
    void requestExit() override;
    void setPaused(bool paused) override;
    [[nodiscard]] bool isPaused() const override;
    void setTimeScale(f32 scale) override;
    [[nodiscard]] f32 timeScale() const override;
    [[nodiscard]] Entity find(std::string_view name) const override;
    u32 findAll(std::string_view name, std::span<Entity> found) const override;
    u32 findTagged(std::string_view tag, std::span<Entity> found) const override;
    [[nodiscard]] bool isReady() const override;
    [[nodiscard]] f32 loadingProgress() const override;
    bool loadScene(std::string_view virtualPath, const LoadSceneOptions& options) override;
    [[nodiscard]] std::string_view currentScene() const override;
    u32 pollEvents(std::span<SceneEvent> out) override;
    [[nodiscard]] std::optional<u64> fileSize(std::string_view virtualPath) const override;
    [[nodiscard]] std::optional<u64> readFile(std::string_view virtualPath,
                                              std::span<std::byte> out) const override;
    /// @}

    /// @name Host side of scene changes and loading
    /// @{

    /// instantiate() for the host: fills @p created (replacing its contents) with every Entity made,
    /// a prefab's root first. Returns false, with the reason in lastError(), when nothing was made.
    bool instantiateAll(std::string_view virtualPath, std::vector<Entity>& created);

    /// Takes the scene change of the last loadScene() call since the previous take, if there was one.
    [[nodiscard]] std::optional<SceneRequest> takeSceneRequest();
    /// Sets the path that currentScene() returns.
    void setCurrentScene(std::string_view virtualPath);
    /// Sets what isReady() and loadingProgress() return; @p progress is clamped to [0, 1].
    void setLoading(bool ready, f32 progress) noexcept;
    /// Adds an event that pollEvents() returns after the next publishEvents(). Allocates only while the
    /// events of one publication outgrow those of the earlier ones.
    void addEvent(SceneEventType type, std::string_view scene, f32 progress, std::string_view error = {});
    /// Makes the events added since the last call the ones that pollEvents() returns.
    void publishEvents();
    /// @}

    /// True once requestExit() was called.
    [[nodiscard]] bool exitRequested() const noexcept { return m_exitRequested; }

private:
    // One name or tag of an Entity; an index is sorted by hash, then by Entity index.
    struct IndexEntry
    {
        u64 hash = 0;
        Entity entity{};
    };

    // An event with the strings it views; the elements are reused, so their strings keep their capacity.
    struct OwnedEvent
    {
        SceneEventType type = SceneEventType::Progress;
        f32 progress = 0.0f;
        std::string scene;
        std::string error;
    };

    // The index entries with the hash of @p name (or @p tag), after rebuilding the index if it is stale. A
    // hash may also match other names: check each Entity with named() or tagged().
    [[nodiscard]] std::span<const IndexEntry> nameRange(std::string_view name) const;
    [[nodiscard]] std::span<const IndexEntry> tagRange(std::string_view tag) const;
    [[nodiscard]] bool named(Entity entity, std::string_view name) const;
    [[nodiscard]] bool tagged(Entity entity, std::string_view tag) const;

    World& m_world;
    const VirtualFileSystem& m_files;
    GuidGenerator* m_guids;      // null: GuidGenerator::shared()
    std::string m_text;          // the last scene file read, kept for its capacity
    mutable std::string m_error; // why the last instantiate(), loadScene(), fileSize() or readFile() failed
    mutable std::vector<IndexEntry> m_names;
    mutable std::vector<IndexEntry> m_tags;
    mutable u64 m_namesVersion = ~u64{0};  // World::componentVersion<Name>() m_names was built at
    mutable u64 m_tagsVersion = ~u64{0};   // World::componentVersion<Tags>() m_tags was built at
    std::optional<SceneRequest> m_request; // the last loadScene() not taken yet
    std::string m_currentScene;
    std::vector<OwnedEvent> m_added;     // the first m_addedCount are the events since publishEvents()
    std::vector<OwnedEvent> m_published; // viewed by m_events
    std::vector<SceneEvent> m_events;    // what pollEvents() returns
    usize m_addedCount = 0;
    f32 m_timeScale = 1.0f;
    f32 m_progress = 1.0f;
    bool m_ready = true;
    bool m_paused = false;
    bool m_exitRequested = false;
};

} // namespace illusion
