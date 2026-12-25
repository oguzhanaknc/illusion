// The probe.* commands (ADR 0073): list the ReflectionProbes and IrradianceVolumes of the scene with the
// state of their baked data, bake them into `.probes` files (the capture is the ProbeHost's, the files and
// the Components' `data` are the command's), empty their data, and ask the viewports to capture reflection
// probes again.

#include "CommandSupport.hpp"

#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/editor/core/PlayHost.hpp>
#include <illusion/editor/core/ProbeHost.hpp>
#include <illusion/render/ProbeComponents.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace illusion::editor::detail
{

namespace
{

namespace strings = illusion::editor::strings;

constexpr usize kMaxListedProbes = 200;
constexpr std::string_view kProbeDirectory = "assets:/probes/";
constexpr std::string_view kReflection = "Reflection";
constexpr std::string_view kIrradiance = "Irradiance";
constexpr f32 kBoxTolerance = 1.0e-3f;

enum class Kinds : u8
{
    Both,
    Reflection,
    Irradiance,
};

Expected<Kinds, CommandError> parseKinds(const std::optional<std::string>& kind)
{
    if (!kind)
    {
        return Kinds::Both;
    }
    if (*kind == kReflection)
    {
        return Kinds::Reflection;
    }
    if (*kind == kIrradiance)
    {
        return Kinds::Irradiance;
    }
    return unexpected(CommandError::invalid("/kind", "must be \"Reflection\" or \"Irradiance\""));
}

struct Probe
{
    Entity entity;
    bool reflection = true;
    bool alternate = false; // stands for the alternateData of the volume
};

// The probes and volumes of @p world in Entity order, of the kinds @p kinds.
std::vector<Probe> collect(World& world, Kinds kinds)
{
    std::vector<Probe> out;
    if (kinds != Kinds::Irradiance)
    {
        world.query<const ReflectionProbe>().each(
            [&](Entity entity, const ReflectionProbe&) { out.push_back(Probe{entity, true}); });
    }
    if (kinds != Kinds::Reflection)
    {
        world.query<const IrradianceVolume>().each(
            [&](Entity entity, const IrradianceVolume&) { out.push_back(Probe{entity, false}); });
    }
    std::ranges::sort(out, [](const Probe& a, const Probe& b) {
        return a.entity.toBits() != b.entity.toBits() ? a.entity.toBits() < b.entity.toBits() : a.reflection;
    });
    return out;
}

const AssetRef& dataOf(World& world, const Probe& probe)
{
    if (probe.alternate)
    {
        return world.get<IrradianceVolume>(probe.entity).alternateData;
    }
    return probe.reflection ? world.get<ReflectionProbe>(probe.entity).data
                            : world.get<IrradianceVolume>(probe.entity).data;
}

std::string_view kindName(const Probe& probe) noexcept
{
    return probe.reflection ? kReflection : kIrradiance;
}

// One probe (@p entity) or all of them; the entity must hold a component of a wanted kind.
Expected<std::vector<Probe>, CommandError> select(CommandContext& context,
                                                  const std::optional<std::string>& reference, Kinds kinds)
{
    World& world = context.world();
    if (!reference)
    {
        return collect(world, kinds);
    }
    Expected<Entity, CommandError> entity = context.entity(*reference, "/entity");
    if (!entity)
    {
        return unexpected(std::move(entity).error());
    }
    std::vector<Probe> out;
    for (const Probe& probe : collect(world, kinds))
    {
        if (probe.entity == *entity)
        {
            out.push_back(probe);
        }
    }
    if (out.empty())
    {
        return unexpected(CommandError::invalid(
            "/entity", "has no illusion.ReflectionProbe or illusion.IrradianceVolume of the wanted kind"));
    }
    return out;
}

bool near(Vec3 a, Vec3 b) noexcept
{
    return glm::all(glm::lessThanEqual(glm::abs(a - b), Vec3(kBoxTolerance)));
}

// How the file at @p path relates to the probe: its box and counts against the baked data's.
std::string stateOf(CommandContext& context, const Probe& probe, std::string_view path, u32& bytes)
{
    bytes = 0;
    if (path.empty())
    {
        return "Unbaked";
    }
    std::vector<std::byte> file;
    if (context.editor().files().readFile(path, file) != FileError::None)
    {
        return "Missing";
    }
    bytes = static_cast<u32>(std::min<usize>(file.size(), 0xFFFFFFFFu));
    const Expected<ProbeData, ProbeDataError> data = decodeProbeData(file);
    if (!data || data->kind != (probe.reflection ? ProbeKind::Reflection : ProbeKind::Irradiance))
    {
        return "Invalid";
    }
    World& world = context.world();
    const Transform* transform = world.tryGet<Transform>(probe.entity);
    if (transform == nullptr)
    {
        return "Baked";
    }
    const Vec3 size = probe.reflection ? world.get<ReflectionProbe>(probe.entity).size
                                       : world.get<IrradianceVolume>(probe.entity).size;
    bool same = near(data->position, transform->position) && near(data->size, size * transform->scale) &&
                std::abs(glm::dot(data->rotation, transform->rotation)) > 1.0f - kBoxTolerance;
    if (!probe.reflection)
    {
        const IrradianceVolume& volume = world.get<IrradianceVolume>(probe.entity);
        // Live volumes light the surfaces that their file holds.
        same = same && data->probeCounts == volume.probeCounts && (!volume.live || data->surfaceTexels > 0);
    }
    return same ? "Baked" : "Stale";
}

u32 probeCountOf(World& world, const Probe& probe)
{
    if (probe.reflection)
    {
        return 1;
    }
    const std::array<u32, 3>& counts = world.get<IrradianceVolume>(probe.entity).probeCounts;
    return counts[0] * counts[1] * counts[2];
}

Expected<ProbeListResult, CommandError> probeList(CommandContext& context, const ProbeListParams& params)
{
    Expected<Kinds, CommandError> kinds = parseKinds(params.kind);
    if (!kinds)
    {
        return unexpected(std::move(kinds).error());
    }
    World& world = context.world();
    ProbeListResult result;
    for (const Probe& probe : collect(world, *kinds))
    {
        ++result.total;
        (probe.reflection ? result.reflectionProbes : result.irradianceVolumes) += 1;
        const bool inactive = world.has<Inactive>(probe.entity);
        const std::string path(dataOf(world, probe).path());
        u32 bytes = 0;
        std::string state = stateOf(context, probe, path, bytes);
        std::string alternateState;
        std::string alternateData;
        if (!probe.reflection)
        {
            const Probe alternate{.entity = probe.entity, .reflection = false, .alternate = true};
            alternateData = dataOf(world, alternate).path();
            u32 alternateBytes = 0;
            alternateState =
                alternateData.empty() ? "" : stateOf(context, alternate, alternateData, alternateBytes);
        }
        if (!inactive && (state != "Baked" || (!alternateState.empty() && alternateState != "Baked")))
        {
            ++result.needBake;
        }
        if (result.probes.size() >= kMaxListedProbes)
        {
            continue;
        }
        ProbeListProbe item;
        item.entity = context.summary(probe.entity);
        item.kind = std::string(kindName(probe));
        item.size = probe.reflection ? world.get<ReflectionProbe>(probe.entity).size
                                     : world.get<IrradianceVolume>(probe.entity).size;
        item.data = path;
        item.state = std::move(state);
        item.alternateData = std::move(alternateData);
        item.alternateState = std::move(alternateState);
        item.probes = probeCountOf(world, probe);
        item.bytes = bytes;
        if (probe.reflection)
        {
            item.mode = world.get<ReflectionProbe>(probe.entity).mode == ReflectionProbeMode::Realtime
                            ? "Realtime"
                            : "Baked";
        }
        item.inactive = inactive;
        result.probes.push_back(std::move(item));
    }
    return result;
}

Expected<void, CommandError> checkProbePath(CommandContext& context, std::string_view path,
                                            std::string_view pointer)
{
    std::filesystem::path real;
    if (!path.starts_with(kAssetsRoot) || lowerExtension(path) != kProbeDataExtension ||
        path.size() <= kAssetsRoot.size() + kProbeDataExtension.size() ||
        context.editor().files().resolve(path, real) != FileError::None)
    {
        return unexpected(CommandError::invalid(
            std::string(pointer),
            "must be a .probes file in the assets: mount, e.g. \"assets:/probes/hall/reflection.probes\""));
    }
    return {};
}

// "assets:/probes/<scene>/<entity id>.probes".
std::string defaultProbePath(CommandContext& context, const Probe& probe)
{
    std::string scene;
    for (const char c : context.editor().document().displayName())
    {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')
        {
            scene.push_back(c);
        }
        else if (c >= 'A' && c <= 'Z')
        {
            scene.push_back(static_cast<char>(c - 'A' + 'a'));
        }
        else if (c == ' ' && !scene.empty() && scene.back() != '-')
        {
            scene.push_back('-');
        }
    }
    while (!scene.empty() && scene.back() == '-')
    {
        scene.pop_back();
    }
    if (scene.empty())
    {
        scene = "scene";
    }
    return std::string(kProbeDirectory) + scene + "/" + context.summary(probe.entity).id +
           (probe.alternate ? ".alternate" : "") + std::string(kProbeDataExtension);
}

// Sets the `data` of a probe or volume through the editor.
Expected<void, CommandError> setData(CommandContext& context, const Probe& probe, AssetRef data)
{
    World& world = context.world();
    if (probe.reflection)
    {
        ReflectionProbe value = world.get<ReflectionProbe>(probe.entity);
        value.data = std::move(data);
        Expected<bool, CommandError> changed =
            context.edit().assignComponent(probe.entity, componentId<ReflectionProbe>(), &value);
        return changed ? Expected<void, CommandError>() : unexpected(std::move(changed).error());
    }
    IrradianceVolume value = world.get<IrradianceVolume>(probe.entity);
    (probe.alternate ? value.alternateData : value.data) = std::move(data);
    Expected<bool, CommandError> changed =
        context.edit().assignComponent(probe.entity, componentId<IrradianceVolume>(), &value);
    return changed ? Expected<void, CommandError>() : unexpected(std::move(changed).error());
}

struct BakeTarget
{
    Probe probe;
    std::string path;
};

class ProbeBakeTask final : public CommandTask<ProbeBakeResult>
{
public:
    ProbeBakeTask(std::vector<BakeTarget> targets, u32 bounces)
        : m_targets(std::move(targets))
        , m_bounces(bounces)
    {
    }

    ~ProbeBakeTask() override
    {
        if (m_ticket != 0 && m_editor != nullptr && m_editor->probeHost() == m_host)
        {
            m_host->cancelBake(m_ticket);
        }
    }

    ProbeBakeTask(const ProbeBakeTask&) = delete;
    ProbeBakeTask& operator=(const ProbeBakeTask&) = delete;

    Expected<std::optional<ProbeBakeResult>, CommandError> update(CommandContext& context,
                                                                  CommandProgress& progress) override
    {
        ILL_PROFILE_SCOPE();
        m_editor = &context.editor();
        progress.total = 1.0;
        if (m_ticket == 0)
        {
            m_host = m_editor->probeHost();
            if (m_host == nullptr)
            {
                return unexpected(CommandError::make(ErrorKind::Unsupported,
                                                     "baking probes needs the GPU of the editor window"));
            }
            ProbeBakeRequest request;
            request.bounces = m_bounces;
            request.reflection = false;
            request.irradiance = false;
            for (const BakeTarget& target : m_targets)
            {
                request.entities.push_back(target.probe.entity);
                (target.probe.reflection ? request.reflection : request.irradiance) = true;
            }
            Expected<u64, CommandError> ticket = m_host->requestBake(request);
            if (!ticket)
            {
                return unexpected(std::move(ticket).error());
            }
            m_ticket = *ticket;
        }
        if (m_editor->probeHost() != m_host)
        {
            m_ticket = 0;
            return unexpected(CommandError::make(ErrorKind::Unsupported, "the probe renderer closed"));
        }
        std::optional<Expected<ProbeBakeOutput, CommandError>> done = m_host->bake(m_ticket);
        if (!done)
        {
            progress.message = "capturing probes";
            return std::optional<ProbeBakeResult>{};
        }
        m_ticket = 0;
        if (!*done)
        {
            return unexpected(std::move(*done).error());
        }
        progress.done = 1.0;
        return store(context, **done);
    }

private:
    // Writes the baked probes' files and sets the Components' data.
    Expected<std::optional<ProbeBakeResult>, CommandError> store(CommandContext& context,
                                                                 const ProbeBakeOutput& output)
    {
        ProbeBakeResult result;
        const auto write = [&](const std::vector<ProbeBakeItem>& items,
                               bool reflection) -> Expected<void, CommandError> {
            for (const ProbeBakeItem& item : items)
            {
                const auto target = std::ranges::find_if(m_targets, [&](const BakeTarget& candidate) {
                    return candidate.probe.entity == item.entity && candidate.probe.reflection == reflection;
                });
                if (target == m_targets.end())
                {
                    continue;
                }
                Expected<void, CommandError> stored = storeOne(context, *target, item.data, result);
                if (!stored)
                {
                    return stored;
                }
            }
            return {};
        };
        if (Expected<void, CommandError> written = write(output.reflection, true); !written)
        {
            return unexpected(std::move(written).error());
        }
        if (Expected<void, CommandError> written = write(output.irradiance, false); !written)
        {
            return unexpected(std::move(written).error());
        }
        result.skipped = static_cast<u32>(m_targets.size()) - static_cast<u32>(result.probes.size());
        std::ranges::sort(result.probes, [](const ProbeBakeProbe& a, const ProbeBakeProbe& b) {
            return a.entity.id < b.entity.id;
        });
        return std::optional<ProbeBakeResult>(std::move(result));
    }

    static Expected<void, CommandError> storeOne(CommandContext& context, const BakeTarget& target,
                                                 const ProbeData& data, ProbeBakeResult& result)
    {
        World& world = context.world();
        const std::string label = context.summary(target.probe.entity).path;
        const bool alive = world.isAlive(target.probe.entity) &&
                           (target.probe.reflection ? world.has<ReflectionProbe>(target.probe.entity)
                                                    : world.has<IrradianceVolume>(target.probe.entity));
        if (!alive)
        {
            return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                                 "'" + label + "' is no longer a probe of the baked kind"));
        }
        Expected<std::vector<std::byte>, ProbeDataError> bytes = encodeProbeData(data);
        if (!bytes)
        {
            return unexpected(CommandError::make(ErrorKind::Internal,
                                                 "cannot encode the baked data of '" + label +
                                                     "': " + std::string(probeDataErrorName(bytes.error()))));
        }
        VirtualFileSystem& files = context.editor().files();
        std::vector<std::byte> before;
        const FileError readError = files.readFile(target.path, before);
        if (readError != FileError::None && readError != FileError::NotFound)
        {
            return unexpected(
                CommandError::make(ErrorKind::IoError, "cannot read '" + target.path + "' (" +
                                                           std::string(fileErrorName(readError)) + ")"));
        }
        ProbeBakeProbe done;
        done.entity = context.summary(target.probe.entity);
        done.kind = std::string(kindName(target.probe));
        done.path = target.path;
        done.bytes = static_cast<u32>(std::min<usize>(bytes->size(), 0xFFFFFFFFu));
        if (readError != FileError::None || before != *bytes)
        {
            Expected<bool, CommandError> written = context.edit().writeFile(target.path, *bytes);
            if (!written)
            {
                return unexpected(std::move(written).error());
            }
            done.written = true;
            ++result.written;
        }
        if (dataOf(world, target.probe).path() != target.path)
        {
            if (Expected<void, CommandError> set = setData(context, target.probe, AssetRef(target.path));
                !set)
            {
                return set;
            }
            done.dataChanged = true;
        }
        ++(target.probe.reflection ? result.reflectionProbes : result.irradianceVolumes);
        result.probes.push_back(std::move(done));
        return {};
    }

    std::vector<BakeTarget> m_targets;
    u32 m_bounces = 2;
    EditorContext* m_editor = nullptr;
    ProbeHost* m_host = nullptr;
    u64 m_ticket = 0;
};

Expected<void, CommandError> requireEditing(CommandContext& context)
{
    PlayHost* play = context.editor().play();
    if (play != nullptr && play->status().state != PlayState::Stopped)
    {
        return unexpected(
            CommandError::make(ErrorKind::PreconditionFailed,
                               "stop the play session first: probes are baked from the edit scene"));
    }
    return {};
}

Expected<std::unique_ptr<CommandTask<ProbeBakeResult>>, CommandError> probeBake(CommandContext& context,
                                                                                const ProbeBakeParams& params)
{
    if (Expected<void, CommandError> open = requireProject(context); !open)
    {
        return unexpected(std::move(open).error());
    }
    Expected<Kinds, CommandError> kinds = parseKinds(params.kind);
    if (!kinds)
    {
        return unexpected(std::move(kinds).error());
    }
    const u32 bounces = params.bounces.value_or(2);
    if (bounces < kMinProbeBounces || bounces > kMaxProbeBounces)
    {
        return unexpected(CommandError::invalid("/bounces", "must be between 1 and 4"));
    }
    const bool alternate = params.alternate.value_or(false);
    if (alternate && *kinds == Kinds::Reflection)
    {
        return unexpected(CommandError::invalid("/alternate", "only an IrradianceVolume has a second state"));
    }
    if (params.path && !params.entity)
    {
        return unexpected(CommandError::invalid("/path", "needs an entity"));
    }
    if (Expected<void, CommandError> editing = requireEditing(context); !editing)
    {
        return unexpected(std::move(editing).error());
    }
    Expected<std::vector<Probe>, CommandError> probes =
        select(context, params.entity, alternate ? Kinds::Irradiance : *kinds);
    if (!probes)
    {
        return unexpected(std::move(probes).error());
    }
    if (alternate)
    {
        std::erase_if(*probes, [&](const Probe& probe) {
            return !context.world().get<IrradianceVolume>(probe.entity).live;
        });
        if (params.entity && probes->empty())
        {
            return unexpected(CommandError::make(
                ErrorKind::PreconditionFailed,
                "'" + *params.entity + "' is not live: only a live volume shows a second state"));
        }
        for (Probe& probe : *probes)
        {
            probe.alternate = true;
        }
    }
    if (params.path)
    {
        if (Expected<void, CommandError> valid = checkProbePath(context, *params.path, "/path"); !valid)
        {
            return unexpected(std::move(valid).error());
        }
    }
    World& world = context.world();
    std::vector<BakeTarget> targets;
    for (const Probe& probe : *probes)
    {
        if (world.has<Inactive>(probe.entity))
        {
            continue;
        }
        std::string path = params.path ? *params.path : std::string(dataOf(world, probe).path());
        if (path.empty())
        {
            path = defaultProbePath(context, probe);
        }
        if (Expected<void, CommandError> valid = checkProbePath(context, path, "/entity"); !valid)
        {
            return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                                 "the data of '" + context.summary(probe.entity).path +
                                                     "' is not a .probes file in the assets: mount"));
        }
        if (std::ranges::any_of(targets, [&](const BakeTarget& other) { return other.path == path; }))
        {
            return unexpected(
                CommandError::make(ErrorKind::PreconditionFailed,
                                   "two probes would write '" + path + "'; give each its own data file"));
        }
        const Probe other{.entity = probe.entity, .reflection = false, .alternate = !probe.alternate};
        if (!probe.reflection && dataOf(world, other).path() == path)
        {
            return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                                 "both states of '" + context.summary(probe.entity).path +
                                                     "' would use '" + path +
                                                     "'; give each its own data file"));
        }
        targets.push_back(BakeTarget{.probe = probe, .path = std::move(path)});
    }
    if (params.entity && targets.empty())
    {
        return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                             "'" + *params.entity + "' is inactive and is not baked"));
    }
    return std::unique_ptr<CommandTask<ProbeBakeResult>>(
        std::make_unique<ProbeBakeTask>(std::move(targets), bounces));
}

// @p probes with the second states of its volumes that have one behind them.
std::vector<Probe> withAlternates(World& world, std::vector<Probe> probes)
{
    const usize count = probes.size();
    for (usize i = 0; i < count; ++i)
    {
        Probe alternate = probes[i];
        alternate.alternate = true;
        if (!alternate.reflection && dataOf(world, alternate))
        {
            probes.push_back(alternate);
        }
    }
    return probes;
}

// True when a probe of the scene other than @p except refers to @p path.
bool usedElsewhere(World& world, const Probe& except, std::string_view path)
{
    return std::ranges::any_of(withAlternates(world, collect(world, Kinds::Both)), [&](const Probe& probe) {
        const bool same = probe.entity == except.entity && probe.reflection == except.reflection &&
                          probe.alternate == except.alternate;
        return !same && dataOf(world, probe).path() == path;
    });
}

Expected<ProbeClearResult, CommandError> probeClear(CommandContext& context, const ProbeClearParams& params)
{
    Expected<Kinds, CommandError> kinds = parseKinds(params.kind);
    if (!kinds)
    {
        return unexpected(std::move(kinds).error());
    }
    Expected<std::vector<Probe>, CommandError> probes = select(context, params.entity, *kinds);
    if (!probes)
    {
        return unexpected(std::move(probes).error());
    }
    World& world = context.world();
    ProbeClearResult result;
    std::vector<std::string> paths;
    for (const Probe& probe : withAlternates(world, *probes))
    {
        const std::string path(dataOf(world, probe).path());
        if (path.empty())
        {
            continue;
        }
        if (Expected<void, CommandError> set = setData(context, probe, AssetRef()); !set)
        {
            return unexpected(std::move(set).error());
        }
        EntitySummary cleared = context.summary(probe.entity);
        if (std::ranges::none_of(result.cleared, [&](const EntitySummary& e) { return e.id == cleared.id; }))
        {
            result.cleared.push_back(std::move(cleared));
        }
        if (!usedElsewhere(world, probe, path) && std::ranges::find(paths, path) == paths.end())
        {
            paths.push_back(path);
        }
    }
    if (params.deleteFiles.value_or(false))
    {
        for (const std::string& path : paths)
        {
            if (path.starts_with(kAssetsRoot) && lowerExtension(path) == kProbeDataExtension &&
                context.editor().files().exists(path))
            {
                if (Expected<void, CommandError> deleted = context.edit().deleteFile(path); !deleted)
                {
                    return unexpected(std::move(deleted).error());
                }
                ++result.deleted;
            }
        }
    }
    return result;
}

Expected<ProbeRefreshResult, CommandError> probeRefresh(CommandContext& context,
                                                        const ProbeRefreshParams& params)
{
    Expected<std::vector<Probe>, CommandError> probes = select(context, params.entity, Kinds::Reflection);
    if (!probes)
    {
        return unexpected(std::move(probes).error());
    }
    ProbeHost* host = context.editor().probeHost();
    if (host == nullptr)
    {
        return unexpected(CommandError::make(ErrorKind::Unsupported,
                                             "refreshing probes needs the GPU of the editor window"));
    }
    std::vector<Entity> entities;
    for (const Probe& probe : *probes)
    {
        entities.push_back(probe.entity);
    }
    ProbeRefreshResult result;
    result.probes = context.dryRun() ? static_cast<u32>(entities.size())
                                     : host->refresh(params.entity ? std::span<const Entity>(entities)
                                                                   : std::span<const Entity>());
    return result;
}

} // namespace

void reflectProbeCommandTypes(StructRegistry& structs)
{
    reflectStruct<ProbeListParams>("editor.ProbeListParams", 1, structs)
        .field("kind", &ProbeListParams::kind);
    reflectStruct<ProbeListProbe>("editor.ProbeListProbe", 1, structs)
        .field("entity", &ProbeListProbe::entity)
        .field("kind", &ProbeListProbe::kind)
        .field("size", &ProbeListProbe::size)
        .field("data", &ProbeListProbe::data)
        .field("state", &ProbeListProbe::state)
        .field("probes", &ProbeListProbe::probes)
        .field("bytes", &ProbeListProbe::bytes)
        .field("mode", &ProbeListProbe::mode)
        .field("inactive", &ProbeListProbe::inactive)
        .field("alternateData", &ProbeListProbe::alternateData)
        .field("alternateState", &ProbeListProbe::alternateState);
    reflectStruct<ProbeListResult>("editor.ProbeListResult", 1, structs)
        .field("probes", &ProbeListResult::probes)
        .field("total", &ProbeListResult::total)
        .field("reflectionProbes", &ProbeListResult::reflectionProbes)
        .field("irradianceVolumes", &ProbeListResult::irradianceVolumes)
        .field("needBake", &ProbeListResult::needBake);
    reflectStruct<ProbeBakeParams>("editor.ProbeBakeParams", 1, structs)
        .field("entity", &ProbeBakeParams::entity)
        .field("kind", &ProbeBakeParams::kind)
        .field("bounces", &ProbeBakeParams::bounces)
        .field("path", &ProbeBakeParams::path)
        .field("alternate", &ProbeBakeParams::alternate);
    reflectStruct<ProbeBakeProbe>("editor.ProbeBakeProbe", 1, structs)
        .field("entity", &ProbeBakeProbe::entity)
        .field("kind", &ProbeBakeProbe::kind)
        .field("path", &ProbeBakeProbe::path)
        .field("bytes", &ProbeBakeProbe::bytes)
        .field("written", &ProbeBakeProbe::written)
        .field("dataChanged", &ProbeBakeProbe::dataChanged);
    reflectStruct<ProbeBakeResult>("editor.ProbeBakeResult", 1, structs)
        .field("probes", &ProbeBakeResult::probes)
        .field("reflectionProbes", &ProbeBakeResult::reflectionProbes)
        .field("irradianceVolumes", &ProbeBakeResult::irradianceVolumes)
        .field("written", &ProbeBakeResult::written)
        .field("skipped", &ProbeBakeResult::skipped);
    reflectStruct<ProbeClearParams>("editor.ProbeClearParams", 1, structs)
        .field("entity", &ProbeClearParams::entity)
        .field("kind", &ProbeClearParams::kind)
        .field("deleteFiles", &ProbeClearParams::deleteFiles);
    reflectStruct<ProbeClearResult>("editor.ProbeClearResult", 1, structs)
        .field("cleared", &ProbeClearResult::cleared)
        .field("deleted", &ProbeClearResult::deleted);
    reflectStruct<ProbeRefreshParams>("editor.ProbeRefreshParams", 1, structs)
        .field("entity", &ProbeRefreshParams::entity);
    reflectStruct<ProbeRefreshResult>("editor.ProbeRefreshResult", 1, structs)
        .field("probes", &ProbeRefreshResult::probes);
}

void registerProbeCommands(CommandRegistry& registry)
{
    registry.add<&probeList>({
        .name = "probe.list",
        .title = strings::kCommandProbeListTitle,
        .description = strings::kCommandProbeListDescription,
        .agentSummary =
            "Lists the ReflectionProbes and IrradianceVolumes of the scene (kind Reflection or Irradiance "
            "narrows it) with their box size, data file, mode and baked state: Unbaked (no data), Missing "
            "(the file is gone), Invalid (it does not decode), Stale (the box or probe counts changed after "
            "the bake, or a volume was made live after it) or Baked; alternateData and alternateState tell "
            "the "
            "same of a volume's second state. needBake counts the active ones that are not Baked. Example: "
            "{\"kind\": \"Irradiance\"} or {}.",
        .category = "Lighting",
        .icon = "lightbulb",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Edit,
        .permission = PermissionClass::Read,
    });
    registry.addAsync<&probeBake>({
        .name = "probe.bake",
        .title = strings::kCommandProbeBakeTitle,
        .description = strings::kCommandProbeBakeDescription,
        .agentSummary =
            "Asynchronous: captures the ReflectionProbes and IrradianceVolumes of the edit scene (entity "
            "bakes one, kind narrows it, bounces 1 to 4 passes, default 2) and writes each to a .probes "
            "file, then sets the Component's data to it: its current data file, or path, or "
            "assets:/probes/<scene>/<entity id>.probes. alternate true bakes the scene as it is now into the "
            "alternateData of the live IrradianceVolumes instead (the second state that an "
            "AlternateLightRegion shows). A file whose bytes do not change is not written. "
            "Not undoable: the files are written first, then the data fields set. Waits for the scene's "
            "assets to load, so it can take seconds on a large scene. Fails "
            "while a play session runs. Result: per probe the file, its size and whether it was written. "
            "Example: {\"kind\": \"Reflection\", \"bounces\": 2} or {}.",
        .category = "Lighting",
        .icon = "lightbulb",
        .flags = {.needsGpu = true},
        .permission = PermissionClass::Files,
        .palette = true,
    });
    registry.add<&probeClear>({
        .name = "probe.clear",
        .title = strings::kCommandProbeClearTitle,
        .description = strings::kCommandProbeClearDescription,
        .agentSummary =
            "Empties the data of one probe or volume (entity) or of every one (kind narrows it), so the "
            "renderer captures reflection probes itself and volumes light nothing; deleteFiles true also "
            "deletes the .probes files that no other probe uses. Undoable, files included. Example: "
            "{\"entity\": \"/Hall/Probe\", \"deleteFiles\": true}.",
        .category = "Lighting",
        .icon = "delete_sweep",
        .flags = {.destructive = true, .idempotent = true, .undoable = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&probeRefresh>({
        .name = "probe.refresh",
        .title = strings::kCommandProbeRefreshTitle,
        .description = strings::kCommandProbeRefreshDescription,
        .agentSummary =
            "Makes the Scene and Game viewports capture one ReflectionProbe (entity) or every one again, "
            "for example after moving the objects around them; it changes no file and no Component. The "
            "captures happen over the next frames. Returns how many probes it asked for. Example: "
            "{\"entity\": \"/Hall/Probe\"} or {}.",
        .category = "Lighting",
        .icon = "refresh",
        .flags = {.idempotent = true, .needsGpu = true},
        .permission = PermissionClass::Edit,
    });
}

} // namespace illusion::editor::detail
