#pragma once

/// @file
/// UserSettingsService: the host's SettingsService over a UserSettings value. Modules change the value; the
/// host applies it when version() changes (GameSession does the volumes, the player the window and renderer)
/// and saves it.

#include <illusion/core/Base.hpp>
#include <illusion/runtime/SettingsService.hpp>
#include <illusion/runtime/UserSettings.hpp>

#include <array>
#include <span>
#include <vector>

namespace illusion
{

/// The resolutions UserSettingsService lists until the host gives the display's (Play mode keeps them).
inline constexpr std::array<DisplayResolution, 5> kCommonResolutions{{
    {1280, 720},
    {1600, 900},
    {1920, 1080},
    {2560, 1440},
    {3840, 2160},
}};

/// SettingsService over a UserSettings value that the host reads (settings()) when version() changes.
class UserSettingsService final : public SettingsService
{
public:
    /// Starts with @p current; restoreDefaults() returns to @p defaults.
    UserSettingsService(const UserSettings& defaults, const UserSettings& current);
    /// Destroys the service.
    ~UserSettingsService() override;

    [[nodiscard]] WindowMode windowMode() const override;
    Expected<void, SettingsError> setWindowMode(WindowMode mode) override;
    [[nodiscard]] DisplayResolution resolution() const override;
    Expected<void, SettingsError> setResolution(DisplayResolution resolution) override;
    u32 resolutions(std::span<DisplayResolution> resolutions) const override;
    [[nodiscard]] bool vsync() const override;
    void setVsync(bool vsync) override;
    [[nodiscard]] u32 frameLimit() const override;
    Expected<void, SettingsError> setFrameLimit(u32 framesPerSecond) override;
    [[nodiscard]] f32 renderScale() const override;
    Expected<void, SettingsError> setRenderScale(f32 scale) override;
    [[nodiscard]] RenderQuality quality() const override;
    Expected<void, SettingsError> setQuality(RenderQuality quality) override;
    [[nodiscard]] bool depthOfField() const override;
    void setDepthOfField(bool enabled) override;
    [[nodiscard]] bool motionBlur() const override;
    void setMotionBlur(bool enabled) override;
    [[nodiscard]] f32 masterVolume() const override;
    Expected<void, SettingsError> setMasterVolume(f32 volume) override;
    [[nodiscard]] f32 busVolume(AudioBus bus) const override;
    Expected<void, SettingsError> setBusVolume(AudioBus bus, f32 volume) override;
    void restoreDefaults() override;

    /// Replaces the list of resolutions() with @p resolutions (the display's,
    /// Platform::displayResolutions()).
    void setResolutions(std::span<const DisplayResolution> resolutions);
    /// The current values.
    [[nodiscard]] const UserSettings& settings() const noexcept;
    /// The values restoreDefaults() returns to.
    [[nodiscard]] const UserSettings& defaults() const noexcept;
    /// Counts the changes: one more after every call that changed a value.
    [[nodiscard]] u64 version() const noexcept;

private:
    void replace(const UserSettings& settings) noexcept;

    UserSettings m_defaults;
    UserSettings m_settings;
    std::vector<DisplayResolution> m_resolutions;
    u64 m_version = 0;
};

} // namespace illusion
