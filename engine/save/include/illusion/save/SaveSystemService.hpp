#pragma once

/// @file
/// The host's implementation of SaveService over a SaveSystem (docs/adr/0058-saved-games.md).
///
/// @code
/// illusion::SaveSystemService saveService(&saves);
/// services.provide<illusion::SaveService>(saveService);
/// // each update, after the modules ran:
/// saveService.update(world, &guids, fixedStep);
/// @endcode

#include <illusion/save/SaveService.hpp>

#include <memory>
#include <string_view>

namespace illusion
{

class GuidGenerator;
class SaveSystem;
class StoreService;
class World;

/// The scenes of a host as SaveSystemService sees them (GameSession implements it over its SceneService,
/// ADR 0068): the scene each slot names, and the change of scene before a slot of another scene is applied.
class SaveScenes : NonCopyable
{
public:
    /// Virtual path of the running scene, written into each slot; empty when it has none on disk.
    [[nodiscard]] virtual std::string_view currentScene() const = 0;
    /// Starts replacing the running scene with the scene at @p virtualPath; false when it cannot.
    virtual bool changeScene(std::string_view virtualPath) = 0;
    /// True while a scene change asked for has neither swapped in nor failed.
    [[nodiscard]] virtual bool changingScene() const = 0;

protected:
    /// Only implementations construct one.
    SaveScenes() = default;
    /// Not deleted through this interface.
    virtual ~SaveScenes() = default;
};

/// SaveService over a SaveSystem; the SaveSystem must outlive it. GameSession owns one and calls update()
/// after its Modules step. Created by the host; a shared module that constructs one fails to link, since
/// only the host has the library's code (ADR 0041).
class SaveSystemService final : public SaveService
{
public:
    /// Serves @p system; null makes a service that is not available(). With @p cloud (a store whose cloud
    /// files are not local files) slot files are mirrored there: the first update() takes every
    /// `<slot>.save` cloud file that is newer than the local slot (SaveSystem::importFile()), each written
    /// slot is copied with writeCloudFile() and each removed one removed with removeCloudFile(), on the
    /// calling thread, also those that cancel() waits for. Cloud failures (no quota, a corrupt cloud file)
    /// are logged and never become events.
    ///
    /// With @p scenes (which must outlive it), each slot names the running scene, and a load of a slot whose
    /// scene is another one changes the scene first (SaveScenes::changeScene()): the slot is applied in the
    /// first update after the new scene swapped in, before it is ready, and becomes Failed (InvalidScene)
    /// when the scene cannot be loaded.
    explicit SaveSystemService(SaveSystem* system, StoreService* cloud = nullptr,
                               SaveScenes* scenes = nullptr);
    ~SaveSystemService() override;

    /// @name SaveService
    /// @{
    [[nodiscard]] bool available() const override;
    Expected<void, SaveError> save(std::string_view slot, const SaveMetadata& metadata) override;
    Expected<void, SaveError> load(std::string_view slot) override;
    Expected<void, SaveError> remove(std::string_view slot) override;
    [[nodiscard]] bool busy() const override;
    u32 slots(std::span<SaveSlotInfo> out) override;
    [[nodiscard]] std::optional<SaveSlotInfo> slot(std::string_view slot) const override;
    u32 pollEvents(std::span<SaveEvent> out) override;
    /// @}

    /// Runs on the World's thread once per update. With @p wait (fixed steps), first waits for the save
    /// thread, so that every result arrives in the update after its request. Then applies the loads that
    /// waited for their scene and those that finished (applySave()), or asks for their scene and makes the
    /// finished requests the events of pollEvents(); captures (captureSave(), ids from @p guids or
    /// GuidGenerator::shared()) and sends the requests made since the last call, in call order; and refreshes
    /// the slot list.
    void update(World& world, GuidGenerator* guids, bool wait);

    /// Drops the requests not sent yet and ignores the results of those already sent: their writes and
    /// removals still happen, their events and loads do not. With a cloud it first waits for the save thread
    /// and mirrors the finished writes and removals; without one it does not block. Called by
    /// GameSession::stop().
    void cancel();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
