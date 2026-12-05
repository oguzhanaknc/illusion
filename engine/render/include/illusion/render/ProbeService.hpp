#pragma once

/// @file
/// The probe part of the scripting API (docs/adr/0073-reflection-and-irradiance-probes.md): game modules ask
/// the renderer to capture reflection probes again after they changed the scene around them (a door opened,
/// a light was switched, a wall fell).
///
/// @code
/// // update(): the lights of the hall went out.
/// if (auto* probes = context.service<illusion::ProbeService>())
/// {
///     probes->refreshReflectionProbe(hallProbe);
/// }
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/ecs/Entity.hpp>

namespace illusion
{

/// Reflection probe captures asked for by game code, implemented by the host (ProbeRefreshService over a
/// ProbeRefreshQueue that the host's renderers read) and found by modules with
/// `context.service<ProbeService>()`. A refresh captures the probe again over the next frames; baked data in
/// a `.probes` file is replaced for the session. Adding a function changes the module API version.
/// @ingroup scripting_api
class ProbeService : NonCopyable
{
public:
    /// Captures every ReflectionProbe of the World again, within the renderer's captures per frame.
    virtual void refreshReflectionProbes() = 0;
    /// Captures the ReflectionProbe of @p entity again; ignored for other entities.
    virtual void refreshReflectionProbe(Entity entity) = 0;

protected:
    /// Only implementations construct a ProbeService.
    ProbeService() = default;
    /// Only implementations destroy a ProbeService.
    virtual ~ProbeService() = default;
};

} // namespace illusion
