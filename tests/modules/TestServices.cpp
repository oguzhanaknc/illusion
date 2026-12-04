// The host adapters behind the scripting API: each forwards to its engine library (ADR 0041).

#include "TestSupport.hpp"
#include "physics/PhysicsTestSupport.hpp"

#include <illusion/audio/AudioWorldService.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Prefab.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/input/InputActionsService.hpp>
#include <illusion/physics/PhysicsWorldService.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>
#include <illusion/runtime/UserSettingsService.hpp>

#include <doctest/doctest.h>

#include <array>
#include <limits>
#include <optional>
#include <vector>

using namespace illusion;

TEST_CASE("PhysicsWorldService forwards to its PhysicsWorld")
{
    JobSystem jobs{JobSystemDesc{2, 256}};
    World world;
    PhysicsWorld physics(world, jobs);
    PhysicsWorldService service(physics);
    PhysicsService& api = service;
    CHECK(&service.physics() == &physics);

    api.setGravity(Vec3(0.0f, -1.0f, 0.0f));
    CHECK(physics.gravity() == Vec3(0.0f, -1.0f, 0.0f));
    api.setLayersCollide(1, 2, false);
    CHECK_FALSE(physics.layersCollide(1, 2));
    CHECK_FALSE(api.layersCollide(1, 2));

    const std::array<Vec3, 3> points{Vec3(0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f)};
    const std::array<u32, 3> indices{0, 1, 2};
    const PhysicsMeshHandle mesh = api.createMesh(points, indices);
    CHECK(physics.isMeshValid(mesh));
    api.destroyMesh(mesh);
    CHECK_FALSE(api.isMeshValid(mesh));

    const Entity ground = test::createGround(world);
    const Entity a =
        world.create(test::at(Vec3(0.0f, 2.0f, 0.0f)), test::body(MotionType::Dynamic), test::sphere(0.5f));
    const Entity b =
        world.create(test::at(Vec3(3.0f, 2.0f, 0.0f)), test::body(MotionType::Dynamic), test::sphere(0.5f));
    physics.update(test::kStep);
    api.setLinearVelocity(a, Vec3(1.0f, 0.0f, 0.0f));
    CHECK(physics.linearVelocity(a) == Vec3(1.0f, 0.0f, 0.0f));
    CHECK(api.mass(a) == doctest::Approx(physics.mass(a)));

    const std::optional<RaycastHit> hit =
        api.raycast(Vec3(0.0f, 10.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), 20.0f, 0xFFFFFFFFu, kNullEntity);
    REQUIRE(hit);
    CHECK(hit->entity == a);

    // overlap() writes as many entities as fit and reports how many there are.
    Collider all = test::box(Vec3(10.0f));
    std::array<Entity, 1> one{};
    CHECK(api.overlap(all, Vec3(0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), one, 0xFFFFFFFFu, kNullEntity) == 3);
    CHECK((one[0] == a || one[0] == b || one[0] == ground));
    std::array<Entity, 4> four{};
    CHECK(api.overlap(all, Vec3(0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), four, 0xFFFFFFFFu, ground) == 2);
}

TEST_CASE("AudioWorldService forwards to its AudioWorld")
{
    VirtualFileSystem files;
    World world;
    AudioWorldDesc desc;
    desc.output = AudioOutput::Offline;
    desc.maxVoices = 4;
    AudioWorld audio(world, files, desc);
    AudioWorldService service(audio);
    AudioService& api = service;
    CHECK(&service.audio() == &audio);

    const std::vector<f32> samples(480, 0.25f);
    const AudioClipHandle clip = api.createClip(samples, 1, audio.sampleRate());
    CHECK(api.clipState(clip) == AssetState::Ready);
    REQUIRE(api.clipInfo(clip));
    CHECK(api.clipInfo(clip)->channels == 1);
    AudioPlayParams params;
    params.loop = true;
    const AudioVoiceHandle voice = api.playOneShot(clip, params);
    CHECK(api.isVoicePlaying(voice));
    api.stopVoice(voice);
    CHECK_FALSE(audio.isPlaying(voice));

    api.setMasterVolume(0.5f);
    CHECK(audio.masterVolume() == 0.5f);
    api.setBusPaused(AudioBus::Music, true);
    CHECK(api.isBusPaused(AudioBus::Music));
    AudioReverbSettings reverb;
    reverb.roomSize = 0.75f;
    api.setReverb(reverb);
    CHECK(api.reverb().roomSize == 0.75f);
    api.unloadClip(clip);
    CHECK(api.clipState(clip) == AssetState::Failed);
    CHECK(api.loadClip("missing:/clip.wav", AudioClipMode::Decode).valid() == false);

    const Entity snapshot = world.create(MixerSnapshot{});
    CHECK(api.blendSnapshot(snapshot, 1.0f, 0.0f));
    CHECK(world.get<MixerSnapshot>(snapshot).weight == 1.0f);
    audio.update(0.0);
    CHECK(api.snapshotWeight(snapshot) == 1.0f);
    CHECK_FALSE(api.blendSnapshot(kNullEntity, 1.0f, 0.0f));
    CHECK_FALSE(api.playMusic(snapshot, "", 0.0f)); // no MusicTrack
    api.stopMusic(0.0f);
    CHECK(api.music().track.isNull());
}

TEST_CASE("InputActionsService adds actions once and forwards rebinding and state")
{
    InputActions actions;
    InputActionsService service(actions);
    InputService& api = service;
    CHECK(&service.actions() == &actions);

    const std::optional<ActionId> jump = api.addAction("Jump", ActionType::Button);
    REQUIRE(jump);
    CHECK(api.addAction("Jump", ActionType::Button) == jump); // existing action of the same type
    CHECK_FALSE(api.addAction("Jump", ActionType::Axis));     // the name is taken by another type
    CHECK(api.actionCount() == 1);
    CHECK(api.findAction("Jump") == jump);
    CHECK(api.actionName(*jump) == "Jump");
    CHECK(api.actionType(*jump) == ActionType::Button);

    const std::array<InputBinding, 1> space{InputBinding::key(Key::Space)};
    api.setBindings(*jump, space);
    REQUIRE(api.bindings(*jump).size() == 1);
    CHECK(api.bindings(*jump)[0] == space[0]);

    InputState keyboard;
    keyboard.setKey(Key::Space, true);
    actions.update(&keyboard, {});
    CHECK(api.isDown(*jump));
    CHECK(api.wasPressed(*jump));
    CHECK_FALSE(api.wasReleased(*jump));
    CHECK(api.value(*jump) == 1.0f);
    CHECK(api.lastDevice() == InputDevice::KeyboardMouse);
}

namespace
{

// A host that applies the cursor capture of an InputActionsService to a window, as the player does.
struct CursorHost
{
    InputActions actions;
    InputActionsService service{actions};
    bool focused = true;
    bool clicked = false;
    bool windowCaptured = false;

    void frame()
    {
        CursorCapture& cursor = service.cursor();
        cursor.setFocused(focused);
        if (clicked)
        {
            cursor.click();
        }
        clicked = false;
        windowCaptured = cursor.captured();
    }
};

} // namespace

TEST_CASE("the cursor is captured while the game asks in gameplay and freed in menus, pause and focus loss")
{
    CursorHost host;
    InputService& game = host.service;
    host.frame();
    CHECK_FALSE(host.windowCaptured); // the main menu: nothing asked
    CHECK_FALSE(game.isCursorCaptured());

    game.setCursorCaptured(true); // gameplay starts
    host.frame();
    CHECK(host.windowCaptured);
    CHECK(game.isCursorCaptured());

    game.setCursorCaptured(false); // the pause menu
    host.frame();
    CHECK_FALSE(host.windowCaptured);
    game.setCursorCaptured(true); // resumed
    host.frame();
    CHECK(host.windowCaptured);

    host.focused = false; // Alt+Tab
    host.frame();
    CHECK_FALSE(host.windowCaptured);
    CHECK_FALSE(game.isCursorCaptured());
    host.focused = true; // back, but the cursor stays free until a click
    host.frame();
    CHECK_FALSE(host.windowCaptured);
    game.setCursorCaptured(true); // the same request again changes nothing
    host.frame();
    CHECK_FALSE(host.windowCaptured);
    host.clicked = true;
    host.frame();
    CHECK(host.windowCaptured);

    host.service.cursor().release(); // the player let go (a release key)
    host.frame();
    CHECK_FALSE(host.windowCaptured);
    game.setCursorCaptured(false); // a menu, then gameplay again takes the cursor back
    host.frame();
    game.setCursorCaptured(true);
    host.frame();
    CHECK(host.windowCaptured);

    game.setCursorCaptured(false); // a click in a menu does not capture
    host.clicked = true;
    host.frame();
    CHECK_FALSE(host.windowCaptured);

    host.focused = false; // a request while unfocused waits for the focus and a click
    host.frame();
    game.setCursorCaptured(true);
    host.frame();
    CHECK_FALSE(host.windowCaptured);
    host.focused = true;
    host.frame();
    CHECK_FALSE(host.windowCaptured);
    host.clicked = true;
    host.frame();
    CHECK(host.windowCaptured);
}

TEST_CASE("SceneLoaderService instantiates scene files with new ids and reports failures")
{
    reflectCoreComponents();
    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("game", directory.path, MountAccess::ReadWrite) == FileError::None);
    {
        World source;
        source.create(Transform{}, Name{"Crate"}, EntityGuid{1});
        source.create(Transform{}, Name{"Lamp"}, EntityGuid{2});
        const SceneSaveResult saved = saveScene(source);
        REQUIRE(saved.ok());
        REQUIRE(files.writeText("game:/level.scene", saved.json) == FileError::None);
        REQUIRE(files.writeText("game:/broken.scene", "{ not json") == FileError::None);
    }

    World world;
    SceneLoaderService service(world, files);
    SceneService& api = service;
    CHECK(api.exists("game:/level.scene"));
    CHECK_FALSE(api.exists("game:/missing.scene"));

    std::array<Entity, 1> first{};
    CHECK(api.instantiate("game:/level.scene", first) == 2); // writes as many as fit
    CHECK(api.lastError().empty());
    std::array<Entity, 4> second{};
    CHECK(api.instantiate("game:/level.scene", second) == 2); // the same file again, with new ids
    CHECK(world.aliveCount() == 4);
    CHECK(world.get<EntityGuid>(first[0]).value != world.get<EntityGuid>(second[0]).value);

    CHECK_FALSE(api.instantiate("game:/missing.scene", second));
    CHECK(api.lastError().find("missing.scene") != std::string_view::npos);
    CHECK_FALSE(api.instantiate("game:/broken.scene", second));
    CHECK(api.lastError().find("broken.scene") != std::string_view::npos);
    CHECK(world.aliveCount() == 4);
}

TEST_CASE("SceneLoaderService remembers that a module asked to end the game")
{
    VirtualFileSystem files;
    World world;
    SceneLoaderService service(world, files);
    CHECK_FALSE(service.exitRequested());
    SceneService& api = service;
    api.requestExit();
    CHECK(service.exitRequested());
    api.requestExit();
    CHECK(service.exitRequested());
}

TEST_CASE("SceneLoaderService keeps a module's scene change for the host and publishes the host's events")
{
    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("game", directory.path, MountAccess::ReadWrite) == FileError::None);
    REQUIRE(files.writeText("game:/next.scene", "{}") == FileError::None);
    REQUIRE(files.writeText("game:/notes.txt", "{}") == FileError::None);
    World world;
    SceneLoaderService service(world, files);
    SceneService& api = service;
    CHECK(api.isReady());
    CHECK(api.loadingProgress() == 1.0f);
    CHECK(api.currentScene().empty());

    CHECK_FALSE(api.loadScene("game:/missing.scene", {}));
    CHECK(api.lastError().find("missing.scene") != std::string_view::npos);
    CHECK_FALSE(api.loadScene("game:/notes.txt", {}));
    CHECK(api.lastError().find(".scene") != std::string_view::npos);
    CHECK_FALSE(service.takeSceneRequest().has_value());

    CHECK(api.loadScene("game:/next.scene", LoadSceneOptions{.keepPersistent = false, .holdCurrent = true}));
    CHECK(api.lastError().empty());
    const std::optional<SceneRequest> request = service.takeSceneRequest();
    REQUIRE(request.has_value());
    CHECK(request->path == "game:/next.scene");
    CHECK_FALSE(request->options.keepPersistent);
    CHECK(request->options.holdCurrent);
    CHECK_FALSE(service.takeSceneRequest().has_value());

    service.setLoading(false, 1.5f);
    CHECK_FALSE(api.isReady());
    CHECK(api.loadingProgress() == 1.0f);
    service.setCurrentScene("game:/next.scene");
    CHECK(api.currentScene() == "game:/next.scene");

    // Events reach the module only once the host publishes them, and stay until the next publication.
    service.addEvent(SceneEventType::Swapped, "game:/next.scene", 0.0f);
    service.addEvent(SceneEventType::Failed, "game:/other.scene", 0.25f, "cannot read it");
    std::array<SceneEvent, 1> events{};
    CHECK(api.pollEvents(events) == 0);
    service.publishEvents();
    CHECK(api.pollEvents(events) == 2);
    CHECK(events[0].type == SceneEventType::Swapped);
    CHECK(events[0].scene == "game:/next.scene");
    std::array<SceneEvent, 2> both{};
    CHECK(api.pollEvents(both) == 2);
    CHECK(both[1].type == SceneEventType::Failed);
    CHECK(both[1].progress == 0.25f);
    CHECK(both[1].error == "cannot read it");
    CHECK(sceneEventTypeName(both[1].type) == "Failed");
    service.publishEvents();
    CHECK(api.pollEvents(both) == 0);
}

TEST_CASE("SceneLoaderService instantiates prefab files as linked instances and expands scene records")
{
    reflectCoreComponents();
    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("game", directory.path, MountAccess::ReadWrite) == FileError::None);
    {
        World source;
        source.create(Transform{}, Name{"Crate"}, EntityGuid{1});
        SceneSaveOptions options;
        options.prefabFile = true;
        const SceneSaveResult prefab = saveScene(source, options);
        REQUIRE(prefab.ok());
        REQUIRE(files.writeText("game:/crate.prefab", prefab.json) == FileError::None);
        REQUIRE(files.writeText("game:/yard.scene",
                                R"({"format": "illusion.scene", "version": 2, "entities": [
                                     {"prefab": "game:/crate.prefab", "id": "0000000000000100", "overrides": {
                                       "0000000000000001": {"illusion.Name": {"value": "Big crate"}}}}]})") ==
                FileError::None);
    }

    World world;
    SceneLoaderService service(world, files);
    SceneService& api = service;
    std::array<Entity, 4> created{};
    REQUIRE(api.instantiate("game:/crate.prefab", created) == 1);
    CHECK(world.has<PrefabInstance>(created[0]));
    CHECK(world.get<Name>(created[0]).value == "Crate");
    REQUIRE(api.instantiate("game:/crate.prefab", created) == 1); // a second instance with a new id
    CHECK(world.aliveCount() == 2);

    REQUIRE(api.instantiate("game:/yard.scene", created) == 1);
    CHECK(world.get<Name>(created[0]).value == "Big crate");
    CHECK(world.has<PrefabMember>(created[0]));
}

TEST_CASE("UserSettingsService validates every change, counts the real ones and restores the defaults")
{
    UserSettings defaults;
    UserSettings current;
    current.renderScale = 0.5f;
    UserSettingsService service(defaults, current);
    SettingsService& settings = service;
    CHECK(settings.renderScale() == 0.5f);
    CHECK(service.version() == 0);

    CHECK(settings.setWindowMode(WindowMode::Fullscreen));
    CHECK(settings.setResolution({2560, 1440}));
    settings.setVsync(false);
    CHECK(settings.setFrameLimit(144));
    CHECK(settings.setRenderScale(1.5f));
    CHECK(settings.setQuality(RenderQuality::Low));
    settings.setDepthOfField(false);
    settings.setMotionBlur(false);
    CHECK(settings.setMasterVolume(0.25f));
    CHECK(settings.setBusVolume(AudioBus::Dialogue, 2.0f));
    CHECK(service.version() == 10);
    CHECK(settings.windowMode() == WindowMode::Fullscreen);
    CHECK(settings.resolution() == DisplayResolution{2560, 1440});
    CHECK_FALSE(settings.vsync());
    CHECK(settings.frameLimit() == 144);
    CHECK(settings.renderScale() == 1.5f);
    CHECK(settings.quality() == RenderQuality::Low);
    CHECK_FALSE(settings.depthOfField());
    CHECK_FALSE(settings.motionBlur());
    CHECK(settings.masterVolume() == 0.25f);
    CHECK(settings.busVolume(AudioBus::Dialogue) == 2.0f);
    CHECK(service.settings().busVolumes[static_cast<usize>(AudioBus::Dialogue)] == 2.0f);

    // Setting a value it already has is no change.
    CHECK(settings.setRenderScale(1.5f));
    settings.setVsync(false);
    CHECK(service.version() == 10);

    // Refused values leave everything as it was.
    const UserSettings before = service.settings();
    CHECK(settings.setWindowMode(static_cast<WindowMode>(7)).error() == SettingsError::OutOfRange);
    CHECK(settings.setResolution({0, 720}).error() == SettingsError::OutOfRange);
    CHECK(settings.setResolution({kMaxResolutionSetting + 1, 720}).error() == SettingsError::OutOfRange);
    CHECK(settings.setFrameLimit(kMinFrameLimit - 1).error() == SettingsError::OutOfRange);
    CHECK(settings.setFrameLimit(kMaxFrameLimit + 1).error() == SettingsError::OutOfRange);
    CHECK(settings.setRenderScale(0.1f).error() == SettingsError::OutOfRange);
    CHECK(settings.setRenderScale(std::numeric_limits<f32>::quiet_NaN()).error() == SettingsError::NotFinite);
    CHECK(settings.setQuality(static_cast<RenderQuality>(9)).error() == SettingsError::OutOfRange);
    CHECK(settings.setMasterVolume(-0.1f).error() == SettingsError::OutOfRange);
    CHECK(settings.setMasterVolume(std::numeric_limits<f32>::infinity()).error() == SettingsError::NotFinite);
    CHECK(settings.setBusVolume(static_cast<AudioBus>(5), 0.5f).error() == SettingsError::OutOfRange);
    CHECK(settings.setBusVolume(AudioBus::Music, kMaxVolumeSetting * 2.0f).error() ==
          SettingsError::OutOfRange);
    CHECK(settings.busVolume(static_cast<AudioBus>(5)) == 0.0f);
    CHECK(service.settings() == before);
    CHECK(service.version() == 10);
    CHECK(settingsErrorName(SettingsError::NotFinite) == "NotFinite");
    CHECK(settings.setFrameLimit(0));

    settings.restoreDefaults();
    CHECK(service.settings() == defaults);
    CHECK(service.version() == 12);
}

TEST_CASE("UserSettingsService lists common resolutions until the host gives the display's")
{
    UserSettingsService service(UserSettings{}, UserSettings{});
    std::array<DisplayResolution, 2> few{};
    CHECK(service.resolutions(few) == kCommonResolutions.size());
    CHECK(few[0] == kCommonResolutions[0]);
    CHECK(few[1] == kCommonResolutions[1]);
    CHECK(service.resolutions({}) == kCommonResolutions.size());

    const std::array<DisplayResolution, 3> display{{{800, 600}, {1024, 768}, {1920, 1200}}};
    service.setResolutions(display);
    std::array<DisplayResolution, 8> all{};
    CHECK(service.resolutions(all) == 3);
    CHECK(all[2] == DisplayResolution{1920, 1200});
    CHECK(all[3] == DisplayResolution{});
    CHECK(service.version() == 0);
}
