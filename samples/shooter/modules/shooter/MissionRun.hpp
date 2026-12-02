#pragma once

// The mission of the running scene (missions.json names it by scene): its objectives in order, the marker of
// the active one (the "Objective Marker" on a world-space UiAnchor, held at the screen edge), the sensors the
// player reaches (contact events), checkpoints (the slot "checkpoint" of SaveService, written when the
// mission starts and when a checkpoint objective is done) and the death of the player, after which the
// checkpoint is loaded. A mission that names the next one loads its scene a while after it is complete
// (SceneService::loadScene()); the Persistent player, its cameras and the module's state move into it, and
// shooter.cpp starts the new level when the scene event says it swapped in. The saved entities of a mission
// level are the Player with its children, the enemies (tagged Saved) and the "Mission Progress" Entity that
// this code makes; shooter.cpp finds them again after every load.

#include "Combat.hpp"
#include "Missions.hpp"
#include "Npc.hpp"

#include <string_view>

namespace illusion
{
class ModuleContext;
}

namespace shooter
{

/// The slot of the checkpoint.
inline constexpr std::string_view kCheckpointSlot = "checkpoint";
/// SaveMetadata::gameVersion of the shooter's saved games.
inline constexpr illusion::u32 kSaveVersion = 1;
/// No mission in the scene.
inline constexpr u32 kNoMission = kMaxMissions;

/// The mission running in the level (runtime, "shooter.Mission").
struct Mission
{
    u32 index = kNoMission;  ///< Into the MissionBook.
    Entity progress{};       ///< "Mission Progress": the saved MissionProgress.
    Entity objectiveText{};  ///< "Objective Text".
    Entity marker{};         ///< "Objective Marker", on a UiAnchor.
    Entity markerDistance{}; ///< "Marker Distance".
    Entity notice{};         ///< "Mission Notice".
    std::array<Entity, kMaxObjectives>
        targets{}; ///< The NPC of each Talk objective, the sensor of each Reach.
    std::array<Entity, kMaxObjectives> markers{}; ///< What each objective's marker points at.
    u32 inside = 0;                               ///< Bit i: the player is inside the sensor of objective i.
    bool started = false;                         ///< The first checkpoint was asked for.
    bool restoring = false;                       ///< The checkpoint is being loaded.
    f32 respawnLeft = 0.0f; ///< Seconds until the checkpoint is loaded after a death; 0 otherwise.
    f32 noticeLeft = 0.0f;  ///< Seconds the notice still shows.
    f32 nextLeft = 0.0f;    ///< Seconds until the scene of the next mission loads; 0 otherwise.
    bool changing = false;  ///< The scene of the next mission was asked for and has not swapped in yet.
    u32 shownObjective = kMaxObjectives + 1; ///< What the HUD shows, to set texts only when they change.
    u32 shownRemaining = 0xFFFFFFFFu;
    illusion::i32 shownDistance = -1;
    // What happened, for the HUD and the tests.
    u32 checkpointsSaved = 0; ///< Saved events of the checkpoint slot.
    u32 loads = 0;            ///< Saved games applied (checkpoints and others).
    u32 deaths = 0;
    u32 failures = 0;       ///< Requests that failed.
    u32 sceneChanges = 0;   ///< Missions that led into the next one's scene before this one.
    f32 completedAt = 0.0f; ///< Mission seconds when it was completed.
};

/// The mission of the running scene, its "Mission Progress" Entity (made here unless the scene has one) and
/// the HUD elements; no mission when @p book has none for the scene. Hides the notice.
[[nodiscard]] Mission startMission(illusion::ModuleContext& context, const MissionBook& book);

/// The saved-game events of the last update: counts them, shows the checkpoint notice, and returns true when
/// a saved game was applied (the saved entities are new: the caller finds them again, then calls
/// restoreMission()).
[[nodiscard]] bool pollMissionSaves(illusion::ModuleContext& context, const MissionBook& book,
                                    Mission& mission);

/// The scene events of the last update: returns true when a new scene swapped in (the Persistent player
/// came along; the caller starts the new level); a scene that failed to load is logged and counted.
[[nodiscard]] bool pollSceneChanges(illusion::ModuleContext& context, Mission& mission);

/// After a load: finds the new "Mission Progress", hides what the dead player saw and lets the enemies that
/// fell before the save (tagged Fallen) stay dead.
void restoreMission(illusion::ModuleContext& context, const MissionBook& book, Mission& mission);

/// The MissionProgress of @p mission, or null without a mission.
[[nodiscard]] MissionProgress* missionProgress(illusion::ModuleContext& context, const Mission& mission);

/// One update by @p seconds of game time: the active objective (the conversations of @p talk, the sensors,
/// the enemies), checkpoints with the weapons of @p player, the player's death and the checkpoint's load,
/// enemies tagged Fallen as they die, the HUD, and the scene of the next mission once this one is complete.
void updateMission(illusion::ModuleContext& context, const MissionBook& book, Mission& mission,
                   const Talk& talk, const Player& player, f32 seconds);

} // namespace shooter
