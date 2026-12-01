#pragma once

/// @file
/// The settings part of the scripting API (ADR 0068): the options a game's settings menu offers (window
/// mode, resolution, vsync, frame limit, render scale, quality and post effects, volumes), changed while the
/// game runs. The host applies a change at the start of the next frame, and the player saves it to
/// `user:/settings.json`, which overrides the project's settings at the next start.
///
/// @code
/// if (illusion::SettingsService* settings = context.service<illusion::SettingsService>())
/// {
///     std::array<illusion::DisplayResolution, 32> sizes;
///     const illusion::u32 count = settings->resolutions(sizes); // the first min(count, 32) are set
///     if (count > 0)
///     {
///         static_cast<void>(settings->setResolution(sizes[std::min(count, 32u) - 1]));
///     }
///     if (auto changed = settings->setRenderScale(0.75f); !changed)
///     {
///         ILL_LOG_WARN("menu", "{}", illusion::settingsErrorName(changed.error()));
///     }
///     static_cast<void>(settings->setBusVolume(illusion::AudioBus::Music, 0.5f));
/// }
/// @endcode

#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/core/WindowMode.hpp>
#include <illusion/render/CinematicEffects.hpp>

#include <span>
#include <string_view>

namespace illusion
{

/// Largest width and height of SettingsService::setResolution(), in pixels.
inline constexpr u32 kMaxResolutionSetting = 16384;
/// Lowest frame limit of SettingsService::setFrameLimit() other than 0 (no limit).
inline constexpr u32 kMinFrameLimit = 10;
/// Highest frame limit of SettingsService::setFrameLimit().
inline constexpr u32 kMaxFrameLimit = 1000;
/// Lowest render scale of SettingsService::setRenderScale().
inline constexpr f32 kMinRenderScale = 0.25f;
/// Highest render scale of SettingsService::setRenderScale().
inline constexpr f32 kMaxRenderScale = 2.0f;
/// Highest linear volume of SettingsService::setMasterVolume() and setBusVolume().
inline constexpr f32 kMaxVolumeSetting = 2.0f;

/// Why a SettingsService change was refused; the setting keeps its value.
/// @ingroup scripting_api
enum class SettingsError : u8
{
    OutOfRange, ///< The value is outside the documented range, or not a value of its enum.
    NotFinite,  ///< A number is NaN or infinite.
};

/// Stable name of @p error, e.g. "OutOfRange".
/// @ingroup scripting_api
[[nodiscard]] constexpr std::string_view settingsErrorName(SettingsError error) noexcept
{
    switch (error)
    {
    case SettingsError::OutOfRange:
        return "OutOfRange";
    case SettingsError::NotFinite:
        return "NotFinite";
    }
    return "Unknown";
}

/// A window or display size in pixels.
/// @ingroup scripting_api
struct DisplayResolution
{
    u32 width = 0;  ///< Width in pixels.
    u32 height = 0; ///< Height in pixels.

    /// Equal when both sizes are.
    friend constexpr bool operator==(const DisplayResolution&, const DisplayResolution&) noexcept = default;
};

/// The game's runtime settings, implemented by the host (UserSettingsService, owned by GameSession) and found
/// by modules with `context.service<SettingsService>()`. A getter returns the value last set, whether or not
/// the host applied it yet. A change applies at the start of the next frame: the player applies everything
/// and saves the settings to `user:/settings.json`; the editor's Play mode applies the render scale, quality,
/// post effects and volumes, records the window settings without resizing the editor and saves nothing.
/// Setting a value it already has changes nothing. Adding a function changes the module API version.
/// @ingroup scripting_api
class SettingsService : NonCopyable
{
public:
    /// How the game's window covers the screen.
    [[nodiscard]] virtual WindowMode windowMode() const = 0;
    /// Sets how the game's window covers the screen.
    virtual Expected<void, SettingsError> setWindowMode(WindowMode mode) = 0;
    /// Size of a Windowed window, and the video mode of a Fullscreen one.
    [[nodiscard]] virtual DisplayResolution resolution() const = 0;
    /// Sets the size of a Windowed window and the video mode of a Fullscreen one (the display's closest);
    /// each size from 1 to kMaxResolutionSetting. Borderless windows keep the monitor's size.
    virtual Expected<void, SettingsError> setResolution(DisplayResolution resolution) = 0;
    /// Writes the primary display's resolutions into @p resolutions, the smallest width first (as many as
    /// fit), and returns how many there are. Play mode lists common 16:9 sizes.
    virtual u32 resolutions(std::span<DisplayResolution> resolutions) const = 0;

    /// True if presenting waits for the display's refresh.
    [[nodiscard]] virtual bool vsync() const = 0;
    /// Turns waiting for the display's refresh on or off.
    virtual void setVsync(bool vsync) = 0;
    /// Frames per second at most; 0 for no limit.
    [[nodiscard]] virtual u32 frameLimit() const = 0;
    /// Sets the frames per second at most: 0 for no limit, or kMinFrameLimit to kMaxFrameLimit.
    virtual Expected<void, SettingsError> setFrameLimit(u32 framesPerSecond) = 0;

    /// Resolution of the 3D view relative to the window.
    [[nodiscard]] virtual f32 renderScale() const = 0;
    /// Sets the resolution of the 3D view relative to the window, kMinRenderScale to kMaxRenderScale.
    virtual Expected<void, SettingsError> setRenderScale(f32 scale) = 0;
    /// Sample counts of depth of field, motion blur and lens flares.
    [[nodiscard]] virtual RenderQuality quality() const = 0;
    /// Sets the sample counts of depth of field, motion blur and lens flares.
    virtual Expected<void, SettingsError> setQuality(RenderQuality quality) = 0;
    /// True if the scene's DepthOfField is drawn.
    [[nodiscard]] virtual bool depthOfField() const = 0;
    /// Draws the scene's DepthOfField, or leaves every surface sharp.
    virtual void setDepthOfField(bool enabled) = 0;
    /// True if the scene's MotionBlur is drawn.
    [[nodiscard]] virtual bool motionBlur() const = 0;
    /// Draws the scene's MotionBlur, or none.
    virtual void setMotionBlur(bool enabled) = 0;

    /// Linear gain of the whole mix.
    [[nodiscard]] virtual f32 masterVolume() const = 0;
    /// Sets the linear gain of the whole mix, 0 to kMaxVolumeSetting.
    virtual Expected<void, SettingsError> setMasterVolume(f32 volume) = 0;
    /// Linear gain of @p bus; 0 for a value that is not an AudioBus.
    [[nodiscard]] virtual f32 busVolume(AudioBus bus) const = 0;
    /// Sets the linear gain of @p bus, 0 to kMaxVolumeSetting.
    virtual Expected<void, SettingsError> setBusVolume(AudioBus bus, f32 volume) = 0;

    /// Gives every setting the project's value back (the `settings:` files, without the saved user values).
    virtual void restoreDefaults() = 0;

protected:
    /// Only implementations construct a SettingsService.
    SettingsService() = default;
    /// Only implementations destroy a SettingsService.
    virtual ~SettingsService() = default;
};

} // namespace illusion
