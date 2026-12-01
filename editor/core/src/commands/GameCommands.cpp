// The game.* commands (ADR 0068): the game clock of a play session (game.clock), a scene change of the
// running game with its loading (game.load_scene, asynchronous) and the runtime settings the game's
// SettingsService holds (game.settings). They act on the game itself, as its modules would, not on the edit
// World; none is undoable and none is saved (the runtime settings of Play mode are never written).

#include "CommandSupport.hpp"

#include <illusion/editor/core/PlayHost.hpp>
#include <illusion/editor/core/ReferenceIndex.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/runtime/SettingsService.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string>

namespace illusion::editor::detail
{

namespace
{

namespace strings = illusion::editor::strings;

Expected<PlayHost*, CommandError> requireGame(CommandContext& context)
{
    PlayHost* play = context.editor().play();
    if (play == nullptr)
    {
        return unexpected(CommandError::make(ErrorKind::Unsupported, "this editor has no game runtime"));
    }
    if (play->status().state == PlayState::Stopped || play->status().mode != PlayMode::Play)
    {
        return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                             "the game clock, scenes and settings need a session in mode "
                                             "\"play\": start one with play.start"));
    }
    return play;
}

GameClockResult clockOf(const PlayHost& play)
{
    const PlayClock clock = play.gameClock();
    return GameClockResult{
        .paused = clock.paused, .timeScale = clock.timeScale, .realSeconds = clock.realSeconds};
}

Expected<GameClockResult, CommandError> gameClock(CommandContext& context, const GameClockParams& params)
{
    Expected<PlayHost*, CommandError> game = requireGame(context);
    if (!game)
    {
        return unexpected(std::move(game).error());
    }
    if (params.timeScale && !(std::isfinite(*params.timeScale) && *params.timeScale >= 0.0f &&
                              *params.timeScale <= kMaxTimeScale))
    {
        return unexpected(CommandError::invalid("/timeScale", "must be a number from 0 to 4"));
    }
    if (!context.dryRun())
    {
        (*game)->setGameClock(params.paused, params.timeScale);
    }
    return clockOf(**game);
}

// Sends the request in its first update, then waits for the Ready event of the new scene or a Failed one.
class LoadSceneTask final : public CommandTask<GameLoadSceneResult>
{
public:
    explicit LoadSceneTask(GameLoadSceneParams params)
        : m_params(std::move(params))
    {
    }

    Expected<std::optional<GameLoadSceneResult>, CommandError> update(CommandContext& context,
                                                                      CommandProgress& progress) override
    {
        PlayHost* play = context.editor().play();
        if (play == nullptr || play->status().state == PlayState::Stopped)
        {
            return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                                 "the play session ended before the scene was ready"));
        }
        if (!m_sent)
        {
            const PlayScene before = play->scene();
            m_readyBefore = before.readyEvents;
            m_failedBefore = before.failedEvents;
            if (Expected<void, CommandError> sent =
                    play->loadScene(m_params.scene, m_params.keepPersistent.value_or(true),
                                    m_params.holdCurrent.value_or(false));
                !sent)
            {
                return unexpected(std::move(sent).error());
            }
            m_sent = true;
        }
        const PlayScene scene = play->scene();
        progress.done = static_cast<f64>(scene.progress);
        progress.total = 1.0;
        if (scene.failedEvents > m_failedBefore)
        {
            return unexpected(CommandError::make(ErrorKind::ValidationFailed,
                                                 "the scene could not be loaded: " + scene.error));
        }
        if (scene.readyEvents > m_readyBefore && scene.ready && scene.current == m_params.scene)
        {
            return std::optional<GameLoadSceneResult>(GameLoadSceneResult{scene.current});
        }
        return std::optional<GameLoadSceneResult>{};
    }

private:
    GameLoadSceneParams m_params;
    bool m_sent = false;
    u64 m_readyBefore = 0;
    u64 m_failedBefore = 0;
};

Expected<std::unique_ptr<CommandTask<GameLoadSceneResult>>, CommandError>
gameLoadScene(CommandContext& context, const GameLoadSceneParams& params)
{
    const std::string& path = params.scene;
    const bool plain = std::ranges::none_of(
        path, [](char c) { return c == '"' || c == '\\' || static_cast<unsigned char>(c) < 0x20; });
    if (path.find(":/") == std::string::npos || path.starts_with(":/") ||
        lowerExtension(path) != kSceneExtension || !plain)
    {
        return unexpected(CommandError::invalid(
            "/scene", "must be a .scene file in a mount, e.g. \"assets:/scenes/level2.scene\""));
    }
    if (Expected<PlayHost*, CommandError> game = requireGame(context); !game)
    {
        return unexpected(std::move(game).error());
    }
    if (!context.editor().files().exists(path))
    {
        return unexpected(CommandError::make(ErrorKind::NotFound, "'" + path + "' does not exist"));
    }
    if (context.editor().play()->status().state == PlayState::Paused)
    {
        context.warn(
            "the session is paused: the scene changes when it advances (play.pause with paused false, "
            "or play.step)");
    }
    return std::unique_ptr<CommandTask<GameLoadSceneResult>>(std::make_unique<LoadSceneTask>(params));
}

constexpr std::array<AudioBus, kAudioBusCount> kBuses{AudioBus::Sfx, AudioBus::Music, AudioBus::Ambience,
                                                      AudioBus::Dialogue, AudioBus::Ui};

GameWindowMode modeOf(WindowMode mode) noexcept
{
    return static_cast<GameWindowMode>(mode);
}

WindowMode modeOf(GameWindowMode mode) noexcept
{
    return static_cast<WindowMode>(mode);
}

static_assert(static_cast<u8>(WindowMode::Windowed) == static_cast<u8>(GameWindowMode::Windowed) &&
              static_cast<u8>(WindowMode::Borderless) == static_cast<u8>(GameWindowMode::Borderless) &&
              static_cast<u8>(WindowMode::Fullscreen) == static_cast<u8>(GameWindowMode::Fullscreen));

GameSettingsResult settingsOf(const SettingsService& settings)
{
    const DisplayResolution size = settings.resolution();
    return GameSettingsResult{.windowMode = modeOf(settings.windowMode()),
                              .width = size.width,
                              .height = size.height,
                              .vsync = settings.vsync(),
                              .frameLimit = settings.frameLimit(),
                              .renderScale = settings.renderScale(),
                              .quality = settings.quality(),
                              .depthOfField = settings.depthOfField(),
                              .motionBlur = settings.motionBlur(),
                              .masterVolume = settings.masterVolume(),
                              .sfxVolume = settings.busVolume(AudioBus::Sfx),
                              .musicVolume = settings.busVolume(AudioBus::Music),
                              .ambienceVolume = settings.busVolume(AudioBus::Ambience),
                              .dialogueVolume = settings.busVolume(AudioBus::Dialogue),
                              .uiVolume = settings.busVolume(AudioBus::Ui)};
}

bool sameSettings(GameSettingsResult a, GameSettingsResult b) noexcept
{
    a.changed = b.changed = false;
    return a.windowMode == b.windowMode && a.width == b.width && a.height == b.height && a.vsync == b.vsync &&
           a.frameLimit == b.frameLimit && a.renderScale == b.renderScale && a.quality == b.quality &&
           a.depthOfField == b.depthOfField && a.motionBlur == b.motionBlur &&
           a.masterVolume == b.masterVolume && a.sfxVolume == b.sfxVolume && a.musicVolume == b.musicVolume &&
           a.ambienceVolume == b.ambienceVolume && a.dialogueVolume == b.dialogueVolume &&
           a.uiVolume == b.uiVolume;
}

bool volumeOk(f32 volume) noexcept
{
    return std::isfinite(volume) && volume >= 0.0f && volume <= kMaxVolumeSetting;
}

// The first given value the service would refuse, with its pointer.
std::optional<CommandError> checkSettings(const GameSettingsParams& params)
{
    const auto invalid = [](std::string_view pointer, std::string_view message) {
        return std::optional<CommandError>(CommandError::invalid(std::string(pointer), std::string(message)));
    };
    for (const auto& [value, pointer] :
         {std::pair{params.width, "/width"}, std::pair{params.height, "/height"}})
    {
        if (value && (*value < 1 || *value > kMaxResolutionSetting))
        {
            return invalid(pointer, "must be from 1 to 16384 pixels");
        }
    }
    if (params.frameLimit && *params.frameLimit != 0 &&
        (*params.frameLimit < kMinFrameLimit || *params.frameLimit > kMaxFrameLimit))
    {
        return invalid("/frameLimit", "must be 0 (no limit) or from 10 to 1000");
    }
    if (params.renderScale &&
        !(std::isfinite(*params.renderScale) && *params.renderScale >= kMinRenderScale &&
          *params.renderScale <= kMaxRenderScale))
    {
        return invalid("/renderScale", "must be a number from 0.25 to 2");
    }
    for (const auto& [value, pointer] :
         {std::pair{params.masterVolume, "/masterVolume"}, std::pair{params.sfxVolume, "/sfxVolume"},
          std::pair{params.musicVolume, "/musicVolume"}, std::pair{params.ambienceVolume, "/ambienceVolume"},
          std::pair{params.dialogueVolume, "/dialogueVolume"}, std::pair{params.uiVolume, "/uiVolume"}})
    {
        if (value && !volumeOk(*value))
        {
            return invalid(pointer, "must be a number from 0 to 2");
        }
    }
    return std::nullopt;
}

Expected<GameSettingsResult, CommandError> gameSettings(CommandContext& context,
                                                        const GameSettingsParams& params)
{
    Expected<PlayHost*, CommandError> game = requireGame(context);
    if (!game)
    {
        return unexpected(std::move(game).error());
    }
    SettingsService* service = (*game)->settings();
    if (service == nullptr)
    {
        return unexpected(
            CommandError::make(ErrorKind::PreconditionFailed, "the game has no settings service"));
    }
    if (const std::optional<CommandError> invalid = checkSettings(params))
    {
        return unexpected(*invalid);
    }
    const GameSettingsResult before = settingsOf(*service);
    if (context.dryRun())
    {
        // The values the command would leave, without touching the service; the project's values that
        // restoreDefaults returns to are not known without changing it, so those show the current ones.
        GameSettingsResult wanted = before;
        wanted.windowMode = params.windowMode.value_or(wanted.windowMode);
        wanted.width = params.width.value_or(wanted.width);
        wanted.height = params.height.value_or(wanted.height);
        wanted.vsync = params.vsync.value_or(wanted.vsync);
        wanted.frameLimit = params.frameLimit.value_or(wanted.frameLimit);
        wanted.renderScale = params.renderScale.value_or(wanted.renderScale);
        wanted.quality = params.quality.value_or(wanted.quality);
        wanted.depthOfField = params.depthOfField.value_or(wanted.depthOfField);
        wanted.motionBlur = params.motionBlur.value_or(wanted.motionBlur);
        wanted.masterVolume = params.masterVolume.value_or(wanted.masterVolume);
        wanted.sfxVolume = params.sfxVolume.value_or(wanted.sfxVolume);
        wanted.musicVolume = params.musicVolume.value_or(wanted.musicVolume);
        wanted.ambienceVolume = params.ambienceVolume.value_or(wanted.ambienceVolume);
        wanted.dialogueVolume = params.dialogueVolume.value_or(wanted.dialogueVolume);
        wanted.uiVolume = params.uiVolume.value_or(wanted.uiVolume);
        wanted.changed = params.restoreDefaults.value_or(false) || !sameSettings(wanted, before);
        return wanted;
    }
    if (params.restoreDefaults.value_or(false))
    {
        service->restoreDefaults();
    }
    // Every value was checked above, so the setters cannot refuse; each keeps a value it already has.
    if (params.windowMode)
    {
        static_cast<void>(service->setWindowMode(modeOf(*params.windowMode)));
    }
    if (params.width || params.height)
    {
        const DisplayResolution size = service->resolution();
        static_cast<void>(service->setResolution(
            DisplayResolution{params.width.value_or(size.width), params.height.value_or(size.height)}));
    }
    if (params.vsync)
    {
        service->setVsync(*params.vsync);
    }
    if (params.frameLimit)
    {
        static_cast<void>(service->setFrameLimit(*params.frameLimit));
    }
    if (params.renderScale)
    {
        static_cast<void>(service->setRenderScale(*params.renderScale));
    }
    if (params.quality)
    {
        static_cast<void>(service->setQuality(*params.quality));
    }
    if (params.depthOfField)
    {
        service->setDepthOfField(*params.depthOfField);
    }
    if (params.motionBlur)
    {
        service->setMotionBlur(*params.motionBlur);
    }
    if (params.masterVolume)
    {
        static_cast<void>(service->setMasterVolume(*params.masterVolume));
    }
    const std::array<const std::optional<f32>*, kAudioBusCount> buses{
        &params.sfxVolume, &params.musicVolume, &params.ambienceVolume, &params.dialogueVolume,
        &params.uiVolume};
    for (usize bus = 0; bus < kBuses.size(); ++bus)
    {
        if (*buses[bus])
        {
            static_cast<void>(service->setBusVolume(kBuses[bus], **buses[bus]));
        }
    }
    GameSettingsResult result = settingsOf(*service);
    result.changed = !sameSettings(result, before);
    return result;
}

} // namespace

void registerGameCommands(CommandRegistry& registry)
{
    registry.add<&gameClock>({
        .name = "game.clock",
        .title = strings::kCommandGameClockTitle,
        .description = strings::kCommandGameClockDescription,
        .agentSummary =
            "Play mode: shows or sets the game clock of the running game, the one its own pause menu and "
            "slow "
            "motion use (SceneService::setPaused() and setTimeScale()): paused stops physics, animation, AI, "
            "particles and the pausable audio buses while the UI, input and modules keep running on real "
            "time; timeScale (0 to 4) speeds game time up or slows it. It is not play.pause, which stops the "
            "whole session, nor play.set_time_scale, which scales the editor's frame time. A change applies "
            "from the next update, so a session paused with play.pause shows it after play.step. Without "
            "params it only reports. Example: {\"paused\": true} or {\"timeScale\": 0.5}.",
        .category = "Game",
        .icon = "speed",
        .flags = {.idempotent = true},
        .mode = CommandMode::Play,
        .permission = PermissionClass::Edit,
    });
    registry.addAsync<&gameLoadScene>({
        .name = "game.load_scene",
        .title = strings::kCommandGameLoadSceneTitle,
        .description = strings::kCommandGameLoadSceneDescription,
        .agentSummary =
            "Play mode, asynchronous: replaces the running game's scene with a .scene file as the game's own "
            "SceneService::loadScene() does, and answers when the new scene is ready (its colliders, "
            "navmeshes and animation graphs loaded) or fails with the reason. Entities with the Persistent "
            "tag come along unless keepPersistent is false; holdCurrent true stands the old scene still "
            "while "
            "the new one loads. The swap happens in a later update, so a paused session answers only after "
            "play.step or play.pause with paused false. The edit World is not touched. Example: "
            "{\"scene\": \"assets:/scenes/level2.scene\"}.",
        .category = "Game",
        .icon = "sports_esports",
        .flags = {},
        .mode = CommandMode::Play,
        .permission = PermissionClass::Edit,
    });
    registry.add<&gameSettings>({
        .name = "game.settings",
        .title = strings::kCommandGameSettingsTitle,
        .description = strings::kCommandGameSettingsDescription,
        .agentSummary =
            "Play mode: shows or changes the runtime settings of the running game, the ones its settings "
            "menu "
            "changes through SettingsService: windowMode (Windowed, Borderless or Fullscreen), width and "
            "height in pixels, vsync, frameLimit (0 or 10 to 1000), renderScale (0.25 to 2), quality (Low, "
            "Medium, High or Ultra), depthOfField, motionBlur and the linear volumes masterVolume, "
            "sfxVolume, "
            "musicVolume, ambienceVolume, dialogueVolume and uiVolume (0 to 2). restoreDefaults true returns "
            "every setting to the project's value first. The game applies the render scale, quality, post "
            "effects and volumes from the next update; the window values are only recorded in Play mode, and "
            "nothing is saved. Without params it only reports. Example: {\"quality\": \"Low\", "
            "\"musicVolume\": 0.5}.",
        .category = "Game",
        .icon = "settings",
        .flags = {.idempotent = true},
        .mode = CommandMode::Play,
        .permission = PermissionClass::Edit,
    });
}

} // namespace illusion::editor::detail
