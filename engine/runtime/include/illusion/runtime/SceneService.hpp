#pragma once

/// @file
/// The scene part of the scripting API: loading scene files into the World a module runs on, finding its
/// Entities by name and tag, the game clock (pause and time scale, ADR 0068) and ending the game.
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
/// }
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/ecs/Entity.hpp>

#include <optional>
#include <span>
#include <string_view>

/// @defgroup scripting_api Scripting API
/// What game modules call on their host (ADR 0041): the ModuleContext of every module callback, and the
/// host service interfaces PhysicsService, AudioService, InputService, ParticleService, SceneService,
/// StoreService, UiService and SaveService. Each service is an abstract class without data members that the
/// host implements over an engine library; modules find them with `context.service<T>()`. The showcase module
/// calls every function of the group (tools/check_api_coverage.py).

namespace illusion
{

/// Largest time scale of SceneService::setTimeScale().
inline constexpr f32 kMaxTimeScale = 4.0f;

/// Scene files of one Simulation World, its Entities by name and tag, the game clock and the end of the game,
/// implemented by the host (SceneLoaderService over a World and a VirtualFileSystem) and found by modules
/// with `context.service<SceneService>()`. The scene is read and its entities are created by host code.
/// Adding a function changes the module API version.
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
    /// Why the last instantiate() failed (empty after a success); valid until the next call.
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

protected:
    SceneService() = default;
    virtual ~SceneService() = default;
};

} // namespace illusion
