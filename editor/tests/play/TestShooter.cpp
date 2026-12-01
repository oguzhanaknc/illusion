// The shooter demo (samples/shooter, ADR 0069): the weapon rules of its module, and the module itself on the
// test range in fixed-step Play mode, driven by the scripted input track assets/data/autoplay/range.json. The
// project holds only the generated placeholder assets; the module reads its weapons from
// assets:/data/weapons.json.

#include "core/EditorCoreTestSupport.hpp"
#include "shooter/Shooter.hpp"

#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/camera/CameraComponents.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/editor/play/PlaySession.hpp>
#include <illusion/input/InputActions.hpp>
#include <illusion/physics/CharacterMovement.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/runtime/GameSession.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>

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

// The range scene with the shooter module in fixed-step Play mode, in a project with every committed asset of
// the shooter; @p weapons replaces weapons.json when it is not empty.
struct RangeFixture
{
    explicit RangeFixture(std::string_view weapons = {})
    {
        reflectRenderComponents();
        reflectAudioComponents();
        registerAnimationComponents(ComponentRegistry::instance());
        const std::filesystem::path assets = base.directory.path / "project" / "assets";
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(shooterAssets()))
        {
            if (entry.is_directory() && entry.path().filename() != "external")
            {
                std::filesystem::copy(entry.path(), assets / entry.path().filename(),
                                      std::filesystem::copy_options::recursive |
                                          std::filesystem::copy_options::overwrite_existing);
            }
        }
        if (!weapons.empty())
        {
            std::ofstream(assets / "data" / "weapons.json", std::ios::binary | std::ios::trunc) << weapons;
        }
        ok(editor(), "scene.open", R"({"path":"assets:/scenes/range.scene"})");
        streamer =
            std::make_unique<AssetStreamer>(editor().files(), jobs, AssetStreamerDesc{.cacheMount = ""});
        play = std::make_unique<PlaySession>(
            *base.editor,
            PlaySessionDesc{.jobs = &jobs, .streamer = streamer.get(), .audioOutput = AudioOutput::Offline});
        const Expected<std::string, CommandError> loaded = play->loadModule(SHOOTER_MODULE);
        REQUIRE_MESSAGE(loaded.hasValue(), (loaded ? std::string() : loaded.error().message));
        ok(editor(), "play.start", R"({"fixedStep":true})");
        world().query<const shooter::Player>().each(
            [this](Entity entity, const shooter::Player&) { self = entity; });
        REQUIRE(world().isAlive(self));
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
    RangeFixture f;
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

TEST_CASE(
    "the shooter's module reads its weapons from weapons.json and starts unarmed when the file is broken")
{
    {
        RangeFixture f;
        const shooter::Arsenal& arsenal = f.world().get<shooter::Arsenal>(f.self);
        REQUIRE(arsenal.count == 2);
        CHECK(arsenal.weapons[0].label() == "rifle");
        CHECK(arsenal.weapons[1].magazine == 12);
        f.step();
        CHECK(f.player().weaponsReady == 2);
        CHECK(f.player().weapons[0].ammo == 30);
    }
    RangeFixture broken(weaponsWith(R"("magazine": 30)", R"("magazine": 0)"));
    CHECK(broken.world().get<shooter::Arsenal>(broken.self).count == 0);
    broken.step(10);
    CHECK(broken.player().weaponsReady == 0);
    CHECK(broken.player().shots == 0);
}

TEST_CASE("the shooter's player plays the mannequin's clips retargeted and its graph through both layers")
{
    RangeFixture f;
    const JsonDocument validated =
        ok(f.editor(), "animation.validate", R"({"path":"assets:/animations/player.animgraph"})");
    CHECK(validated.root().find("valid").asBool() == true);
    CHECK(validated.root().find("layers").asU64() == 2);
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
    CHECK(f.world().get<Aim>(f.named("Body")).weight == doctest::Approx(1.0));
}

TEST_CASE(
    "every action of the shooter's player is bound on the keyboard or mouse and on a gamepad, with glyphs")
{
    RangeFixture f;
    const InputActions& actions = f.play->game()->actions();
    for (const std::string_view name :
         {"Move", "Sprint", "Crouch", "Roll", "Aim", "Fire", "Reload", "Swap Shoulder"})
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
