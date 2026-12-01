// The game module of the shooter (ADR 0069): a third-person shooter built from engine features and this code.
//
// - The player (Player.cpp): WASD (or the left stick) walks, Shift (or the left stick's button) sprints,
//   C (or East) crouches, Space (or South) rolls, the mouse (or the right stick) turns and tilts the view.
//   The Player's CharacterMovement walks its CharacterController with the input the module writes; the
//   Shoulder Camera's spring arm follows it over the right shoulder, Q (or the right stick's button) swaps
//   the shoulder, and the right mouse button (or the left trigger) raises the Aim Camera and aims the Body's
//   arms at what the crosshair covers (its Aim layer).
// - Weapons (Weapons.cpp): the left mouse button (or the right trigger) fires the weapon in hand along the
//   view with its spread and recoil, R (or West) reloads, 1 and 2 (or North) switch. Their tuning is
//   assets:/data/weapons.json, read into the shooter.Arsenal Component. Every shot is a noise AI hears.
// - The range: every Entity tagged "target" counts the hits it takes (shooter.Target).
// - Damage (Combat.cpp): the player and the enemies have a shooter.Health; hits play the "hit" reaction of
//   their graph, head shots count more, and death turns their Ragdoll on. The tuning is
//   assets:/data/enemies.json, read into the shooter.Roster Component.
// - Soldiers (Soldiers.cpp): every Entity tagged "soldier" runs assets:/ai/soldier.behavior: it patrols,
// hears
//   shots and footsteps and runs to them, and once it sees the player takes cover at a cover point (the
//   Entities tagged "cover") and shoots bursts from there. shooter.Combat holds the cover points and the
//   outcome: won when every enemy is dead, lost when the player is.
// Hot reload keeps the state in the shooter.Player, shooter.Arsenal, shooter.Target, shooter.Health,
// shooter.Soldier, shooter.Roster and shooter.Combat Components.

#include "Shooter.hpp"

#include "Player.hpp"
#include "Soldiers.hpp"

#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace
{

using namespace illusion;
using shooter::Arsenal;
using shooter::Combat;
using shooter::Health;
using shooter::Player;
using shooter::Roster;
using shooter::Soldier;
using shooter::Target;

constexpr u32 kMaxTargets = 64;
constexpr std::string_view kWeaponsFile = "assets:/data/weapons.json";
constexpr std::string_view kEnemiesFile = "assets:/data/enemies.json";
constexpr u64 kMaxDataBytes = 1u << 20;

// The data file @p path read by @p parse; a file that is missing or that @p parse refuses is logged.
template <typename T>
std::optional<T> readData(const SceneService& scenes, std::string_view path,
                          Expected<T, std::string> (*parse)(std::string_view))
{
    const std::optional<u64> size = scenes.fileSize(path);
    if (!size || *size == 0 || *size > kMaxDataBytes)
    {
        ILL_LOG_ERROR("Shooter", "{}: not a data file of 1 to {} bytes ({})", path, kMaxDataBytes,
                      scenes.lastError());
        return std::nullopt;
    }
    std::string text(static_cast<usize>(*size), '\0');
    const std::optional<u64> read = scenes.readFile(path, std::as_writable_bytes(std::span(text)));
    if (read != size)
    {
        ILL_LOG_ERROR("Shooter", "{}: could not be read: {}", path, scenes.lastError());
        return std::nullopt;
    }
    Expected<T, std::string> value = parse(text);
    if (!value)
    {
        ILL_LOG_ERROR("Shooter", "{}: {}", path, value.error());
        return std::nullopt;
    }
    return *value;
}

bool loadModule(ModuleContext& context)
{
    reflectRuntime<Player>("shooter.Player", {.displayName = "Shooter player"});
    reflectRuntime<Arsenal>("shooter.Arsenal", {.displayName = "Shooter arsenal"});
    reflectRuntime<Target>("shooter.Target", {.displayName = "Shooter target"});
    reflectRuntime<Health>("shooter.Health", {.displayName = "Shooter health"});
    reflectRuntime<Soldier>("shooter.Soldier", {.displayName = "Shooter soldier"});
    reflectRuntime<Roster>("shooter.Roster", {.displayName = "Shooter roster"});
    reflectRuntime<Combat>("shooter.Combat", {.displayName = "Shooter combat"});
    ILL_LOG_INFO("Shooter", "module '{}' {}", context.moduleName(),
                 context.isReloading() ? "reloaded" : "loaded");
    return true;
}

void startModule(ModuleContext& context)
{
    if (!context.hasWorld() || context.worldRole() != WorldRole::Simulation)
    {
        return;
    }
    World& world = context.world();
    Arsenal arsenal{};
    Roster roster{};
    if (const SceneService* scenes = context.service<SceneService>())
    {
        arsenal = readData<Arsenal>(*scenes, kWeaponsFile, &shooter::parseWeapons).value_or(Arsenal{});
        roster = readData<Roster>(*scenes, kEnemiesFile, &shooter::parseEnemies).value_or(Roster{});
        std::array<Entity, kMaxTargets> targets{};
        const u32 count = std::min(scenes->findTagged("target", targets), kMaxTargets);
        for (const Entity target : std::span(targets).first(count))
        {
            world.emplace<Target>(target);
        }
    }
    const Player player = shooter::startPlayer(context);
    if (world.isAlive(player.body))
    {
        Health health = shooter::makeHealth(roster.player.health, roster.player.regenDelay,
                                            roster.player.regenPerSecond, roster.player.zones);
        health.model = player.model;
        world.emplace<Health>(player.body, health);
    }
    Combat combat{};
    shooter::findCoverPoints(context, combat);
    shooter::startSoldiers(context, roster, combat);
    world.create(Name{"Shooter"}, player, arsenal, roster, combat);
}

void updateModule(ModuleContext& context, f64)
{
    World& world = context.world();
    Entity self{};
    world.query<const Player>().each([&self](Entity entity, const Player&) { self = entity; });
    if (!world.isAlive(self))
    {
        return;
    }
    // Copies: the player's update changes the structure of the World (weapon models shown and hidden).
    Player player = world.get<Player>(self);
    const Arsenal* stored = world.tryGet<Arsenal>(self);
    const Arsenal arsenal = stored != nullptr ? *stored : Arsenal{};
    const f32 seconds = static_cast<f32>(std::min(context.gameDeltaSeconds(), 0.1));
    if (!(seconds > 0.0f))
    {
        return;
    }
    shooter::updatePlayer(context, player, &arsenal, seconds);
    world.get<Player>(self) = player;
    const Roster* roster = world.tryGet<Roster>(self);
    const Combat* fight = world.tryGet<Combat>(self);
    if (roster == nullptr || fight == nullptr)
    {
        return;
    }
    const Roster tuning = *roster;
    Combat combat = *fight;
    shooter::updateSoldiers(context, tuning, combat, player.body, seconds);
    shooter::updateCombat(context, combat, player.body, seconds);
    world.get<Combat>(self) = combat;
}

constexpr ModuleApi kShooter =
    makeModuleApi("shooter", "0.1.0", {.load = &loadModule, .start = &startModule, .update = &updateModule});

} // namespace

ILL_MODULE(shooter, kShooter)
