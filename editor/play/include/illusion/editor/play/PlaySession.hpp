#pragma once

/// @file
/// PlaySession: the editor's game runtime (ADR 0042). It implements the PlayHost of the `play.*`,
/// `input.inject`, `input.read` and `module.*` commands: it owns the editor's ModuleHost, runs one
/// GameSession at a time on an in-memory copy of the edit World, and applies the side effects of commands
/// that change the play World (edit hooks).
///
/// @code
/// illusion::editor::PlaySession play(editor, {.jobs = &jobs, .audioOutput = illusion::AudioOutput::Null});
/// while (running)
/// {
///     play.update(frameSeconds); // advances the play World while a session runs
///     editor.endFrame(frameSeconds);
/// }
/// @endcode

#include <illusion/audio/AudioWorld.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/editor/core/PlayHost.hpp>
#include <illusion/modules/ModuleHost.hpp>

#include <functional>
#include <memory>

namespace illusion
{
class AssetStreamer;
class GameSession;
class GamepadSystem;
class JobSystem;
class RenderAssetCache;
struct SaveThumbnail;
} // namespace illusion

namespace illusion::editor
{

class EditorContext;
class SettingsCatalog;

/// Creation parameters of a PlaySession. Everything it points at must outlive the session.
struct PlaySessionDesc
{
    JobSystem* jobs = nullptr; ///< Runs the game's jobs and the modules. Required.
    /// Background loading of audio clips and collision meshes (null: clips load on the calling thread and
    /// mesh colliders get no shape). The session publishes its loads before every update; steps and
    /// fixed-step sessions wait for them.
    AssetStreamer* streamer = nullptr;
    RenderAssetCache* renderAssets = nullptr;      ///< GPU assets of the play World (null: headless).
    GamepadSystem* gamepads = nullptr;             ///< Gamepads the game reads (null: none).
    AudioOutput audioOutput = AudioOutput::Device; ///< Where the sound of play sessions goes.
    ModuleHostDesc modules{};                      ///< Parameters of the editor's ModuleHost.
};

/// Registers the project settings of the runtime (`illusion.PhysicsSettings` in `settings:/physics.json`,
/// and the audio, input, render, window and save settings) in @p catalog, reflecting them first. Types it has
/// already are kept.
void registerRuntimeSettings(SettingsCatalog& catalog);

/// The editor's game runtime. Registers itself with EditorContext::setPlay() and attaches the edit World to
/// its ModuleHost as WorldRole::Edit; the destructor stops a running session and undoes both. Use it on the
/// editor thread.
class PlaySession final : public PlayHost, NonCopyable
{
public:
    /// Creates the runtime of @p editor, which must outlive it, and registers the runtime settings
    /// (registerRuntimeSettings()).
    PlaySession(EditorContext& editor, const PlaySessionDesc& desc);

    /// Stops a running session, detaches the edit World and unregisters from the editor.
    ~PlaySession() override;

    /// Advances a playing session by @p deltaSeconds times the time scale (one fixed step with fixedStep).
    /// Call it once per editor frame, before EditorContext::endFrame(). Does nothing when stopped or paused.
    /// When a module asked to end the game (SceneService::requestExit()), stops the session afterwards as
    /// `play.stop` does; step() does too, after the update that asked.
    void update(f64 deltaSeconds);

    /// The editor's modules.
    [[nodiscard]] ModuleHost& moduleHost() noexcept;

    /// Sets what gives the slots saved by later sessions their image (SaveSystemDesc::thumbnail): the
    /// windowed editor reads the Game view back; empty (the default) saves slots without an image.
    void setSaveThumbnail(std::function<bool(SaveThumbnail&)> thumbnail);

    // PlayHost
    [[nodiscard]] Expected<void, CommandError> start(const PlayStartOptions& options) override;
    void stop() override;
    void setPaused(bool paused) override;
    u32 step(u32 steps) override;
    void setTimeScale(f64 scale) override;
    [[nodiscard]] PlayStatus status() const override;
    [[nodiscard]] Expected<void, CommandError> inject(const PlayInputEvent& event) override;
    void actionStates(std::vector<PlayActionState>& out) const override;
    void playWorldEdited(std::span<const Operation> operations) override;
    [[nodiscard]] Expected<std::string, CommandError> loadModule(std::string_view path) override;
    [[nodiscard]] Expected<void, CommandError> reloadModule(std::string_view name) override;
    u32 reloadChangedModules() override;
    bool unloadModule(std::string_view name) override;
    void modules(std::vector<PlayModuleInfo>& out) const override;
    [[nodiscard]] PlayDiagnostics diagnostics() const override;
    void setMasterVolume(f32 volume) override;
    void setBus(u32 bus, f32 volume, bool paused) override;
    [[nodiscard]] GameSession* game() noexcept override;
    [[nodiscard]] UiWorld* gameUi() noexcept override;
    [[nodiscard]] UiFrame gameUiFrame() const override;
    u32 clickUi(Vec2 pixels, std::vector<UiEvent>& events) override;
    [[nodiscard]] const text::Localization* projectLocalization() override;
    [[nodiscard]] SaveService* saves() noexcept override;
    [[nodiscard]] AiWorld* ai() noexcept override;
    [[nodiscard]] AnimationWorld* animation() noexcept override;
    [[nodiscard]] PlayDecalPool decalPool() const override;
    u32 clearDecals() override;
    [[nodiscard]] PlayClock gameClock() const override;
    void setGameClock(std::optional<bool> paused, std::optional<f32> timeScale) override;
    [[nodiscard]] Expected<void, CommandError> loadScene(std::string_view path, bool keepPersistent,
                                                         bool holdCurrent) override;
    [[nodiscard]] PlayScene scene() const override;
    [[nodiscard]] SettingsService* settings() noexcept override;
    [[nodiscard]] u64 saveEventCount() const override;
    void saveEvents(u64 first, std::vector<PlaySaveEvent>& out) const override;

private:
    void stopIfExitRequested();

    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion::editor
