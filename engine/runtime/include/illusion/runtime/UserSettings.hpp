#pragma once

/// @file
/// The settings a player changes in the game (SettingsService), saved in `user:/settings.json` (type
/// "illusion.UserSettings") over the project's `settings:` values. The player reads the file at the start:
/// one that is missing, cannot be read or holds invalid values leaves the project's values (with a log line).
///
/// @code
/// illusion::ProjectSettings settings;
/// static_cast<void>(illusion::loadProjectSettings(files, settings));
/// const illusion::UserSettings defaults = illusion::userSettingsOf(settings);
/// illusion::loadUserSettings(files, illusion::kUserSettingsFile, settings);
/// // later, after a change through SettingsService:
/// const illusion::UserSettings& changed = session.userSettings().settings();
/// static_cast<void>(illusion::saveUserSettings(files, illusion::kUserSettingsFile, changed));
/// @endcode

#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/core/WindowMode.hpp>
#include <illusion/render/CinematicEffects.hpp>
#include <illusion/runtime/ProjectSettings.hpp>
#include <illusion/runtime/SettingsService.hpp>

#include <array>
#include <string>
#include <string_view>

namespace illusion
{

class VirtualFileSystem;

/// File of UserSettings in the player.
inline constexpr std::string_view kUserSettingsFile = "user:/settings.json";

/// The values of SettingsService: parts of WindowSettings, RenderSettings and AudioSettings.
struct UserSettings
{
    WindowMode windowMode = WindowMode::Windowed; ///< WindowSettings::mode.
    u32 width = 1280;                             ///< WindowSettings::width, in pixels.
    u32 height = 720;                             ///< WindowSettings::height, in pixels.
    bool vsync = true;                            ///< RenderSettings::vsync.
    u32 maxFramesPerSecond = 0;                   ///< RenderSettings::maxFramesPerSecond; 0 for none.
    f32 renderScale = 1.0f;                       ///< RenderSettings::renderScale.
    RenderQuality quality = RenderQuality::High;  ///< RenderSettings::quality.
    bool depthOfField = true;                     ///< RenderSettings::depthOfField.
    bool motionBlur = true;                       ///< RenderSettings::motionBlur.
    f32 masterVolume = 1.0f;                      ///< AudioSettings::masterVolume.
    /// AudioSettings::busVolumes, in AudioBus order.
    std::array<f32, kProjectAudioBuses> busVolumes{1.0f, 1.0f, 1.0f, 1.0f, 1.0f};

    /// Equal when every value is.
    bool operator==(const UserSettings&) const = default;
};

/// The user settings @p settings hold.
[[nodiscard]] UserSettings userSettingsOf(const ProjectSettings& settings) noexcept;

/// Writes @p user into the fields of @p settings it comes from.
void applyUserSettings(const UserSettings& user, ProjectSettings& settings) noexcept;

/// The first value of @p user that SettingsService would refuse, with why.
[[nodiscard]] Expected<void, SettingsError> validateUserSettings(const UserSettings& user) noexcept;

/// Reads the user settings file @p path of @p files over @p settings. Returns false and leaves @p settings
/// as they are when the file is missing (silently), cannot be read, is not a valid settings file or holds a
/// value validateUserSettings() refuses (each with a warning naming the file). Fields the file lacks keep the
/// values of @p settings. Needs reflectRuntimeStructs() on ComponentRegistry::instance().
bool loadUserSettings(const VirtualFileSystem& files, std::string_view path, ProjectSettings& settings);

/// Writes @p user as the settings file @p path of @p files; fails, saying why.
[[nodiscard]] Expected<void, std::string> saveUserSettings(VirtualFileSystem& files, std::string_view path,
                                                           const UserSettings& user);

} // namespace illusion
