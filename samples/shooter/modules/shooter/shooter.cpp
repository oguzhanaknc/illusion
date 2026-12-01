// The game module of the shooter (ADR 0069): a third-person shooter built from engine features and this code.
//
// - The player (Player.cpp): WASD (or the left stick) walks, Shift (or the left stick's button) sprints, C
// (or
//   East) crouches, Space (or South) rolls, the mouse (or the right stick) turns and tilts the view. The
//   Player's CharacterMovement walks its CharacterController with the input the module writes; the Shoulder
//   Camera's spring arm follows it over the right shoulder, Q (or the right stick's button) swaps the
//   shoulder, and the right mouse button (or the left trigger) raises the Aim Camera and aims the Body's arms
//   at what the crosshair covers (its Aim layer).
// - Weapons (Weapons.cpp): the left mouse button (or the right trigger) fires the weapon in hand along the
// view
//   with its spread and recoil, R (or West) reloads, 1 and 2 (or North) switch. Their tuning is
//   assets:/data/weapons.json, read into the shooter.Arsenal Component.
// - The range: every Entity tagged "target" counts the hits it takes (shooter.Target).
// Hot reload keeps the state in the shooter.Player, shooter.Arsenal and shooter.Target Components.

#include "Shooter.hpp"

#include "Player.hpp"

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
using shooter::Player;
using shooter::Target;

constexpr u32 kMaxTargets = 64;
constexpr std::string_view kWeaponsFile = "assets:/data/weapons.json";
constexpr u64 kMaxDataBytes = 1u << 20;

// The weapons of assets:/data/weapons.json; a file that is missing or fails parseWeapons() is logged and
// leaves the player unarmed.
std::optional<Arsenal> readArsenal(const SceneService& scenes)
{
    const std::optional<u64> size = scenes.fileSize(kWeaponsFile);
    if (!size || *size == 0 || *size > kMaxDataBytes)
    {
        ILL_LOG_ERROR("Shooter", "{}: not a data file of 1 to {} bytes ({})", kWeaponsFile, kMaxDataBytes,
                      scenes.lastError());
        return std::nullopt;
    }
    std::string text(static_cast<usize>(*size), '\0');
    const std::optional<u64> read = scenes.readFile(kWeaponsFile, std::as_writable_bytes(std::span(text)));
    if (read != size)
    {
        ILL_LOG_ERROR("Shooter", "{}: could not be read: {}", kWeaponsFile, scenes.lastError());
        return std::nullopt;
    }
    Expected<Arsenal, std::string> arsenal = shooter::parseWeapons(text);
    if (!arsenal)
    {
        ILL_LOG_ERROR("Shooter", "{}: {}", kWeaponsFile, arsenal.error());
        return std::nullopt;
    }
    return *arsenal;
}

bool loadModule(ModuleContext& context)
{
    reflectRuntime<Player>("shooter.Player", {.displayName = "Shooter player"});
    reflectRuntime<Arsenal>("shooter.Arsenal", {.displayName = "Shooter arsenal"});
    reflectRuntime<Target>("shooter.Target", {.displayName = "Shooter target"});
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
    if (const SceneService* scenes = context.service<SceneService>())
    {
        arsenal = readArsenal(*scenes).value_or(Arsenal{});
        std::array<Entity, kMaxTargets> targets{};
        const u32 count = std::min(scenes->findTagged("target", targets), kMaxTargets);
        for (const Entity target : std::span(targets).first(count))
        {
            world.emplace<Target>(target);
        }
    }
    world.create(Name{"Shooter"}, shooter::startPlayer(context), arsenal);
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
    if (seconds > 0.0f)
    {
        shooter::updatePlayer(context, player, &arsenal, seconds);
    }
    world.get<Player>(self) = player;
}

constexpr ModuleApi kShooter =
    makeModuleApi("shooter", "0.1.0", {.load = &loadModule, .start = &startModule, .update = &updateModule});

} // namespace

ILL_MODULE(shooter, kShooter)
