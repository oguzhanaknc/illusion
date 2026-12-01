// Runtime settings (ADR 0068): a module changes them through SettingsService, the session takes them at the
// next update, the host saves them to the user settings file, and the next start reads them over the
// project's settings.

#include "TestSupport.hpp"

#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/modules/ModuleHost.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/ProjectSettings.hpp>
#include <illusion/runtime/SettingsService.hpp>
#include <illusion/runtime/UserSettings.hpp>
#include <illusion/runtime/UserSettingsService.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace illusion;

namespace
{

constexpr f64 kStep = 1.0 / 60.0;

// What the settings module does in its next update, and what it read.
struct SettingsLog
{
    bool change = false;  // set every setting to the values of the test
    bool restore = false; // restoreDefaults()
    u32 refused = 0;      // setters that returned an error
    f32 renderScale = 0.0f;
};

SettingsLog g_settings;

bool loadSettingsModule(ModuleContext&)
{
    return true;
}

void updateSettingsModule(ModuleContext& context, f64)
{
    SettingsService* settings = context.service<SettingsService>();
    if (settings == nullptr)
    {
        return;
    }
    if (g_settings.change)
    {
        g_settings.change = false;
        const auto refused = [](const Expected<void, SettingsError>& result) {
            return result ? 0u : 1u;
        };
        g_settings.refused += refused(settings->setWindowMode(WindowMode::Borderless));
        g_settings.refused += refused(settings->setResolution({1600, 900}));
        settings->setVsync(false);
        g_settings.refused += refused(settings->setFrameLimit(90));
        g_settings.refused += refused(settings->setRenderScale(0.75f));
        g_settings.refused += refused(settings->setQuality(RenderQuality::Ultra));
        settings->setDepthOfField(false);
        settings->setMotionBlur(false);
        g_settings.refused += refused(settings->setMasterVolume(0.5f));
        g_settings.refused += refused(settings->setBusVolume(AudioBus::Music, 0.25f));
        g_settings.refused += refused(settings->setRenderScale(9.0f)); // refused, keeps 0.75
    }
    if (g_settings.restore)
    {
        g_settings.restore = false;
        settings->restoreDefaults();
    }
    g_settings.renderScale = settings->renderScale();
}

constexpr ModuleApi kSettingsModule =
    makeModuleApi("settings_test", "1.0.0", {.load = &loadSettingsModule, .update = &updateSettingsModule});

// A started session with the settings module on a `user` mount in a temporary directory.
struct SettingsFixture
{
    explicit SettingsFixture(const ProjectSettings& settings = {},
                             std::optional<UserSettings> defaults = std::nullopt)
    {
        reflectCoreComponents();
        reflectPhysicsComponents();
        reflectAudioComponents();
        reflectRuntimeStructs();
        g_settings = {};
        REQUIRE(files.mount("user", directory.path, MountAccess::ReadWrite) == FileError::None);
        REQUIRE_FALSE(modules.add(kSettingsModule));
        GameSessionDesc desc;
        desc.jobs = &jobs;
        desc.files = &files;
        desc.modules = &modules;
        desc.settings = settings;
        desc.settingsDefaults = defaults;
        desc.audioOutput = AudioOutput::Offline;
        desc.fixedStep = true;
        auto created = GameSession::create(desc);
        REQUIRE(created.hasValue());
        session = std::move(*created);
        session->start();
    }

    test::TempDirectory directory;
    VirtualFileSystem files;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    ModuleHost modules{jobs};
    std::unique_ptr<GameSession> session;
};

// The project settings of the tests: not the defaults, so that the user file visibly overrides them.
ProjectSettings projectSettings()
{
    ProjectSettings settings;
    settings.window.width = 1024;
    settings.window.height = 576;
    settings.render.renderScale = 1.25f;
    settings.render.quality = RenderQuality::Medium;
    settings.audio.masterVolume = 0.8f;
    return settings;
}

// Collects the warnings logged while it lives.
struct WarningLog
{
    WarningLog() { Logger::instance().addSink(sink); }
    ~WarningLog() { Logger::instance().removeSink(sink.get()); }

    [[nodiscard]] bool has(std::string_view text) const
    {
        const std::vector<MemorySink::Entry> entries = sink->entries();
        return std::ranges::any_of(entries, [&](const MemorySink::Entry& entry) {
            return entry.level == LogLevel::Warn && entry.text.find(text) != std::string::npos;
        });
    }

    std::shared_ptr<MemorySink> sink = std::make_shared<MemorySink>(64);
};

} // namespace

TEST_CASE("a module's settings change reaches the session's settings and audio at the next update")
{
    SettingsFixture f(projectSettings());
    UserSettingsService& service = f.session->userSettings();
    CHECK(service.settings() == userSettingsOf(projectSettings()));
    CHECK(f.session->audio().masterVolume() == 0.8f);

    g_settings.change = true;
    f.session->update(kStep);
    CHECK(g_settings.refused == 1);
    CHECK(g_settings.renderScale == 0.75f);
    // The update the module changed them in still runs on the old values.
    CHECK(f.session->settings().render.renderScale == 1.25f);
    CHECK(f.session->audio().masterVolume() == 0.8f);

    f.session->update(kStep);
    const ProjectSettings& now = f.session->settings();
    CHECK(now.window.mode == WindowMode::Borderless);
    CHECK(now.window.width == 1600);
    CHECK(now.window.height == 900);
    CHECK_FALSE(now.render.vsync);
    CHECK(now.render.maxFramesPerSecond == 90);
    CHECK(now.render.renderScale == 0.75f);
    CHECK(now.render.quality == RenderQuality::Ultra);
    CHECK_FALSE(now.render.depthOfField);
    CHECK_FALSE(now.render.motionBlur);
    CHECK(now.audio.masterVolume == 0.5f);
    CHECK(now.audio.busVolumes[static_cast<usize>(AudioBus::Music)] == 0.25f);
    CHECK(f.session->audio().masterVolume() == 0.5f);
    CHECK(f.session->audio().busVolume(AudioBus::Music) == 0.25f);
    // What the user cannot change stays the project's.
    CHECK(now.window.resizable == projectSettings().window.resizable);
    CHECK(now.physics.stepSeconds == projectSettings().physics.stepSeconds);

    // Without a user file the defaults are the project's values.
    g_settings.restore = true;
    f.session->update(kStep);
    f.session->update(kStep);
    CHECK(f.session->userSettings().settings() == userSettingsOf(projectSettings()));
    CHECK(f.session->settings().render.renderScale == 1.25f);
    CHECK(f.session->audio().masterVolume() == 0.8f);
}

TEST_CASE("settings a module changed are saved and the next start reads them over the project's")
{
    const ProjectSettings project = projectSettings();
    UserSettings saved;
    {
        SettingsFixture f(project);
        g_settings.change = true;
        f.session->update(kStep);
        saved = f.session->userSettings().settings();
        REQUIRE(saveUserSettings(f.files, kUserSettingsFile, saved));

        // The next start: the project's settings, then the user file over them.
        ProjectSettings next = project;
        CHECK(loadUserSettings(f.files, kUserSettingsFile, next));
        CHECK(userSettingsOf(next) == saved);
        CHECK(next.window.resizable == project.window.resizable);
        CHECK(next.physics.gravity == project.physics.gravity);

        SettingsFixture restarted(next, userSettingsOf(project));
        CHECK(restarted.session->userSettings().settings() == saved);
        CHECK(restarted.session->settings().render.renderScale == 0.75f);
        CHECK(restarted.session->audio().masterVolume() == 0.5f);
        CHECK(restarted.session->audio().busVolume(AudioBus::Music) == 0.25f);
        // restoreDefaults() goes back to the project's values, not to the saved ones.
        g_settings.restore = true;
        restarted.session->update(kStep);
        CHECK(restarted.session->userSettings().settings() == userSettingsOf(project));
    }
    CHECK(saved.renderScale == 0.75f);
}

TEST_CASE("a user settings file lacking fields keeps the project's values for them")
{
    reflectRuntimeStructs();
    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("user", directory.path, MountAccess::ReadWrite) == FileError::None);
    REQUIRE(
        files.writeText(kUserSettingsFile, R"({"format": "illusion.settings", "type": "illusion.UserSettings",
"version": 1, "value": {"renderScale": 0.5}})") == FileError::None);
    ProjectSettings settings = projectSettings();
    CHECK(loadUserSettings(files, kUserSettingsFile, settings));
    CHECK(settings.render.renderScale == 0.5f);
    CHECK(settings.render.quality == RenderQuality::Medium);
    CHECK(settings.window.width == 1024);
    CHECK(settings.audio.masterVolume == 0.8f);
}

TEST_CASE("a missing, corrupt or invalid user settings file leaves the project's settings with a log line")
{
    reflectRuntimeStructs();
    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("user", directory.path, MountAccess::ReadWrite) == FileError::None);
    const ProjectSettings project = projectSettings();

    SUBCASE("missing: silently")
    {
        WarningLog log;
        ProjectSettings settings = project;
        CHECK_FALSE(loadUserSettings(files, kUserSettingsFile, settings));
        CHECK(userSettingsOf(settings) == userSettingsOf(project));
        CHECK_FALSE(log.has("settings.json"));
    }
    SUBCASE("not JSON")
    {
        REQUIRE(files.writeText(kUserSettingsFile, "{ not json") == FileError::None);
        WarningLog log;
        ProjectSettings settings = project;
        CHECK_FALSE(loadUserSettings(files, kUserSettingsFile, settings));
        CHECK(userSettingsOf(settings) == userSettingsOf(project));
        CHECK(log.has("user:/settings.json"));
        CHECK(log.has("the project's settings are used"));
    }
    SUBCASE("a value out of range")
    {
        REQUIRE(files.writeText(kUserSettingsFile,
                                R"({"format": "illusion.settings", "type": "illusion.UserSettings",
"version": 1, "value": {"renderScale": 0.75, "maxFramesPerSecond": 5}})") == FileError::None);
        WarningLog log;
        ProjectSettings settings = project;
        CHECK_FALSE(loadUserSettings(files, kUserSettingsFile, settings));
        CHECK(userSettingsOf(settings) == userSettingsOf(project));
        CHECK(log.has("the project's settings are used"));
    }
    SUBCASE("another settings type")
    {
        REQUIRE(files.writeText(kUserSettingsFile,
                                R"({"format": "illusion.settings", "type": "illusion.AudioSettings",
"version": 1, "value": {}})") == FileError::None);
        WarningLog log;
        ProjectSettings settings = project;
        CHECK_FALSE(loadUserSettings(files, kUserSettingsFile, settings));
        CHECK(userSettingsOf(settings) == userSettingsOf(project));
        CHECK(log.has("user:/settings.json"));
    }
}

TEST_CASE("validateUserSettings refuses what SettingsService refuses")
{
    CHECK(validateUserSettings(UserSettings{}));
    UserSettings user;
    user.renderScale = 3.0f;
    CHECK(validateUserSettings(user).error() == SettingsError::OutOfRange);
    user = {};
    user.busVolumes[4] = std::numeric_limits<f32>::quiet_NaN();
    CHECK(validateUserSettings(user).error() == SettingsError::NotFinite);
    user = {};
    user.width = 0;
    CHECK(validateUserSettings(user).error() == SettingsError::OutOfRange);
    user = {};
    user.maxFramesPerSecond = kMaxFrameLimit;
    CHECK(validateUserSettings(user));
}
