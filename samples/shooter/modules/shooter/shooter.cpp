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
//   hears shots and footsteps and runs to them, and once it sees the player takes cover at a cover point (the
//   Entities tagged "cover") and shoots bursts from there. shooter.Combat holds the cover points and the
//   outcome: won when every enemy is dead, lost when the player is.
// - Mechs (Mechs.cpp): every Entity tagged "mech" runs assets:/ai/mech.behavior: armoured but for its sensor
//   head and its back, it advances until in range and fires telegraphed volleys at where the player stood,
//   staggers once it took enough damage, and dies in a sequence: it collapses, then it is a wreck.
// - Creatures (Creatures.cpp): every Entity tagged "creature" runs assets:/ai/creature.behavior: fast, it
//   circles to the player's flank, closes in and lunges with a bite, and dies into its ragdoll.
// - Friendly NPCs (Npc.cpp): E (or D-pad up) near the NPC that assets:/data/dialogue.json names starts its
//   conversation, subtitled from the string tables (assets/locales); E skips a line.
// - Missions (MissionRun.cpp): the mission that assets:/data/missions.json names for the running scene: its
//   objectives in order (talk to an NPC, reach a sensor, clear the enemies with a tag), the marker of the
//   active one, checkpoints saved through SaveService and loaded after the player's death. Every load makes
//   the saved entities anew: this file finds the player, its health, the enemies and the NPCs' look again.
//   Each level makes the player and its cameras (assets:/prefabs/player.scene) at its "Player Start", a
//   PlayerSpawn. A complete mission that names the next one loads its scene (SceneService::loadScene()): the
//   Player and its cameras are Persistent, and so is the "Shooter" Entity of this module, so the player comes
//   along with its weapons, ammunition and health and the new level's spawn stands it at its start; this file
//   then starts the new level's enemies, NPCs and mission.
// - Real assets (Mapping.cpp): assets:/mapping.json names the files of the pack folder assets/external that
//   replace placeholders (models, materials, graphs, sockets, hit-volume profiles, props); after every start,
//   scene change and load, the mapped assets that are there take the place of theirs.
// - The UI flow (Ui.cpp): the main menu (assets:/scenes/menu.scene has no player and no mission; New game and
//   Continue load a level, which starts here when it swaps in), the HUD, the pause menu (Escape), the
//   settings, the controls screen, three save slots, the loading screen and the mission-complete panel, the
//   canvases of assets:/scenes/ui.scene, which are Persistent. Leaving for the menu removes the Persistent
//   game.
// - Effects (Effects.cpp): muzzle flashes, tracers, sparks, dust and bullet holes where shots land, the
// mech's
//   wreck explodes; shots, reloads, impacts, the mech's charge and the creature's bite sound, and the level's
//   music turns to its combat section while shots are fired. The emitters are assets:/prefabs/effects.scene.
// Hot reload keeps the state in the shooter.Player, shooter.Arsenal, shooter.Target, shooter.Health,
// shooter.Soldier, shooter.Mech, shooter.Creature, shooter.Roster, shooter.Combat, shooter.DialogueBook,
// shooter.Ui, shooter.Effects, shooter.Talk, shooter.MissionBook, shooter.Mission and shooter.AssetMapping
// Components; shooter.MissionProgress and shooter.Fallen are saved with the game.

#include "Shooter.hpp"

#include "Creatures.hpp"
#include "Effects.hpp"
#include "Mapping.hpp"
#include "Mechs.hpp"
#include "MissionRun.hpp"
#include "Npc.hpp"
#include "Player.hpp"
#include "Soldiers.hpp"
#include "Ui.hpp"

#include <illusion/ai/AiService.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Persistent.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/runtime/SceneService.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace
{

using namespace illusion;
using shooter::Arsenal;
using shooter::AssetMapping;
using shooter::Combat;
using shooter::Creature;
using shooter::DialogueBook;
using shooter::Effects;
using shooter::Health;
using shooter::Mech;
using shooter::Mission;
using shooter::MissionBook;
using shooter::MissionProgress;
using shooter::Player;
using shooter::Roster;
using shooter::Soldier;
using shooter::Talk;
using shooter::Target;
using shooter::Ui;

constexpr u32 kMaxTargets = 64;
constexpr std::string_view kWeaponsFile = "assets:/data/weapons.json";
constexpr std::string_view kEnemiesFile = "assets:/data/enemies.json";
constexpr std::string_view kDialogueFile = "assets:/data/dialogue.json";
constexpr std::string_view kMissionsFile = "assets:/data/missions.json";
constexpr std::string_view kMappingFile = "assets:/mapping.json";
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

// The asset mapping, empty without its file.
AssetMapping readMapping(const SceneService& scenes)
{
    if (!scenes.exists(kMappingFile))
    {
        return AssetMapping{};
    }
    return readData<AssetMapping>(scenes, kMappingFile, &shooter::parseMapping).value_or(AssetMapping{});
}

// The mapped assets that are there in place of their placeholders.
void mapAssets(ModuleContext& context, const AssetMapping& mapping)
{
    const shooter::MappingCounts counts = shooter::applyMapping(context, mapping);
    if (counts.models + counts.materials + counts.graphs + counts.sockets + counts.props + counts.parts > 0)
    {
        ILL_LOG_INFO(
            "Shooter", "mapped {} models, {} parts, {} materials, {} graphs, {} sockets and {} props",
            counts.models, counts.parts, counts.materials, counts.graphs, counts.sockets, counts.props);
    }
}

// Every Entity tagged "target" counts its hits.
void startTargets(ModuleContext& context, const SceneService& scenes)
{
    World& world = context.world();
    std::array<Entity, kMaxTargets> targets{};
    const u32 count = std::min(scenes.findTagged("target", targets), kMaxTargets);
    for (const Entity target : std::span(targets).first(count))
    {
        if (!world.has<Target>(target))
        {
            world.emplace<Target>(target);
        }
    }
}

// The enemies of the level, their cover points and the fight; enemies that already have a Health keep it.
Combat startEnemies(ModuleContext& context, const Roster& roster)
{
    Combat combat{};
    shooter::findCoverPoints(context, combat);
    shooter::startSoldiers(context, roster, combat);
    shooter::startMechs(context, roster, combat);
    shooter::startCreatures(context, roster, combat);
    return combat;
}

// The player's Health, full, on its body.
void healPlayer(World& world, const Roster& roster, const Player& player)
{
    if (!world.isAlive(player.body))
    {
        return;
    }
    Health health = shooter::makeHealth(roster.player.health, roster.player.regenDelay,
                                        roster.player.regenPerSecond, roster.player.zones);
    health.model = player.model;
    world.set(player.body, health);
}

// The data of the level that a load does not touch.
struct Level
{
    const Arsenal& arsenal;
    const Roster& roster;
    const DialogueBook& book;
    const MissionBook& missions;
    const AssetMapping& mapping;
};

// After a load made the saved entities anew: the player with the weapons of the saved MissionProgress and
// full health, the fight with the new enemies (the fallen stay dead), the NPCs' look and the mission.
void restoreSaved(ModuleContext& context, const Level& level, const Talk& talk, Player& player,
                  Combat& combat, Mission& mission)
{
    World& world = context.world();
    const SceneService* scenes = context.service<SceneService>();
    const Entity saved = scenes != nullptr ? scenes->find("Mission Progress") : Entity{};
    const MissionProgress* progress = world.isAlive(saved) ? world.tryGet<MissionProgress>(saved) : nullptr;
    const MissionProgress weapons = progress != nullptr ? *progress : MissionProgress{};
    const usize kept = progress != nullptr ? weapons.ammo.size() : 0;
    shooter::restorePlayer(context, player, level.arsenal, weapons.weapon,
                           std::span(weapons.ammo).first(kept), std::span(weapons.reserve).first(kept));
    healPlayer(world, level.roster, player);
    const f32 seconds = combat.seconds;
    combat = startEnemies(context, level.roster);
    combat.seconds = seconds;
    shooter::lookAtPlayer(context, level.book, talk, player.model);
    mapAssets(context, level.mapping);
    shooter::restoreMission(context, level.missions, mission);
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
    reflectRuntime<Mech>("shooter.Mech", {.displayName = "Shooter mech"});
    reflectRuntime<Creature>("shooter.Creature", {.displayName = "Shooter creature"});
    reflectRuntime<DialogueBook>("shooter.DialogueBook", {.displayName = "Shooter dialogue"});
    reflectRuntime<Talk>("shooter.Talk", {.displayName = "Shooter talk"});
    reflectRuntime<MissionBook>("shooter.MissionBook", {.displayName = "Shooter missions"});
    reflectRuntime<Mission>("shooter.Mission", {.displayName = "Shooter mission"});
    reflectRuntime<AssetMapping>("shooter.AssetMapping", {.displayName = "Shooter asset mapping"});
    reflectRuntime<Ui>("shooter.Ui", {.displayName = "Shooter UI"});
    reflectRuntime<Effects>("shooter.Effects", {.displayName = "Shooter effects"});
    reflect<MissionProgress>("shooter.MissionProgress")
        .meta({.displayName = "Shooter mission progress",
               .icon = "flag",
               .description = "How far the player is in the mission: what a saved game restores."})
        .field("mission", &MissionProgress::mission)
        .field("objective", &MissionProgress::objective)
        .field("checkpoints", &MissionProgress::checkpoints)
        .field("seconds", &MissionProgress::seconds, {.unit = Unit::Seconds})
        .field("weapon", &MissionProgress::weapon)
        .field("ammo", &MissionProgress::ammo)
        .field("reserve", &MissionProgress::reserve);
    reflect<shooter::Fallen>("shooter.Fallen")
        .meta({.displayName = "Shooter fallen", .icon = "skull", .description = "An enemy that died."});
    ILL_LOG_INFO("Shooter", "module '{}' {}", context.moduleName(),
                 context.isReloading() ? "reloaded" : "loaded");
    return true;
}

// The data and the entities of a level that has a player: the "Shooter" Entity holds the state of the game.
void startLevel(ModuleContext& context)
{
    World& world = context.world();
    Arsenal arsenal{};
    Roster roster{};
    DialogueBook book{};
    MissionBook missions{};
    AssetMapping mapping{};
    if (const SceneService* scenes = context.service<SceneService>())
    {
        mapping = readMapping(*scenes);
        missions =
            readData<MissionBook>(*scenes, kMissionsFile, &shooter::parseMissions).value_or(MissionBook{});
        arsenal = readData<Arsenal>(*scenes, kWeaponsFile, &shooter::parseWeapons).value_or(Arsenal{});
        roster = readData<Roster>(*scenes, kEnemiesFile, &shooter::parseEnemies).value_or(Roster{});
        book =
            readData<DialogueBook>(*scenes, kDialogueFile, &shooter::parseDialogue).value_or(DialogueBook{});
        startTargets(context, *scenes);
    }
    const Player player = shooter::startPlayer(context);
    healPlayer(world, roster, player);
    const Combat combat = startEnemies(context, roster);
    const Talk talk = shooter::startDialogue(context, book);
    // The NPCs look at the player that the scene's PlayerSpawn made.
    shooter::lookAtPlayer(context, book, talk, player.model);
    mapAssets(context, mapping);
    const Mission mission = shooter::startMission(context, missions);
    const Effects effects = shooter::startEffects(context);
    world.create(Name{"Shooter"}, Persistent{}, player, arsenal, roster, combat, book, talk, missions,
                 mission, std::move(mapping), effects);
}

void startModule(ModuleContext& context)
{
    if (!context.hasWorld() || context.worldRole() != WorldRole::Simulation)
    {
        return;
    }
    World& world = context.world();
    const SceneService* scenes = context.service<SceneService>();
    MissionBook missions{};
    if (scenes != nullptr)
    {
        missions =
            readData<MissionBook>(*scenes, kMissionsFile, &shooter::parseMissions).value_or(MissionBook{});
    }
    world.create(Name{"Shooter UI"}, Persistent{}, shooter::startUi(context, missions));
    // The main menu has no level: the first mission's scene starts one.
    if (scenes == nullptr || scenes->currentScene() != shooter::kMenuScene)
    {
        startLevel(context);
    }
}

// A new scene swapped in with the Persistent player, which its PlayerSpawn stood at the "Player Start": the
// targets, enemies, NPCs and mission are those of the new level.
void enterScene(ModuleContext& context, Entity self)
{
    World& world = context.world();
    const SceneService* scenes = context.service<SceneService>();
    const Roster* roster = world.tryGet<Roster>(self);
    const DialogueBook* book = world.tryGet<DialogueBook>(self);
    const MissionBook* missions = world.tryGet<MissionBook>(self);
    if (scenes == nullptr || roster == nullptr || book == nullptr || missions == nullptr ||
        !world.has<Combat>(self) || !world.has<Mission>(self))
    {
        return;
    }
    // Copies: starting the level changes the structure of the World.
    const Roster tuning = *roster;
    const DialogueBook lines = *book;
    const MissionBook plan = *missions;
    const AssetMapping* stored = world.tryGet<AssetMapping>(self);
    const AssetMapping mapping = stored != nullptr ? *stored : AssetMapping{};
    const f32 fought = world.get<Combat>(self).seconds;
    const u32 changes = world.get<Mission>(self).sceneChanges + 1;
    Player player = world.get<Player>(self);
    shooter::settlePlayer(context, player);
    startTargets(context, *scenes);
    Combat combat = startEnemies(context, tuning);
    combat.seconds = fought;
    const Talk talk = shooter::startDialogue(context, lines);
    shooter::lookAtPlayer(context, lines, talk, player.model);
    mapAssets(context, mapping);
    Mission mission = shooter::startMission(context, plan);
    mission.sceneChanges = changes;
    world.get<Player>(self) = player;
    world.get<Combat>(self) = combat;
    world.get<Talk>(self) = talk;
    world.get<Mission>(self) = mission;
    if (Effects* effects = world.tryGet<Effects>(self))
    {
        shooter::enterEffects(context, *effects);
    }
    ILL_LOG_INFO("Shooter", "entered {} with {} enemies", scenes->currentScene(), combat.enemies);
}

// One update of the level around the player @p self; @p entered is true when the level started in this
// update, so its scene change was handled.
void updateGame(ModuleContext& context, Entity self, bool entered)
{
    World& world = context.world();
    // Scene events come every update, also while the game clock stands still.
    if (Mission* changing = world.tryGet<Mission>(self);
        !entered && changing != nullptr && shooter::pollSceneChanges(context, *changing))
    {
        enterScene(context, self);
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
    const Roster* savedRoster = world.tryGet<Roster>(self);
    const DialogueBook* savedBook = world.tryGet<DialogueBook>(self);
    const MissionBook* savedMissions = world.tryGet<MissionBook>(self);
    if (savedRoster != nullptr && savedBook != nullptr && savedMissions != nullptr &&
        world.has<Mission>(self) && world.has<Combat>(self) && world.has<Talk>(self))
    {
        // Copies: a restore changes the structure of the World.
        const Roster roster = *savedRoster;
        const DialogueBook book = *savedBook;
        const MissionBook missions = *savedMissions;
        Mission mission = world.get<Mission>(self);
        if (shooter::pollMissionSaves(context, missions, mission))
        {
            Combat combat = world.get<Combat>(self);
            const Talk talk = world.get<Talk>(self);
            const AssetMapping* storedMapping = world.tryGet<AssetMapping>(self);
            const AssetMapping mapping = storedMapping != nullptr ? *storedMapping : AssetMapping{};
            restoreSaved(context, Level{arsenal, roster, book, missions, mapping}, talk, player, combat,
                         mission);
            world.get<Combat>(self) = combat;
        }
        world.get<Mission>(self) = mission;
    }
    shooter::updatePlayer(context, player, &arsenal, seconds);
    world.get<Player>(self) = player;
    const Roster* roster = world.tryGet<Roster>(self);
    const Combat* fight = world.tryGet<Combat>(self);
    if (roster != nullptr && fight != nullptr)
    {
        // The actions of every enemy's tree, polled once for all of them.
        std::array<AiActionRequest, shooter::kMaxEnemyActions> requests{};
        AiService* ai = context.service<AiService>();
        const u32 count = ai != nullptr ? std::min(ai->pollActions(requests), shooter::kMaxEnemyActions) : 0;
        const std::span<const AiActionRequest> actions = std::span(requests).first(count);
        // Copies: hits change the structure of the World (ragdolls turned on).
        const Roster tuning = *roster;
        Combat combat = *fight;
        shooter::updateSoldiers(context, tuning, combat, actions, player.body, seconds);
        shooter::updateMechs(context, tuning, combat, actions, player.body, seconds);
        shooter::updateCreatures(context, tuning, combat, actions, player.body, seconds);
        shooter::updateCombat(context, combat, player.body, seconds);
        world.get<Combat>(self) = combat;
    }
    const DialogueBook* book = world.tryGet<DialogueBook>(self);
    const Talk* talking = world.tryGet<Talk>(self);
    if (book != nullptr && talking != nullptr)
    {
        // Copies: showing and hiding the subtitles changes the structure of the World.
        const DialogueBook lines = *book;
        Talk talk = *talking;
        shooter::updateDialogue(context, lines, talk, player, seconds);
        world.get<Talk>(self) = talk;
    }
    const MissionBook* missions = world.tryGet<MissionBook>(self);
    const Talk* heard = world.tryGet<Talk>(self);
    if (missions != nullptr && heard != nullptr && world.has<Mission>(self))
    {
        // Copies: checkpoints and fallen enemies change the structure of the World.
        const MissionBook plan = *missions;
        const Talk talk = *heard;
        Mission mission = world.get<Mission>(self);
        shooter::updateMission(context, plan, mission, talk, player, seconds);
        world.get<Mission>(self) = mission;
    }
    if (Effects* effects = world.tryGet<Effects>(self))
    {
        shooter::updateEffects(context, *effects, seconds);
    }
}

Entity findPlayer(World& world)
{
    Entity self{};
    world.query<const Player>().each([&self](Entity entity, const Player&) { self = entity; });
    return self;
}

void updateModule(ModuleContext& context, f64)
{
    World& world = context.world();
    Entity uiEntity{};
    world.query<const Ui>().each([&uiEntity](Entity entity, const Ui&) { uiEntity = entity; });
    Entity self = findPlayer(world);
    bool entered = false;
    // A copy: the UI changes the structure of the World (levels start, the game leaves, texts get arguments).
    Ui ui{};
    const bool hasUi = world.isAlive(uiEntity);
    if (hasUi)
    {
        ui = world.get<Ui>(uiEntity);
        shooter::pollUiScenes(context, ui);
        const SceneService* scenes = context.service<SceneService>();
        if (ui.swapped && scenes != nullptr)
        {
            if (scenes->currentScene() == shooter::kMenuScene)
            {
                shooter::leaveGame(context, ui);
                self = Entity{};
            }
            else if (!world.isAlive(self))
            {
                startLevel(context);
                self = findPlayer(world);
                entered = true;
            }
        }
        Player player{};
        Arsenal arsenal{};
        Combat combat{};
        Mission mission{};
        shooter::GameView game{};
        if (world.isAlive(self))
        {
            player = world.get<Player>(self);
            game.player = &player;
            if (const Arsenal* stored = world.tryGet<Arsenal>(self))
            {
                arsenal = *stored;
                game.arsenal = &arsenal;
            }
            if (const Combat* stored = world.tryGet<Combat>(self))
            {
                combat = *stored;
                game.combat = &combat;
            }
            if (const Mission* stored = world.tryGet<Mission>(self))
            {
                mission = *stored;
                game.mission = &mission;
            }
        }
        shooter::updateUi(context, ui, game);
        if (world.isAlive(self) && game.mission != nullptr)
        {
            world.get<Mission>(self).started = mission.started;
        }
        world.get<Ui>(uiEntity) = ui;
    }
    if (world.isAlive(self))
    {
        updateGame(context, self, entered);
    }
}

constexpr ModuleApi kShooter =
    makeModuleApi("shooter", "0.1.0", {.load = &loadModule, .start = &startModule, .update = &updateModule});

} // namespace

ILL_MODULE(shooter, kShooter)
