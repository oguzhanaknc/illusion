#include "Missions.hpp"

#include "DataFields.hpp"
#include "Dialogue.hpp"

#include <illusion/core/Json.hpp>

#include <format>
#include <optional>

namespace shooter
{

using namespace illusion;

namespace
{

Expected<void, std::string> textKey(const JsonValue& object, std::string_view path, std::string_view name,
                                    MissionName& out)
{
    Expected<void, std::string> read = data::name(object, path, name, out);
    if (read && !isTextKey(out.data()))
    {
        return unexpected(
            std::format("{}/{}: expected a string table key such as \"shooter.objective.gate\"", path, name));
    }
    return read;
}

Expected<void, std::string> kind(const JsonValue& object, std::string_view path, ObjectiveKind& out)
{
    const std::optional<std::string_view> value = object.find("kind").asString();
    if (value == std::optional<std::string_view>("talk"))
    {
        out = ObjectiveKind::Talk;
    }
    else if (value == std::optional<std::string_view>("reach"))
    {
        out = ObjectiveKind::Reach;
    }
    else if (value == std::optional<std::string_view>("clear"))
    {
        out = ObjectiveKind::Clear;
    }
    else
    {
        return unexpected(std::format("{}/kind: expected \"talk\", \"reach\" or \"clear\"", path));
    }
    return {};
}

Expected<ObjectiveSpec, std::string> parseObjective(const JsonValue& entry, const std::string& path)
{
    if (!entry.isObject())
    {
        return unexpected(path + ": expected an object");
    }
    ObjectiveSpec objective;
    Expected<void, std::string> read = data::firstError(
        {data::name(entry, path, "id", objective.id), kind(entry, path, objective.kind),
         textKey(entry, path, "text", objective.text), data::name(entry, path, "target", objective.target)});
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    if (!entry.find("marker").isAbsent())
    {
        if (read = data::name(entry, path, "marker", objective.marker); !read)
        {
            return unexpected(std::move(read).error());
        }
    }
    const JsonValue checkpoint = entry.find("checkpoint");
    if (!checkpoint.isAbsent())
    {
        const std::optional<bool> value = checkpoint.asBool();
        if (!value)
        {
            return unexpected(path + "/checkpoint: expected true or false");
        }
        objective.checkpoint = *value;
    }
    return objective;
}

Expected<MissionSpec, std::string> parseMission(const JsonValue& entry, const std::string& path)
{
    if (!entry.isObject())
    {
        return unexpected(path + ": expected an object");
    }
    MissionSpec mission;
    Expected<void, std::string> read = data::firstError(
        {data::name(entry, path, "name", mission.name), data::name(entry, path, "scene", mission.scene),
         textKey(entry, path, "title", mission.title),
         data::number(entry, path, "respawnSeconds", 0.5f, 60.0f, mission.respawnSeconds),
         data::number(entry, path, "noticeSeconds", 0.5f, 60.0f, mission.noticeSeconds)});
    if (!read)
    {
        return unexpected(std::move(read).error());
    }
    if (!entry.find("next").isAbsent())
    {
        read = data::firstError(
            {data::name(entry, path, "next", mission.next),
             data::optionalNumber(entry, path, "nextSeconds", 0.5f, 60.0f, mission.nextSeconds)});
        if (!read)
        {
            return unexpected(std::move(read).error());
        }
    }
    if (!mission.scenePath().starts_with("assets:/") || !mission.scenePath().ends_with(".scene"))
    {
        return unexpected(path +
                          "/scene: expected the path of a scene such as \"assets:/scenes/outpost.scene\"");
    }
    const JsonValue objectives = entry.find("objectives");
    if (!objectives.isArray() || objectives.size() == 0 || objectives.size() > kMaxObjectives)
    {
        return unexpected(
            std::format("{}/objectives: expected an array of 1 to {} objectives", path, kMaxObjectives));
    }
    for (const JsonValue element : objectives.elements())
    {
        const std::string objectivePath = std::format("{}/objectives/{}", path, mission.count);
        Expected<ObjectiveSpec, std::string> objective = parseObjective(element, objectivePath);
        if (!objective)
        {
            return unexpected(std::move(objective).error());
        }
        for (u32 i = 0; i < mission.count; ++i)
        {
            if (mission.objectives.at(i).idName() == objective->idName())
            {
                return unexpected(std::format("{}/id: '{}' is taken", objectivePath, objective->idName()));
            }
        }
        mission.objectives.at(mission.count++) = *objective;
    }
    return mission;
}

} // namespace

Expected<MissionBook, std::string> parseMissions(std::string_view json)
{
    const Expected<JsonDocument, JsonError> document = JsonDocument::parse(json);
    if (!document)
    {
        return unexpected(std::format("{}:{}: {}", document.error().line, document.error().column,
                                      document.error().message));
    }
    const JsonValue root = document->root();
    if (root.find("format").asString() != std::optional<std::string_view>("shooter.missions") ||
        root.find("version").asU64() != std::optional<u64>(1))
    {
        return unexpected(std::string("/format: expected \"shooter.missions\" version 1"));
    }
    const JsonValue missions = root.find("missions");
    if (!missions.isArray() || missions.size() == 0 || missions.size() > kMaxMissions)
    {
        return unexpected(std::format("/missions: expected an array of 1 to {} missions", kMaxMissions));
    }
    MissionBook book;
    for (const JsonValue entry : missions.elements())
    {
        const std::string path = std::format("/missions/{}", book.count);
        Expected<MissionSpec, std::string> mission = parseMission(entry, path);
        if (!mission)
        {
            return unexpected(std::move(mission).error());
        }
        for (u32 i = 0; i < book.count; ++i)
        {
            if (book.missions.at(i).label() == mission->label())
            {
                return unexpected(std::format("{}/name: '{}' is taken", path, mission->label()));
            }
            if (book.missions.at(i).scenePath() == mission->scenePath())
            {
                return unexpected(
                    std::format("{}/scene: '{}' already has a mission", path, mission->scenePath()));
            }
        }
        book.missions.at(book.count++) = *mission;
    }
    for (u32 i = 0; i < book.count; ++i)
    {
        const MissionSpec& mission = book.missions.at(i);
        if (!mission.nextName().empty() && (mission.nextName() == mission.label() ||
                                            findMissionNamed(book, mission.nextName()) == kMaxMissions))
        {
            return unexpected(std::format("/missions/{}/next: '{}' is not another mission of this file", i,
                                          mission.nextName()));
        }
    }
    return book;
}

u32 findMission(const MissionBook& book, std::string_view scene) noexcept
{
    for (u32 i = 0; i < book.count && i < kMaxMissions; ++i)
    {
        if (!scene.empty() && book.missions.at(i).scenePath() == scene)
        {
            return i;
        }
    }
    return kMaxMissions;
}

u32 findMissionNamed(const MissionBook& book, std::string_view name) noexcept
{
    for (u32 i = 0; i < book.count && i < kMaxMissions; ++i)
    {
        if (!name.empty() && book.missions.at(i).label() == name)
        {
            return i;
        }
    }
    return kMaxMissions;
}

ObjectiveState objectiveState(const MissionSpec& mission, const MissionProgress& progress, u32 index) noexcept
{
    if (index < progress.objective || index >= mission.count)
    {
        return index < mission.count ? ObjectiveState::Completed : ObjectiveState::Pending;
    }
    return index == progress.objective ? ObjectiveState::Active : ObjectiveState::Pending;
}

bool missionComplete(const MissionSpec& mission, const MissionProgress& progress) noexcept
{
    return progress.objective >= mission.count;
}

const ObjectiveSpec* completeObjective(const MissionSpec& mission, MissionProgress& progress) noexcept
{
    if (missionComplete(mission, progress))
    {
        return nullptr;
    }
    const ObjectiveSpec* done = &mission.objectives.at(progress.objective);
    ++progress.objective;
    return done;
}

} // namespace shooter
