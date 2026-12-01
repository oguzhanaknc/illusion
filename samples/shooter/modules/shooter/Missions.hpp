#pragma once

// Missions from assets:/data/missions.json: plain data and pure rules. A mission belongs to one scene and is
// a list of objectives done in order: talk to an NPC, reach a trigger, clear the enemies with a tag. An
// objective may name an Entity its marker points at, and may be a checkpoint, saved when it is done. A
// mission may name the mission that follows it, whose scene loads a while after it is complete. Texts are
// string table keys (assets/locales/*.json). MissionRun.cpp applies them to the World.

#include "Weapons.hpp"

#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>

#include <array>
#include <string>
#include <string_view>

namespace shooter
{

/// Most missions missions.json holds.
inline constexpr u32 kMaxMissions = 4;
/// Most objectives of one mission.
inline constexpr u32 kMaxObjectives = 8;
/// A string table key, an Entity name or a tag, zero-terminated.
using MissionName = std::array<char, 48>;
/// A scene path, zero-terminated.
using ScenePath = std::array<char, 96>;

/// What an objective asks for.
enum class ObjectiveKind : illusion::u8
{
    Talk,  ///< Hear the conversation of the NPC named by ObjectiveSpec::target to its end.
    Reach, ///< Enter the sensor named by ObjectiveSpec::target.
    Clear, ///< Kill every enemy tagged ObjectiveSpec::target.
};

/// One objective of a mission.
struct ObjectiveSpec
{
    MissionName id{}; ///< Unique within its mission.
    ObjectiveKind kind = ObjectiveKind::Reach;
    MissionName text{};      ///< String table key of what the HUD shows; Clear passes {remaining}.
    MissionName target{};    ///< The NPC, the sensor or the enemy tag.
    MissionName marker{};    ///< The Entity the marker points at; empty for none.
    bool checkpoint = false; ///< Saved as the checkpoint when done.

    [[nodiscard]] std::string_view idName() const noexcept { return id.data(); }
    [[nodiscard]] std::string_view textKey() const noexcept { return text.data(); }
    [[nodiscard]] std::string_view targetName() const noexcept { return target.data(); }
    [[nodiscard]] std::string_view markerName() const noexcept { return marker.data(); }
};

/// One mission: its scene and its objectives in order.
struct MissionSpec
{
    MissionName name{};        ///< Unique.
    ScenePath scene{};         ///< The scene it is played in.
    MissionName title{};       ///< String table key of its title.
    f32 respawnSeconds = 3.0f; ///< From the player's death to the checkpoint's load.
    f32 noticeSeconds = 3.0f;  ///< How long a notice ("checkpoint", "mission complete") shows.
    MissionName next{};        ///< The mission whose scene follows this one; empty for the last.
    f32 nextSeconds = 4.0f;    ///< From the mission's end to loading the scene of the next.
    u32 count = 0;             ///< Objectives.
    std::array<ObjectiveSpec, kMaxObjectives> objectives{};

    [[nodiscard]] std::string_view label() const noexcept { return name.data(); }
    [[nodiscard]] std::string_view scenePath() const noexcept { return scene.data(); }
    [[nodiscard]] std::string_view titleKey() const noexcept { return title.data(); }
    [[nodiscard]] std::string_view nextName() const noexcept { return next.data(); }
};

/// The data of missions.json (runtime, "shooter.MissionBook").
struct MissionBook
{
    u32 count = 0;
    std::array<MissionSpec, kMaxMissions> missions{};
};

/// Reads a missions.json document; the error names the JSON path of the problem.
[[nodiscard]] illusion::Expected<MissionBook, std::string> parseMissions(std::string_view json);

/// The index of the mission played in @p scene, or kMaxMissions when none is.
[[nodiscard]] u32 findMission(const MissionBook& book, std::string_view scene) noexcept;

/// The index of the mission named @p name, or kMaxMissions when none is.
[[nodiscard]] u32 findMissionNamed(const MissionBook& book, std::string_view name) noexcept;

/// Where an objective stands.
enum class ObjectiveState : illusion::u8
{
    Pending,   ///< Comes later.
    Active,    ///< The one the player works on.
    Completed, ///< Done.
};

/// How far the player is in a mission (saved, "shooter.MissionProgress", on the Entity "Mission Progress"):
/// what a checkpoint or a saved game restores besides the saved entities.
struct MissionProgress
{
    u32 mission = 0;     ///< Index into the MissionBook.
    u32 objective = 0;   ///< The active objective; MissionSpec::count once the mission is complete.
    u32 checkpoints = 0; ///< Checkpoints saved so far, this one included.
    f32 seconds = 0.0f;  ///< Game time played in the mission.
    u32 weapon = 0;      ///< The weapon in hand.
    std::array<u32, kMaxWeapons> ammo{};    ///< Rounds in each magazine.
    std::array<u32, kMaxWeapons> reserve{}; ///< Rounds carried besides.
};

/// Tag of an enemy that died (saved, "shooter.Fallen"): it stays dead when a saved game is loaded.
struct Fallen
{
};

/// The state of objective @p index of @p mission at @p progress.
[[nodiscard]] ObjectiveState objectiveState(const MissionSpec& mission, const MissionProgress& progress,
                                            u32 index) noexcept;

/// True once every objective of @p mission is done.
[[nodiscard]] bool missionComplete(const MissionSpec& mission, const MissionProgress& progress) noexcept;

/// Completes the active objective of @p mission and activates the next; returns the completed one, or null
/// when the mission was already complete.
const ObjectiveSpec* completeObjective(const MissionSpec& mission, MissionProgress& progress) noexcept;

} // namespace shooter
