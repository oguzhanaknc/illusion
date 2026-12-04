// The shooter demo (samples/shooter, ADR 0069): the weapon, damage, enemy, dialogue and mission rules of its
// module, and the module itself on the test range, the outpost and the facility in fixed-step Play mode,
// driven by the scripted input tracks of assets/data/autoplay (range.json: the weapons and the movement;
// fight_won.json and fight_lost.json: the fight with the soldier; mech_*.json and creature_*.json: the fights
// with the mech and the creature; talk.json: the conversation with the friendly NPC; outpost.json and
// outpost_death.json: the first mission, to its end and to a death; facility.json: the second mission, played
// after outpost.json once the outpost led into the facility), and the facility played on its own and loaded
// from an empty scene. The project holds only the generated placeholder assets; the module reads its tuning
// from assets:/data/weapons.json, enemies.json, dialogue.json and missions.json.

#include "core/EditorCoreTestSupport.hpp"
#include "shooter/Creatures.hpp"
#include "shooter/Effects.hpp"
#include "shooter/Mapping.hpp"
#include "shooter/Mechs.hpp"
#include "shooter/MissionRun.hpp"
#include "shooter/Npc.hpp"
#include "shooter/Shooter.hpp"
#include "shooter/Soldiers.hpp"
#include "shooter/Ui.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/ai/AiWorld.hpp>
#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationWorld.hpp>
#include <illusion/animation/Pose.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/audio/AudioWorld.hpp>
#include <illusion/camera/CameraComponents.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Persistent.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/Wind.hpp>
#include <illusion/editor/play/PlaySession.hpp>
#include <illusion/input/CursorCapture.hpp>
#include <illusion/input/InputActions.hpp>
#include <illusion/nav/NavComponents.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/physics/HitVolumes.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/physics/PhysicsWorld.hpp>
#include <illusion/physics/Ragdoll.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/DecalPool.hpp>
#include <illusion/render/LightAnimation.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/runtime/Footsteps.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/PlayerSpawn.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/runtime/UserSettingsService.hpp>
#include <illusion/save/SaveComponents.hpp>
#include <illusion/save/SaveService.hpp>
#include <illusion/save/SaveSystem.hpp>
#include <illusion/ui/UiComponents.hpp>
#include <illusion/ui/UiWidgets.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace illusion;
using namespace illusion::editor;
using namespace illusion::test;

namespace
{

std::filesystem::path shooterAssets()
{
    return utf8Path(ILLUSION_SAMPLES_DIR) / "shooter" / "assets";
}

std::string readText(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    REQUIRE_MESSAGE(file.good(), path.string());
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

shooter::Arsenal shippedArsenal()
{
    Expected<shooter::Arsenal, std::string> arsenal =
        shooter::parseWeapons(readText(shooterAssets() / "data" / "weapons.json"));
    REQUIRE_MESSAGE(arsenal.hasValue(), (arsenal ? std::string() : arsenal.error()));
    return *arsenal;
}

// weapons.json with @p from replaced by @p to.
std::string weaponsWith(std::string_view from, std::string_view to)
{
    std::string text = readText(shooterAssets() / "data" / "weapons.json");
    const usize at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

std::string parseError(std::string_view json)
{
    const Expected<shooter::Arsenal, std::string> arsenal = shooter::parseWeapons(json);
    REQUIRE_FALSE(arsenal.hasValue());
    return arsenal.error();
}

f32 angleBetween(const Vec3& a, const Vec3& b)
{
    return std::acos(std::clamp(glm::dot(glm::normalize(a), glm::normalize(b)), -1.0f, 1.0f));
}

} // namespace

TEST_CASE("the shooter's weapons.json holds a rifle and a pistol with their tuning in radians and seconds")
{
    const shooter::Arsenal arsenal = shippedArsenal();
    REQUIRE(arsenal.count == 2);
    const shooter::WeaponSpec& rifle = arsenal.weapons[0];
    const shooter::WeaponSpec& pistol = arsenal.weapons[1];
    CHECK(rifle.label() == "rifle");
    CHECK(pistol.label() == "pistol");
    CHECK(rifle.automatic);
    CHECK_FALSE(pistol.automatic);
    CHECK(rifle.interval == doctest::Approx(0.1));
    CHECK(rifle.magazine == 30);
    CHECK(rifle.reserve == 120);
    CHECK(rifle.aimFieldOfView == doctest::Approx(45.0 * std::numbers::pi / 180.0));
    CHECK(rifle.hipSpread == doctest::Approx(2.5 * std::numbers::pi / 180.0));
    CHECK(pistol.interval == doctest::Approx(0.2));
}

TEST_CASE("weapons.json problems are reported with the JSON path of the value")
{
    CHECK(parseError("{").find("1:") == 0);
    CHECK(parseError(R"({"format":"shooter.weapons","version":2,"weapons":[]})") ==
          "/format: expected \"shooter.weapons\" version 1");
    CHECK(parseError(R"({"format":"shooter.weapons","version":1,"weapons":[]})") ==
          "/weapons: expected an array of 1 to 4 weapons");
    CHECK(parseError(weaponsWith(R"("magazine": 30)", R"("magazine": 0)")) ==
          "/weapons/0/magazine: expected a whole number from 1 to 1000");
    CHECK(parseError(weaponsWith(R"("hip": 1.8)", R"("hip": "wide")")) ==
          "/weapons/1/spread/hip: expected a number from 0 to 45");
    CHECK(parseError(weaponsWith(R"("max": 5.0)", R"("max": 1.0)")) ==
          "/weapons/0/spread/max: must not be less than hip and aim");
    CHECK(parseError(weaponsWith(R"("name": "pistol")", R"("name": "rifle")")) ==
          "/weapons/1/name: 'rifle' is taken");
    CHECK(parseError(weaponsWith(R"("name": "rifle")", R"("name": "a-name-that-is-too-long")")) ==
          "/weapons/0/name: expected a name of 1 to 15 bytes");
}

TEST_CASE("a weapon fires at its rate, empties its magazine into a reload and refills it from the reserve")
{
    const shooter::WeaponSpec rifle = shippedArsenal().weapons[0];
    shooter::WeaponState state = shooter::makeWeaponState(rifle);
    Random random(7);
    const Vec3 forward(0.0f, 0.0f, -1.0f);
    REQUIRE(shooter::fireWeapon(rifle, state, forward, random).has_value());
    CHECK(state.ammo == 29);
    CHECK_FALSE(shooter::fireWeapon(rifle, state, forward, random).has_value());
    shooter::stepWeapon(rifle, state, rifle.interval, false);
    CHECK(shooter::fireWeapon(rifle, state, forward, random).has_value());

    while (state.ammo > 0)
    {
        shooter::stepWeapon(rifle, state, rifle.interval, false);
        REQUIRE(shooter::fireWeapon(rifle, state, forward, random).has_value());
    }
    CHECK(state.reloadLeft == doctest::Approx(rifle.reloadSeconds));
    CHECK_FALSE(shooter::canFire(state));
    shooter::stepWeapon(rifle, state, rifle.reloadSeconds - 0.1f, false);
    CHECK(state.ammo == 0);
    shooter::stepWeapon(rifle, state, 0.2f, false);
    CHECK(state.ammo == 30);
    CHECK(state.reserve == 90);
}

TEST_CASE("a reload takes only what the reserve holds and does not start with a full magazine or no reserve")
{
    const shooter::WeaponSpec pistol = shippedArsenal().weapons[1];
    shooter::WeaponState state = shooter::makeWeaponState(pistol);
    CHECK_FALSE(shooter::startReload(pistol, state));
    state.ammo = 2;
    state.reserve = 4;
    CHECK(shooter::startReload(pistol, state));
    shooter::stepWeapon(pistol, state, pistol.reloadSeconds, false);
    CHECK(state.ammo == 6);
    CHECK(state.reserve == 0);
    CHECK_FALSE(shooter::startReload(pistol, state));
}

TEST_CASE("shots leave within the spread cone, which grows per shot and settles back to the aimed rest")
{
    const shooter::WeaponSpec rifle = shippedArsenal().weapons[0];
    const Vec3 forward = glm::normalize(Vec3(0.3f, -0.1f, -1.0f));
    Random random(11);
    for (int i = 0; i < 200; ++i)
    {
        CHECK(angleBetween(shooter::spreadDirection(forward, rifle.hipSpread, random), forward) <=
              rifle.hipSpread + 1e-4f);
    }
    CHECK(shooter::spreadDirection(forward, 0.0f, random) == forward);

    shooter::WeaponState state = shooter::makeWeaponState(rifle);
    const std::optional<shooter::Shot> shot = shooter::fireWeapon(rifle, state, forward, random);
    REQUIRE(shot.has_value());
    CHECK(state.spread == doctest::Approx(rifle.hipSpread + rifle.spreadPerShot));
    CHECK(shot->recoilPitch == doctest::Approx(rifle.recoilPitch));
    CHECK(std::abs(shot->recoilYaw) <= rifle.recoilYaw);
    shooter::stepWeapon(rifle, state, 10.0f, true);
    CHECK(state.spread == doctest::Approx(rifle.aimSpread));
}

TEST_CASE("the same seed fires the same shots")
{
    const shooter::WeaponSpec rifle = shippedArsenal().weapons[0];
    Random first(3);
    Random second(3);
    shooter::WeaponState a = shooter::makeWeaponState(rifle);
    shooter::WeaponState b = shooter::makeWeaponState(rifle);
    const Vec3 forward(0.0f, 0.0f, -1.0f);
    CHECK(shooter::fireWeapon(rifle, a, forward, first)->direction ==
          shooter::fireWeapon(rifle, b, forward, second)->direction);
}

namespace
{

// How a RangeFixture differs from the committed project.
struct RangeOptions
{
    std::string weapons{};              // replaces weapons.json when not empty
    std::string enemies{};              // replaces enemies.json when not empty
    std::string dialogue{};             // replaces dialogue.json when not empty
    std::vector<std::string> without{}; // entities destroyed before the game starts
    std::string missions{};             // replaces missions.json when not empty
    std::string scene = "assets:/scenes/range.scene";
    std::string mapping{}; // written as assets/mapping.json when not empty
    // Files of the pack folder assets/external: a path in it and the bytes.
    std::vector<std::pair<std::string, std::string>> external{};
    bool thumbnails = false; // saves get a small slot image
    bool ownerPack = false;  // copies the owner's pack folder assets/external (git-ignored) too
};

// The enemies of the range but @p kept.
std::vector<std::string> enemiesBut(std::string_view kept)
{
    std::vector<std::string> without;
    for (const std::string_view enemy : {"Soldier", "Mech", "Creature"})
    {
        if (enemy != kept)
        {
            without.emplace_back(enemy);
        }
    }
    return without;
}

// The range scene with the shooter module in fixed-step Play mode, in a project with every committed asset
// and setting of the shooter.
struct RangeFixture
{
    explicit RangeFixture(const RangeOptions& options = {})
    {
        reflectRenderComponents();
        reflectAudioComponents();
        registerAnimationComponents(ComponentRegistry::instance());
        registerSaveComponents();
        registerFootstepsComponents();
        registerPlayerSpawnComponents();
        const std::filesystem::path assets = base.directory.path / "project" / "assets";
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(shooterAssets()))
        {
            if (entry.is_directory() && (options.ownerPack || entry.path().filename() != "external"))
            {
                std::filesystem::copy(entry.path(), assets / entry.path().filename(),
                                      std::filesystem::copy_options::recursive |
                                          std::filesystem::copy_options::overwrite_existing);
            }
        }
        std::filesystem::copy(
            shooterAssets().parent_path() / "settings", base.directory.path / "project" / "settings",
            std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        if (!options.weapons.empty())
        {
            std::ofstream(assets / "data" / "weapons.json", std::ios::binary | std::ios::trunc)
                << options.weapons;
        }
        if (!options.enemies.empty())
        {
            std::ofstream(assets / "data" / "enemies.json", std::ios::binary | std::ios::trunc)
                << options.enemies;
        }
        if (!options.dialogue.empty())
        {
            std::ofstream(assets / "data" / "dialogue.json", std::ios::binary | std::ios::trunc)
                << options.dialogue;
        }
        if (!options.missions.empty())
        {
            std::ofstream(assets / "data" / "missions.json", std::ios::binary | std::ios::trunc)
                << options.missions;
        }
        if (!options.mapping.empty())
        {
            std::ofstream(assets / "mapping.json", std::ios::binary | std::ios::trunc) << options.mapping;
        }
        for (const auto& [path, bytes] : options.external)
        {
            const std::filesystem::path target = assets / "external" / utf8Path(path);
            std::filesystem::create_directories(target.parent_path());
            std::ofstream(target, std::ios::binary | std::ios::trunc) << bytes;
        }
        ok(editor(), "scene.open", std::format(R"({{"path":"{}"}})", options.scene));
        for (const std::string& name : options.without)
        {
            ok(editor(), "entity.destroy", std::format(R"({{"entities":["/{}"]}})", name));
        }
        streamer =
            std::make_unique<AssetStreamer>(editor().files(), jobs, AssetStreamerDesc{.cacheMount = ""});
        play = std::make_unique<PlaySession>(
            *base.editor,
            PlaySessionDesc{.jobs = &jobs, .streamer = streamer.get(), .audioOutput = AudioOutput::Offline});
        if (options.thumbnails)
        {
            play->setSaveThumbnail([](SaveThumbnail& thumbnail) {
                thumbnail.width = 4;
                thumbnail.height = 4;
                thumbnail.rgba.assign(4 * 4 * 4, std::byte{0x80});
                return true;
            });
        }
        const Expected<std::string, CommandError> loaded = play->loadModule(SHOOTER_MODULE);
        REQUIRE_MESSAGE(loaded.hasValue(), (loaded ? std::string() : loaded.error().message));
        ok(editor(), "play.start", R"({"fixedStep":true})");
        world().query<const shooter::Player>().each(
            [this](Entity entity, const shooter::Player&) { self = entity; });
        // The main menu has no player.
        REQUIRE((options.scene == shooter::kMenuScene || world().isAlive(self)));
        world().query<const Name>().each(
            [this](Entity entity, const Name& name) { names[name.value] = entity; });
    }

    ~RangeFixture()
    {
        play->stop();
        (void)play->unloadModule("shooter");
    }

    RangeFixture(const RangeFixture&) = delete;
    RangeFixture& operator=(const RangeFixture&) = delete;

    EditorContext& editor() { return *base.editor; }
    World& world() { return play->game()->world(); }
    const shooter::Player& player() { return world().get<shooter::Player>(self); }

    Entity named(std::string_view name)
    {
        const auto found = names.find(std::string(name));
        REQUIRE_MESSAGE(found != names.end(), std::string(name));
        return found->second;
    }

    void step(u32 steps = 1) { ok(editor(), "play.step", std::format(R"({{"steps":{}}})", steps)); }

    EditorFixture base;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    std::unique_ptr<AssetStreamer> streamer;
    std::unique_ptr<PlaySession> play;
    Entity self{};
    std::map<std::string, Entity, std::less<>> names;
};

// What one run of the autoplay track saw.
struct RangeRun
{
    std::map<std::string, u32, std::less<>> targetHits; // by target name
    u32 shots = 0;
    u32 hits = 0;
    u32 rolls = 0;
    u32 rifleAmmoAfterBurst = 0;
    bool aimCameraLive = false; // the brain showed the Aim Camera during the burst
    bool reloading = false;     // the rifle reloaded after R
    shooter::WeaponState rifleAfterReload{};
    Vec3 afterStrafe{0.0f};    // the Player's position when D was released
    bool pistolInHand = false; // after 2: weapon 1, its model shown and the rifle's hidden
    shooter::WeaponState pistolAfterShots{};
    f32 sprintSpeed = 0.0f; // while Shift and W were held
    bool rolling = false;   // just after Space
    bool crouching = false;
    f32 crouchSpeed = 0.0f;
    f32 shoulderSide = 0.0f; // of the Shoulder Camera's spring arm at the end
    Vec3 end{0.0f};
    Vec3 aimPoint{0.0f};
};

f32 flatSpeed(const Vec3& velocity)
{
    return glm::length(Vec2(velocity.x, velocity.z));
}

RangeRun runRange()
{
    RangeFixture f({.without = enemiesBut("")});
    const JsonDocument track =
        JsonDocument::parse(readText(shooterAssets() / "data" / "autoplay" / "range.json")).value();
    REQUIRE(track.root().find("format").asString() == "shooter.autoplay");
    const u32 steps = static_cast<u32>(track.root().find("steps").asU64().value_or(0));
    const JsonValue events = track.root().find("events");
    const Entity body = f.named("Player");
    const Entity view = f.named("Camera");
    const Entity aimCamera = f.named("Aim Camera");
    RangeRun run;
    u32 next = 0;
    for (u32 frame = 0; frame < steps; ++frame)
    {
        while (next < events.size() && events[next].find("frame").asU64() == std::optional<u64>(frame))
        {
            std::string params;
            REQUIRE(events[next].find("inject").write(params).hasValue());
            ok(f.editor(), "input.inject", params);
            ++next;
        }
        f.step();
        const shooter::Player& player = f.player();
        const CharacterMovementState& moved = f.world().get<CharacterMovementState>(body);
        switch (frame)
        {
        case 79:
            run.rifleAmmoAfterBurst = player.weapons[0].ammo;
            run.aimCameraLive = f.world().get<CameraBrainState>(view).live == aimCamera;
            break;
        case 120:
            run.reloading = player.weapons[0].reloadLeft > 0.0f;
            break;
        case 249:
            run.rifleAfterReload = player.weapons[0];
            run.afterStrafe = f.world().get<Transform>(body).position;
            break;
        case 270:
            run.pistolInHand = player.weapon == 1 && isEnabledInHierarchy(f.world(), f.named("pistol")) &&
                               !isEnabledInHierarchy(f.world(), f.named("rifle"));
            break;
        case 370:
            run.pistolAfterShots = player.weapons[1];
            break;
        case 430:
            run.sprintSpeed = flatSpeed(moved.velocity);
            break;
        case 445:
            run.rolling = player.rollLeft > 0.0f;
            break;
        case 580:
            run.crouching = moved.crouching;
            run.crouchSpeed = flatSpeed(moved.velocity);
            break;
        default:
            break;
        }
    }
    const shooter::Player& player = f.player();
    for (const std::string_view name : {"Target Near", "Target Right", "Target Far"})
    {
        run.targetHits[std::string(name)] = f.world().get<shooter::Target>(f.named(name)).hits;
    }
    run.shots = player.shots;
    run.hits = player.hits;
    run.rolls = player.rolls;
    run.shoulderSide = f.world().get<CameraSpringArm>(f.named("Shoulder Camera")).side;
    run.end = f.world().get<Transform>(body).position;
    run.aimPoint = player.aimPoint;
    return run;
}

} // namespace

TEST_CASE(
    "the shooter's autoplay hits the range's targets with both weapons, reloads and moves, the same twice")
{
    const RangeRun first = runRange();
    // The rifle's burst: half a second at 600 rounds a minute, aimed through the Aim Camera.
    CHECK(first.aimCameraLive);
    CHECK(first.rifleAmmoAfterBurst < 30);
    CHECK(first.rifleAmmoAfterBurst >= 23);
    CHECK(first.targetHits.at("Target Near") > 0);
    CHECK(first.reloading);
    CHECK(first.rifleAfterReload.ammo == 30);
    CHECK(first.rifleAfterReload.reserve == 120 - (30 - first.rifleAmmoAfterBurst));
    // Two seconds of strafing right at the walk speed.
    CHECK(first.afterStrafe.x == doctest::Approx(6.0).epsilon(0.1));
    CHECK(std::abs(first.afterStrafe.z) < 0.1f);
    CHECK(first.pistolInHand);
    CHECK(first.pistolAfterShots.ammo == 9);
    CHECK(first.targetHits.at("Target Right") > 0);
    CHECK(first.targetHits.at("Target Far") == 0);
    CHECK(first.shots == 30 - first.rifleAmmoAfterBurst + 3);
    CHECK(first.hits == first.targetHits.at("Target Near") + first.targetHits.at("Target Right"));
    CHECK(first.sprintSpeed == doctest::Approx(6.0).epsilon(0.05));
    CHECK(first.rolling);
    CHECK(first.rolls == 1);
    CHECK(first.crouching);
    CHECK(first.crouchSpeed == doctest::Approx(1.5).epsilon(0.05));
    CHECK(first.shoulderSide == doctest::Approx(-1.0));
    CHECK(first.end.z < -8.0f);

    const RangeRun second = runRange();
    CHECK(second.targetHits == first.targetHits);
    CHECK(second.shots == first.shots);
    CHECK(second.hits == first.hits);
    CHECK(second.end == first.end);
    CHECK(second.aimPoint == first.aimPoint);
}

TEST_CASE("the shooter's module reads its weapons from weapons.json, finds its three enemies and starts "
          "unarmed when "
          "the file is broken")
{
    {
        RangeFixture f;
        CHECK(f.world().get<shooter::Combat>(f.self).enemies == 3);
        const shooter::Arsenal& arsenal = f.world().get<shooter::Arsenal>(f.self);
        REQUIRE(arsenal.count == 2);
        CHECK(arsenal.weapons[0].label() == "rifle");
        CHECK(arsenal.weapons[1].magazine == 12);
        f.step();
        CHECK(f.player().weaponsReady == 2);
        CHECK(f.player().weapons[0].ammo == 30);
    }
    RangeFixture broken({.weapons = weaponsWith(R"("magazine": 30)", R"("magazine": 0)")});
    CHECK(broken.world().get<shooter::Arsenal>(broken.self).count == 0);
    broken.step(10);
    CHECK(broken.player().weaponsReady == 0);
    CHECK(broken.player().shots == 0);
}

TEST_CASE("the shooter's player plays the mannequin's clips retargeted and its graph through its layers")
{
    RangeFixture f;
    const JsonDocument validated =
        ok(f.editor(), "animation.validate", R"({"path":"assets:/animations/player.animgraph"})");
    CHECK(validated.root().find("valid").asBool() == true);
    CHECK(validated.root().find("layers").asU64() == 3);
    const JsonDocument retarget = ok(
        f.editor(), "animation.retarget",
        R"({"clip":"assets:/animations/mannequin.gltf#animation/walk","skeleton":"assets:/models/player.gltf#skin/0"})");
    CHECK(retarget.root().find("retargeted").asBool() == true);
    CHECK(retarget.root().find("unpaired").size() == 0);
    CHECK(retarget.root().find("heightRatio").asF64().value_or(0.0) ==
          doctest::Approx(1.0 / 1.12).epsilon(0.01));

    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Right","down":true}]})");
    f.step(30);
    const JsonDocument status = ok(f.editor(), "animation.status", R"({"entity":"/Player/Body"})");
    CHECK(status.root().pointer("/animators/0/graphLoaded").asBool() == true);
    CHECK(status.root().pointer("/animators/0/posed").asBool() == true);
    CHECK(status.root().pointer("/animators/0/layers/0/state").asString() == "locomotion");
    CHECK(status.root().pointer("/animators/0/layers/1/state").asString() == "raised");
    CHECK(status.root().pointer("/animators/0/layers/2/state").asString() == "steady");
    CHECK(f.world().get<Aim>(f.named("Body")).weight == doctest::Approx(1.0));
}

TEST_CASE(
    "every action of the shooter's player is bound on the keyboard or mouse and on a gamepad, with glyphs")
{
    RangeFixture f;
    const InputActions& actions = f.play->game()->actions();
    for (const std::string_view name :
         {"Move", "Sprint", "Crouch", "Roll", "Aim", "Fire", "Reload", "Swap Shoulder", "Interact"})
    {
        CAPTURE(name);
        const std::optional<ActionId> action = actions.findAction(name);
        REQUIRE(action.has_value());
        bool desktop = false;
        bool gamepad = false;
        for (const InputBinding& binding : actions.bindings(*action))
        {
            (binding.isGamepad() ? gamepad : desktop) = true;
            if (binding.isGamepad())
            {
                CHECK_FALSE(glyphId(binding, GamepadFamily::PlayStation).empty());
            }
            CHECK_FALSE(glyphLabel(binding, GamepadFamily::Xbox).empty());
        }
        CHECK(desktop);
        CHECK(gamepad);
    }
    for (const std::string_view name : {"Look", "Weapon 1", "Weapon 2"})
    {
        CHECK(actions.findAction(name).has_value());
    }
    CHECK(actions.findAction("Look Stick").has_value());
    CHECK(actions.findAction("Next Weapon").has_value());
}

namespace
{

// The world-space position of @p joint of @p entity's Animator, as the last update posed it.
Vec3 jointPosition(RangeFixture& f, Entity entity, std::string_view joint)
{
    const AnimationWorld* animation = f.play->game()->animation();
    REQUIRE(animation != nullptr);
    const u32 slot = f.world().get<AnimationPose>(entity).slot;
    const Skeleton* skeleton = animation->skeleton(slot);
    REQUIRE(skeleton != nullptr);
    const i32 index = findRigJoint(*skeleton, joint);
    REQUIRE(index >= 0);
    const Mat4 model = animation->jointMatrices(slot)[static_cast<usize>(index)];
    return Vec3(f.world().get<Transform>(entity).matrix() * model[3]);
}

// How far the left hand of @p model is from the grip of the weapon named @p weapon, in metres.
f32 gripGap(RangeFixture& f, Entity model, std::string_view weapon)
{
    const Entity grip = shooter::childNamed(f.world(), f.named(weapon), shooter::kGripName);
    REQUIRE(f.world().isAlive(grip));
    return glm::length(jointPosition(f, model, "hand_l") - f.world().get<Transform>(grip).position);
}

} // namespace

TEST_CASE("the shooter's characters hold the grip of the weapon in hand with the left hand: idle, walking, "
          "aiming, firing, reloading and with the pistol, and let go through a roll")
{
    RangeFixture f({.without = enemiesBut("Soldier")});
    constexpr f32 kReach = 0.01f; // metres
    const Entity body = f.named("Body");
    const Entity hand = shooter::childNamed(f.world(), body, shooter::kLeftHandName);
    REQUIRE(f.world().isAlive(hand));
    f.step(30);
    CHECK(gripGap(f, body, "rifle") < kReach);
    CHECK(f.world().get<TwoBoneIk>(hand).target ==
          shooter::childNamed(f.world(), f.named("rifle"), shooter::kGripName));

    ok(f.editor(), "input.inject", R"({"keys":[{"key":"W","down":true}]})");
    f.step(40);
    CHECK(gripGap(f, body, "rifle") < kReach);
    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Right","down":true}]})");
    f.step(20);
    CHECK(gripGap(f, body, "rifle") < kReach);
    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Left","down":true}]})");
    f.step(10);
    CHECK(f.player().shots > 0);
    CHECK(gripGap(f, body, "rifle") < kReach);
    ok(f.editor(), "input.inject",
       R"({"keys":[{"key":"W","down":false},{"key":"R","down":true}],"mouseButtons":[{"button":"Left","down":false},{"button":"Right","down":false}]})");
    f.step(10);
    CHECK(f.player().weapons[0].reloadLeft > 0.0f);
    CHECK(gripGap(f, body, "rifle") < kReach);
    ok(f.editor(), "input.inject", R"({"keys":[{"key":"R","down":false}]})");
    f.step(140);

    ok(f.editor(), "input.inject", R"({"keys":[{"key":"Num2","down":true}]})");
    f.step(10);
    ok(f.editor(), "input.inject", R"({"keys":[{"key":"Num2","down":false}]})");
    f.step(10);
    REQUIRE(f.player().weapon == 1);
    CHECK(f.world().get<TwoBoneIk>(hand).target ==
          shooter::childNamed(f.world(), f.named("pistol"), shooter::kGripName));
    CHECK(gripGap(f, body, "pistol") < kReach);

    ok(f.editor(), "input.inject", R"({"keys":[{"key":"Space","down":true}]})");
    f.step(12);
    CHECK(f.player().rollLeft > 0.0f);
    CHECK(f.world().get<TwoBoneIk>(hand).weight < 0.3f);
    ok(f.editor(), "input.inject", R"({"keys":[{"key":"Space","down":false}]})");
    f.step(60);
    CHECK(f.world().get<TwoBoneIk>(hand).weight > 0.99f);
    CHECK(gripGap(f, body, "pistol") < kReach);

    // The soldier holds its rifle the same way.
    CHECK(gripGap(f, f.named("Soldier"), "Soldier Rifle") < kReach);
}

TEST_CASE("the shooter wants the cursor captured only in a game without a menu, loading screen or "
          "mission-complete panel")
{
    shooter::Ui ui;
    CHECK(shooter::wantsCursorCapture(ui, true));
    CHECK_FALSE(shooter::wantsCursorCapture(ui, false)); // the main menu's backdrop has no player
    for (const shooter::Screen screen :
         {shooter::Screen::MainMenu, shooter::Screen::Pause, shooter::Screen::Settings,
          shooter::Screen::Controls, shooter::Screen::Slots})
    {
        ui.screen = screen;
        CHECK_FALSE(shooter::wantsCursorCapture(ui, true));
    }
    ui.screen = shooter::Screen::None;
    ui.loadingShown = true;
    CHECK_FALSE(shooter::wantsCursorCapture(ui, true));
    ui.loadingShown = false;
    ui.completeShown = true;
    CHECK_FALSE(shooter::wantsCursorCapture(ui, true));
    ui.completeShown = false;
    ui.changing = true;
    CHECK_FALSE(shooter::wantsCursorCapture(ui, true));
}

namespace
{

shooter::Roster shippedRoster()
{
    Expected<shooter::Roster, std::string> roster =
        shooter::parseEnemies(readText(shooterAssets() / "data" / "enemies.json"));
    REQUIRE_MESSAGE(roster.hasValue(), (roster ? std::string() : roster.error()));
    return *roster;
}

// enemies.json with @p from replaced by @p to.
std::string enemiesWith(std::string_view from, std::string_view to)
{
    std::string text = readText(shooterAssets() / "data" / "enemies.json");
    const usize at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

std::string enemiesError(std::string_view json)
{
    const Expected<shooter::Roster, std::string> roster = shooter::parseEnemies(json);
    REQUIRE_FALSE(roster.hasValue());
    return roster.error();
}

} // namespace

TEST_CASE("the shooter's enemies.json holds the player's health and the tuning of the soldier, the mech and "
          "the creature in radians and seconds")
{
    const shooter::Roster roster = shippedRoster();
    CHECK(roster.player.health == doctest::Approx(100.0));
    CHECK(roster.player.regenDelay == doctest::Approx(5.0));
    CHECK(roster.player.zones.bodyMultiplier == doctest::Approx(1.0));
    REQUIRE(roster.count == 3);
    const shooter::EnemySpec& soldier = roster.enemies[0];
    CHECK(soldier.label() == "soldier");
    CHECK(soldier.brain == shooter::EnemyBrain::Soldier);
    CHECK(soldier.zones.weakPointMultiplier == doctest::Approx(1.0));
    CHECK(soldier.health == doctest::Approx(100.0));
    CHECK(soldier.zones.headMultiplier == doctest::Approx(2.0));
    CHECK(soldier.runSpeed > soldier.walkSpeed);
    CHECK(soldier.turnRate == doctest::Approx(2.0 * std::numbers::pi));
    CHECK(soldier.cover.maxAngle == doctest::Approx(std::numbers::pi / 3.0));
    CHECK(soldier.weapon.interval == doctest::Approx(60.0 / 450.0));
    CHECK(soldier.weapon.burst == 3);
    CHECK(soldier.weapon.spread == doctest::Approx(1.2 * std::numbers::pi / 180.0));

    const shooter::EnemySpec& mech = roster.enemies[1];
    CHECK(mech.label() == "mech");
    CHECK(mech.brain == shooter::EnemyBrain::Mech);
    // Armoured: a body hit counts a quarter, the sensor head and the vents on its back count more.
    CHECK(mech.zones.bodyMultiplier < 1.0f);
    CHECK(mech.zones.headMultiplier > 1.0f);
    CHECK(mech.zones.weakPointMultiplier > 1.0f);
    CHECK(mech.runSpeed < soldier.walkSpeed + 1.0f);
    CHECK(mech.weapon.burst == 6);
    CHECK(mech.weapon.aimSeconds == doctest::Approx(1.2));
    CHECK(mech.mech.range == doctest::Approx(16.0));
    CHECK(mech.mech.staggerDamage == doctest::Approx(150.0));
    CHECK(mech.mech.deathSeconds == doctest::Approx(2.5));

    const shooter::EnemySpec& creature = roster.enemies[2];
    CHECK(creature.label() == "creature");
    CHECK(creature.brain == shooter::EnemyBrain::Creature);
    CHECK(creature.runSpeed > 6.0f); // faster than the player sprints
    CHECK(creature.melee.reach < creature.melee.lungeRange);
    CHECK(creature.melee.flankAngle == doctest::Approx(70.0 * std::numbers::pi / 180.0));
}

TEST_CASE("enemies.json problems are reported with the JSON path of the value")
{
    CHECK(enemiesError("[").find("1:") == 0);
    CHECK(enemiesError(R"({"format":"shooter.enemies","version":2})") ==
          "/format: expected \"shooter.enemies\" version 1");
    CHECK(enemiesError(enemiesWith(R"("health": 100,)", R"("health": 0,)")) ==
          "/player/health: expected a number from 1 to 10000");
    CHECK(enemiesError(enemiesWith(R"("burst": 3)", R"("burst": 0)")) ==
          "/enemies/0/weapon/burst: expected a whole number from 1 to 1000");
    CHECK(enemiesError(enemiesWith(R"("maxAngle": 60)", R"("maxAngle": "wide")")) ==
          "/enemies/0/cover/maxAngle: expected a number from 0 to 180");
    CHECK(enemiesError(enemiesWith(R"("name": "soldier")", R"("name": "")")) ==
          "/enemies/0/name: expected a name of 1 to 15 bytes");
    CHECK(enemiesError(enemiesWith(R"("brain": "mech")", R"("brain": "tank")")) ==
          "/enemies/1/brain: expected \"soldier\", \"mech\" or \"creature\"");
    CHECK(enemiesError(enemiesWith(R"("weakPointMultiplier": 2.5)", R"("weakPointMultiplier": -1)")) ==
          "/enemies/1/weakPointMultiplier: expected a number from 0 to 100");
    CHECK(enemiesError(enemiesWith(R"("staggerDamage": 150)", R"("staggerDamage": 0)")) ==
          "/enemies/1/mech/staggerDamage: expected a number from 1 to 10000");
    CHECK(enemiesError(enemiesWith(R"("reach": 1.4)", R"("reach": 5)")) ==
          "/enemies/2/melee/reach: must not be more than lungeRange");
    CHECK(enemiesError(enemiesWith(R"("brain": "creature")", R"("brain": "mech")")) ==
          "/enemies/2/weapon/damage: expected a number from 0 to 10000");
    CHECK(enemiesError(R"({"format":"shooter.enemies","version":1,"player":{"health":1,"regenDelay":0,)"
                       R"("regenPerSecond":0,"headMultiplier":1},"enemies":[]})") ==
          "/enemies: expected an array of 1 to 8 enemies");
}

TEST_CASE("damage removes health once, the hit that empties it kills, and health comes back after the delay")
{
    shooter::Health health = shooter::makeHealth(
        100.0f, 2.0f, 10.0f, {.headMultiplier = 2.0f, .bodyMultiplier = 1.0f, .weakPointMultiplier = 1.0f});
    CHECK(shooter::hitMultiplier(health.zones, BodyPart::fromName("torso")) == doctest::Approx(1.0));
    CHECK(shooter::hitMultiplier(health.zones, shooter::kHeadPart) == doctest::Approx(2.0));
    CHECK(shooter::applyDamage(health, 0.0f).applied == 0.0f);
    CHECK(health.hits == 0);
    const shooter::DamageResult first = shooter::applyDamage(health, 30.0f);
    CHECK(first.applied == doctest::Approx(30.0));
    CHECK_FALSE(first.killed);
    shooter::stepHealth(health, 1.9f);
    CHECK(health.current == doctest::Approx(70.0));
    shooter::stepHealth(health, 0.1f);
    shooter::stepHealth(health, 1.0f);
    CHECK(health.current == doctest::Approx(81.0));
    shooter::stepHealth(health, 100.0f);
    CHECK(health.current == doctest::Approx(100.0));

    const shooter::DamageResult fatal = shooter::applyDamage(health, 250.0f);
    CHECK(fatal.applied == doctest::Approx(100.0));
    CHECK(fatal.killed);
    CHECK(health.dead);
    CHECK(health.current == 0.0f);
    CHECK(health.taken == doctest::Approx(130.0));
    const shooter::DamageResult again = shooter::applyDamage(health, 10.0f);
    CHECK(again.applied == 0.0f);
    CHECK_FALSE(again.killed);
    shooter::stepHealth(health, 100.0f);
    CHECK(health.current == 0.0f);
    CHECK(health.hits == 2);
}

TEST_CASE(
    "a soldier takes the nearest free cover point that hides it from the threat and is not too close to it")
{
    const shooter::CoverSpec spec{
        .radius = 15.0f, .minDistance = 6.0f, .maxAngle = std::numbers::pi_v<f32> / 3.0f};
    const Vec3 threat(0.0f, 0.0f, 0.0f);
    const std::array<shooter::CoverPoint, 5> points{{
        {.position = {-2.0f, 0.0f, -20.0f}, .facing = {0.0f, 0.0f, 1.0f}}, // hides from the threat
        {.position = {1.0f, 0.0f, -18.0f}, .facing = {0.0f, 0.0f, -1.0f}}, // faces away from the threat
        {.position = {0.0f, 0.0f, -4.0f}, .facing = {0.0f, 0.0f, 1.0f}},   // too close to the threat
        {.position = {6.0f, 0.0f, -26.0f}, .facing = {0.0f, 0.0f, 1.0f}},  // hides, farther away
        {.position = {0.0f, 0.0f, -60.0f}, .facing = {0.0f, 0.0f, 1.0f}},  // out of reach
    }};
    const Vec3 soldier(1.0f, 0.0f, -22.0f);
    CHECK(shooter::chooseCover(points, 0, soldier, threat, spec) == std::optional<u32>(0));
    CHECK(shooter::chooseCover(points, 1u, soldier, threat, spec) == std::optional<u32>(3));
    CHECK(shooter::chooseCover(points, 1u | 8u, soldier, threat, spec) == std::nullopt);
    CHECK(shooter::chooseCover({}, 0, soldier, threat, spec) == std::nullopt);
    // From behind, the threat sees the back of every point that faces +z.
    CHECK(shooter::chooseCover(points, 0, soldier, Vec3(0.0f, 0.0f, -40.0f), spec) == std::optional<u32>(1));
}

namespace
{

// Plays the scripted input track @p name (assets/data/autoplay) on @p f, calling @p observe after each step.
void playTrack(RangeFixture& f, std::string_view name, const std::function<void(u32)>& observe)
{
    const JsonDocument track =
        JsonDocument::parse(readText(shooterAssets() / "data" / "autoplay" / std::string(name))).value();
    REQUIRE(track.root().find("format").asString() == "shooter.autoplay");
    const u32 steps = static_cast<u32>(track.root().find("steps").asU64().value_or(0));
    const JsonValue events = track.root().find("events");
    u32 next = 0;
    for (u32 frame = 0; frame < steps; ++frame)
    {
        while (next < events.size() && events[next].find("frame").asU64() == std::optional<u64>(frame))
        {
            std::string params;
            REQUIRE(events[next].find("inject").write(params).hasValue());
            ok(f.editor(), "input.inject", params);
            ++next;
        }
        f.step();
        observe(frame);
    }
}

// What one run of a fight track saw; frames are -1 until it happened.
struct FightRun
{
    i32 heard = -1;     // the soldier heard the player
    i32 saw = -1;       // and saw them
    i32 inCover = -1;   // reached its cover point
    i32 fired = -1;     // fired its first shot
    i32 hitPlayer = -1; // first hit the player
    i32 soldierDied = -1;
    i32 playerDied = -1;
    std::string reactionAfterHit; // the soldier's reaction layer after the player first hit it
    std::string playerReaction;   // the player's reaction layer after the soldier first hit them
    u32 soldierShots = 0;
    u32 soldierHits = 0;
    u32 enemyHits = 0; // the player's shots that hurt the soldier
    u32 headHits = 0;
    f32 lowestPlayerHealth = 100.0f;
    f32 soldierHealth = 0.0f;
    shooter::Outcome outcome = shooter::Outcome::Fighting;
    f32 endedAt = 0.0f;
    u32 kills = 0;
    bool soldierTreeOn = true;
    bool soldierRagdoll = false; // active, and simulated by physics
    bool playerRagdoll = false;
    Vec3 soldierHips{0.0f}; // world-space hips at the end
    Vec3 playerHips{0.0f};
    Vec3 soldierEnd{0.0f};
};

std::string reactionState(RangeFixture& f, std::string_view entity)
{
    const JsonDocument status =
        ok(f.editor(), "animation.status", std::format(R"({{"entity":"{}"}})", entity));
    return std::string(status.root().pointer("/animators/0/layers/2/state").asString().value_or(""));
}

Vec3 hips(const std::span<const Mat4> joints)
{
    return joints.empty() ? Vec3(0.0f) : Vec3(joints[0][3]);
}

FightRun runFight(std::string_view track)
{
    RangeFixture f({.without = enemiesBut("Soldier")});
    const Entity soldier = f.named("Soldier");
    const Entity body = f.named("Player");
    const Entity model = f.named("Body");
    FightRun run;
    playTrack(f, track, [&](u32 frame) {
        const auto at = static_cast<i32>(frame);
        const shooter::Soldier& state = f.world().get<shooter::Soldier>(soldier);
        const shooter::Health& soldierHealth = f.world().get<shooter::Health>(soldier);
        const shooter::Health& playerHealth = f.world().get<shooter::Health>(body);
        const auto mark = [at](i32& when, bool happened) {
            if (when < 0 && happened)
            {
                when = at;
            }
        };
        mark(run.heard, state.heard);
        mark(run.saw, state.saw);
        mark(run.inCover, state.inCover);
        mark(run.fired, state.shots > 0);
        if (run.hitPlayer < 0 && state.hits > 0)
        {
            run.hitPlayer = at;
            run.playerReaction = reactionState(f, "/Player/Body");
        }
        if (run.reactionAfterHit.empty() && soldierHealth.hits > 0)
        {
            run.reactionAfterHit = reactionState(f, "/Soldier");
        }
        mark(run.soldierDied, soldierHealth.dead);
        mark(run.playerDied, playerHealth.dead);
        run.lowestPlayerHealth = std::min(run.lowestPlayerHealth, playerHealth.current);
    });
    const shooter::Soldier& state = f.world().get<shooter::Soldier>(soldier);
    const shooter::Combat& combat = f.world().get<shooter::Combat>(f.self);
    PhysicsWorld& physics = f.play->game()->physics();
    run.soldierShots = state.shots;
    run.soldierHits = state.hits;
    run.enemyHits = f.player().enemyHits;
    run.headHits = f.world().get<shooter::Health>(soldier).headHits;
    run.soldierHealth = f.world().get<shooter::Health>(soldier).current;
    run.outcome = combat.outcome;
    run.endedAt = combat.endedAt;
    run.kills = combat.kills;
    run.soldierTreeOn = f.world().get<BehaviorAgent>(soldier).enabled;
    run.soldierRagdoll = f.world().get<Ragdoll>(soldier).active && physics.hasRagdoll(soldier);
    run.playerRagdoll = f.world().get<Ragdoll>(model).active && physics.hasRagdoll(model);
    run.soldierHips = hips(physics.ragdollJoints(soldier));
    run.playerHips = hips(physics.ragdollJoints(model));
    run.soldierEnd = f.world().get<Transform>(soldier).position;
    return run;
}

void checkSame(const FightRun& first, const FightRun& second)
{
    CHECK(second.heard == first.heard);
    CHECK(second.saw == first.saw);
    CHECK(second.inCover == first.inCover);
    CHECK(second.fired == first.fired);
    CHECK(second.hitPlayer == first.hitPlayer);
    CHECK(second.soldierDied == first.soldierDied);
    CHECK(second.playerDied == first.playerDied);
    CHECK(second.soldierShots == first.soldierShots);
    CHECK(second.soldierHits == first.soldierHits);
    CHECK(second.enemyHits == first.enemyHits);
    CHECK(second.lowestPlayerHealth == first.lowestPlayerHealth);
    CHECK(second.outcome == first.outcome);
    CHECK(second.soldierEnd == first.soldierEnd);
    CHECK(second.soldierHips == first.soldierHips);
    CHECK(second.playerHips == first.playerHips);
}

} // namespace

TEST_CASE(
    "the shooter's soldier hears the player, chases, takes cover, shoots and hits, and falls as a ragdoll "
    "when the player kills it, the same twice")
{
    const FightRun first = runFight("fight_won.json");
    CAPTURE(first.heard);
    CAPTURE(first.saw);
    CAPTURE(first.inCover);
    CAPTURE(first.fired);
    CAPTURE(first.hitPlayer);
    CAPTURE(first.soldierDied);
    // The rifle round at frame 30 is heard at once; the soldier sees the player only once it has run closer.
    CHECK(first.heard >= 30);
    CHECK(first.heard < 40);
    CHECK(first.saw > first.heard + 60);
    CHECK(first.inCover > first.saw);
    CHECK(first.fired > first.inCover);
    CHECK(first.hitPlayer >= first.fired);
    CHECK(first.soldierHits > 0);
    CHECK(first.lowestPlayerHealth < 100.0f);
    CHECK(first.playerReaction == "flinch");
    // The player's single rounds hit its head over the crate; it flinches, then dies into its ragdoll.
    CHECK(first.reactionAfterHit == "flinch");
    CHECK(first.headHits > 0);
    CHECK(first.enemyHits >= 3);
    CHECK(first.soldierDied > first.hitPlayer);
    CHECK(first.soldierHealth == 0.0f);
    CHECK(first.playerDied < 0);
    CHECK(first.outcome == shooter::Outcome::Won);
    CHECK(first.kills == 1);
    CHECK(first.endedAt == doctest::Approx((first.soldierDied + 1) / 60.0).epsilon(0.02));
    CHECK_FALSE(first.soldierTreeOn);
    CHECK(first.soldierRagdoll);
    CHECK_FALSE(first.playerRagdoll);
    CHECK(first.soldierHips.y < 0.5f);
    CHECK(std::abs(first.soldierHips.z - first.soldierEnd.z) < 1.5f);

    const FightRun second = runFight("fight_won.json");
    checkSame(first, second);
}

TEST_CASE(
    "the shooter's soldier kills a player who does not fight back, who falls as a ragdoll, the same twice")
{
    const FightRun first = runFight("fight_lost.json");
    CAPTURE(first.playerDied);
    CHECK(first.inCover > first.saw);
    CHECK(first.playerDied > first.hitPlayer);
    CHECK(first.lowestPlayerHealth == 0.0f);
    CHECK(first.soldierHits >= 7);
    CHECK(first.enemyHits == 0);
    CHECK(first.soldierHealth == doctest::Approx(100.0));
    CHECK(first.outcome == shooter::Outcome::Lost);
    CHECK(first.kills == 0);
    CHECK(first.playerRagdoll);
    CHECK_FALSE(first.soldierRagdoll);
    CHECK(first.playerHips.y < 0.5f);
    CHECK(first.soldierTreeOn);

    const FightRun second = runFight("fight_lost.json");
    checkSame(first, second);
}

TEST_CASE(
    "the shooter's soldiers run their tree and perception, and a broken enemies.json leaves them unarmed")
{
    {
        RangeFixture f({.without = enemiesBut("Soldier")});
        const shooter::Combat& combat = f.world().get<shooter::Combat>(f.self);
        CHECK(combat.enemies == 1);
        CHECK(combat.coverCount == 2);
        CHECK(f.world().get<shooter::Health>(f.named("Player")).max == doctest::Approx(100.0));
        const JsonDocument graph =
            ok(f.editor(), "animation.validate", R"({"path":"assets:/animations/soldier.animgraph"})");
        CHECK(graph.root().find("valid").asBool() == true);
        CHECK(graph.root().find("layers").asU64() == 3);
        f.step(30);
        const JsonDocument status = ok(f.editor(), "ai.status", R"({"entity":"/Soldier"})");
        CHECK(status.root().pointer("/agents/0/loaded").asBool() == true);
        // It has walked to the first point of its patrol and waits there.
        CHECK(status.root().pointer("/agents/0/running").asString() ==
              std::optional<std::string_view>("wait"));
        const Vec3 at = f.world().get<Transform>(f.named("Soldier")).position;
        CHECK(glm::length(Vec2(at.x + 6.0f, at.z + 32.0f)) < 0.6f);
        CHECK(f.world().get<NavAgent>(f.named("Soldier")).maxSpeed == doctest::Approx(1.8));
    }
    RangeFixture broken({.enemies = enemiesWith(R"("burst": 3)", R"("burst": 0)")});
    const shooter::Combat& combat = broken.world().get<shooter::Combat>(broken.self);
    CHECK(combat.enemies == 0);
    CHECK_FALSE(broken.world().has<shooter::Soldier>(broken.named("Soldier")));
    broken.step(10);
    CHECK(broken.world().get<shooter::Combat>(broken.self).outcome == shooter::Outcome::Fighting);
}

TEST_CASE("armour counts a body hit less, a weak point more and the head most, by the body part hit")
{
    const shooter::HitZones zones{
        .headMultiplier = 3.0f, .bodyMultiplier = 0.25f, .weakPointMultiplier = 2.5f};
    CHECK(shooter::hitMultiplier(zones, BodyPart::fromName("torso")) == doctest::Approx(0.25));
    CHECK(shooter::hitMultiplier(zones, BodyPart{}) == doctest::Approx(0.25));
    CHECK(shooter::hitMultiplier(zones, shooter::kWeakPointPart) == doctest::Approx(2.5));
    CHECK(shooter::hitMultiplier(zones, shooter::kHeadPart) == doctest::Approx(3.0));
    CHECK(shooter::hitMultiplier(shooter::HitZones{}, shooter::kWeakPointPart) == doctest::Approx(1.0));
}

TEST_CASE("a mech's volley telegraphs, fires its burst at its weapon's rate and recovers before it ends")
{
    const shooter::EnemySpec mech = shippedRoster().enemies[1];
    shooter::Volley volley;
    const Vec3 locked(1.0f, 1.2f, -3.0f);
    shooter::startVolley(mech, volley, locked);
    CHECK(volley.phase == shooter::VolleyPhase::Telegraph);
    CHECK(volley.aimPoint == locked);
    constexpr f32 kStep = 1.0f / 60.0f;
    u32 shots = 0;
    u32 steps = 0;
    u32 firstShot = 0;
    while (volley.phase != shooter::VolleyPhase::Idle && steps < 1000)
    {
        const u32 fired = shooter::stepVolley(mech, volley, kStep);
        ++steps;
        if (fired > 0 && shots == 0)
        {
            firstShot = steps;
        }
        shots += fired;
    }
    CHECK(shots == mech.weapon.burst);
    // Nothing leaves before the telegraph ends; the burst takes (burst - 1) intervals; then the recovery.
    CHECK(static_cast<f32>(firstShot) * kStep == doctest::Approx(mech.weapon.aimSeconds).epsilon(0.02));
    const f32 total = mech.weapon.aimSeconds +
                      static_cast<f32>(mech.weapon.burst - 1) * mech.weapon.interval +
                      mech.mech.recoverSeconds;
    CHECK(static_cast<f32>(steps) * kStep == doctest::Approx(total).epsilon(0.02));
    CHECK(shooter::stepVolley(mech, volley, 10.0f) == 0);

    // One long step fires every shot that fits in it.
    shooter::startVolley(mech, volley, locked);
    CHECK(shooter::stepVolley(mech, volley, mech.weapon.aimSeconds + mech.weapon.interval * 1.5f) == 2);
    CHECK(volley.phase == shooter::VolleyPhase::Firing);
}

TEST_CASE("a creature flanks at its radius and angle on alternating sides, and not when already in reach")
{
    const shooter::MeleeSpec melee = shippedRoster().enemies[2].melee;
    const Vec3 player(0.0f, 0.0f, 0.0f);
    const Vec3 creature(0.0f, 0.0f, -20.0f);
    const std::optional<Vec3> one = shooter::flankPoint(melee, creature, player, 1.0f);
    const std::optional<Vec3> other = shooter::flankPoint(melee, creature, player, -1.0f);
    REQUIRE(one.has_value());
    REQUIRE(other.has_value());
    CHECK(shooter::flatDistance(*one, player) == doctest::Approx(melee.flankRadius));
    CHECK(angleBetween(*one - player, creature - player) == doctest::Approx(melee.flankAngle));
    CHECK(angleBetween(*other - player, creature - player) == doctest::Approx(melee.flankAngle));
    CHECK(one->x * other->x < 0.0f);
    CHECK(shooter::flankPoint(melee, Vec3(0.0f, 0.0f, -3.0f), player, 1.0f) == std::nullopt);

    CHECK(shooter::withinRange(16.0f, 16.0f, false));
    CHECK_FALSE(shooter::withinRange(17.0f, 16.0f, false));
    CHECK(shooter::withinRange(17.0f, 16.0f, true));
    CHECK_FALSE(shooter::withinRange(16.0f + shooter::kRangeHysteresis + 0.1f, 16.0f, true));
}

namespace
{

// What one run of a fight track against the mech saw; frames are -1 until it happened.
struct MechRun
{
    i32 heard = -1;
    i32 saw = -1;
    i32 telegraph = -1; // began to charge its first volley
    i32 firstShot = -1;
    i32 staggered = -1;
    i32 died = -1;
    i32 wrecked = -1;
    i32 playerDied = -1;
    std::string chargeState; // its base layer while it charged
    std::string deadState;   // its base layer once dead
    Vec3 atTelegraph{0.0f};  // where it stood when it began to charge
    u32 telegraphs = 0;
    u32 volleys = 0;
    u32 shots = 0;
    u32 hits = 0; // its shots that hit the player
    u32 hitsByFirstVolley = 0;
    u32 staggers = 0;
    u32 headHits = 0;
    u32 enemyHits = 0; // the player's shots that hurt it
    f32 health = 0.0f;
    f32 playerHealth = 0.0f;
    f32 lowestPlayerHealth = 100.0f;
    shooter::Outcome outcome = shooter::Outcome::Fighting;
    Vec3 end{0.0f};
    Vec3 playerHips{0.0f};
    shooter::EffectCounts effects{};
    u32 decalsAlive = 0; // in the decal pool at the end
};

std::string baseState(RangeFixture& f, std::string_view entity)
{
    const JsonDocument status =
        ok(f.editor(), "animation.status", std::format(R"({{"entity":"{}"}})", entity));
    return std::string(status.root().pointer("/animators/0/layers/0/state").asString().value_or(""));
}

MechRun runMech(std::string_view track)
{
    RangeFixture f({.without = enemiesBut("Mech")});
    const Entity mech = f.named("Mech");
    const Entity body = f.named("Player");
    MechRun run;
    playTrack(f, track, [&](u32 frame) {
        const auto at = static_cast<i32>(frame);
        const shooter::Mech& state = f.world().get<shooter::Mech>(mech);
        const auto mark = [at](i32& when, bool happened) {
            if (when < 0 && happened)
            {
                when = at;
            }
        };
        mark(run.heard, state.heard);
        mark(run.saw, state.saw);
        if (run.telegraph < 0 && state.telegraphs > 0)
        {
            run.telegraph = at;
            run.atTelegraph = f.world().get<Transform>(mech).position;
        }
        if (run.chargeState.empty() && run.telegraph >= 0 && at == run.telegraph + 30)
        {
            run.chargeState = baseState(f, "/Mech");
        }
        mark(run.firstShot, state.shots > 0);
        if (state.volleys == 0 && state.volley.phase == shooter::VolleyPhase::Recover)
        {
            run.hitsByFirstVolley = state.hits;
        }
        mark(run.staggered, state.staggers > 0);
        mark(run.died, state.dead);
        if (run.deadState.empty() && run.died >= 0 && at == run.died + 30)
        {
            run.deadState = baseState(f, "/Mech");
        }
        mark(run.wrecked, state.wrecked);
        const shooter::Health& player = f.world().get<shooter::Health>(body);
        mark(run.playerDied, player.dead);
        run.lowestPlayerHealth = std::min(run.lowestPlayerHealth, player.current);
    });
    const shooter::Mech& state = f.world().get<shooter::Mech>(mech);
    const shooter::Health& health = f.world().get<shooter::Health>(mech);
    run.telegraphs = state.telegraphs;
    run.volleys = state.volleys;
    run.shots = state.shots;
    run.hits = state.hits;
    run.staggers = state.staggers;
    run.headHits = health.headHits;
    run.enemyHits = f.player().enemyHits;
    run.health = health.current;
    run.playerHealth = f.world().get<shooter::Health>(body).current;
    run.outcome = f.world().get<shooter::Combat>(f.self).outcome;
    run.end = f.world().get<Transform>(mech).position;
    run.playerHips = hips(f.play->game()->physics().ragdollJoints(f.named("Body")));
    run.effects = f.world().get<shooter::Effects>(f.self).counts;
    run.decalsAlive = f.play->game()->decals().aliveCount();
    return run;
}

void checkSame(const MechRun& first, const MechRun& second)
{
    CHECK(second.effects.shots == first.effects.shots);
    CHECK(second.effects.impacts == first.effects.impacts);
    CHECK(second.effects.decals == first.effects.decals);
    CHECK(second.effects.sounds == first.effects.sounds);
    CHECK(second.saw == first.saw);
    CHECK(second.telegraph == first.telegraph);
    CHECK(second.firstShot == first.firstShot);
    CHECK(second.staggered == first.staggered);
    CHECK(second.died == first.died);
    CHECK(second.wrecked == first.wrecked);
    CHECK(second.playerDied == first.playerDied);
    CHECK(second.shots == first.shots);
    CHECK(second.hits == first.hits);
    CHECK(second.enemyHits == first.enemyHits);
    CHECK(second.lowestPlayerHealth == first.lowestPlayerHealth);
    CHECK(second.outcome == first.outcome);
    CHECK(second.end == first.end);
    CHECK(second.playerHips == first.playerHips);
}

} // namespace

TEST_CASE("the shooter's mech advances, telegraphs its volleys and kills a player who stands still, the same "
          "twice")
{
    const MechRun first = runMech("mech_lost.json");
    CAPTURE(first.telegraph);
    CAPTURE(first.firstShot);
    CAPTURE(first.playerDied);
    CHECK(first.heard >= 30);
    CHECK(first.heard < 40);
    CHECK(first.saw > first.heard);
    CHECK(first.telegraph > first.saw);
    // It stopped in range before it charged.
    CHECK(glm::length(Vec2(first.atTelegraph.x, first.atTelegraph.z)) <= 16.0f + shooter::kRangeHysteresis);
    CHECK(first.chargeState == "charge");
    // The telegraph: 1.2 seconds braced before the first shot.
    CHECK(first.firstShot - first.telegraph == doctest::Approx(72).epsilon(0.05));
    CHECK(first.hitsByFirstVolley >= 3);
    CHECK(first.volleys >= 1);
    CHECK(first.telegraphs >= 2);
    CHECK(first.playerDied > first.firstShot);
    CHECK(first.lowestPlayerHealth == 0.0f);
    CHECK(first.enemyHits == 0);
    CHECK(first.health == doctest::Approx(600.0));
    CHECK(first.outcome == shooter::Outcome::Lost);
    CHECK(first.playerHips.y < 0.5f);
    // Every telegraph whines and every cannon shot flashes and sounds; nothing explodes.
    const auto sounds = [&first](shooter::Sound sound) {
        return first.effects.bySound.at(static_cast<u32>(sound));
    };
    CHECK(sounds(shooter::Sound::MechCharge) == first.telegraphs);
    CHECK(sounds(shooter::Sound::MechCannon) == first.shots);
    CHECK(first.effects.shots >= first.shots); // and the player's
    CHECK(first.effects.explosions == 0);

    const MechRun second = runMech("mech_lost.json");
    checkSame(first, second);
}

TEST_CASE("the shooter's mech misses a player who moves out of its telegraphed volley, staggers under head "
          "shots and collapses into a wreck, the same twice")
{
    const MechRun first = runMech("mech_won.json");
    CAPTURE(first.telegraph);
    CAPTURE(first.staggered);
    CAPTURE(first.died);
    CAPTURE(first.wrecked);
    // The player strafed out of the first volley while it charged: every shot flew past.
    CHECK(first.telegraph > 0);
    CHECK(first.firstShot > first.telegraph);
    CHECK(first.hitsByFirstVolley == 0);
    CHECK(first.hits == 0);
    CHECK(first.lowestPlayerHealth == doctest::Approx(100.0));
    // Head shots: rifle rounds count three times; the armour would have needed four times as many.
    CHECK(first.headHits >= 11);
    CHECK(first.enemyHits == first.headHits);
    CHECK(first.staggers >= 2);
    CHECK(first.staggered > first.firstShot);
    CHECK(first.volleys == 0); // a stagger broke off the recovery of the first volley, and every later one
    CHECK(first.died > first.staggered);
    CHECK(first.health == 0.0f);
    CHECK(first.deadState == "collapse");
    // The death sequence: the wreck 2.5 seconds after the killing hit.
    CHECK(first.wrecked - first.died == doctest::Approx(150).epsilon(0.03));
    CHECK(first.outcome == shooter::Outcome::Won);
    CHECK(first.playerDied < 0);
    // The wreck explodes once and scorches the ground; the misses and the player's shots mark the range.
    CHECK(first.effects.explosions == 1);
    CHECK(first.effects.bySound.at(static_cast<u32>(shooter::Sound::Explosion)) == 1);
    CHECK(first.effects.decals > 1);
    CHECK(first.decalsAlive > 0);
    CHECK(first.decalsAlive <= first.effects.decals);

    const MechRun second = runMech("mech_won.json");
    checkSame(first, second);
}

TEST_CASE("the shooter's mech has its graph, its tree and a navmesh of its own size")
{
    RangeFixture f({.without = enemiesBut("Mech")});
    const Entity mech = f.named("Mech");
    f.step();
    const JsonDocument graph =
        ok(f.editor(), "animation.validate", R"({"path":"assets:/animations/mech.animgraph"})");
    CHECK(graph.root().find("valid").asBool() == true);
    CHECK(graph.root().find("layers").asU64() == 2);
    const JsonDocument status = ok(f.editor(), "ai.status", R"({"entity":"/Mech"})");
    CHECK(status.root().pointer("/agents/0/loaded").asBool() == true);
    CHECK(f.world().get<NavAgent>(mech).agentType == 1);
    const shooter::Health& health = f.world().get<shooter::Health>(mech);
    CHECK(health.max == doctest::Approx(600.0));
    CHECK(health.zones.bodyMultiplier == doctest::Approx(0.25));
    CHECK(f.world().get<shooter::Combat>(f.self).enemies == 1);
}

namespace
{

// What one run of a fight track against the creature saw; frames are -1 until it happened.
struct CreatureRun
{
    i32 heard = -1;
    i32 saw = -1;
    i32 flanked = -1;
    i32 windup = -1;
    i32 leapt = -1;
    i32 bit = -1;
    i32 died = -1;
    i32 playerDied = -1;
    std::string lungeState; // its base layer during the first windup
    Vec3 flank{0.0f};       // the first flank point
    Vec3 atWindup{0.0f};    // where it crouched for the first lunge
    u32 flanks = 0;
    u32 lunges = 0;
    u32 bites = 0;
    u32 enemyHits = 0;
    f32 lowestPlayerHealth = 100.0f;
    f32 health = 0.0f;
    bool treeOn = true;
    bool ragdoll = false;
    shooter::Outcome outcome = shooter::Outcome::Fighting;
    Vec3 end{0.0f};
    Vec3 creatureHips{0.0f};
};

CreatureRun runCreature(std::string_view track)
{
    RangeFixture f({.without = enemiesBut("Creature")});
    const Entity creature = f.named("Creature");
    const Entity body = f.named("Player");
    CreatureRun run;
    playTrack(f, track, [&](u32 frame) {
        const auto at = static_cast<i32>(frame);
        const shooter::Creature& state = f.world().get<shooter::Creature>(creature);
        const auto mark = [at](i32& when, bool happened) {
            if (when < 0 && happened)
            {
                when = at;
            }
        };
        mark(run.heard, state.heard);
        mark(run.saw, state.saw);
        if (run.flanked < 0 && state.flanks > 0)
        {
            run.flanked = at;
            const Expected<BlackboardValue, AiError> flank = f.play->game()->ai().value(creature, "flank");
            run.flank = flank ? flank->vector : Vec3(0.0f);
        }
        if (run.windup < 0 && state.phase == shooter::LungePhase::Windup)
        {
            run.windup = at;
            run.atWindup = f.world().get<Transform>(creature).position;
        }
        if (run.lungeState.empty() && run.windup >= 0 && at == run.windup + 5)
        {
            run.lungeState = baseState(f, "/Creature");
        }
        mark(run.leapt, state.lunges > 0);
        mark(run.bit, state.bites > 0);
        mark(run.died, state.dead);
        const shooter::Health& player = f.world().get<shooter::Health>(body);
        mark(run.playerDied, player.dead);
        run.lowestPlayerHealth = std::min(run.lowestPlayerHealth, player.current);
    });
    const shooter::Creature& state = f.world().get<shooter::Creature>(creature);
    PhysicsWorld& physics = f.play->game()->physics();
    run.flanks = state.flanks;
    run.lunges = state.lunges;
    run.bites = state.bites;
    run.enemyHits = f.player().enemyHits;
    run.health = f.world().get<shooter::Health>(creature).current;
    run.treeOn = f.world().get<BehaviorAgent>(creature).enabled;
    run.ragdoll = f.world().get<Ragdoll>(creature).active && physics.hasRagdoll(creature);
    run.outcome = f.world().get<shooter::Combat>(f.self).outcome;
    run.end = f.world().get<Transform>(creature).position;
    run.creatureHips = hips(physics.ragdollJoints(creature));
    return run;
}

void checkSame(const CreatureRun& first, const CreatureRun& second)
{
    CHECK(second.saw == first.saw);
    CHECK(second.flanked == first.flanked);
    CHECK(second.flank == first.flank);
    CHECK(second.windup == first.windup);
    CHECK(second.leapt == first.leapt);
    CHECK(second.bit == first.bit);
    CHECK(second.died == first.died);
    CHECK(second.playerDied == first.playerDied);
    CHECK(second.bites == first.bites);
    CHECK(second.enemyHits == first.enemyHits);
    CHECK(second.lowestPlayerHealth == first.lowestPlayerHealth);
    CHECK(second.outcome == first.outcome);
    CHECK(second.end == first.end);
    CHECK(second.creatureHips == first.creatureHips);
}

} // namespace

TEST_CASE("the shooter's creature runs to the player's flank, closes in and lunges, and bites a player who "
          "does not fight back to death, the same twice")
{
    const CreatureRun first = runCreature("creature_lost.json");
    CAPTURE(first.flanked);
    CAPTURE(first.windup);
    CAPTURE(first.bit);
    CAPTURE(first.playerDied);
    CHECK(first.heard >= 30);
    CHECK(first.heard < 40);
    CHECK(first.saw > first.heard);
    CHECK(first.flanked >= first.saw);
    // The flank point is beside the player, at its radius, not on the line it came along.
    CHECK(glm::length(Vec2(first.flank.x, first.flank.z)) == doctest::Approx(6.0).epsilon(0.1));
    CHECK(first.flank.x > 3.0f);
    CHECK(first.windup > first.flanked);
    CHECK(glm::length(Vec2(first.atWindup.x, first.atWindup.z)) <= 4.0f);
    CHECK(first.lungeState == "lunge");
    CHECK(first.leapt > first.windup);
    CHECK(first.bit >= first.leapt);
    CHECK(first.bites >= 4);
    CHECK(first.lunges >= first.bites);
    CHECK(first.playerDied > first.bit);
    CHECK(first.lowestPlayerHealth == 0.0f);
    CHECK(first.health == doctest::Approx(80.0));
    CHECK(first.outcome == shooter::Outcome::Lost);
    CHECK_FALSE(first.ragdoll);

    const CreatureRun second = runCreature("creature_lost.json");
    checkSame(first, second);
}

TEST_CASE("the shooter's creature dies into its ragdoll under fire before it leaps, the same twice")
{
    const CreatureRun first = runCreature("creature_won.json");
    CAPTURE(first.windup);
    CAPTURE(first.died);
    CHECK(first.flanked > 0);
    CHECK(first.windup > first.flanked);
    CHECK(first.died > first.windup);
    CHECK(first.leapt < 0);
    CHECK(first.bites == 0);
    CHECK(first.lowestPlayerHealth == doctest::Approx(100.0));
    CHECK(first.enemyHits >= 4);
    CHECK(first.health == 0.0f);
    CHECK(first.outcome == shooter::Outcome::Won);
    CHECK_FALSE(first.treeOn);
    CHECK(first.ragdoll);
    CHECK(first.creatureHips.y < 0.6f);

    const CreatureRun second = runCreature("creature_won.json");
    checkSame(first, second);
}

namespace
{

shooter::DialogueBook shippedDialogue()
{
    Expected<shooter::DialogueBook, std::string> book =
        shooter::parseDialogue(readText(shooterAssets() / "data" / "dialogue.json"));
    REQUIRE_MESSAGE(book.hasValue(), (book ? std::string() : book.error()));
    return *book;
}

// dialogue.json with @p from replaced by @p to.
std::string dialogueWith(std::string_view from, std::string_view to)
{
    std::string text = readText(shooterAssets() / "data" / "dialogue.json");
    const usize at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

std::string dialogueError(std::string_view json)
{
    const Expected<shooter::DialogueBook, std::string> book = shooter::parseDialogue(json);
    REQUIRE_FALSE(book.hasValue());
    return book.error();
}

} // namespace

TEST_CASE("the shooter's dialogue.json gives the Guide the mission in lines whose text is in the English and "
          "Turkish string tables")
{
    const shooter::DialogueBook book = shippedDialogue();
    CHECK(book.talkRadius == doctest::Approx(2.5));
    CHECK(book.leaveRadius > book.talkRadius);
    REQUIRE(book.count == 1);
    const shooter::Conversation& mission = book.conversations[0];
    CHECK(mission.npcName() == "Guide");
    CHECK(mission.count == 7);
    const JsonDocument english =
        JsonDocument::parse(readText(shooterAssets() / "locales" / "en.json")).value();
    const JsonDocument turkish =
        JsonDocument::parse(readText(shooterAssets() / "locales" / "tr.json")).value();
    CHECK(english.root().find("locale").asString() == "en");
    CHECK(turkish.root().find("locale").asString() == "tr");
    for (const shooter::DialogueLine& line : std::span(mission.lines).first(mission.count))
    {
        for (const std::string_view key :
             {std::string_view(line.speaker.data()), std::string_view(line.text.data())})
        {
            CAPTURE(key);
            CHECK(shooter::isTextKey(key));
            CHECK_FALSE(english.root().find("strings").find(key).asString().value_or("").empty());
            CHECK_FALSE(turkish.root().find("strings").find(key).asString().value_or("").empty());
        }
        CHECK(english.root().find("strings").find(line.text.data()).asString() !=
              turkish.root().find("strings").find(line.text.data()).asString());
    }
    for (const std::string_view key : {"shooter.prompt.talk", "shooter.dialogue.skip"})
    {
        CHECK_FALSE(english.root().find("strings").find(key).asString().value_or("").empty());
        CHECK_FALSE(turkish.root().find("strings").find(key).asString().value_or("").empty());
    }
}

TEST_CASE("dialogue.json problems are reported with the JSON path of the value")
{
    CHECK(dialogueError("{").find("1:") == 0);
    CHECK(dialogueError(R"({"format":"shooter.dialogue","version":2})") ==
          "/format: expected \"shooter.dialogue\" version 1");
    CHECK(dialogueError(dialogueWith(R"("leaveRadius": 6.0)", R"("leaveRadius": 1.0)")) ==
          "/leaveRadius: must not be less than talkRadius");
    CHECK(dialogueError(
              dialogueWith(R"("text": "shooter.dialogue.mission.ask")", R"("text": "That is the job.")")) ==
          "/conversations/0/lines/1/text: expected a string table key such as \"shooter.dialogue.hello\"");
    CHECK(dialogueError(dialogueWith(R"("seconds": 3.0)", R"("seconds": 0)")) ==
          "/conversations/0/lines/0/seconds: expected a number from 0.5 to 60");
    CHECK(dialogueError(dialogueWith(R"("npc": "Guide")", R"("npc": "")")) ==
          "/conversations/0/npc: expected a name of 1 to 47 bytes");
    CHECK(shooter::isTextKey("shooter.dialogue.mission.greeting"));
    CHECK(shooter::isTextKey("game.hud.Ammo_2"));
    CHECK_FALSE(shooter::isTextKey("shooter"));
    CHECK_FALSE(shooter::isTextKey("Shooter.dialogue"));
    CHECK_FALSE(shooter::isTextKey("shooter..dialogue"));
    CHECK_FALSE(shooter::isTextKey("shooter.dialogue."));
    CHECK_FALSE(shooter::isTextKey("shooter.dia logue"));
}

TEST_CASE(
    "a conversation shows each line for its time, a skip ends a line at once, and it ends after the last")
{
    const shooter::Conversation mission = shippedDialogue().conversations[0];
    shooter::LineCursor cursor;
    CHECK_FALSE(shooter::stepConversation(mission, cursor, 1.0f, true));
    shooter::startConversation(mission, cursor);
    CHECK(cursor.active);
    CHECK(cursor.line == 0);
    CHECK_FALSE(shooter::stepConversation(mission, cursor, mission.lines[0].seconds - 0.1f, false));
    CHECK(shooter::stepConversation(mission, cursor, 0.2f, false));
    CHECK(cursor.line == 1);
    CHECK(shooter::stepConversation(mission, cursor, 0.0f, true));
    CHECK(cursor.line == 2);
    CHECK(cursor.left == doctest::Approx(mission.lines[2].seconds));
    u32 changes = 0;
    while (cursor.active && changes < 20)
    {
        changes += shooter::stepConversation(mission, cursor, 10.0f, false) ? 1u : 0u;
    }
    CHECK(changes == mission.count - 2);
    CHECK_FALSE(cursor.active);
    shooter::LineCursor none;
    shooter::startConversation(shooter::Conversation{}, none);
    CHECK_FALSE(none.active);
}

namespace
{

// What one run of the talk track saw.
struct TalkRun
{
    i32 prompted = -1;                 // the prompt showed
    i32 started = -1;                  // the subtitles showed
    i32 ended = -1;                    // the first conversation ended
    bool promptWhileTalking = false;   // the prompt showed during a conversation
    bool promptAfter = false;          // the prompt showed again after it
    std::vector<std::string> lines;    // the line keys of the first conversation, in order
    std::vector<std::string> speakers; // their speakers
    std::vector<i32> lineFrames;       // when each line showed
    std::string talkState;             // the Guide's base layer during the conversation
    std::string restState;             // and after it
    f32 lookWeight = 0.0f;             // the Guide's LookAt during the conversation
    f32 guideYaw = 0.0f;               // how far the Guide turned to the player, in radians
    bool looksAtHead = false;          // the Guide's LookAt aims at the head joint of the player's Body
    shooter::Talk talk{};
};

TalkRun runTalk()
{
    RangeFixture f({.without = enemiesBut("")});
    const Entity guide = f.named("Guide");
    const Entity subtitles = f.named("Subtitles");
    const Entity prompt = f.named("Talk Prompt");
    const Entity line = f.named("Subtitle Line");
    const Entity speaker = f.named("Subtitle Speaker");
    const Quat startRotation = f.world().get<Transform>(guide).rotation;
    TalkRun run;
    playTrack(f, "talk.json", [&](u32 frame) {
        const auto at = static_cast<i32>(frame);
        const shooter::Talk& talk = f.world().get<shooter::Talk>(f.self);
        const bool talking = isEnabledInHierarchy(f.world(), subtitles);
        const bool prompting = isEnabledInHierarchy(f.world(), prompt);
        if (run.prompted < 0 && prompting)
        {
            run.prompted = at;
        }
        if (run.started < 0 && talking)
        {
            run.started = at;
        }
        run.promptWhileTalking = run.promptWhileTalking || (talking && prompting);
        if (run.ended < 0 && talk.finished > 0)
        {
            run.ended = at;
        }
        if (run.ended >= 0 && at == run.ended + 30)
        {
            run.restState = baseState(f, "/Guide");
        }
        if (run.ended < 0 && talking)
        {
            if (talk.linesShown > run.lines.size())
            {
                run.lines.push_back(f.world().get<UiText>(line).key);
                run.speakers.push_back(f.world().get<UiText>(speaker).key);
                run.lineFrames.push_back(at);
            }
            if (talk.cursor.line == 2 && run.talkState.empty())
            {
                run.talkState = baseState(f, "/Guide");
                run.lookWeight = f.world().get<LookAt>(guide).weight;
                run.guideYaw = angleBetween(f.world().get<Transform>(guide).rotation * Vec3(0.0f, 0.0f, 1.0f),
                                            startRotation * Vec3(0.0f, 0.0f, 1.0f));
            }
        }
        if (run.ended >= 0 && at > run.ended + 5 && at < 1100)
        {
            run.promptAfter = run.promptAfter || prompting;
        }
    });
    run.talk = f.world().get<shooter::Talk>(f.self);
    const LookAt& look = f.world().get<LookAt>(guide);
    run.looksAtHead = look.target == f.named("Body") && look.targetJoint == "head";
    CHECK_FALSE(isEnabledInHierarchy(f.world(), subtitles));
    return run;
}

} // namespace

TEST_CASE(
    "the shooter's player talks to the Guide: a prompt, every line of the mission in order as subtitles, "
    "skips, and walking away ends it, the same twice")
{
    const shooter::Conversation mission = shippedDialogue().conversations[0];
    const TalkRun first = runTalk();
    CAPTURE(first.prompted);
    CAPTURE(first.started);
    CAPTURE(first.ended);
    // A shown prompt over the Guide once the player strafed near; E at frame 80 starts the conversation.
    CHECK(first.prompted > 20);
    CHECK(first.prompted < 80);
    CHECK(first.started == 80);
    CHECK_FALSE(first.promptWhileTalking);
    REQUIRE(first.lines.size() == mission.count);
    for (u32 i = 0; i < mission.count; ++i)
    {
        CAPTURE(i);
        CHECK(first.lines[i] == mission.lines[i].text.data());
        CHECK(first.speakers[i] == mission.lines[i].speaker.data());
    }
    // The first two lines ran their time; E skipped the third and the fourth.
    CHECK(first.lineFrames[1] - first.lineFrames[0] == doctest::Approx(180).epsilon(0.02));
    CHECK(first.lineFrames[2] - first.lineFrames[1] == doctest::Approx(150).epsilon(0.02));
    CHECK(first.lineFrames[3] == 470);
    CHECK(first.lineFrames[4] == 560);
    CHECK(first.talk.skips == 2);
    CHECK(first.talk.finished == 1);
    CHECK(first.talkState == "talk");
    CHECK(first.restState == "rest");
    CHECK(first.lookWeight == doctest::Approx(1.0));
    CHECK(first.looksAtHead);
    CHECK(first.guideYaw > 0.1f);
    CHECK(first.promptAfter);
    // Talking again and walking away ends the second conversation early.
    CHECK(first.talk.leftEarly == 1);
    CHECK(first.talk.linesShown > mission.count);
    CHECK_FALSE(first.talk.cursor.active);

    const TalkRun second = runTalk();
    CHECK(second.prompted == first.prompted);
    CHECK(second.lineFrames == first.lineFrames);
    CHECK(second.ended == first.ended);
    CHECK(second.talk.linesShown == first.talk.linesShown);
    CHECK(second.guideYaw == first.guideYaw);
}

TEST_CASE(
    "the shooter's NPC graph and the dialogue canvas are in the range, and a broken dialogue.json leaves "
    "the Guide silent")
{
    {
        RangeFixture f({.without = enemiesBut("")});
        const JsonDocument graph =
            ok(f.editor(), "animation.validate", R"({"path":"assets:/animations/npc.animgraph"})");
        CHECK(graph.root().find("valid").asBool() == true);
        const shooter::Talk& talk = f.world().get<shooter::Talk>(f.self);
        CHECK(talk.npcs[0] == f.named("Guide"));
        CHECK(talk.line == f.named("Subtitle Line"));
        CHECK(f.world().get<UiGlyph>(f.named("Talk Glyph")).action == "Interact");
        CHECK(f.world().get<UiText>(f.named("Talk Label")).key == "shooter.prompt.talk");
        CHECK_FALSE(isEnabledInHierarchy(f.world(), f.named("Subtitles")));
        CHECK_FALSE(isEnabledInHierarchy(f.world(), f.named("Talk Prompt")));
    }
    RangeFixture broken(
        {.dialogue = dialogueWith(R"("seconds": 3.0)", R"("seconds": 0)"), .without = enemiesBut("")});
    CHECK(broken.world().get<shooter::DialogueBook>(broken.self).count == 0);
    ok(broken.editor(), "input.inject", R"({"keys":[{"key":"E","down":true}]})");
    broken.step(5);
    CHECK(broken.world().get<shooter::Talk>(broken.self).linesShown == 0);
}

namespace
{

shooter::MissionBook shippedMissions()
{
    Expected<shooter::MissionBook, std::string> book =
        shooter::parseMissions(readText(shooterAssets() / "data" / "missions.json"));
    REQUIRE_MESSAGE(book.hasValue(), (book ? std::string() : book.error()));
    return *book;
}

// missions.json with @p from replaced by @p to.
std::string missionsWith(std::string_view from, std::string_view to)
{
    std::string text = readText(shooterAssets() / "data" / "missions.json");
    const usize at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

std::string missionsError(std::string_view json)
{
    const Expected<shooter::MissionBook, std::string> book = shooter::parseMissions(json);
    REQUIRE_FALSE(book.hasValue());
    return book.error();
}

} // namespace

TEST_CASE("the shooter's missions.json sends the player through the outpost's four objectives, then into the "
          "facility's four, with texts in both string tables")
{
    const shooter::MissionBook book = shippedMissions();
    REQUIRE(book.count == 2);
    const shooter::MissionSpec& outpost = book.missions[0];
    const shooter::MissionSpec& facility = book.missions[1];
    CHECK(outpost.label() == "outpost");
    CHECK(outpost.scenePath() == "assets:/scenes/outpost.scene");
    CHECK(outpost.respawnSeconds == doctest::Approx(3.0));
    CHECK(outpost.nextName() == "facility");
    CHECK(outpost.nextSeconds == doctest::Approx(5.0));
    CHECK(facility.label() == "facility");
    CHECK(facility.scenePath() == "assets:/scenes/facility.scene");
    CHECK(facility.nextName().empty());
    CHECK(shooter::findMission(book, "assets:/scenes/outpost.scene") == 0);
    CHECK(shooter::findMission(book, "assets:/scenes/facility.scene") == 1);
    CHECK(shooter::findMission(book, "assets:/scenes/range.scene") == shooter::kNoMission);
    CHECK(shooter::findMission(book, "") == shooter::kNoMission);
    CHECK(shooter::findMissionNamed(book, "facility") == 1);
    CHECK(shooter::findMissionNamed(book, "") == shooter::kNoMission);
    using enum shooter::ObjectiveKind;
    struct Wanted
    {
        shooter::ObjectiveKind kind;
        std::string_view target;
        std::string_view marker;
        bool checkpoint;
    };
    const std::array<std::array<Wanted, 4>, 2> expected{{
        {{{Talk, "Guide", "Guide", false},
          {Reach, "Gate Trigger", "Outpost Gate", true},
          {Clear, "outpost", "", true},
          {Reach, "Tower Trigger", "Radio Tower", false}}},
        {{{Reach, "Entry Trigger", "Facility Gate", true},
          {Clear, "facility", "", true},
          {Clear, "guardian", "", true},
          {Reach, "Extraction Trigger", "Extraction Pad", false}}},
    }};
    const JsonDocument english =
        JsonDocument::parse(readText(shooterAssets() / "locales" / "en.json")).value();
    const JsonDocument turkish =
        JsonDocument::parse(readText(shooterAssets() / "locales" / "tr.json")).value();
    for (u32 m = 0; m < book.count; ++m)
    {
        const shooter::MissionSpec& mission = book.missions[m];
        CAPTURE(mission.label());
        REQUIRE(mission.count == 4);
        for (const std::string_view key : {mission.titleKey(), std::string_view("shooter.objective.done")})
        {
            CHECK(english.root().find("strings").find(key).isString());
            CHECK(turkish.root().find("strings").find(key).isString());
        }
        for (u32 i = 0; i < mission.count; ++i)
        {
            CAPTURE(i);
            const shooter::ObjectiveSpec& objective = mission.objectives[i];
            CHECK(objective.kind == expected[m][i].kind);
            CHECK(objective.targetName() == expected[m][i].target);
            CHECK(objective.markerName() == expected[m][i].marker);
            CHECK(objective.checkpoint == expected[m][i].checkpoint);
            CHECK(english.root().find("strings").find(objective.textKey()).isString());
            CHECK(turkish.root().find("strings").find(objective.textKey()).isString());
        }
    }
}

TEST_CASE(
    "a mission's objectives are done in order: the earlier completed, one active, the later pending, until "
    "it is complete")
{
    const shooter::MissionSpec outpost = shippedMissions().missions[0];
    shooter::MissionProgress progress;
    using enum shooter::ObjectiveState;
    CHECK(shooter::objectiveState(outpost, progress, 0) == Active);
    CHECK(shooter::objectiveState(outpost, progress, 1) == Pending);
    const shooter::ObjectiveSpec* done = shooter::completeObjective(outpost, progress);
    REQUIRE(done != nullptr);
    CHECK(done->idName() == "briefing");
    CHECK(shooter::objectiveState(outpost, progress, 0) == Completed);
    CHECK(shooter::objectiveState(outpost, progress, 1) == Active);
    CHECK(shooter::objectiveState(outpost, progress, 3) == Pending);
    CHECK_FALSE(shooter::missionComplete(outpost, progress));
    for (const std::string_view id : {"gate", "clear", "tower"})
    {
        done = shooter::completeObjective(outpost, progress);
        REQUIRE(done != nullptr);
        CHECK(done->idName() == id);
    }
    CHECK(shooter::missionComplete(outpost, progress));
    CHECK(progress.objective == outpost.count);
    CHECK(shooter::objectiveState(outpost, progress, 3) == Completed);
    CHECK(shooter::objectiveState(outpost, progress, 6) == Pending);
    CHECK(shooter::completeObjective(outpost, progress) == nullptr);
    CHECK(progress.objective == outpost.count);
}

TEST_CASE("missions.json problems are reported with the JSON path of the value")
{
    CHECK(missionsError("{").find("1:") == 0);
    CHECK(missionsError(R"({"format":"shooter.missions","version":2,"missions":[]})") ==
          "/format: expected \"shooter.missions\" version 1");
    CHECK(missionsError(R"({"format":"shooter.missions","version":1,"missions":[]})") ==
          "/missions: expected an array of 1 to 4 missions");
    CHECK(missionsError(missionsWith(R"("kind": "clear")", R"("kind": "escort")")) ==
          "/missions/0/objectives/2/kind: expected \"talk\", \"reach\" or \"clear\"");
    CHECK(missionsError(missionsWith(R"("id": "gate")", R"("id": "briefing")")) ==
          "/missions/0/objectives/1/id: 'briefing' is taken");
    CHECK(missionsError(missionsWith(R"("text": "shooter.objective.gate")", R"("text": "Reach the gate")")) ==
          "/missions/0/objectives/1/text: expected a string table key such as \"shooter.objective.gate\"");
    CHECK(
        missionsError(missionsWith(R"("scene": "assets:/scenes/outpost.scene")", R"("scene": "outpost")")) ==
        "/missions/0/scene: expected the path of a scene such as \"assets:/scenes/outpost.scene\"");
    CHECK(missionsError(missionsWith(R"("checkpoint": true)", R"("checkpoint": 1)")) ==
          "/missions/0/objectives/1/checkpoint: expected true or false");
    CHECK(missionsError(missionsWith(R"("respawnSeconds": 3.0)", R"("respawnSeconds": 0)")) ==
          "/missions/0/respawnSeconds: expected a number from 0.5 to 60");
    CHECK(missionsError(missionsWith(R"("target": "Guide")", R"("target": "")")) ==
          "/missions/0/objectives/0/target: expected a name of 1 to 47 bytes");
    CHECK(missionsError(missionsWith(R"("next": "facility")", R"("next": "bunker")")) ==
          "/missions/0/next: 'bunker' is not another mission of this file");
    CHECK(missionsError(missionsWith(R"("next": "facility")", R"("next": "outpost")")) ==
          "/missions/0/next: 'outpost' is not another mission of this file");
    CHECK(missionsError(missionsWith(R"("nextSeconds": 5.0)", R"("nextSeconds": 0)")) ==
          "/missions/0/nextSeconds: expected a number from 0.5 to 60");
    CHECK(missionsError(missionsWith(R"("scene": "assets:/scenes/facility.scene")",
                                     R"("scene": "assets:/scenes/outpost.scene")")) ==
          "/missions/1/scene: 'assets:/scenes/outpost.scene' already has a mission");
    const Expected<shooter::MissionBook, std::string> last =
        shooter::parseMissions(missionsWith(R"("next": "facility",)", ""));
    REQUIRE(last.hasValue());
    CHECK(last->missions[0].nextName().empty());
}

namespace
{

constexpr std::array<std::string_view, 3> kOutpostSoldiers{"Soldier Gate", "Soldier Yard", "Soldier Tower"};

// The outpost scene with the shooter module in fixed-step Play mode.
RangeOptions outpost()
{
    return RangeOptions{.scene = "assets:/scenes/outpost.scene"};
}

// The Entity named @p name now: saved entities are new ones after every load.
Entity current(RangeFixture& f, std::string_view name)
{
    return f.play->game()->scenes().find(name);
}

const shooter::Mission& missionOf(RangeFixture& f)
{
    return f.world().get<shooter::Mission>(f.self);
}

shooter::MissionProgress progressOf(RangeFixture& f)
{
    const Entity entity = current(f, "Mission Progress");
    REQUIRE(f.world().isAlive(entity));
    return f.world().get<shooter::MissionProgress>(entity);
}

std::string nameOf(RangeFixture& f, Entity entity)
{
    const Name* name = f.world().isAlive(entity) ? f.world().tryGet<Name>(entity) : nullptr;
    return name != nullptr ? name->value : std::string();
}

// What the objective marker points at: the name of its target, or empty while it is hidden.
std::string markerTarget(RangeFixture& f)
{
    const Entity marker = current(f, "Objective Marker");
    return isEnabledInHierarchy(f.world(), marker) ? nameOf(f, f.world().get<UiAnchor>(marker).target)
                                                   : std::string();
}

u32 deadSoldiers(RangeFixture& f)
{
    u32 dead = 0;
    for (const std::string_view name : kOutpostSoldiers)
    {
        const Entity soldier = current(f, name);
        const shooter::Health* health = f.world().tryGet<shooter::Health>(soldier);
        dead += health != nullptr && health->dead ? 1u : 0u;
    }
    return dead;
}

// Keeps the keys a UiText showed, in order, each time it showed or changed.
struct TextLog
{
    std::vector<std::string> keys;
    bool shown = false;

    void observe(RangeFixture& f, Entity entity)
    {
        const bool visible = isEnabledInHierarchy(f.world(), entity);
        const std::string& key = f.world().get<UiText>(entity).key;
        if (visible && (!shown || keys.empty() || keys.back() != key))
        {
            keys.push_back(key);
        }
        shown = visible;
    }
};

// What one run of outpost.json saw.
struct OutpostRun
{
    std::vector<i32> objectiveFrames;       // when each objective was done
    std::vector<std::string> markerTargets; // what the marker pointed at as each objective began
    TextLog objectiveTexts;                 // the keys the objective text showed
    TextLog notices;                        // the keys the notice showed
    bool briefingWhileTalking = false;      // the conversation ran while the briefing objective was active
    shooter::MissionProgress progress{};
    u32 checkpointsSaved = 0;
    u32 deaths = 0;
    u32 loads = 0;
    u32 kills = 0;
    u32 fallen = 0;
    f32 completedAt = 0.0f;
    std::string slotMission; // the custom metadata of the checkpoint slot
    f32 timeOfDay = 0.0f;
    f32 sunHeight = 0.0f;
    bool night = true;
    u32 enemyHits = 0;
    Vec3 end{0.0f};
};

OutpostRun runOutpost()
{
    RangeFixture f(outpost());
    OutpostRun run;
    u32 objective = 0;
    playTrack(f, "outpost.json", [&](u32 frame) {
        const shooter::MissionProgress progress = progressOf(f);
        if (frame == 0)
        {
            run.markerTargets.push_back(markerTarget(f));
        }
        if (progress.objective != objective)
        {
            objective = progress.objective;
            run.objectiveFrames.push_back(static_cast<i32>(frame));
            run.markerTargets.push_back(markerTarget(f));
        }
        run.briefingWhileTalking = run.briefingWhileTalking ||
                                   (objective == 0 && f.world().get<shooter::Talk>(f.self).cursor.active);
        run.objectiveTexts.observe(f, f.named("Objective Text"));
        run.notices.observe(f, f.named("Mission Notice"));
    });
    const shooter::Mission& mission = missionOf(f);
    run.progress = progressOf(f);
    run.checkpointsSaved = mission.checkpointsSaved;
    run.deaths = mission.deaths;
    run.loads = mission.loads;
    run.completedAt = mission.completedAt;
    run.kills = f.world().get<shooter::Combat>(f.self).kills;
    f.world().query<const shooter::Health>().each([&](Entity entity, const shooter::Health&) {
        run.fallen += f.world().has<shooter::Fallen>(entity) ? 1u : 0u;
    });
    const std::optional<SaveSlotInfo> slot = f.play->saves()->slot(shooter::kCheckpointSlot);
    run.slotMission = slot ? std::string(slot->metadata.custom) : std::string();
    const Entity sky = f.named("Sky");
    const SkyAtmosphere& atmosphere = f.world().get<SkyAtmosphere>(sky);
    run.timeOfDay = atmosphere.timeOfDay;
    run.sunHeight = atmosphere.pathDirection(atmosphere.timeOfDay).y;
    run.night = f.world().get<DayNightState>(sky).night;
    run.enemyHits = f.player().enemyHits;
    run.end = f.world().get<Transform>(f.player().body).position;
    return run;
}

} // namespace

TEST_CASE("the shooter's outpost mission at sunset: the Guide gives it, the marker leads to the gate, the "
          "soldiers fall and the radio tower ends it, with checkpoints, the same twice")
{
    const OutpostRun first = runOutpost();
    CAPTURE(first.objectiveFrames.size());
    REQUIRE(first.objectiveFrames.size() == 4);
    for (usize i = 1; i < first.objectiveFrames.size(); ++i)
    {
        CHECK(first.objectiveFrames[i] > first.objectiveFrames[i - 1]);
    }
    CHECK(first.briefingWhileTalking);
    CHECK(first.markerTargets.at(0) == "Guide");
    CHECK(first.markerTargets.at(1) == "Outpost Gate");
    CHECK(std::find(kOutpostSoldiers.begin(), kOutpostSoldiers.end(), first.markerTargets.at(2)) !=
          kOutpostSoldiers.end());
    CHECK(first.markerTargets.at(3) == "Radio Tower");
    CHECK(first.markerTargets.at(4).empty());
    CHECK(first.objectiveTexts.keys ==
          std::vector<std::string>{"shooter.objective.briefing", "shooter.objective.gate",
                                   "shooter.objective.clear", "shooter.objective.tower",
                                   "shooter.objective.done"});
    CHECK(first.notices.keys == std::vector<std::string>{"shooter.mission.checkpoint",
                                                         "shooter.mission.checkpoint",
                                                         "shooter.mission.complete"});
    // The checkpoints: the start, the gate and the cleared outpost.
    CHECK(first.checkpointsSaved == 3);
    CHECK(first.progress.checkpoints == 3);
    CHECK(first.progress.objective == 4);
    CHECK(first.slotMission == "outpost");
    CHECK(first.deaths == 0);
    CHECK(first.loads == 0);
    CHECK(first.kills == 3);
    CHECK(first.fallen == 3);
    CHECK(first.enemyHits >= 15);
    CHECK(first.completedAt > 20.0f);
    CHECK(first.completedAt == doctest::Approx(first.progress.seconds));
    CHECK(first.end.z < -30.0f);
    // Sunset: the sun stands low and sinks while the mission runs, and night has not fallen yet.
    CHECK(first.timeOfDay > 17.4f);
    CHECK(first.timeOfDay < 18.0f);
    CHECK(first.sunHeight > 0.0f);
    CHECK(first.sunHeight < 0.3f);
    CHECK_FALSE(first.night);

    const OutpostRun second = runOutpost();
    CHECK(second.objectiveFrames == first.objectiveFrames);
    CHECK(second.markerTargets == first.markerTargets);
    CHECK(second.enemyHits == first.enemyHits);
    CHECK(second.completedAt == first.completedAt);
    CHECK(second.end == first.end);
}

namespace
{

// What one run of outpost_death.json saw.
struct DeathRun
{
    i32 checkpoint = -1; // the gate was reached
    i32 died = -1;
    i32 restored = -1; // the checkpoint was applied
    Vec3 atCheckpoint{0.0f};
    std::array<Vec3, 3> soldiersAtCheckpoint{};
    std::string noticeAtDeath;
    bool noticeAfterRestore = true;
    shooter::MissionProgress afterRestore{};
    Vec3 restoredAt{0.0f};
    f32 healthAfterRestore = 0.0f;
    bool newBody = false;
    bool ragdollAfterRestore = true;
    bool lookAtFollows = false; // the Guide's LookAt aims at the new Body
    bool camerasFollow = false; // both virtual cameras follow the new Player
    u32 rifleAmmo = 0;
    std::array<f32, 3> soldierHealth{};
    std::array<Vec3, 3> soldiersAfterRestore{};
    std::string markerAfterRestore;
    u32 deaths = 0;
    u32 loads = 0;
    u32 checkpointsSaved = 0;
    Vec3 end{0.0f};
};

DeathRun runDeath()
{
    RangeFixture f(outpost());
    DeathRun run;
    const Entity oldBody = f.named("Player");
    playTrack(f, "outpost_death.json", [&](u32 frame) {
        const auto at = static_cast<i32>(frame);
        World& world = f.world();
        const shooter::Mission& mission = missionOf(f);
        const shooter::Player& player = f.player();
        if (run.checkpoint < 0 && progressOf(f).objective == 2)
        {
            run.checkpoint = at;
            run.atCheckpoint = world.get<Transform>(player.body).position;
            for (usize i = 0; i < kOutpostSoldiers.size(); ++i)
            {
                run.soldiersAtCheckpoint.at(i) =
                    world.get<Transform>(current(f, kOutpostSoldiers.at(i))).position;
            }
        }
        if (run.died < 0 && mission.deaths > 0)
        {
            run.died = at;
            run.noticeAtDeath = world.get<UiText>(f.named("Mission Notice")).key;
        }
        if (run.restored < 0 && mission.loads > 0)
        {
            run.restored = at;
            run.afterRestore = progressOf(f);
            run.newBody = player.body != oldBody && player.body == current(f, "Player");
            run.restoredAt = world.get<Transform>(player.body).position;
            run.healthAfterRestore = world.get<shooter::Health>(player.body).current;
            run.ragdollAfterRestore =
                world.get<Ragdoll>(player.model).active || f.play->game()->physics().hasRagdoll(player.model);
            run.lookAtFollows = world.get<LookAt>(f.named("Guide")).target == player.model;
            run.camerasFollow =
                world.get<VirtualCamera>(current(f, "Shoulder Camera")).follow == player.body &&
                world.get<VirtualCamera>(current(f, "Aim Camera")).follow == player.body;
            run.rifleAmmo = player.weapons[0].ammo;
            run.noticeAfterRestore = isEnabledInHierarchy(world, f.named("Mission Notice"));
            for (usize i = 0; i < kOutpostSoldiers.size(); ++i)
            {
                const Entity soldier = current(f, kOutpostSoldiers.at(i));
                run.soldierHealth.at(i) = world.get<shooter::Health>(soldier).current;
                run.soldiersAfterRestore.at(i) = world.get<Transform>(soldier).position;
            }
        }
        if (run.restored >= 0 && at == run.restored + 2)
        {
            run.markerAfterRestore = markerTarget(f);
        }
    });
    const shooter::Mission& mission = missionOf(f);
    run.deaths = mission.deaths;
    run.loads = mission.loads;
    run.checkpointsSaved = mission.checkpointsSaved;
    run.end = f.world().get<Transform>(f.player().body).position;
    return run;
}

} // namespace

TEST_CASE(
    "the shooter's player who dies in the outpost is back at the gate's checkpoint with full health and the "
    "soldiers where they stood, the same twice")
{
    const DeathRun first = runDeath();
    CAPTURE(first.checkpoint);
    CAPTURE(first.died);
    CAPTURE(first.restored);
    REQUIRE(first.checkpoint > 0);
    REQUIRE(first.died > first.checkpoint);
    REQUIRE(first.restored > first.died);
    CHECK(first.noticeAtDeath == "shooter.mission.down");
    // Three seconds after the death, and two updates for the save thread.
    CHECK(first.restored - first.died == doctest::Approx(180).epsilon(0.03));
    CHECK(first.afterRestore.objective == 2);
    CHECK(first.afterRestore.checkpoints == 2);
    CHECK(first.newBody);
    CHECK(glm::length(first.restoredAt - first.atCheckpoint) < 0.25f);
    CHECK(first.healthAfterRestore == doctest::Approx(100.0));
    CHECK_FALSE(first.ragdollAfterRestore);
    CHECK(first.lookAtFollows);
    CHECK(first.camerasFollow);
    CHECK(first.rifleAmmo == 30);
    CHECK_FALSE(first.noticeAfterRestore);
    for (usize i = 0; i < kOutpostSoldiers.size(); ++i)
    {
        CAPTURE(i);
        CHECK(first.soldierHealth.at(i) == doctest::Approx(100.0));
        CHECK(glm::length(first.soldiersAfterRestore.at(i) - first.soldiersAtCheckpoint.at(i)) < 0.25f);
    }
    CHECK(std::find(kOutpostSoldiers.begin(), kOutpostSoldiers.end(), first.markerAfterRestore) !=
          kOutpostSoldiers.end());
    CHECK(first.deaths == 1);
    CHECK(first.loads == 1);
    CHECK(first.checkpointsSaved == 2);

    const DeathRun second = runDeath();
    CHECK(second.checkpoint == first.checkpoint);
    CHECK(second.died == first.died);
    CHECK(second.restored == first.restored);
    CHECK(second.restoredAt == first.restoredAt);
    CHECK(second.end == first.end);
}

namespace
{

// What a save in the middle of outpost.json and its load after the end restored.
struct MiddleRun
{
    i32 saved = -1;         // the save was asked for, after the first soldier fell
    std::string fallenName; // that soldier
    shooter::MissionProgress atSave{};
    Vec3 playerAtSave{0.0f};
    bool completeBeforeLoad = false;
    shooter::MissionProgress afterLoad{};
    Vec3 playerAfterLoad{0.0f};
    u32 rifleAmmoAtSave = 0;
    u32 rifleAmmoAfterLoad = 0;
    bool fallenStaysDead = false; // tagged Fallen, dead and hidden
    u32 livingSoldiers = 0;       // with full health and shown
    u32 kills = 0;
    std::string objectiveText;
    u32 loads = 0;
};

MiddleRun runMiddle()
{
    RangeFixture f(outpost());
    MiddleRun run;
    SaveService* saves = f.play->saves();
    REQUIRE(saves != nullptr);
    playTrack(f, "outpost.json", [&](u32 frame) {
        if (run.saved < 0 && deadSoldiers(f) == 1)
        {
            run.saved = static_cast<i32>(frame);
            for (const std::string_view name : kOutpostSoldiers)
            {
                const shooter::Health* health = f.world().tryGet<shooter::Health>(current(f, name));
                if (health != nullptr && health->dead)
                {
                    run.fallenName = std::string(name);
                }
            }
            REQUIRE(saves->save("middle", {.title = {}, .playSeconds = 0.0, .gameVersion = 1, .custom = {}})
                        .hasValue());
        }
        if (run.saved >= 0 && static_cast<i32>(frame) == run.saved + 1)
        {
            // The save captured the World in this update, before it moved.
            run.atSave = progressOf(f);
            run.playerAtSave = f.world().get<Transform>(f.player().body).position;
            run.rifleAmmoAtSave = f.player().weapons[0].ammo;
        }
    });
    run.completeBeforeLoad = progressOf(f).objective == 4;
    REQUIRE(saves->slot("middle").has_value());
    REQUIRE(saves->load("middle").hasValue());
    for (u32 i = 0; i < 10 && missionOf(f).loads == 0; ++i)
    {
        f.step();
    }
    f.step(2);
    World& world = f.world();
    run.loads = missionOf(f).loads;
    run.afterLoad = progressOf(f);
    run.playerAfterLoad = world.get<Transform>(f.player().body).position;
    run.rifleAmmoAfterLoad = f.player().weapons[0].ammo;
    for (const std::string_view name : kOutpostSoldiers)
    {
        const Entity soldier = current(f, name);
        const shooter::Health& health = world.get<shooter::Health>(soldier);
        if (name == run.fallenName)
        {
            run.fallenStaysDead =
                world.has<shooter::Fallen>(soldier) && health.dead && !isEnabledInHierarchy(world, soldier);
        }
        else if (!health.dead && health.current == health.max && isEnabledInHierarchy(world, soldier))
        {
            ++run.livingSoldiers;
        }
    }
    run.kills = world.get<shooter::Combat>(f.self).kills;
    run.objectiveText = world.get<UiText>(f.named("Objective Text")).key;
    return run;
}

} // namespace

TEST_CASE(
    "a saved game of the outpost loaded after the mission's end puts back the objective, the player and "
    "the soldiers, and the one that fell before the save stays dead, the same twice")
{
    const MiddleRun first = runMiddle();
    CAPTURE(first.saved);
    REQUIRE(first.saved > 0);
    REQUIRE_FALSE(first.fallenName.empty());
    CHECK(first.atSave.objective == 2);
    CHECK(first.completeBeforeLoad);
    CHECK(first.loads == 1);
    CHECK(first.afterLoad.objective == first.atSave.objective);
    CHECK(first.afterLoad.checkpoints == first.atSave.checkpoints);
    CHECK(first.afterLoad.ammo == first.atSave.ammo);
    CHECK(first.afterLoad.seconds > first.atSave.seconds);
    CHECK(first.afterLoad.seconds < first.atSave.seconds + 0.2f);
    CHECK(glm::length(first.playerAfterLoad - first.playerAtSave) < 0.25f);
    CHECK(first.rifleAmmoAfterLoad == first.rifleAmmoAtSave);
    CHECK(first.rifleAmmoAtSave < 30);
    CHECK(first.fallenStaysDead);
    CHECK(first.livingSoldiers == 2);
    CHECK(first.kills == 1);
    CHECK(first.objectiveText == "shooter.objective.clear");

    const MiddleRun second = runMiddle();
    CHECK(second.saved == first.saved);
    CHECK(second.fallenName == first.fallenName);
    CHECK(second.playerAfterLoad == first.playerAfterLoad);
    CHECK(second.afterLoad.seconds == first.afterLoad.seconds);
}

TEST_CASE(
    "the outpost is a saved mission level at sunset whose sensors the navmesh leaves out, the range has no "
    "mission, and a broken missions.json leaves the outpost without one")
{
    {
        RangeFixture f(outpost());
        World& world = f.world();
        const Entity sky = f.named("Sky");
        CHECK(world.get<SkyAtmosphere>(sky).timeOfDay == doctest::Approx(17.4).epsilon(0.001));
        CHECK(world.get<DayNightCycle>(sky).dayLength == doctest::Approx(7200.0));
        const NavMeshSurface& surface = world.get<NavMeshSurface>(f.named("Outpost Navigation"));
        for (const std::string_view name : {"Gate Trigger", "Tower Trigger"})
        {
            CAPTURE(name);
            const RigidBody& body = world.get<RigidBody>(f.named(name));
            CHECK(body.sensor);
            CHECK(body.motionType == MotionType::Static);
            CHECK((surface.layerMask >> body.layer & 1u) == 0);
        }
        CHECK(world.has<Saved>(f.named("Player")));
        for (const std::string_view name : kOutpostSoldiers)
        {
            CAPTURE(name);
            CHECK(world.has<Saved>(f.named(name)));
            CHECK(world.has<shooter::Soldier>(f.named(name)));
        }
        const shooter::Mission& mission = missionOf(f);
        CHECK(mission.index == 0);
        CHECK(world.has<Saved>(mission.progress));
        CHECK(mission.targets[1] == f.named("Gate Trigger"));
        CHECK(mission.markers[3] == f.named("Radio Tower"));
        f.step(5);
        CHECK(world.get<UiText>(f.named("Mission Title")).key == "shooter.mission.outpost");
        CHECK(world.get<UiText>(f.named("Objective Text")).key == "shooter.objective.briefing");
        CHECK(markerTarget(f) == "Guide");
        CHECK(world.get<UiAnchor>(f.named("Objective Marker")).clampToEdge);
        CHECK_FALSE(isEnabledInHierarchy(world, f.named("Mission Notice")));
        // The first checkpoint, at the start.
        CHECK(missionOf(f).checkpointsSaved == 1);
    }
    {
        RangeFixture range({.without = enemiesBut("")});
        CHECK(missionOf(range).index == shooter::kNoMission);
        CHECK(current(range, "Mission Progress").isNull());
    }
    RangeFixture broken({.missions = missionsWith(R"("kind": "clear")", R"("kind": "escort")"),
                         .scene = "assets:/scenes/outpost.scene"});
    CHECK(broken.world().get<shooter::MissionBook>(broken.self).count == 0);
    CHECK(missionOf(broken).index == shooter::kNoMission);
    broken.step(3);
    CHECK(broken.play->saves()->slot(shooter::kCheckpointSlot) == std::nullopt);
}

namespace
{

constexpr std::string_view kFacilityScene = "assets:/scenes/facility.scene";
constexpr std::array<std::string_view, 2> kFacilityGuards{"Guard West", "Guard East"};

// What the player carried out of the outpost or into the facility.
struct Carried
{
    Entity body{};
    Entity model{};
    f32 health = 0.0f;
    u32 weapon = 0;
    std::array<u32, 2> ammo{};
    std::array<u32, 2> reserve{};
    Vec3 position{0.0f};
};

Carried carried(RangeFixture& f)
{
    const shooter::Player& player = f.player();
    Carried out{.body = player.body,
                .model = player.model,
                .health = f.world().get<shooter::Health>(player.body).current,
                .weapon = player.weapon,
                .ammo = {player.weapons[0].ammo, player.weapons[1].ammo},
                .reserve = {player.weapons[0].reserve, player.weapons[1].reserve},
                .position = f.world().get<Transform>(player.body).position};
    return out;
}

// Plays outpost.json, then steps until the facility it leads into has swapped in and is ready; returns the
// updates that took, and what the player carried at the end of the outpost.
u32 playOutpostIntoFacility(RangeFixture& f, Carried& atOutpostEnd)
{
    playTrack(f, "outpost.json", [](u32) {});
    atOutpostEnd = carried(f);
    const SceneService& scenes = f.play->game()->scenes();
    u32 updates = 0;
    while (!(scenes.currentScene() == kFacilityScene && scenes.isReady()) && updates < 900)
    {
        f.step();
        ++updates;
    }
    REQUIRE(scenes.currentScene() == kFacilityScene);
    return updates;
}

// What one run of outpost.json, the scene change and facility.json saw.
struct CampaignRun
{
    u32 changeUpdates = 0; // from the end of outpost.json to the facility being ready
    Carried atOutpostEnd{};
    Carried inFacility{};        // just after the swap
    Vec3 playerStart{0.0f};      // the facility's "Player Start"
    bool outpostGone = false;    // the Guide, the outpost's soldiers and its Mission Progress
    bool keptPersistent = false; // the Player, its Body, its cameras and the module's state
    bool camerasFollow = false;
    u32 sceneChanges = 0;
    std::string titleAfterChange;
    std::string slotMissionAfterChange; // the checkpoint saved when the facility was ready
    bool night = false;
    f32 timeOfDay = 0.0f;
    f32 floodlight = 0.0f; // intensity of a floodlight that follows the night
    std::vector<i32> objectiveFrames;
    std::vector<std::string> markerTargets;
    TextLog objectiveTexts;
    TextLog notices;
    shooter::MissionProgress progress{};
    u32 checkpointsSaved = 0;
    u32 deaths = 0;
    u32 kills = 0;
    u32 enemyHits = 0;
    u32 mechTelegraphs = 0;
    u32 mechShots = 0;
    u32 mechHits = 0;
    bool mechWrecked = false;
    f32 completedAt = 0.0f;
    Vec3 end{0.0f};
};

CampaignRun runCampaign()
{
    RangeFixture f(outpost());
    CampaignRun run;
    const Entity shooterState = f.self;
    const std::array cameras{f.named("Shoulder Camera"), f.named("Aim Camera"), f.named("Camera")};
    run.changeUpdates = playOutpostIntoFacility(f, run.atOutpostEnd);
    World& world = f.world();
    run.inFacility = carried(f);
    run.playerStart = world.get<Transform>(current(f, "Player Start")).position;
    run.outpostGone = current(f, "Guide").isNull() && current(f, "Soldier Gate").isNull() &&
                      world.get<shooter::MissionProgress>(current(f, "Mission Progress")).mission == 1;
    run.keptPersistent = world.isAlive(shooterState) && world.has<Persistent>(run.inFacility.body) &&
                         run.inFacility.body == run.atOutpostEnd.body &&
                         run.inFacility.model == run.atOutpostEnd.model;
    for (const Entity camera : cameras)
    {
        run.keptPersistent = run.keptPersistent && world.isAlive(camera) && world.has<Persistent>(camera);
    }
    run.camerasFollow = world.get<VirtualCamera>(cameras[0]).follow == run.inFacility.body &&
                        world.get<VirtualCamera>(cameras[1]).follow == run.inFacility.body;
    run.sceneChanges = missionOf(f).sceneChanges;
    run.titleAfterChange = world.get<UiText>(current(f, "Mission Title")).key;
    const Entity sky = current(f, "Sky");
    run.night = world.get<DayNightState>(sky).night;
    run.timeOfDay = world.get<SkyAtmosphere>(sky).timeOfDay;
    run.floodlight = world.get<PointLight>(current(f, "Floodlight Yard")).intensity;

    const Entity mech = current(f, "Facility Mech");
    u32 objective = 0;
    playTrack(f, "facility.json", [&](u32 frame) {
        const shooter::MissionProgress progress = progressOf(f);
        if (frame == 0)
        {
            run.markerTargets.push_back(markerTarget(f));
        }
        if (frame == 1)
        {
            // The checkpoint saved when the facility was ready, in the update it swapped in.
            const std::optional<SaveSlotInfo> slot = f.play->saves()->slot(shooter::kCheckpointSlot);
            run.slotMissionAfterChange = slot ? std::string(slot->metadata.custom) : std::string();
        }
        if (progress.objective != objective)
        {
            objective = progress.objective;
            run.objectiveFrames.push_back(static_cast<i32>(frame));
            run.markerTargets.push_back(markerTarget(f));
        }
        run.objectiveTexts.observe(f, current(f, "Objective Text"));
        run.notices.observe(f, current(f, "Mission Notice"));
    });
    const shooter::Mission& mission = missionOf(f);
    run.progress = progressOf(f);
    run.checkpointsSaved = mission.checkpointsSaved;
    run.deaths = mission.deaths;
    run.completedAt = mission.completedAt;
    run.kills = world.get<shooter::Combat>(f.self).kills;
    run.enemyHits = f.player().enemyHits;
    const shooter::Mech& state = world.get<shooter::Mech>(mech);
    run.mechTelegraphs = state.telegraphs;
    run.mechShots = state.shots;
    run.mechHits = state.hits;
    run.mechWrecked = state.wrecked;
    run.end = world.get<Transform>(f.player().body).position;
    return run;
}

} // namespace

TEST_CASE("the shooter's outpost leads into the facility at night with the same player, its weapons, "
          "ammunition and health; the guards and the mech fall and the extraction ends it, the same twice")
{
    const CampaignRun first = runCampaign();
    // Five seconds after the outpost's end, the scene changes and is ready in the same update.
    CHECK(first.changeUpdates > 150);
    CHECK(first.changeUpdates < 400);
    CHECK(first.outpostGone);
    CHECK(first.keptPersistent);
    CHECK(first.camerasFollow);
    CHECK(first.sceneChanges == 1);
    CHECK(first.inFacility.health == first.atOutpostEnd.health);
    CHECK(first.inFacility.weapon == first.atOutpostEnd.weapon);
    CHECK(first.inFacility.ammo == first.atOutpostEnd.ammo);
    CHECK(first.inFacility.reserve == first.atOutpostEnd.reserve);
    CHECK(first.atOutpostEnd.reserve[0] < 120);
    CHECK(glm::length(first.inFacility.position - first.playerStart) < 0.05f);
    CHECK(first.titleAfterChange == "shooter.mission.facility");
    CHECK(first.slotMissionAfterChange == "facility");
    CHECK(first.night);
    CHECK(first.timeOfDay > 22.5f);
    CHECK(first.floodlight > 30.0f);

    CAPTURE(first.objectiveFrames.size());
    REQUIRE(first.objectiveFrames.size() == 4);
    for (usize i = 1; i < first.objectiveFrames.size(); ++i)
    {
        CHECK(first.objectiveFrames[i] > first.objectiveFrames[i - 1]);
    }
    CHECK(first.markerTargets.at(0) == "Facility Gate");
    CHECK(std::find(kFacilityGuards.begin(), kFacilityGuards.end(), first.markerTargets.at(1)) !=
          kFacilityGuards.end());
    CHECK(first.markerTargets.at(2) == "Facility Mech");
    CHECK(first.markerTargets.at(3) == "Extraction Pad");
    CHECK(first.markerTargets.at(4).empty());
    CHECK(first.objectiveTexts.keys ==
          std::vector<std::string>{"shooter.objective.entry", "shooter.objective.guards",
                                   "shooter.objective.mech", "shooter.objective.extract",
                                   "shooter.objective.done"});
    // The guards fall while the gate's checkpoint still shows, so one notice shows both.
    CHECK(first.notices.keys == std::vector<std::string>{"shooter.mission.checkpoint",
                                                         "shooter.mission.checkpoint",
                                                         "shooter.mission.complete"});
    // The checkpoints: the start, the gate, the guards and the mech.
    CHECK(first.checkpointsSaved == 4);
    CHECK(first.progress.checkpoints == 4);
    CHECK(first.progress.objective == 4);
    CHECK(first.progress.mission == 1);
    CHECK(first.deaths == 0);
    CHECK(first.kills == 3);
    // The mech braced for its volleys and fired, and the player stepped out of them.
    CHECK(first.mechTelegraphs >= 1);
    CHECK(first.mechShots > 0);
    CHECK(first.mechHits == 0);
    CHECK(first.mechWrecked);
    CHECK(first.completedAt == doctest::Approx(first.progress.seconds));
    CHECK(first.end.z < -45.0f);

    const CampaignRun second = runCampaign();
    CHECK(second.changeUpdates == first.changeUpdates);
    CHECK(second.inFacility.ammo == first.inFacility.ammo);
    CHECK(second.objectiveFrames == first.objectiveFrames);
    CHECK(second.markerTargets == first.markerTargets);
    CHECK(second.enemyHits == first.enemyHits);
    CHECK(second.completedAt == first.completedAt);
    CHECK(second.end == first.end);
}

namespace
{

// What the facility's checkpoint at the gate saved and what loading it later put back.
struct FacilityCheckpointRun
{
    i32 checkpoint = -1; // the gate was reached and the checkpoint saved
    Vec3 atCheckpoint{0.0f};
    u32 rifleAtCheckpoint = 0;
    std::array<Vec3, 2> guardsAtCheckpoint{};
    i32 loadedAt = -1; // a guard had fallen; the checkpoint was loaded
    bool newBody = false;
    bool stillPersistent = false;
    bool camerasFollow = false;
    std::string scene;
    shooter::MissionProgress afterLoad{};
    Vec3 playerAfterLoad{0.0f};
    f32 healthAfterLoad = 0.0f;
    u32 rifleAfterLoad = 0;
    std::array<f32, 2> guardHealth{};
    std::array<Vec3, 2> guardsAfterLoad{};
    std::string objectiveText;
    std::string markerAfterLoad;
    u32 loads = 0;
};

FacilityCheckpointRun runFacilityCheckpoint()
{
    RangeFixture f(outpost());
    Carried atOutpostEnd{};
    static_cast<void>(playOutpostIntoFacility(f, atOutpostEnd));
    FacilityCheckpointRun run;
    World& world = f.world();
    const JsonDocument track =
        JsonDocument::parse(readText(shooterAssets() / "data" / "autoplay" / "facility.json")).value();
    const JsonValue events = track.root().find("events");
    u32 next = 0;
    const Entity oldBody = f.player().body;
    const auto deadGuards = [&] {
        u32 dead = 0;
        for (const std::string_view name : kFacilityGuards)
        {
            const shooter::Health* health = world.tryGet<shooter::Health>(current(f, name));
            dead += health != nullptr && health->dead ? 1u : 0u;
        }
        return dead;
    };
    for (u32 frame = 0; frame < 1200 && run.loadedAt < 0; ++frame)
    {
        while (next < events.size() && events[next].find("frame").asU64() == std::optional<u64>(frame))
        {
            std::string params;
            REQUIRE(events[next].find("inject").write(params).hasValue());
            ok(f.editor(), "input.inject", params);
            ++next;
        }
        f.step();
        if (run.checkpoint < 0 && progressOf(f).objective == 1)
        {
            // The checkpoint captured the World in this update.
            run.checkpoint = static_cast<i32>(frame);
            run.atCheckpoint = world.get<Transform>(f.player().body).position;
            run.rifleAtCheckpoint = f.player().weapons[0].ammo;
            for (usize i = 0; i < kFacilityGuards.size(); ++i)
            {
                run.guardsAtCheckpoint.at(i) =
                    world.get<Transform>(current(f, kFacilityGuards.at(i))).position;
            }
        }
        if (run.checkpoint >= 0 && deadGuards() == 1)
        {
            run.loadedAt = static_cast<i32>(frame);
            REQUIRE(f.play->saves()->load(shooter::kCheckpointSlot).hasValue());
        }
    }
    REQUIRE(run.loadedAt > 0);
    ok(f.editor(), "input.inject",
       R"({"mouseButtons": [{"button": "Left", "down": false}, {"button": "Right", "down": false}]})");
    for (u32 i = 0; i < 10 && missionOf(f).loads == 0; ++i)
    {
        f.step();
    }
    f.step(2);
    const shooter::Player& player = f.player();
    run.loads = missionOf(f).loads;
    run.newBody = player.body != oldBody && player.body == current(f, "Player");
    run.stillPersistent = world.has<Persistent>(player.body);
    run.camerasFollow = world.get<VirtualCamera>(current(f, "Shoulder Camera")).follow == player.body &&
                        world.get<VirtualCamera>(current(f, "Aim Camera")).follow == player.body;
    run.scene = std::string(f.play->game()->scenes().currentScene());
    run.afterLoad = progressOf(f);
    run.playerAfterLoad = world.get<Transform>(player.body).position;
    run.healthAfterLoad = world.get<shooter::Health>(player.body).current;
    run.rifleAfterLoad = player.weapons[0].ammo;
    for (usize i = 0; i < kFacilityGuards.size(); ++i)
    {
        const Entity guard = current(f, kFacilityGuards.at(i));
        run.guardHealth.at(i) = world.get<shooter::Health>(guard).current;
        run.guardsAfterLoad.at(i) = world.get<Transform>(guard).position;
    }
    run.objectiveText = world.get<UiText>(current(f, "Objective Text")).key;
    run.markerAfterLoad = markerTarget(f);
    return run;
}

} // namespace

TEST_CASE("the facility's checkpoint at the gate, loaded after a guard fell, puts back the Persistent player "
          "with its weapons and both guards, the same twice")
{
    const FacilityCheckpointRun first = runFacilityCheckpoint();
    CAPTURE(first.checkpoint);
    CAPTURE(first.loadedAt);
    REQUIRE(first.checkpoint > 0);
    REQUIRE(first.loadedAt > first.checkpoint);
    CHECK(first.loads == 1);
    CHECK(first.scene == kFacilityScene);
    CHECK(first.afterLoad.mission == 1);
    CHECK(first.afterLoad.objective == 1);
    CHECK(first.afterLoad.checkpoints == 2);
    CHECK(first.newBody);
    CHECK(first.stillPersistent);
    CHECK(first.camerasFollow);
    CHECK(glm::length(first.playerAfterLoad - first.atCheckpoint) < 0.25f);
    CHECK(first.healthAfterLoad == doctest::Approx(100.0));
    CHECK(first.rifleAfterLoad == first.rifleAtCheckpoint);
    for (usize i = 0; i < kFacilityGuards.size(); ++i)
    {
        CAPTURE(i);
        CHECK(first.guardHealth.at(i) == doctest::Approx(100.0));
        CHECK(glm::length(first.guardsAfterLoad.at(i) - first.guardsAtCheckpoint.at(i)) < 0.25f);
    }
    CHECK(first.objectiveText == "shooter.objective.guards");
    CHECK(std::find(kFacilityGuards.begin(), kFacilityGuards.end(), first.markerAfterLoad) !=
          kFacilityGuards.end());

    const FacilityCheckpointRun second = runFacilityCheckpoint();
    CHECK(second.checkpoint == first.checkpoint);
    CHECK(second.loadedAt == first.loadedAt);
    CHECK(second.playerAfterLoad == first.playerAfterLoad);
}

namespace
{

// The player's Persistent and saved cameras, each following the Player.
void checkCameras(RangeFixture& f, Entity player)
{
    World& world = f.world();
    for (const std::string_view name : {"Shoulder Camera", "Aim Camera", "Camera"})
    {
        CAPTURE(name);
        std::array<Entity, 2> found{};
        REQUIRE(f.play->game()->scenes().findAll(name, found) == 1);
        CHECK(world.has<Persistent>(found[0]));
        CHECK(world.has<Saved>(found[0]));
    }
    CHECK(world.get<VirtualCamera>(current(f, "Shoulder Camera")).follow == player);
    CHECK(world.get<VirtualCamera>(current(f, "Aim Camera")).follow == player);
    CHECK(f.player().camera == current(f, "Shoulder Camera"));
    CHECK(f.player().view == current(f, "Camera"));
}

// Walks forward for a second: the player moves and the brain's Camera stays over its shoulder.
void checkWalking(RangeFixture& f)
{
    World& world = f.world();
    const Entity player = f.player().body;
    const Vec3 from = world.get<Transform>(player).position;
    ok(f.editor(), "input.inject", R"({"keys": [{"key": "W", "down": true}]})");
    f.step(60);
    ok(f.editor(), "input.inject", R"({"keys": [{"key": "W", "down": false}]})");
    const Vec3 to = world.get<Transform>(player).position;
    CHECK(glm::length(to - from) > 1.5f);
    const Entity view = current(f, "Camera");
    CHECK(world.get<CameraBrainState>(view).live == current(f, "Shoulder Camera"));
    CHECK(glm::length(world.get<Transform>(view).position - to) < 5.0f);
}

} // namespace

TEST_CASE(
    "the facility played on its own makes the player and its cameras at the Player Start; lights follow "
    "the night, its sensors are left out of both navmeshes, and the guards and the mech are saved")
{
    RangeFixture f({.scene = std::string(kFacilityScene)});
    World& world = f.world();
    const Entity player = current(f, "Player");
    REQUIRE(world.isAlive(player));
    CHECK(f.player().body == player);
    CHECK(world.has<Persistent>(player));
    CHECK(world.has<Saved>(player));
    CHECK(world.has<PlayerSpawn>(f.named("Player Start")));
    CHECK(glm::length(world.get<Transform>(player).position -
                      world.get<Transform>(f.named("Player Start")).position) < 0.01f);
    checkCameras(f, player);
    CHECK(world.has<Persistent>(f.self));
    const Entity sky = f.named("Sky");
    CHECK(world.get<SkyAtmosphere>(sky).timeOfDay == doctest::Approx(22.5).epsilon(0.001));
    CHECK(world.get<DayNightCycle>(sky).dayLength == doctest::Approx(7200.0));
    for (const std::string_view name : {"Facility Navigation", "Facility Mech Navigation"})
    {
        const NavMeshSurface& surface = world.get<NavMeshSurface>(f.named(name));
        for (const std::string_view trigger : {"Entry Trigger", "Extraction Trigger"})
        {
            CAPTURE(name);
            CAPTURE(trigger);
            const RigidBody& body = world.get<RigidBody>(f.named(trigger));
            CHECK(body.sensor);
            CHECK((surface.layerMask >> body.layer & 1u) == 0);
        }
    }
    CHECK(world.get<NavMeshSurface>(f.named("Facility Mech Navigation")).agentType ==
          world.get<NavAgent>(f.named("Facility Mech")).agentType);
    for (const std::string_view name : {"Guard West", "Guard East", "Facility Mech"})
    {
        CAPTURE(name);
        CHECK(world.has<Saved>(f.named(name)));
        CHECK(world.has<shooter::Health>(f.named(name)));
    }
    CHECK(world.has<shooter::Mech>(f.named("Facility Mech")));
    CHECK(world.get<LightAnimator>(f.named("Floodlight Gate West")).followDayNight);
    CHECK(world.get<LightAnimator>(f.named("Floodlight Laboratory")).pattern == LightPattern::Noise);
    CHECK(world.get<LightAnimator>(f.named("Hangar Beacon")).pattern == LightPattern::Pulse);
    const shooter::Mission& mission = missionOf(f);
    CHECK(mission.index == 1);
    CHECK(mission.targets[0] == f.named("Entry Trigger"));
    CHECK(mission.markers[3] == f.named("Extraction Pad"));
    // The mission runs with the player it made: the checkpoint of its start is saved.
    f.step(10);
    CHECK(world.get<UiText>(f.named("Mission Title")).key == "shooter.mission.facility");
    CHECK(missionOf(f).checkpointsSaved == 1);
    CHECK(markerTarget(f) == "Facility Gate");
    checkWalking(f);
    std::array<Entity, 2> players{};
    CHECK(f.play->game()->scenes().findAll("Player", players) == 1);
}

TEST_CASE("a slot of the facility loaded from an empty scene brings back the player and its working cameras")
{
    RangeFixture f({.scene = std::string(kFacilityScene)});
    f.step(10);
    REQUIRE(missionOf(f).checkpointsSaved == 1);
    const Vec3 saved = f.world().get<Transform>(current(f, "Player")).position;

    // The scene of a later launch that has no player: the module keeps only its own state.
    // Another seed, as every launch of the player has its own ids.
    ok(f.editor(), "play.stop");
    ok(f.editor(), "scene.new", R"({"discardChanges":true})");
    ok(f.editor(), "scene.save_as", R"({"path":"assets:/scenes/empty.scene","overwrite":true})");
    ok(f.editor(), "play.start", R"({"fixedStep":true,"seed":7})");
    World& world = f.world();
    f.self = Entity{};
    world.query<const shooter::Player>().each(
        [&f](Entity entity, const shooter::Player&) { f.self = entity; });
    REQUIRE(world.isAlive(f.self));
    CHECK(current(f, "Player").isNull());
    CHECK(current(f, "Camera").isNull());

    REQUIRE(f.play->saves()->load(shooter::kCheckpointSlot).hasValue());
    for (u32 i = 0; i < 20 && missionOf(f).loads == 0; ++i)
    {
        f.step();
    }
    f.step(2);
    CHECK(missionOf(f).loads == 1);
    CHECK(f.play->game()->scenes().currentScene() == kFacilityScene);
    std::array<Entity, 2> players{};
    REQUIRE(f.play->game()->scenes().findAll("Player", players) == 1);
    const Entity player = players[0];
    CHECK(f.player().body == player);
    CHECK(world.has<Persistent>(player));
    CHECK(glm::length(world.get<Transform>(player).position - saved) < 0.25f);
    CHECK(world.get<shooter::Health>(player).current == doctest::Approx(100.0));
    checkCameras(f, player);
    CHECK(progressOf(f).mission == 1);
    CHECK(markerTarget(f) == "Facility Gate");
    checkWalking(f);
}

namespace
{

// The Mixamo names the placeholder joints have in the generated pack.
constexpr std::array<std::pair<std::string_view, std::string_view>, 17> kMixamoJoints{{
    {"hips", "mixamorig:Hips"},
    {"spine", "mixamorig:Spine"},
    {"chest", "mixamorig:Spine2"},
    {"neck", "mixamorig:Neck"},
    {"head", "mixamorig:Head"},
    {"upperarm_l", "mixamorig:LeftArm"},
    {"forearm_l", "mixamorig:LeftForeArm"},
    {"hand_l", "mixamorig:LeftHand"},
    {"upperarm_r", "mixamorig:RightArm"},
    {"forearm_r", "mixamorig:RightForeArm"},
    {"hand_r", "mixamorig:RightHand"},
    {"thigh_l", "mixamorig:LeftUpLeg"},
    {"shin_l", "mixamorig:LeftLeg"},
    {"foot_l", "mixamorig:LeftFoot"},
    {"thigh_r", "mixamorig:RightUpLeg"},
    {"shin_r", "mixamorig:RightLeg"},
    {"foot_r", "mixamorig:RightFoot"},
}};

// @p text with every `"<key>":"<placeholder joint>"` (with or without a space after the colon) named as in
// Mixamo.
std::string withMixamoJoints(std::string text, std::string_view key)
{
    for (const auto& [from, to] : kMixamoJoints)
    {
        for (const std::string_view gap : {"", " "})
        {
            const std::string needle = std::format(R"("{}":{}"{}")", key, gap, from);
            const std::string replacement = std::format(R"("{}":{}"{}")", key, gap, to);
            for (usize at = text.find(needle); at != std::string::npos; at = text.find(needle, at))
            {
                text.replace(at, needle.size(), replacement);
                at += replacement.size();
            }
        }
    }
    return text;
}

// A small pack folder generated from the placeholders: the soldier with Mixamo joint names and its ragdoll
// profile, the creature as a rifle and as the hero's head (a part on its neck), the player's graph with
// another roll clip, a wall material and the props of the range. Its mapping also names files the folder
// lacks (the mech, the pistol, a cover material and the soldier's graph), which keep their placeholders.
std::vector<std::pair<std::string, std::string>> generatedPack()
{
    const std::filesystem::path assets = shooterAssets();
    std::string graph = readText(assets / "animations" / "player.animgraph");
    constexpr std::string_view kRoll = "mannequin.gltf#animation/roll";
    const usize roll = graph.find(kRoll);
    REQUIRE(roll != std::string::npos);
    graph.replace(roll, kRoll.size(), "mannequin.gltf#animation/crouch_idle");
    return {
        {"heroes/hero.gltf", withMixamoJoints(readText(assets / "models" / "soldier.gltf"), "name")},
        {"heroes/soldier.bin", readText(assets / "models" / "soldier.bin")},
        {"heroes/hero.ragdoll",
         withMixamoJoints(readText(assets / "animations" / "humanoid.ragdoll"), "joint")},
        {"heroes/head.gltf", readText(assets / "models" / "creature.gltf")},
        {"heroes/head.material", readText(assets / "materials" / "range_wall.material")},
        {"weapons/rifle.gltf", readText(assets / "models" / "creature.gltf")},
        {"weapons/creature.bin", readText(assets / "models" / "creature.bin")},
        {"graphs/player.animgraph", graph},
        {"materials/wall.material", readText(assets / "materials" / "range_wall.material")},
        {"scenes/range_props.scene", R"({"format": "illusion.scene", "version": 2,
"types": {"illusion.Hierarchy": 1, "illusion.LocalTransform": 1, "illusion.MeshRenderer": 1, "illusion.Name": 1,
"illusion.Transform": 1}, "settings": {},
"entities": [
{"id": "6d61707065640001", "components": {"illusion.Name": {"value": "Mapped Props"},
 "illusion.Transform": {"position": [0.0, 0.0, 0.0], "rotation": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]}}},
{"id": "6d61707065640002", "components": {"illusion.Name": {"value": "Stump"},
 "illusion.Hierarchy": {"parent": "6d61707065640001", "order": 0},
 "illusion.LocalTransform": {"position": [12.0, 0.0, 3.0], "rotation": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]},
 "illusion.Transform": {"position": [12.0, 0.0, 3.0], "rotation": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]},
 "illusion.MeshRenderer": {"mesh": "assets:/external/weapons/rifle.gltf#mesh/0", "submesh": 0, "material": "",
  "layers": 1, "castShadows": true, "visible": true, "lodBias": 1.0, "decalLayers": 1}}}]})"},
    };
}

// The mapping of generatedPack().
std::string generatedMapping()
{
    std::string joints;
    for (const auto& [from, to] : kMixamoJoints)
    {
        joints += std::format(R"({}"{}": "{}")", joints.empty() ? "" : ", ", from, to);
    }
    return std::format(R"({{"format": "shooter.mapping", "version": 1,
"models": [
  {{"placeholder": "models/player.gltf", "asset": "heroes/hero.gltf", "rotation": [0, 90, 0], "scale": 1.1,
   "aimForward": [0, 1, 0], "profile": "heroes/hero.ragdoll", "joints": {{{}}},
   "parts": [{{"asset": "heroes/head.gltf", "joint": "mixamorig:Neck", "material": "heroes/head.material"}},
             {{"asset": "heroes/visor.gltf", "mesh": 2, "joint": "mixamorig:Head"}}]}},
  {{"placeholder": "models/mech.gltf", "asset": "enemies/mech.glb", "skin": 1}}],
"materials": [
  {{"placeholder": "materials/range_wall.material", "asset": "materials/wall.material"}},
  {{"placeholder": "materials/cover.material", "asset": "materials/cover.material"}}],
"graphs": [
  {{"placeholder": "animations/player.animgraph", "asset": "graphs/player.animgraph"}},
  {{"placeholder": "animations/soldier.animgraph", "asset": "graphs/soldier.animgraph"}}],
"sockets": [
  {{"model": "models/player.gltf", "attachment": "rifle", "asset": "weapons/rifle.gltf",
   "translation": [0, 0.1, 0.02], "rotation": [90, 0, 0], "scale": [0.5, 0.5, 0.5]}},
  {{"model": "models/player.gltf", "attachment": "pistol", "asset": "weapons/pistol.glb"}}],
"props": [{{"scene": "scenes/range.scene", "asset": "scenes/range_props.scene", "hide": ["Back Wall", "Cover 3"]}}]}})",
                       joints);
}

std::string mappingError(std::string_view json)
{
    const Expected<shooter::AssetMapping, std::string> mapping = shooter::parseMapping(json);
    REQUIRE_FALSE(mapping.hasValue());
    return mapping.error();
}

} // namespace

TEST_CASE("the shooter's mapping.json maps the owner's packs, and a mapping reads models, materials, graphs, "
          "sockets and props")
{
    const Expected<shooter::AssetMapping, std::string> shipped =
        shooter::parseMapping(readText(shooterAssets() / "mapping.json"));
    REQUIRE_MESSAGE(shipped.hasValue(), (shipped ? std::string() : shipped.error()));
    CHECK_FALSE(shipped->models.empty());
    CHECK_FALSE(shipped->graphs.empty());
    CHECK_FALSE(shipped->sockets.empty());

    const Expected<shooter::AssetMapping, std::string> mapping = shooter::parseMapping(generatedMapping());
    REQUIRE_MESSAGE(mapping.hasValue(), (mapping ? std::string() : mapping.error()));
    REQUIRE(mapping->models.size() == 2);
    const shooter::MappedModel& hero = mapping->models[0];
    CHECK(hero.placeholder == "models/player.gltf");
    CHECK(hero.asset == "heroes/hero.gltf");
    CHECK(hero.scale == doctest::Approx(1.1));
    CHECK(hero.hasAimForward);
    CHECK(hero.rename("hand_r") == "mixamorig:RightHand");
    CHECK(hero.rename("tail") == "tail");
    CHECK(angleBetween(hero.rotation * Vec3(0.0f, 0.0f, 1.0f), Vec3(1.0f, 0.0f, 0.0f)) < 1e-4f);
    CHECK(mapping->models[1].skin == 1);
    CHECK(mapping->materials.size() == 2);
    CHECK(mapping->graphs.size() == 2);
    REQUIRE(mapping->sockets.size() == 2);
    CHECK(mapping->sockets[0].attachment == "rifle");
    CHECK(mapping->sockets[0].scale == Vec3(0.5f));
    CHECK(mapping->props.at(0).scene == "scenes/range.scene");
    CHECK(mapping->props.at(0).hide == std::vector<std::string>{"Back Wall", "Cover 3"});
    REQUIRE(hero.parts.size() == 2);
    CHECK(hero.parts[0].asset == "heroes/head.gltf");
    CHECK(hero.parts[0].joint == "mixamorig:Neck");
    CHECK(hero.parts[0].material == "heroes/head.material");
    CHECK(hero.parts[1].mesh == 2);
    CHECK(hero.parts[1].material.empty());
    CHECK(shooter::parseMapping(R"({"format": "shooter.mapping", "version": 1})")->models.empty());
}

TEST_CASE("mapping.json problems are reported with the JSON path of the value")
{
    CHECK(mappingError("{").starts_with("not JSON"));
    CHECK(mappingError(R"({"format": "shooter.autoplay", "version": 1})") ==
          R"(/format: expected "shooter.mapping")");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 2})") == "/version: expected 1");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1, "models": {}})") ==
          "/models: expected an array of up to 64 entries");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "../outside.glb"}]})")
              .starts_with("/models/0/asset: expected a relative path"));
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "C:/packs/hero.glb"}]})")
              .starts_with("/models/0/asset: expected a relative path"));
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "hero.glb", "scale": 0}]})") ==
          "/models/0/scale: expected a number from 0.001 to 1000");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "hero.glb", "joints": {"hand_r": ""}}]})") ==
          "/models/0/joints/hand_r: expected the name of a joint");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "hero.glb", "rotation": [0, 400, 0]}]})") ==
          "/models/0/rotation: expected three numbers from -360 to 360");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "hero.glb", "aimForward": [0, 0, 0]}]})") ==
          "/models/0/aimForward: expected an axis of length 1");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"sockets": [{"model": "models/player.gltf", "asset": "rifle.glb"}]})") ==
          "/sockets/0/attachment: expected a name of 1 to 256 bytes");
    CHECK(mappingError(
              R"({"format": "shooter.mapping", "version": 1, "materials": [{"placeholder": "a.material"}]})")
              .starts_with("/materials/0/asset: expected a relative path"));
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1, "props": [{"asset": "props.scene"}]})")
              .starts_with("/props/0/scene: expected a relative path"));
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"props": [{"scene": "scenes/outpost.scene", "asset": "props.scene", "hide": "Forest"}]})") ==
          "/props/0/hide: expected an array of up to 64 Entity names");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"props": [{"scene": "scenes/outpost.scene", "asset": "props.scene", "hide": ["Forest", ""]}]})") ==
          "/props/0/hide/1: expected the name of an Entity");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "hero.glb", "parts": [{"asset": "head.gltf"}]}]})") ==
          "/models/0/parts/0/joint: expected a name of 1 to 256 bytes");
    CHECK(mappingError(R"({"format": "shooter.mapping", "version": 1,
"models": [{"placeholder": "models/player.gltf", "asset": "hero.glb", "parts": {}}]})") ==
          "/models/0/parts: expected an array of up to 8 parts");
}

TEST_CASE("the shooter maps the assets of its pack folder in place of their placeholders and keeps the "
          "placeholders of those the folder lacks")
{
    RangeFixture f({.mapping = generatedMapping(), .external = generatedPack()});
    World& world = f.world();
    const Entity body = f.named("Body");
    const MeshRenderer& renderer = world.get<MeshRenderer>(body);
    CHECK(renderer.mesh.path() == "assets:/external/heroes/hero.gltf#mesh/0");
    CHECK(renderer.material.empty());
    CHECK(world.get<Animator>(body).skeleton.path() == "assets:/external/heroes/hero.gltf#skin/0");
    CHECK(world.get<Animator>(body).graph.path() == "assets:/external/graphs/player.animgraph");
    // The Body faces the Player's -z; the mapping turns it a quarter more and scales it.
    const LocalTransform& local = world.get<LocalTransform>(body);
    CHECK(angleBetween(local.rotation * Vec3(0.0f, 0.0f, 1.0f), Vec3(-1.0f, 0.0f, 0.0f)) < 1e-3f);
    CHECK(local.scale.y == doctest::Approx(1.1));
    const Aim& aim = world.get<Aim>(body);
    CHECK(aim.joint == "mixamorig:RightHand");
    CHECK(aim.spine == "mixamorig:Spine2");
    CHECK(aim.forward == Vec3(0.0f, 1.0f, 0.0f));
    CHECK(world.get<Ragdoll>(body).profile.path() == "assets:/external/heroes/hero.ragdoll");
    const HitVolumes& volumes = world.get<HitVolumes>(body);
    CHECK(volumes.profile.path() == "assets:/external/heroes/hero.ragdoll");
    REQUIRE(volumes.parts.size() == 2);
    CHECK(volumes.parts[0].joint == "mixamorig:Hips");
    CHECK(volumes.parts[1].joint == "mixamorig:Head");

    // The rifle's socket model is there, the pistol's is not: it keeps its block on the mapped hand.
    const MeshRenderer& rifle = world.get<MeshRenderer>(f.named("rifle"));
    CHECK(rifle.mesh.path() == "assets:/external/weapons/rifle.gltf#mesh/0");
    const BoneAttachment& rifleSocket = world.get<BoneAttachment>(f.named("rifle"));
    CHECK(rifleSocket.joint == "mixamorig:RightHand");
    CHECK(rifleSocket.translation == Vec3(0.0f, 0.1f, 0.02f));
    CHECK(rifleSocket.scale == Vec3(0.5f));
    CHECK(world.get<MeshRenderer>(f.named("pistol")).mesh.path() == "builtin:/mesh/cube");
    const BoneAttachment& pistolSocket = world.get<BoneAttachment>(f.named("pistol"));
    CHECK(pistolSocket.joint == "mixamorig:RightHand");
    CHECK(pistolSocket.scale == Vec3(0.04f, 0.2f, 0.12f));

    // The Guide uses the player's model too; its LookAt aims at the head of the mapped Body.
    const Entity guide = f.named("Guide");
    CHECK(world.get<MeshRenderer>(guide).mesh.path() == "assets:/external/heroes/hero.gltf#mesh/0");
    CHECK(world.get<LookAt>(guide).joint == "mixamorig:Head");
    CHECK(world.get<LookAt>(guide).target == body);
    CHECK(world.get<LookAt>(guide).targetJoint == "mixamorig:Head");

    // What the folder lacks keeps its placeholder.
    CHECK(world.get<MeshRenderer>(f.named("Mech")).mesh.path() == "assets:/models/mech.gltf#mesh/0");
    CHECK(world.get<Animator>(f.named("Mech")).skeleton.path() == "assets:/models/mech.gltf#skin/0");
    const Entity soldier = f.named("Soldier");
    CHECK(world.get<MeshRenderer>(soldier).mesh.path() == "assets:/models/soldier.gltf#mesh/0");
    CHECK(world.get<Animator>(soldier).graph.path() == "assets:/animations/soldier.animgraph");
    CHECK(world.get<BoneAttachment>(f.named("Soldier Rifle")).joint == "hand_r");
    u32 walls = 0;
    u32 covers = 0;
    world.query<const MeshRenderer>().each([&](Entity, const MeshRenderer& mesh) {
        walls += mesh.material.path() == "assets:/external/materials/wall.material" ? 1u : 0u;
        covers += mesh.material.path() == "assets:/materials/cover.material" ? 1u : 0u;
        CHECK(mesh.material.path() != "assets:/materials/range_wall.material");
    });
    CHECK(walls == 3);
    CHECK(covers == 4);

    // The Body and the Guide draw the hero's head on their necks; the visor's file is not there.
    for (const auto& [owner, part] :
         {std::pair{body, "Body Part 0"}, std::pair{f.named("Guide"), "Guide Part 0"}})
    {
        const Entity head = f.named(part);
        CHECK(world.get<Hierarchy>(head).parent == owner);
        CHECK(world.get<BoneAttachment>(head).joint == "mixamorig:Neck");
        CHECK(world.get<MeshRenderer>(head).mesh.path() == "assets:/external/heroes/head.gltf#mesh/0");
        CHECK(world.get<MeshRenderer>(head).material.path() == "assets:/external/heroes/head.material");
    }
    CHECK(f.play->game()->scenes().find("Body Part 1").isNull());

    // The range is dressed with its props, which replace the back wall and a crate.
    CHECK_FALSE(world.get<MeshRenderer>(f.named("Back Wall")).visible);
    CHECK_FALSE(world.get<MeshRenderer>(f.named("Cover 3")).visible);
    CHECK(world.get<MeshRenderer>(f.named("Cover 2")).visible);
    const Entity stump = f.named("Stump");
    CHECK(world.get<Hierarchy>(stump).parent == f.named("Mapped Props"));
    CHECK(world.get<MeshRenderer>(stump).mesh.path() == "assets:/external/weapons/rifle.gltf#mesh/0");

    // The mapped player plays its mapped graph on its Mixamo skeleton and aims with it.
    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Right","down":true}]})");
    f.step(30);
    const JsonDocument status = ok(f.editor(), "animation.status", R"({"entity":"/Player/Body"})");
    CHECK(status.root().pointer("/animators/0/graphLoaded").asBool() == true);
    CHECK(status.root().pointer("/animators/0/posed").asBool() == true);
    CHECK(status.root().pointer("/animators/0/layers/1/state").asString() == "raised");
    CHECK(world.get<Aim>(body).weight == doctest::Approx(1.0));
    std::array<Entity, 2> dressed{};
    CHECK(f.play->game()->scenes().findAll("Mapped Props", dressed) == 1);
}

TEST_CASE("without its pack folder, or with a broken mapping.json, the shooter keeps every placeholder")
{
    for (const bool broken : {false, true})
    {
        CAPTURE(broken);
        RangeFixture f({.mapping = broken ? std::string(R"({"format": "shooter.mapping", "version": 7})")
                                          : generatedMapping()});
        World& world = f.world();
        const Entity body = f.named("Body");
        CHECK(world.get<MeshRenderer>(body).mesh.path() == "assets:/models/player.gltf#mesh/0");
        CHECK(world.get<MeshRenderer>(body).material.path() == "assets:/materials/player.material");
        CHECK(world.get<Animator>(body).graph.path() == "assets:/animations/player.animgraph");
        CHECK(world.get<Aim>(body).joint == "hand_r");
        CHECK(world.get<Ragdoll>(body).profile.path() == "assets:/animations/humanoid.ragdoll");
        CHECK(world.get<BoneAttachment>(f.named("rifle")).joint == "hand_r");
        CHECK(world.get<MeshRenderer>(f.named("rifle")).mesh.path() == "builtin:/mesh/cube");
        CHECK(world.get<LookAt>(f.named("Guide")).targetJoint == "head");
        CHECK(f.play->game()->scenes().find("Mapped Props").isNull());
        CHECK(world.get<shooter::AssetMapping>(f.self).models.size() == (broken ? 0u : 2u));
    }
}

TEST_CASE(
    "the facility played on its own maps the player its spawn made, and is not dressed with the range's "
    "props")
{
    RangeFixture f(
        {.scene = std::string(kFacilityScene), .mapping = generatedMapping(), .external = generatedPack()});
    World& world = f.world();
    const Entity body = f.player().model;
    REQUIRE(world.isAlive(body));
    CHECK(world.get<MeshRenderer>(body).mesh.path() == "assets:/external/heroes/hero.gltf#mesh/0");
    CHECK(world.get<BoneAttachment>(current(f, "rifle")).joint == "mixamorig:RightHand");
    CHECK(f.play->game()->scenes().find("Mapped Props").isNull());
    f.step(10);
    CHECK(missionOf(f).checkpointsSaved == 1);
    checkWalking(f);
}

// ---- The UI flow: the main menu, the HUD, the pause menu, the save slots and the mission-complete panel
// -------

namespace
{

constexpr std::string_view kMenuScenePath = shooter::kMenuScene;
constexpr std::string_view kOutpostScenePath = "assets:/scenes/outpost.scene";

// A missions.json whose first mission, the outpost, is done once its three soldiers are dead; it ends the
// game, or leads into the facility with @p next.
std::string clearOutpostMissions(bool next)
{
    std::string text =
        R"({"format":"shooter.missions","version":1,"missions":[{"name":"outpost","scene":"assets:/scenes/outpost.scene",)"
        R"("title":"shooter.mission.outpost","respawnSeconds":3.0,"noticeSeconds":3.0,)";
    if (next)
    {
        text += R"("next":"facility","nextSeconds":5.0,)";
    }
    text +=
        R"("objectives":[{"id":"clear","kind":"clear","text":"shooter.objective.clear","target":"outpost"}]})";
    if (next)
    {
        text +=
            R"(,{"name":"facility","scene":"assets:/scenes/facility.scene","title":"shooter.mission.facility",)"
            R"("respawnSeconds":3.0,"noticeSeconds":3.0,"objectives":[{"id":"entry","kind":"reach",)"
            R"("text":"shooter.objective.entry","target":"Entry Trigger","marker":"Facility Gate"}]})";
    }
    return text + "]}";
}

// The player of the running game (the menu has none), found again after a scene change.
bool adoptPlayer(RangeFixture& f)
{
    f.self = Entity{};
    f.world().query<const shooter::Player>().each(
        [&f](Entity entity, const shooter::Player&) { f.self = entity; });
    return f.world().isAlive(f.self);
}

// Whether the element at @p path is laid out and drawn in the play World.
bool uiShown(RangeFixture& f, std::string_view path)
{
    const JsonDocument layout = ok(f.editor(), "gameui.layout", std::format(R"({{"entity":"{}"}})", path));
    const JsonValue elements = layout.root().find("elements");
    return elements.size() > 0 && elements[0].find("visible").asBool().value_or(false);
}

bool uiInteractable(RangeFixture& f, std::string_view path)
{
    const JsonDocument layout = ok(f.editor(), "gameui.layout", std::format(R"({{"entity":"{}"}})", path));
    return layout.root().pointer("/elements/0/interactable").asBool().value_or(false);
}

// Clicks the element at @p path and gives the module the updates that read the click and show its screen.
void uiClick(RangeFixture& f, std::string_view path)
{
    ok(f.editor(), "gameui.click", std::format(R"({{"entity":"{}"}})", path));
    f.step(2);
}

// Presses and releases the key @p name, then gives the module the updates that read the UI's events.
void pressKey(RangeFixture& f, std::string_view name)
{
    ok(f.editor(), "input.inject", std::format(R"({{"keys":[{{"key":"{}","down":true}}]}})", name));
    f.step();
    ok(f.editor(), "input.inject", std::format(R"({{"keys":[{{"key":"{}","down":false}}]}})", name));
    f.step(2);
}

// Steps until @p done, at most @p limit steps; returns whether it was done.
bool stepUntil(RangeFixture& f, const std::function<bool()>& done, u32 limit = 900)
{
    for (u32 i = 0; i < limit && !done(); ++i)
    {
        f.step();
    }
    return done();
}

const std::string& textKeyOf(RangeFixture& f, std::string_view name)
{
    const UiText* text = f.world().tryGet<UiText>(current(f, name));
    REQUIRE_MESSAGE(text != nullptr, std::string(name));
    return text->key;
}

f64 textArgument(RangeFixture& f, std::string_view element, std::string_view name)
{
    const UiTextArguments* arguments = f.world().tryGet<UiTextArguments>(current(f, element));
    REQUIRE_MESSAGE(arguments != nullptr, std::string(element));
    for (u32 i = 0; i < arguments->count; ++i)
    {
        const UiTextArgumentValue& argument = arguments->arguments.at(i);
        if (std::string_view(argument.name.data(), argument.nameLength) == name)
        {
            return argument.value;
        }
    }
    const std::string message = std::string(element) + " has no argument " + std::string(name);
    FAIL(message);
    return 0.0;
}

SceneService& scenesOf(RangeFixture& f)
{
    return f.play->game()->scenes();
}

bool inScene(RangeFixture& f, std::string_view scene)
{
    return scenesOf(f).currentScene() == scene && scenesOf(f).isReady();
}

// The element's UiElement, for the placement the module writes (fills, crosshair, damage indicator).
const UiElement& placementOf(RangeFixture& f, std::string_view name)
{
    const UiElement* element = f.world().tryGet<UiElement>(current(f, name));
    REQUIRE_MESSAGE(element != nullptr, std::string(name));
    return *element;
}

} // namespace

TEST_CASE("the HUD rules: health fraction, compass points and damage direction")
{
    shooter::Health health{};
    CHECK(shooter::healthFraction(health) == doctest::Approx(1.0));
    health.current = 25.0f;
    CHECK(shooter::healthFraction(health) == doctest::Approx(0.25));
    health.current = -5.0f;
    CHECK(shooter::healthFraction(health) == doctest::Approx(0.0));
    health.max = 0.0f;
    CHECK(shooter::healthFraction(health) == doctest::Approx(0.0));

    // North is -z, east is +x, and the heading grows clockwise.
    CHECK(shooter::compassHeading(Vec3(0.0f, 0.0f, -1.0f)) == doctest::Approx(0.0));
    CHECK(shooter::compassHeading(Vec3(1.0f, 0.0f, 0.0f)) == doctest::Approx(90.0));
    CHECK(shooter::compassHeading(Vec3(0.0f, 0.0f, 1.0f)) == doctest::Approx(180.0));
    CHECK(shooter::compassHeading(Vec3(-1.0f, 0.3f, 0.0f)) == doctest::Approx(270.0));
    CHECK(shooter::compassHeading(Vec3(0.0f, 1.0f, 0.0f)) == doctest::Approx(0.0));
    CHECK(shooter::compassPoint(0.0f) == 0);
    CHECK(shooter::compassPoint(22.0f) == 0);
    CHECK(shooter::compassPoint(23.0f) == 1);
    CHECK(shooter::compassPoint(90.0f) == 2);
    CHECK(shooter::compassPoint(225.0f) == 5);
    CHECK(shooter::compassPoint(359.0f) == 0);

    // A hit from ahead is 0, from the right a quarter turn clockwise, from behind a half turn.
    const Vec3 forward(0.0f, 0.0f, -1.0f);
    const Vec3 at(2.0f, 0.0f, 3.0f);
    CHECK(shooter::damageAngle(forward, at, at + Vec3(0.0f, 0.0f, -5.0f)) == doctest::Approx(0.0));
    CHECK(shooter::damageAngle(forward, at, at + Vec3(5.0f, 1.0f, 0.0f)) ==
          doctest::Approx(std::numbers::pi / 2.0));
    CHECK(shooter::damageAngle(forward, at, at + Vec3(-5.0f, 0.0f, 0.0f)) ==
          doctest::Approx(-std::numbers::pi / 2.0));
    CHECK(std::abs(shooter::damageAngle(forward, at, at + Vec3(0.0f, 0.0f, 5.0f))) ==
          doctest::Approx(std::numbers::pi));
    CHECK(shooter::damageAngle(forward, at, at) == doctest::Approx(0.0));
    CHECK(shooter::damageOpacity(0.0f) == doctest::Approx(1.0));
    CHECK(shooter::damageOpacity(shooter::kDamageFadeSeconds / 2.0f) == doctest::Approx(0.5));
    CHECK(shooter::damageOpacity(shooter::kDamageFadeSeconds) == doctest::Approx(0.0));
    CHECK(shooter::damageOpacity(10.0f) == doctest::Approx(0.0));
}

TEST_CASE("every string of the shooter's UI resolves in English and Turkish with the same arguments")
{
    const JsonDocument english =
        JsonDocument::parse(readText(shooterAssets() / "locales" / "en.json")).value();
    const JsonDocument turkish =
        JsonDocument::parse(readText(shooterAssets() / "locales" / "tr.json")).value();
    const JsonValue englishStrings = english.root().find("strings");
    const JsonValue turkishStrings = turkish.root().find("strings");

    // Both languages hold the same keys.
    CHECK(englishStrings.size() == turkishStrings.size());
    for (const JsonMember member : englishStrings.members())
    {
        CAPTURE(member.key);
        CHECK(turkishStrings.find(member.key).isString());
    }

    // The keys the scenes show and the module sets.
    RangeFixture f(outpost());
    std::vector<std::string> keys;
    f.world().query<const UiText>().each([&keys](Entity, const UiText& text) {
        if (!text.key.empty())
        {
            keys.push_back(text.key);
        }
    });
    CHECK(keys.size() > 70);
    const auto addAll = [&keys](auto&& list) {
        for (const std::string_view key : list)
        {
            keys.emplace_back(key);
        }
    };
    addAll(shooter::kCompassKeys);
    addAll(shooter::kWindowModeKeys);
    addAll(shooter::kQualityKeys);
    addAll(shooter::kUiKeys);
    addAll(shooter::kSlotKeys);
    for (const shooter::ControlRow& row : shooter::kControlRows)
    {
        keys.emplace_back(row.key);
    }
    const shooter::MissionBook missions = shippedMissions();
    for (const shooter::MissionSpec& mission : std::span(missions.missions).first(missions.count))
    {
        keys.emplace_back(mission.titleKey());
    }

    const auto arguments = [](std::string_view message) {
        std::vector<std::string> names;
        for (usize at = message.find('{'); at != std::string_view::npos; at = message.find('{', at + 1))
        {
            const usize end = message.find_first_of(",}", at);
            names.emplace_back(message.substr(at + 1, end - at - 1));
        }
        std::sort(names.begin(), names.end());
        return names;
    };
    for (const std::string& key : keys)
    {
        CAPTURE(key);
        const std::string_view inEnglish = englishStrings.find(key).asString().value_or("");
        const std::string_view inTurkish = turkishStrings.find(key).asString().value_or("");
        CHECK_FALSE(inEnglish.empty());
        CHECK_FALSE(inTurkish.empty());
        CHECK(arguments(inEnglish) == arguments(inTurkish));
    }

    // The game's own string table has all of them, and the screens made no missing key.
    f.step(5);
    for (const std::string& key : keys)
    {
        CAPTURE(key);
        CHECK(f.play->game()->localization().find(key) != nullptr);
    }
    CHECK(f.play->game()->ui().statistics().missingKeys == 0);
}

TEST_CASE("the shooter starts in its main menu and the first mission loads behind a loading screen")
{
    RangeFixture f({.missions = clearOutpostMissions(false), .scene = std::string(kMenuScenePath)});
    f.step(3);
    CHECK_FALSE(adoptPlayer(f));
    CHECK(uiShown(f, "/Main Menu/Panel/Menu Start"));
    CHECK(f.play->gameUi()->modalActive());
    CHECK(f.play->gameUi()->focused() == current(f, "Menu Start"));
    CHECK_FALSE(uiShown(f, "/Shooter HUD/Compass"));
    CHECK_FALSE(uiShown(f, "/Loading/Loading Title"));
    // Nothing to continue or load yet.
    CHECK_FALSE(uiInteractable(f, "/Main Menu/Panel/Menu Continue"));
    CHECK_FALSE(uiInteractable(f, "/Main Menu/Panel/Menu Load"));
    CHECK(uiInteractable(f, "/Main Menu/Panel/Menu Start"));

    // The loading screen shows from the click on, one update at a time.
    ok(f.editor(), "gameui.click", R"({"entity":"/Main Menu/Panel/Menu Start"})");
    bool loadingShown = false;
    REQUIRE(stepUntil(f, [&] {
        loadingShown = loadingShown || uiShown(f, "/Loading/Loading Title");
        return loadingShown || (inScene(f, kOutpostScenePath) && adoptPlayer(f));
    }));
    CHECK_FALSE(uiShown(f, "/Main Menu/Panel/Menu Start"));
    REQUIRE(stepUntil(f, [&] { return inScene(f, kOutpostScenePath) && adoptPlayer(f); }));
    CHECK(loadingShown);
    f.step(3);
    CHECK_FALSE(uiShown(f, "/Loading/Loading Title"));
    CHECK(uiShown(f, "/Shooter HUD/Compass"));
    CHECK_FALSE(f.play->gameUi()->modalActive());
    CHECK(missionOf(f).index == 0);
    CHECK(f.world().isAlive(f.player().body));
}

TEST_CASE("the HUD shows the health, the weapon and ammunition, the crosshair, the damage direction and the "
          "compass "
          "of the game state")
{
    RangeFixture f({.missions = clearOutpostMissions(false), .scene = std::string(kOutpostScenePath)});
    World& world = f.world();
    f.step(5);
    CHECK(uiShown(f, "/Shooter HUD/Compass"));
    CHECK(textKeyOf(f, "Health Text") == "shooter.hud.health");
    CHECK(textArgument(f, "Health Text", "health") == doctest::Approx(100.0));
    CHECK(placementOf(f, "Health Fill").placement.anchorMax.x == doctest::Approx(1.0));
    CHECK(textKeyOf(f, "Weapon Text") == "shooter.weapon.rifle");
    CHECK(textKeyOf(f, "Ammo Text") == "shooter.hud.ammo");
    CHECK(textArgument(f, "Ammo Text", "ammo") == doctest::Approx(30.0));
    CHECK(textArgument(f, "Ammo Text", "reserve") == doctest::Approx(120.0));
    CHECK(placementOf(f, "Damage Indicator").opacity == doctest::Approx(0.0));

    // A hit from the right takes health, turns the indicator to the right and fades it.
    const Vec3 feet = world.get<Transform>(f.player().body).position;
    shooter::Health& health = world.get<shooter::Health>(f.player().body);
    health.current = 40.0f;
    health.hits += 1;
    health.sinceHit = 0.0f;
    health.lastFrom = feet + Vec3(10.0f, 0.0f, 0.0f);
    f.step();
    CHECK(textArgument(f, "Health Text", "health") == doctest::Approx(40.0));
    CHECK(placementOf(f, "Health Fill").placement.anchorMax.x == doctest::Approx(0.4));
    const Vec3 forward = world.get<Transform>(f.player().view).rotation * Vec3(0.0f, 0.0f, -1.0f);
    const UiElement& indicator = placementOf(f, "Damage Indicator");
    CHECK(indicator.opacity > 0.9f);
    CHECK(indicator.rotation ==
          doctest::Approx(shooter::damageAngle(forward, feet, health.lastFrom)).epsilon(0.05));
    f.step(static_cast<u32>(shooter::kDamageFadeSeconds * 60.0f) + 10);
    CHECK(placementOf(f, "Damage Indicator").opacity == doctest::Approx(0.0));

    // The magazine, then a reload.
    shooter::Player& player = world.get<shooter::Player>(f.self);
    player.weapons[0].ammo = 12;
    f.step();
    CHECK(textArgument(f, "Ammo Text", "ammo") == doctest::Approx(12.0));
    player.weapons[0].reloadLeft = 1.0f;
    f.step();
    CHECK(textKeyOf(f, "Ammo Text") == "shooter.hud.reloading");

    // The second weapon, and the crosshair opens with its spread.
    player = world.get<shooter::Player>(f.self);
    player.weapons[0].reloadLeft = 0.0f;
    player.weapons[0].spread = 0.1f;
    f.step();
    CHECK(textKeyOf(f, "Ammo Text") == "shooter.hud.ammo");
    CHECK(placementOf(f, "Crosshair").scale.x > 1.5f);
    world.get<shooter::Player>(f.self).weapons[0].spread = 0.0f;
    f.step();
    CHECK(placementOf(f, "Crosshair").scale.x == doctest::Approx(1.0));

    // The compass follows the view.
    const f32 heading =
        shooter::compassHeading(world.get<Transform>(f.player().view).rotation * Vec3(0.0f, 0.0f, -1.0f));
    CHECK(textKeyOf(f, "Compass") == shooter::kCompassKeys.at(shooter::compassPoint(heading)));
    CHECK(textArgument(f, "Compass", "heading") == doctest::Approx(std::round(heading)).epsilon(0.02));
}

TEST_CASE(
    "the main menu's mission pauses, saves into a slot, loads it back and completes, then leaves for the "
    "main menu and continues")
{
    RangeFixture f({.missions = clearOutpostMissions(false), .scene = std::string(kMenuScenePath)});
    f.step(3);
    // The mouse points at the menus and turns the view in the game (InputService::setCursorCaptured()).
    const CursorCapture& cursor = f.play->game()->cursor();
    CHECK_FALSE(cursor.requested());
    uiClick(f, "/Main Menu/Panel/Menu Start");
    REQUIRE(stepUntil(f, [&] { return inScene(f, kOutpostScenePath) && adoptPlayer(f); }));
    f.step(3);
    CHECK(cursor.requested());
    World& world = f.world();

    // The pause menu stops the game and hides the HUD; Escape closes it again.
    world.get<shooter::Player>(f.self).weapons[0].ammo = 7;
    f.step(2);
    pressKey(f, "Escape");
    CHECK(uiShown(f, "/Pause Menu/Panel/Pause Resume"));
    CHECK(scenesOf(f).isPaused());
    CHECK_FALSE(cursor.requested());
    CHECK(f.play->gameUi()->focused() == current(f, "Pause Resume"));
    CHECK(f.play->gameUi()->modalActive());
    CHECK_FALSE(uiShown(f, "/Shooter HUD/Compass"));
    pressKey(f, "Escape");
    CHECK_FALSE(uiShown(f, "/Pause Menu/Panel"));
    CHECK_FALSE(scenesOf(f).isPaused());
    f.step(2);
    CHECK(uiShown(f, "/Shooter HUD/Compass"));
    CHECK(cursor.requested());

    // Save into the first slot.
    pressKey(f, "Escape");
    uiClick(f, "/Pause Menu/Panel/Pause Save");
    CHECK(uiShown(f, "/Save Slots/Panel/Slot 1 Row/Slot 1 Button"));
    CHECK(textKeyOf(f, "Slots Title") == "shooter.slots.saveTitle");
    CHECK(textKeyOf(f, "Slot 1 Mission") == "shooter.slots.empty");
    uiClick(f, "/Save Slots/Panel/Slot 1 Row/Slot 1 Button");
    REQUIRE(stepUntil(f, [&] { return textKeyOf(f, "Slots Status") == "shooter.slots.saved"; }, 60));
    const std::optional<SaveSlotInfo> slot = f.play->saves()->slot("slot1");
    REQUIRE(slot.has_value());
    CHECK(slot->metadata.custom == "outpost");
    CHECK(textKeyOf(f, "Slot 1 Mission") == "shooter.mission.outpost");
    CHECK(textKeyOf(f, "Slot 1 Time") == "shooter.slots.time");
    CHECK(textKeyOf(f, "Slot 2 Mission") == "shooter.slots.empty");
    uiClick(f, "/Save Slots/Panel/Slots Back");
    CHECK(uiShown(f, "/Pause Menu/Panel/Pause Resume"));
    pressKey(f, "Escape");
    CHECK_FALSE(scenesOf(f).isPaused());

    // The game goes on, then the slot puts it back.
    world.get<shooter::Player>(f.self).weapons[0].ammo = 25;
    f.step(2);
    CHECK(f.player().weapons[0].ammo == 25);
    pressKey(f, "Escape");
    uiClick(f, "/Pause Menu/Panel/Pause Load");
    CHECK(textKeyOf(f, "Slots Title") == "shooter.slots.loadTitle");
    CHECK(uiInteractable(f, "/Save Slots/Panel/Slot 1 Row/Slot 1 Button"));
    CHECK_FALSE(uiInteractable(f, "/Save Slots/Panel/Slot 2 Row/Slot 2 Button"));
    uiClick(f, "/Save Slots/Panel/Slot 1 Row/Slot 1 Button");
    REQUIRE(stepUntil(f, [&] { return f.world().isAlive(f.self) && f.player().weapons[0].ammo == 7; }, 120));
    f.step(3);
    CHECK_FALSE(uiShown(f, "/Save Slots/Panel"));
    CHECK_FALSE(scenesOf(f).isPaused());
    CHECK(uiShown(f, "/Shooter HUD/Compass"));
    CHECK(textArgument(f, "Ammo Text", "ammo") == doctest::Approx(7.0));

    // The soldiers fall: the mission is complete, and the last one waits for the player's choice.
    CHECK_FALSE(uiShown(f, "/Mission Complete/Complete Panel"));
    for (const std::string_view name : kOutpostSoldiers)
    {
        shooter::Health& health = world.get<shooter::Health>(current(f, name));
        health.dead = true;
        health.current = 0.0f;
    }
    REQUIRE(stepUntil(f, [&] { return missionOf(f).completedAt > 0.0f; }, 60));
    f.step(3);
    CHECK(uiShown(f, "/Mission Complete/Complete Panel"));
    CHECK(textKeyOf(f, "Complete Mission") == "shooter.mission.outpost");
    CHECK(textKeyOf(f, "Complete Kills") == "shooter.complete.kills");
    CHECK(textKeyOf(f, "Complete Time") == "shooter.complete.time");
    CHECK(textArgument(f, "Complete Deaths", "deaths") == doctest::Approx(0.0));
    CHECK(uiShown(f, "/Mission Complete/Complete Panel/Complete Buttons/Complete Main Menu"));
    CHECK_FALSE(uiShown(f, "/Mission Complete/Complete Panel/Complete Next"));
    CHECK(world.get<UiCanvas>(current(f, "Mission Complete")).modal);
    CHECK_FALSE(cursor.requested());

    // Back to the main menu: the game is gone and the saved game can be continued.
    uiClick(f, "/Mission Complete/Complete Panel/Complete Buttons/Complete Main Menu");
    REQUIRE(stepUntil(f, [&] { return inScene(f, kMenuScenePath) && !adoptPlayer(f); }));
    f.step(3);
    CHECK(uiShown(f, "/Main Menu/Panel/Menu Start"));
    CHECK_FALSE(uiShown(f, "/Mission Complete/Complete Panel"));
    CHECK_FALSE(uiShown(f, "/Shooter HUD/Compass"));
    CHECK(uiInteractable(f, "/Main Menu/Panel/Menu Continue"));
    CHECK(uiInteractable(f, "/Main Menu/Panel/Menu Load"));
    CHECK_FALSE(cursor.requested());
    uiClick(f, "/Main Menu/Panel/Menu Continue");
    REQUIRE(stepUntil(
        f, [&] { return inScene(f, kOutpostScenePath) && adoptPlayer(f) && missionOf(f).loads == 1; }));
    f.step(3);
    CHECK(f.player().weapons[0].ammo <= 30);
    CHECK(progressOf(f).mission == 0);
    CHECK(uiShown(f, "/Shooter HUD/Compass"));
    CHECK_FALSE(uiShown(f, "/Main Menu/Panel"));
}

TEST_CASE("a mission that leads on shows its summary without a menu and loads the next level")
{
    RangeFixture f({.missions = clearOutpostMissions(true), .scene = std::string(kOutpostScenePath)});
    f.step(5);
    for (const std::string_view name : kOutpostSoldiers)
    {
        shooter::Health& health = f.world().get<shooter::Health>(current(f, name));
        health.dead = true;
        health.current = 0.0f;
    }
    REQUIRE(stepUntil(f, [&] { return missionOf(f).completedAt > 0.0f; }, 60));
    f.step(3);
    CHECK(uiShown(f, "/Mission Complete/Complete Panel"));
    CHECK(uiShown(f, "/Mission Complete/Complete Panel/Complete Next"));
    CHECK_FALSE(uiShown(f, "/Mission Complete/Complete Panel/Complete Buttons/Complete Quit"));
    CHECK_FALSE(f.world().get<UiCanvas>(current(f, "Mission Complete")).modal);
    CHECK_FALSE(f.play->gameUi()->modalActive());
    REQUIRE(stepUntil(f, [&] { return inScene(f, kFacilityScene); }, 1200));
    f.step(5);
    CHECK_FALSE(uiShown(f, "/Mission Complete/Complete Panel"));
    CHECK(uiShown(f, "/Shooter HUD/Compass"));
    CHECK(missionOf(f).index == 1);
}

TEST_CASE("the settings screen changes the game's graphics and audio settings and its language")
{
    RangeFixture f({.scene = std::string(kMenuScenePath)});
    f.step(3);
    SettingsService& settings = f.play->game()->userSettings();
    uiClick(f, "/Main Menu/Panel/Menu Settings");
    CHECK(uiShown(f, "/Settings/Panel/Columns/Graphics Column/Window Mode"));
    CHECK_FALSE(uiShown(f, "/Main Menu/Panel/Menu Start"));

    const std::string graphics = "/Settings/Panel/Columns/Graphics Column/";
    const std::string audio = "/Settings/Panel/Columns/Audio Column/";
    const WindowMode mode = settings.windowMode();
    uiClick(f, graphics + "Window Mode");
    CHECK(settings.windowMode() != mode);
    const bool vsync = settings.vsync();
    uiClick(f, graphics + "Vsync");
    CHECK(settings.vsync() == !vsync);
    const RenderQuality quality = settings.quality();
    uiClick(f, graphics + "Quality");
    CHECK(settings.quality() != quality);
    const bool blur = settings.motionBlur();
    uiClick(f, graphics + "Motion Blur");
    CHECK(settings.motionBlur() == !blur);
    const bool depth = settings.depthOfField();
    uiClick(f, graphics + "Depth Of Field");
    CHECK(settings.depthOfField() == !depth);

    // The sliders: a click at the middle of a track.
    uiClick(f, audio + "Master Volume");
    CHECK(settings.masterVolume() == doctest::Approx(0.5));
    CHECK(textArgument(f, "Master Label", "percent") == doctest::Approx(50.0));
    uiClick(f, audio + "Music Volume");
    CHECK(settings.busVolume(AudioBus::Music) == doctest::Approx(0.5));
    uiClick(f, audio + "Effects Volume");
    CHECK(settings.busVolume(AudioBus::Sfx) == doctest::Approx(0.5));
    uiClick(f, graphics + "Render Scale");
    CHECK(settings.renderScale() == doctest::Approx(1.0));

    CHECK(f.play->game()->localization().locale().tag() == "en");
    uiClick(f, audio + "Language");
    CHECK(f.play->game()->localization().locale().tag() == "tr");
    uiClick(f, audio + "Language");
    CHECK(f.play->game()->localization().locale().tag() == "en");

    // Controls lists the actions with their glyphs; Back leads back through the screens.
    uiClick(f, audio + "Settings Controls");
    CHECK(uiShown(f, "/Controls/Panel/Row Fire"));
    const UiText& fire = f.world().get<UiText>(current(f, "Glyph Fire"));
    CHECK_FALSE(fire.text.empty());
    CHECK(f.world().get<UiGlyph>(current(f, "Glyph Fire")).action == "Fire");
    CHECK(f.world().get<UiGlyph>(current(f, "Glyph Next Weapon")).action == "Next Weapon");
    uiClick(f, "/Controls/Panel/Controls Footer/Controls Back");
    CHECK(uiShown(f, "/Settings/Panel/Settings Back"));
    uiClick(f, "/Settings/Panel/Settings Back");
    CHECK(uiShown(f, "/Main Menu/Panel/Menu Start"));
    CHECK(f.play->game()->ui().statistics().missingKeys == 0);
}

// The first binding of the action @p name in the running game.
InputBinding firstBinding(RangeFixture& f, std::string_view name)
{
    const InputActions& actions = f.play->game()->actions();
    const std::optional<ActionId> action = actions.findAction(name);
    REQUIRE_MESSAGE(action.has_value(), std::string(name));
    const std::span<const InputBinding> bindings = actions.bindings(*action);
    REQUIRE(!bindings.empty());
    return bindings.front();
}

// The string table key of the Label of the button @p button.
std::string labelKeyOf(RangeFixture& f, std::string_view button)
{
    const Entity parent = current(f, button);
    std::string key;
    f.world().query<const UiText>().each([&](Entity entity, const UiText& text) {
        if (parentOf(f.world(), entity) == parent)
        {
            key = text.key;
        }
    });
    return key;
}

// Opens the controls screen from the pause menu.
void openControls(RangeFixture& f)
{
    pressKey(f, "Escape");
    uiClick(f, "/Pause Menu/Panel/Pause Settings");
    uiClick(f, "/Settings/Panel/Columns/Audio Column/Settings Controls");
    REQUIRE(uiShown(f, "/Controls/Panel/Row Reload"));
}

TEST_CASE("a rebinding of the controls screen is applied, saved and read by the next session, and Reset "
          "restores the defaults")
{
    RangeFixture f({.missions = clearOutpostMissions(false), .scene = std::string(kOutpostScenePath)});
    f.step(5);
    CHECK(firstBinding(f, "Reload") == InputBinding::key(Key::R));
    openControls(f);
    CHECK(uiInteractable(f, "/Controls/Panel/Row Reload/Rebind Reload"));
    CHECK(uiInteractable(f, "/Controls/Panel/Controls Footer/Controls Reset"));

    // Escape cancels a capture and keeps the binding.
    uiClick(f, "/Controls/Panel/Row Reload/Rebind Reload");
    CHECK(labelKeyOf(f, "Rebind Reload") == "shooter.controls.listening");
    pressKey(f, "Escape");
    CHECK(firstBinding(f, "Reload") == InputBinding::key(Key::R));
    CHECK(labelKeyOf(f, "Rebind Reload") == "shooter.controls.rebind");
    CHECK(uiShown(f, "/Controls/Panel/Row Reload"));

    // A pressed key becomes the binding while the button shows the prompt.
    uiClick(f, "/Controls/Panel/Row Reload/Rebind Reload");
    CHECK(labelKeyOf(f, "Rebind Reload") == "shooter.controls.listening");
    pressKey(f, "G");
    CHECK(labelKeyOf(f, "Rebind Reload") == "shooter.controls.rebind");
    CHECK(firstBinding(f, "Reload") == InputBinding::key(Key::G));
    CHECK(uiShown(f, "/Controls/Panel/Row Reload"));

    // The next session starts with it.
    ok(f.editor(), "play.stop");
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    f.step(5);
    CHECK(firstBinding(f, "Reload") == InputBinding::key(Key::G));

    // Reset to defaults gives the keys back, also for the session after.
    adoptPlayer(f);
    openControls(f);
    uiClick(f, "/Controls/Panel/Controls Footer/Controls Reset");
    CHECK(firstBinding(f, "Reload") == InputBinding::key(Key::R));
    ok(f.editor(), "play.stop");
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    f.step(5);
    CHECK(firstBinding(f, "Reload") == InputBinding::key(Key::R));
}

TEST_CASE("a saved game shows the image of its slot in the slot list")
{
    RangeFixture f({.missions = clearOutpostMissions(false),
                    .scene = std::string(kOutpostScenePath),
                    .thumbnails = true});
    f.step(5);
    pressKey(f, "Escape");
    uiClick(f, "/Pause Menu/Panel/Pause Save");
    CHECK(f.world().get<UiImage>(current(f, "Slot 1 Image")).image.empty());
    uiClick(f, "/Save Slots/Panel/Slot 1 Row/Slot 1 Button");
    REQUIRE(stepUntil(f, [&] { return textKeyOf(f, "Slots Status") == "shooter.slots.saved"; }, 60));
    const std::optional<SaveSlotInfo> slot = f.play->saves()->slot("slot1");
    REQUIRE(slot.has_value());
    REQUIRE_FALSE(slot->screenshot.empty());
    CHECK(f.world().get<UiImage>(current(f, "Slot 1 Image")).image.path() == slot->screenshot);
    CHECK(f.world().get<UiImage>(current(f, "Slot 2 Image")).image.empty());
}

// ---- Presentation: effects, sounds, music and the levels' atmosphere (SHOOTER-7)
// ---------------------------

namespace
{

u32 soundCount(const shooter::EffectCounts& counts, shooter::Sound sound)
{
    return counts.bySound.at(static_cast<u32>(sound));
}

u32 aliveParticles(RangeFixture& f, std::string_view emitter)
{
    const ParticlePool* pool = f.world().tryGet<ParticlePool>(current(f, emitter));
    return pool != nullptr ? pool->count : 0u;
}

} // namespace

TEST_CASE("the shooter's music section is explore until shots are fired and combat for a while after")
{
    CHECK(shooter::musicSection(1.0e6f) == "explore");
    CHECK(shooter::musicSection(0.0f) == "combat");
    CHECK(shooter::musicSection(shooter::kCombatMusicSeconds - 0.01f) == "combat");
    CHECK(shooter::musicSection(shooter::kCombatMusicSeconds) == "explore");
}

TEST_CASE("the range's shots flash, trace, spark and leave bullet holes on the targets, each with its sound, "
          "and a reload sounds once")
{
    RangeFixture f({.without = enemiesBut("")});
    World& world = f.world();
    // Components move with structural changes: read the counts afresh after every step.
    const auto counts = [&]() -> shooter::EffectCounts {
        return world.get<shooter::Effects>(f.self).counts;
    };
    const shooter::Effects effects = world.get<shooter::Effects>(f.self);
    for (u32 i = 0; i < shooter::kEmitterCount; ++i)
    {
        CAPTURE(shooter::kEmitterNames.at(i));
        CHECK(world.isAlive(effects.emitters.at(i)));
        CHECK(world.has<Persistent>(effects.emitters.at(i)));
    }
    CHECK(world.isAlive(effects.muzzleLight));
    CHECK(world.get<PointLight>(effects.muzzleLight).intensity == 0.0f);
    // The clips load in the background before the first shot.
    f.step(30);
    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Left","down":true}]})");
    f.step(30);
    const u32 shots = f.player().shots;
    REQUIRE(shots >= 3);
    CHECK(counts().shots == shots);
    CHECK(counts().tracers == shots);
    CHECK(soundCount(counts(), shooter::Sound::RifleShot) == shots);
    // The near target is straight ahead: every shot lands on it or the range behind.
    CHECK(counts().impacts == shots);
    CHECK(soundCount(counts(), shooter::Sound::Impact) == shots);
    CHECK(counts().decals == shots);
    CHECK(f.play->game()->decals().aliveCount() == shots);
    CHECK(aliveParticles(f, "Impact Sparks") > 0);
    CHECK(aliveParticles(f, "Impact Dust") > 0);
    CHECK(aliveParticles(f, "Tracer") > 0);
    CHECK(world.get<PointLight>(effects.muzzleLight).intensity > 0.0f);
    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Left","down":false}]})");
    f.step(60);
    // The flashes and sparks are gone and the light is out; the holes stay.
    CHECK(aliveParticles(f, "Muzzle Flash") == 0);
    CHECK(aliveParticles(f, "Impact Sparks") == 0);
    CHECK(world.get<PointLight>(effects.muzzleLight).intensity == 0.0f);
    CHECK(f.play->game()->decals().aliveCount() == shots);

    pressKey(f, "R");
    CHECK(f.player().weapons[0].reloadLeft > 0.0f);
    CHECK(soundCount(counts(), shooter::Sound::Reload) == 1);
    f.step(5);
    CHECK(soundCount(counts(), shooter::Sound::Reload) == 1);
}

TEST_CASE("a shot that hits a character leaves no bullet hole on it")
{
    RangeFixture f;
    World& world = f.world();
    CHECK_FALSE(shooter::marksSurface(world, f.named("Body")));
    CHECK_FALSE(shooter::marksSurface(world, f.named("Soldier")));
    CHECK_FALSE(shooter::marksSurface(world, f.named("Player")));
    CHECK(shooter::marksSurface(world, f.named("Target Near")));
    CHECK(shooter::marksSurface(world, f.named("Floor")));
    CHECK_FALSE(shooter::marksSurface(world, Entity{}));
}

TEST_CASE(
    "the outpost has its haze, wind, ambience and music, which turns to combat while shots are fired and "
    "back to explore after them; the player's steps sound on its ground")
{
    // Without the soldiers, whose shots would keep the music in combat.
    const std::vector<std::string> soldiers(kOutpostSoldiers.begin(), kOutpostSoldiers.end());
    RangeFixture f({.without = soldiers, .scene = std::string(kOutpostScenePath)});
    World& world = f.world();
    AudioWorld& audio = f.play->game()->audio();
    const auto effects = [&]() -> const shooter::Effects& {
        return world.get<shooter::Effects>(f.self);
    };
    CHECK(world.has<VolumetricFog>(f.named("Haze")));
    CHECK(world.has<Wind>(f.named("Wind")));
    const Entity music = f.named("Music");
    CHECK(effects().music == music);
    f.step(30);
    CHECK(audio.isPlaying(f.named("Ambience")));
    CHECK(audio.music().track == music);
    CHECK(audio.music().section == 0u);
    CHECK_FALSE(effects().combatMusic);

    // Walk forward: the steps play the dirt clip of the Footsteps.
    ok(f.editor(), "input.inject", R"({"keys":[{"key":"W","down":true}]})");
    f.step(60);
    ok(f.editor(), "input.inject", R"({"keys":[{"key":"W","down":false}]})");
    const FootstepsState& steps = world.get<FootstepsState>(current(f, "Player"));
    CHECK(steps.steps > 0);
    CHECK(steps.soundCount == 2);

    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Left","down":true}]})");
    f.step(3);
    ok(f.editor(), "input.inject", R"({"mouseButtons":[{"button":"Left","down":false}]})");
    f.step(2);
    CHECK(effects().counts.shots > 0);
    CHECK(effects().combatMusic);
    CHECK(audio.music().section == 1u);
    f.step(static_cast<u32>(shooter::kCombatMusicSeconds * 60.0f) + 10);
    CHECK_FALSE(effects().combatMusic);
    CHECK(audio.music().section == 0u);
}

TEST_CASE("the facility has its night mist, its ambience and music, and its ground is concrete")
{
    RangeFixture f({.scene = std::string(kFacilityScene)});
    World& world = f.world();
    CHECK(world.has<VolumetricFog>(f.named("Night Mist")));
    CHECK(world.get<Collider>(f.named("Ground")).surface == "concrete");
    f.step(30);
    CHECK(f.play->game()->audio().isPlaying(f.named("Ambience")));
    CHECK(f.play->game()->audio().music().track == world.get<shooter::Effects>(f.self).music);
    CHECK(world.get<shooter::Effects>(f.self).music == f.named("Music"));
}

// ---- The owner's packs (git-ignored assets/external; opt-in, runs only where the folder is)
// ------------------

namespace
{

bool hasOwnerPack()
{
    return std::filesystem::is_regular_file(shooterAssets() / "external" / "characters" /
                                            "swat_operator.glb") &&
           std::filesystem::is_regular_file(shooterAssets() / "external" / "mapped" /
                                            "swat_operator.material");
}

// The objective marker's target, null while it is hidden or its target is gone.
Entity markerEntity(RangeFixture& f)
{
    const Entity marker = current(f, "Objective Marker");
    if (!f.world().isAlive(marker) || !isEnabledInHierarchy(f.world(), marker))
    {
        return Entity{};
    }
    const Entity target = f.world().get<UiAnchor>(marker).target;
    return f.world().isAlive(target) ? target : Entity{};
}

// Plays the running mission by aim instead of by a recorded track, so it works whatever the models look like:
// it shoots the nearest living enemy in sight (aiming down the sights at its chest), and otherwise walks to
// the objective marker's target, talking to it with E when it is someone to talk to. Deterministic: it reads
// only the World. Returns the steps it took, at most @p maxSteps, stopping 120 steps after the mission ends.
u32 autopilot(RangeFixture& f, u32 maxSteps)
{
    constexpr f32 kSensitivity = 0.0022f; // radians per mouse unit (settings/input)
    constexpr f32 kAimScale = 0.5f;       // the look slows down while aiming
    const auto yawOf = [](const Vec3& d) {
        return std::atan2(d.x, d.z);
    };
    const auto wrap = [](f32 a) {
        return std::remainder(a, 2.0f * std::numbers::pi_v<f32>);
    };
    Vec2 mouse{0.0f};
    Vec2 residual{0.0f};
    std::map<std::string, bool, std::less<>> held;
    const auto key = [&](std::string_view name, bool down) {
        if (held[std::string(name)] != down)
        {
            held[std::string(name)] = down;
            ok(f.editor(), "input.inject",
               std::format(R"({{"keys":[{{"key":"{}","down":{}}}]}})", name, down ? "true" : "false"));
        }
    };
    const auto button = [&](std::string_view name, bool down) {
        if (held[std::string(name)] != down)
        {
            held[std::string(name)] = down;
            ok(f.editor(), "input.inject",
               std::format(R"({{"mouseButtons":[{{"button":"{}","down":{}}}]}})", name,
                           down ? "true" : "false"));
        }
    };
    i32 lastShot = -100;
    i32 lastTalk = -100;
    i32 completeAt = -1;
    // Where the player stood when the objective began: a place is walked through, away from there, since
    // its trigger may lie past the marker.
    u32 objective = ~0u;
    Vec3 from{0.0f};
    u32 step = 0;
    for (; step < maxSteps; ++step)
    {
        World& world = f.world();
        const shooter::Player& player = f.player();
        const shooter::MissionProgress progress = progressOf(f);
        const shooter::MissionBook& book = world.get<shooter::MissionBook>(f.self);
        if (completeAt < 0 && progress.mission < book.missions.size() &&
            shooter::missionComplete(book.missions[progress.mission], progress))
        {
            completeAt = static_cast<i32>(step);
        }
        if (completeAt >= 0 && static_cast<i32>(step) > completeAt + 120)
        {
            break;
        }
        if (!world.isAlive(player.body) || !world.isAlive(current(f, "Camera")))
        {
            // A checkpoint is loading after a death.
            f.step();
            continue;
        }
        const Transform body = world.get<Transform>(player.body);
        if (progress.objective != objective)
        {
            objective = progress.objective;
            from = body.position;
        }
        const Transform camera = world.get<Transform>(current(f, "Camera"));
        const Vec3 cameraForward = glm::normalize(camera.rotation * Vec3(0.0f, 0.0f, -1.0f));
        const Vec3 bodyForward = glm::normalize(body.rotation * Vec3(0.0f, 0.0f, -1.0f));
        bool walk = false;
        bool aim = false;
        bool fire = false;
        bool talk = false;
        // Out of a mech volley's locked aim point: strafe aside, the side alternating per volley.
        std::string_view dodge;
        world.query<const shooter::Mech>().each([&](Entity, const shooter::Mech& mech) {
            const bool coming = mech.volley.phase == shooter::VolleyPhase::Telegraph ||
                                mech.volley.phase == shooter::VolleyPhase::Firing;
            const Vec2 away(body.position.x - mech.volley.aimPoint.x,
                            body.position.z - mech.volley.aimPoint.z);
            if (!mech.dead && coming && glm::length(away) < 4.0f)
            {
                dodge = mech.telegraphs % 2u == 0u ? "D" : "A";
            }
        });
        Vec2 look{0.0f};
        const auto walkTo = [&](const Vec3& goal, f32 stop) {
            const Vec2 to(goal.x - body.position.x, goal.z - body.position.z);
            if (glm::length(to) < stop)
            {
                return true;
            }
            const f32 error = wrap(std::atan2(to.x, to.y) - yawOf(bodyForward));
            look.x += -error / kSensitivity * 0.5f;
            look.y += -(-0.08f - player.pitch) / kSensitivity * 0.5f;
            walk = std::abs(error) < 0.5f;
            return false;
        };
        // The nearest living enemy in sight within 40 m.
        Entity target{};
        Vec3 aimAt{0.0f};
        f32 nearest = 40.0f;
        world.query<const shooter::Health, const Transform>().each(
            [&](Entity enemy, const shooter::Health& health, const Transform& placed) {
                if (enemy == player.body || health.dead || world.has<Persistent>(enemy))
                {
                    return;
                }
                const Vec3 point = placed.position + Vec3(0.0f, health.max > 300.0f ? 1.8f : 1.25f, 0.0f);
                const Vec3 toward = point - camera.position;
                const f32 distance = glm::length(toward);
                if (distance >= nearest)
                {
                    return;
                }
                const std::optional<RaycastHit> hit =
                    f.play->game()->physics().raycast(camera.position, toward / distance, distance + 1.0f,
                                                      shooter::kPlayerShotMask, player.body);
                Entity owner = hit ? hit->entity : Entity{};
                while (!owner.isNull() && owner != enemy)
                {
                    owner = parentOf(world, owner);
                }
                if (owner == enemy)
                {
                    nearest = distance;
                    target = enemy;
                    aimAt = point;
                }
            });
        if (!target.isNull())
        {
            aim = true;
            const Vec3 d = glm::normalize(aimAt - camera.position);
            const f32 yawError = wrap(yawOf(d) - yawOf(cameraForward));
            const f32 pitchError =
                std::asin(std::clamp(d.y, -1.0f, 1.0f)) - std::asin(std::clamp(cameraForward.y, -1.0f, 1.0f));
            look = Vec2(-yawError, -pitchError) / (kAimScale * kSensitivity) * 0.6f;
            if (player.aiming && std::abs(yawError) < 0.012f && std::abs(pitchError) < 0.012f &&
                static_cast<i32>(step) - lastShot >= 8)
            {
                fire = true;
                lastShot = static_cast<i32>(step);
            }
        }
        else if (const Entity goal = markerEntity(f); completeAt < 0 && world.isAlive(goal))
        {
            const bool enemy = world.has<shooter::Health>(goal);
            const bool person = enemy || world.has<Animator>(goal);
            Vec3 at = world.get<Transform>(goal).position;
            if (!person && glm::length(Vec2(at.x - from.x, at.z - from.z)) > 0.5f)
            {
                at += glm::normalize(Vec3(at.x - from.x, 0.0f, at.z - from.z)) * 4.0f;
            }
            if (walkTo(at, enemy ? 8.0f : (person ? 1.5f : 0.3f)) && person && !enemy &&
                static_cast<i32>(step) - lastTalk > 40)
            {
                talk = true;
                lastTalk = static_cast<i32>(step);
            }
        }
        key("E", talk);
        key("W", walk && !aim && dodge.empty());
        // An empty magazine reloads; with nothing left to load, the other weapon comes out.
        const shooter::WeaponState& weapon = player.weapons.at(player.weapon);
        const bool empty = weapon.ammo == 0 && weapon.reloadLeft <= 0.0f;
        key("R", empty && weapon.reserve > 0 && !held["R"]);
        key(player.weapon == 0 ? "Num2" : "Num1",
            empty && weapon.reserve == 0 && !held["Num1"] && !held["Num2"]);
        key("A", dodge == "A");
        key("D", dodge == "D");
        button("Right", aim);
        button("Left", fire);
        residual += look;
        const Vec2 whole(std::round(residual.x), std::round(residual.y));
        if (whole != Vec2(0.0f))
        {
            residual -= whole;
            mouse += whole;
            ok(f.editor(), "input.inject",
               std::format(R"({{"mousePosition":[{},{}]}})", static_cast<int>(mouse.x),
                           static_cast<int>(mouse.y)));
        }
        f.step();
    }
    return step;
}
} // namespace

TEST_CASE(
    "with the owner's packs the operator wears its brightened material, holds the rifle in front of it, and "
    "an autopilot that aims at live enemies finishes both missions")
{
    if (!hasOwnerPack())
    {
        MESSAGE(
            "no owner's pack in samples/shooter/assets/external (run tools/map_assets.py): nothing to check");
        return;
    }
    RangeFixture f({.scene = "assets:/scenes/outpost.scene",
                    .mapping = readText(shooterAssets() / "mapping.json"),
                    .ownerPack = true});
    World& world = f.world();
    f.step(60);
    const Entity body = current(f, "Body");
    CHECK(world.get<MeshRenderer>(body).mesh.path() ==
          "assets:/external/characters/swat_operator.glb#mesh/0");
    CHECK(world.get<MeshRenderer>(body).material.path() == "assets:/external/mapped/swat_operator.material");
    // The head gear and the eyelashes, separate skinned meshes, follow the neck; the dressing replaces the
    // near pines with the owner's trees.
    const auto partsOf = [&](Entity owner) {
        u32 count = 0;
        world.query<const Hierarchy, const BoneAttachment>().each(
            [&](Entity, const Hierarchy& hierarchy, const BoneAttachment& attachment) {
                count += hierarchy.parent == owner && attachment.joint == "mixamorig:Neck_04" ? 1u : 0u;
            });
        return count;
    };
    CHECK(partsOf(body) == 2);
    CHECK_FALSE(world.get<MeshRenderer>(current(f, "Pine 0")).visible ==
                world.get<MeshRenderer>(current(f, "Pine 1")).visible);
    // The pack's clips hold no weapon: the mapped graph's aim layer puts the hold pose over them, so the
    // barrel (the AK's local y) lies level along the way the player faces instead of hanging down.
    const Entity rifle = current(f, "rifle");
    REQUIRE(world.isAlive(rifle));
    const Transform& player = world.get<Transform>(current(f, "Player"));
    const Transform& held = world.get<Transform>(rifle);
    const Vec3 barrel = glm::normalize(held.rotation * Vec3(0.0f, 1.0f, 0.0f));
    const Vec3 facing = player.rotation * Vec3(0.0f, 0.0f, 1.0f);
    CAPTURE(barrel);
    CHECK(std::abs(barrel.y) < 0.6f);
    CHECK(std::abs(glm::dot(barrel, facing)) > 0.7f);
    CHECK(held.position.y - player.position.y > 0.8f);

    // The recorded tracks aim at the placeholders; the autopilot aims at whatever is there.
    static_cast<void>(autopilot(f, 7000));
    const shooter::MissionProgress outpost = progressOf(f);
    CAPTURE(outpost.objective);
    CAPTURE(missionOf(f).sceneChanges);
    const SceneService& scenes = f.play->game()->scenes();
    for (u32 update = 0; update < 900 && !(scenes.currentScene() == kFacilityScene && scenes.isReady());
         ++update)
    {
        f.step();
    }
    REQUIRE(scenes.currentScene() == kFacilityScene);
    CHECK(partsOf(current(f, "Body")) == 2);
    static_cast<void>(autopilot(f, 9000));
    const shooter::MissionProgress progress = progressOf(f);
    CAPTURE(nameOf(f, markerEntity(f)));
    CAPTURE(world.get<Transform>(f.player().body).position.z);
    CAPTURE(missionOf(f).deaths);
    CAPTURE(missionOf(f).loads);
    CAPTURE(f.player().weapon);
    CAPTURE(f.player().weapons[0].ammo + f.player().weapons[0].reserve);
    CAPTURE(f.player().weapons[1].ammo + f.player().weapons[1].reserve);
    CHECK(progress.mission == 1);
    CHECK(progress.objective == 4);
    CHECK(world.get<shooter::Effects>(f.self).counts.shots > 0);
}
