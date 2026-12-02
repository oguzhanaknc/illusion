// Readiness and scene changes of GameSession (ADR 0068): the loading gate, SceneService::loadScene() with
// Persistent Entities, scene events, saved games of another scene and player spawns.

#include "TestSupport.hpp"
#include "assets/AssetTestProject.hpp"
#include "physics/PhysicsTestSupport.hpp"

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Persistent.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/modules/ModuleHost.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/PlayerSpawn.hpp>
#include <illusion/runtime/ProjectSettings.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/save/SaveComponents.hpp>
#include <illusion/save/SaveService.hpp>
#include <illusion/save/SaveSystem.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace illusion;
using test::at;
using test::body;
using test::box;

namespace
{

constexpr f64 kStep = 1.0 / 60.0;
constexpr std::string_view kSceneA = "game:/a.scene";
constexpr std::string_view kSceneB = "game:/b.scene";
constexpr std::string_view kSpawnScene = "game:/spawn.scene";
constexpr std::string_view kStayScene = "game:/stay.scene";
constexpr std::string_view kEmptyScene = "game:/empty.scene";
constexpr Vec3 kStart{5.0f, 0.0f, -2.0f};
constexpr EntityGuid kPlayerId{100};
constexpr EntityGuid kHatId{101};

// What the scene module saw, and what it is asked to do in its next update.
struct SceneScript
{
    i32 updates = 0;
    std::optional<std::string> load;   // SceneService::loadScene() in the next update
    LoadSceneOptions options{};        // its options
    std::optional<bool> accepted;      // what it returned
    std::optional<std::string> save;   // SaveService::save() of this slot in the next update
    std::optional<std::string> reload; // SaveService::load() of this slot in the next update
    std::vector<f32> progress;         // loadingProgress() of each update: the loading screen
    std::vector<bool> ready;           // isReady() of each update
    std::string events;                // "update:Type:scene;" of the events but Progress
    std::string saveEvents;            // "update:Type:slot;"
    std::string scene;                 // currentScene() of the last update
    u32 progressEvents = 0;
};

SceneScript g_script;

bool loadScript(ModuleContext&)
{
    return true;
}

void updateScript(ModuleContext& context, f64)
{
    SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return;
    }
    ++g_script.updates;
    std::array<SceneEvent, 8> events{};
    const u32 count = std::min<u32>(scenes->pollEvents(events), static_cast<u32>(events.size()));
    for (const SceneEvent& event : std::span(events).first(count))
    {
        if (event.type == SceneEventType::Progress)
        {
            ++g_script.progressEvents;
            CHECK(event.progress >= 0.0f);
            CHECK(event.progress < 1.0f);
            continue;
        }
        g_script.events +=
            std::format("{}:{}:{};", g_script.updates, sceneEventTypeName(event.type), event.scene);
    }
    g_script.progress.push_back(scenes->loadingProgress());
    g_script.ready.push_back(scenes->isReady());
    g_script.scene = std::string(scenes->currentScene());
    if (g_script.load)
    {
        g_script.accepted = scenes->loadScene(*g_script.load, g_script.options);
        g_script.load.reset();
    }
    if (SaveService* saves = context.service<SaveService>())
    {
        std::array<SaveEvent, 4> saved{};
        const u32 savedCount = std::min<u32>(saves->pollEvents(saved), static_cast<u32>(saved.size()));
        for (const SaveEvent& event : std::span(saved).first(savedCount))
        {
            g_script.saveEvents +=
                std::format("{}:{}:{};", g_script.updates, saveEventTypeName(event.type), event.slot);
        }
        if (g_script.save)
        {
            CHECK(saves->save(*g_script.save, SaveMetadata{}).hasValue());
            g_script.save.reset();
        }
        if (g_script.reload)
        {
            CHECK(saves->load(*g_script.reload).hasValue());
            g_script.reload.reset();
        }
    }
}

constexpr ModuleApi kSceneModule =
    makeModuleApi("scene_test", "1.0.0", {.load = &loadScript, .update = &updateScript});

// The scene file of @p world, with ids from a fixed seed so that every run writes the same file: it lists the
// Entities by id, and the order of the bodies, which follows, changes the last bits of the physics.
std::string sceneJson(World& world, u64 seed)
{
    GuidGenerator guids(seed);
    assignMissingGuids(world, guids);
    const SceneSaveResult saved = saveScene(world);
    REQUIRE(saved.ok());
    return saved.json;
}

Collider meshFloor()
{
    Collider collider;
    collider.shape = ColliderShape::Mesh;
    collider.mesh = AssetRef("game:/binary.glb#mesh/0");
    return collider;
}

// The yaw of the spawns: a quarter turn to the left.
Quat startYaw()
{
    return glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(0.0f, 1.0f, 0.0f));
}

PlayerSpawn spawnOf(std::string_view prefab, std::string_view tag, bool placeArriving = true)
{
    PlayerSpawn spawn;
    spawn.prefab = AssetRef(prefab);
    spawn.tag = std::string(tag);
    spawn.placeArriving = placeArriving;
    return spawn;
}

// The player prefab (a scene of two roots: the Persistent, saved Hero tagged "player" with a hat, and its
// Hero Eye), a drone prefab, the level that spawns both (a second spawn of the player is ignored), a level
// whose spawn leaves an arriving player where it is, and an empty scene (the main menu).
void writeSpawnScenes(VirtualFileSystem& files)
{
    {
        World hero;
        const Entity body =
            hero.create(Name{"Hero"}, at(Vec3(0.0f, 0.0f, 1.0f)), Tags{{"player"}}, Persistent{}, Saved{});
        const Entity hat = hero.create(Name{"Hero Hat"}, at(Vec3(0.0f, 1.8f, 1.0f)));
        REQUIRE(setParent(hero, hat, body).hasValue());
        hero.create(Name{"Hero Eye"}, at(Vec3(0.0f, 1.5f, 3.0f)), Persistent{}, Saved{});
        REQUIRE(files.writeText("game:/hero.scene", sceneJson(hero, 4)) == FileError::None);
    }
    {
        World drone;
        drone.create(Name{"Drone"}, at(Vec3(0.0f, 2.0f, 0.0f)), EntityGuid{1});
        SceneSaveOptions options;
        options.prefabFile = true;
        const SceneSaveResult prefab = saveScene(drone, options);
        REQUIRE(prefab.ok());
        REQUIRE(files.writeText("game:/drone.prefab", prefab.json) == FileError::None);
    }
    {
        World level;
        test::createGround(level);
        Transform start = at(kStart);
        start.rotation = startYaw();
        level.create(Name{"Start"}, start, EntityGuid{200}, spawnOf("game:/hero.scene", "player"));
        level.create(Name{"Second Start"}, at(Vec3(-5.0f, 0.0f, 0.0f)), EntityGuid{201},
                     spawnOf("game:/hero.scene", "player"));
        level.create(Name{"Drone Start"}, at(Vec3(0.0f, 0.0f, 4.0f)), EntityGuid{202},
                     spawnOf("game:/drone.prefab", "drone"));
        REQUIRE(files.writeText(kSpawnScene, sceneJson(level, 5)) == FileError::None);
    }
    {
        World level;
        test::createGround(level);
        level.create(Name{"Start"}, at(kStart), spawnOf("game:/hero.scene", "player", false));
        REQUIRE(files.writeText(kStayScene, sceneJson(level, 6)) == FileError::None);
    }
    {
        World empty;
        REQUIRE(files.writeText(kEmptyScene, sceneJson(empty, 7)) == FileError::None);
    }
}

// Scene A: a box floor (nothing to cook), a crate and the Persistent player with a hat. Scene B: a floor
// whose collider is cooked from a model (the glTF quad turned up and scaled to 20 x 20) and a saved crate.
// Also a file that is no scene and a scene with the player's id.
void writeScenes(VirtualFileSystem& files)
{
    {
        World a;
        test::createGround(a);
        a.create(Name{"Crate A"}, at(Vec3(0.0f, 3.0f, 0.0f)), body(MotionType::Dynamic), box(Vec3(0.5f)));
        const Entity player =
            a.create(Name{"Player"}, at(Vec3(1.0f, 2.0f, 3.0f)), kPlayerId, Persistent{}, Tags{{"player"}});
        const Entity hat = a.create(Name{"Hat"}, Transform{}, kHatId);
        REQUIRE(setParent(a, hat, player).hasValue());
        REQUIRE(files.writeText(kSceneA, sceneJson(a, 1)) == FileError::None);
    }
    {
        World b;
        Transform floor;
        floor.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        floor.scale = Vec3(10.0f);
        b.create(Name{"Ground B"}, floor, body(MotionType::Static), meshFloor());
        b.create(Name{"Crate B"}, at(Vec3(2.0f, 3.0f, -3.0f)), body(MotionType::Dynamic), box(Vec3(0.5f)),
                 Saved{});
        REQUIRE(files.writeText(kSceneB, sceneJson(b, 2)) == FileError::None);
    }
    {
        World clash;
        clash.create(Name{"Impostor"}, Transform{}, kPlayerId);
        REQUIRE(files.writeText("game:/clash.scene", sceneJson(clash, 3)) == FileError::None);
    }
    REQUIRE(files.writeText("game:/broken.scene", "{ not json") == FileError::None);
    writeSpawnScenes(files);
}

// A started session with the scene module on @p scene. With fixed steps the host waits for the streamer
// before each update, as the player and Play mode do; otherwise the test publishes loads with pump().
struct SceneFixture
{
    explicit SceneFixture(std::string_view scene, bool fixedStep, const ProjectSettings& settings = {},
                          bool withSaves = false)
        : fixed(fixedStep)
    {
        reflectCoreComponents();
        reflectPhysicsComponents();
        reflectAudioComponents();
        reflectRuntimeStructs();
        registerSaveComponents();
        registerPlayerSpawnComponents();
        g_script = {};
        writeScenes(project.files);
        REQUIRE_FALSE(modules.add(kSceneModule));
        GameSessionDesc desc;
        desc.jobs = &jobs;
        desc.files = &project.files;
        desc.modules = &modules;
        desc.streamer = &streamer;
        desc.settings = settings;
        desc.audioOutput = AudioOutput::Offline;
        desc.fixedStep = fixedStep;
        desc.scene = std::string(scene);
        if (withSaves)
        {
            SaveSystemDesc savesDesc;
            savesDesc.files = &project.files;
            savesDesc.directory = "cache:/saves";
            saves = std::make_unique<SaveSystem>(savesDesc);
            desc.saves = saves.get();
        }
        auto created = GameSession::create(desc);
        REQUIRE(created.hasValue());
        session = std::move(*created);
        std::string text;
        REQUIRE(project.files.readText(scene, text) == FileError::None);
        REQUIRE(loadScene(session->world(), text).ok());
        session->start();
    }

    ~SceneFixture() { session->stop(); }

    SceneFixture(const SceneFixture&) = delete;
    SceneFixture& operator=(const SceneFixture&) = delete;

    void update(int count = 1)
    {
        for (int i = 0; i < count; ++i)
        {
            if (fixed)
            {
                streamer.waitIdle();
            }
            session->update(kStep);
        }
    }

    // Publishes every load the streamer was asked for.
    void pump() { streamer.waitIdle(); }

    [[nodiscard]] World& world() { return session->world(); }
    [[nodiscard]] SceneService& scenes() { return session->scenes(); }
    [[nodiscard]] Entity find(std::string_view name) { return scenes().find(name); }
    [[nodiscard]] f32 height(std::string_view name) { return world().get<Transform>(find(name)).position.y; }

    test::AssetProject project;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    AssetStreamer streamer{project.files, jobs};
    ModuleHost modules{jobs};
    std::unique_ptr<SaveSystem> saves;
    std::unique_ptr<GameSession> session;
    bool fixed = false;
};

} // namespace

TEST_CASE("bodies stay where the scene put them while the floor's collider cooks, then land on it")
{
    SceneFixture f(kSceneB, false);
    f.update(60); // a second without the cooked floor
    CHECK(f.height("Crate B") == 3.0f);
    CHECK_FALSE(f.scenes().isReady());
    CHECK(f.scenes().loadingProgress() < 1.0f);
    CHECK(g_script.progressEvents == 59); // one per loading update, seen by the next one
    CHECK(std::ranges::none_of(g_script.ready, [](bool ready) { return ready; }));
    CHECK(g_script.events.empty());

    f.pump();
    f.update();
    CHECK(f.scenes().isReady());
    CHECK(f.scenes().loadingProgress() == 1.0f);
    CHECK(g_script.events == "61:Ready:game:/b.scene;");
    f.update(120);
    CHECK(f.height("Crate B") == doctest::Approx(0.5).epsilon(0.02));
    CHECK(f.scenes().isReady());
}

TEST_CASE("without holdUntilReady a body falls through the floor that is still cooking")
{
    ProjectSettings settings;
    settings.loading.holdUntilReady = false;
    SceneFixture f(kSceneB, false, settings);
    f.update(60);
    CHECK_FALSE(f.scenes().isReady()); // readiness is still reported
    f.pump();
    f.update(120);
    CHECK(f.scenes().isReady());
    CHECK(f.height("Crate B") < 0.0f);
}

TEST_CASE("a fixed-step session waits for its loads in its first update and repeats")
{
    const auto run = [] {
        SceneFixture f(kSceneB, true);
        f.update();
        CHECK(f.scenes().isReady());
        CHECK(g_script.events == "1:Ready:game:/b.scene;");
        CHECK(g_script.progressEvents == 0);
        f.update(89);
        return f.world().get<Transform>(f.find("Crate B")).position;
    };
    const Vec3 first = run();
    CHECK(first.y == doctest::Approx(0.5).epsilon(0.02));
    CHECK(run() == first);
}

TEST_CASE(
    "a module changes scenes: the Persistent player and its hat come along and the new scene waits for its "
    "floor")
{
    SceneFixture f(kSceneA, false);
    f.update();
    CHECK(f.scenes().isReady()); // a box floor: nothing to load
    CHECK(g_script.events == "1:Ready:game:/a.scene;");
    const Entity player = f.find("Player");
    const Entity hat = f.find("Hat");
    const Entity crateA = f.find("Crate A");

    g_script.load = std::string(kSceneB);
    f.update();
    REQUIRE(g_script.accepted == true);
    CHECK_FALSE(f.scenes().isReady());
    CHECK(f.scenes().loadingProgress() == 0.0f);

    // The file has not arrived: the old scene runs on.
    const f32 falling = f.height("Crate A");
    f.update(5);
    CHECK(f.world().isAlive(crateA));
    CHECK(f.height("Crate A") < falling);
    CHECK(f.scenes().currentScene() == kSceneA);
    CHECK_FALSE(f.scenes().isReady());

    f.pump(); // the scene file
    f.update();
    CHECK(g_script.events == "1:Ready:game:/a.scene;8:Swapped:game:/b.scene;");
    CHECK(g_script.scene == kSceneB);
    CHECK_FALSE(f.world().isAlive(crateA));
    REQUIRE(f.world().isAlive(player));
    REQUIRE(f.world().isAlive(hat));
    CHECK(f.world().get<Hierarchy>(hat).parent == player);
    CHECK(f.world().get<Transform>(player).position == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(f.world().get<EntityGuid>(player) == kPlayerId);
    CHECK(f.find("Crate A").isNull());
    REQUIRE_FALSE(f.find("Crate B").isNull());

    // The loading screen: the floor cooks while physics waits.
    f.update(5);
    CHECK(f.height("Crate B") == 3.0f);
    CHECK_FALSE(f.scenes().isReady());
    CHECK(f.scenes().loadingProgress() < 1.0f);
    CHECK(std::ranges::is_sorted(std::span(g_script.progress).subspan(2))); // from the request on

    f.pump();
    f.update();
    CHECK(f.scenes().isReady());
    CHECK(g_script.events == "1:Ready:game:/a.scene;8:Swapped:game:/b.scene;14:Ready:game:/b.scene;");
    CHECK(g_script.progress.back() == 1.0f);
    f.update(120);
    CHECK(f.height("Crate B") == doctest::Approx(0.5).epsilon(0.02));
    CHECK(f.world().isAlive(player));
}

TEST_CASE("scene changes with fixed steps swap in the next update and repeat")
{
    const auto run = [] {
        SceneFixture f(kSceneA, true);
        f.update(2);
        g_script.load = std::string(kSceneB);
        f.update(); // update 3 asks
        f.update(); // update 4 swaps and waits for the floor
        CHECK(g_script.events == "1:Ready:game:/a.scene;4:Swapped:game:/b.scene;4:Ready:game:/b.scene;");
        f.update(60);
        return std::array{f.world().get<Transform>(f.find("Crate B")).position,
                          f.world().get<Transform>(f.find("Player")).position};
    };
    const std::array first = run();
    CHECK(first[0].y < 3.0f);
    CHECK(run() == first);
}

TEST_CASE("holdCurrent stands the old scene still from the request until the new one is ready")
{
    SceneFixture f(kSceneA, false);
    f.update();
    g_script.load = std::string(kSceneB);
    g_script.options.holdCurrent = true;
    f.update(); // asks: this update still moves
    f.update();
    const f32 held = f.height("Crate A");
    f.update(10);
    CHECK(f.height("Crate A") == held);
    CHECK_FALSE(f.scenes().isReady());
}

TEST_CASE("without keepPersistent a scene change replaces the Persistent Entities too")
{
    SceneFixture f(kSceneA, true);
    f.update();
    const Entity player = f.find("Player");
    g_script.load = std::string(kSceneB);
    g_script.options.keepPersistent = false;
    f.update(2);
    CHECK(g_script.scene == kSceneB);
    CHECK_FALSE(f.world().isAlive(player));
    CHECK(f.find("Hat").isNull());
}

TEST_CASE("a scene that cannot be loaded leaves the running one and says why")
{
    SceneFixture f(kSceneA, true);
    f.update();
    const Entity crate = f.find("Crate A");
    g_script.load = "game:/missing.scene";
    f.update();
    CHECK(g_script.accepted == false);
    CHECK(f.scenes().lastError().find("missing.scene") != std::string_view::npos);
    CHECK(f.scenes().isReady());

    for (const std::string_view path :
         {std::string_view("game:/broken.scene"), std::string_view("game:/clash.scene")})
    {
        INFO(path);
        g_script.load = std::string(path);
        f.update(); // asks
        CHECK(g_script.accepted == true);
        CHECK_FALSE(f.scenes().isReady());
        f.update(); // fails at the swap
        std::array<SceneEvent, 2> events{};
        REQUIRE(f.scenes().pollEvents(events) == 2);
        CHECK(events[0].type == SceneEventType::Progress); // of the update that asked
        CHECK(events[1].type == SceneEventType::Failed);
        CHECK(events[1].scene == path);
        CHECK_FALSE(events[1].error.empty());
        CHECK(f.scenes().isReady());
        CHECK(f.scenes().currentScene() == kSceneA);
        CHECK(f.world().isAlive(crate));
        CHECK(f.world().isAlive(f.find("Player")));
    }
    CHECK(f.find("Impostor").isNull());
}

TEST_CASE("a saved game of another scene loads that scene first and is applied onto it")
{
    SceneFixture f(kSceneB, true, {}, true);
    f.update();
    g_script.save = "slot1";
    f.update(); // update 2 saves the falling crate
    f.update(3);
    g_script.load = std::string(kSceneA);
    f.update(2); // update 6 asks, 7 swaps
    REQUIRE(g_script.scene == kSceneA);
    CHECK(f.find("Crate B").isNull());

    g_script.reload = "slot1";
    f.update(); // update 8 sends the load
    f.update(); // update 9 reads it: its scene is B, which streams
    CHECK(g_script.scene == kSceneA);
    f.update(); // update 10 swaps to B and applies the slot
    f.update();
    CHECK(g_script.scene == kSceneB);
    CHECK(g_script.saveEvents == "4:Saved:slot1;11:Loaded:slot1;");
    std::array<Entity, 2> crates{};
    CHECK(f.scenes().findAll("Crate B", crates) == 1);
    CHECK(f.world().has<Saved>(crates[0]));
    CHECK(f.scenes().isReady());
}

TEST_CASE("a level played on its own makes its player at the spawn, once per tag, the same every run")
{
    const auto run = [] {
        SceneFixture f(kSpawnScene, true);
        // start() made them, before the modules start.
        std::array<Entity, 4> found{};
        CHECK(f.scenes().findAll("Hero", found) == 1);
        CHECK(f.scenes().findAll("Hero Eye", found) == 1);
        CHECK(f.scenes().findAll("Drone", found) == 1);
        const Transform hero = f.world().get<Transform>(f.find("Hero"));
        CHECK(glm::length(hero.position - (kStart + Vec3(1.0f, 0.0f, 0.0f))) < 1e-5f);
        CHECK(glm::abs(glm::dot(hero.rotation, startYaw())) == doctest::Approx(1.0f));
        CHECK(glm::length(f.world().get<Transform>(f.find("Hero Eye")).position -
                          (kStart + Vec3(3.0f, 1.5f, 0.0f))) < 1e-5f);
        CHECK(glm::length(f.world().get<Transform>(f.find("Drone")).position - Vec3(0.0f, 2.0f, 4.0f)) <
              1e-5f);
        CHECK(f.world().get<Hierarchy>(f.find("Hero Hat")).parent == f.find("Hero"));
        f.update(3);
        CHECK(f.scenes().findAll("Hero", found) == 1);
        CHECK(glm::length(f.world().get<Transform>(f.find("Hero Hat")).position -
                          (kStart + Vec3(1.0f, 1.8f, 0.0f))) < 1e-4f);
        return f.world().get<EntityGuid>(f.find("Hero"));
    };
    const EntityGuid first = run();
    CHECK(run() == first);
}

TEST_CASE("a Persistent player that comes along stands at the spawn, and no other is made")
{
    SceneFixture f(kSceneA, true);
    f.update();
    const Entity player = f.find("Player");
    const Entity hat = f.find("Hat");
    const Vec3 hatOffset = f.world().get<Transform>(hat).position - f.world().get<Transform>(player).position;
    g_script.load = std::string(kSpawnScene);
    f.update(2); // asks, then swaps
    REQUIRE(g_script.scene == kSpawnScene);
    REQUIRE(f.world().isAlive(player));
    CHECK(f.world().get<Transform>(player).position == kStart);
    CHECK(f.find("Hero").isNull());
    CHECK_FALSE(f.find("Drone").isNull()); // no Persistent drone came along
    f.update();
    CHECK(glm::length(f.world().get<Transform>(hat).position - (kStart + startYaw() * hatOffset)) < 1e-4f);
}

TEST_CASE("a spawn that does not place arriving players leaves the Persistent player where it was")
{
    SceneFixture f(kSceneA, true);
    f.update();
    g_script.load = std::string(kStayScene);
    f.update(2);
    REQUIRE(g_script.scene == kStayScene);
    CHECK(f.world().get<Transform>(f.find("Player")).position == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(f.find("Hero").isNull());
}

TEST_CASE(
    "a slot of a spawned player loaded from an empty scene brings back its Persistent Entities, made once")
{
    SceneFixture f(kSpawnScene, true, {}, true);
    f.update();
    const Vec3 moved(9.0f, 0.0f, 9.0f);
    f.world().get<Transform>(f.find("Hero")).position = moved;
    f.world().markChanged<Transform>();
    g_script.save = "slot1";
    f.update(3); // update 2 saves

    g_script.load = std::string(kEmptyScene);
    g_script.options.keepPersistent = false; // back to the main menu
    f.update(2);
    REQUIRE(g_script.scene == kEmptyScene);
    CHECK(f.find("Hero").isNull());
    CHECK(f.find("Hero Eye").isNull());

    g_script.options = {};
    g_script.reload = "slot1";
    f.update(4); // sends the load, reads it, swaps to the spawn level and applies the slot
    REQUIRE(g_script.scene == kSpawnScene);
    CHECK(g_script.saveEvents.find("Loaded:slot1") != std::string::npos);
    std::array<Entity, 4> found{};
    REQUIRE(f.scenes().findAll("Hero", found) == 1);
    CHECK(f.world().get<Transform>(found[0]).position == moved);
    CHECK(f.world().has<Persistent>(found[0]));
    CHECK(f.scenes().findAll("Hero Eye", found) == 1);
    CHECK(f.scenes().findAll("Hero Hat", found) == 1);
    CHECK(f.scenes().findAll("Drone", found) == 1); // not saved: its spawn makes it again
}
