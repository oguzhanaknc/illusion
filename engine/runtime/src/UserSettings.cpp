#include <illusion/core/Assert.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/ecs/SettingsFile.hpp>
#include <illusion/ecs/StructRegistry.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/UserSettings.hpp>
#include <illusion/runtime/UserSettingsService.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace illusion
{

static_assert(kProjectAudioBuses == kAudioBusCount, "UserSettings needs one volume per audio bus");

namespace
{

using Changed = Expected<void, SettingsError>;

Changed checkWindowMode(WindowMode mode) noexcept
{
    return static_cast<u32>(mode) <= static_cast<u32>(WindowMode::Fullscreen)
               ? Changed{}
               : unexpected(SettingsError::OutOfRange);
}

Changed checkResolution(u32 width, u32 height) noexcept
{
    return width >= 1 && height >= 1 && width <= kMaxResolutionSetting && height <= kMaxResolutionSetting
               ? Changed{}
               : unexpected(SettingsError::OutOfRange);
}

Changed checkFrameLimit(u32 framesPerSecond) noexcept
{
    return framesPerSecond == 0 || (framesPerSecond >= kMinFrameLimit && framesPerSecond <= kMaxFrameLimit)
               ? Changed{}
               : unexpected(SettingsError::OutOfRange);
}

Changed checkRange(f32 value, f32 low, f32 high) noexcept
{
    if (!std::isfinite(value))
    {
        return unexpected(SettingsError::NotFinite);
    }
    return value >= low && value <= high ? Changed{} : unexpected(SettingsError::OutOfRange);
}

Changed checkQuality(RenderQuality quality) noexcept
{
    return static_cast<u32>(quality) <= static_cast<u32>(RenderQuality::Ultra)
               ? Changed{}
               : unexpected(SettingsError::OutOfRange);
}

} // namespace

UserSettings userSettingsOf(const ProjectSettings& settings) noexcept
{
    UserSettings user;
    user.windowMode = settings.window.mode;
    user.width = settings.window.width;
    user.height = settings.window.height;
    user.vsync = settings.render.vsync;
    user.maxFramesPerSecond = settings.render.maxFramesPerSecond;
    user.renderScale = settings.render.renderScale;
    user.quality = settings.render.quality;
    user.depthOfField = settings.render.depthOfField;
    user.motionBlur = settings.render.motionBlur;
    user.masterVolume = settings.audio.masterVolume;
    user.busVolumes = settings.audio.busVolumes;
    return user;
}

void applyUserSettings(const UserSettings& user, ProjectSettings& settings) noexcept
{
    settings.window.mode = user.windowMode;
    settings.window.width = user.width;
    settings.window.height = user.height;
    settings.render.vsync = user.vsync;
    settings.render.maxFramesPerSecond = user.maxFramesPerSecond;
    settings.render.renderScale = user.renderScale;
    settings.render.quality = user.quality;
    settings.render.depthOfField = user.depthOfField;
    settings.render.motionBlur = user.motionBlur;
    settings.audio.masterVolume = user.masterVolume;
    settings.audio.busVolumes = user.busVolumes;
}

Expected<void, SettingsError> validateUserSettings(const UserSettings& user) noexcept
{
    if (Changed checked = checkWindowMode(user.windowMode); !checked)
    {
        return checked;
    }
    if (Changed checked = checkResolution(user.width, user.height); !checked)
    {
        return checked;
    }
    if (Changed checked = checkFrameLimit(user.maxFramesPerSecond); !checked)
    {
        return checked;
    }
    if (Changed checked = checkRange(user.renderScale, kMinRenderScale, kMaxRenderScale); !checked)
    {
        return checked;
    }
    if (Changed checked = checkQuality(user.quality); !checked)
    {
        return checked;
    }
    if (Changed checked = checkRange(user.masterVolume, 0.0f, kMaxVolumeSetting); !checked)
    {
        return checked;
    }
    for (const f32 volume : user.busVolumes)
    {
        if (Changed checked = checkRange(volume, 0.0f, kMaxVolumeSetting); !checked)
        {
            return checked;
        }
    }
    return {};
}

bool loadUserSettings(const VirtualFileSystem& files, std::string_view path, ProjectSettings& settings)
{
    if (!files.exists(path))
    {
        return false;
    }
    const StructReflection* type =
        ComponentRegistry::instance().structs().reflectionOf(typeHash<UserSettings>());
    ILL_ASSERT(type != nullptr, "UserSettings is not reflected (call reflectRuntimeStructs())");
    std::string text;
    if (const FileError error = files.readText(path, text); error != FileError::None)
    {
        ILL_LOG_WARN("runtime", "{}: cannot read the file ({}); the project's settings are used", path,
                     fileErrorName(error));
        return false;
    }
    UserSettings user = userSettingsOf(settings);
    if (Expected<void, std::string> read = readSettingsFile(*type, text, &user); !read)
    {
        ILL_LOG_WARN("runtime", "{}: {}; the project's settings are used", path, read.error());
        return false;
    }
    if (Changed valid = validateUserSettings(user); !valid)
    {
        ILL_LOG_WARN("runtime", "{}: a value is {}; the project's settings are used", path,
                     settingsErrorName(valid.error()));
        return false;
    }
    applyUserSettings(user, settings);
    ILL_LOG_INFO("runtime", "read the player's settings from {}", path);
    return true;
}

Expected<void, std::string> saveUserSettings(VirtualFileSystem& files, std::string_view path,
                                             const UserSettings& user)
{
    const StructReflection* type =
        ComponentRegistry::instance().structs().reflectionOf(typeHash<UserSettings>());
    if (type == nullptr)
    {
        return unexpected(
            std::format("{}: UserSettings is not reflected (call reflectRuntimeStructs())", path));
    }
    Expected<std::string, std::string> text = writeSettingsFile(*type, &user);
    if (!text)
    {
        return unexpected(std::format("{}: {}", path, text.error()));
    }
    if (const FileError error = files.writeText(path, *text); error != FileError::None)
    {
        return unexpected(std::format("{}: cannot write the file ({})", path, fileErrorName(error)));
    }
    return {};
}

UserSettingsService::UserSettingsService(const UserSettings& defaults, const UserSettings& current)
    : m_defaults(defaults)
    , m_settings(current)
    , m_resolutions(kCommonResolutions.begin(), kCommonResolutions.end())
{
}

UserSettingsService::~UserSettingsService() = default;

WindowMode UserSettingsService::windowMode() const
{
    return m_settings.windowMode;
}

Expected<void, SettingsError> UserSettingsService::setWindowMode(WindowMode mode)
{
    if (Changed checked = checkWindowMode(mode); !checked)
    {
        return checked;
    }
    UserSettings next = m_settings;
    next.windowMode = mode;
    replace(next);
    return {};
}

DisplayResolution UserSettingsService::resolution() const
{
    return {m_settings.width, m_settings.height};
}

Expected<void, SettingsError> UserSettingsService::setResolution(DisplayResolution resolution)
{
    if (Changed checked = checkResolution(resolution.width, resolution.height); !checked)
    {
        return checked;
    }
    UserSettings next = m_settings;
    next.width = resolution.width;
    next.height = resolution.height;
    replace(next);
    return {};
}

u32 UserSettingsService::resolutions(std::span<DisplayResolution> resolutions) const
{
    const usize count = std::min(resolutions.size(), m_resolutions.size());
    std::copy_n(m_resolutions.begin(), count, resolutions.begin());
    return static_cast<u32>(m_resolutions.size());
}

bool UserSettingsService::vsync() const
{
    return m_settings.vsync;
}

void UserSettingsService::setVsync(bool vsync)
{
    UserSettings next = m_settings;
    next.vsync = vsync;
    replace(next);
}

u32 UserSettingsService::frameLimit() const
{
    return m_settings.maxFramesPerSecond;
}

Expected<void, SettingsError> UserSettingsService::setFrameLimit(u32 framesPerSecond)
{
    if (Changed checked = checkFrameLimit(framesPerSecond); !checked)
    {
        return checked;
    }
    UserSettings next = m_settings;
    next.maxFramesPerSecond = framesPerSecond;
    replace(next);
    return {};
}

f32 UserSettingsService::renderScale() const
{
    return m_settings.renderScale;
}

Expected<void, SettingsError> UserSettingsService::setRenderScale(f32 scale)
{
    if (Changed checked = checkRange(scale, kMinRenderScale, kMaxRenderScale); !checked)
    {
        return checked;
    }
    UserSettings next = m_settings;
    next.renderScale = scale;
    replace(next);
    return {};
}

RenderQuality UserSettingsService::quality() const
{
    return m_settings.quality;
}

Expected<void, SettingsError> UserSettingsService::setQuality(RenderQuality quality)
{
    if (Changed checked = checkQuality(quality); !checked)
    {
        return checked;
    }
    UserSettings next = m_settings;
    next.quality = quality;
    replace(next);
    return {};
}

bool UserSettingsService::depthOfField() const
{
    return m_settings.depthOfField;
}

void UserSettingsService::setDepthOfField(bool enabled)
{
    UserSettings next = m_settings;
    next.depthOfField = enabled;
    replace(next);
}

bool UserSettingsService::motionBlur() const
{
    return m_settings.motionBlur;
}

void UserSettingsService::setMotionBlur(bool enabled)
{
    UserSettings next = m_settings;
    next.motionBlur = enabled;
    replace(next);
}

f32 UserSettingsService::masterVolume() const
{
    return m_settings.masterVolume;
}

Expected<void, SettingsError> UserSettingsService::setMasterVolume(f32 volume)
{
    if (Changed checked = checkRange(volume, 0.0f, kMaxVolumeSetting); !checked)
    {
        return checked;
    }
    UserSettings next = m_settings;
    next.masterVolume = volume;
    replace(next);
    return {};
}

f32 UserSettingsService::busVolume(AudioBus bus) const
{
    const u32 index = static_cast<u32>(bus);
    return index < kProjectAudioBuses ? m_settings.busVolumes[index] : 0.0f;
}

Expected<void, SettingsError> UserSettingsService::setBusVolume(AudioBus bus, f32 volume)
{
    const u32 index = static_cast<u32>(bus);
    if (index >= kProjectAudioBuses)
    {
        return unexpected(SettingsError::OutOfRange);
    }
    if (Changed checked = checkRange(volume, 0.0f, kMaxVolumeSetting); !checked)
    {
        return checked;
    }
    UserSettings next = m_settings;
    next.busVolumes[index] = volume;
    replace(next);
    return {};
}

void UserSettingsService::restoreDefaults()
{
    replace(m_defaults);
}

void UserSettingsService::setResolutions(std::span<const DisplayResolution> resolutions)
{
    m_resolutions.assign(resolutions.begin(), resolutions.end());
}

const UserSettings& UserSettingsService::settings() const noexcept
{
    return m_settings;
}

const UserSettings& UserSettingsService::defaults() const noexcept
{
    return m_defaults;
}

u64 UserSettingsService::version() const noexcept
{
    return m_version;
}

void UserSettingsService::replace(const UserSettings& settings) noexcept
{
    if (!(settings == m_settings))
    {
        m_settings = settings;
        ++m_version;
    }
}

} // namespace illusion
