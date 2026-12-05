#pragma once

/// @file
/// What `probe.bake` and `probe.refresh` need from the GPU
/// (docs/adr/0073-reflection-and-irradiance-probes.md): capturing the probes of the edit World and reading
/// them back as ProbeData, and asking the viewports' renderers to capture reflection probes again. The
/// viewport service of the editor process
/// (`illusion::editor_viewport`) implements it and registers with EditorContext::setProbeHost(); without one
/// (an editor without a GPU), the commands fail with ErrorKind::Unsupported. The files are written by the
/// command, never by the host.

#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/editor/core/CommandError.hpp>

#include <optional>
#include <span>
#include <vector>

namespace illusion::editor
{

/// Fewest and most bounces of a bake (each pass sees the probes of the one before).
inline constexpr u32 kMinProbeBounces = 1;
/// Most bounces of a bake.
inline constexpr u32 kMaxProbeBounces = 4;

/// A bake to make.
struct ProbeBakeRequest
{
    /// ReflectionProbes and IrradianceVolumes to keep; empty keeps every active one of the edit World.
    std::vector<Entity> entities;
    bool reflection = true; ///< Bake the ReflectionProbes.
    bool irradiance = true; ///< Bake the IrradianceVolumes.
    u32 bounces = 2;        ///< Passes over every probe, kMinProbeBounces to kMaxProbeBounces.
};

/// One baked probe or volume.
struct ProbeBakeItem
{
    Entity entity{}; ///< Its Entity.
    ProbeData data;  ///< What it captured.
};

/// What a finished bake produced, in Entity order.
struct ProbeBakeOutput
{
    std::vector<ProbeBakeItem> reflection; ///< ReflectionProbes (ProbeKind::Reflection data).
    std::vector<ProbeBakeItem> irradiance; ///< IrradianceVolumes (ProbeKind::Irradiance data).
};

/// The probe renderer behind `probe.bake` and `probe.refresh`. Called on the main thread; a bake runs after
/// the assets of the edit World have loaded, at most one capture pass per frame.
class ProbeHost
{
public:
    virtual ~ProbeHost() = default;

    /// Queues @p request (validated by the command) and returns a ticket for bake().
    [[nodiscard]] virtual Expected<u64, CommandError> requestBake(const ProbeBakeRequest& request) = 0;

    /// The result of @p ticket once it is baked (std::nullopt while pending): the probes, or why the bake
    /// failed. Each ticket is answered once.
    [[nodiscard]] virtual std::optional<Expected<ProbeBakeOutput, CommandError>> bake(u64 ticket) = 0;

    /// Forgets @p ticket (a cancelled command); unknown and answered tickets are ignored.
    virtual void cancelBake(u64 ticket) = 0;

    /// Captures the ReflectionProbes of @p entities again in every viewport (every probe when empty);
    /// returns how many probes it asked for.
    [[nodiscard]] virtual u32 refresh(std::span<const Entity> entities) = 0;
};

} // namespace illusion::editor
