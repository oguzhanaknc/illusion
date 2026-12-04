#include "Ui.hpp"

#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Persistent.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/input/InputService.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/runtime/SettingsService.hpp>
#include <illusion/save/SaveService.hpp>
#include <illusion/ui/UiComponents.hpp>
#include <illusion/ui/UiService.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr std::array<std::string_view, kSlotCount> kSlotNames{"slot1", "slot2", "slot3"};
constexpr std::array<std::string_view, kSlotCount> kSlotButtonNames{"Slot 1 Button", "Slot 2 Button",
                                                                    "Slot 3 Button"};
constexpr std::array<std::string_view, kSlotCount> kSlotImageNames{"Slot 1 Image", "Slot 2 Image",
                                                                   "Slot 3 Image"};
constexpr std::array<std::string_view, kSlotCount> kSlotMissionNames{"Slot 1 Mission", "Slot 2 Mission",
                                                                     "Slot 3 Mission"};
constexpr std::array<std::string_view, kSlotCount> kSlotTimeNames{"Slot 1 Time", "Slot 2 Time",
                                                                  "Slot 3 Time"};
constexpr u32 kMaxCreated = 1024;
constexpr f32 kRenderScaleMin = 0.5f;
constexpr f32 kRenderScaleMax = 1.5f;
constexpr std::string_view kEmptyKey = "shooter.slots.empty";
constexpr std::string_view kSavedKey = "shooter.slots.saved";
constexpr std::string_view kFailedKey = "shooter.slots.failed";

// The canvases of the screens, in the order of Screen after None, with the element that takes the focus.
struct ScreenCanvas
{
    Screen screen;
    Element canvas;
    Element focus;
};
constexpr std::array<ScreenCanvas, 5> kScreens{{
    {Screen::MainMenu, Element::MainMenu, Element::MenuStart},
    {Screen::Pause, Element::Pause, Element::PauseResume},
    {Screen::Settings, Element::Settings, Element::SettingsBack},
    {Screen::Controls, Element::Controls, Element::ControlsBack},
    {Screen::Slots, Element::Slots, Element::SlotsBack},
}};

Entity element(const Ui& ui, Element id)
{
    return ui.elements.at(static_cast<usize>(id));
}

std::string_view pendingSlot(const Ui& ui)
{
    return ui.pendingSlot.data();
}

void setPending(Ui& ui, std::string_view slot)
{
    ui.pendingSlot.fill('\0');
    std::ranges::copy(slot.substr(0, ui.pendingSlot.size() - 1), ui.pendingSlot.begin());
}

// The UiElement of @p entity changed by @p edit, which returns whether it changed anything; the layout
// follows only then.
template <typename Edit>
void editElement(World& world, Entity entity, Edit&& edit)
{
    if (UiElement* placement = world.isAlive(entity) ? world.tryGet<UiElement>(entity) : nullptr)
    {
        if (edit(*placement))
        {
            world.markChanged<UiElement>();
        }
    }
}

void setFill(World& world, Entity fill, f32 fraction)
{
    editElement(world, fill, [fraction](UiElement& placement) {
        const bool changed = placement.placement.anchorMax.x != fraction;
        placement.placement.anchorMax.x = fraction;
        return changed;
    });
}

// The text of @p entity: @p key with the number argument @p name set to @p value.
void setNumberText(UiService& ui, Entity entity, std::string_view key, std::string_view name, f64 value)
{
    const std::array arguments{UiTextArgument::number(name, value)};
    static_cast<void>(ui.setTextKey(entity, key, arguments));
}

// ---- Screens ---------------------------------------------------------------------------------------------

void showScreen(UiService& ui, SceneService* scenes, Ui& state, Screen screen, bool inGame)
{
    state.screen = screen;
    Entity focus{};
    for (const ScreenCanvas& entry : kScreens)
    {
        const bool shown = entry.screen == screen;
        static_cast<void>(ui.setVisible(element(state, entry.canvas), shown));
        if (shown)
        {
            focus = element(state, entry.focus);
        }
    }
    if (!focus.isNull())
    {
        static_cast<void>(ui.setFocus(focus));
    }
    if (scenes != nullptr && inGame)
    {
        scenes->setPaused(screen != Screen::None);
    }
}

// ---- Settings --------------------------------------------------------------------------------------------

void showPercent(UiService& ui, Entity label, std::string_view key, f32 value)
{
    setNumberText(ui, label, key, "percent", std::round(static_cast<f64>(value) * 100.0));
}

void refreshSettings(UiService& ui, const SettingsService& settings, const Ui& state)
{
    static_cast<void>(
        ui.setTextKey(ui.find(element(state, Element::WindowMode), "Label"),
                      kWindowModeKeys.at(std::min<usize>(static_cast<usize>(settings.windowMode()),
                                                         kWindowModeKeys.size() - 1))));
    const DisplayResolution size = settings.resolution();
    const std::array sizeArguments{UiTextArgument::number("width", static_cast<f64>(size.width)),
                                   UiTextArgument::number("height", static_cast<f64>(size.height))};
    static_cast<void>(ui.setTextKey(ui.find(element(state, Element::Resolution), "Label"),
                                    "shooter.settings.resolution", sizeArguments));
    const std::array<std::string_view, 2> vsync{"shooter.settings.vsync.off", "shooter.settings.vsync.on"};
    static_cast<void>(
        ui.setTextKey(ui.find(element(state, Element::Vsync), "Label"), vsync.at(settings.vsync() ? 1 : 0)));
    showPercent(ui, element(state, Element::RenderScaleLabel), "shooter.settings.renderScale",
                settings.renderScale());
    static_cast<void>(ui.setSliderValue(element(state, Element::RenderScale), settings.renderScale()));
    static_cast<void>(ui.setTextKey(
        ui.find(element(state, Element::Quality), "Label"),
        kQualityKeys.at(std::min<usize>(static_cast<usize>(settings.quality()), kQualityKeys.size() - 1))));
    const std::array<std::string_view, 2> dof{"shooter.settings.depthOfField.off",
                                              "shooter.settings.depthOfField.on"};
    static_cast<void>(ui.setTextKey(ui.find(element(state, Element::DepthOfField), "Label"),
                                    dof.at(settings.depthOfField() ? 1 : 0)));
    const std::array<std::string_view, 2> blur{"shooter.settings.motionBlur.off",
                                               "shooter.settings.motionBlur.on"};
    static_cast<void>(ui.setTextKey(ui.find(element(state, Element::MotionBlur), "Label"),
                                    blur.at(settings.motionBlur() ? 1 : 0)));
    showPercent(ui, element(state, Element::MasterLabel), "shooter.settings.master", settings.masterVolume());
    static_cast<void>(ui.setSliderValue(element(state, Element::MasterVolume), settings.masterVolume()));
    showPercent(ui, element(state, Element::MusicLabel), "shooter.settings.music",
                settings.busVolume(AudioBus::Music));
    static_cast<void>(
        ui.setSliderValue(element(state, Element::MusicVolume), settings.busVolume(AudioBus::Music)));
    showPercent(ui, element(state, Element::EffectsLabel), "shooter.settings.effects",
                settings.busVolume(AudioBus::Sfx));
    static_cast<void>(
        ui.setSliderValue(element(state, Element::EffectsVolume), settings.busVolume(AudioBus::Sfx)));
    static_cast<void>(
        ui.setTextKey(ui.find(element(state, Element::Language), "Label"), "shooter.settings.language"));
}

// The resolution after the current one in the list the display offers, wrapping around.
DisplayResolution nextResolution(const SettingsService& settings)
{
    std::array<DisplayResolution, 32> sizes{};
    const u32 count = std::min<u32>(settings.resolutions(sizes), static_cast<u32>(sizes.size()));
    const DisplayResolution current = settings.resolution();
    if (count == 0)
    {
        return current;
    }
    u32 index = 0;
    for (u32 i = 0; i < count; ++i)
    {
        if (sizes.at(i) == current)
        {
            index = i + 1;
            break;
        }
    }
    return sizes.at(index % count);
}

void changeSettings(UiService& ui, SettingsService& settings, const Ui& state, const UiEvent& event)
{
    const Entity target = event.entity;
    if (target == element(state, Element::WindowMode))
    {
        const u32 next = (static_cast<u32>(settings.windowMode()) + 1) % kWindowModeKeys.size();
        static_cast<void>(settings.setWindowMode(static_cast<WindowMode>(next)));
    }
    else if (target == element(state, Element::Resolution))
    {
        static_cast<void>(settings.setResolution(nextResolution(settings)));
    }
    else if (target == element(state, Element::Vsync))
    {
        settings.setVsync(!settings.vsync());
    }
    else if (target == element(state, Element::RenderScale))
    {
        static_cast<void>(settings.setRenderScale(std::clamp(event.value, kRenderScaleMin, kRenderScaleMax)));
    }
    else if (target == element(state, Element::Quality))
    {
        const u32 next = (static_cast<u32>(settings.quality()) + 1) % kQualityKeys.size();
        static_cast<void>(settings.setQuality(static_cast<RenderQuality>(next)));
    }
    else if (target == element(state, Element::DepthOfField))
    {
        settings.setDepthOfField(!settings.depthOfField());
    }
    else if (target == element(state, Element::MotionBlur))
    {
        settings.setMotionBlur(!settings.motionBlur());
    }
    else if (target == element(state, Element::MasterVolume))
    {
        static_cast<void>(settings.setMasterVolume(event.value));
    }
    else if (target == element(state, Element::MusicVolume))
    {
        static_cast<void>(settings.setBusVolume(AudioBus::Music, event.value));
    }
    else if (target == element(state, Element::EffectsVolume))
    {
        static_cast<void>(settings.setBusVolume(AudioBus::Sfx, event.value));
    }
    else if (target == element(state, Element::Language))
    {
        static_cast<void>(ui.setLanguage(ui.language() == "tr" ? "en" : "tr"));
    }
    refreshSettings(ui, settings, state);
}

// ---- Save slots ------------------------------------------------------------------------------------------

void refreshSlots(UiService& ui, SaveService* saves, const Ui& state)
{
    static_cast<void>(ui.setTextKey(element(state, Element::SlotsTitle), state.slotsSaving
                                                                             ? "shooter.slots.saveTitle"
                                                                             : "shooter.slots.loadTitle"));
    for (u32 i = 0; i < kSlotCount; ++i)
    {
        const std::optional<SaveSlotInfo> info =
            saves != nullptr ? saves->slot(kSlotNames.at(i)) : std::nullopt;
        const bool loadable =
            info && (info->state == SaveSlotState::Ok || info->state == SaveSlotState::Backup);
        std::string_view key = kEmptyKey;
        if (loadable)
        {
            const u32 mission = findMissionNamed(state.missions, info->metadata.custom);
            if (mission < state.missions.count)
            {
                key = state.missions.missions.at(mission).titleKey();
            }
        }
        static_cast<void>(ui.setTextKey(state.slotMissions.at(i), key));
        if (loadable)
        {
            setNumberText(ui, state.slotTimes.at(i), "shooter.slots.time", "minutes",
                          std::floor(info->metadata.playSeconds / 60.0));
        }
        else
        {
            static_cast<void>(ui.setText(state.slotTimes.at(i), {}));
        }
        static_cast<void>(
            ui.setImage(state.slotImages.at(i), loadable && info ? AssetRef(info->screenshot) : AssetRef{}));
        const bool usable = saves != nullptr && saves->available() && (state.slotsSaving || loadable);
        static_cast<void>(ui.setInteractable(state.slotButtons.at(i), usable));
    }
}

// The slot of @p saves that was written last, or an empty name.
std::string newestSlot(SaveService* saves)
{
    std::array<SaveSlotInfo, 16> slots{};
    const u32 count =
        saves != nullptr ? std::min<u32>(saves->slots(slots), static_cast<u32>(slots.size())) : 0;
    std::string newest;
    i64 at = -1;
    for (const SaveSlotInfo& slot : std::span(slots).first(count))
    {
        const bool loadable = slot.state == SaveSlotState::Ok || slot.state == SaveSlotState::Backup;
        if (loadable && slot.savedAt > at)
        {
            at = slot.savedAt;
            newest = std::string(slot.name);
        }
    }
    return newest;
}

// True when a slot can be loaded: Continue and Load wait for one.
bool anySlot(SaveService* saves)
{
    std::array<SaveSlotInfo, 16> slots{};
    const u32 count =
        saves != nullptr ? std::min<u32>(saves->slots(slots), static_cast<u32>(slots.size())) : 0;
    return std::any_of(slots.begin(), slots.begin() + count, [](const SaveSlotInfo& slot) {
        return slot.state == SaveSlotState::Ok || slot.state == SaveSlotState::Backup;
    });
}

// ---- Flows -----------------------------------------------------------------------------------------------

// Asks for @p scene to load while the old one stands still under the loading screen.
bool changeScene(ModuleContext& context, UiService& ui, Ui& state, std::string_view scene, bool inGame)
{
    SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return false;
    }
    showScreen(ui, scenes, state, Screen::None, inGame);
    scenes->setPaused(false);
    if (!scenes->loadScene(scene, LoadSceneOptions{.keepPersistent = true, .holdCurrent = true}))
    {
        ILL_LOG_ERROR("Shooter", "the scene {} cannot be loaded: {}", scene, scenes->lastError());
        return false;
    }
    state.changing = true;
    return true;
}

// Loads @p slot: directly when its mission's level is the running one, otherwise through that level's scene.
void loadSlot(ModuleContext& context, UiService& ui, Ui& state, std::string_view slot, bool inGame)
{
    SaveService* saves = context.service<SaveService>();
    const SceneService* scenes = context.service<SceneService>();
    if (saves == nullptr || scenes == nullptr)
    {
        return;
    }
    const std::optional<SaveSlotInfo> info = saves->slot(slot);
    const u32 mission = info ? findMissionNamed(state.missions, info->metadata.custom) : kMaxMissions;
    const bool sameLevel =
        inGame && (mission >= state.missions.count ||
                   scenes->currentScene() == state.missions.missions.at(mission).scenePath());
    if (sameLevel)
    {
        if (saves->load(slot))
        {
            showScreen(ui, context.service<SceneService>(), state, Screen::None, inGame);
        }
        return;
    }
    if (mission >= state.missions.count)
    {
        static_cast<void>(ui.setTextKey(element(state, Element::SlotsStatus), kFailedKey));
        return;
    }
    if (changeScene(context, ui, state, state.missions.missions.at(mission).scenePath(), inGame))
    {
        setPending(state, slot);
        state.awaitingSwap = true;
    }
}

void saveSlot(ModuleContext& context, UiService& ui, const Ui& state, const GameView& game, u32 index)
{
    SaveService* saves = context.service<SaveService>();
    if (saves == nullptr || game.mission == nullptr)
    {
        return;
    }
    const MissionProgress* progress = missionProgress(context, *game.mission);
    std::string_view label{};
    if (game.mission->index < state.missions.count)
    {
        label = state.missions.missions.at(game.mission->index).label();
    }
    const SaveMetadata metadata{.title = {},
                                .playSeconds =
                                    progress != nullptr ? static_cast<f64>(progress->seconds) : 0.0,
                                .gameVersion = kSaveVersion,
                                .custom = label};
    if (!saves->save(kSlotNames.at(index), metadata))
    {
        static_cast<void>(ui.setTextKey(element(state, Element::SlotsStatus), kFailedKey));
    }
}

void pollSaves(ModuleContext& context, UiService& ui, Ui& state, bool inGame)
{
    SaveService* saves = context.service<SaveService>();
    if (saves == nullptr)
    {
        return;
    }
    std::array<SaveEvent, 8> events{};
    const u32 count = std::min<u32>(saves->pollEvents(events), static_cast<u32>(events.size()));
    for (const SaveEvent& event : std::span(events).first(count))
    {
        if (event.slot == kCheckpointSlot)
        {
            continue;
        }
        if (event.type == SaveEventType::Saved)
        {
            if (const std::optional<SaveSlotInfo> info = saves->slot(event.slot);
                info && !info->screenshot.empty())
            {
                static_cast<void>(ui.reloadImage(info->screenshot));
            }
            static_cast<void>(ui.setTextKey(element(state, Element::SlotsStatus), kSavedKey));
            refreshSlots(ui, saves, state);
        }
        else if (event.type == SaveEventType::Failed)
        {
            static_cast<void>(ui.setTextKey(element(state, Element::SlotsStatus), kFailedKey));
            refreshSlots(ui, saves, state);
        }
        else if (event.type == SaveEventType::Loaded || event.type == SaveEventType::LoadedBackup)
        {
            showScreen(ui, context.service<SceneService>(), state, Screen::None, inGame);
        }
    }
}

void openSlots(ModuleContext& context, UiService& ui, Ui& state, bool saving, bool inGame)
{
    state.slotsSaving = saving;
    static_cast<void>(ui.setText(element(state, Element::SlotsStatus), {}));
    refreshSlots(ui, context.service<SaveService>(), state);
    showScreen(ui, context.service<SceneService>(), state, Screen::Slots, inGame);
}

void openSettings(ModuleContext& context, UiService& ui, Ui& state, Screen from, bool inGame)
{
    state.settingsFrom = from;
    if (const SettingsService* settings = context.service<SettingsService>())
    {
        refreshSettings(ui, *settings, state);
    }
    showScreen(ui, context.service<SceneService>(), state, Screen::Settings, inGame);
}

// Where Back and Cancel lead from @p screen.
Screen backFrom(const Ui& state)
{
    switch (state.screen)
    {
    case Screen::Settings:
        return state.settingsFrom;
    case Screen::Controls:
        return Screen::Settings;
    case Screen::Slots:
        return state.settingsFrom;
    default:
        return Screen::None;
    }
}

// ---- Controls --------------------------------------------------------------------------------------------

void showRebindLabel(UiService& ui, const Ui& state, u32 row, bool listening)
{
    static_cast<void>(ui.setTextKey(ui.find(state.rebinds.at(row), "Label"),
                                    listening ? "shooter.controls.listening" : "shooter.controls.rebind"));
}

// Ends a running capture (the player left the screen) and restores the button.
void endRebind(ModuleContext& context, UiService& ui, Ui& state)
{
    if (state.rebinding < 0)
    {
        return;
    }
    if (InputService* input = context.service<InputService>())
    {
        input->cancelCapture();
    }
    showRebindLabel(ui, state, static_cast<u32>(state.rebinding), false);
    state.rebinding = -1;
}

void beginRebind(ModuleContext& context, UiService& ui, Ui& state, u32 row)
{
    InputService* input = context.service<InputService>();
    if (input == nullptr)
    {
        return;
    }
    const std::optional<ActionId> action = input->findAction(kControlRows.at(row).action);
    if (!action)
    {
        return;
    }
    endRebind(context, ui, state);
    // The first binding is the one that is replaced, on the device it uses.
    const std::span<const InputBinding> current = input->bindings(*action);
    const bool gamepad = !current.empty() && (current.front().source == BindingSource::GamepadButton ||
                                              current.front().source == BindingSource::GamepadAxis ||
                                              current.front().source == BindingSource::GamepadStick);
    const std::array cancel{InputBinding::key(Key::Escape)};
    if (input->beginCapture(
            *action, 0, gamepad ? BindingCapture::Devices::Gamepad : BindingCapture::Devices::KeyboardMouse,
            cancel))
    {
        state.rebinding = static_cast<i32>(row);
        showRebindLabel(ui, state, row, true);
    }
}

// Takes the result of a capture: a new binding is saved for the next start.
void pollRebind(ModuleContext& context, UiService& ui, Ui& state)
{
    if (state.rebinding < 0)
    {
        return;
    }
    InputService* input = context.service<InputService>();
    if (input == nullptr || state.screen != Screen::Controls)
    {
        endRebind(context, ui, state);
        return;
    }
    const InputCapture capture = input->pollCapture();
    if (capture.status == InputCaptureStatus::Bound)
    {
        static_cast<void>(input->saveBindings());
    }
    if (capture.status == InputCaptureStatus::Bound || capture.status == InputCaptureStatus::Cancelled)
    {
        showRebindLabel(ui, state, static_cast<u32>(state.rebinding), false);
        state.rebinding = -1;
    }
}

void resetControls(ModuleContext& context, UiService& ui, Ui& state)
{
    endRebind(context, ui, state);
    if (InputService* input = context.service<InputService>())
    {
        input->resetBindings();
        static_cast<void>(input->saveBindings());
    }
}

void handleClick(ModuleContext& context, UiService& ui, Ui& state, const GameView& game, const UiEvent& event)
{
    SceneService* scenes = context.service<SceneService>();
    const bool inGame = game.player != nullptr;
    const Entity target = event.entity;
    const auto is = [&](Element id) {
        return target == element(state, id);
    };
    if (is(Element::MenuStart))
    {
        const std::string_view first =
            state.missions.count > 0 ? state.missions.missions.at(0).scenePath() : std::string_view{};
        if (!first.empty())
        {
            static_cast<void>(changeScene(context, ui, state, first, inGame));
        }
    }
    else if (is(Element::MenuContinue))
    {
        const std::string slot = newestSlot(context.service<SaveService>());
        if (!slot.empty())
        {
            loadSlot(context, ui, state, slot, inGame);
        }
    }
    else if (is(Element::MenuLoad))
    {
        state.settingsFrom = Screen::MainMenu;
        openSlots(context, ui, state, false, inGame);
    }
    else if (is(Element::MenuSettings))
    {
        openSettings(context, ui, state, Screen::MainMenu, inGame);
    }
    else if (is(Element::MenuQuit) || is(Element::PauseQuit) || is(Element::CompleteQuit))
    {
        if (scenes != nullptr)
        {
            scenes->requestExit();
        }
    }
    else if (is(Element::PauseResume))
    {
        showScreen(ui, scenes, state, Screen::None, inGame);
    }
    else if (is(Element::PauseSave))
    {
        state.settingsFrom = Screen::Pause;
        openSlots(context, ui, state, true, inGame);
    }
    else if (is(Element::PauseLoad))
    {
        state.settingsFrom = Screen::Pause;
        openSlots(context, ui, state, false, inGame);
    }
    else if (is(Element::PauseSettings))
    {
        openSettings(context, ui, state, Screen::Pause, inGame);
    }
    else if (is(Element::PauseMainMenu) || is(Element::CompleteMainMenu))
    {
        state.leavingToMenu = changeScene(context, ui, state, kMenuScene, inGame);
    }
    else if (is(Element::SettingsControls))
    {
        showScreen(ui, scenes, state, Screen::Controls, inGame);
    }
    else if (is(Element::ControlsReset))
    {
        resetControls(context, ui, state);
    }
    else if (is(Element::SettingsBack) || is(Element::ControlsBack) || is(Element::SlotsBack))
    {
        endRebind(context, ui, state);
        showScreen(ui, scenes, state, backFrom(state), inGame);
    }
    else
    {
        for (u32 i = 0; i < kControlRows.size(); ++i)
        {
            if (target == state.rebinds.at(i))
            {
                beginRebind(context, ui, state, i);
            }
        }
        for (u32 i = 0; i < kSlotCount; ++i)
        {
            if (target == state.slotButtons.at(i))
            {
                if (state.slotsSaving)
                {
                    saveSlot(context, ui, state, game, i);
                }
                else
                {
                    loadSlot(context, ui, state, kSlotNames.at(i), inGame);
                }
            }
        }
    }
}

void handleEvents(ModuleContext& context, UiService& ui, Ui& state, const GameView& game)
{
    SceneService* scenes = context.service<SceneService>();
    const bool inGame = game.player != nullptr;
    std::array<UiEvent, 16> events{};
    const u32 count = std::min<u32>(ui.pollEvents(events), static_cast<u32>(events.size()));
    for (const UiEvent& event : std::span(events).first(count))
    {
        if (event.type == UiEventType::Cancelled)
        {
            if (state.screen == Screen::None)
            {
                if (inGame)
                {
                    showScreen(ui, scenes, state, Screen::Pause, inGame);
                }
            }
            else if (state.screen == Screen::Pause)
            {
                showScreen(ui, scenes, state, Screen::None, inGame);
            }
            else if (state.screen != Screen::MainMenu)
            {
                showScreen(ui, scenes, state, backFrom(state), inGame);
            }
        }
        else if (event.type == UiEventType::Clicked)
        {
            handleClick(context, ui, state, game, event);
        }
        if (state.screen == Screen::Settings &&
            (event.type == UiEventType::Clicked || event.type == UiEventType::ValueChanged))
        {
            if (SettingsService* settings = context.service<SettingsService>())
            {
                changeSettings(ui, *settings, state, event);
            }
        }
    }
}

// ---- HUD, loading screen, mission complete ---------------------------------------------------------------

void updateHud(ModuleContext& context, UiService& ui, Ui& state, const GameView& game)
{
    World& world = context.world();
    const bool show = game.player != nullptr && state.screen == Screen::None;
    if (show != state.hudShown)
    {
        state.hudShown = show;
        static_cast<void>(ui.setVisible(element(state, Element::Hud), show));
    }
    if (!show)
    {
        return;
    }
    const Player& player = *game.player;
    const Health* health = world.isAlive(player.body) ? world.tryGet<Health>(player.body) : nullptr;
    if (health != nullptr)
    {
        const i32 shown = static_cast<i32>(std::ceil(health->current));
        if (shown != state.shownHealth)
        {
            state.shownHealth = shown;
            setFill(world, element(state, Element::HealthFill), healthFraction(*health));
            setNumberText(ui, element(state, Element::HealthText), "shooter.hud.health", "health", shown);
        }
        // The indicator turns to where the last hit came from and fades.
        const Transform* view = world.isAlive(player.view) ? world.tryGet<Transform>(player.view) : nullptr;
        const Transform* body = world.isAlive(player.body) ? world.tryGet<Transform>(player.body) : nullptr;
        const f32 opacity = health->hits > 0 ? damageOpacity(health->sinceHit) : 0.0f;
        if (view != nullptr && body != nullptr && (opacity > 0.0f || state.shownHits != 0))
        {
            const f32 angle =
                damageAngle(view->rotation * Vec3(0.0f, 0.0f, -1.0f), body->position, health->lastFrom);
            editElement(world, element(state, Element::DamageIndicator), [&](UiElement& indicator) {
                const bool changed = indicator.opacity != opacity || indicator.rotation != angle;
                indicator.opacity = opacity;
                indicator.rotation = angle;
                return changed;
            });
            state.shownHits = opacity > 0.0f ? 1 : 0;
        }
    }
    if (game.arsenal != nullptr && player.weapon < game.arsenal->count)
    {
        const WeaponState& weapon = player.weapons.at(player.weapon);
        if (static_cast<i32>(player.weapon) != state.shownWeapon)
        {
            state.shownWeapon = static_cast<i32>(player.weapon);
            const std::string key =
                "shooter.weapon." + std::string(game.arsenal->weapons.at(player.weapon).label());
            static_cast<void>(ui.setTextKey(element(state, Element::WeaponText), key));
        }
        const bool reloading = weapon.reloadLeft > 0.0f;
        const i32 ammo = reloading ? -2 : static_cast<i32>(weapon.ammo);
        if (ammo != state.shownAmmo || static_cast<i32>(weapon.reserve) != state.shownReserve)
        {
            state.shownAmmo = ammo;
            state.shownReserve = static_cast<i32>(weapon.reserve);
            if (reloading)
            {
                static_cast<void>(ui.setTextKey(element(state, Element::AmmoText), "shooter.hud.reloading"));
            }
            else
            {
                const std::array arguments{UiTextArgument::number("ammo", weapon.ammo),
                                           UiTextArgument::number("reserve", weapon.reserve)};
                static_cast<void>(
                    ui.setTextKey(element(state, Element::AmmoText), "shooter.hud.ammo", arguments));
            }
        }
        // The crosshair opens with the weapon's spread.
        const f32 scale = 1.0f + std::round(weapon.spread * 12.0f * 20.0f) / 20.0f;
        editElement(world, element(state, Element::Crosshair), [scale](UiElement& crosshair) {
            const bool changed = std::abs(crosshair.scale.x - scale) > 0.001f;
            if (changed)
            {
                crosshair.scale = Vec2(scale);
            }
            return changed;
        });
    }
    if (const Transform* view = world.isAlive(player.view) ? world.tryGet<Transform>(player.view) : nullptr)
    {
        const f32 heading = compassHeading(view->rotation * Vec3(0.0f, 0.0f, -1.0f));
        const i32 degrees = static_cast<i32>(std::round(heading)) % 360;
        if (degrees != state.shownHeading)
        {
            state.shownHeading = degrees;
            setNumberText(ui, element(state, Element::Compass), kCompassKeys.at(compassPoint(heading)),
                          "heading", degrees);
        }
    }
}

void updateLoading(ModuleContext& context, UiService& ui, Ui& state)
{
    const SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return;
    }
    const bool loading = state.changing || !scenes->isReady();
    if (loading != state.loadingShown)
    {
        state.loadingShown = loading;
        static_cast<void>(ui.setVisible(element(state, Element::Loading), loading));
    }
    if (loading)
    {
        const i32 percent = static_cast<i32>(std::round(scenes->loadingProgress() * 100.0f));
        if (percent != state.shownLoading)
        {
            state.shownLoading = percent;
            setFill(context.world(), element(state, Element::LoadingFill),
                    static_cast<f32>(percent) / 100.0f);
        }
    }
}

void updateComplete(ModuleContext& context, UiService& ui, Ui& state, const GameView& game)
{
    const bool complete = game.mission != nullptr && game.mission->index < state.missions.count &&
                          game.mission->completedAt > 0.0f && game.combat != nullptr;
    if (complete == state.completeShown)
    {
        return;
    }
    state.completeShown = complete;
    World& world = context.world();
    if (!complete)
    {
        static_cast<void>(ui.setVisible(element(state, Element::Complete), false));
        return;
    }
    const MissionSpec& spec = state.missions.missions.at(game.mission->index);
    const bool last = spec.nextName().empty();
    static_cast<void>(ui.setTextKey(element(state, Element::CompleteMission), spec.titleKey()));
    setNumberText(ui, element(state, Element::CompleteKills), "shooter.complete.kills", "kills",
                  game.combat->kills);
    const f64 seconds = static_cast<f64>(game.mission->completedAt);
    const std::array time{UiTextArgument::number("minutes", std::floor(seconds / 60.0)),
                          UiTextArgument::number("seconds", std::floor(std::fmod(seconds, 60.0)))};
    static_cast<void>(ui.setTextKey(element(state, Element::CompleteTime), "shooter.complete.time", time));
    setNumberText(ui, element(state, Element::CompleteDeaths), "shooter.complete.deaths", "deaths",
                  game.mission->deaths);
    static_cast<void>(ui.setVisible(element(state, Element::CompleteNext), !last));
    static_cast<void>(ui.setVisible(element(state, Element::CompleteButtons), last));
    // The last mission waits for the player's choice, with the cursor; the others load the next one by
    // themselves.
    if (UiCanvas* canvas = world.tryGet<UiCanvas>(element(state, Element::Complete)))
    {
        canvas->modal = last;
        world.markChanged<UiCanvas>();
    }
    static_cast<void>(ui.setVisible(element(state, Element::Complete), true));
    if (last)
    {
        static_cast<void>(ui.setFocus(element(state, Element::CompleteMainMenu)));
    }
}

// Loads the slot that waited for its scene, once the level has started and the scene is ready.
void loadPending(ModuleContext& context, Ui& state, const GameView& game)
{
    SceneService* scenes = context.service<SceneService>();
    SaveService* saves = context.service<SaveService>();
    if (!state.awaitingSwap || !state.slotScene || game.mission == nullptr || scenes == nullptr ||
        saves == nullptr || !scenes->isReady())
    {
        return;
    }
    state.awaitingSwap = false;
    state.slotScene = false;
    // The saved game replaces the start of the level: no checkpoint of the level's start in between.
    game.mission->started = true;
    if (!saves->load(pendingSlot(state)))
    {
        ILL_LOG_ERROR("Shooter", "the slot {} cannot be loaded", pendingSlot(state));
    }
    setPending(state, {});
}

} // namespace

Ui startUi(ModuleContext& context, const MissionBook& missions)
{
    Ui state{};
    state.missions = missions;
    UiService* ui = context.service<UiService>();
    SceneService* scenes = context.service<SceneService>();
    if (ui == nullptr || scenes == nullptr)
    {
        return state;
    }
    World& world = context.world();
    if (ui->find({}, kElementNames.front()).isNull())
    {
        std::vector<Entity> created(kMaxCreated);
        const std::optional<u32> count = scenes->instantiate(kUiScene, created);
        if (!count)
        {
            ILL_LOG_WARN("Shooter", "no game UI: {}", scenes->lastError());
            return state;
        }
        for (const Entity entity : std::span(created).first(std::min(*count, kMaxCreated)))
        {
            if (parentOf(world, entity).isNull() && !world.has<Persistent>(entity))
            {
                world.emplace<Persistent>(entity);
            }
        }
    }
    for (u32 i = 0; i < kElementCount; ++i)
    {
        state.elements.at(i) = ui->find({}, kElementNames.at(i));
    }
    for (u32 i = 0; i < kSlotCount; ++i)
    {
        state.slotButtons.at(i) = ui->find({}, kSlotButtonNames.at(i));
        state.slotMissions.at(i) = ui->find({}, kSlotMissionNames.at(i));
        state.slotTimes.at(i) = ui->find({}, kSlotTimeNames.at(i));
        state.slotImages.at(i) = ui->find({}, kSlotImageNames.at(i));
    }
    for (u32 i = 0; i < kControlRows.size(); ++i)
    {
        state.rebinds.at(i) = ui->find({}, kControlRows.at(i).row);
    }
    if (scenes->currentScene() == kMenuScene)
    {
        showScreen(*ui, scenes, state, Screen::MainMenu, false);
    }
    return state;
}

void pollUiScenes(ModuleContext& context, Ui& ui)
{
    SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return;
    }
    ui.swapped = false;
    std::array<SceneEvent, 8> events{};
    const u32 count = std::min<u32>(scenes->pollEvents(events), static_cast<u32>(events.size()));
    for (const SceneEvent& event : std::span(events).first(count))
    {
        if (event.type == SceneEventType::Swapped)
        {
            ui.swapped = true;
            ui.changing = false;
            ui.slotScene = ui.awaitingSwap;
        }
        else if (event.type == SceneEventType::Failed)
        {
            ui.changing = false;
            ui.leavingToMenu = false;
            ui.awaitingSwap = false;
            setPending(ui, {});
        }
    }
}

void leaveGame(ModuleContext& context, Ui& ui)
{
    World& world = context.world();
    std::array<Entity, 64> leaving{};
    u32 count = 0;
    ComponentMask persistent;
    persistent.set(componentId<Persistent>());
    world.forEachMatching(persistent, ComponentMask{}, [&](const RawChunk& chunk) {
        for (const Entity entity : chunk.entities())
        {
            const bool isUi = world.has<Ui>(entity) ||
                              std::find(ui.elements.begin(), ui.elements.end(), entity) != ui.elements.end();
            if (!isUi && parentOf(world, entity).isNull() && count < leaving.size())
            {
                leaving.at(count++) = entity;
            }
        }
    });
    for (const Entity entity : std::span(leaving).first(count))
    {
        destroyRecursive(world, entity);
    }
    ui.leavingToMenu = false;
    ui.completeShown = false;
    ui.hudShown = false;
    ui.shownHealth = ui.shownAmmo = ui.shownReserve = ui.shownWeapon = ui.shownHeading = -1;
    UiService* service = context.service<UiService>();
    if (service != nullptr)
    {
        showScreen(*service, context.service<SceneService>(), ui, Screen::MainMenu, false);
        static_cast<void>(service->setVisible(element(ui, Element::Complete), false));
        static_cast<void>(service->setVisible(element(ui, Element::Hud), false));
        if (SceneService* scenes = context.service<SceneService>())
        {
            scenes->setPaused(false);
        }
    }
}

void updateUi(ModuleContext& context, Ui& ui, const GameView& game)
{
    UiService* service = context.service<UiService>();
    if (service == nullptr)
    {
        return;
    }
    handleEvents(context, *service, ui, game);
    pollRebind(context, *service, ui);
    pollSaves(context, *service, ui, game.player != nullptr);
    loadPending(context, ui, game);
    updateHud(context, *service, ui, game);
    updateLoading(context, *service, ui);
    updateComplete(context, *service, ui, game);
    if (ui.screen == Screen::MainMenu)
    {
        const i32 any = anySlot(context.service<SaveService>()) ? 1 : 0;
        if (any != ui.shownContinue)
        {
            ui.shownContinue = any;
            static_cast<void>(service->setInteractable(element(ui, Element::MenuContinue), any != 0));
            static_cast<void>(service->setInteractable(element(ui, Element::MenuLoad), any != 0));
        }
    }
    if (ui.screen != Screen::None && service->focused().isNull())
    {
        const Entity first = [&] {
            for (const ScreenCanvas& entry : kScreens)
            {
                if (entry.screen == ui.screen)
                {
                    return element(ui, entry.focus);
                }
            }
            return Entity{};
        }();
        static_cast<void>(service->setFocus(first));
    }
    if (InputService* input = context.service<InputService>())
    {
        input->setCursorCaptured(wantsCursorCapture(ui, game.player != nullptr));
    }
}

} // namespace shooter
