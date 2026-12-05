#pragma once

/// @file
/// The scene part of the scripting API: loading scene files into the World a module runs on, changing scenes
/// with a loading screen, finding Entities by name and tag, the game clock (pause and time scale, ADR 0068),
/// reading the game's data files and ending the game.
///
/// @code
/// if (illusion::SceneService* scenes = context.service<illusion::SceneService>())
/// {
///     std::array<illusion::Entity, 64> created;
///     if (const std::optional<illusion::u32> count = scenes->instantiate("game:/level1.scene", created))
///     {
///         // the first min(*count, 64) entities are in created
///     }
///     const illusion::Entity player = scenes->find("Player");
///     std::array<illusion::Entity, 16> enemies;
///     const illusion::u32 total = scenes->findTagged("enemy", enemies); // the first min(total, 16) are set
///     scenes->setPaused(true); // the pause menu: physics, animation, AI... stand still
///     if (!scenes->isReady())
///     {
///         showLoadingBar(scenes->loadingProgress()); // colliders and navmeshes still load
///     }
///     scenes->loadScene("assets:/scenes/level2.scene", {}); // the Persistent player comes along
///     std::array<std::byte, 4096> tuning;
///     if (const std::optional<illusion::u64> size = scenes->readFile("assets:/data/weapons.json", tuning))
///     {
///         // the first *size bytes of tuning hold the whole file
///     }
/// }
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/ecs/Entity.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

/// @defgroup scripting_api Scripting API
/// What game modules call on their host (ADR 0041): the ModuleContext of every module callback, and the
/// host service interfaces PhysicsService, AudioService, InputService, ParticleService, SceneService,
/// StoreService, UiService, SaveService, AnimationService, NavService, AiService, CameraService,
/// DecalService, ProbeService and SettingsService. Each service is an abstract class without data members
/// that the host implements over an engine library; modules find them with `context.service<T>()`. The
/// showcase module calls every function of the group (tools/check_api_coverage.py).

namespace illusion
{

/// Largest time scale of SceneService::setTimeScale().
inline constexpr f32 kMaxTimeScale = 4.0f;

/// Options of SceneService::loadScene().
/// @ingroup scripting_api
struct LoadSceneOptions
{
    /// Entities with the Persistent tag and their descendants move into the new scene; false replaces them
    /// too.
    bool keepPersistent = true;
    /// The running scene stands still from the request on, as while loading, so that a loading screen shows
    /// over it; false lets it play on until the new scene replaces it.
    bool holdCurrent = false;
};

/// What a SceneEvent reports.
/// @ingroup scripting_api
enum class SceneEventType : u8
{
    Progress, ///< A scene loads; SceneEvent::progress says how far (once per update while it loads).
    Swapped,  ///< The new scene replaced the old one: Entities that were not Persistent are gone.
    Ready,    ///< Everything the scene needs is loaded: physics, AI and navigation run.
    Failed,   ///< The scene could not be loaded (SceneEvent::error says why); the running scene stays.
};

/// Stable name of @p type, e.g. "Swapped".
/// @ingroup scripting_api
[[nodiscard]] constexpr std::string_view sceneEventTypeName(SceneEventType type) noexcept
{
    switch (type)
    {
    case SceneEventType::Progress:
        return "Progress";
    case SceneEventType::Swapped:
        return "Swapped";
    case SceneEventType::Ready:
        return "Ready";
    case SceneEventType::Failed:
        return "Failed";
    }
    return "Unknown";
}

/// A step of a scene load, from SceneService::pollEvents().
/// @ingroup scripting_api
struct SceneEvent
{
    SceneEventType type = SceneEventType::Progress; ///< What happened.
    std::string_view scene{};                       ///< Virtual path of the scene.
    f32 progress = 0.0f;                            ///< SceneService::loadingProgress() at the event.
    std::string_view error{};                       ///< Failed: why, in English, for logs.
};

/// Scene files of one Simulation World, scene changes and loading, its Entities by name and tag, the game
/// clock, the game's data files and the end of the game, implemented by the host (SceneLoaderService over a
/// World and a VirtualFileSystem, driven by GameSession) and found by modules with
/// `context.service<SceneService>()`. The scene is read and its entities are created by host code. Adding a
/// function changes the module API version.
/// @ingroup scripting_api
class SceneService : NonCopyable
{
public:
    /// True if a file exists at @p virtualPath.
    [[nodiscard]] virtual bool exists(std::string_view virtualPath) const = 0;
    /// Loads the scene file at @p virtualPath into the World with new EntityGuids, so the same file can be
    /// instantiated many times. A `.prefab` file becomes a prefab instance with a new id, its root first;
    /// prefab instances in a scene file expand with their prefabs read from the same files. Writes the
    /// created entities in file order into @p created (as many as fit) and returns how many were created;
    /// nullopt if the file cannot be read or is not a valid scene or prefab, with the reason in lastError().
    virtual std::optional<u32> instantiate(std::string_view virtualPath, std::span<Entity> created) = 0;
    /// Why the last instantiate(), loadScene(), fileSize() or readFile() failed (empty after a success);
    /// valid until the next call.
    [[nodiscard]] virtual std::string_view lastError() const = 0;
    /// Asks the host to end the game after this update: the player closes, the editor's Play mode stops.
    virtual void requestExit() = 0;

    /// Pauses or resumes the game from the next update on: physics, animation, AI, navigation, particles,
    /// cameras, decals and the pausable audio buses stand still; UI, input and modules keep running on real
    /// time (ModuleContext::gameDeltaSeconds() is 0).
    virtual void setPaused(bool paused) = 0;
    /// True while the game is paused.
    [[nodiscard]] virtual bool isPaused() const = 0;
    /// Sets how fast game time runs against real time from the next update on, from 0 (stands still, like a
    /// pause) to kMaxTimeScale; clamped to that range, and ignored when not finite. 1 at the start.
    virtual void setTimeScale(f32 scale) = 0;
    /// How fast game time runs against real time.
    [[nodiscard]] virtual f32 timeScale() const = 0;

    /// The Entity whose Name is @p name (the lowest Entity index when several are), or a null Entity.
    /// Inactive Entities are found too.
    [[nodiscard]] virtual Entity find(std::string_view name) const = 0;
    /// Writes the Entities whose Name is @p name into @p found in Entity index order (as many as fit) and
    /// returns how many there are.
    virtual u32 findAll(std::string_view name, std::span<Entity> found) const = 0;
    /// Writes the Entities whose Tags hold @p tag into @p found in Entity index order (as many as fit) and
    /// returns how many there are; 0 for an empty tag.
    virtual u32 findTagged(std::string_view tag, std::span<Entity> found) const = 0;

    /// True once everything the running scene needs is loaded (or failed): the colliders, navmeshes,
    /// behaviour trees and animation graphs its Entities name. False from loadScene() until the new scene is
    /// ready. While it is false and the project setting `holdUntilReady` is on, physics, AI and navigation do
    /// not run, so bodies and characters stay where the scene put them.
    [[nodiscard]] virtual bool isReady() const = 0;
    /// How far the loading is, from 0 to 1, for a loading screen; 1 when isReady().
    [[nodiscard]] virtual f32 loadingProgress() const = 0;
    /// Replaces the running scene with the scene file at @p virtualPath: the file streams while the old scene
    /// runs on (or stands still, LoadSceneOptions::holdCurrent), the swap happens at the start of a later
    /// update, keeping the Persistent Entities and their descendants, and the new scene is then loading until
    /// isReady(). The new scene's Entities keep the EntityGuids of the file; loading fails, keeping the old
    /// scene, when one of them has the id of a kept Entity. Returns false, with the reason in lastError(),
    /// when there is no `.scene` file at the path; a request replaces one that has not swapped in yet.
    virtual bool loadScene(std::string_view virtualPath, const LoadSceneOptions& options) = 0;
    /// Virtual path of the running scene (the one the host started with, or the last loadScene()); empty when
    /// it has none on disk. Valid until the next update.
    [[nodiscard]] virtual std::string_view currentScene() const = 0;
    /// Writes the scene events made since the last update's modules ran, in order, into @p out (as many as
    /// fit) and returns how many there are. Their strings stay valid until the next update.
    virtual u32 pollEvents(std::span<SceneEvent> out) = 0;

    /// Size in bytes of the file at @p virtualPath on a read-only game mount (`assets:` or `settings:`,
    /// packed archives in the player); nullopt, with the reason in lastError(), when it does not exist, is a
    /// directory or the mount is not one of those (`user:`, `cache:` and editor mounts are refused).
    [[nodiscard]] virtual std::optional<u64> fileSize(std::string_view virtualPath) const = 0;
    /// Reads the whole file at @p virtualPath, on the mounts of fileSize(), into the module's own buffer
    /// @p out and returns its size; nullopt, with the reason in lastError(), when fileSize() would fail, the
    /// file cannot be read or @p out is smaller than the file (nothing is read then).
    [[nodiscard]] virtual std::optional<u64> readFile(std::string_view virtualPath,
                                                      std::span<std::byte> out) const = 0;

protected:
    SceneService() = default;
    virtual ~SceneService() = default;
};

} // namespace illusion
