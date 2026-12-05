#pragma once

/// @file
/// The project settings a game runs with: physics, audio, input, rendering, the window, saved games, decals
/// and scene loading, each a reflected struct saved in its own settings file (SettingsFile.hpp) on the
/// project's `settings:` mount. A missing file keeps the defaults, so a new project needs none of them.
///
/// @code
/// illusion::reflectRuntimeStructs();
/// illusion::ProjectSettings settings;
/// if (auto loaded = illusion::loadProjectSettings(files, settings); !loaded)
/// {
///     ILL_LOG_ERROR("runtime", "{}", loaded.error());
/// }
/// @endcode

#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/platform/Window.hpp>
#include <illusion/render/CinematicEffects.hpp>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace illusion
{

class ComponentRegistry;
class VirtualFileSystem;

/// Number of physics layers in PhysicsSettings (kMaxPhysicsLayers of the physics library).
inline constexpr u32 kProjectPhysicsLayers = 16;

/// Number of audio buses in AudioSettings (kAudioBusCount of the audio library).
inline constexpr u32 kProjectAudioBuses = 5;

/// Physics of the game (`settings:/physics.json`, type "illusion.PhysicsSettings").
struct PhysicsSettings
{
    Vec3 gravity{0.0f, -9.81f, 0.0f}; ///< Gravity in m/s².
    f64 stepSeconds = 1.0 / 60.0;     ///< Fixed simulation step in seconds.
    u32 maxStepsPerUpdate = 4;        ///< Steps per frame at most; longer frames slow the simulation down.
    /// Names of the collision layers, for editors (Collider::layer and RigidBody::layer are indices).
    std::array<std::string, kProjectPhysicsLayers> layerNames{"Default"};
    /// Bit b of entry a: layers a and b may collide. Layers collide only when both entries agree, so the
    /// matrix acts as if symmetric. Every layer collides with every layer by default.
    std::array<u32, kProjectPhysicsLayers> collisionMatrix = [] {
        std::array<u32, kProjectPhysicsLayers> all{};
        all.fill((1u << kProjectPhysicsLayers) - 1u);
        return all;
    }();
    /// Names of the surface types (SurfaceType.hpp), for editors: Collider::surface, materials and Footsteps
    /// name one of them.
    std::vector<std::string> surfaceTypes{"concrete", "dirt", "grass", "metal", "wood", "water", "flesh"};
};

/// Audio of the game (`settings:/audio.json`, type "illusion.AudioSettings").
struct AudioSettings
{
    f32 masterVolume = 1.0f; ///< Linear gain of the whole mix.
    /// Linear gain per bus, in AudioBus order: Sfx, Music, Ambience, Dialogue, Ui.
    std::array<f32, kProjectAudioBuses> busVolumes{1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    /// Per bus, in AudioBus order: stops while the game is paused (SceneService::setPaused()); Music and Ui
    /// keep playing by default.
    std::array<bool, kProjectAudioBuses> pausableBuses{true, false, true, true, false};
    u32 maxVoices = 128;       ///< Sounds that can play at the same time.
    f32 speedOfSound = 343.3f; ///< In m/s, for the doppler effect.
};

/// Input of the game (`settings:/input.json`, type "illusion.InputSettings").
struct InputSettings
{
    /// The input actions asset (`.input`, InputActionsAsset.hpp) the game starts with; empty for none.
    AssetRef actions{};
    /// Gamepads drive the game even while its window or view does not have the focus.
    bool gamepadsInBackground = false;
};

/// Rendering of the game (`settings:/render.json`, type "illusion.RenderSettings"), applied by the host
/// that presents the game: the player, or the editor's Game view.
struct RenderSettings
{
    bool vsync = true;          ///< Wait for the display's refresh.
    u32 maxFramesPerSecond = 0; ///< Frame rate limit; 0 for none.
    f32 renderScale = 1.0f;     ///< Resolution of the 3D view relative to the window, in [0.25, 2].
    /// Sample counts of the cinematic effects (postQualityOf(), PostProcessSettings::quality).
    RenderQuality quality = RenderQuality::High;
    bool depthOfField = true; ///< Draw the scene's DepthOfField; an option players can turn off.
    bool motionBlur = true;   ///< Draw the scene's MotionBlur; an option players can turn off.
    /// Temporal anti-aliasing (TemporalAntiAliasingSettings): smooth edges of thin geometry, fences and
    /// leaves, and the noise of reflections and ambient occlusion.
    bool temporalAntiAliasing = false;
    bool reflections = true; ///< Screen-space reflections on glossy surfaces (ScreenSpaceReflectionSettings).
    bool contactShadows = true; ///< Contact shadows of the lights that ask for them (ContactShadowSettings).
};

/// The game's window (`settings:/window.json`, type "illusion.WindowSettings"), applied by the player; the
/// editor's Game view ignores it.
struct WindowSettings
{
    u32 width = 1280;                       ///< Width of a Windowed or Fullscreen window, in pixels.
    u32 height = 720;                       ///< Height of a Windowed or Fullscreen window, in pixels.
    WindowMode mode = WindowMode::Windowed; ///< Windowed, Borderless or Fullscreen.
    bool resizable = true;                  ///< The player can resize a Windowed window.
};

/// Saved games of the game (`settings:/save.json`, type "illusion.SaveSettings"; ADR 0058).
struct SaveSettings
{
    bool cloud = true; ///< Mirror slot files to the store's cloud when the store has one.
};

/// Decals spawned at run time (`settings:/decals.json`, type "illusion.DecalSettings"; ADR 0066): the size of
/// the GameSession's DecalPool.
struct DecalSettings
{
    u32 capacity = 1024;       ///< Live spawned decals before the oldest is replaced, 1 to 65536.
    u32 materialCapacity = 64; ///< Distinct decal materials game code may use, 1 to 1024.
};

/// Scene loading (`settings:/loading.json`, type "illusion.LoadingSettings"; ADR 0068).
struct LoadingSettings
{
    /// While a scene's colliders, navmeshes, behaviour trees and animation graphs load, physics, AI and
    /// navigation do not run (SceneService::isReady()).
    bool holdUntilReady = true;
};

/// Every project settings struct.
struct ProjectSettings
{
    PhysicsSettings physics{}; ///< `settings:/physics.json`.
    AudioSettings audio{};     ///< `settings:/audio.json`.
    InputSettings input{};     ///< `settings:/input.json`.
    RenderSettings render{};   ///< `settings:/render.json`.
    WindowSettings window{};   ///< `settings:/window.json`.
    SaveSettings save{};       ///< `settings:/save.json`.
    DecalSettings decals{};    ///< `settings:/decals.json`.
    LoadingSettings loading{}; ///< `settings:/loading.json`.
};

/// File of PhysicsSettings.
inline constexpr std::string_view kPhysicsSettingsFile = "settings:/physics.json";
/// File of AudioSettings.
inline constexpr std::string_view kAudioSettingsFile = "settings:/audio.json";
/// File of InputSettings.
inline constexpr std::string_view kInputSettingsFile = "settings:/input.json";
/// File of RenderSettings.
inline constexpr std::string_view kRenderSettingsFile = "settings:/render.json";
/// File of WindowSettings.
inline constexpr std::string_view kWindowSettingsFile = "settings:/window.json";
/// Virtual path of the SaveSettings file.
inline constexpr std::string_view kSaveSettingsFile = "settings:/save.json";
/// File of DecalSettings.
inline constexpr std::string_view kDecalSettingsFile = "settings:/decals.json";
/// File of LoadingSettings.
inline constexpr std::string_view kLoadingSettingsFile = "settings:/loading.json";

/// Reflects PhysicsSettings, AudioSettings, InputSettings, RenderSettings, WindowSettings, SaveSettings,
/// DecalSettings, LoadingSettings and UserSettings (UserSettings.hpp) as structs of @p registry (as
/// "illusion.PhysicsSettings", ...), so that settings files and editors can read and write them. Call it at
/// startup, before loadProjectSettings().
void reflectRuntimeStructs(ComponentRegistry& registry);

/// reflectRuntimeStructs() on ComponentRegistry::instance().
void reflectRuntimeStructs();

/// Reads the project settings files that exist on @p files into @p settings; the others keep their values.
/// Fails, starting with the file, on the first file that cannot be read or holds invalid settings
/// (readSettingsFile()); the settings read before it are kept. Needs reflectRuntimeStructs() on
/// ComponentRegistry::instance().
[[nodiscard]] Expected<void, std::string> loadProjectSettings(const VirtualFileSystem& files,
                                                              ProjectSettings& settings);

} // namespace illusion

/// Names of WindowMode values in settings files.
template <>
struct illusion::EnumReflection<illusion::WindowMode>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Windowed", 0},
                                        illusion::EnumValue{"Borderless", 1},
                                        illusion::EnumValue{"Fullscreen", 2}};
};
