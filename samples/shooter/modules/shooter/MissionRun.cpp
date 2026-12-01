#include "MissionRun.hpp"

#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/physics/PhysicsService.hpp>
#include <illusion/runtime/SceneService.hpp>
#include <illusion/save/SaveComponents.hpp>
#include <illusion/save/SaveService.hpp>
#include <illusion/ui/UiComponents.hpp>
#include <illusion/ui/UiService.hpp>

#include <algorithm>
#include <cmath>
#include <span>

namespace shooter
{

using namespace illusion;

namespace
{

constexpr std::string_view kProgressName = "Mission Progress";
constexpr u32 kMaxTagged = 64;  // enemies one Clear objective counts
constexpr u32 kSaveVersion = 1; // SaveMetadata::gameVersion of the shooter's saved games

constexpr std::string_view kCheckpointNotice = "shooter.mission.checkpoint";
constexpr std::string_view kCompleteNotice = "shooter.mission.complete";
constexpr std::string_view kDownNotice = "shooter.mission.down";
constexpr std::string_view kCompleteObjective = "shooter.objective.done";
constexpr std::string_view kDistanceText = "shooter.marker.distance";

void showNotice(UiService* ui, Mission& mission, std::string_view key, f32 seconds)
{
    mission.noticeLeft = seconds;
    if (ui != nullptr)
    {
        static_cast<void>(ui->setTextKey(mission.notice, key));
        static_cast<void>(ui->setVisible(mission.notice, true));
    }
}

void findElements(const SceneService& scenes, const MissionSpec& spec, Mission& mission)
{
    mission.objectiveText = scenes.find("Objective Text");
    mission.marker = scenes.find("Objective Marker");
    mission.markerDistance = scenes.find("Marker Distance");
    mission.notice = scenes.find("Mission Notice");
    for (u32 i = 0; i < spec.count; ++i)
    {
        const ObjectiveSpec& objective = spec.objectives.at(i);
        mission.targets.at(i) =
            objective.kind == ObjectiveKind::Clear ? Entity{} : scenes.find(objective.targetName());
        mission.markers.at(i) =
            objective.markerName().empty() ? Entity{} : scenes.find(objective.markerName());
        if (objective.kind != ObjectiveKind::Clear && mission.targets.at(i).isNull())
        {
            ILL_LOG_WARN("Shooter", "mission '{}': objective '{}' names '{}', which the scene does not have",
                         spec.label(), objective.idName(), objective.targetName());
        }
    }
}

// The living enemies tagged @p tag, and the one nearest to @p from.
struct Remaining
{
    u32 count = 0;
    Entity nearest{};
};

Remaining remainingEnemies(const World& world, const SceneService& scenes, std::string_view tag,
                           const Vec3& from)
{
    std::array<Entity, kMaxTagged> found{};
    const u32 count = std::min(scenes.findTagged(tag, found), kMaxTagged);
    Remaining remaining;
    f32 best = 0.0f;
    for (const Entity entity : std::span(found).first(count))
    {
        const Health* health = world.tryGet<Health>(entity);
        const Transform* transform = world.tryGet<Transform>(entity);
        if (health == nullptr || health->dead || transform == nullptr)
        {
            continue;
        }
        const f32 distance = glm::length(transform->position - from);
        if (remaining.count == 0 || distance < best)
        {
            best = distance;
            remaining.nearest = entity;
        }
        ++remaining.count;
    }
    return remaining;
}

// Whether the active objective is done.
bool objectiveDone(const World& world, const SceneService& scenes, const Mission& mission,
                   const ObjectiveSpec& objective, u32 index, const Talk& talk, const Vec3& feet)
{
    switch (objective.kind)
    {
    case ObjectiveKind::Talk:
        for (u32 i = 0; i < kMaxConversations; ++i)
        {
            if (talk.npcs.at(i) == mission.targets.at(index) && !talk.npcs.at(i).isNull())
            {
                return (talk.heard >> i & 1u) != 0;
            }
        }
        return false;
    case ObjectiveKind::Reach:
        return (mission.inside >> index & 1u) != 0;
    case ObjectiveKind::Clear:
        return remainingEnemies(world, scenes, objective.targetName(), feet).count == 0;
    }
    return false;
}

// The weapons of @p player, which every saved game holds.
void keepWeapons(MissionProgress& progress, const Player& player)
{
    if (player.weaponsReady == 0)
    {
        return;
    }
    progress.weapon = player.weapon;
    for (u32 i = 0; i < kMaxWeapons; ++i)
    {
        progress.ammo.at(i) = player.weapons.at(i).ammo;
        progress.reserve.at(i) = player.weapons.at(i).reserve;
    }
}

// Saves the checkpoint, which counts itself.
void saveCheckpoint(ModuleContext& context, const MissionSpec& spec, Mission& mission,
                    MissionProgress& progress)
{
    SaveService* saves = context.service<SaveService>();
    if (saves == nullptr || !saves->available())
    {
        return;
    }
    ++progress.checkpoints;
    const SaveMetadata metadata{.title = {},
                                .playSeconds = static_cast<f64>(progress.seconds),
                                .gameVersion = kSaveVersion,
                                .custom = spec.label()};
    if (!saves->save(kCheckpointSlot, metadata))
    {
        --progress.checkpoints;
        ++mission.failures;
        ILL_LOG_ERROR("Shooter", "mission '{}': the checkpoint could not be saved", spec.label());
    }
}

// The sensors the player entered or left in the last physics update.
void trackSensors(const PhysicsService& physics, const MissionSpec& spec, Mission& mission, Entity body)
{
    for (const ContactEvent& contact : physics.contactEvents())
    {
        if (!contact.sensor || (contact.a != body && contact.b != body))
        {
            continue;
        }
        const Entity other = contact.a == body ? contact.b : contact.a;
        for (u32 i = 0; i < spec.count; ++i)
        {
            if (!other.isNull() && mission.targets.at(i) == other)
            {
                const u32 bit = 1u << i;
                mission.inside =
                    contact.type == ContactEventType::Begin ? mission.inside | bit : mission.inside & ~bit;
            }
        }
    }
}

// Tags the enemies that died since the last update, so that a saved game keeps them dead.
void tagFallen(World& world, Entity body)
{
    std::array<Entity, kMaxTagged> fallen{};
    u32 count = 0;
    world.query<const Health>().each([&](Entity entity, const Health& health) {
        if (health.dead && entity != body && count < kMaxTagged && !world.has<Fallen>(entity))
        {
            fallen.at(count++) = entity;
        }
    });
    for (const Entity entity : std::span(fallen).first(count))
    {
        world.emplace<Fallen>(entity);
    }
}

// The objective text, the marker and its distance; texts change only when what they show does.
void updateHud(ModuleContext& context, const SceneService& scenes, const MissionSpec& spec, Mission& mission,
               const MissionProgress& progress, const Vec3& feet)
{
    UiService* ui = context.service<UiService>();
    World& world = context.world();
    if (ui == nullptr)
    {
        return;
    }
    const bool complete = missionComplete(spec, progress);
    Entity target{};
    u32 remaining = 0;
    if (!complete)
    {
        const ObjectiveSpec& objective = spec.objectives.at(progress.objective);
        target = mission.markers.at(progress.objective);
        if (objective.kind == ObjectiveKind::Clear)
        {
            const Remaining enemies = remainingEnemies(world, scenes, objective.targetName(), feet);
            remaining = enemies.count;
            target = target.isNull() ? enemies.nearest : target;
        }
    }
    if (progress.objective != mission.shownObjective || remaining != mission.shownRemaining)
    {
        mission.shownObjective = progress.objective;
        mission.shownRemaining = remaining;
        const std::array arguments{UiTextArgument::number("remaining", static_cast<f64>(remaining))};
        static_cast<void>(complete
                              ? ui->setTextKey(mission.objectiveText, kCompleteObjective)
                              : ui->setTextKey(mission.objectiveText,
                                               spec.objectives.at(progress.objective).textKey(), arguments));
    }
    const Transform* goal = world.isAlive(target) ? world.tryGet<Transform>(target) : nullptr;
    UiAnchor* anchor = world.isAlive(mission.marker) ? world.tryGet<UiAnchor>(mission.marker) : nullptr;
    if (anchor != nullptr && anchor->target != (goal != nullptr ? target : Entity{}))
    {
        anchor->target = goal != nullptr ? target : Entity{};
        world.markChanged<UiAnchor>();
        static_cast<void>(ui->setVisible(mission.marker, goal != nullptr));
    }
    const i32 distance =
        goal != nullptr ? static_cast<i32>(std::lround(glm::length(goal->position - feet))) : -1;
    if (goal != nullptr && distance != mission.shownDistance)
    {
        const std::array arguments{UiTextArgument::number("distance", static_cast<f64>(distance))};
        static_cast<void>(ui->setTextKey(mission.markerDistance, kDistanceText, arguments));
    }
    mission.shownDistance = distance;
}

// Asks for the scene of the mission after @p spec; the Persistent player and the module's state come along.
void loadNextMission(ModuleContext& context, const MissionBook& book, const MissionSpec& spec,
                     Mission& mission)
{
    SceneService* scenes = context.service<SceneService>();
    const u32 next = findMissionNamed(book, spec.nextName());
    if (scenes == nullptr || next == kNoMission)
    {
        return;
    }
    const std::string_view scene = book.missions.at(next).scenePath();
    mission.changing =
        scenes->loadScene(scene, LoadSceneOptions{.keepPersistent = true, .holdCurrent = true});
    if (!mission.changing)
    {
        ++mission.failures;
        ILL_LOG_ERROR("Shooter", "mission '{}': the scene {} of the next mission cannot be loaded: {}",
                      spec.label(), scene, scenes->lastError());
        return;
    }
    ILL_LOG_INFO("Shooter", "mission '{}' leads into '{}' ({})", spec.label(), book.missions.at(next).label(),
                 scene);
}

} // namespace

Mission startMission(ModuleContext& context, const MissionBook& book)
{
    Mission mission;
    const SceneService* scenes = context.service<SceneService>();
    const u32 index = scenes != nullptr ? findMission(book, scenes->currentScene()) : kNoMission;
    if (index == kNoMission)
    {
        return mission;
    }
    const MissionSpec& spec = book.missions.at(index);
    mission.index = index;
    World& world = context.world();
    // A saved game of this scene applied in the update it swapped in brought its own.
    const Entity saved = scenes->find(kProgressName);
    const MissionProgress* restored = world.isAlive(saved) ? world.tryGet<MissionProgress>(saved) : nullptr;
    if (restored != nullptr && restored->mission == index)
    {
        mission.progress = saved;
    }
    else
    {
        MissionProgress progress;
        progress.mission = index;
        mission.progress = world.create(Name{std::string(kProgressName)}, Saved{}, progress);
    }
    findElements(*scenes, spec, mission);
    if (UiService* ui = context.service<UiService>())
    {
        static_cast<void>(ui->setVisible(mission.notice, false));
        static_cast<void>(ui->setVisible(mission.marker, false));
        static_cast<void>(ui->setTextKey(scenes->find("Mission Title"), spec.titleKey()));
    }
    ILL_LOG_INFO("Shooter", "mission '{}' with {} objectives", spec.label(), spec.count);
    return mission;
}

bool pollMissionSaves(ModuleContext& context, const MissionBook& book, Mission& mission)
{
    SaveService* saves = context.service<SaveService>();
    if (saves == nullptr || mission.index == kNoMission)
    {
        return false;
    }
    const MissionSpec& spec = book.missions.at(mission.index);
    std::array<SaveEvent, 8> events{};
    const u32 count = std::min<u32>(saves->pollEvents(events), static_cast<u32>(events.size()));
    bool loaded = false;
    for (const SaveEvent& event : std::span(events).first(count))
    {
        switch (event.type)
        {
        case SaveEventType::Saved:
            if (event.slot == kCheckpointSlot)
            {
                ++mission.checkpointsSaved;
                if (mission.checkpointsSaved > 1)
                {
                    showNotice(context.service<UiService>(), mission, kCheckpointNotice, spec.noticeSeconds);
                }
            }
            break;
        case SaveEventType::Loaded:
        case SaveEventType::LoadedBackup:
            loaded = true;
            ++mission.loads;
            break;
        case SaveEventType::Failed:
            ++mission.failures;
            mission.restoring = false;
            ILL_LOG_ERROR("Shooter", "mission '{}': saved game '{}' failed: {}", spec.label(), event.slot,
                          saveErrorName(event.error));
            break;
        case SaveEventType::Removed:
            break;
        }
    }
    return loaded;
}

bool pollSceneChanges(ModuleContext& context, Mission& mission)
{
    SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr)
    {
        return false;
    }
    std::array<SceneEvent, 8> events{};
    const u32 count = std::min<u32>(scenes->pollEvents(events), static_cast<u32>(events.size()));
    bool swapped = false;
    for (const SceneEvent& event : std::span(events).first(count))
    {
        if (event.type == SceneEventType::Swapped)
        {
            swapped = true;
        }
        else if (event.type == SceneEventType::Failed)
        {
            mission.changing = false;
            ++mission.failures;
            ILL_LOG_ERROR("Shooter", "the scene {} could not be loaded: {}", event.scene, event.error);
        }
    }
    return swapped;
}

void restoreMission(ModuleContext& context, const MissionBook& book, Mission& mission)
{
    const SceneService* scenes = context.service<SceneService>();
    if (scenes == nullptr || mission.index == kNoMission)
    {
        return;
    }
    World& world = context.world();
    mission.progress = scenes->find(kProgressName);
    findElements(*scenes, book.missions.at(mission.index), mission);
    mission.inside = 0;
    mission.started = true;
    mission.restoring = false;
    mission.respawnLeft = 0.0f;
    mission.noticeLeft = 0.0f;
    mission.nextLeft = 0.0f;
    mission.changing = false;
    mission.shownObjective = kMaxObjectives + 1;
    mission.shownDistance = -1;
    if (UiService* ui = context.service<UiService>())
    {
        static_cast<void>(ui->setVisible(mission.notice, false));
    }
    std::array<Entity, kMaxTagged> fallen{};
    u32 count = 0;
    world.query<Health>().each([&](Entity entity, Health& health) {
        if (world.has<Fallen>(entity) && count < kMaxTagged)
        {
            health.current = 0.0f;
            health.dead = true;
            fallen.at(count++) = entity;
        }
    });
    for (const Entity entity : std::span(fallen).first(count))
    {
        setEnabled(world, entity, false);
    }
    if (const MissionProgress* progress = missionProgress(context, mission))
    {
        const MissionSpec& spec = book.missions.at(mission.index);
        if (missionComplete(spec, *progress) && !spec.nextName().empty())
        {
            mission.nextLeft = spec.nextSeconds;
        }
        ILL_LOG_INFO("Shooter", "mission '{}' restored at objective {} with {} fallen", spec.label(),
                     progress->objective, count);
    }
}

MissionProgress* missionProgress(ModuleContext& context, const Mission& mission)
{
    World& world = context.world();
    return mission.index != kNoMission && world.isAlive(mission.progress)
               ? world.tryGet<MissionProgress>(mission.progress)
               : nullptr;
}

void updateMission(ModuleContext& context, const MissionBook& book, Mission& mission, const Talk& talk,
                   const Player& player, f32 seconds)
{
    MissionProgress* stored = missionProgress(context, mission);
    const SceneService* scenes = context.service<SceneService>();
    World& world = context.world();
    const Transform* body = world.isAlive(player.body) ? world.tryGet<Transform>(player.body) : nullptr;
    if (stored == nullptr || scenes == nullptr || body == nullptr)
    {
        return;
    }
    const MissionSpec& spec = book.missions.at(mission.index);
    UiService* ui = context.service<UiService>();
    const Health* health = world.tryGet<Health>(player.body);
    const bool alive = health == nullptr || !health->dead;
    const Vec3 feet = body->position;
    if (const PhysicsService* physics = context.service<PhysicsService>())
    {
        trackSensors(*physics, spec, mission, player.body);
    }
    // A copy: saving and tagging change the structure of the World.
    MissionProgress progress = *stored;
    tagFallen(world, player.body);
    if (!missionComplete(spec, progress))
    {
        progress.seconds += seconds;
    }

    bool checkpoint = false;
    if (!mission.started && alive && scenes->isReady())
    {
        mission.started = true;
        checkpoint = true;
    }
    while (alive && !mission.restoring && !missionComplete(spec, progress) &&
           objectiveDone(world, *scenes, mission, spec.objectives.at(progress.objective), progress.objective,
                         talk, feet))
    {
        const ObjectiveSpec* done = completeObjective(spec, progress);
        ILL_LOG_INFO("Shooter", "mission '{}': objective '{}' done after {:.1f} s", spec.label(),
                     done->idName(), progress.seconds);
        checkpoint = checkpoint || done->checkpoint;
        if (missionComplete(spec, progress))
        {
            mission.completedAt = progress.seconds;
            mission.nextLeft = spec.nextName().empty() ? 0.0f : spec.nextSeconds;
            showNotice(ui, mission, kCompleteNotice, spec.noticeSeconds);
        }
    }
    keepWeapons(progress, player);
    if (checkpoint)
    {
        saveCheckpoint(context, spec, mission, progress);
    }

    // A death loads the checkpoint after a while.
    if (!alive && !mission.restoring && mission.respawnLeft <= 0.0f && !missionComplete(spec, progress))
    {
        mission.respawnLeft = spec.respawnSeconds;
        ++mission.deaths;
        showNotice(ui, mission, kDownNotice, spec.respawnSeconds);
    }
    if (mission.respawnLeft > 0.0f)
    {
        mission.respawnLeft -= seconds;
        if (mission.respawnLeft <= 0.0f)
        {
            mission.respawnLeft = 0.0f;
            SaveService* saves = context.service<SaveService>();
            mission.restoring = saves != nullptr && saves->load(kCheckpointSlot).hasValue();
            if (!mission.restoring)
            {
                ++mission.failures;
                ILL_LOG_ERROR("Shooter", "mission '{}': the checkpoint cannot be loaded", spec.label());
            }
        }
    }

    if (mission.nextLeft > 0.0f && !mission.changing)
    {
        mission.nextLeft -= seconds;
        if (mission.nextLeft <= 0.0f)
        {
            mission.nextLeft = 0.0f;
            loadNextMission(context, book, spec, mission);
        }
    }

    if (mission.noticeLeft > 0.0f)
    {
        mission.noticeLeft -= seconds;
        if (mission.noticeLeft <= 0.0f && ui != nullptr)
        {
            static_cast<void>(ui->setVisible(mission.notice, false));
        }
    }
    updateHud(context, *scenes, spec, mission, progress, feet);
    if (MissionProgress* after = missionProgress(context, mission))
    {
        *after = progress;
    }
}

} // namespace shooter
