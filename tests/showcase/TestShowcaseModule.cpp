// The showcase module (samples/showcase/modules/showcase) on the showcase scene: it reaches every function of
// the scripting API through the host's services, and fixed-step sessions with the same input repeat exactly.

#include "TestSupport.hpp"
#include "modules/CountingServices.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/ai/AiWorld.hpp>
#include <illusion/ai/AiWorldService.hpp>
#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationWorld.hpp>
#include <illusion/animation/AnimationWorldService.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/audio/AudioWorld.hpp>
#include <illusion/audio/AudioWorldService.hpp>
#include <illusion/camera/CameraComponents.hpp>
#include <illusion/camera/CameraWorld.hpp>
#include <illusion/camera/CameraWorldService.hpp>
#include <illusion/core/Hash.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/ComponentJson.hpp>
#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/input/InputActions.hpp>
#include <illusion/input/InputActionsService.hpp>
#include <illusion/modules/ModuleHost.hpp>
#include <illusion/nav/NavComponents.hpp>
#include <illusion/nav/NavWorld.hpp>
#include <illusion/nav/NavWorldService.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/particles/ParticleWorld.hpp>
#include <illusion/particles/ParticleWorldService.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/physics/PhysicsWorldService.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/platform/Input.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/DecalPool.hpp>
#include <illusion/render/DecalPoolService.hpp>
#include <illusion/render/ProbeRefreshService.hpp>
#include <illusion/runtime/Footsteps.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/PlayerSpawn.hpp>
#include <illusion/runtime/ProjectSettings.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>
#include <illusion/runtime/UserSettingsService.hpp>
#include <illusion/save/SaveComponents.hpp>
#include <illusion/save/SaveSystem.hpp>
#include <illusion/save/SaveSystemService.hpp>
#include <illusion/store/NullStoreService.hpp>
#include <illusion/text/Localization.hpp>
#include <illusion/ui/UiComponents.hpp>
#include <illusion/ui/UiWorld.hpp>
#include <illusion/ui/UiWorldService.hpp>

#include <doctest/doctest.h>

#include <array>
#include <span>
#include <string>

using namespace illusion;

namespace
{

constexpr f64 kStep = 1.0 / 60.0;
constexpr int kFrames = 300;
constexpr std::string_view kScene = "assets:/scenes/everything.scene";

void reflectAll()
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    reflectAudioComponents();
    reflectParticleComponents();
    registerAnimationComponents(ComponentRegistry::instance());
    registerNavComponents(ComponentRegistry::instance());
    registerAiComponents(ComponentRegistry::instance());
    registerCameraComponents(ComponentRegistry::instance());
    reflectRenderComponents();
    reflectRuntimeStructs();
    registerUiComponents();
    registerSaveComponents();
    registerFootstepsComponents();
    registerPlayerSpawnComponents();
}

// The showcase project's assets, mounted read-only.
void mountShowcase(VirtualFileSystem& files)
{
    REQUIRE(files.mount("assets", utf8Path(ILLUSION_SAMPLES_DIR) / "showcase" / "assets",
                        MountAccess::ReadOnly) == FileError::None);
}

// Instantiates the everything scene into @p world, with the same EntityGuids every time.
void loadShowcaseScene(World& world, const VirtualFileSystem& files)
{
    GuidGenerator guids(1);
    SceneLoaderService scenes(world, files, &guids);
    std::array<Entity, 1> first{};
    const std::optional<u32> count = scenes.instantiate(kScene, first);
    INFO(scenes.lastError());
    REQUIRE(count.has_value());
    REQUIRE(*count > 30);
}

// The Entity named @p name in @p world, or null.
Entity findNamed(World& world, std::string_view name)
{
    Entity found{};
    world.query<const Name>().each([&](Entity entity, const Name& named) {
        if (named.value == name)
        {
            found = entity;
        }
    });
    return found;
}

// The u32 field @p field of the module's showcase.Stats in @p world, read through reflection.
u32 statsField(const World& world, std::string_view field)
{
    const ComponentRegistry& registry = world.registry();
    const ComponentId id = registry.findByStableName("showcase.Stats");
    REQUIRE(id != kInvalidComponentId);
    const TypeReflection* type = registry.reflection(id);
    REQUIRE(type != nullptr);
    std::vector<Entity> entities;
    world.entities(entities);
    for (const Entity entity : entities)
    {
        if (const void* data = world.componentData(entity, id))
        {
            JsonMutDocument doc;
            Expected<JsonMutValue, ValueError> written = writeValue(doc, *type, data);
            REQUIRE(written.hasValue());
            doc.setRoot(*written);
            std::string text;
            REQUIRE(doc.write(text).hasValue());
            const Expected<JsonDocument, JsonError> parsed = JsonDocument::parse(text);
            REQUIRE(parsed.hasValue());
            return static_cast<u32>(parsed->root().find(field).asU64().value_or(0));
        }
    }
    FAIL("no showcase.Stats in the World");
    return 0;
}

// The reflected state of a World: every entity (prefab members too) in id order, hashed.
u64 stateHash(const World& world)
{
    SceneSaveOptions options;
    options.order = SceneOrder::ById;
    options.prefabMode = PrefabSaveMode::Expanded;
    const SceneSaveResult saved = saveScene(world, options);
    REQUIRE_MESSAGE(saved.ok(), saved.error);
    return xxhash64(std::as_bytes(std::span(saved.json.data(), saved.json.size())));
}

struct SessionRun
{
    u64 hash = 0;
    u32 frames = 0;
    u32 jumps = 0;
    u32 spawned = 0;
};

// A fixed-step game session of the showcase scene with the showcase module for kFrames updates. With
// @p input, the player holds D for a second and taps Space twice.
SessionRun runSession(bool input)
{
    reflectAll();
    test::TempDirectory directory;
    VirtualFileSystem files;
    mountShowcase(files);
    REQUIRE(files.mount("user", directory.path, MountAccess::ReadWrite) == FileError::None);
    JobSystem jobs{JobSystemDesc{2, 1024}};
    ModuleHostDesc hostDesc;
    hostDesc.shadowDirectory = directory.path / "shadow";
    ModuleHost modules(jobs, hostDesc);
    const std::optional<std::string> loadError = modules.load(utf8Path(SHOWCASE_MODULE));
    REQUIRE_MESSAGE(!loadError, loadError.value_or(""));
    SaveSystemDesc savesDesc;
    savesDesc.files = &files;
    SaveSystem saves(savesDesc);

    GameSessionDesc desc;
    desc.jobs = &jobs;
    desc.files = &files;
    desc.modules = &modules;
    desc.audioOutput = AudioOutput::Offline;
    desc.saves = &saves;
    desc.fixedStep = true;
    desc.seed = 7;
    Expected<std::unique_ptr<GameSession>, std::string> created = GameSession::create(desc);
    REQUIRE(created.hasValue());
    GameSession& session = **created;
    loadShowcaseScene(session.world(), files);
    // The HUD is a modal canvas: while it shows, the game's own actions see no input.
    const Entity hud = findNamed(session.world(), "HUD");
    REQUIRE_FALSE(hud.isNull());
    setEnabled(session.world(), hud, false);
    session.start();
    for (int frame = 0; frame < kFrames; ++frame)
    {
        if (input)
        {
            auto& keys = session.keyboardMouse();
            keys.setKey(Key::D, frame >= 60 && frame < 120);
            keys.setKey(Key::Space, (frame >= 40 && frame < 50) || (frame >= 180 && frame < 185));
        }
        session.update(kStep);
    }
    SessionRun run;
    run.hash = stateHash(session.world());
    run.frames = statsField(session.world(), "frames");
    run.jumps = statsField(session.world(), "jumps");
    run.spawned = statsField(session.world(), "spawned");
    return run;
}

} // namespace

TEST_CASE("the showcase module calls every function of the scripting API on the showcase scene")
{
    reflectAll();
    test::TempDirectory directory;
    VirtualFileSystem files;
    mountShowcase(files);
    JobSystem jobs{JobSystemDesc{2, 1024}};
    World world; // outlives the host, as in a game
    loadShowcaseScene(world, files);

    PhysicsWorld physics(world, jobs);
    AudioWorldDesc audioDesc;
    audioDesc.output = AudioOutput::Offline;
    AudioWorld audio(world, files, audioDesc);
    InputActions actions;
    ParticleWorld particles(world);
    PhysicsWorldService physicsService(physics);
    ParticleWorldService particleService(particles);
    AudioWorldService audioService(audio);
    InputActionsService inputService(actions);
    SceneLoaderService sceneService(world, files);
    REQUIRE(files.mount("user", directory.path, MountAccess::ReadWrite) == FileError::None);
    NullStoreService storeService(files);
    UiWorld ui(world);
    text::Localization localization;
    UiWorldService uiService(world, ui, localization);
    SaveSystemDesc savesDesc;
    savesDesc.files = &files;
    SaveSystem saves(savesDesc);
    SaveSystemService saveService(&saves);
    AssetStreamer streamer(files, jobs, AssetStreamerDesc{.cacheMount = ""});
    AnimationWorld animation(world, streamer);
    AnimationWorldService animationService(animation);
    animation.waitIdle();
    NavWorld navigation(world, &streamer);
    NavWorldService navService(navigation);
    AiWorld ai(world, navigation, &streamer);
    AiWorldService aiService(ai);
    CameraWorld cameras(world);
    CameraWorldService cameraService(cameras);
    DecalPool decals(world, {.capacity = 8, .materialCapacity = 4});
    DecalPoolService decalService(decals);
    GuidGenerator guids(3);
    test::CountingPhysics countingPhysics(&physicsService);
    test::CountingAudio countingAudio(&audioService);
    test::CountingInput countingInput(&inputService);
    test::CountingScenes countingScenes(&sceneService);
    test::CountingParticles countingParticles(&particleService);
    test::CountingStore countingStore(&storeService);
    test::CountingUi countingUi(&uiService);
    test::CountingSave countingSave(&saveService);
    test::CountingAnimation countingAnimation(&animationService);
    test::CountingNav countingNav(&navService);
    test::CountingAi countingAi(&aiService);
    test::CountingCamera countingCamera(&cameraService);
    test::CountingDecals countingDecals(&decalService);
    ProbeRefreshQueue probeQueue;
    ProbeRefreshService probeService(probeQueue);
    test::CountingProbes countingProbes(&probeService);
    UserSettingsService settingsService(UserSettings{}, UserSettings{});
    test::CountingSettings countingSettings(&settingsService);
    ServiceSet services;
    services.provide<PhysicsService>(countingPhysics);
    services.provide<AudioService>(countingAudio);
    services.provide<InputService>(countingInput);
    services.provide<SceneService>(countingScenes);
    services.provide<ParticleService>(countingParticles);
    services.provide<StoreService>(countingStore);
    services.provide<UiService>(countingUi);
    services.provide<SaveService>(countingSave);
    services.provide<AnimationService>(countingAnimation);
    services.provide<NavService>(countingNav);
    services.provide<AiService>(countingAi);
    services.provide<CameraService>(countingCamera);
    services.provide<DecalService>(countingDecals);
    services.provide<ProbeService>(countingProbes);
    services.provide<SettingsService>(countingSettings);

    ModuleHostDesc hostDesc;
    hostDesc.shadowDirectory = directory.path / "shadow";
    ModuleHost modules(jobs, hostDesc);
    modules.attachWorld(world, WorldRole::Simulation, std::move(services));
    const std::optional<std::string> loadError = modules.load(utf8Path(SHOWCASE_MODULE));
    REQUIRE_MESSAGE(!loadError, loadError.value_or(""));
    for (int frame = 0; frame < kFrames; ++frame)
    {
        modules.update(world, kStep);
        saveService.update(world, &guids, true);
        streamer.update();
        animation.update(static_cast<f32>(kStep), &jobs, true);
        ai.update(static_cast<f32>(kStep), &jobs, &physics, true);
        navigation.update(static_cast<f32>(kStep), &jobs, true);
        physics.update(kStep);
        cameras.update(static_cast<f32>(kStep));
        decals.update(static_cast<f32>(kStep));
        particles.update(static_cast<f32>(kStep), &jobs);
        audio.update(kStep);
        storeService.update();
        // Escape near the end: the module asks to end the game, which this host ignores.
        UiInput input;
        input.cancelPressed = frame == kFrames - 2;
        ui.update({{1280, 720}}, input);
    }
    CHECK(modules.detachWorld(world)); // runs stop(), which unloads the clips

    const auto uncalled = [](std::span<const u32> calls) {
        std::string list;
        for (usize i = 0; i < calls.size(); ++i)
        {
            if (calls[i] == 0)
            {
                list += std::to_string(i) + " ";
            }
        }
        return list;
    };
    INFO("uncalled physics functions: " << uncalled(countingPhysics.calls));
    INFO("uncalled audio functions: " << uncalled(countingAudio.calls));
    INFO("uncalled input functions: " << uncalled(countingInput.calls));
    INFO("uncalled scene functions: " << uncalled(countingScenes.calls));
    INFO("uncalled particle functions: " << uncalled(countingParticles.calls));
    INFO("uncalled store functions: " << uncalled(countingStore.calls));
    INFO("uncalled UI functions: " << uncalled(countingUi.calls));
    INFO("uncalled save functions: " << uncalled(countingSave.calls));
    INFO("uncalled animation functions: " << uncalled(countingAnimation.calls));
    INFO("uncalled navigation functions: " << uncalled(countingNav.calls));
    INFO("uncalled AI functions: " << uncalled(countingAi.calls));
    INFO("uncalled camera functions: " << uncalled(countingCamera.calls));
    INFO("uncalled decal functions: " << uncalled(countingDecals.calls));
    INFO("uncalled probe functions: " << uncalled(countingProbes.calls));
    CHECK(countingPhysics.everyFunctionCalled());
    CHECK(countingAudio.everyFunctionCalled());
    CHECK(countingInput.everyFunctionCalled());
    CHECK(countingScenes.everyFunctionCalled());
    CHECK(countingParticles.everyFunctionCalled());
    CHECK(countingStore.everyFunctionCalled());
    CHECK(countingUi.everyFunctionCalled());
    CHECK(countingSave.everyFunctionCalled());
    CHECK(countingAnimation.everyFunctionCalled());
    CHECK(countingNav.everyFunctionCalled());
    CHECK(countingAi.everyFunctionCalled());
    CHECK(countingCamera.everyFunctionCalled());
    CHECK(countingDecals.everyFunctionCalled());
    CHECK(countingProbes.everyFunctionCalled());
    INFO("uncalled settings functions: " << uncalled(countingSettings.calls));
    CHECK(countingSettings.everyFunctionCalled());
    // The settings round trip changed nothing, so the exported showcase renders as Play mode does.
    CHECK(settingsService.version() == 0);
    CHECK(sceneService.exitRequested());

    // The game ran on the real services: it counted its frames, met contacts and spawned a gem and a lantern.
    CHECK(statsField(world, "frames") == kFrames);
    CHECK(statsField(world, "contacts") > 0);
    CHECK(statsField(world, "groundedFrames") > 0);
    CHECK(statsField(world, "spawned") >= 2);

    // The camera rig: the Shoulder Camera was raised, swapped and zoomed, then lowered, so the Follow Camera
    // shows.
    const Entity brain = findNamed(world, "Camera Brain");
    const Entity shoulder = findNamed(world, "Shoulder Camera");
    CHECK(cameraService.liveCamera(brain).valueOr(Entity{}) == findNamed(world, "Follow Camera"));
    CHECK(world.get<VirtualCamera>(shoulder).priority == 3);
    CHECK(world.get<VirtualCamera>(shoulder).fovY == doctest::Approx(0.7f));
    CHECK(world.get<CameraSpringArm>(shoulder).side == doctest::Approx(1.0f));
    CHECK(world.get<VirtualCamera>(shoulder).focusDistance == doctest::Approx(6.0f));
    CHECK(world.get<VirtualCamera>(shoulder).fStop == doctest::Approx(2.0f));
    const VirtualCamera& orbit = world.get<VirtualCamera>(findNamed(world, "Orbit Camera"));
    CHECK(orbit.priority == 20);
    CHECK(orbit.focusTarget == findNamed(world, "Camera Target"));
    CHECK(orbit.focusOffset == doctest::Approx(0.5f));

    // Three decals were spawned (one removed at once, two faded out), and the pool was empty when cleared.
    CHECK(decals.statistics().spawned == 3);
    CHECK(decals.statistics().materials == 1);
    CHECK(decals.statistics().evicted == 0);
    CHECK(decals.aliveCount() == 0);

    // Without a store the game kept its achievements and stats in memory and saved its run in user:/cloud.
    CHECK(storeService.isAchievementUnlocked("SHOWCASE_WALKER").valueOr(false));
    CHECK_FALSE(storeService.isAchievementUnlocked("SHOWCASE_STARTED").valueOr(true));
    CHECK(storeService.statInt("showcase_frames").valueOr(0) == 200);
    CHECK(files.exists("user:/cloud/showcase.save"));
    CHECK_FALSE(files.exists("user:/cloud/showcase.tmp"));

    // The game wrote its slot, removed it and failed to load it: no slot is left and the World was kept.
    saves.waitIdle();
    CHECK_FALSE(files.exists("user:/saves/showcase.save"));
    CHECK_FALSE(files.exists("user:/saves/showcase.save.bak"));
    CHECK_FALSE(saveService.slot("showcase").has_value());
}

namespace
{

// A fixed-step game session of the showcase scene without modules (every library World runs on its own) for
// @p before updates, @p paused updates while the host pauses it and @p after updates; its reflected state at
// the end. The paused updates must change nothing.
u64 runPausedShowcase(int before, int paused, int after)
{
    reflectAll();
    VirtualFileSystem files;
    mountShowcase(files);
    JobSystem jobs{JobSystemDesc{2, 1024}};
    AssetStreamer streamer(files, jobs, AssetStreamerDesc{.cacheMount = ""});
    GameSessionDesc desc;
    desc.jobs = &jobs;
    desc.files = &files;
    desc.streamer = &streamer;
    desc.audioOutput = AudioOutput::Offline;
    desc.fixedStep = true;
    desc.seed = 7;
    Expected<std::unique_ptr<GameSession>, std::string> created = GameSession::create(desc);
    REQUIRE(created.hasValue());
    GameSession& session = **created;
    loadShowcaseScene(session.world(), files);
    session.start();
    const auto step = [&](int count) {
        for (int i = 0; i < count; ++i)
        {
            streamer.waitIdle();
            session.update(kStep);
        }
    };
    step(before);
    if (paused > 0)
    {
        session.setPaused(true);
        // The first paused update poses the Animators once more from where the last update left the bodies
        // and targets (sockets move by a fraction of a millimetre); from then on nothing changes.
        step(1);
        const u64 frozen = stateHash(session.world());
        const f64 time = session.time();
        step(paused - 1);
        CHECK(stateHash(session.world()) == frozen);
        CHECK(session.time() == time);
        session.setPaused(false);
    }
    step(after);
    return stateHash(session.world());
}

} // namespace

TEST_CASE("a paused showcase session stands still and ends in the state of one that was never paused")
{
    const u64 paused = runPausedShowcase(120, 45, 120);
    const u64 straight = runPausedShowcase(120, 0, 120);
    CHECK(paused == straight);
    CHECK(straight != runPausedShowcase(120, 0, 0));
}

TEST_CASE("fixed-step showcase sessions with the same input end in the same state after 300 frames")
{
    const SessionRun first = runSession(true);
    CHECK(first.frames == kFrames);
    CHECK(first.jumps == 2);
    CHECK(first.spawned >= 2);
    const SessionRun second = runSession(true);
    CHECK(second.hash == first.hash);
    const SessionRun idle = runSession(false);
    CHECK(idle.jumps == 0);
    CHECK(idle.hash != first.hash);
}

TEST_CASE("the showcase Nav Walker walks around the hole and up the ladder to its destination")
{
    reflectAll();
    VirtualFileSystem files;
    mountShowcase(files);
    JobSystem jobs{JobSystemDesc{2, 1024}};
    GameSessionDesc desc;
    desc.jobs = &jobs;
    desc.files = &files;
    desc.audioOutput = AudioOutput::Offline;
    desc.fixedStep = true;
    Expected<std::unique_ptr<GameSession>, std::string> created = GameSession::create(desc);
    REQUIRE(created.hasValue());
    GameSession& session = **created;
    loadShowcaseScene(session.world(), files);
    const Entity walker = findNamed(session.world(), "Nav Walker");
    const Entity ladder = findNamed(session.world(), "Nav Ladder");
    REQUIRE_FALSE(walker.isNull());
    session.start();
    bool climbed = false;
    bool arrived = false;
    for (int frame = 0; frame < 60 * 30 && !arrived; ++frame)
    {
        session.update(kStep);
        for (const NavEvent& event : session.navigation().events())
        {
            climbed = climbed || (event.agent == walker && event.type == NavEventType::LinkExited &&
                                  event.link == ladder && event.kind == NavLinkKind::Ladder);
            arrived = arrived || (event.agent == walker && event.type == NavEventType::Arrived);
        }
    }
    CHECK(climbed);
    CHECK(arrived);
    const Vec3 position = session.world().get<Transform>(walker).position;
    CHECK(glm::distance(Vec2(position.x, position.z), Vec2(34.0f, 4.0f)) < 0.35f);
    CHECK(position.y > 0.9f);
}
