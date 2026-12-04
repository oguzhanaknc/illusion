#pragma once

// The UI flow of the shooter: the main menu, the HUD (health, ammunition, crosshair, damage direction,
// compass), the pause menu, the settings and controls screens, the save slots, the loading screen and the
// mission-complete panel. The elements are the canvases of assets:/scenes/ui.scene (built by
// tools/make_scene.py), instantiated once and Persistent, so they stay through every scene change; the
// objective, the marker and the notices stay in the mission HUD of each level scene. Every text is a string
// table key (assets/locales). The pure rules at the top are what the tests check.

#include "Combat.hpp"
#include "Damage.hpp"
#include "MissionRun.hpp"
#include "Missions.hpp"
#include "Shooter.hpp"

#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>

#include <array>
#include <span>
#include <string_view>

namespace illusion
{
class ModuleContext;
}

namespace shooter
{

using illusion::Vec3;

/// The scene of the main menu.
inline constexpr std::string_view kMenuScene = "assets:/scenes/menu.scene";
/// The scene with the canvases of the UI flow.
inline constexpr std::string_view kUiScene = "assets:/scenes/ui.scene";
/// Slots of saved games the player can write by hand: "slot1" to "slot3".
inline constexpr u32 kSlotCount = 3;
/// Seconds the damage indicator takes to fade after a hit.
inline constexpr f32 kDamageFadeSeconds = 1.5f;

/// Health as a fraction of its maximum, from 0 to 1.
[[nodiscard]] f32 healthFraction(const Health& health) noexcept;

/// The heading of a view looking along @p forward, in degrees clockwise from north (-z): 0 to 360.
[[nodiscard]] f32 compassHeading(const Vec3& forward) noexcept;

/// The index of the eight compass points (north first, then clockwise) nearest to @p heading degrees.
[[nodiscard]] u32 compassPoint(f32 heading) noexcept;

/// The angle in radians, clockwise from the view's @p forward, at which a hit that came from @p from reached
/// a player standing at @p position (flat on the ground); 0 when it came from straight ahead.
[[nodiscard]] f32 damageAngle(const Vec3& forward, const Vec3& position, const Vec3& from) noexcept;

/// Opacity of the damage indicator @p seconds after a hit: 1 at the hit, 0 after kDamageFadeSeconds.
[[nodiscard]] f32 damageOpacity(f32 seconds) noexcept;

/// Which screen of the menus is open.
enum class Screen : illusion::u8
{
    None,     ///< None: the HUD (or nothing, without a game).
    MainMenu, ///< The main menu.
    Pause,    ///< The pause menu.
    Settings, ///< Graphics, audio and language.
    Controls, ///< The controls and their glyphs.
    Slots,    ///< The save slots, to save or to load.
};

/// The elements of ui.scene that the module drives, named as in the scene.
enum class Element : illusion::u8
{
    Hud,
    HealthFill,
    HealthText,
    WeaponText,
    AmmoText,
    Crosshair,
    DamageIndicator,
    Compass,
    Loading,
    LoadingFill,
    MainMenu,
    MenuStart,
    MenuContinue,
    MenuLoad,
    MenuSettings,
    MenuQuit,
    Pause,
    PauseResume,
    PauseSave,
    PauseLoad,
    PauseSettings,
    PauseMainMenu,
    PauseQuit,
    Settings,
    WindowMode,
    Resolution,
    Vsync,
    RenderScale,
    RenderScaleLabel,
    Quality,
    DepthOfField,
    MotionBlur,
    MasterVolume,
    MasterLabel,
    MusicVolume,
    MusicLabel,
    EffectsVolume,
    EffectsLabel,
    Language,
    SettingsControls,
    SettingsBack,
    Controls,
    ControlsPrompt,
    ControlsReset,
    ControlsBack,
    Slots,
    SlotsTitle,
    SlotsStatus,
    SlotsBack,
    Complete,
    CompleteMission,
    CompleteKills,
    CompleteTime,
    CompleteDeaths,
    CompleteNext,
    CompleteButtons,
    CompleteMainMenu,
    CompleteQuit,
};

/// Number of Element values.
inline constexpr u32 kElementCount = static_cast<u32>(Element::CompleteQuit) + 1;

/// The names of the elements in ui.scene, in the order of Element.
inline constexpr std::array<std::string_view, kElementCount> kElementNames{"Shooter HUD",
                                                                           "Health Fill",
                                                                           "Health Text",
                                                                           "Weapon Text",
                                                                           "Ammo Text",
                                                                           "Crosshair",
                                                                           "Damage Indicator",
                                                                           "Compass",
                                                                           "Loading",
                                                                           "Loading Fill",
                                                                           "Main Menu",
                                                                           "Menu Start",
                                                                           "Menu Continue",
                                                                           "Menu Load",
                                                                           "Menu Settings",
                                                                           "Menu Quit",
                                                                           "Pause Menu",
                                                                           "Pause Resume",
                                                                           "Pause Save",
                                                                           "Pause Load",
                                                                           "Pause Settings",
                                                                           "Pause Main Menu",
                                                                           "Pause Quit",
                                                                           "Settings",
                                                                           "Window Mode",
                                                                           "Resolution",
                                                                           "Vsync",
                                                                           "Render Scale",
                                                                           "Render Scale Label",
                                                                           "Quality",
                                                                           "Depth Of Field",
                                                                           "Motion Blur",
                                                                           "Master Volume",
                                                                           "Master Label",
                                                                           "Music Volume",
                                                                           "Music Label",
                                                                           "Effects Volume",
                                                                           "Effects Label",
                                                                           "Language",
                                                                           "Settings Controls",
                                                                           "Settings Back",
                                                                           "Controls",
                                                                           "Controls Prompt",
                                                                           "Controls Reset",
                                                                           "Controls Back",
                                                                           "Save Slots",
                                                                           "Slots Title",
                                                                           "Slots Status",
                                                                           "Slots Back",
                                                                           "Mission Complete",
                                                                           "Complete Mission",
                                                                           "Complete Kills",
                                                                           "Complete Time",
                                                                           "Complete Deaths",
                                                                           "Complete Next",
                                                                           "Complete Buttons",
                                                                           "Complete Main Menu",
                                                                           "Complete Quit"};

/// The actions the controls screen lists, as input actions are named, with their string table keys.
struct ControlRow
{
    std::string_view action; ///< The input action, as Player.cpp makes it.
    std::string_view row;    ///< The name of the rebind button in ui.scene.
    std::string_view key;    ///< The string table key of the action's name.
};

/// Rows of the controls screen.
inline constexpr std::array<ControlRow, 11> kControlRows{{
    {"Fire", "Rebind Fire", "shooter.action.fire"},
    {"Aim", "Rebind Aim", "shooter.action.aim"},
    {"Reload", "Rebind Reload", "shooter.action.reload"},
    {"Sprint", "Rebind Sprint", "shooter.action.sprint"},
    {"Crouch", "Rebind Crouch", "shooter.action.crouch"},
    {"Roll", "Rebind Roll", "shooter.action.roll"},
    {"Swap Shoulder", "Rebind Swap Shoulder", "shooter.action.swapShoulder"},
    {"Interact", "Rebind Interact", "shooter.action.interact"},
    {"Weapon 1", "Rebind Weapon 1", "shooter.action.weapon1"},
    {"Weapon 2", "Rebind Weapon 2", "shooter.action.weapon2"},
    {"Next Weapon", "Rebind Next Weapon", "shooter.action.nextWeapon"},
}};

/// String table keys the module sets at run time (the scene's own are on its UiText Components).
inline constexpr std::array<std::string_view, 8> kCompassKeys{
    "shooter.compass.n", "shooter.compass.ne", "shooter.compass.e", "shooter.compass.se",
    "shooter.compass.s", "shooter.compass.sw", "shooter.compass.w", "shooter.compass.nw"};
/// @copydoc kCompassKeys
inline constexpr std::array<std::string_view, 3> kWindowModeKeys{"shooter.settings.window.windowed",
                                                                 "shooter.settings.window.borderless",
                                                                 "shooter.settings.window.fullscreen"};
/// @copydoc kCompassKeys
inline constexpr std::array<std::string_view, 4> kQualityKeys{
    "shooter.settings.quality.low", "shooter.settings.quality.medium", "shooter.settings.quality.high",
    "shooter.settings.quality.ultra"};
/// @copydoc kCompassKeys
inline constexpr std::array<std::string_view, 18> kUiKeys{"shooter.hud.health",
                                                          "shooter.controls.listening",
                                                          "shooter.hud.ammo",
                                                          "shooter.hud.reloading",
                                                          "shooter.weapon.rifle",
                                                          "shooter.weapon.pistol",
                                                          "shooter.settings.resolution",
                                                          "shooter.settings.vsync.on",
                                                          "shooter.settings.vsync.off",
                                                          "shooter.settings.renderScale",
                                                          "shooter.settings.depthOfField.on",
                                                          "shooter.settings.depthOfField.off",
                                                          "shooter.settings.motionBlur.on",
                                                          "shooter.settings.motionBlur.off",
                                                          "shooter.settings.master",
                                                          "shooter.settings.music",
                                                          "shooter.settings.effects",
                                                          "shooter.settings.language"};
/// @copydoc kCompassKeys
inline constexpr std::array<std::string_view, 9> kSlotKeys{
    "shooter.slots.saveTitle", "shooter.slots.loadTitle", "shooter.slots.slot1",
    "shooter.slots.slot2",     "shooter.slots.slot3",     "shooter.slots.empty",
    "shooter.slots.time",      "shooter.slots.saved",     "shooter.slots.failed"};

/// The state of the UI flow (runtime, "shooter.Ui", on the Persistent Entity "Shooter UI").
struct Ui
{
    std::array<illusion::Entity, kElementCount> elements{};
    std::array<illusion::Entity, kSlotCount> slotButtons{};
    std::array<illusion::Entity, kSlotCount> slotMissions{};
    std::array<illusion::Entity, kSlotCount> slotTimes{};
    std::array<illusion::Entity, kSlotCount> slotImages{};
    std::array<illusion::Entity, kControlRows.size()> rebinds{};
    MissionBook missions{};
    Screen screen = Screen::None;
    Screen settingsFrom = Screen::MainMenu; ///< Where Back leaves the settings to.
    illusion::i32 rebinding = -1;           ///< The control row whose binding is being captured, or -1.
    bool slotsSaving = false;               ///< The slots screen saves (the pause menu) or loads.
    bool hudShown = false;
    bool loadingShown = false;
    bool completeShown = false;
    bool leavingToMenu = false; ///< The main menu was asked for and has not swapped in yet.
    bool changing = false; ///< A scene was requested and has not swapped in yet: the loading screen shows.
    bool awaitingSwap = false;          ///< A slot is to be loaded once its scene swapped in and is ready.
    bool swapped = false;               ///< A scene swapped in during the last update.
    bool slotScene = false;             ///< The scene that the pending slot waits for swapped in.
    std::array<char, 33> pendingSlot{}; ///< The slot to load after the scene swap, zero-terminated.
    // What the HUD shows, to set texts only when they change.
    illusion::i32 shownHealth = -1;
    illusion::i32 shownAmmo = -1;
    illusion::i32 shownReserve = -1;
    illusion::i32 shownWeapon = -1;
    illusion::i32 shownPoint = -1;
    illusion::i32 shownHeading = -1;
    illusion::i32 shownLoading = -1;
    illusion::i32 shownContinue = -1;
    u32 shownHits = 0;
};

/// The parts of a running game that the UI reads and changes; null without a game (the main menu).
struct GameView
{
    const Player* player = nullptr;
    const Arsenal* arsenal = nullptr;
    const Combat* combat = nullptr;
    Mission* mission = nullptr;
};

/// Instantiates ui.scene unless the World has its canvases already, makes its roots Persistent, finds the
/// elements and opens the main menu in the menu scene. Returns the state (empty without a UiService).
[[nodiscard]] Ui startUi(illusion::ModuleContext& context, const MissionBook& missions);

/// Reads the scene events of the last update into @p ui: sets Ui::swapped when a scene swapped in.
void pollUiScenes(illusion::ModuleContext& context, Ui& ui);

/// Removes the game that the menu scene was entered from (the Persistent entities that are not the UI) and
/// opens the main menu.
void leaveGame(illusion::ModuleContext& context, Ui& ui);

/// True while the mouse turns the view (InputService::setCursorCaptured()): in a game with its HUD, without a
/// menu, the loading screen or the mission-complete panel.
[[nodiscard]] bool wantsCursorCapture(const Ui& ui, bool inGame) noexcept;

/// One update of the UI: the events of its widgets, the screens, the HUD, the loading screen and the
/// mission-complete panel, then the slot a scene change was waiting to load; last, the cursor capture of
/// wantsCursorCapture().
void updateUi(illusion::ModuleContext& context, Ui& ui, const GameView& game);

} // namespace shooter
